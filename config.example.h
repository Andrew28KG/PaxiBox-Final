/**
 * Configuration Example
 * 
 * This is an example configuration file.
 * Copy to config.h and update with your actual credentials.
 */

#ifndef CONFIG_H
#define CONFIG_H

// WiFi Configuration
const char* WIFI_SSID     = "YourWiFiNetwork";
const char* WIFI_PASSWORD = "YourWiFiPassword";

// MQTT Configuration
const char* MQTT_HOST     = "192.168.1.100";
const uint16_t MQTT_PORT  = 1883;

// Firebase Configuration
const char* FIREBASE_URL  = "https://your-project-id.firebaseio.com";

#endif
