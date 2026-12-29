#pragma once
#include <Arduino.h>

#define WIFI_SSID               "YOUR_WIFI_SSID"
#define WIFI_PASSWORD           "YOUR_WIFI_PASSWORD"
#define COMPANION_MDNS          "n16r8"

#define TFT_SCLK_PIN            42
#define TFT_MOSI_PIN            41
#define TFT_RST_PIN             10
#define TFT_DC_PIN              9
#define TFT_CS_PIN              8
#define TFT_BL_PIN              18
#define TFT_WIDTH               240
#define TFT_HEIGHT              240
#define RGB_LED_PIN             48
#define BOOT_BTN_PIN            0

#define COMPANION_HTTP_PORT     80
#define COMPANION_TELE_UDP_PORT 8895
#define COMPANION_DISC_UDP_PORT 8896
#define PC_DISCOVER_UDP_PORT    8889
#define LILYLINK_TCP_PORT       8899

#define AIRPLAY_DEVICE_NAME     "Airplay-S3"
#define AIRPLAY_RTSP_PORT       5000
#define AIRPLAY_RTP_DATA_PORT   6000
#define AIRPLAY_RTP_CTRL_PORT   6001
#define AIRPLAY_RTP_TIME_PORT   6002
#define AIRPLAY_BRIDGE_TCP_PORT 8897
#define AIRPLAY_WAKE_UDP_PORT   8898
