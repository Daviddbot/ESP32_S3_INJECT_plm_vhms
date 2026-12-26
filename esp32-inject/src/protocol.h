// Format frame PLM dan VHMS. Tanpa ketergantungan Arduino, hasilnya harus sama
// byte demi byte dengan plm_sim.ps1 dan vhms_sim.ps1.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

typedef std::vector<uint8_t> Bytes;

// ---------- PLM (9600 8N1) ----------
struct PlmTime { int month, day, hour, minute; };

Bytes plmDummyFrame(int cycle, const PlmTime &t);   // siklus ke-0, 1, 2, ... (88.0 t, 88.7 t, ...)
bool plmHasNak(const Bytes &rx);

// ---------- VHMS (19200 8N1) ----------
class SlipDecoder {
public:
    // True bila byte ini menutup satu frame; isinya disalin ke 'frame'.
    bool push(uint8_t b, Bytes &frame);
    void reset() { buf_.clear(); esc_ = false; }
private:
    static const size_t kMaxFrame = 4096;
    Bytes buf_;
    bool esc_ = false;
};

struct VhmsRequest {
    uint16_t op = 0;                    // 0x0200, 0xC214, 0xC2E0
    uint16_t pid = 0;
    bool crcOk = false;
    std::vector<std::string> names;     // hanya untuk 0xC2E0
};

uint16_t crc16Kermit(const uint8_t *data, size_t len);
Bytes slipEncode(const Bytes &raw);
bool vhmsParse(const Bytes &frame, VhmsRequest &req);
// Jawaban lengkap (ACK + DATA). Kosong bila CRC request salah atau op tidak dikenal.
// 'unknown' = jumlah nama sensor yang tidak ada di tabel (dijawab 0).
Bytes vhmsAnswer(const VhmsRequest &req, bool badCrc, int &unknown);
