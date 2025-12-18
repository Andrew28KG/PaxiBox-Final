/**
 * Configuration Template
 * 
 * Copy this file to config.h and update with your actual credentials.
 * DO NOT commit config.h to Git - it's already in .gitignore
 * 
 * Usage in .ino files:
 *   #include "config.h"
 */

#ifndef CONFIG_H
#define CONFIG_H

// WiFi Configuration
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// MQTT Configuration
const char* MQTT_HOST     = "YOUR_MQTT_BROKER_IP";
const uint16_t MQTT_PORT  = 1883;

// Firebase Configuration
const char* FIREBASE_URL  = "https://YOUR-PROJECT-ID.firebaseio.com";

#endif
