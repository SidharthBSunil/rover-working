#include <WiFi.h>
#include <WiFiUdp.h>
#include <SPI.h>
#include <MFRC522.h>

// ─────────────────────────────────────────────
//  WiFi Config
// ─────────────────────────────────────────────
const char* ssid       = "rashid";
const char* password   = "12345678";
const char* laptopIP   = "10.21.64.204";
const int   laptopPort = 5005;
const int   localPort  = 8888;

WiFiUDP udp;
char    packetBuffer[255];

// ─────────────────────────────────────────────
//  Hardware Pins
// ─────────────────────────────────────────────
#define PIR_PIN    4
#define SOUND_PIN  2
#define RESOLUTION 8

// SPI Pins
#define SCK_PIN    18
#define MOSI_PIN   19
#define MISO_PIN   21
#define SS_PIN     5
#define RST_PIN    23

// Motor driver (TB6612 / similar)
#define PWMA  13
#define AIN1  14
#define AIN2  12
#define BIN1  26
#define BIN2  25
#define PWMB  33
#define STBY  27

// ─────────────────────────────────────────────
//  RFID
// ─────────────────────────────────────────────
MFRC522 rfid(SS_PIN, RST_PIN);
byte post1UID[4] = {0xE3, 0xB2, 0x8A, 0x04};
byte post2UID[4] = {0x7E, 0x70, 0xD5, 0x05};

// ─────────────────────────────────────────────
//  State Variables
// ─────────────────────────────────────────────
unsigned long lastCommandTime    = 0;
const unsigned long CMD_TIMEOUT  = 3000;

int  targetPost = 0;
bool atPost     = false;

unsigned long lastSoundTime      = 0;
const unsigned long SOUND_COOLDOWN = 5000;

// ─────────────────────────────────────────────
//  Sound (non-blocking via FreeRTOS task)
// ─────────────────────────────────────────────
void ambulanceSoundTask(void* param) {
  Serial.println("Sound: ambulance tone starting");
  for (int f = 800; f <= 1500; f += 10) {
    ledcAttach(SOUND_PIN, f, RESOLUTION);
    ledcWrite(SOUND_PIN, 120);
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  ledcWrite(SOUND_PIN, 0);
  ledcDetach(SOUND_PIN);
  Serial.println("Sound: ambulance tone done");
  vTaskDelete(NULL);
}

void playAmbulanceSound() {
  xTaskCreate(ambulanceSoundTask, "amb_sound", 2048, NULL, 1, NULL);
}

// ─────────────────────────────────────────────
//  Motor Helpers
// ─────────────────────────────────────────────
void move(bool forward_dir, int speed) {
  atPost = false;
  digitalWrite(AIN1, forward_dir  ? HIGH : LOW);
  digitalWrite(AIN2, forward_dir  ? LOW  : HIGH);
  digitalWrite(BIN1, forward_dir  ? HIGH : LOW);
  digitalWrite(BIN2, forward_dir  ? LOW  : HIGH);
  ledcWrite(PWMA, speed);
  ledcWrite(PWMB, speed);
}

void stopMotor() {
  ledcWrite(PWMA, 0);
  ledcWrite(PWMB, 0);
  targetPost = 0;
}

// ─────────────────────────────────────────────
//  WiFi Reconnect Helper
// ─────────────────────────────────────────────
void ensureWiFi() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi lost — reconnecting...");
    WiFi.reconnect();
  }
}

// ─────────────────────────────────────────────
//  Setup
// ─────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  // GPIO
  pinMode(PIR_PIN,  INPUT);
  pinMode(AIN1,     OUTPUT);
  pinMode(AIN2,     OUTPUT);
  pinMode(BIN1,     OUTPUT);
  pinMode(BIN2,     OUTPUT);
  pinMode(STBY,     OUTPUT);
  digitalWrite(STBY, HIGH);

  // LEDC channels for motor PWM
  ledcAttach(PWMA, 5000, RESOLUTION);
  ledcAttach(PWMB, 5000, RESOLUTION);

  // RFID — SPI with custom pins
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, SS_PIN);
  rfid.PCD_Init();

  // WiFi
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected. IP: " + WiFi.localIP().toString());

  udp.begin(localPort);
  Serial.println("ESP32 Ready.");
}

// ─────────────────────────────────────────────
//  Loop
// ─────────────────────────────────────────────
void loop() {

  // ── 0. Ensure WiFi is alive ───────────────
  ensureWiFi();

  // ── 1. Receive UDP Commands ───────────────
  int packetSize = udp.parsePacket();
  if (packetSize > 0) {
    int len = udp.read(packetBuffer, 254);
    if (len > 0) {
      packetBuffer[len] = '\0';
      String cmd = String(packetBuffer);
      cmd.trim();

      Serial.println("CMD received: " + cmd);

      if (cmd == "forward") {
        targetPost      = 1;
        atPost          = false;
        lastCommandTime = millis();
        move(true, 200);
      }
      else if (cmd == "backward") {
        targetPost      = 2;
        atPost          = false;
        lastCommandTime = millis();
        move(false, 200);
      }
      else if (cmd == "stop") {
        stopMotor();
        atPost = false;
      }
    }
  }

  // ── 2. Safety Timeout ────────────────────
  if (targetPost != 0 && (millis() - lastCommandTime > CMD_TIMEOUT)) {
    Serial.println("Safety timeout — stopping motors.");
    stopMotor();
  }

  // ── 3. RFID Detection ────────────────────
  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    Serial.printf("Rfid detected");
    int scannedID = 0;
    if (memcmp(rfid.uid.uidByte, post1UID, 4) == 0) scannedID = 1;
    else if (memcmp(rfid.uid.uidByte, post2UID, 4) == 0) scannedID = 2;

    if (scannedID != 0 && scannedID == targetPost) {
      stopMotor();
      atPost = true;

      udp.beginPacket(laptopIP, laptopPort);
      udp.print(String(scannedID));
      udp.endPacket();

      Serial.printf("Arrived at Post %d. PIR now active.\n", scannedID);
    } else if (scannedID != 0) {
      Serial.printf("Scanned Post %d tag but target is %d — ignoring.\n",
                    scannedID, targetPost);
    }

    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  }

  // ── 4. PIR + Sound ───────────────────────
  if (atPost) {
    if (digitalRead(PIR_PIN) == HIGH) {
      if (millis() - lastSoundTime > SOUND_COOLDOWN) {
        lastSoundTime = millis();
        playAmbulanceSound();
      }
    }
  }
}
