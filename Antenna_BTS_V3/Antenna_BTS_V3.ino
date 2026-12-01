
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <AccelStepper.h>
#include <stdlib.h>
#include <string.h>

// ================= LCD 2004A I2C =================
#define LCD_ADDR 0x27
#define LCD_COLS 20
#define LCD_ROWS 4

LiquidCrystal_I2C lcd(
  LCD_ADDR,
  LCD_COLS,
  LCD_ROWS
);

// ================= KEYPAD 74C922N =================
#define PIN_A  2
#define PIN_B  3
#define PIN_C  4
#define PIN_D  5
#define PIN_DA 6
#define KEYPAD_OE 7

// ================= DM556 =================
#define STEP_PIN 8
#define DIR_PIN  9

AccelStepper stepper(
  AccelStepper::DRIVER,
  STEP_PIN,
  DIR_PIN
);

// ================= LIMIT SWITCH =================
#define LIMIT_HOME 11
#define LIMIT_MAX  12

bool maxLimitHit = false;

// ================= KONFIGURASI MEKANIK =================
const long FULL_STEPS_PER_REV = 200;
const int MICROSTEP = 8;
const float CM_PER_REV = 1.0;

const long STEPS_PER_CM =
  (long)(FULL_STEPS_PER_REV * MICROSTEP / CM_PER_REV);

// ================= BATAS POSISI =================
const int RANGE_MIN = 0;
const int RANGE_MAX = 120;

// ================= HOMING =================
bool homingDone = false;
bool homingFault = false;

const float HOMING_SPEED = 3200;
const unsigned long HOMING_TIMEOUT = 250000UL;

unsigned long homingStart = 0;

// ================= VARIABEL UTAMA =================
int currentPos = 0;
int range = 0;

bool rangeValid = false;

enum MotorState {
  IDLE,
  RUNNING
};

MotorState motorStatus = IDLE;

// ================= STOP DAN RESUME =================
bool motorStopping = false;
bool motorPaused = false;

long resumeTarget = 0;

// ================= INPUT KEYPAD =================
const byte MAX_DIGIT = 3;

char inputAngka[MAX_DIGIT + 1] = "";
byte jumlahDigit = 0;

bool siapBaca = true;

// ================= STATUS GERAK =================
enum MoveDirection {
  NO_DIRECTION,
  FORWARD,
  BACKWARD
};

MoveDirection arahGerak = NO_DIRECTION;

char statusPesan[22] = "out of range";

// ================= SERIAL MONITOR =================
int lastOE = -1;
int lastHome = -1;
int lastMax = -1;

// ================= MAPPING KEYPAD =================
char mapKey(int code) {

  switch (code) {

    case 0:  return '1';
    case 1:  return '2';
    case 2:  return '3';
    case 3:  return 'A';

    case 4:  return '4';
    case 5:  return '5';
    case 6:  return '6';
    case 7:  return 'B';

    case 8:  return '7';
    case 9:  return '8';
    case 10: return '9';
    case 11: return 'C';

    case 13: return '0';
    case 15: return 'D';

    default: return '\0';
  }
}

// ================= MONITOR PIN =================
void monitorPin() {

  int kondisiOE = digitalRead(KEYPAD_OE);
  int kondisiHome = digitalRead(LIMIT_HOME);
  int kondisiMax = digitalRead(LIMIT_MAX);

  // Tampilkan hanya jika kondisi berubah
  if (kondisiOE != lastOE ||
      kondisiHome != lastHome ||
      kondisiMax != lastMax) {

    Serial.print(F("D11 (HOME): "));
    Serial.print(kondisiHome);

    Serial.print(F(" | D12 (MAX): "));
    Serial.print(kondisiMax);

    Serial.print(F(" | D7 (OE): "));
    Serial.print(kondisiOE == HIGH ? "HIGH" : "LOW");

    Serial.print(F(" | Keypad: "));
    Serial.println(
      kondisiOE == LOW ? "ENABLED" : "DISABLED"
    );

    lastOE = kondisiOE;
    lastHome = kondisiHome;
    lastMax = kondisiMax;
  }
}

// ================= ANIMASI DISPLAY BTS =================
// Custom character HD44780 (5 x 8 pixel).
byte btsGlyph[7][8] = {
  {2,4,9,10,10,9,4,2},       // 0: gelombang kiri
  {0,4,14,14,4,4,4,4},       // 1: antena pemancar
  {8,4,18,10,10,18,4,8},     // 2: gelombang kanan
  {4,10,10,14,10,17,17,31},  // 3: rangka atas
  {0,0,1,1,2,2,4,15},        // 4: kaki kiri
  {17,31,21,21,31,21,21,31}, // 5: rangka silang
  {0,0,16,16,8,8,4,30}       // 6: kaki kanan
};

bool btsSignalOn = true;
unsigned long btsLastBlink = 0;
const unsigned long BTS_BLINK_MS = 500;

void initBTS() {
  for (byte i = 0; i < 7; i++) {
    lcd.createChar(i, btsGlyph[i]);
  }
}

void gambarBTS() {
  lcd.setCursor(17, 1);
  lcd.write((byte)0);
  lcd.write((byte)1);
  lcd.write((byte)2);
  lcd.setCursor(18, 2);
  lcd.write((byte)3);
  lcd.setCursor(17, 3);
  lcd.write((byte)4);
  lcd.write((byte)5);
  lcd.write((byte)6);
  btsSignalOn = true;
  btsLastBlink = millis();
}

void animasiBTS() {
  // Jangan kirim data animasi I2C selama homing atau motor bergerak.
  if (!homingDone || motorStatus != IDLE || motorStopping) return;
  unsigned long now = millis();
  if (now - btsLastBlink < BTS_BLINK_MS) return;
  btsLastBlink = now;
  btsSignalOn = !btsSignalOn;
  lcd.setCursor(17, 1);
  lcd.write(btsSignalOn ? (byte)0 : (byte)' ');
  lcd.setCursor(19, 1);
  lcd.write(btsSignalOn ? (byte)2 : (byte)' ');
}

// ================= LCD 2004A =================
void tampilkanLayar() {

  lcd.clear();

  // Baris pertama: judul
  lcd.setCursor(2, 0);
  lcd.print(F("ANTENNA CONTROL"));
  gambarBTS();

  // Tampilan jika homing gagal
  if (homingFault) {

    lcd.setCursor(3, 2);
    lcd.print(F("Homing failed!"));

    lcd.setCursor(2, 3);
    lcd.print(F("Keypad disabled"));

    return;
  }

  // Tampilan selama homing
  if (!homingDone) {

    lcd.setCursor(5, 2);
    lcd.print(F("Sek yaa.."));

    lcd.setCursor(2, 3);
    lcd.print(F("Keypad disabled"));

    return;
  }

  // ================= BARIS KEDUA =================
  // Current position
  lcd.setCursor(0, 1);
  lcd.print(F("Current: "));
  lcd.print(currentPos);
  lcd.print(F(" cm"));

  // ================= BARIS KETIGA =================
  // Input / target position
  lcd.setCursor(0, 2);
  lcd.print(F("Target : "));

  if (jumlahDigit > 0) {

    lcd.print(inputAngka);
    lcd.print(F(" cm"));

  } else if (rangeValid) {

    lcd.print(range);
    lcd.print(F(" cm"));

  } else {

    lcd.print(F("---"));
  }

  // ================= BARIS KEEMPAT =================
  // Status motor
  lcd.setCursor(0, 3);

  if (maxLimitHit) {

    lcd.print(F("MAX LIMIT HIT"));

  } else if (motorStopping) {

    lcd.print(F("stopping"));

  } else if (motorStatus == RUNNING) {

    if (arahGerak == FORWARD) {

      lcd.print(F("moving forward"));

    } else if (arahGerak == BACKWARD) {

      lcd.print(F("moving backward"));

    } else {

      lcd.print(F("Motor moving"));
    }

  } else if (jumlahDigit > 0) {

    int nilaiInput = atoi(inputAngka);

    if (nilaiInput < RANGE_MIN ||
        nilaiInput > RANGE_MAX) {

      lcd.print(F("out of range"));

    } else {

      lcd.print(F("valid"));
    }

  } else if (motorPaused) {

    lcd.print(F("stopped"));

  } else if (rangeValid) {

    lcd.print(F("valid"));

  } else {

    lcd.print(F("out of range"));
  }
}

// ================= PROSES HOMING =================
void prosesHoming() {

  if (homingFault) {
    return;
  }

  // HOME = HIGH
  if (digitalRead(LIMIT_HOME) == HIGH) {

    // Hentikan motor dan reset posisi
    stepper.setCurrentPosition(0);

    currentPos = 0;
    range = 0;
    rangeValid = false;

    motorStatus = IDLE;
    arahGerak = NO_DIRECTION;

    motorStopping = false;
    motorPaused = false;

    resumeTarget = 0;

    // Homing selesai
    homingDone = true;

    // Aktifkan Output Enable 74C922N
    digitalWrite(KEYPAD_OE, LOW);

    // Tunggu tombol lama dilepas jika ada
    siapBaca = (digitalRead(PIN_DA) == LOW);

    Serial.println(F("HOME = 1"));
    Serial.println(F("Homing selesai."));
    Serial.println(F("Current position: 0 cm"));
    Serial.println(F("Keypad enabled."));

    tampilkanLayar();

    return;
  }

  // Proteksi timeout homing
  if (millis() - homingStart >= HOMING_TIMEOUT) {

    stepper.setSpeed(0);

    homingFault = true;

    digitalWrite(KEYPAD_OE, HIGH);

    Serial.println(F("Homing timeout!"));

    tampilkanLayar();

    return;
  }

  // HOME = LOW
  // Motor bergerak menuju titik 0
  stepper.setSpeed(-HOMING_SPEED);
  stepper.runSpeed();
}

// ================= MAX LIMIT STOP =================
void stopMaxLimit() {

  // Simpan posisi pulse terakhir
  long posisiTerakhir = stepper.currentPosition();

  // Hentikan pulsa tanpa deselerasi
  stepper.setCurrentPosition(posisiTerakhir);

  // Simpan posisi terakhir
  currentPos = posisiTerakhir / STEPS_PER_CM;

  motorStatus = IDLE;
  arahGerak = NO_DIRECTION;

  motorStopping = false;
  motorPaused = false;

  // Batalkan target sebelumnya
  resumeTarget = posisiTerakhir;
  rangeValid = false;

  // Hapus buffer input
  jumlahDigit = 0;
  inputAngka[0] = '\0';

  maxLimitHit = true;

  strcpy(statusPesan, "MAX LIMIT HIT");

  Serial.println(F("-------------------------"));
  Serial.println(F("MAX LIMIT HIT!"));
  Serial.println(F("Motor stopped."));
  Serial.println(F("Previous target cancelled."));

  Serial.print(F("Current position: "));
  Serial.print(
    posisiTerakhir / (float)STEPS_PER_CM,
    3
  );
  Serial.println(F(" cm"));

  Serial.print(F("Current pulse: "));
  Serial.println(posisiTerakhir);

  tampilkanLayar();
}

// ================= MULAI GERAK MOTOR =================
void mulaiGerak(int target) {

  long targetSteps = (long)target * STEPS_PER_CM;

  // Blokir gerakan maju jika MAX aktif
  if (digitalRead(LIMIT_MAX) == HIGH &&
      targetSteps > stepper.currentPosition()) {

    maxLimitHit = true;
    rangeValid = false;

    Serial.println(F("MAX LIMIT ACTIVE!"));
    Serial.println(F("Forward movement blocked."));
    Serial.println(F("Enter a smaller target."));

    tampilkanLayar();

    return;
  }

  // Gerakan diperbolehkan
  maxLimitHit = false;

  range = target;
  rangeValid = true;

  motorPaused = false;
  motorStopping = false;

  long selisihPulse =
    targetSteps - stepper.currentPosition();

  Serial.println(F("-------------------------"));

  Serial.print(F("Current position: "));
  Serial.print(
    stepper.currentPosition() / (float)STEPS_PER_CM,
    3
  );
  Serial.println(F(" cm"));

  Serial.print(F("Target position: "));
  Serial.print(range);
  Serial.println(F(" cm"));

  Serial.print(F("Selisih pulse: "));
  Serial.println(selisihPulse);

  Serial.print(F("Target pulse absolut: "));
  Serial.println(targetSteps);

  if (selisihPulse > 0) {

    arahGerak = FORWARD;

    Serial.println(F("Arah: MAJU"));

  } else if (selisihPulse < 0) {

    arahGerak = BACKWARD;

    Serial.println(F("Arah: MUNDUR"));

  } else {

    arahGerak = NO_DIRECTION;

    strcpy(statusPesan, "valid");

    Serial.println(F("Posisi sudah sesuai."));

    tampilkanLayar();

    return;
  }

  resumeTarget = targetSteps;

  stepper.moveTo(targetSteps);

  motorStatus = RUNNING;

  tampilkanLayar();
}

// ================= STOP MOTOR =================
void stopMotor() {

  if (motorStatus != RUNNING || motorStopping) {
    return;
  }

  // Simpan target awal
  resumeTarget = stepper.targetPosition();

  float kecepatan = stepper.speed();

  // Stop dengan deselerasi
  stepper.stop();

  // Mencegah target STOP melewati target awal
  if (
    (kecepatan > 0 &&
     stepper.targetPosition() > resumeTarget) ||

    (kecepatan < 0 &&
     stepper.targetPosition() < resumeTarget)
  ) {

    stepper.moveTo(resumeTarget);
  }

  motorStopping = true;
}

// ================= RESUME MOTOR =================
void resumeMotor() {

  // Resume hanya jika sebelumnya di-pause
  if (motorStatus != IDLE || !motorPaused) {
    return;
  }

  // Proteksi MAX saat resume
  if (digitalRead(LIMIT_MAX) == HIGH &&
      resumeTarget > stepper.currentPosition()) {

    stopMaxLimit();

    Serial.println(F("Resume blocked by MAX limit."));

    return;
  }

  long selisihPulse =
    resumeTarget - stepper.currentPosition();

  if (selisihPulse > 0) {

    arahGerak = FORWARD;

  } else if (selisihPulse < 0) {

    arahGerak = BACKWARD;

  } else {

    motorPaused = false;

    tampilkanLayar();

    return;
  }

  maxLimitHit = false;
  motorPaused = false;
  motorStopping = false;

  jumlahDigit = 0;
  inputAngka[0] = '\0';

  rangeValid = true;

  stepper.moveTo(resumeTarget);

  motorStatus = RUNNING;

  Serial.println(F("Motor resumed."));

  tampilkanLayar();
}

// ================= PROSES TOMBOL =================
void prosesTombol(char tombol) {

  // A = STOP
  if (tombol == 'A') {

    stopMotor();

    return;
  }

  // B = RESUME
  if (tombol == 'B') {

    resumeMotor();

    return;
  }

  // Jangan menerima target baru saat motor berjalan
  if (motorStatus == RUNNING) {
    return;
  }

  // Input angka 0-9
  if (tombol >= '0' && tombol <= '9') {

    if (jumlahDigit < MAX_DIGIT) {

      inputAngka[jumlahDigit] = tombol;
      jumlahDigit++;

      inputAngka[jumlahDigit] = '\0';

      Serial.print(F("Input: "));
      Serial.println(inputAngka);

    } else {

      Serial.println(F("Maksimal 3 digit!"));
    }

    tampilkanLayar();
  }

  // C = hapus digit terakhir
  else if (tombol == 'C') {

    if (jumlahDigit > 0) {

      jumlahDigit--;
      inputAngka[jumlahDigit] = '\0';
    }

    Serial.print(F("Input: "));

    if (jumlahDigit > 0) {

      Serial.println(inputAngka);

    } else {

      Serial.println(F("(kosong)"));
    }

    tampilkanLayar();
  }

  // D = ENTER
  else if (tombol == 'D') {

    if (jumlahDigit == 0) {

      Serial.println(F("Input masih kosong!"));

      tampilkanLayar();

      return;
    }

    int nilaiInput = atoi(inputAngka);

    Serial.print(F("ANGKA FINAL: "));
    Serial.println(nilaiInput);

    // Validasi batas posisi
    if (nilaiInput < RANGE_MIN ||
        nilaiInput > RANGE_MAX) {

      rangeValid = false;

      strcpy(statusPesan, "out of range");

      Serial.println(F("out of range"));

      tampilkanLayar();

      return;
    }

    jumlahDigit = 0;
    inputAngka[0] = '\0';

    mulaiGerak(nilaiInput);
  }
}

// ================= SETUP =================
void setup() {

  // Disable keypad sejak awal
  digitalWrite(KEYPAD_OE, HIGH);
  pinMode(KEYPAD_OE, OUTPUT);

  Serial.begin(9600);

  // Konfigurasi limit switch
  pinMode(LIMIT_HOME, INPUT_PULLUP);
  pinMode(LIMIT_MAX, INPUT_PULLUP);

  // Konfigurasi keypad
  pinMode(PIN_A, INPUT);
  pinMode(PIN_B, INPUT);
  pinMode(PIN_C, INPUT);
  pinMode(PIN_D, INPUT);
  pinMode(PIN_DA, INPUT);

  // ================= INISIALISASI LCD =================
  Wire.begin();

  lcd.init();
  lcd.backlight();
  initBTS();
  lcd.clear();

  // ================= KONFIGURASI MOTOR =================
  stepper.setMaxSpeed(3200);
  stepper.setAcceleration(1000);
  stepper.setMinPulseWidth(5);

  stepper.setCurrentPosition(0);

  Serial.println(F("=== ANTENNA CONTROL ==="));
  Serial.println(F("0-9: input posisi"));
  Serial.println(F("A: STOP"));
  Serial.println(F("B: RESUME"));
  Serial.println(F("C: hapus digit"));
  Serial.println(F("D: ENTER / mulai gerak"));
  Serial.println(F("Batas posisi: 0-120 cm"));

  Serial.print(F("Pulse per cm: "));
  Serial.println(STEPS_PER_CM);

  Serial.print(F("HOME awal: "));
  Serial.println(digitalRead(LIMIT_HOME));

  Serial.print(F("MAX awal: "));
  Serial.println(digitalRead(LIMIT_MAX));

  Serial.println(F("Keypad disabled."));
  Serial.println(F("Starting homing..."));

  tampilkanLayar();

  homingStart = millis();
}

// ================= LOOP =================
void loop() {

  // ================= HOMING =================
  if (!homingDone) {

    prosesHoming();

    monitorPin();
    animasiBTS();

    return;
  }

  // ================= MAX LIMIT PROTECTION =================
  // Prioritaskan limit switch sebelum motor dan serial
  if (motorStatus == RUNNING &&
      arahGerak == FORWARD &&
      digitalRead(LIMIT_MAX) == HIGH) {

    stopMaxLimit();

    monitorPin();

    return;
  }

  // ================= MOTOR NORMAL =================
  if (motorStatus == RUNNING) {

    stepper.run();

    // Periksa apakah motor sudah berhenti
    if (stepper.distanceToGo() == 0) {

      currentPos =
        stepper.currentPosition() / STEPS_PER_CM;

      motorStatus = IDLE;
      arahGerak = NO_DIRECTION;

      if (motorStopping) {

        motorPaused =
          stepper.currentPosition() != resumeTarget;

        motorStopping = false;

      } else {

        motorPaused = false;
      }

      if (motorPaused) {

        strcpy(statusPesan, "stopped");

        Serial.println(F("Motor stopped."));

      } else {

        strcpy(statusPesan, "valid");

        Serial.println(F("Motor selesai bergerak."));
      }

      Serial.print(F("Current position baru: "));

      Serial.print(
        stepper.currentPosition() /
        (float)STEPS_PER_CM,
        3
      );

      Serial.println(F(" cm"));

      Serial.print(F("Current pulse: "));
      Serial.println(stepper.currentPosition());

      tampilkanLayar();
    }
  }

  // ================= MONITOR PIN =================
  monitorPin();

  // ================= PEMBACAAN KEYPAD =================
  if (siapBaca && digitalRead(PIN_DA) == HIGH) {

    delay(2);

    int a = digitalRead(PIN_A);
    int b = digitalRead(PIN_B);
    int c = digitalRead(PIN_C);
    int d = digitalRead(PIN_D);

    int code =
      a | (b << 1) | (c << 2) | (d << 3);

    char tombol = mapKey(code);

    if (tombol != '\0') {

      Serial.print(F("Tombol: "));
      Serial.println(tombol);

      prosesTombol(tombol);
    }

    siapBaca = false;
  }

  // Tunggu tombol dilepas
  if (!siapBaca && digitalRead(PIN_DA) == LOW) {

    siapBaca = true;
  }

  // Animasi display saja, tanpa delay tambahan.
  animasiBTS();
}
