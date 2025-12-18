# PaxiBox - Smart Package Delivery System

Sistem IoT untuk smartbox yang terintegrasi dengan Firebase dan MQTT untuk manajemen paket otomatis.

## 📋 Daftar Isi

1. [Overview](#overview)
2. [Arsitektur Sistem](#arsitektur-sistem)
3. [Instalasi & Setup](#instalasi--setup)
4. [Konfigurasi Hardware](#konfigurasi-hardware)
5. [Konfigurasi Software](#konfigurasi-software)
6. [Firebase Setup](#firebase-setup)
7. [MQTT Setup](#mqtt-setup)
8. [Testing](#testing)
9. [Troubleshooting](#troubleshooting)
10. [Referensi Cepat](#referensi-cepat)

---

## Overview

PaxiBox adalah sistem smartbox yang terdiri dari:
- **ESP32-S3**: Mengontrol pintu depan (courier), sensor ultrasonik, PIR, dan vibration
- **ESP32-CAM**: Mengontrol pintu belakang (user), loadcell, kamera, dan solenoid lock
- **Firebase Realtime Database**: Penyimpanan data paket dan sistem state
- **MQTT Broker**: Komunikasi real-time antar device
- **Firebase-MQTT Bridge**: Menghubungkan Firebase dengan MQTT
- **Web Dashboard**: Interface untuk courier dan user

---

## Arsitektur Sistem

```
┌─────────────┐         ┌──────────────┐         ┌─────────────┐
│  ESP32-S3   │ ──MQTT──│              │         │  Firebase   │
│  (Courier)  │         │  MQTT Broker │         │  Database   │
└─────────────┘         │              │         └─────────────┘
                        │              │                  ▲
┌─────────────┐         │              │                  │
│  ESP32-CAM  │ ──MQTT──│              │                  │
│   (User)    │         └──────────────┘                  │
└─────────────┘                  ▲                        │
                                  │                        │
                        ┌─────────┴─────────┐              │
                        │                  │              │
                  ┌─────┴─────┐      ┌─────┴─────┐        │
                  │  Courier  │      │   User    │        │
                  │  Website  │      │  Website  │        │
                  └───────────┘      └───────────┘        │
                                                           │
                        ┌──────────────────────────────────┘
                        │
                  ┌─────┴─────┐
                  │  Bridge   │
                  │ (Node.js) │
                  └───────────┘
```

### Data Flow

1. **Courier Delivery Flow:**
   - Courier website → Firebase → Bridge → MQTT → ESP32-S3 & ESP32-CAM
   - ESP32-S3: Unlock servo door
   - ESP32-CAM: Unlock solenoid, detect weight, capture photos
   - Data → Firebase → Dashboard

2. **User Retrieval Flow:**
   - User website → Firebase → Bridge → MQTT → ESP32-CAM
   - ESP32-CAM: Unlock solenoid, detect package removal
   - Status update → Firebase → Dashboard

---

## Instalasi & Setup

### Prerequisites

- Node.js v16 atau lebih tinggi
- Arduino IDE dengan ESP32 board support
- MQTT Broker (Mosquitto atau cloud)
- Firebase project
- WiFi network

### Struktur Project

```
Paxibox/
├── Esp32-S3/              # ESP32-S3 firmware
├── Esp32-cam/             # ESP32-CAM firmware
├── PaxiBox_Courier/       # Courier website
├── PaxiBox_User/          # User website
├── firebase-mqtt-bridge.js # Bridge service
├── firebase-rules.json    # Firebase security rules
├── package.json           # Node.js dependencies
└── README.md              # Dokumentasi ini
```

---

## Konfigurasi Hardware

### ESP32-S3 DevKit

**Komponen:**
- Servo Motor (pintu courier)
- Ultrasonic Sensor HC-SR04 (deteksi kapasitas)
- PIR Motion Sensor
- Vibration Sensor SW-420

**Pin Connections:**

| Komponen | ESP32-S3 Pin |
|----------|--------------|
| Servo Signal | GPIO 15 |
| Ultrasonic TRIG | GPIO 5 |
| Ultrasonic ECHO | GPIO 18 |
| PIR Sensor | GPIO 26 |
| Vibration Sensor | GPIO 27 |

**Power Requirements:**
- Servo kecil (SG90): ~100-200mA → Bisa pakai ESP32-S3 5V
- Servo besar: >500mA → Perlu external 5V supply

### ESP32-CAM AI-Thinker

**Komponen:**
- Camera Module (integrated)
- Loadcell HX711
- Solenoid Door Lock 12V dengan Relay

**Pin Connections:**

| Komponen | ESP32-CAM Pin |
|----------|---------------|
| HX711 DT | GPIO 14 |
| HX711 SCK | GPIO 15 |
| Relay IN | GPIO 4 |
| Relay VCC | 5V |
| Relay GND | GND |

**Power Requirements:**
- ESP32-CAM: 5V minimum 500mA
- Solenoid: 12V terpisah (1-2A)
- Relay: 5V dari ESP32-CAM

**Solenoid Wiring:**
- Relay COM → 12V+ power supply
- Relay NO → Solenoid positive
- Solenoid negative → 12V- power supply
- **PENTING:** 12V GND harus dihubungkan ke ESP32-CAM GND (common ground)

**Relay Mode:**
- Relay aktif LOW: GPIO 4 = LOW → Solenoid unlock
- Jika relay aktif HIGH, ubah logika di code

### Wiring Diagram Lengkap

Lihat file `WIRING-GUIDE.md` untuk diagram detail (akan dihapus setelah konsolidasi).

---

## Konfigurasi Software

### 1. Arduino IDE Setup

1. **Install ESP32 Board Support:**
   - File → Preferences → Additional Board Manager URLs
   - Tambahkan: `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
   - Tools → Board → Boards Manager → Install "ESP32"

2. **Install Libraries:**
   - `PubSubClient` by Nick O'Leary
   - `ESP32Servo` by Kevin Harrington
   - `ArduinoJson` by Benoit Blanchon (v6.x)
   - `HX711` by Bogdan Necula
   - `esp32-camera` (termasuk dalam ESP32 board package)

3. **Select Board:**
   - ESP32-S3: Tools → Board → ESP32 Arduino → ESP32S3 Dev Module
   - ESP32-CAM: Tools → Board → ESP32 Arduino → ESP32 Camera (AI-Thinker)

### 2. Konfigurasi WiFi & MQTT

**⚠️ PENTING:** Sebelum push ke GitHub, pastikan untuk:
1. **Jangan commit** file dengan WiFi credentials
2. Gunakan file config terpisah atau environment variables
3. Update `.gitignore` untuk exclude file sensitif

**ESP32-S3 Configuration (`Esp32-S3/Esp32-S3.ino`):**
```cpp
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "YOUR_MQTT_BROKER_IP";
const uint16_t MQTT_PORT  = 1883;
const char* FIREBASE_URL  = "https://YOUR-PROJECT-ID.firebaseio.com";
```

**ESP32-CAM Configuration (`Esp32-cam/Esp32-cam.ino`):**
```cpp
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_HOST     = "YOUR_MQTT_BROKER_IP";
const uint16_t MQTT_PORT  = 1883;
const char* FIREBASE_URL  = "https://YOUR-PROJECT-ID.firebaseio.com";
```

### 3. Sensor Calibration

**ESP32-S3:**
- `BOX_DEPTH_CM`: Kedalaman box dalam cm
- `FULLNESS_THRESHOLD`: Jarak dari bawah saat box penuh (cm)
- `VIBRATION_THRESHOLD`: Threshold untuk deteksi getaran
- `SERVO_LOCK_ANGLE` & `SERVO_UNLOCK_ANGLE`: Sudut servo untuk lock/unlock

**ESP32-CAM:**
- `CALIBRATION_FACTOR`: Faktor kalibrasi loadcell (timbang dengan berat known)
- `WEIGHT_DROP_THRESHOLD`: Minimum peningkatan berat untuk deteksi paket (gram)
- `WEIGHT_REMOVAL_THRESHOLD`: Threshold untuk deteksi pengambilan paket (gram)

---

## Firebase Setup

### 1. Create Firebase Project

1. Buka [Firebase Console](https://console.firebase.google.com/)
2. Klik "Add project"
3. Nama project: "Paxibox"
4. Enable Google Analytics (opsional)
5. Create project

### 2. Enable Realtime Database

1. Firebase Console → Build → Realtime Database
2. Klik "Create Database"
3. Pilih lokasi (terdekat dengan region Anda)
4. Start in **test mode** untuk development

### 3. Update Database Rules

1. Firebase Console → Realtime Database → Rules
2. Copy isi dari `firebase-rules.json`
3. Paste ke Rules editor
4. Klik **Publish**

**Rules yang di-set:**
- ✅ Read/write access ke `paxibox/packages/`
- ✅ Read/write access ke `paxibox/system/`
- ✅ Read-only access ke `paxibox/settings/`
- ✅ Write access untuk `userOpenRequest` dan `courierUnlockRequest`

### 4. Get Firebase URL

1. Firebase Console → Realtime Database → Data
2. Copy database URL (format: `https://PROJECT-ID.firebaseio.com`)
3. Update `FIREBASE_URL` di kedua file `.ino`

**⚠️ PENTING:** 
- Jangan include `/paxibox` di URL
- Jangan ada trailing slash
- Code akan otomatis append path

### 5. Get Service Account Key (untuk Bridge)

1. Firebase Console → Project Settings → Service Accounts
2. Klik **Generate New Private Key**
3. Save file sebagai `service-account-key.json` di root folder
4. **⚠️ JANGAN commit file ini ke Git!**

**File location:**
```
C:/Users/andre/Documents/Gits/Paxibox/service-account-key.json
```

File ini sudah di-exclude di `.gitignore`.

### 6. Initialize Database Structure

Database akan otomatis terbuat saat device pertama kali connect. Atau bisa manual:

```json
{
  "paxibox": {
    "packages": {},
    "system": {
      "currentPackage": null,
      "courierActive": false,
      "userActive": false,
      "lastUpdate": 0
    },
    "settings": {
      "userPin": "hashed_pin_here"
    }
  }
}
```

---

## MQTT Setup

### Option 1: Local Mosquitto (Development)

**Install:**
```bash
# Windows (Chocolatey)
choco install mosquitto

# Linux
sudo apt-get install mosquitto mosquitto-clients

# macOS
brew install mosquitto
```

**Start Broker:**
```bash
mosquitto -c mosquitto.conf
```

**Default Config:**
```
listener 1883
allow_anonymous true
```

### Option 2: Cloud MQTT (Production)

1. Sign up untuk HiveMQ Cloud (free tier available)
2. Create cluster dan catat broker URL
3. Update `MQTT_HOST` di file `.ino` dengan broker URL
4. Update `MQTT_PORT` ke 8883 jika pakai TLS

### MQTT Topics

**Status Topics (Subscribe untuk monitoring):**
- `paxibox/esp32s3/status` - Sensor data dari ESP32-S3 (setiap 2 detik)
- `paxibox/esp32cam/status` - Weight & state dari ESP32-CAM (setiap 2 detik)
- `paxibox/notifications` - System notifications

**Command Topics (Publish untuk control):**
- `paxibox/esp32s3/command` - Commands ke ESP32-S3
- `paxibox/esp32cam/command` - Commands ke ESP32-CAM

### Message Formats

**ESP32-S3 Status:**
```json
{
  "device": "esp32s3",
  "distance_cm": 15.5,
  "pir": 1,
  "vibration": 0,
  "fullness_percent": 45.2,
  "servo_locked": 1,
  "state": 0,
  "timestamp": 1234567890
}
```

**ESP32-CAM Status:**
```json
{
  "device": "esp32cam",
  "weight_g": 1250.5,
  "delta_g": 250.0,
  "solenoid_locked": 1,
  "state": 0,
  "timestamp": 1234567890
}
```

**Commands:**
```json
// Unlock courier door
{"action": "unlock_courier_door", "resi": "ABC123456"}

// Unlock user door
{"action": "unlock_user_door", "resi": "ABC123456", "pin": "1234"}

// Lock door
{"action": "lock_door"}
```

### Testing MQTT

**Subscribe:**
```bash
mosquitto_sub -h YOUR_BROKER_IP -t "paxibox/#" -v
```

**Publish:**
```bash
mosquitto_pub -h YOUR_BROKER_IP -t "paxibox/esp32s3/command" -m '{"action":"unlock_courier_door","resi":"TEST123"}'
```

---

## Firebase-MQTT Bridge Setup

Bridge menghubungkan Firebase dengan MQTT broker.

### 1. Install Dependencies

```bash
cd C:/Users/andre/Documents/Gits/Paxibox
npm install
```

### 2. Configure Bridge

Edit `firebase-mqtt-bridge.js` dan update:
- MQTT broker IP (default: `10.137.152.111`)
- Firebase database URL (jika berbeda)

### 3. Run Bridge

```bash
npm start
```

Atau untuk development dengan auto-restart:
```bash
npm run dev
```

### 4. Run as Service (Windows)

```bash
npm install -g pm2
pm2 start firebase-mqtt-bridge.js --name paxibox-bridge
pm2 save
pm2 startup
```

### How Bridge Works

1. **Courier Website** → Write ke `/paxibox/system/courierUnlockRequest`
2. **Bridge** → Detect write → Send MQTT `unlock_courier_door` ke:
   - `paxibox/esp32s3/command`
   - `paxibox/esp32cam/command`
3. **User Website** → Write ke `/paxibox/system/userOpenRequest`
4. **Bridge** → Detect write → Send MQTT `unlock_user_door` ke:
   - `paxibox/esp32cam/command`

---

## Testing

### Prerequisites Checklist

- [ ] Firebase bridge running (`node firebase-mqtt-bridge.js`)
- [ ] ESP32-S3 powered dan connected ke WiFi/MQTT
- [ ] ESP32-CAM powered dan connected ke WiFi/MQTT
- [ ] MQTT broker running
- [ ] Firebase rules deployed
- [ ] Websites accessible

### Test 1: Create Package

1. Buka **PaxiBox_User** website
2. Navigate ke **"Add Package"** tab
3. Fill in: Title, Status: `pending`, Serial Number: `TEST-001`
4. Click **"Add Package"**
5. Verify di Firebase Console: `/paxibox/packages/TEST-001` exists

### Test 2: Courier Delivery

1. Buka **PaxiBox_Courier** website
2. Manual input atau scan barcode: `TEST-001`
3. **Expected:**
   - ✅ ESP32-S3 servo unlocks (courier door opens)
   - ✅ ESP32-CAM solenoid unlocks
   - ✅ Servo/solenoid auto-lock setelah 10-15 detik
   - ✅ Firebase status changes ke `"delivered"`

### Test 3: User Retrieval

1. Buka **PaxiBox_User** website
2. Navigate ke Dashboard
3. Click **"Open Smartbox"**
4. **Expected:**
   - ✅ ESP32-CAM solenoid unlocks
   - ✅ Solenoid auto-lock setelah 15 detik
   - ✅ Firebase status changes ke `"completed"`

### Test 4: Photo Capture

1. Perform courier delivery (Test 2)
2. Wait for photo capture
3. **Expected:**
   - ✅ Photo muncul di Firebase: `/paxibox/packages/TEST-001/images/image1`
   - ✅ Photo muncul di User website package gallery

### Test 5: Dashboard Real-Time Updates

1. Buka User dashboard
2. Monitor metrics saat perform Test 2 & 3:
   - ✅ Capacity updates
   - ✅ Weight updates
   - ✅ Door status (Locked/Unlocked)
   - ✅ Last Motion timestamp

### Quick Test Sequence (5 menit)

1. Create package: `TEST-QUICK`
2. Courier scan: `TEST-QUICK` → Servo unlock
3. User unlock: Dashboard → Open Smartbox → Solenoid unlock

Jika semua 3 step bekerja, core integration functional! 🎉

---

## Troubleshooting

### ESP32-S3 Issues

**Servo tidak bergerak:**
- ✅ Check power connection (5V dan GND)
- ✅ Verify signal wire di GPIO 15
- ✅ Check jika servo perlu external power supply
- ✅ Test servo dengan simple sweep code

**Sensor tidak membaca:**
- ✅ Check pin connections
- ✅ Verify sensor power
- ✅ Check Serial Monitor untuk error messages

**MQTT tidak connect:**
- ✅ Verify WiFi credentials
- ✅ Check MQTT broker IP
- ✅ Ensure broker running
- ✅ Check firewall settings

### ESP32-CAM Issues

**Camera tidak initialize:**
- ✅ Check power supply (perlu stable 5V, minimum 500mA)
- ✅ Verify camera module connection
- ✅ Check pin definitions

**Loadcell reading salah:**
- ✅ Recalibrate dengan known weight
- ✅ Check wiring (DT, SCK, E+/E-, A+/A-)
- ✅ Try swap A+ dan A- jika readings inverted

**Solenoid tidak bekerja:**
- ✅ Check 12V power supply
- ✅ Verify relay mode (LOW/HIGH)
- ✅ Check common ground antara 12V dan ESP32-CAM
- ✅ Test solenoid langsung dengan 12V

**Images tidak upload ke Firebase:**
- ✅ Verify Firebase URL
- ✅ Check WiFi connection
- ✅ Verify database rules allow writes
- ✅ Check image size (terlalu besar bisa timeout)

### MQTT Issues

**Messages tidak received:**
- ✅ Verify topic names match exactly (case-sensitive)
- ✅ Check MQTT broker logs
- ✅ Ensure devices subscribed ke correct topics
- ✅ Check Serial Monitor untuk MQTT connection status

**Connection drops:**
- ✅ Increase keepalive interval
- ✅ Check network stability
- ✅ Verify broker configuration

### Firebase Issues

**Database writes fail:**
- ✅ Check database rules
- ✅ Verify Firebase URL format
- ✅ Check authentication (jika enabled)
- ✅ Check Serial Monitor untuk HTTP error codes

**Permission denied:**
- ✅ Verify rules are published
- ✅ Check path matches exactly (case-sensitive)
- ✅ Ensure rules allow writes ke path yang digunakan

### Bridge Issues

**Bridge tidak connect ke MQTT:**
- ✅ Check MQTT broker running: `ping BROKER_IP`
- ✅ Verify broker port 1883 accessible
- ✅ Check firewall settings

**Bridge tidak detect Firebase changes:**
- ✅ Check service account key loaded correctly
- ✅ Verify Firebase database URL
- ✅ Check bridge logs untuk error messages

---

## Referensi Cepat

### MQTT Topics

**Subscribe (Receive):**
- `paxibox/esp32s3/status` - ESP32-S3 sensor data
- `paxibox/esp32cam/status` - ESP32-CAM weight/state
- `paxibox/notifications` - System notifications

**Publish (Send):**
- `paxibox/esp32s3/command` - Control ESP32-S3
- `paxibox/esp32cam/command` - Control ESP32-CAM

### Firebase Paths

**Package Data:**
- `paxibox/packages/{resi}/` - Package data
- `paxibox/packages/{resi}/images/image{1,2,3}` - Photos
- `paxibox/packages/{resi}/status` - Package status
- `paxibox/packages/{resi}/weight_g` - Weight
- `paxibox/packages/{resi}/fullness_percent` - Capacity

**System State:**
- `paxibox/system/currentPackage` - Current package resi
- `paxibox/system/courierActive` - Courier door state
- `paxibox/system/userActive` - User door state
- `paxibox/system/lastUpdate` - Last motion timestamp
- `paxibox/system/courierUnlockRequest` - Courier unlock trigger
- `paxibox/system/userOpenRequest` - User unlock trigger

**Settings:**
- `paxibox/settings/userPin` - User PIN (read-only)

### ESP32 Pin Reference

**ESP32-S3:**
- GPIO 15: Servo Signal
- GPIO 5: Ultrasonic TRIG
- GPIO 18: Ultrasonic ECHO
- GPIO 26: PIR Sensor
- GPIO 27: Vibration Sensor

**ESP32-CAM:**
- GPIO 4: Relay Control (solenoid)
- GPIO 14: HX711 DT
- GPIO 15: HX711 SCK

### Commands Quick Reference

**ESP32-S3:**
```json
// Unlock courier door
{"action": "unlock_courier_door", "resi": "ABC123"}

// Lock courier door
{"action": "lock_courier_door"}
```

**ESP32-CAM:**
```json
// Unlock user door
{"action": "unlock_user_door", "resi": "ABC123", "pin": "1234"}

// Unlock courier door
{"action": "unlock_courier_door", "resi": "ABC123"}

// Lock door
{"action": "lock_door"}

// Take photo
{"action": "take_photo", "resi": "ABC123"}
```

---

## Security Notes

### Before Pushing to GitHub

1. **✅ Update `.gitignore`** untuk exclude:
   - `service-account-key.json` (Firebase credentials)
   - File dengan WiFi credentials (jika menggunakan config terpisah)

2. **✅ Jangan commit:**
   - WiFi SSID dan password di file `.ino`
   - Firebase service account keys
   - MQTT broker credentials (jika ada)

3. **✅ Gunakan:**
   - Environment variables untuk sensitive data
   - Config template files
   - `.env` files (dan exclude di `.gitignore`)

### Production Security

1. **Firebase Rules:**
   - Implement authentication untuk production
   - Restrict write access berdasarkan user roles
   - Enable Firebase App Check

2. **MQTT:**
   - Use TLS/SSL (port 8883)
   - Implement username/password authentication
   - Use VPN untuk local broker

3. **WiFi:**
   - Use WPA2/WPA3 encryption
   - Separate IoT network (VLAN)
   - Regular password rotation

---

## Next Steps

Setelah semua test pass:

1. **Deploy bridge as service:** PM2 atau Windows Task Scheduler
2. **Monitor logs:** Setup logging untuk bridge dan ESP32 serial outputs
3. **Performance tuning:** Adjust delays, photo quality, MQTT QoS
4. **Security review:** Ensure Firebase rules properly secured untuk production
5. **Documentation:** Update README dengan specific configurations

---

## Support

Untuk issues atau questions:

1. Check Serial Monitor output untuk error messages
2. Verify semua connections dan configurations
3. Test components individually
4. Review MQTT broker logs
5. Check Firebase database rules dan structure

---

## License

ISC

---

**Last Updated:** 2024
