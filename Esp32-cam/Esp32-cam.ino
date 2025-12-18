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
#define RELAY_PIN 12  // active LOW relay for solenoid (moved from GPIO 4 to avoid LED flash conflict)

// Flash LED control - ESP32-CAM AI-Thinker has LED flash on GPIO 4
// Keep GPIO 4 as INPUT and set LOW to disable LED flash
#define LED_FLASH_PIN 4   // LED flash pin - keep disabled

// === CONFIGURATION ===
// NOTE: For public repositories, do NOT commit real WiFi credentials.
//       Replace these placeholders locally before uploading to your device.
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "10.137.152.111"; 
const uint16_t MQTT_PORT  = 1883;
const char* FIREBASE_URL  = "https://paxibox-default-rtdb.asia-southeast1.firebasedatabase.app";  // Update with your Firebase URL

// MQTT Topics
const char* MQTT_STATUS_TOPIC = "paxibox/esp32cam/status";
const char* MQTT_COMMAND_TOPIC = "paxibox/esp32cam/command";
const char* MQTT_NOTIFICATION_TOPIC = "paxibox/notifications";

// Weight Configuration
const float DEFAULT_CALIBRATION_FACTOR = -8500;  // Adjust based on your loadcell
float calibrationFactor = DEFAULT_CALIBRATION_FACTOR;
const float WEIGHT_DROP_THRESHOLD = 50.0;  // grams - minimum increase to detect package
const float WEIGHT_REMOVAL_THRESHOLD = 20.0;  // grams - threshold for package removal
const unsigned long WEIGHT_CHECK_INTERVAL = 1000;  // 1 second
// Separate lock delays for courier and user workflows
const unsigned long COURIER_LOCK_DELAY = 10000;  // 10 seconds after courier door open
const unsigned long USER_LOCK_DELAY    = 15000;  // 15 seconds after user door open

// Camera Configuration
// Take a single optimized photo per delivery (website expects "a photo")
const int PHOTO_COUNT = 1;
const int PHOTO_INTERVAL = 5000;  // 5 seconds between photos (kept for compatibility)
const int JPEG_QUALITY = 12;  // Lower = smaller file (10-63, lower is better compression)

// === GLOBAL VARIABLES ===
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
HTTPClient httpClient;
HX711 scale;
camera_fb_t* fb = NULL;

// State Machine
enum DeliveryState {
  STATE_IDLE,
  STATE_COURIER_DELIVERING,
  STATE_USER_RETRIEVING
};
DeliveryState currentState = STATE_IDLE;

// Weight Tracking
float baselineWeight = 0;
float currentWeight = 0;
float lastWeight = 0;
bool weightStable = false;
unsigned long lastWeightCheck = 0;
unsigned long weightChangeTime = 0;

// Solenoid Control
bool solenoidLocked = true;  // Start locked
String currentResi = "";

// Camera
bool cameraReady = false;
unsigned long photoStartTime = 0;
int photosTaken = 0;

// Timing
unsigned long lastPublish = 0;
const unsigned long PUBLISH_INTERVAL = 2000;
unsigned long lastMqttReconnectAttempt = 0;
const unsigned long MQTT_RECONNECT_INTERVAL = 5000;  // 5 seconds between reconnect attempts

// === FUNCTION DECLARATIONS ===
bool initCamera();
bool capturePhoto(String& base64Image);  // Optimized for Firebase upload (CIF size, quality 8)
bool captureTestPhoto(String& base64Image);  // Test photos use same optimized capture
String base64Encode(uint8_t* data, size_t length);
void ensureWifi();
void ensureMqtt();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void publishStatus();
void publishNotification(const char* message, const char* type);
void handleMqttCommand(JsonDocument& doc);
void unlockSolenoid();
void lockSolenoid();
void uploadImageToFirebase(const String& base64Image, int imageNumber);
void uploadTestPhotoToFirebase(const String& base64Image);
void updateFirebasePackageStatus(const char* status);
void updateFirebaseExpiry(int daysFromNow);
void updateFirebaseWeight(float weight);
void updateFirebaseSystemState(bool courierActive, bool userActive);
void updateFirebaseUserDoorOpened();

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
  
  // Frame size and quality
  if(psramFound()){
    config.frame_size = FRAMESIZE_UXGA;
    config.jpeg_quality = JPEG_QUALITY;
    config.fb_count = 2;
  } else {
    config.frame_size = FRAMESIZE_SVGA;
    config.jpeg_quality = JPEG_QUALITY;
    config.fb_count = 1;
  }

  // Initialize camera
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed with error 0x%x", err);
    return false;
  }
  
  // Disable LED flash to prevent overheating
  // Get sensor control and disable LED
  sensor_t *s = esp_camera_sensor_get();
  if (s != NULL) {
    s->set_brightness(s, 0);  // Set brightness to minimum
    s->set_saturation(s, -2);  // Reduce saturation (less processing = less heat)
  }
  
  Serial.println("Camera initialized successfully (LED flash disabled)");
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

bool capturePhoto(String& base64Image) {
  // Check if camera is initialized
  if (!cameraReady) {
    Serial.println("Camera not ready - attempting reinitialization...");
    cameraReady = initCamera();
    if (!cameraReady) {
      Serial.println("Camera initialization failed");
      return false;
    }
  }
  
  // Get sensor control to temporarily change settings for optimized upload
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL) {
    Serial.println("Failed to get camera sensor");
    return false;
  }
  
  // Save current settings
  framesize_t originalFrameSize = s->status.framesize;
  int originalQuality = s->status.quality;
  int originalBrightness = s->status.brightness;
  int originalSaturation = s->status.saturation;
  int originalContrast = s->status.contrast;
  
  // Set smaller frame size and lower quality for faster uploads
  // Use smallest possible frame size for Firebase Realtime Database (string storage)
  // FRAMESIZE_QQVGA = 160x120 (smallest standard frame size available)
  // Target: <30KB base64 to fit in Firebase
  s->set_framesize(s, FRAMESIZE_QQVGA);  // 160x120 pixels (smallest available)
  s->set_quality(s, 63);  // Maximum compression (63 = lowest quality = smallest file)
  
  // Maximum compression settings to minimize file size
  s->set_brightness(s, -2);  // Darker = smaller file
  s->set_saturation(s, -2);  // Less color = smaller file
  s->set_contrast(s, -2);  // Lower contrast = smaller file
  // Note: Grayscale effect might not be available on all cameras, so we'll skip it
  
  // Return any previous frame buffer if it exists
  if (fb != NULL) {
    esp_camera_fb_return(fb);
    fb = NULL;
  }
  
  // Delay longer for camera to adjust to new settings (especially quality changes)
  delay(500);  // Increased delay to ensure settings are applied
  Serial.println("Camera settings applied, waiting for stabilization...");
  
  // Capture frame
  fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera capture failed - esp_camera_fb_get() returned NULL");
    Serial.println("Possible causes: Camera busy, memory issue, or hardware problem");
    // Restore original settings before returning
    s->set_framesize(s, originalFrameSize);
    s->set_quality(s, originalQuality);
    s->set_brightness(s, originalBrightness);
    s->set_saturation(s, originalSaturation);
    s->set_contrast(s, originalContrast);
    return false;
  }

  size_t frameLen = fb->len;
  Serial.printf("Frame captured: %d bytes (raw JPEG)\n", frameLen);
  Serial.printf("Expected base64 size: ~%d chars\n", (int)(frameLen * 1.33));  // Base64 is ~33% larger
  
  // Convert to base64 string (for Firebase storage as text/blob)
  base64Image = base64Encode(fb->buf, frameLen);
  
  // Return frame buffer
  esp_camera_fb_return(fb);
  fb = NULL;
  
  // Restore original camera settings
  s->set_framesize(s, originalFrameSize);
  s->set_quality(s, originalQuality);
  s->set_brightness(s, originalBrightness);
  s->set_saturation(s, originalSaturation);
  s->set_contrast(s, originalContrast);
  
  Serial.printf("Photo captured: %d bytes, base64: %d chars\n", frameLen, base64Image.length());
  return true;
}

bool captureTestPhoto(String& base64Image) {
  // Test photos use the same optimized capture function
  return capturePhoto(base64Image);
}

// === SOLENOID CONTROL ===
void unlockSolenoid() {
  Serial.println("unlockSolenoid() called");
  Serial.print("Current solenoid state: ");
  Serial.println(solenoidLocked ? "LOCKED" : "UNLOCKED");
  
  if (!solenoidLocked) {
    Serial.println("Solenoid already unlocked, skipping");
    return;
  }
  
  Serial.print("Setting RELAY_PIN (GPIO ");
  Serial.print(RELAY_PIN);
  Serial.println(") to LOW...");
  digitalWrite(RELAY_PIN, HIGH);   // active LOW → ON
  solenoidLocked = false;
  Serial.println("✅ Solenoid UNLOCKED - Relay pin is LOW");
  publishNotification("User door unlocked", "info");
  
  // Ensure LED flash stays OFF (GPIO 4)
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);
}

void lockSolenoid() {
  Serial.println("lockSolenoid() called");
  if (solenoidLocked) {
    Serial.println("Solenoid already locked, skipping");
    return;
  }
  Serial.print("Setting RELAY_PIN (GPIO ");
  Serial.print(RELAY_PIN);
  Serial.println(") to HIGH...");
  digitalWrite(RELAY_PIN, LOW);  // OFF
  solenoidLocked = true;
  Serial.println("✅ Solenoid LOCKED - Relay pin is HIGH");
  publishNotification("User door locked", "info");
  
  // Ensure LED flash stays OFF (GPIO 4)
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);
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
    Serial.print("Error code: ");
    Serial.println(error.code());
    return;
  }
  
  // Debug: Print parsed JSON keys
  Serial.println("Parsed JSON keys:");
  for (JsonPair pair : doc.as<JsonObject>()) {
    Serial.print("  Key: ");
    Serial.print(pair.key().c_str());
    Serial.print(" = ");
    if (pair.value().is<const char*>()) {
      Serial.println(pair.value().as<const char*>());
    } else {
      Serial.println("(not a string)");
    }
  }

  handleMqttCommand(doc);
}

void handleMqttCommand(JsonDocument& doc) {
  const char* action = doc["action"];
  if (!action) return;

  if (strcmp(action, "unlock_user_door") == 0) {
    const char* resi = doc["resi"];
    const char* pin = doc["pin"];  // PIN verification should be done on website/Firebase
    
    Serial.println("=== UNLOCK_USER_DOOR COMMAND RECEIVED ===");
    Serial.print("Resi: ");
    Serial.println(resi ? resi : "NULL");
    Serial.print("PIN: ");
    Serial.println(pin ? pin : "NULL");
    
    if (resi) {
      currentResi = String(resi);
      Serial.print("Processing unlock for resi: ");
      Serial.println(currentResi);
      
      currentState = STATE_USER_RETRIEVING;
      Serial.println("Calling unlockSolenoid()...");
      unlockSolenoid();
      weightChangeTime = millis();  // reuse as generic timer for user lock
      Serial.print("Weight change time set to: ");
      Serial.println(weightChangeTime);
      
      updateFirebaseSystemState(false, true);  // userActive = true
      updateFirebaseUserDoorOpened();          // track last user door open for dashboard
      publishStatus();  // Immediately publish status to update door state via MQTT
      publishNotification("User retrieval started", "user");
      Serial.println("=== UNLOCK_USER_DOOR PROCESSING COMPLETE ===");
    } else {
      Serial.println("ERROR: No resi provided in unlock_user_door command!");
    }
    
  } else if (strcmp(action, "unlock_courier_door") == 0) {
    const char* resi = doc["resi"];
    
    if (resi) {
      currentResi = String(resi);
      Serial.print("Unlock courier door command received for resi: ");
      Serial.println(currentResi);
      
      currentState = STATE_COURIER_DELIVERING;
      unlockSolenoid();
      baselineWeight = currentWeight;  // Set baseline before delivery
      photoStartTime = millis();
      photosTaken = 0;
      updateFirebaseSystemState(true, false);  // courierActive = true
      updateFirebasePackageStatus("in_progress");
      publishNotification("Courier delivery started", "courier");
    }
    
  } else if (strcmp(action, "lock_door") == 0) {
    unlockSolenoid();
    currentState = STATE_IDLE;
    updateFirebaseSystemState(false, false);
    publishNotification("Door unlocked", "info");
    
  } else if (strcmp(action, "take_photo") == 0) {
    // Take a photo and upload to Firebase as base64 string (blob/text format)
    // Images are stored as base64 strings in Firebase Realtime Database
    String base64Image;
    
    Serial.println("=== TAKE_PHOTO COMMAND RECEIVED ===");
    
    // Debug: Check if resi exists in JSON
    const char* resi = nullptr;
    if (doc.containsKey("resi")) {
      resi = doc["resi"];
      Serial.print("✅ Resi found in JSON: ");
      Serial.println(resi);
    } else {
      Serial.println("❌ Resi NOT found in JSON document");
      Serial.println("Available keys in JSON:");
      for (JsonPair pair : doc.as<JsonObject>()) {
        Serial.print("  - ");
        Serial.println(pair.key().c_str());
      }
    }
    
    if (resi && strlen(resi) > 0) {
      Serial.print("✅ Resi provided: ");
      Serial.println(resi);
    } else {
      Serial.println("⚠️  No resi provided - photo will be captured but not uploaded");
    }
    
    if (captureTestPhoto(base64Image)) {
      Serial.println("Photo captured successfully");
      Serial.print("Base64 image size: ");
      Serial.print(base64Image.length());
      Serial.println(" bytes");
      
      if (resi && strlen(resi) > 0) {
        // Upload to package images folder
        String resiStr = String(resi);
        String oldResi = currentResi;  // Save current resi
        currentResi = resiStr;  // Set current resi for upload function
        
        // Use timestamp-based image number to avoid overwriting
        unsigned long timestamp = millis();
        int imageNumber = (int)(timestamp % 100000);  // Use last 5 digits of timestamp
        
        Serial.print("Uploading photo to package: ");
        Serial.println(resiStr);
        Serial.print("Image number: ");
        Serial.println(imageNumber);
        
        uploadImageToFirebase(base64Image, imageNumber);
        
        // Restore previous resi if it was set
        if (oldResi.length() > 0) {
          currentResi = oldResi;
        }
        
        publishNotification("Photo uploaded to package", "info");
        Serial.println("=== PHOTO UPLOAD COMPLETE ===");
      } else {
        // Upload to test location (if needed)
        Serial.println("No resi provided - photo captured but not uploaded");
        publishNotification("Photo captured (no resi - not uploaded)", "info");
        Serial.println("=== PHOTO CAPTURE COMPLETE ===");
      }
    } else {
      Serial.println("Failed to capture photo");
      publishNotification("Failed to capture photo", "error");
      Serial.println("=== TAKE_PHOTO FAILED ===");
    }

  } else if (strcmp(action, "calibrate_loadcell") == 0) {
    // Tare the scale and reset baselines
    scale.tare();
    baselineWeight = 0;
    currentWeight = 0;
    lastWeight = 0;
    weightStable = false;
    publishNotification("Loadcell calibrated (tare complete)", "info");
    Serial.println("Loadcell calibrated (tare)");

  } else if (strcmp(action, "set_calibration_factor") == 0) {
    // Set a new calibration factor from MQTT
    if (doc.containsKey("factor")) {
      calibrationFactor = doc["factor"];
      scale.set_scale(calibrationFactor);
      publishNotification("Loadcell calibration factor updated", "info");
      Serial.print("Calibration factor set to: ");
      Serial.println(calibrationFactor);
    } else {
      publishNotification("Calibration factor not provided", "info");
      Serial.println("Calibration factor not provided in MQTT message");
    }

  } else if (strcmp(action, "ping") == 0) {
    // Simple test command
    publishNotification("ESP32-CAM is online (ping)", "info");
    Serial.println("Ping received - ESP32-CAM is online");
  }
}

// === MQTT PUBLISHING ===
void publishStatus() {
  if (!mqttClient.connected()) return;
  
  JsonDocument doc;
  doc["device"] = "esp32cam";
  // Send weight directly without scaling (weight is already in grams from readWeightFiltered)
  doc["weight_g"] = currentWeight;
  doc["delta_g"] = currentWeight - baselineWeight;
  doc["solenoid_locked"] = solenoidLocked ? 1 : 0;
  doc["state"] = currentState;
  doc["timestamp"] = millis();

  char payload[256];
  serializeJson(doc, payload);
  mqttClient.publish(MQTT_STATUS_TOPIC, payload);
}

void publishNotification(const char* message, const char* type) {
  if (!mqttClient.connected()) return;
  
  JsonDocument doc;
  doc["device"] = "esp32cam";
  doc["message"] = message;
  doc["type"] = type;
  doc["timestamp"] = millis();

  char payload[256];
  serializeJson(doc, payload);
  mqttClient.publish(MQTT_NOTIFICATION_TOPIC, payload);
}

// === FIREBASE FUNCTIONS ===
void uploadImageToFirebase(const String& base64Image, int imageNumber) {
  if (currentResi.length() == 0) return;
  
  // Check WiFi connection first
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected, cannot upload photo");
    return;
  }
  
  // Firebase Realtime Database REST API path
  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/images/image" + String(imageNumber) + ".json";
  
  Serial.printf("Uploading image %d to: %s\n", imageNumber, path.c_str());
  Serial.printf("Payload size: %d bytes (base64)\n", base64Image.length());
  
  Serial.printf("WiFi IP: %s\n", WiFi.localIP().toString().c_str());
  
  // Close any existing connection first
  httpClient.end();
  delay(100);
  
  // Begin new connection with improved settings
  if (!httpClient.begin(path)) {
    Serial.println("Failed to begin HTTP connection");
    return;
  }
  
  httpClient.setConnectTimeout(30000);  // 30 second connection timeout (increased)
  httpClient.setTimeout(90000);  // 90 second response timeout (increased for large payloads)
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.addHeader("Connection", "close");
  
  // Create JSON object with data and timestamp
  // Store base64 string in "data" field - dashboard will convert to image
  JsonDocument doc;
  doc["data"] = base64Image;  // Base64 string stored as text
  doc["timestamp"] = millis();
  
  String jsonPayload;
  serializeJson(doc, jsonPayload);
  
  Serial.println("Sending PUT request...");
  Serial.printf("JSON payload size: %d bytes\n", jsonPayload.length());
  Serial.printf("Base64 image size: %d chars\n", base64Image.length());
  
  // Firebase Realtime Database has practical limits on payload size
  // If payload is too large, warn (typical limit is ~256KB per node, but HTTP may fail earlier)
  if (jsonPayload.length() > 50000) {  // ~50KB warning threshold
    Serial.println("⚠️  WARNING: Payload is large, may fail to upload");
    Serial.println("   Consider reducing image quality or frame size further");
  }
  
  int httpResponseCode = httpClient.PUT(jsonPayload);
  
  if (httpResponseCode > 0) {
    Serial.printf("✅ Image %d uploaded to Firebase: HTTP %d\n", imageNumber, httpResponseCode);
    Serial.println("   Image stored as base64 string in Firebase - dashboard will convert to image");
  } else {
    Serial.printf("❌ Firebase upload failed: HTTP %d\n", httpResponseCode);
    Serial.printf("Path: %s\n", path.c_str());
    Serial.printf("Error: %s\n", httpClient.errorToString(httpResponseCode).c_str());
    if (httpResponseCode == -3) {
      Serial.println("   Error -3: Payload too large - reduce image size/quality");
    }
    
    // Additional diagnostics
    Serial.printf("WiFi Status: %d\n", WiFi.status());
    Serial.printf("WiFi Connected: %s\n", WiFi.status() == WL_CONNECTED ? "YES" : "NO");
  }
  
  httpClient.end();
}

void uploadTestPhotoToFirebase(const String& base64Image) {
  // Check WiFi connection first
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected, cannot upload photo");
    return;
  }
  
  // Upload test photos to a dedicated test location
  // Path: paxibox/test/images/image{timestamp}.json
  unsigned long timestamp = millis();
  String path = String(FIREBASE_URL) + "/paxibox/test/images/image" + String(timestamp) + ".json";
  
  Serial.printf("Uploading test photo to: %s\n", path.c_str());
  Serial.printf("Payload size: %d bytes (base64)\n", base64Image.length());
  Serial.printf("WiFi RSSI: %d dBm\n", WiFi.RSSI());
  Serial.printf("WiFi IP: %s\n", WiFi.localIP().toString().c_str());
  
  // Close any existing connection first
  httpClient.end();
  delay(100);
  
  // Begin new connection with improved settings
  if (!httpClient.begin(path)) {
    Serial.println("Failed to begin HTTP connection");
    return;
  }
  
  httpClient.setConnectTimeout(30000);  // 30 second connection timeout (increased)
  httpClient.setTimeout(90000);  // 90 second response timeout (increased for large payloads)
  httpClient.addHeader("Content-Type", "application/json");
  httpClient.addHeader("Connection", "close");
  
  // Create JSON object with data and timestamp
  JsonDocument doc;
  doc["data"] = base64Image;
  doc["timestamp"] = timestamp;
  doc["type"] = "test";
  
  String jsonPayload;
  serializeJson(doc, jsonPayload);
  
  Serial.println("Sending PUT request...");
  Serial.printf("JSON payload size: %d bytes\n", jsonPayload.length());
  
  int httpResponseCode = httpClient.PUT(jsonPayload);
  
  if (httpResponseCode > 0) {
    Serial.printf("✅ Test photo uploaded to Firebase: HTTP %d\n", httpResponseCode);
    Serial.printf("Path: paxibox/test/images/image%lu\n", timestamp);
    String response = httpClient.getString();
    if (response.length() > 0) {
      Serial.printf("Response: %s\n", response.c_str());
    }
  } else {
    Serial.printf("❌ Firebase upload failed: HTTP %d\n", httpResponseCode);
    Serial.printf("Path: %s\n", path.c_str());
    Serial.printf("Error: %s\n", httpClient.errorToString(httpResponseCode).c_str());
    
    // Additional diagnostics
    Serial.printf("WiFi Status: %d\n", WiFi.status());
    Serial.printf("WiFi Connected: %s\n", WiFi.status() == WL_CONNECTED ? "YES" : "NO");
  }
  
  httpClient.end();
}

void updateFirebasePackageStatus(const char* status) {
  if (currentResi.length() == 0) return;
  
  // Update status field
  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/status.json";
  
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  
  // Firebase requires string values to be quoted JSON strings
  String statusValue = "\"" + String(status) + "\"";
  int httpResponseCode = httpClient.PUT(statusValue);
  
  if (httpResponseCode > 0) {
    Serial.printf("Firebase status updated to %s: HTTP %d\n", status, httpResponseCode);
  } else {
    Serial.printf("Firebase status update failed: HTTP %d\n", httpResponseCode);
    Serial.printf("Path: %s\n", path.c_str());
  }
  
  httpClient.end();
  
  // Update timestamp based on status
  unsigned long timestamp = millis();
  if (strcmp(status, "delivered") == 0) {
    path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/deliveredAt.json";
    httpClient.begin(path);
    httpClient.addHeader("Content-Type", "application/json");
    httpResponseCode = httpClient.PUT(String(timestamp));
    if (httpResponseCode <= 0) {
      Serial.printf("Failed to update deliveredAt: HTTP %d\n", httpResponseCode);
    }
    httpClient.end();
  } else if (strcmp(status, "completed") == 0) {
    path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/completedAt.json";
    httpClient.begin(path);
    httpClient.addHeader("Content-Type", "application/json");
    httpResponseCode = httpClient.PUT(String(timestamp));
    if (httpResponseCode <= 0) {
      Serial.printf("Failed to update completedAt: HTTP %d\n", httpResponseCode);
    }
    httpClient.end();

    // Set expiry (e.g., 3 days) for cleanup
    updateFirebaseExpiry(3);
  }
}

void updateFirebaseWeight(float weight) {
  if (currentResi.length() == 0) return;
  
  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/weight_g.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  int httpResponseCode = httpClient.PUT(String(weight));
  
  if (httpResponseCode > 0) {
    Serial.printf("Firebase weight updated: %.2f g (HTTP %d)\n", weight, httpResponseCode);
  } else {
    Serial.printf("Firebase weight update failed: HTTP %d\n", httpResponseCode);
  }
  
  httpClient.end();
}

void updateFirebaseExpiry(int daysFromNow) {
  if (currentResi.length() == 0) return;

  // Approximate expiry using millis; adjust in backend/website if real clock is needed
  unsigned long expiresInMs = (unsigned long)daysFromNow * 24UL * 60UL * 60UL * 1000UL;
  unsigned long expiresAt = millis() + expiresInMs;

  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/expiresAt.json";
  httpClient.begin(path);
  httpClient.addHeader("Content-Type", "application/json");
  int httpResponseCode = httpClient.PUT(String(expiresAt));
  if (httpResponseCode <= 0) {
    Serial.printf("Failed to set expiresAt: HTTP %d\n", httpResponseCode);
  }
  httpClient.end();
}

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

void updateFirebaseUserDoorOpened() {
  if (currentResi.length() == 0) return;

  String path = String(FIREBASE_URL) + "/paxibox/packages/" + currentResi + "/userOpenedAt.json";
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
  
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setKeepAlive(60);  // 60 second keepalive
  mqttClient.setSocketTimeout(15);  // 15 second socket timeout
  
  Serial.print("Attempting MQTT connection to ");
  Serial.print(MQTT_HOST);
  Serial.print(":");
  Serial.print(MQTT_PORT);
  Serial.print("...");
  
  // Create unique client ID using MAC address
  uint8_t mac[6];
  WiFi.macAddress(mac);
  String clientId = "esp32cam-";
  for (int i = 0; i < 6; i++) {
    if (mac[i] < 16) clientId += "0";
    clientId += String(mac[i], HEX);
  }
  
  Serial.print(" Client ID: ");
  Serial.print(clientId);
  Serial.print(" ...");
  
  if (mqttClient.connect(clientId.c_str())) {
    Serial.println(" connected!");
    mqttClient.subscribe(MQTT_COMMAND_TOPIC);
    Serial.print("Subscribed to: ");
    Serial.println(MQTT_COMMAND_TOPIC);
  } else {
    Serial.print(" failed, rc=");
    Serial.println(mqttClient.state());
  }
}

// === SETUP ===
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("=== Paxibox ESP32-CAM Starting ===");

  // Initialize Camera
  cameraReady = initCamera();
  if (!cameraReady) {
    Serial.println("WARNING: Camera initialization failed!");
  }

  // Initialize Loadcell
  scale.begin(HX_DT, HX_SCK);
  scale.set_scale(calibrationFactor);
  scale.tare();  // Set zero
  baselineWeight = 0;
  currentWeight = 0;
  Serial.println("HX711 loadcell initialized");

  // Initialize Solenoid Relay (on GPIO 12, away from LED flash on GPIO 4)
  pinMode(RELAY_PIN, OUTPUT);
  lockSolenoid();  // Start locked
  Serial.print("Solenoid relay initialized on GPIO ");
  Serial.println(RELAY_PIN);

  // Disable flash LED on GPIO 4 to prevent overheating
  // Set GPIO 4 as INPUT with pull-down to keep LED OFF
  pinMode(LED_FLASH_PIN, INPUT_PULLDOWN);
  // Alternative: Set as OUTPUT LOW if INPUT doesn't work
  // pinMode(LED_FLASH_PIN, OUTPUT);
  // digitalWrite(LED_FLASH_PIN, LOW);
  Serial.println("Flash LED disabled (GPIO 4 set to INPUT_PULLDOWN)");

  // Network Setup
  WiFi.mode(WIFI_STA);
  ensureWifi();
  ensureMqtt();

  Serial.println("ESP32-CAM ready! System in IDLE state.");
  Serial.println("User door is LOCKED");
}

// === LOADCELL HELPER FUNCTIONS ===
float readWeightFiltered() {
  float sum = 0;
  const int samples = 10;

  for (int i = 0; i < samples; i++) {
    sum += scale.get_units(1);  // HASIL SUDAH GRAM
    delay(5);
  }

  return sum / samples;
}

void resetWeightState() {
  weightStable = false;
  baselineWeight = currentWeight;
  lastWeight = currentWeight;
}
// === MAIN LOOP ===
void loop() {
  // Network maintenance
  ensureWifi();
  ensureMqtt();
  mqttClient.loop();

  // Read weight
  if (millis() - lastWeightCheck > WEIGHT_CHECK_INTERVAL) {
    lastWeightCheck = millis();
    currentWeight = readWeightFiltered();
    
    // Detect significant weight changes
    float weightDelta = currentWeight - lastWeight;
    
    switch (currentState) {
      case STATE_IDLE:
        baselineWeight = currentWeight;  // Update baseline
        break;

      case STATE_COURIER_DELIVERING:
        // Monitor for package drop (weight increase)
        if (weightDelta > WEIGHT_DROP_THRESHOLD && !weightStable) {
          weightStable = true;
          weightChangeTime = millis();
          Serial.printf("Package detected! Weight increased by %.2f g\n", weightDelta);
          publishNotification("Package dropped - Weight detected", "courier");
          
          // Update Firebase with weight
          updateFirebaseWeight(currentWeight);
          
          // Start taking photos
          if (cameraReady && photosTaken == 0) {
            photoStartTime = millis();
          }
        }
        
        // Take photos at intervals
        if (cameraReady && weightStable && photosTaken < PHOTO_COUNT) {
          if (millis() - photoStartTime >= photosTaken * PHOTO_INTERVAL) {
            String base64Image;
            if (capturePhoto(base64Image)) {
              photosTaken++;
              Serial.printf("Photo %d/%d captured\n", photosTaken, PHOTO_COUNT);
              // Upload image as base64 string (blob/text format) to Firebase
              uploadImageToFirebase(base64Image, photosTaken);
            }
          }
        }
        
        // Lock after delay
        if (weightStable && millis() - weightChangeTime > COURIER_LOCK_DELAY) {
          lockSolenoid();
          updateFirebasePackageStatus("delivered");
          updateFirebaseSystemState(false, false);  // courierActive = false
          currentState = STATE_IDLE;
          weightStable = false;
          Serial.println("Courier delivery completed - Door locked");
        }
        break;

      case STATE_USER_RETRIEVING:
        // Time-based user workflow: door stays open for USER_LOCK_DELAY after unlock
        if (weightChangeTime > 0 && millis() - weightChangeTime > USER_LOCK_DELAY) {
          lockSolenoid();
          // Treat as package retrieval finished after user open window
          updateFirebasePackageStatus("completed");
          updateFirebaseSystemState(false, false);  // userActive = false
          // Optionally set weight to zero if loadcell is functioning
          // updateFirebaseWeight(0);
          currentState = STATE_IDLE;
          currentResi = "";
          weightChangeTime = 0;
          Serial.println("User retrieval completed - Door locked (time-based)");
          publishNotification("User retrieval completed", "user");
        }
        break;
    }
    
    lastWeight = currentWeight;
  }

  // Detect weight decrease during courier delivery (potential theft)
  if (currentState == STATE_COURIER_DELIVERING && weightStable) {
    float delta = currentWeight - baselineWeight;
    if (delta < -WEIGHT_DROP_THRESHOLD) {
      publishNotification("WARNING: Weight decreased - Possible theft!", "security");
      Serial.println("SECURITY ALERT: Weight decreased during delivery!");
    }
  }
  
  // Temporary workflow without weight detection (until loadcell is repaired)
  // Use time-based triggers instead
  switch (currentState) {
    case STATE_COURIER_DELIVERING:
      // Start taking photos immediately (since we can't detect weight)
      if (cameraReady && photosTaken == 0) {
        photoStartTime = millis();
        photosTaken = 1;  // Mark as started
        Serial.println("Courier delivery started - Taking photos (weight detection disabled)");
      }
      
      // Take photos at intervals
      if (cameraReady && photosTaken > 0 && photosTaken <= PHOTO_COUNT) {
        if (millis() - photoStartTime >= (photosTaken - 1) * PHOTO_INTERVAL) {
          String base64Image;
          if (capturePhoto(base64Image)) {
            Serial.printf("Photo %d/%d captured\n", photosTaken, PHOTO_COUNT);
            // Upload image as base64 string (blob/text format) to Firebase
            uploadImageToFirebase(base64Image, photosTaken);
            photosTaken++;
            if (photosTaken > PHOTO_COUNT) {
              weightChangeTime = millis();  // Start lock timer after last photo
            }
          }
        }
      }
      
      // Lock after delay (30 seconds after last photo, or use MQTT command)
      if (photosTaken > PHOTO_COUNT && millis() - weightChangeTime > COURIER_LOCK_DELAY) {
        lockSolenoid();
        updateFirebasePackageStatus("delivered");
        updateFirebaseSystemState(false, false);  // courierActive = false
        currentState = STATE_IDLE;
        weightStable = false;
        photosTaken = 0;
        Serial.println("Courier delivery completed - Door locked (time-based)");
      }
      break;

    case STATE_USER_RETRIEVING:
      // For user retrieval, lock after delay or use MQTT command
      // User can manually send lock_door command when done
      break;
  }

  // Publish status periodically
  if (millis() - lastPublish > PUBLISH_INTERVAL) {
    lastPublish = millis();
    publishStatus();
    
    // Update Firebase weight periodically (DISABLED - loadcell broken)
    // if (currentResi.length() > 0 && (currentState == STATE_COURIER_DELIVERING || currentState == STATE_USER_RETRIEVING)) {
    //   updateFirebaseWeight(currentWeight);
    // }
  }

  delay(100);  // Small delay for stability
}
