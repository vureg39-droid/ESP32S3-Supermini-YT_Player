#ifndef PIN_CONFIG_H
#define PIN_CONFIG_H

// ============================================================================
// Cau hinh phan cung LILYGO T-Display-S3 (ESP32-S3R8, 16MB Flash, 8MB OPI PSRAM)
// Man hinh ST7789V 1.9" 170x320 song song 8-bit, xoay ngang 320x170
// ============================================================================

// Giao tiep song song 8-bit cho man hinh ST7789V
#define PIN_LCD_D0        39
#define PIN_LCD_D1        40
#define PIN_LCD_D2        41
#define PIN_LCD_D3        42
#define PIN_LCD_D4        45
#define PIN_LCD_D5        46
#define PIN_LCD_D6        47
#define PIN_LCD_D7        48

#define PIN_LCD_CS        6
#define PIN_LCD_DC        7
#define PIN_LCD_WR        8
#define PIN_LCD_RD        9
#define PIN_LCD_RST       5
#define PIN_LCD_BL        38

// Thong so hien thi
#define LCD_NATIVE_W      170
#define LCD_NATIVE_H      320
#define LCD_ROTATION      3     // Xoay ngang: 320x170 (USB o ben phai hoac trai tuy goc)
#define SCREEN_W          320
#define SCREEN_H          170
#define LCD_COL_OFFSET    35    // Offset ST7789 cho panel 170px
#define LCD_ROW_OFFSET    0

// Nguon & Do pin LiPo 500mAh
#define PIN_POWER_ON      15    // Bat buoc set OUTPUT + HIGH ngay dau setup() de chay pin LiPo
#define PIN_BAT_VOLT      4     // ADC doc dien ap pin qua cau chia ap 1/2

#define BAT_DIVIDER_RATIO 2
#define BAT_MIN_MV        3300  // 0% pin LiPo
#define BAT_MAX_MV        4200  // 100% pin LiPo
#define BAT_USB_MV        4350  // Nguong du phong (firmware uu tien phat hien USB Host SOF)

// Nut bam (Active LOW, INPUT_PULLUP)
#define PIN_BTN_LEFT      0
#define PIN_BTN_RIGHT     14

// Luu tru LittleFS & Gioi han he thong
#define VOCAB_FILE_PATH     "/vocab.txt"
#define VOCAB_TMP_PATH      "/vocab.tmp"
#define PROGRESS_FILE_PATH  "/progress.bin"
#define PROGRESS_TMP_PATH   "/progress.tmp"
#define MAX_VOCAB_CARDS     16384
#define MAX_CATEGORIES      32
#define DEFAULT_CATEGORY_NAME "Chung"

// Gia tri mac dinh
#define DEFAULT_BRIGHTNESS  80    // %
#define DEFAULT_DAILY_NEW   20    // So tu moi moi ngay
#define DEFAULT_SLEEP_MIN   3     // Tu dong Deep Sleep sau 3 phut khong thao tac
#define IDLE_DIM_MS         30000 // Giam do sang sau 30 giay khong thao tac

// Thuat toan SRS (SM-2)
#define DEFAULT_EASE_X100   250   // 2.50
#define MIN_EASE_X100       130   // 1.30
#define MAX_EASE_X100       350   // 3.50

// Mang & Dong bo
#define SOFTAP_SSID           "Flashcard-S3"
#define SOFTAP_PASS           "12345678"
#define NTP_GMT_OFFSET_SEC    (7 * 3600) // Mui gio Viet Nam UTC+7
#define NTP_SERVER_1          "pool.ntp.org"
#define NTP_SERVER_2          "time.nist.gov"

// Chia se man hinh & dieu khien sang ESP32-S3 SuperMini (LAN UDP/TCP)
#define LILYLINK_UDP_PORT     8895
#define LILYLINK_TCP_PORT     8896
#define LILYLINK_FALLBACK_SSID "501 19.06"
#define LILYLINK_FALLBACK_PASS "66666666"

#endif // PIN_CONFIG_H
