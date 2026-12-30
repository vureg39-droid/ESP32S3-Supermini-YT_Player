#pragma once
#include <Arduino.h>

// ============================================================================
// 1. WI-FI & SERVER CONFIGURATION
// ============================================================================
#define WIFI_SSID           "YOUR_WIFI_SSID"
#define WIFI_PASSWORD       "YOUR_WIFI_PASSWORD"

// Optional fallback server IP (leave empty "" to rely on auto UDP discovery,
// or set your PC's LAN IP e.g. "192.168.1.100" for instant zero-wait connect)
#define SERVER_HOST         ""
#define SERVER_TCP_PORT     8888
#define SERVER_UDP_PORT     8889
#define UDP_VIDEO_PORT      8890
#define UDP_VIDEO_CHUNK_SZ  1360

// Optional Static IP for ultra-fast boot connection (set USE_STATIC_IP to 1)
#define USE_STATIC_IP       0
#define STATIC_IP_ADDR      192, 168, 1, 180
#define STATIC_GATEWAY      192, 168, 1, 1
#define STATIC_SUBNET       255, 255, 255, 0
#define STATIC_DNS          8, 8, 8, 8

// ============================================================================
// 2. TFT 2.0" ST7789V (240x320) SPI PINOUT - ESP32-S3 SuperMini
// ============================================================================
#define TFT_MOSI_PIN        11
#define TFT_SCLK_PIN        12
#define TFT_CS_PIN          10
#define TFT_DC_PIN          9
#define TFT_RST_PIN         8
// Set to -1 if BLK is wired directly to 3.3V, or assign a free GPIO (e.g. 43)
#define TFT_BL_PIN          -1

#define TFT_WIDTH           320
#define TFT_HEIGHT          240
#define TFT_ROTATION        3       // 1 or 3 for Landscape 320x240
#define TFT_INVERT          true    // Most 2.0" ST7789V IPS displays require true
#define TFT_SPI_FREQ        80000000

// ============================================================================
// 3. MAX98357A I2S AUDIO DAC PINOUT
// ============================================================================
#define I2S_BCLK_PIN        5
#define I2S_LRC_PIN         6
#define I2S_DOUT_PIN        4

#define AUDIO_SAMPLE_RATE   22050
#define DEFAULT_VOLUME      75      // 0..100

// ============================================================================
// 4. 6 NAVIGATION BUTTONS (Active LOW -> connect button between GPIO and GND)
// ============================================================================
#define BTN_UP_PIN          1
#define BTN_DOWN_PIN        2
#define BTN_LEFT_PIN        3
#define BTN_RIGHT_PIN       7
#define BTN_OK_PIN          13
#define BTN_BACK_PIN        44      // GPIO44 (RX pad on edge header)
#define BTN_BOOT_PIN        0       // Onboard BOOT button (Active LOW, 5s hold -> Wi-Fi AP)

#define BTN_DEBOUNCE_MS     24
#define BTN_PRESS_STABLE_MS   24    // Must remain continuously LOW for 24ms (kills EMI glitches)
#define BTN_RELEASE_STABLE_MS 24    // Must remain continuously HIGH for 24ms
#define BTN_REPEAT_DELAY_MS 280
#define BTN_REPEAT_RATE_MS  85
#define BTN_BOOT_HOLD_MS    5000    // Hold BOOT 5s to open Wi-Fi Config Portal

// ============================================================================
// 4B. ONBOARD RGB LED (WS2812 on ESP32-S3 SuperMini GPIO 48)
// ============================================================================
#define RGB_LED_PIN         48
#define RGB_LED_MAX_BRIGHT  44      // Low, eye-friendly brightness for bass-reactive flashes

// ============================================================================
// 5. STREAMING & PSRAM BUFFER TUNING (2MB PSRAM)
// ============================================================================
#define VIDEO_RING_SLOTS    22      // 22 frames * 36KB = 792KB PSRAM (~1.37s @ 16fps), leaves ~95KB free PSRAM headroom
#define VIDEO_MAX_FRAME_SZ  36864   // 36KB max per 320x240 JPEG frame
#define AUDIO_RING_BYTES    196608  // 192KB PSRAM (~4.45s @ 22050Hz 16-bit mono)
#define AUDIO_PREBUFFER_MS  320     // Fast start (~320ms) balanced with server 850ms lead
#define AUDIO_REBUFFER_MS   280     // Smooth rebuffer threshold if network jitters
#define OSD_TIMEOUT_MS      2000    // 2 seconds info bar overlay
#define TELEMETRY_PERIOD_MS 250     // Report stats & audio clock to server every 250ms
#define IDLE_CLOCK_TIMEOUT_MS 60000 // Auto switch to Clock & Weather after 1 min idle at Home
#define WEATHER_REFRESH_MS  300000  // Refresh live weather every 5 min while in Clock screen

// ============================================================================
// 6. LILYGO T-DISPLAY-S3 HYBRID LINK & CHINESE TTS MIXER
// ============================================================================
#define LILYLINK_UDP_PORT      8895
#define LILYLINK_TCP_PORT      8896
#define AIRPLAY_BRIDGE_TCP_PORT 8897
#define AIRPLAY_WAKE_UDP_PORT   8898
#define COMPANION_HSK_TCP_PORT 8899
#define TTS_RING_BYTES      98304   // 96KB PSRAM (~2.23s @ 22050Hz; peaks ~64KB with N16R8 lead pacing, keeps PSRAM/SRAM abundant)
