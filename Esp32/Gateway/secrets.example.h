// ====================================================================
//  secrets.h - LOCAL CREDENTIALS.  DO NOT COMMIT.
//  Copy this file to secrets.h (same folder as Gateway.ino) and edit it.
//  secrets.h is in .gitignore. Without it the sketch still builds and uses
//  the public HiveMQ broker, which needs no login.
//
//  If you use HiveMQ Cloud, the website must be built with the same
//  VITE_MQTT_URL / VITE_MQTT_USERNAME / VITE_MQTT_PASSWORD, or the panels
//  will listen to a different broker than the scorer publishes to.
// ====================================================================
#pragma once

#define MQTT_HOST_DEFAULT "broker.hivemq.com"
#define MQTT_PORT_DEFAULT 1883        // 8883 for HiveMQ Cloud
#define MQTT_TLS          0           // 1 for HiveMQ Cloud
#define MQTT_USER_DEFAULT ""
#define MQTT_PASS_DEFAULT ""

// The dashboard network. 8 characters or more, or "" for an open network.
#define AP_SSID_DEFAULT   "P10-CONTROL"
#define AP_PASS_DEFAULT   "change-me-8chars"
