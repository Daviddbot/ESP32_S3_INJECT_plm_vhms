# Simulator PLM dan VHMS

Dua script PowerShell untuk menguji perangkat OFA-PRO-V4-HD785 di meja uji. PC berperan sebagai controller PLM atau VHMS.

| Script | Konektor perangkat | Serial | Cara kerja |
|---|---|---|---|
| `plm_sim.ps1` | RS232-1 | 9600 8N1 | Mengirim data siklus muatan, lalu selesai sendiri |
| `vhms_sim.ps1` | RS232-2 | 19200 8N1 | Menjawab request perangkat sampai dihentikan dengan Ctrl+C |

> **Perhatian:** data yang dikirim adalah data dummy (muatan mulai 88,0 t, serial `SIM0001`). Jika perangkat online, data ini bisa masuk ke server. Gunakan server uji atau putuskan koneksi internet perangkat. Skenario `BadBcc`, `Truncated` dan `Duplicate` juga mengirim frame valid.

## Persiapan

1. Sambungkan adaptor USB-RS232 ke konektor yang akan diuji. TX dan RX bersilang, GND tersambung. Jangan sambungkan adaptor TTL 3,3/5 V langsung ke RS232.
2. Tutup aplikasi lain yang memakai port yang sama.
3. Buka PowerShell dan masuk ke folder ini:

   ```powershell
   cd C:\path\ke\folder-ini
   ```

4. Cek nomor port:

   ```powershell
   [System.IO.Ports.SerialPort]::GetPortNames()
   ```

Contoh di bawah memakai **COM7** untuk simulator dan **COM3** untuk log ESP. Sesuaikan dengan PC Anda. Parameter `-Port` wajib diisi jika port Anda bukan COM5 (default script).

Dengan satu adaptor, PLM dan VHMS diuji bergantian: pindahkan kabel antara RS232-1 dan RS232-2.

## Menguji PLM (RS232-1)

Tes koneksi, jalankan ini lebih dulu:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\plm_sim.ps1 -Port COM7 -Count 1 -Scenario BadBcc
```

Hasil yang benar: `NAK diterima (BCC salah): OK`.

Kirim 3 siklus muatan dengan jeda 60 detik:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\plm_sim.ps1 -Port COM7 -Count 3 -IntervalSec 60
```

| Parameter | Default | Keterangan |
|---|---|---|
| `-Port` | `COM5` | Port serial |
| `-Count` | `3` | Jumlah siklus |
| `-IntervalSec` | `60` | Jeda antarsiklus (detik) |
| `-Scenario` | `Normal` | Lihat tabel berikut |

| Skenario | Yang dikirim | Hasil yang diharapkan |
|---|---|---|
| `Normal` | Frame valid | Tidak ada NAK |
| `BadBcc` | Frame dengan BCC salah, lalu frame valid | NAK untuk frame pertama |
| `Truncated` | Frame terputus, lalu frame valid | NAK untuk frame pertama |
| `Duplicate` | Frame valid yang sama dua kali | Frame kedua diabaikan perangkat |

Pada skenario `Normal`, kabel lepas terlihat sama dengan sukses karena perangkat hanya membalas jika ada kesalahan. Karena itu, pastikan tes `BadBcc` lolos dulu.

## Menguji VHMS (RS232-2)

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\vhms_sim.ps1 -Port COM7
```

Tunggu 1-2 menit. Hasil yang benar: muncul `RX C2 14 ... crcOk=True`, lalu `RX C2 E0 ...` berulang. Tekan Ctrl+C untuk berhenti.

Contoh berhenti menjawab setelah 60 detik:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\vhms_sim.ps1 -Port COM7 -Scenario StopAfter -StopAfterSec 60
```

| Parameter | Default | Keterangan |
|---|---|---|
| `-Port` | `COM5` | Port serial |
| `-Scenario` | `Normal` | Lihat tabel berikut |
| `-StopAfterSec` | `60` | Hanya untuk skenario `StopAfter` |

| Skenario | Perilaku simulator |
|---|---|
| `Normal` | Menjawab semua request |
| `Silent` | Menampilkan request, tetapi tidak menjawab |
| `BadCrc` | Mengirim data sensor dengan CRC salah |
| `StopAfter` | Menjawab normal, lalu diam setelah `-StopAfterSec` detik |

## Melihat log ESP

Jalankan di terminal kedua **sebelum** memulai simulator, dan hentikan dengan Ctrl+C. Perintah ini tidak mengirim data, tetapi ESP bisa restart saat port COM3 dibuka. Jika itu terjadi, tunggu sekitar 1 menit sampai perangkat siap. Penghitung diagnostik mulai lagi dari 0.

```powershell
$c = New-Object System.IO.Ports.SerialPort COM3,115200
$c.Open()
try { while($true){ try { $l=$c.ReadLine() } catch { break }; if($l -match 'plm|vhms|publish stats'){ $l } } } finally { $c.Close() }
```

| Log | Arti |
|---|---|
| `ofa_plm: frame failed BCC` | Frame rusak terdeteksi. Normal saat tes `BadBcc` |
| `ofa_vhms: C2 14 attempt x/5: no response` | VHMS belum menjawab |
| `publish stats: ...` | Jumlah data yang sudah dikirim. Muncul berkala |

## Membaca hasil diagnostik perangkat

Arti field disimpulkan dari namanya dan hasil uji, bukan dari dokumentasi firmware.

| Bagian | Normal | Bermasalah |
|---|---|---|
| `RS232_1` (PLM) | `status: ok`, `cycle_id` naik setelah data valid dikirim | `cycle_id` tidak berubah |
| `RS232_2` (VHMS) | `ok` dan `bytes_rx` terus naik | `status: Not Connect`, `timeouts` terus naik |

## Alternatif: simulator ESP32 dengan web server

Folder `esp32-inject` berisi proyek PlatformIO yang menggantikan PC sebagai simulator. Data dummy dan format frame-nya sama dengan kedua script di atas. ESP32 ini adalah papan **terpisah** dari perangkat OFA-PRO yang diuji.

### Sambungan

Diperlukan modul RS232 (misalnya MAX3232, supply 3,3 V). Jangan sambungkan pin ESP32 langsung ke RS232.

| Papan | Environment | Pin RX ESP32 (dari output modul) | Pin TX ESP32 (ke input modul) |
|---|---|---|---|
| ESP32 biasa | `esp32dev` | GPIO16 | GPIO17 |
| ESP32-S3 | `esp32s3` | GPIO18 | GPIO17 |

Sisi RS232 modul ke perangkat: TX dan RX bersilang, GND tersambung. Hanya ada satu port RS232, jadi pindahkan kabel ke RS232-2 untuk VHMS atau RS232-1 untuk PLM. Pin bisa diganti di `esp32-inject\platformio.ini`.

### Upload

Cek port dulu, dan pastikan port itu milik ESP32 simulator, **bukan perangkat yang diuji**. Salah port akan menimpa firmware perangkat.

```powershell
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
& $pio device list
& $pio run -d .\esp32-inject -e esp32dev -t upload --upload-port COMx
```

Ganti `COMx` dengan port yang benar. Untuk ESP32-S3, ganti `esp32dev` dengan `esp32s3`. Tanpa port, upload sengaja gagal.

### Pemakaian

1. Sambungkan HP atau laptop ke WiFi `HD785-INJECT` (tanpa password). Siapa pun di sekitar alat bisa membuka halaman ini, jadi matikan ESP32 jika tidak dipakai.
2. Buka `http://192.168.4.1`.
3. Pilih menu:
   - **VHMS** (default setiap kali menyala): data dikirim otomatis setiap kali perangkat meminta. Tombol **Hentikan inject** membuat simulator diam.
   - **PLM**: isi jumlah siklus dan jeda, lalu tekan **Inject data**. Sebelum setiap siklus, simulator mengirim satu frame uji yang sengaja rusak untuk memastikan perangkat menjawab. Log perangkat akan mencatat `frame failed BCC` satu kali per siklus, dan itu normal.
4. Lihat hasilnya di serial monitor:

| Pesan | Arti |
|---|---|
| `OK BERHASIL: machine_info diterima perangkat, VHMS terhubung` | VHMS tersambung |
| `OK 52 data sensor terkirim` | Request data sensor sudah dijawab (jumlah mengikuti permintaan perangkat) |
| `OK BERHASIL: siklus 1, muatan 88.0 t diterima perangkat` | Data PLM diterima |
| `!! GAGAL: perangkat tidak menjawab` | Data PLM tidak dikirim. Cek kabel RS232-1, TX/RX, GND |

Serial monitor di halaman web menampilkan data masuk dan keluar dalam hex. Log yang sama keluar lewat USB pada 115200 baud. Jam untuk data PLM diambil dari browser saat halaman dibuka.

## Mengatasi masalah

| Gejala | Solusi |
|---|---|
| `running scripts is disabled on this system` | Pakai perintah lengkap dengan `-ExecutionPolicy Bypass` seperti contoh di atas |
| `Access to the port 'COM7' is denied` | Port sedang dipakai. Tutup simulator atau serial monitor lain |
| `The port 'COM7' does not exist` | Cek nomor port dan sambungan USB |
| PLM: `tidak ada NAK` pada tes `BadBcc` | Cek kabel ada di RS232-1, TX/RX, GND, dan level RS232 |
| VHMS: tidak ada baris `RX` | Cek kabel ada di RS232-2, TX/RX, GND, dan level RS232 |
| VHMS: `crcOk=False` | Data rusak di jalan. Cek GND dan kualitas kabel |
