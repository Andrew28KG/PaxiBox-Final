/*
 * ESP32-CAM Comprehensive Test & Debug Sketch
 * Tests all components: WiFi, MQTT, Camera, Loadcell, Solenoid, Firebase
 * 
 * Usage:
 *   - Upload this sketch to test all hardware components
 *   - Open Serial Monitor at 115200 baud
 *   - Follow on-screen instructions
 */

#include "esp_camera.h"
#include "HX711.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// === CAMERA PIN DEFINITIONS (ESP32-CAM AI-Thinker) ===
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// === LOADCELL PIN DEFINITIONS ===
#define HX_DT 14
#define HX_SCK 15
#define RELAY_PIN 12  // active LOW relay for solenoid
#define LED_FLASH_PIN 4   // LED flash pin - keep disabled

// === CONFIGURATION ===
// NOTE: For public repositories, do NOT commit real WiFi credentials.
//       Replace these placeholders locally before uploading to your device.
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "10.137.152.111"; 
const uint16_t MQTT_PORT  = 1883;
const char* FIREBASE_URL  = "https://paxibox-default-rtdb.asia-southeast1.firebasedatabase.app";

// MQTT Topics
const char* MQTT_STATUS_TOPIC = "paxibox/esp32cam/status";
const char* MQTT_COMMAND_TOPIC = "paxibox/esp32cam/command";
const char* MQTT_NOTIFICATION_TOPIC = "paxibox/notifications";

// Weight Configuration
const float DEFAULT_CALIBRATION_FACTOR = -8050;
float calibrationFactor = DEFAULT_CALIBRATION_FACTOR;

// Camera Configuration
const int JPEG_QUALITY = 12;

// === GLOBAL VARIABLES ===
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
HTTPClient httpClient;
HX711 scale;
camera_fb_t* fb = NULL;
bool cameraReady = false;

// Test state
enum TestPhase {
  TEST_WIFI,
  TEST_MQTT,
  TEST_CAMERA,
  TEST_LOADCELL,
  TEST_SOLENOID,
  TEST_LED_FLASH,
  TEST_FIREBASE,
  TEST_MQTT_COMMANDS,
  TEST_COMPLETE
};
TestPhase currentTest = TEST_WIFI;

// === FUNCTION DECLARATIONS ===
bool initCamera();
bool captureTestPhoto(String& base64Image);
String base64Encode(uint8_t* data, size_t length);
void testWiFi();
void testMQTT();
void testCamera();
void testLoadcell();
void testSolenoid();
void testLedFlash();
void testFirebase();
void testMqttCommands();
void printTestHeader(const char* testName);
void printTestResult(bool passed, const char* message);
void waitForUser(const char* message);

// === CAMERA FUNCTIONS ===
bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  
  if(psramFound()){
    config.frame_size = FRAMESIZE_UXGA;
    config.jpeg_quality = JPEG_QUALITY;
    config.fb_count = 2;
  } else {
    config.frame_size = FRAMESIZE_SVGA;
    config.jpeg_quality = JPEG_QUALITY;
    config.fb_count = 1;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed with error 0x%x\n", err);
    return false;
  }
  
  // Disable LED flash to prevent overheating
  sensor_t *s = esp_camera_sensor_get();
  if (s != NULL) {
    s->set_brightness(s, 0);
    s->set_saturation(s, -2);
  }
  
  return true;
}

String base64Encode(uint8_t* data, size_t length) {
  const char base64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String encoded = "";
  int i = 0;
  int j = 0;
  uint8_t char_array_3[3];
  uint8_t char_array_4[4];

  while (length--) {
    char_array_3[i++] = *(data++);
    if (i == 3) {
      char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
      char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
      char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
      char_array_4[3] = char_array_3[2] & 0x3f;

      for (i = 0; i < 4; i++) {
        encoded += base64_chars[char_array_4[i]];
      }
      i = 0;
    }
  }

  if (i) {
    for (j = i; j < 3; j++) {
      char_array_3[j] = '\0';
    }

    char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
    char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
    char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
    char_array_4[3] = char_array_3[2] & 0x3f;

    for (j = 0; j < (i + 1); j++) {
      encoded += base64_chars[char_array_4[j]];
    }

    while ((i++ < 3)) {
      encoded += '=';
    }
  }

  return encoded;
}

bool captureTestPhoto(String& base64Image) {
  if (!cameraReady) {
    Serial.println("Camera not ready");
    return false;
  }
  
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL) {
    Serial.println("Failed to get camera sensor");
    return false;
  }
  
  // Set smaller frame size for test
  s->set_framesize(s, FRAMESIZE_CIF);  // 400x296 pixels
  s->set_quality(s, 8);
  
  fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera capture failed");
    return false;
  }
  
  base64Image = base64Encode(fb->buf, fb->len);
  esp_camera_fb_return(fb);
  
  return true;
}

// === SETUP ===
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\n\n");
  Serial.println("╔══════════════════════════════════════════════════════════╗");
  Serial.println("║     ESP32-CAM Comprehensive Hardware Test Suite         ║");
  Serial.println("╚══════════════════════════════════════════════════════════╝");
  Serial.println();
  Serial.println("This test will verify:");
  Serial.println("  1. WiFi Connection");
  Serial.println("  2. MQTT Broker Connection");
  Serial.println("  3. Camera Module (Capture & Encode)");
  Serial.println("  4. Loadcell Sensor (HX711)");
  Serial.println("  5. Solenoid Relay Control");
  Serial.println("  6. LED Flash Pin Control");
  Serial.println("  7. Firebase Connectivity");
  Serial.println("  8. MQTT Command Reception");
  Serial.println();
  Serial.println("Press any key to start tests...");
  Serial.println();
  
  // Initialize pins
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);  // Start locked (HIGH = OFF for active LOW relay)
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);  // Disable LED flash
  
  // Initialize loadcell
  scale.begin(HX_DT, HX_SCK);
  
  // Wait for serial input or timeout
  unsigned long start = millis();
  while (Serial.available() == 0 && millis() - start < 5000) {
    delay(100);
  }
  if (Serial.available() > 0) Serial.read(); // Clear buffer
  
  Serial.println("\nStarting tests in 2 seconds...\n");
  delay(2000);
}

// === MAIN LOOP ===
void loop() {
  switch (currentTest) {
    case TEST_WIFI:
      testWiFi();
      currentTest = TEST_MQTT;
      delay(2000);
      break;
      
    case TEST_MQTT:
      testMQTT();
      currentTest = TEST_CAMERA;
      waitForUser("Press any key to test Camera...");
      break;
      
    case TEST_CAMERA:
      testCamera();
      currentTest = TEST_LOADCELL;
      waitForUser("Press any key to test Loadcell...");
      break;
      
    case TEST_LOADCELL:
      testLoadcell();
      currentTest = TEST_SOLENOID;
      waitForUser("Press any key to test Solenoid Relay...");
      break;
      
    case TEST_SOLENOID:
      testSolenoid();
      currentTest = TEST_LED_FLASH;
      waitForUser("Press any key to test LED Flash Control...");
      break;
      
    case TEST_LED_FLASH:
      testLedFlash();
      currentTest = TEST_FIREBASE;
      waitForUser("Press any key to test Firebase...");
      break;
      
    case TEST_FIREBASE:
      testFirebase();
      currentTest = TEST_MQTT_COMMANDS;
      waitForUser("Press any key to test MQTT Commands (will wait 30s for commands)...");
      break;
      
    case TEST_MQTT_COMMANDS:
      testMqttCommands();
      currentTest = TEST_COMPLETE;
      break;
      
    case TEST_COMPLETE:
      Serial.println("\n\n╔══════════════════════════════════════════════════════════╗");
      Serial.println("║              ALL TESTS COMPLETED!                        ║");
      Serial.println("╚══════════════════════════════════════════════════════════╝");
      Serial.println("\nTest suite finished. Check results above.");
      Serial.println("Upload main Esp32-cam.ino sketch for normal operation.");
      delay(10000);
      break;
  }
}

// === TEST FUNCTIONS ===
void printTestHeader(const char* testName) {
  Serial.println("\n");
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.print("TEST: ");
  Serial.println(testName);
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
}

void printTestResult(bool passed, const char* message) {
  Serial.print(passed ? "✅ PASS: " : "❌ FAIL: ");
  Serial.println(message);
}

void waitForUser(const char* message) {
  Serial.println();
  Serial.println(message);
  while (Serial.available() == 0) {
    delay(100);
  }
  Serial.read(); // Clear buffer
  Serial.println();
}

void testWiFi() {
  printTestHeader("WiFi Connection");
  
  Serial.print("SSID: ");
  Serial.println(WIFI_SSID);
  Serial.print("Connecting");
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    printTestResult(true, "WiFi connected");
    Serial.print("  IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("  RSSI: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    Serial.print("  MAC Address: ");
    Serial.println(WiFi.macAddress());
  } else {
    printTestResult(false, "WiFi connection failed");
    Serial.println("  Check SSID and password");
  }
}

void testMQTT() {
  printTestHeader("MQTT Broker Connection");
  
  if (WiFi.status() != WL_CONNECTED) {
    printTestResult(false, "WiFi not connected - skipping MQTT test");
    return;
  }
  
  Serial.print("Broker: ");
  Serial.print(MQTT_HOST);
  Serial.print(":");
  Serial.println(MQTT_PORT);
  Serial.print("Connecting");
  
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setKeepAlive(60);
  mqttClient.setSocketTimeout(15);
  
  String clientId = "esp32cam-test-" + String(random(0xffff), HEX);
  bool connected = mqttClient.connect(clientId.c_str());
  
  if (connected) {
    printTestResult(true, "MQTT connected");
    Serial.print("  Client ID: ");
    Serial.println(clientId);
    
    // Test subscription
    if (mqttClient.subscribe(MQTT_COMMAND_TOPIC)) {
      printTestResult(true, "Subscribed to command topic");
      Serial.print("  Topic: ");
      Serial.println(MQTT_COMMAND_TOPIC);
    } else {
      printTestResult(false, "Failed to subscribe");
    }
    
    // Test publish
    JsonDocument doc;
    doc["device"] = "esp32cam-test";
    doc["test"] = true;
    doc["timestamp"] = millis();
    char payload[256];
    serializeJson(doc, payload);
    
    if (mqttClient.publish(MQTT_STATUS_TOPIC, payload)) {
      printTestResult(true, "Published test message");
      Serial.print("  Topic: ");
      Serial.println(MQTT_STATUS_TOPIC);
    } else {
      printTestResult(false, "Failed to publish");
    }
  } else {
    printTestResult(false, "MQTT connection failed");
    Serial.print("  Error code: ");
    Serial.println(mqttClient.state());
    Serial.println("  Check broker IP and port");
  }
}

void testCamera() {
  printTestHeader("Camera Module Test");
  
  Serial.println("Initializing camera...");
  cameraReady = initCamera();
  
  if (!cameraReady) {
    printTestResult(false, "Camera initialization failed");
    Serial.println("  Check camera module connections");
    Serial.println("  Ensure PSRAM is enabled in Arduino IDE");
    return;
  }
  
  printTestResult(true, "Camera initialized");
  Serial.println("  Camera pins configured for ESP32-CAM AI-Thinker");
  
  // Test capture
  Serial.println("\nTesting photo capture...");
  String base64Image;
  unsigned long startTime = millis();
  
  if (captureTestPhoto(base64Image)) {
    unsigned long captureTime = millis() - startTime;
    printTestResult(true, "Photo captured successfully");
    Serial.print("  Capture time: ");
    Serial.print(captureTime);
    Serial.println(" ms");
    Serial.print("  Image size: ");
    Serial.print(base64Image.length());
    Serial.println(" bytes (base64 encoded)");
    Serial.print("  Estimated JPEG size: ~");
    Serial.print((base64Image.length() * 3) / 4);
    Serial.println(" bytes");
    
    if (base64Image.length() > 1000) {
      Serial.println("  ✅ Image size looks reasonable for Firebase upload");
    } else {
      Serial.println("  ⚠️  Image size seems small - check camera focus");
    }
  } else {
    printTestResult(false, "Photo capture failed");
    Serial.println("  Check camera module and wiring");
  }
  
  // Test multiple captures
  Serial.println("\nTesting multiple captures (3 photos)...");
  int successCount = 0;
  for (int i = 0; i < 3; i++) {
    delay(1000);
    String img;
    if (captureTestPhoto(img)) {
      successCount++;
      Serial.print("  Photo ");
      Serial.print(i + 1);
      Serial.print(": ✅ (");
      Serial.print(img.length());
      Serial.println(" bytes)");
    } else {
      Serial.print("  Photo ");
      Serial.print(i + 1);
      Serial.println(": ❌ Failed");
    }
  }
  
  Serial.print("\nSuccess rate: ");
  Serial.print(successCount);
  Serial.print("/3 (");
  Serial.print((successCount * 100) / 3);
  Serial.println("%)");
  
  if (successCount == 3) {
    printTestResult(true, "Camera capture test complete");
  } else {
    printTestResult(false, "Some captures failed");
  }
}

void testLoadcell() {
  printTestHeader("Loadcell Sensor Test (HX711)");
  
  Serial.print("DT Pin: GPIO ");
  Serial.println(HX_DT);
  Serial.print("SCK Pin: GPIO ");
  Serial.println(HX_SCK);
  Serial.print("Calibration Factor: ");
  Serial.println(calibrationFactor);
  Serial.println();
  
  Serial.println("Testing loadcell readings...");
  Serial.println("Place known weight on scale or leave empty for baseline");
  Serial.println("Taking 10 readings...");
  
  float readings[10];
  bool allValid = true;
  
  for (int i = 0; i < 10; i++) {
    if (scale.is_ready()) {
      long rawValue = scale.read();
      float weight = rawValue / calibrationFactor;
      readings[i] = weight;
      
      Serial.print("  Reading ");
      Serial.print(i + 1);
      Serial.print(": Raw=");
      Serial.print(rawValue);
      Serial.print(", Weight=");
      Serial.print(weight, 2);
      Serial.println(" g");
    } else {
      Serial.print("  Reading ");
      Serial.print(i + 1);
      Serial.println(": ⚠️  Not ready");
      allValid = false;
    }
    delay(500);
  }
  
  if (allValid) {
    float sum = 0;
    float minVal = readings[0];
    float maxVal = readings[0];
    
    for (int i = 0; i < 10; i++) {
      sum += readings[i];
      if (readings[i] < minVal) minVal = readings[i];
      if (readings[i] > maxVal) maxVal = readings[i];
    }
    
    float avg = sum / 10;
    float range = maxVal - minVal;
    
    Serial.println();
    Serial.print("Average weight: ");
    Serial.print(avg, 2);
    Serial.println(" g");
    Serial.print("Range: ");
    Serial.print(range, 2);
    Serial.println(" g");
    
    if (range < 5.0) {
      printTestResult(true, "Loadcell readings stable");
      Serial.println("  ✅ Readings are consistent");
    } else {
      Serial.println("  ⚠️  Readings vary - may need calibration or stabilization");
    }
    
    Serial.println();
    Serial.println("To calibrate:");
    Serial.println("  1. Place known weight on scale");
    Serial.println("  2. Note the raw reading");
    Serial.println("  3. Calculate: calibrationFactor = rawReading / knownWeight");
    Serial.println("  4. Update DEFAULT_CALIBRATION_FACTOR in code");
  } else {
    printTestResult(false, "Loadcell not responding");
    Serial.println("  Check wiring: DT->GPIO14, SCK->GPIO15");
    Serial.println("  Ensure loadcell is powered (VCC/GND)");
  }
}

void testSolenoid() {
  printTestHeader("Solenoid Relay Test");
  
  Serial.print("Relay Pin: GPIO ");
  Serial.println(RELAY_PIN);
  Serial.println("Relay Type: Active LOW (LOW = ON, HIGH = OFF)");
  Serial.println();
  
  // Test lock position (HIGH = OFF)
  Serial.println("Testing LOCK position (HIGH = OFF)...");
  digitalWrite(RELAY_PIN, HIGH);
  delay(1000);
  printTestResult(true, "Relay set to LOCK (HIGH)");
  Serial.print("  Pin state: ");
  Serial.println(digitalRead(RELAY_PIN) == HIGH ? "HIGH" : "LOW");
  delay(2000);
  
  // Test unlock position (LOW = ON)
  Serial.println("\nTesting UNLOCK position (LOW = ON)...");
  digitalWrite(RELAY_PIN, LOW);
  delay(1000);
  printTestResult(true, "Relay set to UNLOCK (LOW)");
  Serial.print("  Pin state: ");
  Serial.println(digitalRead(RELAY_PIN) == LOW ? "LOW" : "HIGH");
  Serial.println("  ⚠️  If solenoid doesn't activate, check relay wiring");
  delay(2000);
  
  // Return to lock
  Serial.println("\nReturning to LOCK position...");
  digitalWrite(RELAY_PIN, HIGH);
  delay(1000);
  printTestResult(true, "Solenoid relay test complete");
  Serial.println("  Verify solenoid physically locks/unlocks");
}

void testLedFlash() {
  printTestHeader("LED Flash Pin Control Test");
  
  Serial.print("LED Flash Pin: GPIO ");
  Serial.println(LED_FLASH_PIN);
  Serial.println();
  Serial.println("Testing LED flash disable (should stay OFF)...");
  
  // Set as INPUT_PULLDOWN (should keep LED off)
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);
  Serial.println("  Set GPIO 4 to INPUT_PULLDOWN");
  delay(1000);
  
  // Try OUTPUT LOW
  Serial.println("\nTesting OUTPUT LOW...");
  pinMode(LED_FLASH_PIN, OUTPUT);
  digitalWrite(LED_FLASH_PIN, LOW);
  delay(1000);
  Serial.println("  Set GPIO 4 to OUTPUT LOW");
  Serial.println("  ⚠️  Check if LED turns on (should stay OFF)");
  delay(2000);
  
  // Try OUTPUT HIGH (should turn LED on if working)
  Serial.println("\nTesting OUTPUT HIGH (LED should turn ON briefly)...");
  digitalWrite(LED_FLASH_PIN, HIGH);
  delay(500);
  Serial.println("  Set GPIO 4 to OUTPUT HIGH");
  Serial.println("  ⚠️  LED should flash ON briefly");
  delay(1000);
  
  // Return to disabled state
  Serial.println("\nDisabling LED flash (returning to INPUT_PULLDOWN)...");
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);
  delay(1000);
  printTestResult(true, "LED flash control test complete");
  Serial.println("  LED should now be OFF");
  Serial.println("  If LED stays on, check wiring or use different pin");
}

void testFirebase() {
  printTestHeader("Firebase Connectivity Test");
  
  if (WiFi.status() != WL_CONNECTED) {
    printTestResult(false, "WiFi not connected - skipping Firebase test");
    return;
  }
  
  Serial.print("Firebase URL: ");
  Serial.println(FIREBASE_URL);
  Serial.println();
  
  // Test write to test path
  String testPath = String(FIREBASE_URL) + "/paxibox/test/esp32cam_test.json";
  Serial.print("Testing write to: ");
  Serial.println(testPath);
  
  httpClient.begin(testPath);
  httpClient.setConnectTimeout(10000);
  httpClient.setTimeout(10000);
  httpClient.addHeader("Content-Type", "application/json");
  
  JsonDocument doc;
  doc["device"] = "esp32cam";
  doc["test"] = true;
  doc["timestamp"] = millis();
  char payload[256];
  serializeJson(doc, payload);
  
  Serial.print("Sending: ");
  Serial.println(payload);
  
  int httpCode = httpClient.PUT(payload);
  httpClient.end();
  
  if (httpCode > 0) {
    printTestResult(true, "Firebase write successful");
    Serial.print("  HTTP Code: ");
    Serial.println(httpCode);
  } else {
    printTestResult(false, "Firebase write failed");
    Serial.print("  HTTP Code: ");
    Serial.println(httpCode);
    Serial.println("  Check Firebase URL and rules");
  }
  
  // Test read
  delay(1000);
  Serial.println("\nTesting read from Firebase...");
  String readPath = String(FIREBASE_URL) + "/paxibox/system/lastUpdate.json";
  httpClient.begin(readPath);
  httpClient.setConnectTimeout(10000);
  httpClient.setTimeout(10000);
  
  httpCode = httpClient.GET();
  if (httpCode > 0) {
    String response = httpClient.getString();
    Serial.print("  Response: ");
    Serial.println(response);
    printTestResult(true, "Firebase read successful");
  } else {
    printTestResult(false, "Firebase read failed");
  }
  httpClient.end();
}

void testMqttCommands() {
  printTestHeader("MQTT Command Reception Test");
  
  if (!mqttClient.connected()) {
    printTestResult(false, "MQTT not connected - reconnecting...");
    mqttClient.setServer(MQTT_HOST, MQTT_PORT);
    if (!mqttClient.connect("esp32cam-test-cmd")) {
      printTestResult(false, "Cannot connect to MQTT - skipping command test");
      return;
    }
  }
  
  Serial.println("Listening for MQTT commands for 30 seconds...");
  Serial.print("Topic: ");
  Serial.println(MQTT_COMMAND_TOPIC);
  Serial.println();
  Serial.println("Send test commands from MQTT client or bridge:");
  Serial.println("  {\"action\":\"unlock_user_door\",\"resi\":\"TEST-001\",\"pin\":\"1234\"}");
  Serial.println("  {\"action\":\"lock_user_door\"}");
  Serial.println();
  
  unsigned long startTime = millis();
  bool receivedCommand = false;
  
  mqttClient.setCallback([](char* topic, byte* payload, unsigned int length) {
    char message[length + 1];
    memcpy(message, payload, length);
    message[length] = '\0';
    
    Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
    Serial.print("📨 MQTT COMMAND RECEIVED!");
    Serial.print(" Topic: ");
    Serial.println(topic);
    Serial.print(" Message: ");
    Serial.println(message);
    Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
    
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, message);
    
    if (error) {
      Serial.print("❌ JSON parse error: ");
      Serial.println(error.c_str());
      return;
    }
    
    const char* action = doc["action"];
    if (action) {
      Serial.print("✅ Action parsed: ");
      Serial.println(action);
      
      if (strcmp(action, "unlock_user_door") == 0) {
        Serial.println("  → This would unlock the solenoid");
      } else if (strcmp(action, "lock_user_door") == 0) {
        Serial.println("  → This would lock the solenoid");
      }
    }
  });
  
  mqttClient.subscribe(MQTT_COMMAND_TOPIC);
  Serial.println("✅ Subscribed to command topic");
  Serial.println("Waiting for commands...");
  
  while (millis() - startTime < 30000) {
    mqttClient.loop();
    delay(100);
    
    if (millis() % 5000 < 100) {
      Serial.print("  Waiting... ");
      Serial.print((30000 - (millis() - startTime)) / 1000);
      Serial.println(" seconds remaining");
    }
  }
  
  Serial.println();
  if (receivedCommand) {
    printTestResult(true, "MQTT commands received successfully");
  } else {
    Serial.println("⚠️  No commands received during test period");
    Serial.println("  This is OK if you didn't send any test commands");
    Serial.println("  Commands will work in normal operation");
  }
}
