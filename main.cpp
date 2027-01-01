#include <EEPROM.h>

// === Sistem Penyiraman Otomatis ===
// Firmware v3.1 
// Author: Hanxthc X Vanny

// === Pin & Konfigurasi ===
const int sensorPin = A0;   
const int motorPin  = 7;    
const int ledMerah  = 2;    
const int ledKuning = 3;    
const int ledHijau  = 4;    

int threshold = 500;  
String mode = "auto";
const int addrThreshold = 0;  
const int addrDelay = 1; // byte 1-2 simpan delaySensor/50 (50-10200 ms)

// Buffer untuk moving average
const int sampleCount = 5;
int buffer[sampleCount];
int indexSample = 0;

// Delay setting
unsigned long lastSensor = 0;
int delaySensor = 1000;
int lastKelembaban = 0;

bool monitorAktif = false;

// pompa otomatis berhenti setelah maxSiramMs biar tanah gak banjir kalau sensor nyangkut
unsigned long pompaMulai = 0;
bool pompaNyala = false;
const unsigned long maxSiramMs = 10000;
// jeda setelah safety off sebelum pompa boleh nyala lagi
const unsigned long cooldownMs = 30000;
unsigned long cooldownSampai = 0;

// statistik penyiraman otomatis
unsigned long totalSiraman = 0;
unsigned long totalSiramMs = 0;

// hysteresis biar pompa gak kedip-kedip saat sensor goyang di sekitar threshold
const int hysteresis = 25;

void setup() {
  pinMode(motorPin, OUTPUT);
  pinMode(ledMerah, OUTPUT);
  pinMode(ledKuning, OUTPUT);
  pinMode(ledHijau, OUTPUT);

  Serial.begin(9600);

  // Animasi startup
  animasiStartup();

  // Info booting
  Serial.println("\n=====================================");
  Serial.println("   Sistem Penyiraman Otomatis");
  Serial.println("   Firmware v3.1 | Author: Hanxthc");
  Serial.println("=====================================\n");

  Serial.println("Command list:");
  Serial.println("   set <angka>         -> set threshold (1-1023)");
  Serial.println("   mode auto/on/off    -> ubah mode kerja");
  Serial.println("   monitor on/off      -> nyalain / matiin realtime print");
  Serial.println("   delay sensor <ms>   -> ubah jeda sampling sensor");
  Serial.println("   status              -> cek kondisi sekarang");
  Serial.println("   stats               -> total siraman & durasi pompa");
  Serial.println("   batas               -> liat setelan safety aktif");
  Serial.println("   reset               -> balikin threshold ke 500");
  Serial.println("   help                -> list command\n");
  Serial.println("=====================================\n");

  // Load threshold dari EEPROM
  threshold = EEPROM.read(addrThreshold) * 4; 
  if (threshold <= 0 || threshold > 1023) threshold = 500;

  // Load delay sensor dari EEPROM
  int savedDelay = (EEPROM.read(addrDelay) | (EEPROM.read(addrDelay + 1) << 8)) * 50;
  if (savedDelay >= 50) delaySensor = savedDelay;

  Serial.print(">> Threshold awal: "); Serial.println(threshold);
  Serial.print(">> Mode awal: "); Serial.println(mode);

  // Init buffer
  for (int i = 0; i < sampleCount; i++) buffer[i] = analogRead(sensorPin);
}

void loop() {
  unsigned long now = millis();

  if (now - lastSensor >= delaySensor) {
    lastSensor = now;
    lastKelembaban = bacaSensor();

    if (monitorAktif) {
      printStatus();
    }
  }

  // safety: motor ON di mode auto cuma boleh maxSiramMs, sisanya cooldown
  if (mode == "auto" && pompaNyala && millis() - pompaMulai >= maxSiramMs) {
    digitalWrite(motorPin, LOW);
    pompaNyala = false;
    cooldownSampai = millis() + cooldownMs;
    totalSiraman++;
    totalSiramMs += millis() - pompaMulai;
    Serial.println("[SAFETY] Pompa OFF, max durasi siram tercapai, cooldown 30 detik");
  } else if (mode != "auto" && pompaNyala) {
    pompaNyala = false;
  }
  // cooldown cuma relevan selama mode auto
  if (mode != "auto" && cooldownSampai != 0) cooldownSampai = 0;

  cekSerial();
}

// === Print status santai ===
void printStatus() {
  resetLED();
  Serial.print("[DATA] Sensor: ");

  // sensor -1 menandakan anomali; pastikan pompa gak nyala gara-gara nilai stale
  if (lastKelembaban < 0) {
    pompaNyala = false;
    digitalWrite(motorPin, LOW); // jangan biarin pompa nyala di mode on pas sensor error
    setStatus(ledKuning, motorPin, LOW, "[!] Sensor ngaco (anomali)");
    return;
  }

  // hitung persen kekeringan (constrain biar persen selalu 0-100)
  int persen = constrain(map(lastKelembaban, 0, 1023, 0, 100), 0, 100);
  Serial.print(lastKelembaban);
  Serial.print(" | Kering: ");
  Serial.print(persen);
  Serial.print("%");

  if (mode == "on") {
    setStatus(ledHijau, motorPin, HIGH, "[MODE] ON paksa");
  } else if (mode == "off") {
    setStatus(ledMerah, motorPin, LOW, "[MODE] OFF paksa");
  } else { // auto
    bool nyala = digitalRead(motorPin) == HIGH;
    if (millis() < cooldownSampai) nyala = false;
    else if (lastKelembaban > threshold) nyala = true;
    else if (lastKelembaban < threshold - hysteresis) nyala = false;

    if (nyala) {
      if (!pompaNyala) { pompaMulai = millis(); pompaNyala = true; }
      setStatus(ledHijau, motorPin, HIGH, "[AUTO] Kering → Motor ON");
    } else {
      pompaNyala = false;
      setStatus(ledMerah, motorPin, LOW, "[AUTO] Basah → Motor OFF");
    }
  }
}

// === Fungsi bantu ===
void resetLED() {
  digitalWrite(ledMerah, LOW);
  digitalWrite(ledKuning, LOW);
  digitalWrite(ledHijau, LOW);
}

void setStatus(int led, int motor, int motorState, String msg) {
  digitalWrite(led, HIGH);
  digitalWrite(motor, motorState);
  Serial.print(" -> ");
  Serial.println(msg);
}

void cekSerial() {
  if (Serial.available() > 0) {
    String input = Serial.readStringUntil('\n');
    input.trim();
    if (input.length() == 0) return;

    if (input.startsWith("set")) {
      int newThreshold = input.substring(4).toInt();
      if (newThreshold > 0 && newThreshold <= 1023) {
        threshold = newThreshold;
        EEPROM.write(addrThreshold, threshold / 4);
        Serial.print("[OK] Threshold diubah ke: ");
        Serial.println(threshold);
      } else {
        Serial.println("[ERR] Salah input! Gunakan: set <1-1023>");
      }
    } 
    else if (input.startsWith("mode")) {
      String newMode = input.substring(5);
      newMode.toLowerCase();
      if (newMode == "auto" || newMode == "on" || newMode == "off") {
        mode = newMode;
        Serial.print("[OK] Mode diubah ke: "); Serial.println(mode);
      } else {
        Serial.println("[ERR] Mode salah! Pilih: auto / on / off");
      }
    }
    else if (input.startsWith("monitor")) {
      String arg = input.substring(8);
      arg.toLowerCase();
      if (arg == "on") {
        monitorAktif = true;
        Serial.println("[INFO] Monitor realtime aktif");
      } else if (arg == "off") {
        monitorAktif = false;
        Serial.println("[INFO] Monitor realtime dimatiin");
      } else {
        Serial.println("[ERR] Gunakan: monitor on / off");
      }
    }
    else if (input.startsWith("delay sensor")) {
      int newDelay = input.substring(12).toInt();
      if (newDelay >= 50) {
        delaySensor = newDelay;
        EEPROM.write(addrDelay, (newDelay / 50) & 0xFF);
        EEPROM.write(addrDelay + 1, (newDelay / 50) >> 8);
        Serial.print("[OK] Delay sensor diubah ke: ");
        Serial.print(delaySensor); Serial.println(" ms");
      } else {
        Serial.println("[ERR] Minimal 50 ms biar stabil");
      }
    }
    else if (input == "status") {
      printStatus();
    }
    else if (input == "stats") {
      Serial.print("[STATS] Total siraman: ");
      Serial.print(totalSiraman);
      Serial.print(" kali | Total pompa nyala: ");
      Serial.print(totalSiramMs / 1000);
      Serial.println(" detik");
    }
    else if (input == "batas") {
      Serial.print("[INFO] Sampel: "); Serial.print(sampleCount);
      Serial.print(" | Hysteresis: "); Serial.print(hysteresis);
      Serial.print(" | Cooldown: "); Serial.print(cooldownMs / 1000);
      Serial.println(" detik");
    }
    else if (input == "reset") {
      threshold = 500;
      EEPROM.write(addrThreshold, threshold / 4);
      Serial.println("[OK] Threshold dibalikin ke default: 500");
    }
    else if (input == "help") {
      Serial.println("Command List:");
      Serial.println("   set <angka>         -> set threshold (1-1023)");
      Serial.println("   mode auto/on/off    -> ubah mode kerja");
      Serial.println("   monitor on/off      -> nyalain / matiin realtime print");
      Serial.println("   delay sensor <ms>   -> ubah jeda sampling sensor");
      Serial.println("   status              -> cek kondisi sekarang");
      Serial.println("   stats               -> total siraman & durasi pompa");
      Serial.println("   batas               -> liat setelan safety aktif");
      Serial.println("   reset               -> balikin threshold ke 500");
      Serial.println("   help                -> list command");
    }
  }
}

void animasiStartup() {
  int delayTime = 150;
  int leds[] = {ledMerah, ledKuning, ledHijau};
  for (int i = 0; i < 2; i++) {
    for (int j = 0; j < 3; j++) {
      digitalWrite(leds[j], HIGH); delay(delayTime);
      digitalWrite(leds[j], LOW);
    }
  }
  for (int j = 0; j < 3; j++) digitalWrite(leds[j], HIGH);
  delay(300);
  for (int j = 0; j < 3; j++) digitalWrite(leds[j], LOW);
}

// === Moving Average + Deteksi Anomali ===
int bacaSensor() {
  int raw = analogRead(sensorPin);
  buffer[indexSample] = raw;
  indexSample = (indexSample + 1) % sampleCount;

  long total = 0;
  for (int i = 0; i < sampleCount; i++) total += buffer[i];
  int avg = total / sampleCount;

  // deteksi anomali: bandingin raw terbaru ke rata-rata
  if (abs(raw - avg) > 300) {
    return -1;
  }

  return avg;
}
