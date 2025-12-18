#include <WiFi.h>
#include <PubSubClient.h>
#include <ESP32Servo.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>

// === PIN DEFINITIONS ===
#define TRIG_PIN 5
#define ECHO_PIN 18
#define PIR_PIN 26
#define VIBRATION_PIN 27
#define SERVO_PIN 4  // SG90: GPIO 4 supports PWM for servo control

// === CONFIGURATION ===
// NOTE: For public repositories, do NOT commit real WiFi credentials.
//       Replace these placeholders locally before uploading to your device.
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "10.137.152.111"; 
const uint16_t MQTT_PORT  = 1883;
const char* FIREBASE_URL  = "https://paxibox-default-rtdb.asia-southeast1.firebasedatabase.app";

// MQTT Topics
const char* MQTT_STATUS_TOPIC = "paxibox/esp32s3/status";
const char* MQTT_COMMAND_TOPIC = "paxibox/esp32s3/command";
const char* MQTT_NOTIFICATION_TOPIC = "paxibox/notifications";

// Sensor Configuration
const float BOX_DEPTH_CM = 50.0;  // Adjust based on your box depth
const float FULLNESS_THRESHOLD = 10.0;  // cm from bottom = full
const int VIBRATION_THRESHOLD = 300;  // Normal: 50-60, Vibration: 1000+ (set threshold between these)
const unsigned long PUBLISH_INTERVAL = 2000;  // 2 seconds
const unsigned long COURIER_LOCK_DELAY = 10000;  // 10 seconds auto-close after courier motion stops

// Servo Configuration (SG90 Microservo)
// SG90 specs: 4.8-6V, 100-200mA, 0-180° range, 500-2500μs pulse width
const int SERVO_LOCK_ANGLE = 0;    // Locked position (0 degrees)
const int SERVO_UNLOCK_ANGLE = 90; // Unlocked position (90 degrees)
const int SERVO_MIN_PULSE = 544;   // SG90 minimum pulse width (544μs = 0°)
const int SERVO_MAX_PULSE = 2400;  // SG90 maximum pulse width (2400μs = 180°)

// === GLOBAL VARIABLES ===
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
HTTPClient httpClient;
Servo courierDoorServo;
String currentResi = "";

// State Machine
enum SystemState {
  STATE_IDLE,
  STATE_COURIER_ACTIVE,
  STATE_USER_ACTIVE
};
SystemState currentState = STATE_IDLE;

// Sensor States
float distance = 0;
float fullnessPercent = 0;
int pirState = LOW;
int vibrationState = LOW;
bool vibrationEnabled = true;
bool servoLocked = true;  // Start locked
bool courierActive = false;
bool courierMotionNotified = false;

// Timing
unsigned long lastPublish = 0;
unsigned long lastMotionTime = 0;
unsigned long courierUnlockTime = 0;
unsigned long lastVibrationCheck = 0;
unsigned long lastMqttReconnectAttempt = 0;
const unsigned long MQTT_RECONNECT_INTERVAL = 5000;  // 5 seconds between reconnect attempts

// === FUNCTION DECLARATIONS ===
void ensureWifi();
void ensureMqtt();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void publishStatus();
void publishNotification(const char* message, const char* type);
float readUltrasonic();
float calculateFullness(float distance);
void unlockCourierDoor();
void lockCourierDoor();
void handleMqttCommand(JsonDocument& doc);
void updateFirebaseSystemState(bool courierActive, bool userActive);
void updateFirebaseFullness(float fullness);
void updateFirebaseCurrentPackage(const char* resi);
void updateFirebaseCourierDoorOpened();

// === ULTRASONIC SENSOR ===
float readUltrasonic() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return 999;

  return duration * 0.034 / 2;
}

float calculateFullness(float distance) {
  if (distance >= BOX_DEPTH_CM) return 0;
  if (distance <= FULLNESS_THRESHOLD) return 100;
  return ((BOX_DEPTH_CM - distance) / (BOX_DEPTH_CM - FULLNESS_THRESHOLD)) * 100;
}

// === SERVO CONTROL ===
void unlockCourierDoor() {
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.println("🔓 unlockCourierDoor() called");
  Serial.print("  Current servo state: ");
  Serial.println(servoLocked ? "LOCKED" : "UNLOCKED");
  Serial.print("  Servo pin: GPIO ");
  Serial.println(SERVO_PIN);
  
  if (!servoLocked) {
    Serial.println("  ⚠️  Servo already unlocked, skipping");
    Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
    return;
  }
  
  Serial.print("  Moving servo to angle: ");
  Serial.print(SERVO_UNLOCK_ANGLE);
  Serial.println(" degrees");
  Serial.print("  Pulse width range: ");
  Serial.print(SERVO_MIN_PULSE);
  Serial.print("-");
  Serial.println(SERVO_MAX_PULSE);
  
  courierDoorServo.write(SERVO_UNLOCK_ANGLE);
  delay(500);  // Allow servo to move
  servoLocked = false;
  courierUnlockTime = millis();
  
  Serial.println("  ✅ Courier door UNLOCKED - Servo moved to unlock position");
  Serial.print("  Unlock time: ");
  Serial.print(courierUnlockTime);
  Serial.println(" ms");
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  publishNotification("Courier door unlocked", "info");
}

void lockCourierDoor() {
  if (servoLocked) {
    Serial.println("  ⚠️  Servo already locked, skipping");
    return;
  }
  
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.println("🔒 lockCourierDoor() called");
  Serial.print("  Moving servo to angle: ");
  Serial.print(SERVO_LOCK_ANGLE);
  Serial.println(" degrees");
  
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(500);  // Allow servo to move
  servoLocked = true;
  
  Serial.println("  ✅ Courier door LOCKED");
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  publishNotification("Courier door locked", "info");
}

// === MQTT CALLBACK ===
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  char message[length + 1];
  memcpy(message, payload, length);
  message[length] = '\0';
  
  Serial.println("========================================");
  Serial.print("📨 MQTT Message received!");
  Serial.print(" Topic: ");
  Serial.println(topic);
  Serial.print(" Payload length: ");
  Serial.println(length);
  Serial.print(" Message: ");
  Serial.println(message);
  Serial.println("========================================");

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, message);
  
  if (error) {
    Serial.print("JSON deserialize failed: ");
    Serial.println(error.c_str());
    return;
  }

  handleMqttCommand(doc);
}

void handleMqttCommand(JsonDocument& doc) {
  const char* action = doc["action"];
  if (!action) return;

  if (strcmp(action, "unlock_courier_door") == 0) {
    const char* resi = doc["resi"];
    
    Serial.println("=== UNLOCK_COURIER_DOOR COMMAND RECEIVED ===");
    Serial.print("Resi: ");
    Serial.println(resi ? resi : "NULL");
    
    if (resi) {
      currentResi = String(resi);
      Serial.print("Processing unlock for resi: ");
      Serial.println(currentResi);
      updateFirebaseCurrentPackage(resi);
    } else {
      Serial.println("WARNING: No resi provided in unlock_courier_door command!");
    }
    
    currentState = STATE_COURIER_ACTIVE;
    courierActive = true;
    courierMotionNotified = false;
    vibrationEnabled = false;  // Disable vibration during courier process
    
    Serial.println("Calling unlockCourierDoor()...");
    unlockCourierDoor();
    
    updateFirebaseCourierDoorOpened();          // track when courier door was opened
    updateFirebaseSystemState(true, false);  // courierActive = true
    publishStatus();  // Immediately publish status to update door state via MQTT
    publishNotification("Courier delivery started", "courier");
    Serial.println("=== UNLOCK_COURIER_DOOR PROCESSING COMPLETE ===");
    
  } else if (strcmp(action, "lock_courier_door") == 0) {
    currentState = STATE_IDLE;
    courierActive = false;
    courierMotionNotified = false;
    vibrationEnabled = true;  // Re-enable vibration
    lockCourierDoor();
    updateFirebaseSystemState(false, false);  // courierActive = false
    updateFirebaseCurrentPackage("");  // Clear current package
    currentResi = "";
    publishNotification("Courier delivery completed", "courier");
    
  } else if (strcmp(action, "enable_sensors") == 0) {
    vibrationEnabled = true;
    currentState = STATE_IDLE;
    updateFirebaseSystemState(false, false);
    Serial.println("Sensors enabled");
    
  } else if (strcmp(action, "disable_sensors") == 0) {
    vibrationEnabled = false;
    currentState = STATE_USER_ACTIVE;
    updateFirebaseSystemState(false, true);  // userActive = true
    Serial.println("Sensors disabled");
  }
}

// === MQTT PUBLISHING ===
void publishStatus() {
  if (!mqttClient.connected()) return;
  
  JsonDocument doc;
  doc["device"] = "esp32s3";
  doc["distance_cm"] = distance;
  doc["pir"] = pirState;
  doc["vibration"] = vibrationState;
  doc["fullness_percent"] = fullnessPercent;
  doc["servo_locked"] = servoLocked ? 1 : 0;
  doc["state"] = currentState;
  doc["timestamp"] = millis();

  char payload[256];
  serializeJson(doc, payload);
  mqttClient.publish(MQTT_STATUS_TOPIC, payload);
}

void publishNotification(const char* message, const char* type) {
  if (!mqttClient.connected()) return;
  
  JsonDocument doc;
  doc["device"] = "esp32s3";
  doc["message"] = message;
  doc["type"] = type;
  doc["timestamp"] = millis();

  char payload[256];
  serializeJson(doc, payload);
  mqttClient.publish(MQTT_NOTIFICATION_TOPIC, payload);
}

// === FIREBASE FUNCTIONS ===
void updateFirebaseSystemState(bool courierActive, bool userActive) {
  String path = String(FIREBASE_URL) + "/paxibox/system/courierActive.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.PUT(courierActive ? "true" : "false");
  httpClient.end();
  
  path = String(FIREBASE_URL) + "/paxibox/system/userActive.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.PUT(userActive ? "true" : "false");
  httpClient.end();
  
  path = String(FIREBASE_URL) + "/paxibox/system/lastUpdate.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.PUT(String(millis()));
  httpClient.end();
}

void updateFirebaseFullness(float fullness) {
  if (currentResi.length() == 0) return;
  
  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/fullness_percent.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.PUT(String(fullness));
  httpClient.end();
}

void updateFirebaseCurrentPackage(const char* resi) {
  String path = String(FIREBASE_URL) + "/paxibox/system/currentPackage.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  
  if (resi && strlen(resi) > 0) {
    String resiValue = "\"" + String(resi) + "\"";
    httpClient.PUT(resiValue);
  } else {
    httpClient.PUT("null");
  }
  httpClient.end();
}

void updateFirebaseCourierDoorOpened() {
  if (currentResi.length() == 0) return;

  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/courierOpenedAt.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.PUT(String(millis()));
  httpClient.end();
}

// === NETWORK FUNCTIONS ===
void ensureWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected, IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi connect failed");
  }
}

void ensureMqtt() {
  if (mqttClient.connected()) return;
  if (WiFi.status() != WL_CONNECTED) return;
  
  // Rate limit reconnection attempts
  unsigned long now = millis();
  if (now - lastMqttReconnectAttempt < MQTT_RECONNECT_INTERVAL) {
    return;
  }
  lastMqttReconnectAttempt = now;
  
  // Disconnect cleanly if there's a stale connection
  if (mqttClient.state() != -1) {
    mqttClient.disconnect();
    delay(100);
  }
  
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setKeepAlive(60);  // 60 second keepalive
  mqttClient.setSocketTimeout(15);  // 15 second socket timeout
  
  // Create unique client ID using MAC address + timestamp
  uint8_t mac[6];
  WiFi.macAddress(mac);
  String clientId = "esp32s3-";
  for (int i = 0; i < 6; i++) {
    if (mac[i] < 16) clientId += "0";
    clientId += String(mac[i], HEX);
  }
  clientId += "-";
  clientId += String(now % 100000, HEX);
  
  if (mqttClient.connect(clientId.c_str())) {
    Serial.println("MQTT connected");
    mqttClient.subscribe(MQTT_COMMAND_TOPIC);
    Serial.print("Subscribed to: ");
    Serial.println(MQTT_COMMAND_TOPIC);
  } else {
    Serial.print("MQTT connect failed, rc=");
    Serial.println(mqttClient.state());
  }
}

// === SETUP ===
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("=== Paxibox ESP32-S3 Starting ===");

  // Pin Setup
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(PIR_PIN, INPUT);
  pinMode(VIBRATION_PIN, INPUT);

  // Servo Setup (SG90 Microservo)
  courierDoorServo.attach(SERVO_PIN, SERVO_MIN_PULSE, SERVO_MAX_PULSE);
  lockCourierDoor();  // Start locked

  // Print pin assignments for debugging
  Serial.println("\n--- Pin Configuration ---");
  Serial.print("  Servo: GPIO ");
  Serial.println(SERVO_PIN);
  Serial.print("  Ultrasonic TRIG: GPIO ");
  Serial.println(TRIG_PIN);
  Serial.print("  Ultrasonic ECHO: GPIO ");
  Serial.println(ECHO_PIN);
  Serial.print("  PIR: GPIO ");
  Serial.println(PIR_PIN);
  Serial.print("  Vibration: GPIO ");
  Serial.println(VIBRATION_PIN);
  Serial.println();

  // Network Setup
  WiFi.mode(WIFI_STA);
  ensureWifi();
  ensureMqtt();

  Serial.println("ESP32-S3 ready! System in IDLE state.");
  Serial.println("Courier door is LOCKED");
  Serial.println("\n--- System Status ---");
  Serial.print("  WiFi: ");
  Serial.println(WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected");
  Serial.print("  MQTT: ");
  Serial.println(mqttClient.connected() ? "Connected" : "Disconnected");
  Serial.print("  IP: ");
  Serial.println(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "N/A");
  Serial.println();
}

// === MAIN LOOP ===
void loop() {
  // Network maintenance
  ensureWifi();
  ensureMqtt();
  mqttClient.loop();

  // Read sensors
  distance = readUltrasonic();
  fullnessPercent = calculateFullness(distance);
  pirState = digitalRead(PIR_PIN);
  
  // Vibration sensor (only if enabled)
  if (vibrationEnabled) {
    int vibrationReading = analogRead(VIBRATION_PIN);
    vibrationState = (vibrationReading > VIBRATION_THRESHOLD) ? HIGH : LOW;
    
    // Security alert on strong vibration
    if (vibrationState == HIGH && millis() - lastVibrationCheck > 1000) {
      lastVibrationCheck = millis();
      publishNotification("Strong vibration detected - Possible security breach!", "security");
      Serial.println("SECURITY ALERT: Vibration detected!");
    }
  } else {
    vibrationState = LOW;
  }

  // State Machine Logic
  switch (currentState) {
    case STATE_IDLE:
      // Normal monitoring - all sensors active
      // Auto-lock if motion stops after courier delivery
      if (courierActive && pirState == LOW) {
        if (lastMotionTime == 0) {
          lastMotionTime = millis();
        } else if (millis() - lastMotionTime > COURIER_LOCK_DELAY) {
          lockCourierDoor();
          courierActive = false;
          courierMotionNotified = false;
          vibrationEnabled = true;
          currentState = STATE_IDLE;
          lastMotionTime = 0;
        }
      } else if (pirState == HIGH) {
        lastMotionTime = 0;  // Reset timer on motion
      }
      break;

    case STATE_COURIER_ACTIVE:
      // Courier is delivering package
      if (pirState == HIGH) {
        lastMotionTime = millis();
        if (!courierMotionNotified) {
          courierMotionNotified = true;
          publishNotification("Motion detected - Courier active", "courier");
        }
      }
      // Lock will be triggered by MQTT command or timeout
      break;

    case STATE_USER_ACTIVE:
      // User is retrieving package - sensors disabled
      // State managed by MQTT commands
      break;
  }

  // Publish status periodically
  if (millis() - lastPublish > PUBLISH_INTERVAL) {
    lastPublish = millis();
    publishStatus();
    
    // Print diagnostic info every status publish
    static unsigned long lastDiagnostic = 0;
    if (millis() - lastDiagnostic > 10000) {  // Every 10 seconds
      lastDiagnostic = millis();
      Serial.println("\n--- System Status ---");
      Serial.print("  State: ");
      switch (currentState) {
        case STATE_IDLE: Serial.println("IDLE"); break;
        case STATE_COURIER_ACTIVE: Serial.println("COURIER_ACTIVE"); break;
        case STATE_USER_ACTIVE: Serial.println("USER_ACTIVE"); break;
      }
      Serial.print("  Servo: ");
      Serial.println(servoLocked ? "LOCKED" : "UNLOCKED");
      Serial.print("  Distance: ");
      Serial.print(distance);
      Serial.print(" cm | Fullness: ");
      Serial.print(fullnessPercent);
      Serial.println(" %");
      Serial.print("  PIR: ");
      Serial.println(pirState == HIGH ? "MOTION" : "STILL");
      Serial.print("  Vibration: ");
      Serial.println(vibrationState == HIGH ? "DETECTED" : "NORMAL");
      Serial.print("  Current Resi: ");
      Serial.println(currentResi.length() > 0 ? currentResi : "NONE");
      Serial.print("  WiFi: ");
      Serial.println(WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected");
      Serial.print("  MQTT: ");
      Serial.println(mqttClient.connected() ? "Connected" : "Disconnected");
      Serial.println();
    }
    
    // Update Firebase with fullness if we have an active package
    if (currentResi.length() > 0 && currentState == STATE_COURIER_ACTIVE) {
      updateFirebaseFullness(fullnessPercent);
    }
  }

  delay(100);  // Small delay for stability
}
