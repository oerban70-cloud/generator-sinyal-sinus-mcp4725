# Generator Sinyal Sinus Mini — ESP32 + DAC MCP4725 + OLED

Alat kecil yang membuat sinyal sinus sendiri. ESP32 menghitung titik-titik
sinus dari tabel, lalu mengirim tiap titik ke DAC MCP4725 lewat I2C.
MCP4725 mengubah angka 12-bit itu menjadi tegangan 0–5 V, sehingga keluar
gelombang sinus di pin VOUT — bisa dilihat di osiloskop. OLED menampilkan
frekuensi, amplitudo, dan bentuk gelombangnya. Potensiometer 1 mengatur
frekuensi (20–300 Hz), potensiometer 2 mengatur amplitudo (0–100%),
tombol menghidupkan/mematikan output.

Video penjelasan (60 detik):
https://youtube.com/shorts/-1Q18yf9O54

## Komponen

| Bagian | Keterangan |
|---|---|
| ESP32 DevKit | Otak alat |
| MCP4725 | DAC 12-bit, I2C alamat 0x60 (A0 ke GND) |
| OLED SSD1306 128x64 | Tampil frekuensi + gelombang, I2C alamat 0x3C |
| Potensiometer 10 kΩ (2x) | Frekuensi dan amplitudo |
| Tombol | ON/OFF output (INPUT_PULLUP) |
| Osiloskop / beban | Ukur VOUT (jangan hubung singkat ke GND) |

## Wiring

| Dari | Ke |
|---|---|
| MCP4725 SDA | ESP32 GPIO21 |
| MCP4725 SCL | ESP32 GPIO22 |
| MCP4725 VCC | ESP32 VIN 5V (VDD 5 V = output 0–5 V) |
| OLED SDA / SCL | Bus I2C yang sama (GPIO21 / GPIO22) |
| OLED VCC | ESP32 3V3 |
| Pot frekuensi wiper | ESP32 GPIO34 (ujung ke 3V3 dan GND) |
| Pot amplitudo wiper | ESP32 GPIO35 (ujung ke 3V3 dan GND) |
| Tombol | ESP32 GPIO27 → GND |
| MCP4725 VOUT | Osiloskop / beban |
| Semua GND | Digabung |

Skema lengkap: [schematic.png](schematic.png)

## Cara kerja

1. Sketch mengisi tabel sinus 32 titik (nilai 0–4095) sekali di `setup()`.
2. Tiap periode sampel (1 dibagi frekuensi kali 32 titik), ESP32 mengirim
   satu titik ke MCP4725 lewat I2C (fast mode, 2 byte data).
3. MCP4725 mengubah angka itu menjadi tegangan; 32 titik berurutan membentuk
   satu periode sinus di VOUT.
4. Pot frekuensi dibaca lewat ADC (0–4095) lalu dipetakan ke 20–300 Hz;
   pot amplitudo dipetakan ke 0–100% (0% = garis tengah 2,5 V).
5. OLED diperbarui tiap 300 ms: frekuensi besar, amplitudo + status ON/OFF,
   dan gambar gelombang dari tabel.
6. Tekan tombol → output mati (VOUT = 0 V); tekan lagi → output hidup.

## Batas frekuensi (jujur, dari datasheet)

MCP4725 mode fast I2C 400 kHz butuh ~75 mikrodetik per tulis (alamat +
2 byte data = 27 pulsa SCL), jadi laju sampel maks ~13 kHz. Dengan tabel
32 titik, frekuensi sinus bersih maks ~400 Hz (13.000 / 32). Rentang pot
dibatasi 20–300 Hz supaya masih ada margin. Di atas itu gelombang mulai
berundak karena I2C tidak sanggup mengejar — bukan salah kode. Jangan
percaya klaim generator MCP4725 yang bilang bisa 10 kHz lewat I2C 400 kHz.

Catatan OLED: satu kali `display()` mengirim 1024 byte lewat bus I2C yang
sama (~25 ms di 400 kHz), jadi output sinus berhenti sebentar tiap OLED
diperbarui. Karena itu OLED hanya diperbarui tiap 300 ms.

## Konfigurasi

Semua konfigurasi ada di atas sketch (`GeneratorSinyalSinus.ino`):
pin pot/tombol, alamat I2C MCP4725 (0x60) dan OLED (0x3C), jumlah titik
tabel (32), rentang frekuensi (20–300 Hz), interval update OLED (300 ms).
MCP4725 ditulis langsung lewat `Wire` — tidak perlu pustaka tambahan.

## Verifikasi compile

Terverifikasi compile dengan arduino-cli 1.6.0, ESP32 core 4.0.0,
board esp32:esp32:esp32:

- Sketch memakai 339.901 byte (25%) dari program storage (maks 1.310.720 byte)
- Variabel global memakai 24.968 byte (7%) dari dynamic memory (maks 327.680 byte)

## Pustaka

- `Wire` (bawaan Arduino)
- Adafruit GFX Library 2.0.0 + Adafruit SSD1306 2.5.18 + Adafruit BusIO 1.17.4
  (folder library ada di `libraries/`, format ZIP)
