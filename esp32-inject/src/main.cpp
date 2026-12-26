// Simulator PLM / VHMS untuk satu port RS232, dikendalikan lewat web server.
// Mode awal setiap boot: VHMS. Hanya satu mode aktif pada satu waktu.
#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <deque>
#include <time.h>
#include "protocol.h"
#include "web_page.h"

static const char *AP_SSID = "HD785-INJECT";

static const uint32_t PLM_BAUD = 9600;
static const uint32_t VHMS_BAUD = 19200;
static const uint32_t NAK_WINDOW_MS = 800;
static const size_t LOG_MAX_BYTES = 24000;

enum Mode : uint8_t { MODE_VHMS, MODE_PLM };
static const char *const MODE_NAMES[] = {"vhms", "plm"};
enum PlmResult : uint8_t { PLM_NONE, PLM_OK, PLM_FAILED };

enum CommandType : uint8_t { CMD_MODE, CMD_VHMS_ENABLE, CMD_PLM_START, CMD_PLM_STOP };
struct Command { CommandType type; uint8_t choice; uint32_t a, b; };

// Dipakai bersama task simulator dan web server, dijaga gLock
struct State {
    Mode mode = MODE_VHMS;
    bool vhmsOn = true;
    PlmResult plmResult = PLM_NONE;
    bool plmRunning = false;
    uint32_t plmDone = 0, plmTotal = 0;
    uint32_t rxBytes = 0, txBytes = 0;
    uint32_t requests = 0, answers = 0, crcErrors = 0, plmSent = 0;
    uint32_t lastReqMs = 0;             // request VHMS valid terakhir
    bool reqSeen = false;
};
struct LogLine { uint32_t seq; String text; };

static HardwareSerial &rs232 = Serial1;
static WebServer server(80);
static SemaphoreHandle_t gLock;
static QueueHandle_t gCommands;
static State gState;
static std::deque<LogLine> gLog;
static size_t gLogBytes = 0;
static uint32_t gLogSeq = 0;
static uint32_t gBootId;
static bool gClockSet = false;
static int64_t gClockOffsetMs = 0;              // jam lokal browser - uptime

struct Guard {
    Guard() { xSemaphoreTake(gLock, portMAX_DELAY); }
    ~Guard() { xSemaphoreGive(gLock); }
};

static int64_t uptimeMs() { return esp_timer_get_time() / 1000; }

// Jam lokal bila browser sudah menyinkronkan, selain itu uptime. gLock harus dipegang.
static struct tm nowLocked(int &ms) {
    const int64_t t = uptimeMs() + gClockOffsetMs;
    const time_t s = (time_t)(t / 1000);
    ms = (int)(t % 1000);
    struct tm out;
    gmtime_r(&s, &out);
    return out;
}

static void logLine(const String &msg) {
    String line;
    {
        Guard g;
        int ms;
        const struct tm t = nowLocked(ms);
        char stamp[24];
        snprintf(stamp, sizeof(stamp), "%s%02d:%02d:%02d.%03d ", gClockSet ? "" : "+", t.tm_hour, t.tm_min, t.tm_sec, ms);
        line = String(stamp) + msg;
        gLog.push_back({++gLogSeq, line});
        gLogBytes += line.length();
        while (gLogBytes > LOG_MAX_BYTES && gLog.size() > 1) {
            gLogBytes -= gLog.front().text.length();
            gLog.pop_front();
        }
    }
    Serial.println(line);
}

static String toHex(const Bytes &b) {
    static const char digits[] = "0123456789ABCDEF";
    String s;
    s.reserve(b.size() * 3);
    for (size_t i = 0; i < b.size(); i++) {
        if (i) s += ' ';
        s += digits[b[i] >> 4];
        s += digits[b[i] & 15];
    }
    return s;
}

// ==================== Task simulator ====================

static SlipDecoder slip;
static bool infoAnswered = false;               // machine_info terkirim, menunggu perangkat lanjut
static uint32_t plmIntervalMs = 0, plmNextAt = 0;

static Bytes readRs232() {
    Bytes rx;
    while (rs232.available() > 0 && rx.size() < 1024) rx.push_back((uint8_t)rs232.read());
    if (!rx.empty()) {
        Guard g;
        gState.rxBytes += rx.size();
    }
    return rx;
}

static void writeRs232(const Bytes &b) {
    rs232.write(b.data(), b.size());
    Guard g;
    gState.txBytes += b.size();
}

static void openRs232(Mode mode) {
    const uint32_t baud = mode == MODE_VHMS ? VHMS_BAUD : PLM_BAUD;
    rs232.end();
    rs232.setRxBufferSize(2048);
    rs232.begin(baud, SERIAL_8N1, RS232_RX_PIN, RS232_TX_PIN);
    slip.reset();
    infoAnswered = false;
    logLine(String("== Mode ") + (mode == MODE_VHMS ? "VHMS" : "PLM") + ", " + baud + " 8N1");
}

static void handleVhmsFrame(const Bytes &frame) {
    VhmsRequest req;
    if (!vhmsParse(frame, req)) {
        logLine("RX frame terlalu pendek: " + toHex(frame));
        return;
    }
    bool on;
    {
        Guard g;
        on = gState.vhmsOn;
        gState.requests++;
        if (req.crcOk) { gState.lastReqMs = millis(); gState.reqSeen = true; }
        else           gState.crcErrors++;
    }
    int unknown = 0;
    Bytes answer;
    if (on) answer = vhmsAnswer(req, unknown);
    if (!answer.empty()) {              // jawab dulu, baru menulis log
        writeRs232(answer);
        Guard g;
        gState.answers++;
    }

    char head[96];
    snprintf(head, sizeof(head), "RX %02X %02X pid=%u crcOk=%s names=%u", req.op >> 8, req.op & 0xFF, req.pid,
             req.crcOk ? "True" : "False", (unsigned)req.names.size());
    logLine(head);
    if (answer.empty()) {
        logLine(on ? "!! tidak dijawab: CRC salah atau perintah tak dikenal" : "-- tidak dijawab: inject berhenti");
        return;
    }
    logLine(String("TX ") + answer.size() + " B: " + toHex(answer));
    if (req.op == 0xC214) {
        infoAnswered = true;
        logLine("OK machine_info terkirim");
    } else if (req.op == 0xC2E0) {
        if (infoAnswered) {             // perangkat hanya lanjut ke sini bila machine_info diterima
            infoAnswered = false;
            logLine("OK BERHASIL: machine_info diterima perangkat, VHMS terhubung");
        }
        String msg = String("OK ") + req.names.size() + " data sensor terkirim";
        if (unknown) msg += String(" (") + unknown + " nama tak dikenal, diisi 0)";
        logLine(msg);
    }
}

// Kirim lalu dengarkan balasan. True = NAK diterima.
static bool plmSend(const Bytes &b) {
    while (rs232.available() > 0) rs232.read();
    writeRs232(b);
    logLine(String("TX ") + b.size() + " B: " + toHex(b));
    Bytes rx;
    const uint32_t t0 = millis();
    while (millis() - t0 < NAK_WINDOW_MS) {
        const Bytes part = readRs232();
        rx.insert(rx.end(), part.begin(), part.end());
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (!rx.empty()) logLine("RX " + toHex(rx));
    return plmHasNak(rx);
}

// Perangkat hanya membalas bila frame ditolak, jadi kabel lepas terlihat seperti sukses.
// Karena itu frame dengan BCC salah dikirim dulu: balasan NAK membuktikan perangkat mendengar.
static bool plmCycle(uint32_t index) {
    struct tm t;
    { Guard g; int ms; t = nowLocked(ms); }
    const PlmTime stamp = {t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min};
    const Bytes frame = plmDummyFrame((int)index, stamp);

    logLine("-- Cek koneksi (frame uji, BCC sengaja salah)");
    Bytes probe = frame;
    probe.back() ^= 0xFF;
    if (!plmSend(probe)) {
        logLine("!! GAGAL: perangkat tidak menjawab, data tidak dikirim. Cek kabel RS232-1, TX/RX, GND");
        return false;
    }
    logLine("OK perangkat menjawab, mengirim data");

    for (int attempt = 0; attempt <= 2; attempt++) {
        if (!plmSend(frame)) {
            const unsigned pld = 880 + 7 * index;
            char msg[96];
            snprintf(msg, sizeof(msg), "OK BERHASIL: siklus %u, muatan %u.%u t diterima perangkat",
                     (unsigned)index + 1, pld / 10, pld % 10);
            logLine(msg);
            return true;
        }
        if (attempt < 2) logLine("-- ditolak (NAK), kirim ulang");
    }
    logLine("!! GAGAL: data ditolak perangkat 3 kali");
    return false;
}

static void runCommand(const Command &c) {
    switch (c.type) {
    case CMD_MODE: {
        const Mode mode = (Mode)c.choice;
        {
            Guard g;
            if (gState.mode == mode) return;
            gState.mode = mode;
            gState.plmRunning = false;
        }
        openRs232(mode);
        break;
    }
    case CMD_VHMS_ENABLE: {
        { Guard g; gState.vhmsOn = c.choice; }
        logLine(c.choice ? "== Inject VHMS dimulai, menunggu request perangkat" : "== Inject VHMS dihentikan");
        break;
    }
    case CMD_PLM_START: {
        {
            Guard g;
            if (gState.mode != MODE_PLM || gState.plmRunning) return;
            gState.plmResult = PLM_NONE;
            gState.plmRunning = true;
            gState.plmDone = 0;
            gState.plmTotal = c.a;
        }
        plmIntervalMs = c.b * 1000;
        plmNextAt = millis();
        logLine(String("== Inject PLM dimulai: ") + c.a + " siklus, jeda " + c.b + " dtk");
        break;
    }
    case CMD_PLM_STOP: {
        bool was;
        { Guard g; was = gState.plmRunning; gState.plmRunning = false; }
        if (was) logLine("== Inject PLM dihentikan");
        break;
    }
    }
}

static void simTask(void *) {
    openRs232(MODE_VHMS);
    for (;;) {
        Command c;
        while (xQueueReceive(gCommands, &c, 0) == pdTRUE) runCommand(c);

        State s;
        { Guard g; s = gState; }

        if (s.mode == MODE_PLM && s.plmRunning && (int32_t)(millis() - plmNextAt) >= 0) {
            const bool ok = plmCycle(s.plmDone);
            bool finished;
            {
                Guard g;
                gState.plmResult = ok ? PLM_OK : PLM_FAILED;
                if (ok) { gState.plmDone++; gState.plmSent++; }
                finished = !ok || gState.plmDone >= gState.plmTotal;
                if (finished) gState.plmRunning = false;
            }
            plmNextAt = millis() + plmIntervalMs;
            if (finished) logLine("== Inject PLM selesai");
        }

        const Bytes rx = readRs232();
        if (s.mode == MODE_VHMS) {
            Bytes frame;
            for (uint8_t b : rx)
                if (slip.push(b, frame)) handleVhmsFrame(frame);
        } else if (!rx.empty()) {
            logLine("RX " + toHex(rx));
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ==================== Web server ====================

static void replyError(int code, const char *msg) { server.send(code, "text/plain", msg); }

static void enqueue(const Command &c) {
    if (xQueueSend(gCommands, &c, pdMS_TO_TICKS(100)) == pdTRUE) server.send(200, "text/plain", "ok");
    else replyError(503, "simulator sibuk, coba lagi");
}

template <size_t N>
static int findName(const char *const (&names)[N], const String &v) {
    for (size_t i = 0; i < N; i++)
        if (v == names[i]) return (int)i;
    return -1;
}

static bool numberArg(const char *name, long lo, long hi, uint32_t &out) {
    const String v = server.arg(name);
    if (v.isEmpty() || v.length() > 6) return false;
    for (char ch : v) if (!isdigit((unsigned char)ch)) return false;
    const long n = v.toInt();
    if (n < lo || n > hi) return false;
    out = (uint32_t)n;
    return true;
}

static void appendJsonString(String &out, const String &s) {
    out += '"';
    for (char ch : s) {
        if (ch == '"' || ch == '\\') out += '\\';
        out += (uint8_t)ch < 0x20 ? ' ' : ch;
    }
    out += '"';
}

static void handleState() {
    uint32_t since = strtoul(server.arg("since").c_str(), nullptr, 10);
    if (strtoul(server.arg("boot").c_str(), nullptr, 10) != gBootId) since = 0;     // ESP32 baru restart
    String out;
    out.reserve(8192);
    {
        Guard g;
        const State &s = gState;
        char buf[420];
        snprintf(buf, sizeof(buf),
                 "{\"boot\":%u,\"mode\":\"%s\",\"vhmsOn\":%s,\"running\":%s,\"done\":%u,\"total\":%u,"
                 "\"rx\":%u,\"tx\":%u,\"requests\":%u,\"answers\":%u,\"crcErrors\":%u,\"plmSent\":%u,\"plmResult\":%u,\"lastReq\":%ld,\"lines\":[",
                 gBootId, MODE_NAMES[s.mode], s.vhmsOn ? "true" : "false", s.plmRunning ? "true" : "false", s.plmDone, s.plmTotal,
                 s.rxBytes, s.txBytes, s.requests, s.answers, s.crcErrors, s.plmSent, (unsigned)s.plmResult,
                 s.reqSeen ? (long)((millis() - s.lastReqMs) / 1000) : -1L);
        out += buf;
        uint32_t last = since;
        bool first = true;
        for (const LogLine &l : gLog) {
            if (l.seq <= since) continue;
            if (out.length() > 7000) break;     // sisanya diambil pada polling berikutnya
            if (!first) out += ',';
            first = false;
            appendJsonString(out, l.text);
            last = l.seq;
        }
        out += "],\"seq\":";
        out += last;
        out += '}';
    }
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", out);
}

static void handleTime() {
    const int64_t t = strtoll(server.arg("t").c_str(), nullptr, 10);    // ms, jam lokal browser
    if (t < 1700000000000LL) return replyError(400, "waktu tidak valid");
    {
        Guard g;
        gClockOffsetMs = t - uptimeMs();
        gClockSet = true;
    }
    server.send(200, "text/plain", "ok");
}

static void handleMode() {
    const int m = findName(MODE_NAMES, server.arg("mode"));
    if (m < 0) return replyError(400, "mode tidak valid");
    enqueue({CMD_MODE, (uint8_t)m, 0, 0});
}

static void handleVhms() {
    const String on = server.arg("on");
    if (on != "0" && on != "1") return replyError(400, "parameter VHMS tidak valid");
    enqueue({CMD_VHMS_ENABLE, (uint8_t)(on == "1"), 0, 0});
}

static void handlePlmStart() {
    uint32_t count = 0, interval = 0;
    if (!numberArg("count", 1, 1000, count) || !numberArg("interval", 1, 86400, interval))
        return replyError(400, "parameter PLM tidak valid");
    bool ready, clock;
    { Guard g; ready = gState.mode == MODE_PLM && !gState.plmRunning; clock = gClockSet; }
    if (!clock) return replyError(409, "jam belum sinkron, muat ulang halaman");
    if (!ready) return replyError(409, "mode bukan PLM atau pengiriman masih berjalan");
    enqueue({CMD_PLM_START, 0, count, interval});
}

void setup() {
    Serial.begin(115200);
    gLock = xSemaphoreCreateMutex();
    gCommands = xQueueCreate(8, sizeof(Command));
    gBootId = esp_random();

    WiFi.mode(WIFI_AP);
    if (WiFi.softAP(AP_SSID))
        logLine(String("== WiFi ") + AP_SSID + ", buka http://" + WiFi.softAPIP().toString());
    else
        logLine("!! WiFi AP gagal dimulai");

    server.on("/", HTTP_GET, [] { server.send_P(200, "text/html; charset=utf-8", WEB_PAGE); });
    server.on("/api/state", HTTP_GET, handleState);
    server.on("/api/time", HTTP_POST, handleTime);
    server.on("/api/mode", HTTP_POST, handleMode);
    server.on("/api/vhms", HTTP_POST, handleVhms);
    server.on("/api/plm/start", HTTP_POST, handlePlmStart);
    server.on("/api/plm/stop", HTTP_POST, [] { enqueue({CMD_PLM_STOP, 0, 0, 0}); });
    server.onNotFound([] { replyError(404, "tidak ditemukan"); });
    server.begin();

    // Task terpisah: browser yang lambat tidak menunda jawaban VHMS
    xTaskCreatePinnedToCore(simTask, "sim", 8192, nullptr, 2, nullptr, 1);
}

void loop() {
    server.handleClient();
    delay(2);
}
