#include "protocol.h"
#include <algorithm>
#include <ctype.h>

// ==================== PLM ====================

static uint8_t bcd(int v) { return (uint8_t)((v / 10) * 16 + v % 10); }

static void setLe16(Bytes &b, size_t off, int v) {
    b[off] = v & 0xFF;
    b[off + 1] = (v >> 8) & 0xFF;
}

Bytes plmDummyFrame(int cycle, const PlmTime &t) {
    Bytes p(39, 0);                     // record HD785 39 byte
    p[0] = 0x4C;                        // 'L'
    p[3] = bcd(t.month);
    p[4] = bcd(t.day);
    p[5] = bcd(t.hour);
    p[6] = bcd(t.minute);
    setLe16(p, 9, 880 + 7 * cycle);     // pld x10
    setLe16(p, 11, 85);                 // ett
    p[13] = 23;                         // etd
    p[14] = 41;                         // emts
    p[15] = 27;                         // eats
    setLe16(p, 16, 12);                 // est
    setLe16(p, 18, 30);                 // lt
    setLe16(p, 20, 112);                // ltt
    p[22] = 19;                         // ltd
    p[23] = 38;                         // lmts
    p[24] = 22;                         // lats
    setLe16(p, 25, 7);                  // lst
    p[27] = 9;                          // dt
    p[28] = 55;                         // ls
    setLe16(p, 29, 0);                  // cwc

    Bytes w;
    w.push_back(0x02);                  // STX
    for (uint8_t b : p) {
        if (b == 0x02 || b == 0x03 || b == 0x10) w.push_back(0x10);
        w.push_back(b);
    }
    w.push_back(0x03);                  // ETX
    uint8_t bcc = 0;
    for (uint8_t b : w) bcc ^= b;       // XOR STX..ETX, termasuk 0x10
    w.push_back(bcc);
    return w;
}

bool plmHasNak(const Bytes &rx) {
    static const uint8_t nak[] = {0x02, 0x15, 0x31, 0x03, 0x25};
    return std::search(rx.begin(), rx.end(), nak, nak + sizeof(nak)) != rx.end();
}

// ==================== VHMS ====================

struct Sensor { const char *name; int32_t value; };

// Nilai RAW int32 per nama wire
static const Sensor kSensors[] = {
    {"Live_Weight_Disp", 9150},     {"Gradient_deg", -2},       {"Vehicle_Speed", 254},      {"Standard_SMR", 12345},
    {"Retarder_F_Oil_temp", 85},    {"Hyd_oil_temp", 62},       {"Cool_Temp", 88},           {"fuel_temp_pre", 45},
    {"Eng_Oil_Temp", 96},           {"Fuel_Rail_Press", 192},   {"Blow_by_press", 3},        {"Eng_oil_press", 45},
    {"Alternator_volt_VHMS", 276},  {"contami_volt", 240},      {"Eng_Speed", 1850},         {"Key_ON", 1},
    {"TM_Shift_position", 4},       {"CM_Fuel_Rate", 6520},     {"Odometer_S", 254300},      {"Load_Count", 5321},
    {"Empty_Vehicle_Weight", 1080}, {"Calc_Weight", 9150},      {"Body_Float", 0},           {"Body_Seating_VHMS", 1},
    {"Hoist_Lever_Pos", 0},         {"Vehicle_State", 2},       {"Vehicle_State_Main", 2},   {"Retarder_ON", 0},
    {"Retarder_Pos", 0},            {"Foot_Brake_Pos", 0},      {"F_Brake_Oil_press", 120},  {"R_Brake_Oil_press", 118},
    {"TM_Oil_temp", 80},            {"TM_In_Speed", 1800},      {"TM_Out_Speed", 900},       {"Boost_temp", 55},
    {"Ambient_air_temp", 32},       {"Eng_Torque", 2500},       {"TC_Out_TRQ", 2400},        {"Exh_temp_LBF", 475},
    {"Sus_Press_FR_P", 125},        {"Sus_Press_FL_P", 126},    {"Sus_Press_RR_P", 210},     {"Sus_Press_RL_P", 208},
    {"Fuel_Injection", 123456789},  {"Eng_Run_01sec", 444420},  {"TC_Oil_temp", 85},         {"Intake_Air_Temp", 45},
    {"Boost_press", 150},           {"Atomos_press", 100},      {"Fuel_Rate_01L", 652},      {"Eng_Speed_pre", 1845},
};

// machine_info: 11 string (index 1+2 = model, 4 = serial, 9/10 = versi program)
static const char *const kInfo[] = {"HD", "HD785", "-7", "", "SIM0001", "SAA12V140E", "", "", "", "SIM-1.0", "SIM-1.0"};
static const size_t kInfoCount = sizeof(kInfo) / sizeof(kInfo[0]);

// Tidak membedakan huruf besar/kecil, sama seperti hashtable PowerShell
static bool sameName(const std::string &a, const char *b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return i == a.size() && !b[i];
}

static bool sensorValue(const std::string &name, int32_t &out) {
    for (const Sensor &s : kSensors)
        if (sameName(name, s.name)) { out = s.value; return true; }
    out = 0;
    return false;
}

uint16_t crc16Kermit(const uint8_t *data, size_t len) {
    uint16_t c = 0;
    for (size_t i = 0; i < len; i++) {
        c ^= data[i];
        for (int j = 0; j < 8; j++) c = (c & 1) ? (c >> 1) ^ 0x8408 : c >> 1;
    }
    return c ^ 0xFFFF;
}

Bytes slipEncode(const Bytes &raw) {
    Bytes w;
    w.reserve(raw.size() + 8);
    for (uint8_t b : raw) {
        if (b == 0xC0)      { w.push_back(0xDB); w.push_back(0xDC); }
        else if (b == 0xDB) { w.push_back(0xDB); w.push_back(0xDD); }
        else                w.push_back(b);
    }
    w.push_back(0xC0);                  // terminator saja, seperti controller Komatsu
    return w;
}

bool SlipDecoder::push(uint8_t b, Bytes &frame) {
    if (esc_) {
        esc_ = false;
        if (b == 0xDC)      buf_.push_back(0xC0);
        else if (b == 0xDD) buf_.push_back(0xDB);
        else                buf_.clear();       // escape rusak: buang frame
    } else if (b == 0xC0) {
        if (buf_.empty()) return false;
        frame.swap(buf_);
        buf_.clear();
        return true;
    } else if (b == 0xDB) {
        esc_ = true;
    } else {
        buf_.push_back(b);
    }
    if (buf_.size() > kMaxFrame) buf_.clear();  // derau tanpa terminator
    return false;
}

bool vhmsParse(const Bytes &f, VhmsRequest &req) {
    if (f.size() < 6) return false;
    const size_t end = f.size() - 2;            // CRC LE di dua byte terakhir
    req.op = (uint16_t)(f[0] << 8 | f[1]);
    req.pid = (uint16_t)(f[2] << 8 | f[3]);
    req.crcOk = (f[end] | f[end + 1] << 8) == crc16Kermit(f.data(), end);
    req.names.clear();
    if (req.op == 0xC2E0 && end > 14) {
        const size_t count = f[13];
        size_t start = 14;
        for (size_t i = 14; i < end && req.names.size() < count; i++) {
            if (f[i] == 0) {
                req.names.push_back(std::string(f.begin() + start, f.begin() + i));
                start = i + 1;
            }
        }
    }
    return true;
}

static Bytes newBody(uint8_t marker, uint16_t pid) {    // FF FE (ACK) / FF FF (DATA) + pkt_id BE
    Bytes b;
    b.push_back(0xFF);
    b.push_back(marker);
    b.push_back(pid >> 8);
    b.push_back(pid & 0xFF);
    return b;
}

static void appendFrame(Bytes &out, Bytes body, bool badCrc) {
    uint16_t crc = crc16Kermit(body.data(), body.size());
    if (badCrc) crc ^= 0x0101;
    body.push_back(crc & 0xFF);
    body.push_back(crc >> 8);
    const Bytes wire = slipEncode(body);
    out.insert(out.end(), wire.begin(), wire.end());
}

Bytes vhmsAnswer(const VhmsRequest &req, bool badCrc, int &unknown) {
    Bytes out;
    unknown = 0;
    if (!req.crcOk) return out;
    if (req.op != 0x0200 && req.op != 0xC214 && req.op != 0xC2E0) return out;

    appendFrame(out, newBody(0xFE, req.pid), false);

    if (req.op == 0xC214) {
        Bytes b = newBody(0xFF, req.pid);
        b.insert(b.end(), 7, 0);
        b.push_back((uint8_t)kInfoCount);
        for (const char *s : kInfo) {
            while (*s) b.push_back((uint8_t)*s++);
            b.push_back(0);
        }
        appendFrame(out, b, false);
    } else if (req.op == 0xC2E0) {
        Bytes b = newBody(0xFF, req.pid);
        b.insert(b.end(), 6, 0);
        b.push_back((uint8_t)(req.names.size() >> 8));
        b.push_back((uint8_t)(req.names.size() & 0xFF));
        for (const std::string &n : req.names) {
            int32_t v;
            if (!sensorValue(n, v)) unknown++;
            const uint32_t u = (uint32_t)v;
            b.push_back(u >> 24);
            b.push_back((u >> 16) & 0xFF);
            b.push_back((u >> 8) & 0xFF);
            b.push_back(u & 0xFF);
        }
        appendFrame(out, b, badCrc);
    }
    return out;
}
