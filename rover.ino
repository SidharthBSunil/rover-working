#include <WiFi.h>
#include <WiFiUdp.h>
#include <SPI.h>
#include <MFRC522.h>

// --- WiFi CONFIG ---
const char* ssid = "rashid";
const char* password = "12345678";
const char* laptopIP = "10.196.229.204"; 
const int laptopPort = 5005;
const int localPort = 8888;

WiFiUDP udp;
char packetBuffer[255];

// --- MOTOR PINS ---
#define PWMA 13
#define AIN1 14
#define AIN2 12
#define BIN1 26
#define BIN2 25
#define PWMB 33
#define STBY 27

// --- RFID PINS ---
#define SS_PIN 5
#define RST_PIN 23
MFRC522 rfid(SS_PIN, RST_PIN);

byte post1UID[4] = {0xE3, 0xB2, 0x8A, 0x04};
byte post2UID[4] = {0x7E, 0x70, 0xD5, 0x05};

// REFINED MOVE FUNCTION
void move(bool forward_dir, int speed) {
  digitalWrite(STBY, HIGH); // Ensure driver is awake
  
  // Set Direction for Motor A
  digitalWrite(AIN1, forward_dir);
  digitalWrite(AIN2, !forward_dir);
  
  // Set Direction for Motor B
  digitalWrite(BIN1, forward_dir);
  digitalWrite(BIN2, !forward_dir);

  // Apply Speed
  analogWrite(PWMA, speed);
  analogWrite(PWMB, speed);
  
  Serial.print("Motors moving ");
  Serial.println(forward_dir ? "FORWARD" : "BACKWARD");
}

void stopMotor() {
  analogWrite(PWMA, 0);
  analogWrite(PWMB, 0);
  // Optional: digitalWrite(STBY, LOW); // Put driver to sleep
  Serial.println("Motors STOPPED");
}

void setup() {
  Serial.begin(115200);
  
  // Motor Setup
  pinMode(PWMA, OUTPUT); pinMode(AIN1, OUTPUT); pinMode(AIN2, OUTPUT);
  pinMode(PWMB, OUTPUT); pinMode(BIN1, OUTPUT); pinMode(BIN2, OUTPUT);
  pinMode(STBY, OUTPUT); 
  
  // Initial state
  stopMotor();

  // RFID Setup
  SPI.begin(18, 21, 19, 5); 
  rfid.PCD_Init();

  // WiFi Setup
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) { 
    delay(500); 
    Serial.print("."); 
  }
  Serial.println("\nWiFi Connected: " + WiFi.localIP().toString());
  udp.begin(localPort);
}

void loop() {
  int packetSize = udp.parsePacket();
  if (packetSize) {
    int len = udp.read(packetBuffer, 255);
    if (len > 0) packetBuffer[len] = 0;
    String cmd = String(packetBuffer);

    if (cmd == "led1on") {
      move(true, 250); // Increased speed to 250 for testing
    } 
    else if (cmd == "led2on") {
      move(false, 250); 
    } 
    else if (cmd == "alloff") {
      stopMotor();
    }
  }

  // RFID Logic
  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    String msg = "";
    if (memcmp(rfid.uid.uidByte, post1UID, 4) == 0) msg = "1";
    else if (memcmp(rfid.uid.uidByte, post2UID, 4) == 0) msg = "2";

    if (msg != "") {
      udp.beginPacket(laptopIP, laptopPort);
      udp.print(msg);
      udp.endPacket();
      stopMotor(); 
    }
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  }
}
