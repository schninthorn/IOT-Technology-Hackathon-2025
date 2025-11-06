#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include "DHT.h"
#include <Adafruit_INA219.h>
#include <PubSubClient.h>
#include <HTTPClient.h>

// ================== Configuration ==================
#define WIFI_SSID "pleum"
#define WIFI_PASS "pleumkung"

#define TELEGRAM_BOT_TOKEN "7572562916:AAHSeagEnbjn9VHfSXg5IrypemtAoPGG27o"
#define TELEGRAM_CHAT_ID "7874959039"

WiFiClient espClient;
PubSubClient client(espClient);

// ================== MQTT Configuration ==================
const char* mqtt_server = "mqtt-dashboard.com";
const int mqtt_port = 1883;
const char* mqtt_client_id = "ESP32_Device_16";
#define MQTT_BASE "sensor/lookchill"

// ================== Pins ==================
#define DHTTYPE DHT22
#define DHT_PIN 27
#define PIEZO_PIN 32
#define MQ2_PIN 33
#define FAN_PIN 23
#define IR_PIN 26
#define BUZZER 25
#define IN1 18
#define IN2 19
#define ENA 15

// ================== Motor Config ==================
const int pwmChannel = 0;
const int freq = 1000;
const int resolution = 8;
const int MOTOR_SPEED = 100;

// ================== MQ-2 Config ==================
#define VCC 5.0
#define RL 5.0
#define R0 10.0

// ================== Global Objects ==================
DHT dht(DHT_PIN, DHTTYPE);
Adafruit_INA219 ina219;

// ================== Fixed Thresholds ==================
float TEMP_WARN  = 28.0;
float TEMP_ALERT = 30.0;
int VIB_WARN  = 150;
int VIB_ALERT = 170;
float GAS_WARN  = 15.0;
float GAS_ALERT = 20.0;
float CURR_WARN  = 0.50;  // 0.5 A warning
float CURR_ALERT = 1.00;  // 1.0 A alert

// ================== WiFi ==================
void wifi_connect() {
  Serial.printf("[WiFi] Connecting to %s", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.printf("\n[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
}

// ================== MQTT ==================
void reconnect_mqtt() {
  while (!client.connected()) {
    Serial.print("[MQTT] Connecting to broker...");
    if (client.connect(mqtt_client_id)) {
      Serial.println("connected!");
    } else {
      Serial.printf("failed, rc=%d. Retry in 2s\n", client.state());
      delay(2000);
    }
  }
}

// ================== Telegram ==================
void sendTelegram(String message) {
  if (WiFi.status() != WL_CONNECTED) return;

  String url = "https://api.telegram.org/bot" + String(TELEGRAM_BOT_TOKEN) +
               "/sendMessage?chat_id=" + String(TELEGRAM_CHAT_ID) +
               "&text=" + message;

  HTTPClient https;
  https.begin(url);
  int httpCode = https.GET();

  if (httpCode > 0) {
    Serial.printf("[Telegram] Message sent: %s (HTTP %d)\n", message.c_str(), httpCode);
  } else {
    Serial.printf("[Telegram] Failed to send message. Error: %s\n", https.errorToString(httpCode).c_str());
  }

  https.end();
}

// ================== Sensor Reads ==================
float readTemperature() { 
  float t = dht.readTemperature(); 
  return isnan(t) ? NAN : t; 
}

int readPiezo() { return analogRead(PIEZO_PIN); }

float readCurrent() {
  float current_mA = ina219.getCurrent_mA();  // current in mA
  return current_mA / 1000.0;                 // convert to A
}

float readMQ2_ppm() {
  int raw = analogRead(MQ2_PIN);
  float Vout = raw * VCC / 4095.0;
  float Rs = RL * (VCC / Vout - 1.0);
  float ratio = Rs / R0;
  float ppm = 100.0 * pow(ratio, -1.5);
  return ppm;
}

// ================== Alert Function ==================
void playAlert(String message) {
  Serial.printf("📢 ALERT: %s\n", message.c_str());
  client.publish(MQTT_BASE "/alert", message.c_str());
  sendTelegram(message);
}

// ================== Health Check ==================
template <typename T>
void checkHealthFixed(String name, T value, T warn, T alert) {
  float val = (float)value;
  bool isWarning = (val >= (float)warn) && (val < (float)alert);
  bool isAlert   = (val >= (float)alert);

  if (isAlert) {
    Serial.printf("🔴 %s ALERT! Current: %.2f\n", name.c_str(), val);
    if ((name == "Temperature") || (name == "Gas")) digitalWrite(FAN_PIN, LOW);
    playAlert(name + " ALERT! Current: " + String(val));
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, LOW);
    ledcWrite(pwmChannel, 0);
  } else if (isWarning) {
    Serial.printf("⚠️ %s WARNING! Current: %.2f\n", name.c_str(), val);
    if ((name == "Temperature") || (name == "Gas")) digitalWrite(FAN_PIN, LOW);
    playAlert(name + " WARNING! Current: " + String(val));
  } else {
    Serial.printf("✅ %s NORMAL. Current: %.2f\n", name.c_str(), val);
    if ((name == "Temperature") || (name == "Gas")) digitalWrite(FAN_PIN, HIGH);
  }
}

// ================== Print Thresholds ==================
void printFixedThresholds() {
  Serial.println("\n--- SENSOR WARNING & ALERT THRESHOLDS ---");
  Serial.printf("Temperature: ⚠️ %.2f°C | 🔴 %.2f°C\n", TEMP_WARN, TEMP_ALERT);
  Serial.printf("Vibration: ⚠️ %d | 🔴 %d\n", VIB_WARN, VIB_ALERT);
  Serial.printf("Gas (ppm): ⚠️ %.2f | 🔴 %.2f\n", GAS_WARN, GAS_ALERT);
  Serial.printf("Current: ⚠️ %.2fA | 🔴 %.2fA\n", CURR_WARN, CURR_ALERT);
  Serial.println("=========================================");
}

// ================== Setup ==================
void setup() {
  Serial.begin(115200);
  dht.begin();
  Wire.begin();
  ina219.begin();

  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(ENA, OUTPUT);
  pinMode(FAN_PIN, OUTPUT);
  pinMode(IR_PIN, INPUT);
  pinMode(BUZZER, OUTPUT);

  ledcSetup(pwmChannel, freq, resolution);
  ledcAttachPin(ENA, pwmChannel);

  wifi_connect();
  client.setServer(mqtt_server, mqtt_port);

  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, LOW);
  ledcWrite(pwmChannel, MOTOR_SPEED);
  digitalWrite(FAN_PIN, HIGH);

  sendTelegram("🟢 System started and monitoring motor...");
  printFixedThresholds();
}

// ================== Loop ==================
unsigned long lastSensorTime = 0;
const unsigned long sensorInterval = 3000;

void loop() {
  if (!client.connected()) reconnect_mqtt();
  client.loop();

  unsigned long now = millis();
  if (now - lastSensorTime >= sensorInterval) {
    lastSensorTime = now;

    float temp = readTemperature();
    int piezo = readPiezo();
    float gas = readMQ2_ppm();
    float current = readCurrent();

    char payload[16];
    if (!isnan(temp)) { snprintf(payload, sizeof(payload), "%.2f", temp); client.publish(MQTT_BASE "/temperature", payload); }
    snprintf(payload, sizeof(payload), "%d", piezo); client.publish(MQTT_BASE "/vibration", payload);
    snprintf(payload, sizeof(payload), "%.2f", gas); client.publish(MQTT_BASE "/gas", payload);
    snprintf(payload, sizeof(payload), "%.3f", current); client.publish(MQTT_BASE "/current", payload);

    Serial.println("\n--- HEALTH CHECK ---");
    checkHealthFixed("Temperature", temp, TEMP_WARN, TEMP_ALERT);
    checkHealthFixed("Vibration", piezo, VIB_WARN, VIB_ALERT);
    checkHealthFixed("Gas", gas, GAS_WARN, GAS_ALERT);
    checkHealthFixed("Current", current, CURR_WARN, CURR_ALERT);
    Serial.println("=======================================");
  }
}
