/*
 * Generator Sinyal Sinus Mini — ESP32 + DAC MCP4725 + OLED SSD1306
 * ================================================================
 * ESP32 menghitung titik-titik sinus dari tabel (lookup table),
 * lalu mengirim tiap titik ke DAC MCP4725 lewat I2C. MCP4725 mengubah
 * angka 12-bit itu menjadi tegangan 0–5 V, sehingga keluar gelombang
 * sinus di pin VOUT. OLED menampilkan frekuensi, amplitudo, dan bentuk
 * gelombang. Potensiometer 1 mengatur frekuensi, potensiometer 2
 * mengatur amplitudo, tombol menghidupkan/mematikan output.
 *
 * BATAS FREKUENSI (jujur, dari datasheet — jangan dilanggar):
 * MCP4725 mode fast I2C 400 kHz butuh ~75 mikrodetik per tulis
 * (alamat + 2 byte data = 27 pulsa SCL). Jadi laju sampel maks
 * ~13 kHz. Dengan tabel 32 titik, frekuensi sinus bersih maks
 * ~400 Hz (13.000 / 32). Rentang pot dibatasi 20–300 Hz supaya
 * masih ada margin. Di atas itu bentuk gelombang mulai berundak
 * karena I2C tidak sanggup mengejar — bukan salah kode.
 *
 * CATATAN OLED: satu kali display() mengirim 1024 byte lewat bus I2C
 * yang sama (~25 ms di 400 kHz), jadi output sinus berhenti sebentar
 * tiap OLED diperbarui. Karena itu OLED hanya diperbarui tiap 300 ms.
 *
 * Wiring (lihat schematic.png):
 *   MCP4725 SDA -> GPIO21, SCL -> GPIO22, VCC -> 5V (VIN), GND -> GND
 *   OLED SDA -> GPIO21, SCL -> GPIO22 (bus I2C yang sama), VCC -> 3V3
 *   Pot frekuensi (10k) wiper -> GPIO34, ujung ke 3V3 dan GND
 *   Pot amplitudo (10k) wiper -> GPIO35, ujung ke 3V3 dan GND
 *   Tombol -> GPIO27 ke GND (INPUT_PULLUP)
 *   MCP4725 VOUT -> osiloskop / beban (jangan hubung singkat ke GND)
 *
 * Pustaka: Wire (bawaan), Adafruit_GFX + Adafruit_SSD1306 (terinstal).
 * MCP4725 ditulis langsung lewat Wire — tidak perlu pustaka tambahan.
 * Terverifikasi compile: arduino-cli 1.6.0, ESP32 core 4.0.0.
 */

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <math.h>

// ---------------- Konfigurasi pin ----------------
const uint8_t PIN_POT_FREKUENSI = 34;  // ADC1, wiper pot frekuensi
const uint8_t PIN_POT_AMPLITUDO = 35;  // ADC1, wiper pot amplitudo
const uint8_t PIN_TOMBOL        = 27;  // tombol ON/OFF, ke GND
const uint8_t PIN_I2C_SDA       = 21;  // bus I2C (bawaan ESP32)
const uint8_t PIN_I2C_SCL       = 22;  // bus I2C (bawaan ESP32)

// ---------------- Konfigurasi MCP4725 (datasheet) ----------------
const uint8_t ALAMAT_MCP4725   = 0x60;  // A0 ke GND (0x61 bila A0 ke VDD)
const uint16_t NILAI_DAC_MAKS  = 4095;  // DAC 12-bit: 0–4095
const uint16_t NILAI_TENGAH    = 2047;  // tengah skala = 2,5 V (VDD 5 V)
const uint32_t I2C_CLOCK_HZ    = 400000;  // mode fast, maks datasheet

// ---------------- Konfigurasi OLED SSD1306 ----------------
const uint8_t ALAMAT_OLED      = 0x3C;  // alamat I2C OLED 128x64
const uint8_t LEBAR_OLED       = 128;
const uint8_t TINGGI_OLED      = 64;

// ---------------- Konfigurasi generator ----------------
const uint8_t JUMLAH_TITIK_LUT = 32;    // titik sinus per periode
const uint16_t FREKUENSI_MIN_HZ = 20;   // batas bawah pot frekuensi
const uint16_t FREKUENSI_MAKS_HZ = 300; // batas atas (lihat catatan I2C)
const uint16_t AMPLITUDO_MIN_PERSEN = 0;
const uint16_t AMPLITUDO_MAKS_PERSEN = 100;

// ---------------- Interval waktu ----------------
const uint32_t INTERVAL_OLED_MS   = 300;  // perbarui OLED tiap 300 ms
const uint32_t INTERVAL_SERIAL_MS = 500;  // lapor Serial tiap 500 ms
const uint32_t DEBOUNCE_TOMBOL_MS = 50;   // debounce tombol

// ---------------- Variabel global ----------------
uint16_t tabelSinus[JUMLAH_TITIK_LUT];  // isi tabel: 0–4095
uint8_t indeksTitik = 0;                // posisi sekarang di tabel
uint16_t frekuensiHz = 100;             // frekuensi yang diminta (Hz)
uint16_t amplitudoPersen = 75;          // amplitudo (0–100 %)
bool outputAktif = true;                // tombol ON/OFF
uint32_t waktuSampelTerakhirUs = 0;     // micros() sampel DAC terakhir
uint32_t waktuOledTerakhirMs = 0;       // millis() update OLED terakhir
uint32_t waktuSerialTerakhirMs = 0;     // millis() laporan Serial terakhir
bool statusTombolTerakhir = HIGH;       // untuk debounce
uint32_t waktuTombolBerubahMs = 0;

Adafruit_SSD1306 oled(LEBAR_OLED, TINGGI_OLED, &Wire, -1);

// Isi tabel sinus: nilai 0–4095, satu periode penuh.
void isiTabelSinus() {
  for (uint8_t i = 0; i < JUMLAH_TITIK_LUT; i++) {
    float sudut = (2.0 * PI * i) / JUMLAH_TITIK_LUT;
    float nilai = (sin(sudut) + 1.0) / 2.0 * NILAI_DAC_MAKS;
    tabelSinus[i] = (uint16_t)(nilai + 0.5);
  }
}

// Tulis satu nilai 12-bit ke MCP4725 (fast mode: 2 byte data).
// Byte 1: bit C2 C1 = 0 0, lalu D11–D8. Byte 2: D7–D0.
void tulisDAC(uint16_t nilai) {
  Wire.beginTransmission(ALAMAT_MCP4725);
  Wire.write((nilai >> 8) & 0x0F);
  Wire.write(nilai & 0xFF);
  Wire.endTransmission();
}

// Skala titik tabel menurut amplitudo: 0% = garis tengah, 100% = penuh.
uint16_t skalaAmplitudo(uint16_t nilaiTabel) {
  int32_t selisih = (int32_t)nilaiTabel - (int32_t)NILAI_TENGAH;
  int32_t hasil = (int32_t)NILAI_TENGAH + selisih * amplitudoPersen / 100;
  return (uint16_t)hasil;
}

// Baca pot frekuensi (ADC 0–4095) lalu petakan ke 20–300 Hz.
uint16_t bacaFrekuensi() {
  int adc = analogRead(PIN_POT_FREKUENSI);
  return (uint16_t)map(adc, 0, 4095, FREKUENSI_MIN_HZ, FREKUENSI_MAKS_HZ);
}

// Baca pot amplitudo (ADC 0–4095) lalu petakan ke 0–100 %.
uint16_t bacaAmplitudo() {
  int adc = analogRead(PIN_POT_AMPLITUDO);
  return (uint16_t)map(adc, 0, 4095, AMPLITUDO_MIN_PERSEN, AMPLITUDO_MAKS_PERSEN);
}

// Tombol ditekan (LOW) -> balikkan output, dengan debounce 50 ms.
void tanganiTombol() {
  bool status = digitalRead(PIN_TOMBOL);
  if (status != statusTombolTerakhir) {
    waktuTombolBerubahMs = millis();
    statusTombolTerakhir = status;
  }
  if (millis() - waktuTombolBerubahMs > DEBOUNCE_TOMBOL_MS && status == LOW) {
    // Tunggu tombol dilepas supaya satu tekan = satu kali balik.
    while (digitalRead(PIN_TOMBOL) == LOW) {
      delay(10);
    }
    outputAktif = !outputAktif;
    if (!outputAktif) {
      tulisDAC(0);  // output mati = 0 V
    }
    waktuTombolBerubahMs = millis();
  }
}

// Gambar frekuensi, amplitudo, status, dan bentuk gelombang di OLED.
void tampilkanOLED() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);

  // Baris 1: frekuensi besar.
  oled.setTextSize(2);
  oled.setCursor(0, 0);
  oled.print(frekuensiHz);
  oled.print(" Hz");

  // Baris 2: amplitudo + status output.
  oled.setTextSize(1);
  oled.setCursor(0, 18);
  oled.print("AMP ");
  oled.print(amplitudoPersen);
  oled.print("%  ");
  oled.print(outputAktif ? "ON" : "OFF");

  // Bawah: gambar gelombang sinus dari tabel (diskala amplitudo).
  const uint8_t yTengah = 47;
  const uint8_t tinggiGelombang = 15;
  oled.drawLine(0, yTengah, LEBAR_OLED - 1, yTengah, SSD1306_WHITE);
  for (uint8_t x = 0; x < LEBAR_OLED; x++) {
    uint8_t indeks = (uint32_t)x * JUMLAH_TITIK_LUT / LEBAR_OLED;
    uint16_t nilai = skalaAmplitudo(tabelSinus[indeks]);
    int32_t y = yTengah - (int32_t)((int32_t)nilai - (int32_t)NILAI_TENGAH)
                  * tinggiGelombang / (int32_t)NILAI_TENGAH;
    oled.drawPixel(x, (uint8_t)y, SSD1306_WHITE);
  }
  oled.display();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_TOMBOL, INPUT_PULLUP);
  analogReadResolution(12);  // ADC ESP32 12-bit (0–4095)

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(I2C_CLOCK_HZ);

  isiTabelSinus();

  if (!oled.begin(SSD1306_SWITCHCAPVCC, ALAMAT_OLED)) {
    Serial.println("OLED tidak ditemukan di 0x3C, cek wiring I2C!");
    while (true) {
      delay(100);
    }
  }
  oled.clearDisplay();
  oled.display();

  Serial.println("Generator sinus siap: putar pot frekuensi 20-300 Hz.");
}

void loop() {
  tanganiTombol();
  frekuensiHz = bacaFrekuensi();
  amplitudoPersen = bacaAmplitudo();

  // Kirim satu titik tiap periode sampel = 1 / (frekuensi x 32 titik).
  // Di 300 Hz periodenya 104 mikrodetik — masih di atas waktu tulis I2C
  // (~75 mikrodetik), jadi frekuensi yang tampil = frekuensi sebenarnya.
  uint32_t periodeSampelUs = 1000000UL / ((uint32_t)frekuensiHz * JUMLAH_TITIK_LUT);
  uint32_t sekarangUs = micros();
  if (outputAktif && sekarangUs - waktuSampelTerakhirUs >= periodeSampelUs) {
    waktuSampelTerakhirUs = sekarangUs;
    tulisDAC(skalaAmplitudo(tabelSinus[indeksTitik]));
    indeksTitik = (indeksTitik + 1) % JUMLAH_TITIK_LUT;
  }

  uint32_t sekarangMs = millis();
  if (sekarangMs - waktuOledTerakhirMs >= INTERVAL_OLED_MS) {
    waktuOledTerakhirMs = sekarangMs;
    tampilkanOLED();
  }
  if (sekarangMs - waktuSerialTerakhirMs >= INTERVAL_SERIAL_MS) {
    waktuSerialTerakhirMs = sekarangMs;
    Serial.print("FREQ ");
    Serial.print(frekuensiHz);
    Serial.print(" Hz  AMP ");
    Serial.print(amplitudoPersen);
    Serial.print("%  OUT ");
    Serial.println(outputAktif ? "ON" : "OFF");
  }
}
