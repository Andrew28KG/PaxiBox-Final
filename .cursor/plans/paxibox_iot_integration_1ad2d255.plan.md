---
name: Paxibox IoT Integration
overview: Complete integration of ESP32-S3 and ESP32-CAM microcontrollers with MQTT communication, Firebase database, and website for the Paxibox smart delivery box system. This includes updating both .ino files to implement the full courier and user workflows, setting up MQTT topics and message handling, defining Firebase database structure, and creating integration documentation.
todos: []
---

# Paxibox IoT System Integration Plan

## Overview

This plan integrates two ESP32 microcontrollers (ESP32-S3 DevKit and ESP32-CAM) with MQTT messaging, Firebase Realtime Database, and a web interface to create a complete smart delivery box system.

## System Architecture

```mermaid
flowchart TB
    Website[Website HTML/JS] -->|HTTP/WebSocket| Firebase[Firebase Realtime DB]
    Website -->|MQTT Commands| MQTT[MQTT Broker]
    
    ESP32S3[ESP32-S3 DevKit] -->|Publish/Subscribe| MQTT
    ESP32CAM[ESP32-CAM] -->|Publish/Subscribe| MQTT
    
    Firebase -->|State Updates| Website
    MQTT -->|Commands| ESP32S3
    MQTT -->|Commands| ESP32CAM
    ESP32S3 -->|Sensor Data| MQTT
    ESP32CAM -->|Weight/Images| MQTT
    
    ESP32S3 -->|Controls| Servo[Servo Motor]
    ESP32S3 -->|Reads| Sensors[Sensors: PIR, Ultrasonic, Vibration]
    ESP32CAM -->|Controls| Solenoid[Solenoid Lock]
    ESP32CAM -->|Reads| Loadcell[Loadcell HX711]
    ESP32CAM -->|Captures| Camera[Camera Module]
```

## 1. MQTT Topic Structure

Define MQTT topics for bidirectional communication:

**Topics:**

- `paxibox/esp32s3/status` - ESP32-S3 publishes sensor data
- `paxibox/esp32s3/command` - ESP32-S3 subscribes to commands
- `paxibox/esp32cam/status` - ESP32-CAM publishes weight/images
- `paxibox/esp32cam/command` - ESP32-CAM subscribes to commands
- `paxibox/notifications` - System-wide notifications

**Message Formats (JSON):**

- Status: `{"device":"esp32s3","distance_cm":15.5,"pir":1,"vibration":0,"fullness_percent":45,"timestamp":1234567890}`
- Commands: `{"action":"unlock_courier_door","resi":"ABC123"}`
- Weight: `{"device":"esp32cam","weight_g":1250,"delta":250,"timestamp":1234567890}`

## 2. Firebase Database Structure

Create Firebase Realtime Database schema:

```
paxibox/
├── packages/
│   └── {resi_number}/
│       ├── resi: "ABC123"
│       ├── status: "pending" | "in_progress" | "delivered" | "completed"
│       ├── createdAt: timestamp
│       ├── deliveredAt: timestamp
│       ├── completedAt: timestamp
│       ├── images/
│       │   ├── image1: "base64_or_url"
│       │   ├── image2: "base64_or_url"
│       │   └── image3: "base64_or_url"
│       └── weight_g: number
├── system/
│   ├── currentPackage: "resi_number" | null
│   ├── courierActive: boolean
│   ├── userActive: boolean
│   └── lastUpdate: timestamp
└── settings/
    └── userPin: "encrypted_pin"
```

## 3. ESP32-S3 DevKit Updates ([Esp32-S3.ino](Esp32-S3.ino))

### Changes Required:

**3.1 Replace Stepper Motor with Servo Motor**

- Remove stepper motor code (IN1-IN4 pins, stepCW, stepCCW functions)
- Add `#include <ESP32Servo.h>`
- Define servo pin (e.g., `#define SERVO_PIN 15`)
- Implement `unlockCourierDoor()` and `lockCourierDoor()` functions using servo angles

**3.2 Add MQTT Subscription Handler**

- Subscribe to `paxibox/esp32s3/command` topic
- Implement `mqttCallback()` function to handle:
  - `unlock_courier_door` - Unlock servo, disable vibration sensor
  - `lock_courier_door` - Lock servo, enable vibration sensor
  - `enable_sensors` / `disable_sensors` - Control sensor monitoring

**3.3 Implement State Machine**

- **Idle State**: All sensors active, publish status every 2s, monitor vibration for security
- **Courier Active State**: Vibration disabled, motion sensor active, ultrasonic active, servo unlocked
- **User Active State**: All sensors disabled (controlled via MQTT)

**3.4 Enhanced Sensor Reading**

- Calculate box fullness percentage from ultrasonic distance
- Vibration sensor with threshold detection for security alerts
- Publish vibration alerts to `paxibox/notifications` topic

**3.5 MQTT Publishing**

- Publish to `paxibox/esp32s3/status` with: distance, PIR state, vibration state, fullness percentage, timestamp
- Publish notifications for security events

## 4. ESP32-CAM Updates ([Esp32-cam.ino](Esp32-cam.ino))

### Changes Required:

**4.1 Add Camera Functionality**

- Add `#include "esp_camera.h"`
- Configure camera pins for ESP32-CAM module
- Implement `capturePhoto()` function returning base64 encoded image
- Take 3 photos with 5-second intervals during courier delivery

**4.2 Add MQTT Integration**

- Add WiFi and MQTT client libraries
- Connect to same MQTT broker as ESP32-S3
- Subscribe to `paxibox/esp32cam/command` topic
- Publish to `paxibox/esp32cam/status` topic

**4.3 Implement Weight Monitoring**

- Track weight changes (delta) to detect package drop/removal
- Publish weight updates to MQTT
- Detect weight decrease (potential theft) and send alert

**4.4 Implement Delivery Workflow**

- **Courier Mode**: 
  - Receive unlock command via MQTT
  - Monitor weight for increase (package drop)
  - Take 3 photos at 5-second intervals
  - Upload images to Firebase (via MQTT or direct HTTP)
  - Wait 20 seconds after weight change, then lock
- **User Mode**:
  - Receive unlock command via MQTT (with PIN verification from website)
  - Monitor weight for decrease (package removal)
  - Wait 20 seconds after weight returns to ~0, then lock
  - Update Firebase package status to "completed"

**4.5 Solenoid Control**

- Replace test toggle code with state-based control
- Lock by default, unlock only on MQTT command

## 5. Workflow Implementation

### Courier Workflow:

1. Courier scans QR → Website → Enters resi number
2. Website checks Firebase → If resi exists, sends MQTT command to unlock
3. ESP32-S3: Receives unlock command → Unlocks servo, disables vibration
4. ESP32-S3: Detects motion → Publishes "courier active" notification
5. ESP32-CAM: Receives unlock command → Unlocks solenoid
6. ESP32-CAM: Monitors weight → Detects increase → Takes 3 photos → Uploads to Firebase
7. ESP32-CAM: After 20s delay → Locks solenoid
8. ESP32-S3: After motion stops → Waits 20s → Locks servo
9. Firebase: Updates package status to "delivered"

### User Workflow:

1. User checks website → Sees package status
2. User clicks "Open Door" → Enters PIN → Website sends MQTT unlock command
3. ESP32-CAM: Receives unlock → Unlocks solenoid, disables sensors
4. ESP32-CAM: Monitors weight → Detects decrease to ~0
5. ESP32-CAM: After 20s delay → Locks solenoid, updates Firebase to "completed"
6. Firebase: Sets deletion timer (3 days) for package data

## 6. Files to Create/Modify

### Modify:

- [Esp32-S3.ino](Esp32-S3.ino) - Complete rewrite with servo, state machine, MQTT handlers
- [Esp32-cam.ino](Esp32-cam.ino) - Add camera, MQTT, workflow logic

### Create:

- `firebase-schema.json` - Firebase database structure documentation
- `mqtt-topics.md` - MQTT topic and message format documentation
- `integration-guide.md` - Setup instructions for MQTT broker, Firebase, and wiring
- `libraries.txt` - Required Arduino libraries list

## 7. Implementation Details

### Servo Motor Control (ESP32-S3):

- Use 0-90° range for locked/unlocked positions
- Smooth movement with delays to prevent mechanical stress

### Camera Image Handling:

- Compress images (JPEG quality 10-12) before base64 encoding
- Split large base64 strings into multiple MQTT messages if needed
- Alternative: Upload directly to Firebase Storage via HTTP

### Weight Calibration:

- Implement tare function for zero calibration
- Track baseline weight and calculate deltas
- Threshold for "package dropped": +50g increase
- Threshold for "package removed": weight returns to baseline ±20g

### Error Handling:

- MQTT reconnection logic with exponential backoff
- WiFi reconnection handling
- Sensor failure detection and reporting
- Camera initialization error handling

## 8. Testing Checklist

- [ ] MQTT broker setup and connectivity
- [ ] Firebase database structure creation
- [ ] ESP32-S3 sensor readings and MQTT publishing
- [ ] ESP32-S3 servo control via MQTT commands
- [ ] ESP32-CAM camera capture and image encoding
- [ ] ESP32-CAM weight monitoring and MQTT publishing
- [ ] ESP32-CAM solenoid control via MQTT
- [ ] Full courier workflow end-to-end
- [ ] Full user workflow end-to-end
- [ ] Security alerts (vibration detection)
- [ ] Firebase data updates from both devices
- [ ] Website integration with MQTT and Firebase

## 9. Dependencies

**Arduino Libraries Required:**

- ESP32-S3: `WiFi`, `PubSubClient`, `ESP32Servo`, `ArduinoJson`
- ESP32-CAM: `WiFi`, `PubSubClient`, `esp_camera`, `HX711`, `ArduinoJson`, `HTTPClient` (for Firebase uploads)

**External Services:**

- MQTT Broker (Mosquitto, HiveMQ Cloud, or local server)
- Firebase Realtime Database
- Firebase Storage (optional, for image storage)

## 10. Configuration

Create configuration sections in both .ino files for:

- WiFi credentials
- MQTT broker address and port
- Firebase project URL and authentication
- Sensor thresholds and calibration values
- Timing constants (delays, intervals)