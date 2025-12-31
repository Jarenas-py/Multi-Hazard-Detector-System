// ==========================================
// IMPORTANT: BLYNK CONFIG MUST BE AT THE VERY TOP
// ==========================================
#define BLYNK_TEMPLATE_ID //Enter BLYNK Template ID
#define BLYNK_TEMPLATE_NAME //Enter BLYNK Template Name
#define BLYNK_AUTH_TOKEN //Enter BLynk Auth Token
#define BLYNK_PRINT Serial

// ==========================================
// LIBRARIES
// ==========================================
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h> 
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include "DHT.h"
#include <Wire.h>
#include <MPU6050.h>
#include <BlynkSimpleEsp32.h>

// ==========================================
// CONFIGURATION
// ==========================================

// --- WiFi ---
#define WIFI_SSID //Enter your wifi or data ssid
#define WIFI_PASS //Enter your wifi or data password

// --- Telegram ---
#define BOT_TOKEN //Enter your Telegram Chatbot Token  
#define CHAT_ID   //Enter your Telegram Chat ID

// --- Pins ---
#define MQ2_PIN 34  
#define DHTPIN 4    
#define DHTTYPE DHT11

// CHANGED PIR TO PIN 33 TO AVOID CONFLICT WITH MQ2
const int pirPin = 33; 
const int ledPin = 2; // Onboard LED

// --- MPU6050 Thresholds ---
#define MIN_THRESHOLD 0.05
#define MAG_VPIN V0

// --- Gas/Fire Thresholds ---
const float FIRE_TEMP_THRESHOLD = 33.0; 
const int GAS_THRESHOLD = 60; 

// ==========================================
// OBJECTS & VARIABLES
// ==========================================

WiFiClientSecure client;
UniversalTelegramBot bot(BOT_TOKEN, client);
LiquidCrystal_I2C lcd(0x27, 20, 4); 
DHT dht(DHTPIN, DHTTYPE);
MPU6050 mpu;

// --- State Flags (Telegram Spam Prevention) ---
bool isFireNotified = false;
bool isGasNotified = false;
bool isQuakeNotified = false;

// --- PIR State Flags ---
bool isMotionActive = false;       // Is motion currently happening?
unsigned long lastMotionTime = 0;  // When was the last movement seen?
const long lightDuration = 5000;   // How long to wait before sending "No Motion"

// --- MPU Variables ---
float prevAx = 0, prevAy = 0, prevAz = 0;

// --- Timers ---
unsigned long lastGasCheck = 0;
unsigned long lastQuakeCheck = 0;
const int gasInterval = 1000;  // 1 second
const int quakeInterval = 200; // 200ms

void setup() {
  Serial.begin(115200);

  // 1. Init I2C & LCD
  Wire.begin(21, 22); 
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  
  pinMode(pirPin, INPUT);
  pinMode(ledPin, OUTPUT);
  
  lcd.print("System Starting...");

  // 2. Init Sensors
  dht.begin();
  
  mpu.initialize();
  if (!mpu.testConnection()) {
    Serial.println("MPU6050 connection failed!");
    lcd.setCursor(0,1);
    lcd.print("MPU Fail!");
  } else {
    mpu.setFullScaleAccelRange(MPU6050_ACCEL_FS_16);
    mpu.setRate(249); 
  }

  // 3. Init WiFi & Blynk
  // We use WiFi.begin first to ensure Telegram works
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if(WiFi.status() == WL_CONNECTED){
    lcd.setCursor(0, 1);
    lcd.print("WiFi Connected!");
    
    // Init Telegram Security
    client.setInsecure(); 
    bot.sendMessage(CHAT_ID, "System Online: Gas, Fire, Quake & PIR Ready.", "");
    
    // Config Blynk
    Blynk.config(BLYNK_AUTH_TOKEN);
  } else {
    lcd.setCursor(0, 1);
    lcd.print("WiFi Failed!");
  }

  delay(2000);
  lcd.clear();
}

void loop() {
  // Keep Blynk connection alive
  if (WiFi.status() == WL_CONNECTED) {
    Blynk.run();
  }

  unsigned long currentMillis = millis();

  // Task 1: Check Gas & Fire (Every 1000ms)
  if (currentMillis - lastGasCheck > gasInterval) {
    lastGasCheck = currentMillis;
    runGasFireLogic();
  }

  // Task 2: Check Earthquake (Every 200ms)
  if (currentMillis - lastQuakeCheck > quakeInterval) {
    lastQuakeCheck = currentMillis;
    runEarthquakeLogic();
  }

  // Task 3: Check PIR (Run every loop for responsiveness)
  runPIRLogic();
}

// ==========================================
// LOGIC: GAS & FIRE (Rows 0-1)
// ==========================================
void runGasFireLogic() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  int sensorValue = analogRead(MQ2_PIN);
  int gasLevel = map(sensorValue, 1000, 3000, 0, 100);
  gasLevel = constrain(gasLevel, 0, 100);

  if (isnan(t) || isnan(h)) return; 

  // --- DETERMINE STATUS STRINGS FIRST ---
  String fireStatus = "OK";
  if (t > FIRE_TEMP_THRESHOLD) fireStatus = "FIRE!";

  String gasStatus = "Clean Air";
  if (gasLevel > GAS_THRESHOLD) gasStatus = "LPG/PROPANE";
  else if(isGasNotified && gasLevel > 30) gasStatus = "SMOKE";

  // --- UPDATE LCD IMMEDIATELY (Move this up!) ---
  lcd.setCursor(0, 0);
  lcd.print("G:"); lcd.print(gasLevel); lcd.print("% ");
  lcd.print(gasStatus); lcd.print("        "); 

  lcd.setCursor(0, 1);
  lcd.print("FIRE STATUS: ");
  lcd.print(fireStatus); lcd.print("        ");

  // --- NOW RUN TELEGRAM LOGIC (The delay happens here, but LCD is already updated) ---
  
  // Fire Alert Logic
  if (t > FIRE_TEMP_THRESHOLD) {
    if (!isFireNotified) {
      String msg = "🔥 FIRE ALERT! 🔥";
      bot.sendMessage(CHAT_ID, msg, "");
      isFireNotified = true;
    }
  } else {
    if (isFireNotified && t < (FIRE_TEMP_THRESHOLD - 2.0)) {
      isFireNotified = false;
      bot.sendMessage(CHAT_ID, "✅ Fire Alarm Cleared.", "");
    }
  }

  // Gas Alert Logic
  if (gasLevel > GAS_THRESHOLD) {
    if (!isGasNotified) {
      String msg = "⚠️ LPG/PROPANE ⚠️\nLevel: " + String(gasLevel) + "%";
      bot.sendMessage(CHAT_ID, msg, "");
      isGasNotified = true;
    }
  } else if(isGasNotified && gasLevel > 30){
      isGasNotified = false;
      bot.sendMessage(CHAT_ID, "💨 Smoke 💨", "");
  } else {
    if (isGasNotified) {
        bot.sendMessage(CHAT_ID, "✅ Clean Air Restored.", "");
        isGasNotified = false;
    }
  }
}

// ==========================================
// LOGIC: EARTHQUAKE (Rows 2-3)
// ==========================================
void runEarthquakeLogic() {
  int16_t axRaw, ayRaw, azRaw;
  mpu.getAcceleration(&axRaw, &ayRaw, &azRaw);

  float Ax = axRaw / 2048.0;
  float Ay = ayRaw / 2048.0;
  float Az = azRaw / 2048.0;

  float deltaMag = sqrt(pow(Ax - prevAx, 2) + pow(Ay - prevAy, 2) + pow(Az - prevAz, 2));

  prevAx = Ax;
  prevAy = Ay;
  prevAz = Az;

  if (deltaMag < MIN_THRESHOLD) deltaMag = 0;

  // Scale for Display
  float magnitude = deltaMag * 5; 
  if (magnitude < 1.0) magnitude = 1.0;
  if (magnitude > 9.0) magnitude = 9.0;

  // --- Determine Message ---
  String message = "No Quake";
  bool danger = false;

  if (magnitude >= 6.0) { message = "HARMFUL EARTHQUAKE"; danger = true; }
  else if (magnitude >= 4.0) { message = "MILD EARTHQUAKE"; danger = true; }
  else if (magnitude >= 3.0) { message = "MINOR EARTHQUAKE"; danger = true; }

  // --- UPDATE LCD IMMEDIATELY (Move this up!) ---
  lcd.setCursor(0, 2);
  lcd.print("Quake Mag: "); 
  if(deltaMag > 0) lcd.print(magnitude, 1);
  else lcd.print("0.0");
  lcd.print("   ");

  lcd.setCursor(0, 3);
  if (danger) lcd.print(message); 
  else lcd.print("Safe Conditions   ");

  // --- NOW RUN TELEGRAM/BLYNK LOGIC ---
  
  // Blynk Update
  Blynk.virtualWrite(MAG_VPIN, deltaMag * 10);

  // Telegram Logic
  if (danger) {
    if (!isQuakeNotified) {
       String msg = "⚠️ SEISMIC ALERT ⚠️\n";
       msg += message + "\n";
       msg += "Magnitude Index: " + String(magnitude, 1);
       bot.sendMessage(CHAT_ID, msg, "");
       isQuakeNotified = true;
    }
  } else {
    if (isQuakeNotified && magnitude < 2.0) {
      isQuakeNotified = false;
    }
  }
}

// ==========================================
// LOGIC: PIR SENSOR (No LCD, Telegram Only)
// ==========================================
void runPIRLogic() {
  int rawValue = analogRead(pirPin);

  // 1. Check if Motion is Detected
  if (rawValue > 1000) {
    
    // Always update timer while motion is detected
    lastMotionTime = millis(); 
    digitalWrite(ledPin, HIGH);

    // If this is a NEW motion event (we weren't active before)
    if (!isMotionActive) {
      isMotionActive = true;
      bot.sendMessage(CHAT_ID, "⚠️ Human movement detected", "");
      Serial.println("PIR: Human movement detected");
    }
  } 
  
  // 2. No Motion currently detected by Sensor
  else {
    // Check if we were previously active AND enough time has passed (lightDuration)
    if (isMotionActive && (millis() - lastMotionTime > lightDuration)) {
      
      // Reset State
      isMotionActive = false;
      digitalWrite(ledPin, LOW);
      
      // Send "All Clear" message
      bot.sendMessage(CHAT_ID, "✅ No motion detected", "");
      Serial.println("PIR: No motion detected");
    }
  }
}