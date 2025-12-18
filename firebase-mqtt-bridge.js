/**
 * Firebase-to-MQTT Bridge for PaxiBox
 * 
 * This script watches Firebase Realtime Database for unlock requests
 * and forwards them to the MQTT broker for ESP32 devices.
 * 
 * Requirements:
 *   npm install firebase-admin mqtt
 * 
 * Usage:
 *   node firebase-mqtt-bridge.js
 */

const admin = require('firebase-admin');
const mqtt = require('mqtt');

// Firebase Admin SDK initialization
// Download your service account key from Firebase Console > Project Settings > Service Accounts
// Save it as 'service-account-key.json' in this folder, or set FIREBASE_KEY_PATH environment variable

let serviceAccount;
try {
  const keyPath = process.env.FIREBASE_KEY_PATH || './service-account-key.json';
  serviceAccount = require(keyPath);
  console.log('✅ Loaded Firebase service account key from:', keyPath);
} catch (err) {
  console.error('❌ Failed to load Firebase service account key!');
  console.error('   Please download it from Firebase Console and save as "service-account-key.json"');
  console.error('   Or set FIREBASE_KEY_PATH environment variable to the key file path');
  process.exit(1);
}

admin.initializeApp({
  credential: admin.credential.cert(serviceAccount),
  databaseURL: 'https://paxibox-default-rtdb.asia-southeast1.firebasedatabase.app'
});

const db = admin.database();

// MQTT Configuration
const MQTT_CONFIG = {
  host: '10.137.152.111',
  port: 1883,
  clientId: 'paxibox-firebase-bridge-' + Math.random().toString(16).substr(2, 8)
};

// MQTT Topics
const MQTT_TOPICS = {
  esp32s3Command: 'paxibox/esp32s3/command',
  esp32camCommand: 'paxibox/esp32cam/command'
};

// Connect to MQTT broker
const mqttClient = mqtt.connect(`mqtt://${MQTT_CONFIG.host}:${MQTT_CONFIG.port}`, {
  clientId: MQTT_CONFIG.clientId,
  reconnectPeriod: 5000
});

mqttClient.on('connect', () => {
  console.log('✅ MQTT connected to', MQTT_CONFIG.host);

  // Subscribe to status topics from ESP32 devices so we can mirror
  // live sensor/lock data into Firebase for the dashboards
  const statusTopics = [
    'paxibox/esp32s3/status',
    'paxibox/esp32cam/status'
  ];

  statusTopics.forEach((t) => {
    mqttClient.subscribe(t, { qos: 0 }, (err) => {
      if (err) {
        console.error('❌ Failed to subscribe to', t, ':', err);
      } else {
        console.log('📡 Subscribed to', t);
      }
    });
  });
});

mqttClient.on('error', (err) => {
  console.error('❌ MQTT error:', err);
});

mqttClient.on('offline', () => {
  console.warn('⚠️  MQTT offline');
});

// Track processed requests to avoid duplicates
const processedRequests = new Set();

// Watch for courier unlock requests (optimized for faster response)
const courierUnlockRef = db.ref('paxibox/system/courierUnlockRequest');
let lastCourierRequestTime = 0;

courierUnlockRef.on('value', (snapshot) => {
  const data = snapshot.val();
  if (!data || !data.resi) return;

  // Prevent duplicate processing within 2 seconds
  const now = Date.now();
  if (data.requestedAt && Math.abs(data.requestedAt - lastCourierRequestTime) < 2000) {
    return;
  }
  lastCourierRequestTime = data.requestedAt || now;

  const requestKey = `courier-${data.resi}-${data.requestedAt || now}`;
  if (processedRequests.has(requestKey)) return;

  processedRequests.add(requestKey);
  console.log('📦 Courier unlock request:', data.resi, 'at', new Date().toISOString());

  // Send unlock command to ESP32-S3 IMMEDIATELY (courier door servo ONLY)
  const commandS3 = JSON.stringify({
    action: 'unlock_courier_door',
    resi: data.resi
  });
  mqttClient.publish(MQTT_TOPICS.esp32s3Command, commandS3, { qos: 1, retain: false }, (err) => {
    if (err) {
      console.error('❌ Failed to publish to ESP32-S3:', err);
    } else {
      console.log('✅ Sent unlock command to ESP32-S3 at', new Date().toISOString());
    }
  });

  // Clear the request after a short delay
  setTimeout(() => {
    courierUnlockRef.remove().catch(err => console.error('Failed to clear request:', err));
    processedRequests.delete(requestKey);
  }, 2000); // Reduced from 5000ms to 2000ms for faster response
});

// Watch for user unlock requests (use 'child_added' or 'child_changed' for faster response)
const userUnlockRef = db.ref('paxibox/system/userOpenRequest');
let lastUserRequestTime = 0;

userUnlockRef.on('value', (snapshot) => {
  const data = snapshot.val();
  if (!data || !data.resi) return;

  // Prevent duplicate processing within 2 seconds
  const now = Date.now();
  if (data.requestedAt && Math.abs(data.requestedAt - lastUserRequestTime) < 2000) {
    return;
  }
  lastUserRequestTime = data.requestedAt || now;

  const requestKey = `user-${data.resi}-${data.requestedAt || now}`;
  if (processedRequests.has(requestKey)) return;

  processedRequests.add(requestKey);
  console.log('👤 User unlock request:', data.resi, 'at', new Date().toISOString());

  // Send unlock command to ESP32-CAM IMMEDIATELY (user door solenoid)
  const command = JSON.stringify({
    action: 'unlock_user_door',
    resi: data.resi,
    pin: data.pin || ''
  });
  
  // Publish immediately without waiting
  mqttClient.publish(MQTT_TOPICS.esp32camCommand, command, { qos: 1, retain: false }, (err) => {
    if (err) {
      console.error('❌ Failed to publish to ESP32-CAM:', err);
    } else {
      console.log('✅ Sent unlock command to ESP32-CAM at', new Date().toISOString());
    }
  });

  // Clear the request after a short delay (allows ESP32 to process)
  setTimeout(() => {
    userUnlockRef.remove().catch(err => console.error('Failed to clear request:', err));
    processedRequests.delete(requestKey);
  }, 2000); // Reduced from 5000ms to 2000ms for faster response
});

// Mirror MQTT status messages into Firebase so web dashboards
// can update in near real-time from device telemetry.
mqttClient.on('message', async (topic, payload) => {
  let msg;
  try {
    msg = JSON.parse(payload.toString());
  } catch (e) {
    console.warn('⚠️  Non-JSON MQTT message on', topic, ':', payload.toString());
    return;
  }

  // ESP32-S3 status: fullness / ultrasonic + lock + state + vibration
  if (topic === 'paxibox/esp32s3/status') {
    try {
      const systemRef = db.ref('paxibox/system');
      const updates = {};

      // Map fullness to system-level capacity (for dashboard capacity bar)
      if (typeof msg.fullness_percent === 'number') {
        updates.capacity = msg.fullness_percent;
      }

      // Map state and servo lock to logical security state
      // Firmware state enum (from Esp32-S3.ino):
      //   STATE_IDLE = 0, STATE_COURIER_ACTIVE = 1, STATE_USER_ACTIVE = 2
      if (typeof msg.state === 'number') {
        updates.courierActive = msg.state === 1;
        updates.userActive = msg.state === 2;
      }

      // Map vibration data (ESP32-S3 sends vibration as 0/1, dashboard expects formatted string)
      if (typeof msg.vibration !== 'undefined') {
        // Store vibration state (0 = no vibration, 1 = vibration detected)
        // Dashboard will format this as "X.XX g" or similar
        updates.vibration = msg.vibration;
      }

      // Also treat servo_locked as a direct lock indicator if present
      if (typeof msg.servo_locked !== 'undefined') {
        // You could store this explicitly if you want, e.g.:
        // updates.locked = !!msg.servo_locked;
        // For now we rely on courierActive/userActive mapping for doors.
      }

      // Last update timestamp (used by dashboard for "lastMotion")
      updates.lastUpdate = Date.now();

      await systemRef.update(updates);
      console.log('✅ Mirrored esp32s3 status to Firebase /paxibox/system:', updates);

      // If we know the current package, also mirror fullness into that package
      if (typeof msg.fullness_percent === 'number') {
        const currentPkgSnap = await db.ref('paxibox/system/currentPackage').once('value');
        const currentResi = currentPkgSnap.val();
        if (currentResi) {
          await db.ref(`paxibox/packages/${currentResi}/fullness_percent`).set(msg.fullness_percent);
          console.log('✅ Updated package fullness for', currentResi, 'to', msg.fullness_percent);
        }
      }
    } catch (err) {
      console.error('❌ Failed to mirror esp32s3 status to Firebase:', err);
    }
  }

  // ESP32-CAM status: weight / camera side, can also update package + lastUpdate
  if (topic === 'paxibox/esp32cam/status') {
    try {
      const systemRef = db.ref('paxibox/system');
      const updates = {
        lastUpdate: Date.now()
      };

      // Map total box weight to system-level (for dashboard weight display)
      if (typeof msg.weight_g === 'number') {
        updates.weight_g = msg.weight_g;  // Total box weight (in grams, no scaling)
      }

      // Also map solenoid lock state to userActive for security display
      if (typeof msg.solenoid_locked !== 'undefined') {
        // solenoid_locked = 1 means locked, 0 means unlocked
        updates.userActive = !msg.solenoid_locked;  // userActive = true when unlocked
      }

      await systemRef.update(updates);
      console.log('✅ Mirrored esp32cam status to Firebase /paxibox/system:', updates);

      // Optionally also write to current package if needed for package history
      if (typeof msg.weight_g === 'number') {
        const currentPkgSnap = await db.ref('paxibox/system/currentPackage').once('value');
        const currentResi = currentPkgSnap.val();
        if (currentResi) {
          await db.ref(`paxibox/packages/${currentResi}/weight_g`).set(msg.weight_g);
          console.log('✅ Updated package weight for', currentResi, 'to', msg.weight_g);
        }
      }
    } catch (err) {
      console.error('❌ Failed to mirror esp32cam status to Firebase:', err);
    }
  }
});

console.log('🚀 Firebase-to-MQTT bridge started');
console.log('📡 Watching Firebase for unlock requests...');

// Keep process alive
process.on('SIGINT', () => {
  console.log('\n👋 Shutting down bridge...');
  mqttClient.end();
  process.exit(0);
});
