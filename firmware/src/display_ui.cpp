#include "display_ui.h"
#include "config.h"
#include "vn_fonts.h"
#include "telex.h"
#include "lunar.h"
#include "audio_dsp.h"
#include <ArduinoJson.h>
#include <JPEGDEC.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <time.h>

// ============================================================================
// HIGH-CONTRAST OBSIDIAN + SKY CYAN PALETTE (2.0" ST7789V IPS + N16R8 Sync)
// ============================================================================
static constexpr uint16_t COL_BG       = 0x0000; // #000000 Pure Black
static constexpr uint16_t COL_PANEL    = 0x10E6; // #121C30 Elevated Midnight Slate Card
static constexpr uint16_t COL_SEL      = 0x19EF; // #1B3E78 Rich Sky-Navy Selected Row/Card
static constexpr uint16_t COL_LINE     = 0x2A2D; // #2B446A Crisp Visible Border / Divider
static constexpr uint16_t COL_WELL     = 0x1969; // #1A2D48 Elevated Inner Well / Track / Pill
static constexpr uint16_t COL_WELL_ACC = 0x1311; // #14628A Active Cyan Well
static constexpr uint16_t COL_ACC      = 0x4E5F; // #4CC9FF Crisp Sky Cyan Accent
static constexpr uint16_t COL_RED      = 0xFC0F; // #FF8096 High-Contrast Coral Red
static constexpr uint16_t COL_WHITE    = 0xFFFF; // #FFFFFF Pure Crisp White
static constexpr uint16_t COL_SUB      = 0xDF1D; // #D8E2F0 High-Clarity Silver Text
static constexpr uint16_t COL_DIM      = 0x9CF5; // #9BA7BC Clearly Readable Slate Text
static constexpr uint16_t COL_GOLD     = 0xFE65; // #FFCC29 Crisp Warm Gold
static constexpr uint16_t COL_GOLD_BG  = 0x31A2; // #323410 Warm Gold Pill Bg
static constexpr uint16_t COL_GREEN    = 0x4713; // #44E29A Crisp Mint Emerald
static constexpr uint16_t COL_BLUE     = 0x4E5F; // #4CC9FF Sky Cyan
static constexpr uint16_t COL_VIOLET   = 0xB4DF; // #B49AFF Crisp Soft Violet
static constexpr uint16_t COL_HUD_BG   = 0x0884; // #0B1020 Dark OSD Strip

// High-Contrast Flashcard Palette (Matching Obsidian + Sky Cyan)
static constexpr uint16_t LILY_BG          = 0x0000; // #000000 Pure Black
static constexpr uint16_t LILY_BAR_TOP     = 0x0884; // #0B1020 Top Header Strip
static constexpr uint16_t LILY_BAR_BOT     = 0x08A5; // #0D1428 Bottom Hint Bar
static constexpr uint16_t LILY_CARD_BG     = 0x10E6; // #121C30 Elevated Flashcard Surface
static constexpr uint16_t LILY_BOX_BG      = 0x1969; // #1A2D48 Inner Pill / Quiz Option / Track
static constexpr uint16_t LILY_CARD_BORDER = 0x328E; // #325072 Crisp Visible Card Border
static constexpr uint16_t LILY_TEXT_MAIN   = 0xFFFF; // #FFFFFF Pure White
static constexpr uint16_t LILY_TEXT_SUB    = 0xDF1D; // #D8E2F0 High-Clarity Silver
static constexpr uint16_t LILY_TEXT_MUTED  = 0x9CF5; // #9BA7BC Readable Muted Slate
static constexpr uint16_t LILY_CYAN        = 0x4E5F; // #4CC9FF
static constexpr uint16_t LILY_GRN         = 0x4713; // #44E29A
static constexpr uint16_t LILY_YEL         = 0xFE65; // #FFCC29
static constexpr uint16_t LILY_WARM        = 0xFEEA; // #FFDD55 Warm Yellow for Chinese Examples
static constexpr uint16_t LILY_RED         = 0xFC0F; // #FF8096
static constexpr uint16_t LILY_SEL_BG      = 0x19EF; // #1B3E78 Unmistakable Selected Row
static constexpr uint16_t LILY_SEL_BORDER  = 0x4E5F; // #4CC9FF Bright Cyan Selection Border
static constexpr uint16_t LILY_TOAST_BG    = 0x0B25; // #0C642A Deep Emerald Toast
static constexpr uint16_t LILY_TOAST_BD    = 0x4713; // #44E29A

static lgfx::PointerWrapper s_vnWrap14;
static lgfx::PointerWrapper s_vnWrap19;
static lgfx::PointerWrapper s_vnWrap50;
static lgfx::VLWfont        s_vnFont14;
static lgfx::VLWfont        s_vnFont19;
static lgfx::VLWfont        s_vnFont50;
static LGFX_Sprite          s_uiCanvas;
static LGFX_Sprite          s_vizSprite;
static LGFX_Sprite          s_osdTopSprite;
static LGFX_Sprite          s_osdBotSprite;
static bool                 s_uiCanvasReady = false;
static bool                 s_vizSpriteReady = false;
static bool                 s_osdSpritesReady = false;
static bool                 s_fontsLoaded = false;
static constexpr int        DMA_STRIP_ROWS = 16;
static uint16_t*            s_dmaStrip = nullptr;

static const char* QUICK_TOPICS[] = {
    "nhạc trẻ remix",
    "lofi chill thư giãn",
    "tin tức hôm nay",
    "bóng đá highlight",
    "bolero trữ tình",
    "nhạc không lời",
    "du lịch Việt Nam",
    "phim hoạt hình",
    "karaoke nhạc sống",
    "khoa học khám phá"
};
static constexpr int QUICK_TOPIC_COUNT = sizeof(QUICK_TOPICS) / sizeof(QUICK_TOPICS[0]);

static const char* CITY_LIST[] = {
    "Tự động", "Hà Nội", "TP. Hồ Chí Minh", "Đà Nẵng", "Hải Phòng",
    "Cần Thơ", "Huế", "Nha Trang", "Đà Lạt", "Vũng Tàu",
    "Nghệ An", "Thanh Hóa", "Quảng Ninh", "Bắc Ninh", "Đồng Nai"
};
static constexpr int CITY_COUNT = sizeof(CITY_LIST) / sizeof(CITY_LIST[0]);

static constexpr int SETTINGS_COUNT = 16;

static const char* KB_ALPHA[3][10] = {
    {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
    {"a", "s", "d", "f", "g", "h", "j", "k", "l", "DEL"},
    {"123", "z", "x", "c", "v", "b", "n", "m", ".", "-"}
};

static const char* KB_SYM[3][10] = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"@", "#", "$", "%", "&", "*", "(", ")", "/", "DEL"},
    {"ABC", "+", "-", "=", ":", "?", "!", "_", ",", "."}
};

const lgfx::IFont* DisplayUI::fontSmall() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2;
}

const lgfx::IFont* DisplayUI::fontLarge() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont19 : (const lgfx::IFont*)&fonts::Font4;
}

const lgfx::IFont* DisplayUI::fontClock() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont50 : (const lgfx::IFont*)&fonts::Font6;
}

static uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t alpha) {
    uint16_t br = (bg >> 11) & 31, bgc = (bg >> 5) & 63, bb = bg & 31;
    uint16_t fr = (fg >> 11) & 31, fgc = (fg >> 5) & 63, fb = fg & 31;
    uint16_t r = br + (((int)(fr - br) * alpha) >> 8);
    uint16_t g = bgc + (((int)(fgc - bgc) * alpha) >> 8);
    uint16_t b = bb + (((int)(fb - bb) * alpha) >> 8);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint16_t hsvToRgb565(uint16_t hue, uint8_t sat, uint8_t val) {
    hue %= 360;
    uint8_t r, g, b;
    if (sat == 0) {
        r = g = b = val;
    } else {
        uint8_t region = (uint8_t)(hue / 60);
        uint16_t rem = (uint16_t)(((hue % 60) * 255U) / 60U);
        uint8_t p = (uint8_t)(((uint16_t)val * (255U - sat)) >> 8);
        uint8_t q = (uint8_t)(((uint16_t)val * (255U - (((uint16_t)sat * rem) >> 8))) >> 8);
        uint8_t t = (uint8_t)(((uint16_t)val * (255U - (((uint16_t)sat * (255U - rem)) >> 8))) >> 8);
        switch (region) {
            case 0: r = val; g = t;   b = p;   break;
            case 1: r = q;   g = val; b = p;   break;
            case 2: r = p;   g = val; b = t;   break;
            case 3: r = p;   g = q;   b = val; break;
            case 4: r = t;   g = p;   b = val; break;
            default: r = val; g = p;  b = q;   break;
        }
    }
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void DisplayUI::cancelAllAnims() {
    _slideAnimating = false;
    _homeAnimating = false;
    _listAnimating = false;
    _kbAnimating = false;
    _pcAnimating = false;
    _lilyHomeAnim = false;
    _lilyCardAnim = LilyCardAnimKind::NONE;
    _lilyProgAnim = false;
    _lilyFlashAnim = false;
    _pcOkPending = false;
    _pcOkPendingIdx = -1;
}

void DisplayUI::scrubLcdRetention() {
    if (!_tft) return;
    {
        TftLockGuard lock;
        _tft->startWrite();
        _tft->fillScreen(TFT_BLACK);
        _tft->endWrite();
    }
    // Hold zero-electric-field black for one full 90Hz AC (+/-) inversion pair (~22ms)
    // so IPS liquid-crystal boundary polarization relaxes completely with zero visible flash
    delay(22);
}

void DisplayUI::present() {
    if (s_uiCanvasReady && _tft) {
        TftLockGuard lock;
        _tft->startWrite();
        s_uiCanvas.pushSprite(_tft, 0, 0);
        _tft->endWrite();
    }
}

void DisplayUI::presentRect(int x, int y, int w, int h) {
    if (!s_uiCanvasReady || !_tft) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > TFT_WIDTH) w = TFT_WIDTH - x;
    if (y + h > TFT_HEIGHT) h = TFT_HEIGHT - y;
    if (w <= 0 || h <= 0) return;

    TftLockGuard lock;
    _tft->startWrite();
    _tft->setAddrWindow(x, y, w, h);
    const uint16_t* buf = (const uint16_t*)s_uiCanvas.getBuffer();
    if (x == 0 && w == TFT_WIDTH) {
        // Contiguous full-width band: single bulk DMA transfer (no per-scanline overhead)
        _tft->writePixels((const lgfx::swap565_t*)(buf + y * TFT_WIDTH), (uint32_t)w * (uint32_t)h);
    } else if (s_dmaStrip) {
        int maxRows = (TFT_WIDTH * DMA_STRIP_ROWS) / w;
        if (maxRows < 1) maxRows = 1;
        for (int row = 0; row < h; row += maxRows) {
            int chunk = min(maxRows, h - row);
            uint16_t* dst = s_dmaStrip;
            for (int r = 0; r < chunk; ++r) {
                memcpy(dst, buf + (y + row + r) * TFT_WIDTH + x, (size_t)w * sizeof(uint16_t));
                dst += w;
            }
            _tft->writePixels((const lgfx::swap565_t*)s_dmaStrip, (uint32_t)w * (uint32_t)chunk);
        }
    } else {
        for (int row = 0; row < h; ++row) {
            _tft->writePixels((const lgfx::swap565_t*)(buf + (y + row) * TFT_WIDTH + x), w);
        }
    }
    _tft->endWrite();
}

float DisplayUI::easeOutQuart(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    float u = 1.0f - t;
    float u2 = u * u;
    return 1.0f - u2 * u2;
}

void DisplayUI::startScreenSlide(int dir) {
    if (!s_uiCanvasReady || !_tft || dir == 0) {
        _slideAnimating = false;
        present();
        return;
    }
    _slideStartDx = dir * 48;
    _slideAnimT0 = millis() - 16; // Immediate first-frame motion
    _slideAnimating = true;
    _lastAnimFrameMs = 0;
    float e = easeOutQuart(16.0f / 145.0f);
    int dx = (int)roundf((float)_slideStartDx * (1.0f - e));
    presentSlideFrame(dx);
}

void DisplayUI::presentSlideFrame(int dx) {
    if (!s_uiCanvasReady || !_tft) return;
    if (dx == 0) {
        present();
        return;
    }
    const uint16_t* buf = (const uint16_t*)s_uiCanvas.getBuffer();
    uint16_t edgeCol = (_screen == Screen::LILY_VIEW || _screen == Screen::LILY_SCAN) ? LILY_BG : COL_BG;
    static uint16_t bgLine[TFT_WIDTH];
    static bool bgInit = false;
    static uint16_t lastEdgeCol = 0xFFFF;
    if (!bgInit || edgeCol != lastEdgeCol) {
        uint16_t sw = __builtin_bswap16(edgeCol);
        for (int i = 0; i < TFT_WIDTH; ++i) bgLine[i] = sw;
        lastEdgeCol = edgeCol;
        bgInit = true;
    }
    TftLockGuard lock;
    _tft->startWrite();
    if (s_dmaStrip) {
        _tft->setAddrWindow(0, 0, TFT_WIDTH, TFT_HEIGHT);
        for (int r0 = 0; r0 < TFT_HEIGHT; r0 += DMA_STRIP_ROWS) {
            int rows = min(DMA_STRIP_ROWS, TFT_HEIGHT - r0);
            uint16_t* dst = s_dmaStrip;
            if (dx > 0) {
                int adx = min(dx, TFT_WIDTH);
                int visW = TFT_WIDTH - adx;
                for (int r = 0; r < rows; ++r) {
                    memcpy(dst, bgLine, (size_t)adx * sizeof(uint16_t));
                    if (visW > 0) {
                        memcpy(dst + adx, buf + (size_t)(r0 + r) * TFT_WIDTH, (size_t)visW * sizeof(uint16_t));
                    }
                    dst += TFT_WIDTH;
                }
            } else {
                int adx = min(-dx, TFT_WIDTH);
                int visW = TFT_WIDTH - adx;
                for (int r = 0; r < rows; ++r) {
                    if (visW > 0) {
                        memcpy(dst, buf + (size_t)(r0 + r) * TFT_WIDTH + adx, (size_t)visW * sizeof(uint16_t));
                    }
                    memcpy(dst + visW, bgLine, (size_t)adx * sizeof(uint16_t));
                    dst += TFT_WIDTH;
                }
            }
            _tft->writePixels((const lgfx::swap565_t*)s_dmaStrip, (uint32_t)TFT_WIDTH * (uint32_t)rows);
        }
    } else if (dx > 0) {
        // Content sliding in from right -> left
        int visW = TFT_WIDTH - dx;
        if (visW > 0) {
            _tft->setAddrWindow(dx, 0, visW, TFT_HEIGHT);
            for (int r = 0; r < TFT_HEIGHT; ++r) {
                _tft->writePixels((const lgfx::swap565_t*)(buf + r * TFT_WIDTH), visW);
            }
        }
        _tft->setAddrWindow(0, 0, dx, TFT_HEIGHT);
        for (int r = 0; r < TFT_HEIGHT; ++r) {
            _tft->writePixels((const lgfx::swap565_t*)bgLine, dx);
        }
    } else {
        // Content sliding in from left -> right
        int adx = -dx;
        int visW = TFT_WIDTH - adx;
        if (visW > 0) {
            _tft->setAddrWindow(0, 0, visW, TFT_HEIGHT);
            for (int r = 0; r < TFT_HEIGHT; ++r) {
                _tft->writePixels((const lgfx::swap565_t*)(buf + r * TFT_WIDTH + adx), visW);
            }
        }
        _tft->setAddrWindow(visW, 0, adx, TFT_HEIGHT);
        for (int r = 0; r < TFT_HEIGHT; ++r) {
            _tft->writePixels((const lgfx::swap565_t*)bgLine, adx);
        }
    }
    _tft->endWrite();
}

DisplayUI* DisplayUI::s_uiInst = nullptr;

void DisplayUI::staticPresentBridge() {
    if (s_uiInst) s_uiInst->present();
}

void DisplayUI::begin(LGFX_ST7789* tft, AVPlayer* player, WifiStreamClient* net, LilyClient* lily) {
    s_uiInst = this;
    _tft = tft;
    _g = tft;
    _player = player;
    _net = net;
    _lily = lily;
    _lastActivityMs = millis();

    if (!s_fontsLoaded) {
        s_vnWrap14.set(VN_FONT_14_VLW, sizeof(VN_FONT_14_VLW));
        bool ok14 = s_vnFont14.loadFont(&s_vnWrap14);
        s_vnWrap19.set(VN_FONT_19_VLW, sizeof(VN_FONT_19_VLW));
        bool ok19 = s_vnFont19.loadFont(&s_vnWrap19);
        s_vnWrap50.set(VN_DIGIT_50_VLW, sizeof(VN_DIGIT_50_VLW));
        bool ok50 = s_vnFont50.loadFont(&s_vnWrap50);
        s_fontsLoaded = (ok14 && ok19 && ok50);
    }

    if (!s_uiCanvasReady && _tft) {
        s_uiCanvas.setPsram(true);
        s_uiCanvas.setColorDepth(16);
        s_uiCanvasReady = (s_uiCanvas.createSprite(TFT_WIDTH, TFT_HEIGHT) != nullptr);
        if (s_uiCanvasReady) {
            _g = &s_uiCanvas;
        }
    }

    if (!s_dmaStrip) {
        s_dmaStrip = (uint16_t*)heap_caps_malloc(TFT_WIDTH * DMA_STRIP_ROWS * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_dmaStrip) s_dmaStrip = (uint16_t*)malloc(TFT_WIDTH * DMA_STRIP_ROWS * sizeof(uint16_t));
    }

    if (!s_vizSpriteReady && _tft) {
        s_vizSprite.setPsram(true);
        s_vizSprite.setColorDepth(16);
        s_vizSpriteReady = (s_vizSprite.createSprite(304, 62) != nullptr);
    }

    if (!s_osdSpritesReady && _tft) {
        s_osdTopSprite.setPsram(true);
        s_osdTopSprite.setColorDepth(16);
        bool okTop = (s_osdTopSprite.createSprite(TFT_WIDTH, 34) != nullptr);

        s_osdBotSprite.setPsram(true);
        s_osdBotSprite.setColorDepth(16);
        bool okBot = (s_osdBotSprite.createSprite(TFT_WIDTH, 46) != nullptr);

        s_osdSpritesReady = (okTop && okBot);
    }

    // Allocate PSRAM thumbnail cache (24 x 64x36 = ~110KB) & Music album art (66x66 = ~8.7KB)
    for (int i = 0; i < THUMB_CACHE_MAX; ++i) {
        if (!_thumbCache[i].px) {
            _thumbCache[i].px = (uint16_t*)heap_caps_malloc(THUMB_W * THUMB_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            _thumbCache[i].valid = false;
            _thumbCache[i].id[0] = '\0';
        }
    }
    if (!_artPx) {
        _artPx = (uint16_t*)heap_caps_malloc(ART_W * ART_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        _artValid = false;
        _artId[0] = '\0';
    }

    _games.begin(_g, fontSmall(), fontLarge(), DisplayUI::staticPresentBridge);
    _player->setOSDDrawCallback(DisplayUI::drawPlayerOSD);

    if (_pcQuickList.empty()) {
        _pcQuickList = {
            {"media_play",   "Phát / Dừng nhạc PC", "PLAY"},
            {"media_next",   "Bài tiếp theo PC",    "NEXT"},
            {"media_prev",   "Bài trước PC",        "PREV"},
            {"vol_up",       "Tăng âm lượng PC",    "VOL+"},
            {"vol_down",     "Giảm âm lượng PC",    "VOL-"},
            {"vol_mute",     "Tắt / Bật loa PC",    "MUTE"},
            {"lock",         "Khóa màn hình PC",    "LOCK"},
            {"screen_off",   "Tắt màn hình PC",     "DISP"},
            {"screenshot",   "Chụp màn hình PC",    "SHOT"},
            {"show_desktop", "Về màn hình chính",   "DESK"},
            {"sleep",        "Chế độ ngủ PC",       "SLEEP"},
        };
    }
}

bool DisplayUI::isHighRefreshActive() const {
    if (isAnimating()) return true;
    if (_clockTools.activeAlert != AlertKind::NONE) return true;
    if (_screen == Screen::CLOCK_WEATHER && _clockPage == 4 && _clockTools.swRunning) return true;
    if (_pcOkPending || _tkOkPending) return true;
    if (_lilyVolOsdActive && _screen == Screen::LILY_VIEW) return true;
    if (_screen == Screen::LOADING || (_screen == Screen::LILY_SCAN && _lily && _lily->isScanning())) return true;
    if (_screen == Screen::PLAYER && _player && _player->isAudioOnly()) {
        if (!_player->isPaused()) return true;
        if (!timeReached32(millis(), _musicVolActiveUntilMs)) return true;
    }
    return (millis() - _lastActivityMs) < 1200UL;
}

const char* DisplayUI::getScreenName() const {
    switch (_screen) {
        case Screen::BOOT:           return "boot";
        case Screen::HOME:           return "home";
        case Screen::CLOCK_WEATHER:  return "clock";
        case Screen::KEYBOARD:       return "keyboard";
        case Screen::SUGGESTIONS:    return "suggest";
        case Screen::TOPICS:         return "topics";
        case Screen::RECOMMEND:      return "recommend";
        case Screen::SEARCH_RESULTS: return "results";
        case Screen::FAVORITES:      return "favorites";
        case Screen::HISTORY:        return "history";
        case Screen::RADIO:          return "radio";
        case Screen::GAMES_MENU:     return "games";
        case Screen::GAME_PLAY:      return "game";
        case Screen::PC_APPS:        return "pc_apps";
        case Screen::PC_SHORTCUTS:   return "pc_shortcuts";
        case Screen::SETTINGS:       return "settings";
        case Screen::LILY_SCAN:      return "lily_scan";
        case Screen::LILY_VIEW:      return "lily_view";
        case Screen::TIKTOK_WAIT:    return "tiktok";
        case Screen::LOADING:        return "loading";
        case Screen::PLAYER:         return "playing";
        default:                     return "idle";
    }
}

String DisplayUI::truncateText(const String& s, size_t maxChars) {
    return Telex::utf8Truncate(s, maxChars);
}

String DisplayUI::fitWidth(lgfx::LGFXBase* tft, const String& s, int maxPx) {
    if (!tft || tft->textWidth(s) <= maxPx) return s;
    std::vector<uint32_t> cps;
    Telex::utf8Decode(s, cps);
    if (cps.size() <= 1) return "...";
    size_t lo = 1, hi = cps.size() - 1, best = 0;
    while (lo <= hi) {
        size_t mid = (lo + hi) >> 1;
        std::vector<uint32_t> sub(cps.begin(), cps.begin() + mid);
        String cand = Telex::utf8Encode(sub) + "...";
        if (tft->textWidth(cand) <= maxPx) {
            best = mid;
            lo = mid + 1;
        } else {
            if (mid == 0) break;
            hi = mid - 1;
        }
    }
    if (best == 0) return "...";
    std::vector<uint32_t> sub(cps.begin(), cps.begin() + best);
    return Telex::utf8Encode(sub) + "...";
}

// ============================================================================
// MIXED VIETNAMESE + CHINESE (CJK) TEXT RENDERER
// ============================================================================
static inline bool isCjkCodepoint(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF);
}

static inline bool isSkipSymbol(uint32_t cp) {
    // Skip color emojis / pictographs that bitmap fonts cannot render
    return (cp >= 0x1F000) || (cp >= 0x2600 && cp <= 0x27BF) || (cp == 0xFE0F) || (cp == 0x200D);
}

static void drawMixedText(lgfx::LGFXBase* dst, const String& text, int x, int yMid,
                          uint16_t fg, uint16_t bg, int maxPx, bool large = false,
                          bool transparentBg = false) {
    if (!dst || text.length() == 0 || maxPx <= 0) return;

    const lgfx::IFont* vnFont  = large
        ? (s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont19 : (const lgfx::IFont*)&fonts::Font4)
        : (s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2);
    const lgfx::IFont* cjkFont = large
        ? (const lgfx::IFont*)&fonts::efontCN_16
        : (const lgfx::IFont*)&fonts::efontCN_14;

    std::vector<uint32_t> rawCps;
    Telex::utf8Decode(text, rawCps);

    // Filter out unsupported emoji/variation selectors
    std::vector<uint32_t> cps;
    cps.reserve(rawCps.size());
    bool hasCjk = false;
    for (uint32_t cp : rawCps) {
        if (!isSkipSymbol(cp)) {
            cps.push_back(cp);
            if (!hasCjk && isCjkCodepoint(cp)) hasCjk = true;
        }
    }
    if (cps.empty()) return;

    dst->setTextDatum(ML_DATUM);
    if (transparentBg) dst->setTextColor(fg);
    else               dst->setTextColor(fg, bg);

    if (!hasCjk) {
        dst->setFont(vnFont);
        String clean = Telex::utf8Encode(cps);
        if (dst->textWidth(clean) <= maxPx) {
            dst->drawString(clean, x, yMid);
            return;
        }
        // Binary search for max fitting prefix (O(log N) instead of O(N))
        size_t lo = 1, hi = cps.size() - 1, best = 0;
        while (lo <= hi) {
            size_t mid = (lo + hi) >> 1;
            std::vector<uint32_t> sub(cps.begin(), cps.begin() + mid);
            String cand = Telex::utf8Encode(sub) + "...";
            if (dst->textWidth(cand) <= maxPx) {
                best = mid;
                lo = mid + 1;
            } else {
                if (mid == 0) break;
                hi = mid - 1;
            }
        }
        if (best == 0) {
            dst->drawString("...", x, yMid);
        } else {
            std::vector<uint32_t> sub(cps.begin(), cps.begin() + best);
            dst->drawString(Telex::utf8Encode(sub) + "...", x, yMid);
        }
        return;
    }

    // Mixed Latin/Vietnamese + Chinese run-by-run rendering with pixel-accurate clipping
    dst->setFont(vnFont);
    int ellW = dst->textWidth("...");

    int curX = x;
    int limitX = x + maxPx;
    size_t i = 0;
    while (i < cps.size()) {
        bool cjk = isCjkCodepoint(cps[i]);
        size_t j = i + 1;
        while (j < cps.size() && isCjkCodepoint(cps[j]) == cjk) j++;

        dst->setFont(cjk ? cjkFont : vnFont);
        std::vector<uint32_t> run(cps.begin() + i, cps.begin() + j);
        String seg = Telex::utf8Encode(run);
        int w = dst->textWidth(seg);

        if (curX + w <= limitX) {
            dst->drawString(seg, curX, yMid);
            curX += w;
        } else {
            // Binary search for max fitting codepoints from this run before "..."
            size_t lo = 1, hi = run.size(), best = 0;
            String bestSeg;
            int bestW = 0;
            while (lo <= hi) {
                size_t mid = (lo + hi) >> 1;
                std::vector<uint32_t> sub(run.begin(), run.begin() + mid);
                String cand = Telex::utf8Encode(sub);
                int cw = dst->textWidth(cand);
                if (curX + cw + ellW <= limitX) {
                    best = mid;
                    bestSeg = cand;
                    bestW = cw;
                    lo = mid + 1;
                } else {
                    if (mid == 0) break;
                    hi = mid - 1;
                }
            }
            if (best > 0) {
                dst->drawString(bestSeg, curX, yMid);
                curX += bestW;
            }
            dst->setFont(vnFont);
            if (curX + ellW <= limitX) {
                dst->drawString("...", curX, yMid);
            }
            return;
        }
        i = j;
    }
}

// Draw an already-truncated mixed Vietnamese + CJK string directly (write-only opaque bg -> zero PSRAM reads!)
static void drawFittedMixedRuns(lgfx::LGFXBase* dst, const String& fitted, int x, int yMid,
                                uint16_t fg, uint16_t bg) {
    if (!dst || fitted.length() == 0) return;
    const lgfx::IFont* vnFont  = s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2;
    const lgfx::IFont* cjkFont = (const lgfx::IFont*)&fonts::efontCN_14;

    std::vector<uint32_t> cps;
    Telex::utf8Decode(fitted, cps);
    if (cps.empty()) return;

    dst->setTextDatum(ML_DATUM);
    dst->setTextColor(fg, bg);
    int curX = x;
    size_t i = 0;
    while (i < cps.size()) {
        bool cjk = isCjkCodepoint(cps[i]);
        size_t j = i + 1;
        while (j < cps.size() && isCjkCodepoint(cps[j]) == cjk) j++;
        dst->setFont(cjk ? cjkFont : vnFont);
        std::vector<uint32_t> run(cps.begin() + i, cps.begin() + j);
        String seg = Telex::utf8Encode(run);
        dst->drawString(seg, curX, yMid);
        curX += dst->textWidth(seg);
        i = j;
    }
}

static void drawWrappedMixedText(lgfx::LGFXBase* dst, const String& text, int x, int topY,
                                 int maxW, int lineH, int maxLines, uint16_t fg, uint16_t bg,
                                 bool large = false, bool centered = false,
                                 const lgfx::IFont* cjkFontOverride = nullptr) {
    if (!dst || text.length() == 0 || maxW <= 20 || maxLines <= 0) return;
    const lgfx::IFont* vnFont  = large
        ? (s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont19 : (const lgfx::IFont*)&fonts::Font4)
        : (s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2);
    const lgfx::IFont* cjkFont = cjkFontOverride
        ? cjkFontOverride
        : (large ? (const lgfx::IFont*)&fonts::efontCN_16 : (const lgfx::IFont*)&fonts::efontCN_14);

    std::vector<uint32_t> rawCps;
    Telex::utf8Decode(text, rawCps);
    std::vector<uint32_t> cps;
    cps.reserve(rawCps.size());
    for (uint32_t cp : rawCps) {
        if (cp == '\n') cps.push_back(' ');
        else if (cp != '\r' && !isSkipSymbol(cp)) cps.push_back(cp);
    }
    if (cps.empty()) return;

    auto measureLineW = [&](const std::vector<uint32_t>& lineCps) -> int {
        int total = 0;
        size_t i = 0;
        while (i < lineCps.size()) {
            bool cjk = isCjkCodepoint(lineCps[i]);
            size_t j = i + 1;
            while (j < lineCps.size() && isCjkCodepoint(lineCps[j]) == cjk) j++;
            dst->setFont(cjk ? cjkFont : vnFont);
            std::vector<uint32_t> run(lineCps.begin() + i, lineCps.begin() + j);
            total += dst->textWidth(Telex::utf8Encode(run));
            i = j;
        }
        return total;
    };

    std::vector<std::vector<uint32_t>> lines;
    size_t pos = 0;
    while (pos < cps.size() && (int)lines.size() < maxLines) {
        while (pos < cps.size() && cps[pos] == ' ') pos++;
        if (pos >= cps.size()) break;

        size_t curEnd = pos;
        size_t lastSpace = pos;
        int curW = 0;
        while (curEnd < cps.size()) {
            uint32_t cp = cps[curEnd];
            if (cp == ' ') lastSpace = curEnd;
            dst->setFont(isCjkCodepoint(cp) ? cjkFont : vnFont);
            std::vector<uint32_t> chVec = {cp};
            int cw = dst->textWidth(Telex::utf8Encode(chVec));
            if (curW + cw > maxW && curEnd > pos) {
                if (lastSpace > pos && !isCjkCodepoint(cp)) {
                    curEnd = lastSpace;
                }
                break;
            }
            curW += cw;
            curEnd++;
        }

        std::vector<uint32_t> ln(cps.begin() + pos, cps.begin() + curEnd);
        while (!ln.empty() && ln.back() == ' ') ln.pop_back();
        if (!ln.empty()) lines.push_back(std::move(ln));
        pos = curEnd;
    }

    if (pos < cps.size() && !lines.empty()) {
        std::vector<uint32_t>& last = lines.back();
        while (last.size() > 3 && measureLineW(last) + 18 > maxW) {
            last.pop_back();
        }
        last.push_back('.');
        last.push_back('.');
        last.push_back('.');
    }

    dst->setTextDatum(ML_DATUM);
    dst->setTextColor(fg, bg);
    for (size_t li = 0; li < lines.size(); ++li) {
        int lw = measureLineW(lines[li]);
        int drawX = centered ? (x + (maxW - lw) / 2) : x;
        int yMid = topY + (int)li * lineH + lineH / 2;
        size_t i = 0;
        int cx = drawX;
        while (i < lines[li].size()) {
            bool cjk = isCjkCodepoint(lines[li][i]);
            size_t j = i + 1;
            while (j < lines[li].size() && isCjkCodepoint(lines[li][j]) == cjk) j++;
            dst->setFont(cjk ? cjkFont : vnFont);
            std::vector<uint32_t> run(lines[li].begin() + i, lines[li].begin() + j);
            String seg = Telex::utf8Encode(run);
            dst->drawString(seg, cx, yMid);
            cx += dst->textWidth(seg);
            i = j;
        }
    }
}

// Zero-PSRAM-read 60 FPS cached list text renderer (pre-fits ONCE for both Vietnamese & CJK, opaque bg!)
static void drawCachedListText(lgfx::LGFXBase* dst, const String& raw,
                               String& fitCache, int16_t& fitMaxCache, bool& hasCjkCache,
                               int x, int yMid, uint16_t fg, uint16_t bg, int maxPx) {
    if (!dst || raw.length() == 0 || maxPx <= 0) return;
    const lgfx::IFont* vnFont  = s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2;
    const lgfx::IFont* cjkFont = (const lgfx::IFont*)&fonts::efontCN_14;

    if (fitMaxCache == maxPx) {
        if (fitCache.length() == 0) return;
        if (!hasCjkCache) {
            dst->setFont(vnFont);
            dst->setTextDatum(ML_DATUM);
            dst->setTextColor(fg, bg);
            dst->drawString(fitCache, x, yMid);
        } else {
            drawFittedMixedRuns(dst, fitCache, x, yMid, fg, bg);
        }
        return;
    }

    // First-time compute & cache fitted string for this maxPx
    std::vector<uint32_t> rawCps;
    Telex::utf8Decode(raw, rawCps);
    std::vector<uint32_t> cps;
    cps.reserve(rawCps.size());
    bool hasCjk = false;
    for (uint32_t cp : rawCps) {
        if (!isSkipSymbol(cp)) {
            cps.push_back(cp);
            if (!hasCjk && isCjkCodepoint(cp)) hasCjk = true;
        }
    }
    fitMaxCache = (int16_t)maxPx;
    hasCjkCache = hasCjk;

    if (cps.empty()) {
        fitCache = "";
        return;
    }

    if (!hasCjk) {
        dst->setFont(vnFont);
        String clean = Telex::utf8Encode(cps);
        if (dst->textWidth(clean) <= maxPx) {
            fitCache = clean;
        } else {
            size_t lo = 1, hi = cps.size() - 1, best = 0;
            while (lo <= hi) {
                size_t mid = (lo + hi) >> 1;
                std::vector<uint32_t> sub(cps.begin(), cps.begin() + mid);
                String cand = Telex::utf8Encode(sub) + "...";
                if (dst->textWidth(cand) <= maxPx) {
                    best = mid;
                    lo = mid + 1;
                } else {
                    if (mid == 0) break;
                    hi = mid - 1;
                }
            }
            if (best == 0) {
                fitCache = "...";
            } else {
                std::vector<uint32_t> sub(cps.begin(), cps.begin() + best);
                fitCache = Telex::utf8Encode(sub) + "...";
            }
        }
        dst->setTextDatum(ML_DATUM);
        dst->setTextColor(fg, bg);
        dst->drawString(fitCache, x, yMid);
        return;
    }

    // First-time CJK truncation into fitCache (subsequent frames skip all binary search!)
    dst->setFont(vnFont);
    int ellW = dst->textWidth("...");
    int curW = 0;
    String built;
    size_t i = 0;
    while (i < cps.size()) {
        bool cjk = isCjkCodepoint(cps[i]);
        size_t j = i + 1;
        while (j < cps.size() && isCjkCodepoint(cps[j]) == cjk) j++;
        dst->setFont(cjk ? cjkFont : vnFont);
        std::vector<uint32_t> run(cps.begin() + i, cps.begin() + j);
        String seg = Telex::utf8Encode(run);
        int w = dst->textWidth(seg);
        if (curW + w <= maxPx) {
            built += seg;
            curW += w;
        } else {
            size_t lo = 1, hi = run.size(), best = 0;
            String bestSeg;
            while (lo <= hi) {
                size_t mid = (lo + hi) >> 1;
                std::vector<uint32_t> sub(run.begin(), run.begin() + mid);
                String cand = Telex::utf8Encode(sub);
                if (curW + dst->textWidth(cand) + ellW <= maxPx) {
                    best = mid;
                    bestSeg = cand;
                    lo = mid + 1;
                } else {
                    if (mid == 0) break;
                    hi = mid - 1;
                }
            }
            if (best > 0) built += bestSeg;
            built += "...";
            break;
        }
        i = j;
    }
    fitCache = built;
    drawFittedMixedRuns(dst, fitCache, x, yMid, fg, bg);
}

// ============================================================================
// TERMINAL HARDWARE CHECK BOOT SCREEN
// ============================================================================
void DisplayUI::bootTermInit() {
    _screen = Screen::BOOT;
    _termRow = 0;
    _g->fillScreen(COL_BG);
    _g->fillRect(0, 0, TFT_WIDTH, 28, COL_BG);
    _g->drawFastHLine(10, 28, TFT_WIDTH - 20, COL_LINE);
    _g->fillSmoothRoundRect(10, 6, 22, 16, 4, COL_RED);
    _g->fillTriangle(18, 9, 18, 19, 26, 14, COL_WHITE);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    _g->drawString("ESP32-S3 Boot", 40, 14);
    present();
}

void DisplayUI::bootTermStatus(const char* label, const char* detail) {
    if (!_tft) return;
    int y = 40 + _termRow * 24;
    if (y > TFT_HEIGHT - 22) return;
    _g->fillRect(0, y, TFT_WIDTH, 22, COL_BG);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(COL_GOLD, COL_BG);
    _g->drawString("[ ... ]", 12, y + 10);
    _g->setTextColor(COL_WHITE, COL_BG);
    String line = String(label) + String(detail ? detail : "");
    _g->drawString(fitWidth(_g, line, TFT_WIDTH - 80), 68, y + 10);
    present();
}

void DisplayUI::bootTermStep(const char* label, bool ok, const char* detail) {
    if (!_tft) return;
    int y = 40 + _termRow * 24;
    if (y > TFT_HEIGHT - 22) return;
    _g->fillRect(0, y, TFT_WIDTH, 22, COL_BG);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(ok ? COL_GREEN : COL_RED, COL_BG);
    _g->drawString(ok ? "[ OK ]" : "[FAIL]", 12, y + 10);
    _g->setTextColor(COL_WHITE, COL_BG);
    String line = String(label) + String(detail ? detail : "");
    _g->drawString(fitWidth(_g, line, TFT_WIDTH - 80), 68, y + 10);
    present();
    _termRow++;
    delay(90);
}

void DisplayUI::showWifiPortal(const char* apName, const char* apIp, bool restarting, int remainSec) {
    wakePanelIfSleeping();
    cancelAllAnims();
    if (_inPortrait) setPortraitMode(false);
    _bootHoldActive = false;
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::BOOT;

    const char* ssid = (apName && apName[0]) ? apName : "ESP32-YouTube-Setup";
    const char* ip   = (apIp && apIp[0]) ? apIp : "192.168.4.1";

    _g->fillScreen(COL_BG);
    // Clean dedicated top bar (no stale Wi-Fi signal bars or colliding pills)
    _g->fillRect(0, 0, TFT_WIDTH, 28, COL_BG);
    _g->drawFastHLine(10, 28, TFT_WIDTH - 20, COL_LINE);
    _g->fillCircle(16, 14, 4, COL_ACC);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    _g->drawString("Cài đặt Wi-Fi", 26, 14);

    char rightPill[16];
    if (remainSec >= 0) {
        int mm = remainSec / 60;
        int ss = remainSec % 60;
        snprintf(rightPill, sizeof(rightPill), "%02d:%02d", mm, ss);
    } else {
        snprintf(rightPill, sizeof(rightPill), "AP Mode");
    }
    int rpw = _g->textWidth(rightPill) + 14;
    int rpx = TFT_WIDTH - 10 - rpw;
    _g->fillSmoothRoundRect(rpx, 5, rpw, 18, 9, COL_WELL_ACC);
    _g->drawRoundRect(rpx, 5, rpw, 18, 9, COL_ACC);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_WELL_ACC);
    _g->drawString(rightPill, rpx + rpw / 2, 14);

    if (restarting) {
        _g->fillSmoothRoundRect(24, 54, 272, 134, 12, COL_PANEL);
        _g->drawRoundRect(24, 54, 272, 134, 12, COL_ACC);
        _g->drawRoundRect(25, 55, 270, 132, 11, COL_ACC);
        _g->setFont(fontLarge());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(COL_ACC, COL_PANEL);
        _g->drawString("Đang mở chế độ đổi Wi-Fi", TFT_WIDTH / 2, 96);
        _g->setFont(fontSmall());
        _g->setTextColor(COL_SUB, COL_PANEL);
        _g->drawString("Khởi động lại điểm phát AP...", TFT_WIDTH / 2, 134);
        present();
        return;
    }

    _g->fillSmoothRoundRect(16, 38, 288, 154, 12, COL_PANEL);
    _g->drawRoundRect(16, 38, 288, 154, 12, COL_ACC);

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_DIM, COL_PANEL);
    _g->drawString("1. Kết nối Wi-Fi trên điện thoại:", TFT_WIDTH / 2, 58);

    _g->setFont(fontLarge());
    _g->setTextColor(COL_WHITE, COL_PANEL);
    _g->drawString(fitWidth(_g, String(ssid), 268), TFT_WIDTH / 2, 84);

    _g->drawFastHLine(36, 108, 248, COL_LINE);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_DIM, COL_PANEL);
    _g->drawString("2. Mở trình duyệt truy cập:", TFT_WIDTH / 2, 126);

    _g->setFont(fontLarge());
    _g->setTextColor(COL_GREEN, COL_PANEL);
    _g->drawString(fitWidth(_g, String(ip), 268), TFT_WIDTH / 2, 154);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_SUB, COL_BG);
    _g->drawString("Bấm BACK để hủy · Tự nối sau khi lưu", TFT_WIDTH / 2, 214);

    present();
}

void DisplayUI::showBootHoldOverlay(uint32_t heldMs, uint32_t targetMs) {
    if (!_tft || !_g) return;
    uint32_t now = millis();
    bool firstDraw = !_bootHoldActive;
    if (!firstDraw && (now - _bootHoldLastDrawMs) < 90UL) return;

    if (firstDraw) {
        wakePanelIfSleeping();
        cancelAllAnims();
        _bootHoldWasPortrait = _inPortrait;
        if (_inPortrait) setPortraitMode(false);
        if (_player && _player->isPlaying() && !_player->isAudioOnly()) {
            _player->setVideoSuspended(true);
            uint32_t t0 = millis();
            while (_player->isVideoBusy() && (millis() - t0 < 100UL)) {
                delay(2);
            }
        }
        _bootHoldActive = true;
        _g->fillScreen(COL_BG);
    }
    _bootHoldLastDrawMs = now;

    if (targetMs == 0) targetMs = 5000UL;
    uint32_t clamped = (heldMs > targetMs) ? targetMs : heldMs;
    uint32_t remMs = targetMs - clamped;
    uint32_t remSec = (remMs + 999UL) / 1000UL;

    _g->fillSmoothRoundRect(34, 42, 252, 156, 12, COL_PANEL);
    _g->drawRoundRect(34, 42, 252, 156, 12, COL_ACC);
    _g->drawRoundRect(35, 43, 250, 154, 11, COL_ACC);

    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_ACC, COL_PANEL);
    _g->drawString("Đổi mạng Wi-Fi", 160, 70);

    char cbuf[32];
    snprintf(cbuf, sizeof(cbuf), "Giữ BOOT thêm %lus...", (unsigned long)remSec);
    _g->setFont(fontSmall());
    _g->setTextColor(COL_GOLD, COL_PANEL);
    _g->drawString(cbuf, 160, 102);

    _g->fillSmoothRoundRect(52, 126, 216, 12, 6, COL_WELL);
    int fillW = (int)((clamped * 216UL) / targetMs);
    if (fillW >= 12) {
        _g->fillSmoothRoundRect(52, 126, fillW, 12, 6, COL_ACC);
    } else if (fillW > 0) {
        _g->fillRect(52, 126, fillW, 12, COL_ACC);
    }

    _g->setTextColor(COL_SUB, COL_PANEL);
    _g->drawString("Thả nút BOOT để hủy", 160, 166);

    if (firstDraw) present();
    else presentRect(34, 42, 252, 156);
}

void DisplayUI::clearBootHoldOverlay() {
    if (!_bootHoldActive) return;
    _bootHoldActive = false;
    if (_bootHoldWasPortrait) {
        _bootHoldWasPortrait = false;
        setPortraitMode(true);
    }
    if (_player) {
        _player->setVideoSuspended(false);
    }
    if (_screen == Screen::PLAYER && _player && !_player->isAudioOnly()) {
        _player->requestFullRedraw();
    } else {
        redrawCurrentScreen();
    }
}

void DisplayUI::showBootReleasePrompt() {
    if (!_tft || !_g) return;
    wakePanelIfSleeping();
    cancelAllAnims();
    if (_inPortrait) setPortraitMode(false);
    _bootHoldActive = true;

    _g->fillScreen(COL_BG);
    _g->fillSmoothRoundRect(34, 42, 252, 156, 12, COL_PANEL);
    _g->drawRoundRect(34, 42, 252, 156, 12, COL_GREEN);
    _g->drawRoundRect(35, 43, 250, 154, 11, COL_GREEN);

    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_GREEN, COL_PANEL);
    _g->drawString("Sẵn sàng đổi Wi-Fi", 160, 70);

    _g->setTextColor(COL_WHITE, COL_PANEL);
    _g->drawString("Hãy thả nút BOOT", 160, 106);

    _g->fillSmoothRoundRect(52, 132, 216, 10, 5, COL_GREEN);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_SUB, COL_PANEL);
    _g->drawString("Tự mở AP ngay khi thả", 160, 168);

    present();
}

// ============================================================================
// HEADER + LIVE CLOCK & WI-FI SIGNAL BARS + TOAST
// ============================================================================
void DisplayUI::drawStatusIcons(int rightX, int y) {
    // Clear right status zone cleanly so partial refreshes never ghost
    _g->fillRect(rightX - 116, 1, 118, 26, COL_BG);

    // 3-bar Wi-Fi signal icon
    int rssi = _net ? _net->getRssi() : -100;
    int bars = (rssi > -60) ? 3 : (rssi > -72) ? 2 : (rssi > -85) ? 1 : 0;
    _lastHeaderBars = (int8_t)bars;
    int wx = rightX - 14;
    for (int i = 0; i < 3; ++i) {
        int bh = 4 + i * 3;
        uint16_t c = (i < bars) ? COL_ACC : COL_LINE;
        _g->fillRect(wx + i * 5, y + 10 - bh, 3, bh, c);
    }

    // Live HH:MM clock next to Wi-Fi icon
    int clockLeftX = wx - 8;
    time_t now = time(nullptr);
    if (now > 1700000000L) {
        struct tm ti;
        localtime_r(&now, &ti);
        char tb[8];
        snprintf(tb, sizeof(tb), "%02d:%02d", ti.tm_hour, ti.tm_min);
        _g->setFont(fontSmall());
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(COL_WHITE, COL_BG);
        _g->drawString(tb, wx - 7, y + 5);
        clockLeftX = wx - 11 - _g->textWidth(tb);
        _lastHeaderMin = (uint32_t)(ti.tm_hour * 60 + ti.tm_min);
    }

    // AirPlay, Background Music & Background Clock Tools badges next to clock
    bool apLinked = (_net && _net->isAirPlayActive()) || (_player && _player->isAirPlay());
    bool bgMusic = (_player && _player->isPlaying() && _player->isAudioOnly() && _screen != Screen::PLAYER);
    bool bgTimer = _clockTools.isAnyBackgroundActive();
    _lastHeaderAirPlay = apLinked;
    _lastHeaderMusic = bgMusic;
    _lastHeaderTimer = bgTimer;
    int leftCur = clockLeftX;
    if (apLinked) {
        int px = leftCur - 22;
        _g->fillSmoothRoundRect(px, y - 2, 22, 14, 4, COL_WELL_ACC);
        _g->drawRoundRect(px, y - 2, 22, 14, 4, COL_ACC);
        _g->setFont(&fonts::Font0);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(COL_WHITE, COL_WELL_ACC);
        _g->drawString("AP", px + 11, y + 5);
        leftCur -= 25;
    }
    if (bgMusic) {
        int nx = leftCur - 6;
        uint16_t mc = _player->isPaused() ? COL_GOLD : COL_GREEN;
        _g->fillCircle(nx - 2, y + 8, 2, mc);
        _g->drawFastVLine(nx, y + 1, 7, mc);
        _g->drawLine(nx, y + 1, nx + 3, y + 3, mc);
        leftCur -= 12;
    }
    if (bgTimer) {
        int tx = leftCur - 7;
        uint16_t tc = (_clockTools.tmRunning || _clockTools.almEnabled) ? COL_GOLD : COL_GREEN;
        _g->drawCircle(tx, y + 5, 5, tc);
        _g->drawFastVLine(tx, y + 2, 4, tc);
        _g->drawFastHLine(tx, y + 5, 3, tc);
    }
}

void DisplayUI::refreshHeaderStatusIfNeeded(uint32_t nowMs) {
    if (nowMs - _lastHeaderCheckMs < 1000UL) return;
    _lastHeaderCheckMs = nowMs;

    // Only screens that display the 28px top header
    bool hasHeader =
        (_screen == Screen::HOME) ||
        (_screen == Screen::KEYBOARD) ||
        (_screen == Screen::SUGGESTIONS) ||
        (_screen == Screen::TOPICS) ||
        (_screen == Screen::SEARCH_RESULTS) ||
        (_screen == Screen::RECOMMEND) ||
        (_screen == Screen::FAVORITES) ||
        (_screen == Screen::HISTORY) ||
        (_screen == Screen::RADIO) ||
        (_screen == Screen::GAMES_MENU) ||
        (_screen == Screen::PC_APPS) ||
        (_screen == Screen::PC_SHORTCUTS) ||
        (_screen == Screen::SETTINGS) ||
        (_screen == Screen::LILY_SCAN) ||
        (_screen == Screen::LOADING) ||
        (_screen == Screen::CLOCK_WEATHER && _clockPage != 0) ||
        (_screen == Screen::PLAYER && _player && _player->isAudioOnly());
    if (!hasHeader) return;

    int rssi = _net ? _net->getRssi() : -100;
    int8_t bars = (int8_t)((rssi > -60) ? 3 : (rssi > -72) ? 2 : (rssi > -85) ? 1 : 0);
    bool apLinked = (_net && _net->isAirPlayActive()) || (_player && _player->isAirPlay());
    bool bgMusic = (_player && _player->isPlaying() && _player->isAudioOnly() && _screen != Screen::PLAYER);
    bool bgTimer = _clockTools.isAnyBackgroundActive();

    uint32_t curMin = _lastHeaderMin;
    time_t t = time(nullptr);
    if (t > 1700000000L) {
        struct tm ti;
        localtime_r(&t, &ti);
        curMin = (uint32_t)(ti.tm_hour * 60 + ti.tm_min);
    }

    if (curMin != _lastHeaderMin || bars != _lastHeaderBars ||
        bgMusic != _lastHeaderMusic || apLinked != _lastHeaderAirPlay ||
        bgTimer != _lastHeaderTimer) {
        drawStatusIcons(TFT_WIDTH - 8, 9);
        presentRect(TFT_WIDTH - 144, 0, 144, 28);
    }
}

void DisplayUI::drawHeader(const char* title, const char* rightHint, bool logo, bool chev) {
    _g->fillRect(0, 0, TFT_WIDTH, 28, COL_BG);
    _g->drawFastHLine(10, 28, TFT_WIDTH - 20, COL_LINE);

    int x = 10;
    if (logo) {
        _g->fillSmoothRoundRect(10, 6, 22, 16, 4, COL_RED);
        _g->fillTriangle(18, 9, 18, 19, 26, 14, COL_WHITE);
        x = 38;
    } else if (chev) {
        _g->drawLine(14, 9, 9, 14, COL_SUB);
        _g->drawLine(9, 14, 14, 19, COL_SUB);
        _g->drawLine(15, 9, 10, 14, COL_SUB);
        _g->drawLine(10, 14, 15, 19, COL_SUB);
        x = 22;
    }

    drawStatusIcons(TFT_WIDTH - 8, 9);

    bool apLinked = (_net && _net->isAirPlayActive()) || (_player && _player->isAirPlay());
    int statusLeft = apLinked ? (TFT_WIDTH - 114) : (TFT_WIDTH - 88);
    if (rightHint && rightHint[0]) {
        _g->setFont(fontSmall());
        String rh = fitWidth(_g, String(rightHint), 92);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(COL_SUB, COL_BG);
        _g->drawString(rh, statusLeft - 6, 14);
        statusLeft -= max(48, (int)_g->textWidth(rh) + 12);
    }

    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    int maxTitleW = statusLeft - x - 4;
    if (maxTitleW < 60) maxTitleW = 60;
    _g->drawString(fitWidth(_g, String(title), maxTitleW), x, 14);
}

void DisplayUI::updateHeaderCounter(int selIdx, int total) {
    if (total <= 0) return;
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%d/%d", selIdx + 1, total);
    const int rx = TFT_WIDTH - 144;
    const int rw = 52;
    _g->fillRect(rx, 4, rw, 20, COL_BG);
    _g->setFont(fontSmall());
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(COL_SUB, COL_BG);
    _g->drawString(cnt, TFT_WIDTH - 94, 14);
    presentRect(rx, 4, rw, 20);
}

void DisplayUI::showToast(const String& msg, uint32_t durationMs) {
    _toastText = msg;
    _toastExpireMs = millis() + durationMs;
    if (_screen != Screen::PLAYER && !_slideAnimating) {
        drawToastOverlay();
        present();
    }
}

void DisplayUI::drawToastOverlay() {
    if (_toastText.length() == 0 || timeReached32(millis(), _toastExpireMs)) return;
    _g->setFont(fontSmall());
    String s = fitWidth(_g, _toastText, TFT_WIDTH - 48);
    int w = _g->textWidth(s) + 24;
    int h = 26;
    int x = (TFT_WIDTH - w) / 2;
    bool isLily = (_screen == Screen::LILY_VIEW || _screen == Screen::LILY_SCAN);
    int y = isLily ? (TFT_HEIGHT - 58) : (TFT_HEIGHT - 34);
    uint16_t tbg = isLily ? LILY_TOAST_BG : COL_BG;
    uint16_t tbd = isLily ? LILY_TOAST_BD : COL_ACC;
    uint16_t tfg = isLily ? LILY_TEXT_MAIN : COL_WHITE;
    _g->fillSmoothRoundRect(x, y, w, h, 13, tbg);
    _g->drawRoundRect(x, y, w, h, 13, tbd);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(tfg, tbg);
    _g->drawString(s, TFT_WIDTH / 2, y + h / 2);
}

void DisplayUI::drawScrollbarFloat(int y0, int trackH, float first, int vis, int total) {
    if (total <= vis || vis <= 0) return;
    int th = max(14, (trackH * vis) / total);
    float maxFirst = (float)max(1, total - vis);
    float ratio = first / maxFirst;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    int ty = y0 + (int)roundf((float)(trackH - th) * ratio);
    _g->fillRect(TFT_WIDTH - 4, y0, 2, trackH, COL_LINE);
    _g->fillRect(TFT_WIDTH - 4, ty, 2, th, COL_SUB);
}

void DisplayUI::drawScrollbar(int y0, int trackH, int first, int vis, int total) {
    drawScrollbarFloat(y0, trackH, (float)first, vis, total);
}

void DisplayUI::drawEmptyState(const char* iconKind, const char* title, const char* sub) {
    int cx = TFT_WIDTH / 2;
    int cy = 104;
    _g->fillCircle(cx, cy, 28, COL_PANEL);
    _g->drawCircle(cx, cy, 28, COL_LINE);
    drawGridIcon(iconKind, cx, cy, COL_DIM);

    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    _g->drawString(fitWidth(_g, String(title), TFT_WIDTH - 24), cx, 152);

    if (sub && sub[0]) {
        _g->setFont(fontSmall());
        _g->setTextColor(COL_DIM, COL_BG);
        _g->drawString(fitWidth(_g, String(sub), TFT_WIDTH - 24), cx, 178);
    }
}

void DisplayUI::drawGridIcon(const char* kind, int cx, int cy, uint16_t col) {
    if (strcmp(kind, "search") == 0) {
        _g->drawCircle(cx - 2, cy - 2, 7, col);
        _g->drawCircle(cx - 2, cy - 2, 6, col);
        _g->drawLine(cx + 3, cy + 3, cx + 8, cy + 8, col);
        _g->drawLine(cx + 4, cy + 3, cx + 9, cy + 8, col);
    } else if (strcmp(kind, "star") == 0) {
        _g->fillTriangle(cx, cy - 9, cx - 7, cy + 5, cx + 7, cy + 5, col);
        _g->fillTriangle(cx, cy + 9, cx - 7, cy - 4, cx + 7, cy - 4, col);
    } else if (strcmp(kind, "tag") == 0) {
        _g->drawLine(cx - 3, cy - 7, cx - 5, cy + 7, col);
        _g->drawLine(cx + 4, cy - 7, cx + 2, cy + 7, col);
        _g->drawFastHLine(cx - 7, cy - 2, 14, col);
        _g->drawFastHLine(cx - 7, cy + 3, 14, col);
    } else if (strcmp(kind, "radio") == 0) {
        _g->drawLine(cx - 4, cy - 3, cx + 6, cy - 9, col);
        _g->drawRoundRect(cx - 8, cy - 3, 16, 11, 2, col);
        _g->drawCircle(cx - 3, cy + 2, 3, col);
        _g->drawFastHLine(cx + 2, cy + 1, 4, col);
        _g->drawFastHLine(cx + 2, cy + 4, 4, col);
    } else if (strcmp(kind, "heart") == 0) {
        _g->fillCircle(cx - 4, cy - 2, 4, col);
        _g->fillCircle(cx + 4, cy - 2, 4, col);
        _g->fillTriangle(cx - 8, cy - 1, cx + 8, cy - 1, cx, cy + 8, col);
    } else if (strcmp(kind, "clock") == 0) {
        _g->drawCircle(cx, cy, 8, col);
        _g->drawCircle(cx, cy, 7, col);
        _g->drawFastVLine(cx, cy - 5, 5, col);
        _g->drawLine(cx, cy, cx + 4, cy + 2, col);
    } else if (strcmp(kind, "cal") == 0) {
        _g->drawRoundRect(cx - 8, cy - 7, 16, 15, 2, col);
        _g->drawFastHLine(cx - 8, cy - 2, 16, col);
        _g->drawFastVLine(cx - 4, cy - 9, 3, col);
        _g->drawFastVLine(cx + 4, cy - 9, 3, col);
        _g->fillRect(cx - 4, cy + 1, 3, 3, col);
        _g->fillRect(cx + 1, cy + 1, 3, 3, col);
    } else if (strcmp(kind, "gear") == 0) {
        _g->drawCircle(cx, cy, 4, col);
        for (int a = 0; a < 8; ++a) {
            float rad = a * 0.785398f;
            int x1 = cx + (int)roundf(cosf(rad) * 5.5f);
            int y1 = cy + (int)roundf(sinf(rad) * 5.5f);
            int x2 = cx + (int)roundf(cosf(rad) * 8.5f);
            int y2 = cy + (int)roundf(sinf(rad) * 8.5f);
            _g->drawLine(x1, y1, x2, y2, col);
        }
    } else if (strcmp(kind, "note") == 0) {
        _g->fillCircle(cx - 4, cy + 4, 3, col);
        _g->fillCircle(cx + 4, cy + 2, 3, col);
        _g->drawFastVLine(cx - 1, cy - 6, 10, col);
        _g->drawFastVLine(cx + 7, cy - 8, 10, col);
        _g->drawLine(cx - 1, cy - 6, cx + 7, cy - 8, col);
        _g->drawLine(cx - 1, cy - 5, cx + 7, cy - 7, col);
    } else if (strcmp(kind, "game") == 0) {
        _g->drawRoundRect(cx - 9, cy - 5, 18, 11, 4, col);
        _g->drawFastHLine(cx - 6, cy, 4, col);
        _g->drawFastVLine(cx - 4, cy - 2, 5, col);
        _g->fillCircle(cx + 3, cy - 1, 1, col);
        _g->fillCircle(cx + 6, cy + 1, 1, col);
    } else if (strcmp(kind, "pc") == 0) {
        // 2x2 App Launcher grid icon
        _g->fillRoundRect(cx - 7, cy - 7, 6, 6, 1, col);
        _g->fillRoundRect(cx + 1, cy - 7, 6, 6, 1, col);
        _g->fillRoundRect(cx - 7, cy + 1, 6, 6, 1, col);
        _g->drawRoundRect(cx + 1, cy + 1, 6, 6, 1, col);
    } else if (strcmp(kind, "ctrl") == 0) {
        // Lightning bolt / quick shortcut icon
        _g->fillTriangle(cx + 1, cy - 9, cx - 6, cy + 1, cx + 1, cy + 1, col);
        _g->fillTriangle(cx - 1, cy + 9, cx + 6, cy - 1, cx - 1, cy - 1, col);
    } else if (strcmp(kind, "monitor") == 0) {
        // Desktop monitor icon
        _g->drawRoundRect(cx - 9, cy - 7, 18, 12, 2, col);
        _g->drawFastHLine(cx - 5, cy + 8, 10, col);
        _g->drawFastVLine(cx, cy + 5, 3, col);
        _g->drawLine(cx - 5, cy, cx - 2, cy - 3, col);
        _g->drawLine(cx - 2, cy - 3, cx + 1, cy + 1, col);
        _g->drawLine(cx + 1, cy + 1, cx + 5, cy - 4, col);
    } else if (strcmp(kind, "web") == 0) {
        // Globe / web URL icon
        _g->drawCircle(cx, cy, 8, col);
        _g->drawFastHLine(cx - 7, cy, 14, col);
        _g->drawEllipse(cx, cy, 4, 8, col);
    } else if (strcmp(kind, "power") == 0) {
        _g->drawCircle(cx, cy + 1, 6, col);
        _g->fillRect(cx - 2, cy - 6, 5, 5, COL_PANEL);
        _g->drawFastVLine(cx, cy - 7, 7, col);
    } else if (strcmp(kind, "lily") == 0) {
        // Stacked Chinese Flashcard icon
        _g->drawFastHLine(cx - 8, cy - 8, 11, col);
        _g->drawFastVLine(cx + 2, cy - 8, 3, col);
        _g->drawFastVLine(cx - 8, cy - 8, 11, col);
        _g->drawFastHLine(cx - 8, cy + 2, 3, col);
        _g->drawRoundRect(cx - 5, cy - 5, 13, 13, 2, col);
        _g->drawRect(cx - 2, cy - 1, 7, 5, col);
        _g->drawFastVLine(cx + 1, cy - 3, 9, col);
    } else if (strcmp(kind, "tiktok") == 0) {
        // Layered cyan + coral + white TikTok musical note icon
        uint16_t tkCyan  = 0x07FE;
        uint16_t tkCoral = 0xFA2A;
        _g->fillCircle(cx - 3, cy + 4, 4, tkCyan);
        _g->drawFastVLine(cx + 0, cy - 7, 11, tkCyan);
        _g->fillCircle(cx - 1, cy + 4, 4, tkCoral);
        _g->drawFastVLine(cx + 2, cy - 7, 11, tkCoral);
        _g->fillCircle(cx - 2, cy + 4, 4, col);
        _g->fillRect(cx + 0, cy - 7, 3, 11, col);
        _g->fillTriangle(cx + 2, cy - 7, cx + 2, cy - 3, cx + 7, cy - 3, tkCoral);
        _g->drawFastHLine(cx + 2, cy - 4, 5, col);
    }
}

void DisplayUI::drawHomeTileIcon(const char* kind, int cx, int cy, bool sel) {
    uint16_t cardBg = sel ? COL_SEL : COL_PANEL;
    uint16_t accent = COL_ACC;

    if (strcmp(kind, "search") == 0)      accent = COL_ACC;
    else if (strcmp(kind, "tiktok") == 0) accent = COL_RED;
    else if (strcmp(kind, "star") == 0)   accent = COL_GOLD;
    else if (strcmp(kind, "radio") == 0)  accent = COL_GREEN;
    else if (strcmp(kind, "heart") == 0)  accent = COL_RED;
    else if (strcmp(kind, "clock") == 0)  accent = COL_VIOLET;
    else if (strcmp(kind, "pc") == 0)     accent = COL_ACC;
    else if (strcmp(kind, "ctrl") == 0)   accent = COL_GOLD;
    else if (strcmp(kind, "lily") == 0)   accent = COL_GREEN;
    else if (strcmp(kind, "game") == 0)   accent = COL_VIOLET;
    else if (strcmp(kind, "cal") == 0)    accent = COL_RED;
    else if (strcmp(kind, "gear") == 0)   accent = COL_SUB;

    uint16_t wellCol = blend565(cardBg, accent, sel ? 62 : 30);
    _g->fillCircle(cx, cy, 18, wellCol);
    if (sel) {
        _g->drawCircle(cx, cy, 18, accent);
    }

    if (strcmp(kind, "search") == 0) {
        _g->drawCircle(cx - 2, cy - 2, 6, accent);
        _g->drawCircle(cx - 2, cy - 2, 5, COL_WHITE);
        _g->drawLine(cx + 2, cy + 3, cx + 8, cy + 9, COL_WHITE);
        _g->drawLine(cx + 3, cy + 2, cx + 9, cy + 8, accent);
    } else if (strcmp(kind, "tiktok") == 0) {
        _g->fillCircle(cx - 3, cy + 4, 4, COL_ACC);
        _g->drawFastVLine(cx, cy - 8, 12, COL_ACC);
        _g->fillCircle(cx - 1, cy + 4, 4, COL_RED);
        _g->drawFastVLine(cx + 2, cy - 8, 12, COL_RED);
        _g->fillCircle(cx - 2, cy + 4, 4, COL_WHITE);
        _g->fillRect(cx, cy - 8, 2, 12, COL_WHITE);
        _g->fillTriangle(cx + 1, cy - 8, cx + 1, cy - 4, cx + 7, cy - 4, COL_RED);
        _g->drawFastHLine(cx + 1, cy - 5, 5, COL_WHITE);
        _g->fillCircle(cx - 2, cy + 4, 1, wellCol);
    } else if (strcmp(kind, "star") == 0) {
        _g->fillTriangle(cx, cy - 9, cx - 3, cy - 2, cx + 3, cy - 2, COL_GOLD);
        _g->fillTriangle(cx + 9, cy - 2, cx + 2, cy - 2, cx + 3, cy + 2, COL_GOLD);
        _g->fillTriangle(cx - 9, cy - 2, cx - 2, cy - 2, cx - 3, cy + 2, COL_GOLD);
        _g->fillTriangle(cx + 6, cy + 8, cx + 3, cy + 1, cx, cy + 4, COL_GOLD);
        _g->fillTriangle(cx - 6, cy + 8, cx - 3, cy + 1, cx, cy + 4, COL_GOLD);
        _g->fillCircle(cx, cy, 3, COL_GOLD);
        _g->fillCircle(cx, cy, 1, COL_WHITE);
    } else if (strcmp(kind, "radio") == 0) {
        _g->drawLine(cx - 4, cy - 2, cx + 6, cy - 9, COL_SUB);
        _g->fillCircle(cx + 6, cy - 9, 1, COL_GREEN);
        _g->drawRoundRect(cx - 8, cy - 2, 16, 10, 3, COL_GREEN);
        _g->fillRoundRect(cx - 7, cy - 1, 14, 8, 2, blend565(wellCol, COL_GREEN, 50));
        _g->drawCircle(cx - 3, cy + 3, 2, COL_WHITE);
        _g->drawFastHLine(cx + 2, cy + 1, 4, COL_WHITE);
        _g->drawFastHLine(cx + 2, cy + 4, 4, COL_GOLD);
    } else if (strcmp(kind, "heart") == 0) {
        _g->fillCircle(cx - 4, cy - 2, 4, COL_RED);
        _g->fillCircle(cx + 4, cy - 2, 4, COL_RED);
        _g->fillTriangle(cx - 8, cy - 1, cx + 8, cy - 1, cx, cy + 8, COL_RED);
        _g->fillCircle(cx - 5, cy - 3, 1, COL_WHITE);
    } else if (strcmp(kind, "clock") == 0) {
        _g->drawCircle(cx, cy, 8, COL_VIOLET);
        _g->drawCircle(cx, cy, 7, COL_VIOLET);
        _g->drawFastVLine(cx, cy - 5, 6, COL_WHITE);
        _g->drawLine(cx, cy, cx + 4, cy + 2, COL_ACC);
        _g->fillCircle(cx, cy, 1, COL_GOLD);
    } else if (strcmp(kind, "pc") == 0) {
        _g->fillRoundRect(cx - 7, cy - 7, 6, 6, 2, COL_ACC);
        _g->fillRoundRect(cx + 1, cy - 7, 6, 6, 2, COL_GREEN);
        _g->fillRoundRect(cx - 7, cy + 1, 6, 6, 2, COL_GOLD);
        _g->drawRoundRect(cx + 1, cy + 1, 6, 6, 2, COL_WHITE);
    } else if (strcmp(kind, "ctrl") == 0) {
        _g->fillTriangle(cx + 2, cy - 9, cx - 6, cy + 1, cx, cy + 1, COL_GOLD);
        _g->fillTriangle(cx - 2, cy + 9, cx + 6, cy - 1, cx, cy - 1, COL_GOLD);
        _g->drawLine(cx + 1, cy - 7, cx - 4, cy, COL_WHITE);
    } else if (strcmp(kind, "lily") == 0) {
        _g->drawRoundRect(cx - 8, cy - 8, 12, 13, 2, COL_SUB);
        _g->fillRoundRect(cx - 4, cy - 4, 12, 13, 2, wellCol);
        _g->drawRoundRect(cx - 4, cy - 4, 12, 13, 2, COL_GREEN);
        _g->fillRect(cx - 1, cy - 1, 6, 2, COL_WHITE);
        _g->fillRect(cx - 1, cy + 3, 4, 2, COL_ACC);
    } else if (strcmp(kind, "game") == 0) {
        _g->drawRoundRect(cx - 9, cy - 5, 18, 11, 4, COL_VIOLET);
        _g->fillRoundRect(cx - 8, cy - 4, 16, 9, 3, blend565(wellCol, COL_VIOLET, 45));
        _g->fillRect(cx - 6, cy - 1, 5, 2, COL_WHITE);
        _g->fillRect(cx - 4, cy - 3, 2, 6, COL_WHITE);
        _g->fillCircle(cx + 4, cy - 2, 1, COL_ACC);
        _g->fillCircle(cx + 6, cy + 1, 1, COL_GREEN);
    } else if (strcmp(kind, "cal") == 0) {
        _g->drawRoundRect(cx - 8, cy - 7, 16, 15, 3, COL_SUB);
        _g->fillRoundRect(cx - 8, cy - 7, 16, 5, 2, COL_RED);
        _g->fillRect(cx - 5, cy - 9, 2, 3, COL_WHITE);
        _g->fillRect(cx + 3, cy - 9, 2, 3, COL_WHITE);
        _g->fillCircle(cx - 4, cy + 1, 1, COL_ACC);
        _g->fillCircle(cx,     cy + 1, 1, COL_WHITE);
        _g->fillCircle(cx + 4, cy + 1, 1, COL_WHITE);
        _g->fillCircle(cx - 4, cy + 5, 1, COL_WHITE);
        _g->fillCircle(cx,     cy + 5, 1, COL_GOLD);
    } else if (strcmp(kind, "gear") == 0) {
        _g->drawCircle(cx, cy, 5, COL_SUB);
        _g->drawCircle(cx, cy, 4, COL_WHITE);
        for (int a = 0; a < 8; ++a) {
            float rad = a * 0.785398f;
            int x1 = cx + (int)roundf(cosf(rad) * 5.0f);
            int y1 = cy + (int)roundf(sinf(rad) * 5.0f);
            int x2 = cx + (int)roundf(cosf(rad) * 8.5f);
            int y2 = cy + (int)roundf(sinf(rad) * 8.5f);
            _g->drawLine(x1, y1, x2, y2, COL_SUB);
        }
        _g->fillCircle(cx, cy, 2, wellCol);
        _g->drawPixel(cx, cy, COL_ACC);
    } else {
        drawGridIcon(kind, cx, cy, sel ? COL_WHITE : COL_DIM);
    }
}

// ============================================================================
// HOME SCREEN — 2-PAGE 3x2 MIDNIGHT NAVY GRID (12 Edge-to-Edge Tiles)
// ============================================================================
struct HomeTile {
    const char* label;
    const char* icon;
};

static constexpr int HOME_COLS     = 3;
static constexpr int HOME_ROWS     = 2;
static constexpr int HOME_PER_PAGE = HOME_COLS * HOME_ROWS; // 6
static constexpr int HOME_TOTAL    = 12;
static constexpr int HOME_PAGES    = (HOME_TOTAL + HOME_PER_PAGE - 1) / HOME_PER_PAGE; // 2

static const HomeTile HOME_TILES[HOME_TOTAL] = {
    // Page 1 — Media & Discovery
    {"Tìm kiếm",    "search"},
    {"TikTok",      "tiktok"},
    {"Đề xuất",     "star"},
    {"Radio",       "radio"},
    {"Yêu thích",   "heart"},
    {"Lịch sử",     "clock"},
    // Page 2 — PC Control, LilyGO & System
    {"Mở App PC",   "pc"},
    {"Phím tắt PC", "ctrl"},
    {"LilyGO",      "lily"},
    {"Trò chơi",    "game"},
    {"Đồng hồ",     "cal"},
    {"Cài đặt",     "gear"}
};

static constexpr int HOME_TW    = 98;
static constexpr int HOME_TH    = 88;
static constexpr int HOME_GAP_X = 5;
static constexpr int HOME_GAP_Y = 8;
static constexpr int HOME_X0    = 8;
static constexpr int HOME_Y0    = 35;

void DisplayUI::startHomeAnim(uint8_t targetIdx, bool snap, bool fastRepeat) {
    uint8_t localIdx = targetIdx % HOME_PER_PAGE;
    float tx = (float)(HOME_X0 + (localIdx % HOME_COLS) * (HOME_TW + HOME_GAP_X));
    float ty = (float)(HOME_Y0 + (localIdx / HOME_COLS) * (HOME_TH + HOME_GAP_Y));
    if (snap || !s_uiCanvasReady) {
        _homeFromX = _homeToX = _homeCurX = tx;
        _homeFromY = _homeToY = _homeCurY = ty;
        _homePrevDrawX = (int)tx;
        _homePrevDrawY = (int)ty;
        _homeAnimating = false;
    } else {
        _homeFromX = _homeCurX;
        _homeFromY = _homeCurY;
        _homeToX = tx;
        _homeToY = ty;
        _homeAnimDurMs = fastRepeat ? 95UL : UI_ANIM_MS;
        _homeAnimT0 = millis() - 16; // Immediate first-frame motion (no wasted t=0 frame!)
        _homeAnimating = true;
        _lastAnimFrameMs = 0;
    }
}

void DisplayUI::drawHomeFrame(float selX, float selY, bool fullPush, bool pushNow) {
    int sx = (int)roundf(selX);
    int sy = (int)roundf(selY);
    _homePage = _homeSel / HOME_PER_PAGE;
    int baseIdx = _homePage * HOME_PER_PAGE;

    int minX = 0, minY = 30, maxX = TFT_WIDTH, maxY = TFT_HEIGHT;
    if (fullPush) {
        _g->fillScreen(COL_BG);
        char pgHint[8];
        snprintf(pgHint, sizeof(pgHint), "%d/%d", (int)_homePage + 1, HOME_PAGES);
        drawHeader("YouTube", pgHint, true, false);
    } else {
        minX = max(0, min(_homePrevDrawX, sx) - 2);
        minY = max(30, min(_homePrevDrawY, sy) - 2);
        maxX = min(TFT_WIDTH, max(_homePrevDrawX, sx) + HOME_TW + 2);
        maxY = min(TFT_HEIGHT, max(_homePrevDrawY, sy) + HOME_TH + 2);
        if (maxX <= minX || maxY <= minY) {
            _homePrevDrawX = sx;
            _homePrevDrawY = sy;
            return;
        }
        _g->fillRect(minX, minY, maxX - minX, maxY - minY, COL_BG);
        _g->setClipRect(minX, minY, maxX - minX, maxY - minY);
    }

    // 1. Draw base cards overlapping dirty band (3x2 minimalist N16R8 slate cards)
    for (int li = 0; li < HOME_PER_PAGE; ++li) {
        if (baseIdx + li >= HOME_TOTAL) break;
        int x = HOME_X0 + (li % HOME_COLS) * (HOME_TW + HOME_GAP_X);
        int y = HOME_Y0 + (li / HOME_COLS) * (HOME_TH + HOME_GAP_Y);
        if (!fullPush && (x + HOME_TW <= minX || x >= maxX || y + HOME_TH <= minY || y >= maxY)) continue;
        _g->fillRoundRect(x, y, HOME_TW, HOME_TH, 12, COL_PANEL);
        _g->drawRoundRect(x, y, HOME_TW, HOME_TH, 12, COL_LINE);
    }

    // 2. Draw smooth gliding selection card & crisp 2px Sky Cyan border
    _g->fillRoundRect(sx, sy, HOME_TW, HOME_TH, 12, COL_SEL);
    _g->drawRoundRect(sx, sy, HOME_TW, HOME_TH, 12, COL_ACC);
    _g->drawRoundRect(sx + 1, sy + 1, HOME_TW - 2, HOME_TH - 2, 11, COL_ACC);

    // 3. Draw icons, count badges, and labels crisp on top (only for tiles overlapping dirty band)
    for (int li = 0; li < HOME_PER_PAGE; ++li) {
        int gi = baseIdx + li;
        if (gi >= HOME_TOTAL) break;
        int x = HOME_X0 + (li % HOME_COLS) * (HOME_TW + HOME_GAP_X);
        int y = HOME_Y0 + (li / HOME_COLS) * (HOME_TH + HOME_GAP_Y);
        if (!fullPush && (x + HOME_TW <= minX || x >= maxX || y + HOME_TH <= minY || y >= maxY)) continue;
        bool sel = (gi == _homeSel);
        uint16_t cardBg = sel ? COL_SEL : COL_PANEL;

        int icx = x + HOME_TW / 2;
        int icy = y + 31;
        drawHomeTileIcon(HOME_TILES[gi].icon, icx, icy, sel);

        int badgeVal = (gi == 4) ? _cfg.favCount : (gi == 5) ? _cfg.histCount : 0;
        if (badgeVal > 0) {
            char btxt[8];
            snprintf(btxt, sizeof(btxt), "%d", badgeVal > 99 ? 99 : badgeVal);
            _g->setFont(&fonts::Font0);
            int bw = max(16, (int)_g->textWidth(btxt) + 8);
            int bx = x + HOME_TW - bw - 6;
            int by = y + 6;
            if (fullPush) _g->fillSmoothRoundRect(bx, by, bw, 13, 6, sel ? COL_ACC : COL_WELL);
            else          _g->fillRoundRect(bx, by, bw, 13, 6, sel ? COL_ACC : COL_WELL);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(sel ? COL_BG : COL_SUB, sel ? COL_ACC : COL_WELL);
            _g->drawString(btxt, bx + bw / 2, by + 7);
        }

        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(sel ? COL_WHITE : COL_SUB, cardBg);
        _g->drawString(HOME_TILES[gi].label, icx, y + 68);
    }

    // 4. Bottom minimalist page indicator matching N16R8 footer
    if (fullPush || maxY >= 226) {
        int totalW = (HOME_PAGES - 1) * (6 + 6) + 14;
        int px = (TFT_WIDTH / 2) - (totalW / 2);
        for (int p = 0; p < HOME_PAGES; ++p) {
            bool active = (p == _homePage);
            int pw = active ? 14 : 6;
            _g->fillRoundRect(px, 228, pw, 4, 2, active ? COL_ACC : COL_LINE);
            px += pw + 6;
        }
    }

    if (!fullPush) {
        _g->clearClipRect();
    }

    drawToastOverlay();

    if (pushNow) {
        if (fullPush) {
            present();
        } else {
            presentRect(minX, minY, maxX - minX, maxY - minY);
        }
    }
    _homePrevDrawX = sx;
    _homePrevDrawY = sy;
}

void DisplayUI::showHome(bool animate) {
    if (_inPortrait) {
        setPortraitMode(false);
        animate = false;
    }
    Screen prevScreen = _screen;
    bool fromFullVisual = (prevScreen == Screen::PLAYER || prevScreen == Screen::CLOCK_WEATHER ||
                           prevScreen == Screen::GAME_PLAY);
    bool slideBack = animate && !fromFullVisual && (prevScreen != Screen::BOOT && prevScreen != Screen::HOME);

    _screen = Screen::HOME;
    _pendingNetScreen = Screen::BOOT;
    _lastActivityMs = millis();
    _screenEnterMs = _lastActivityMs;
    cancelAllAnims();
    startHomeAnim(_homeSel, true);

    if (fromFullVisual) {
        scrubLcdRetention();
    }

    if (slideBack) {
        drawHomeFrame(_homeCurX, _homeCurY, true, false);
        startScreenSlide(-1);
    } else {
        drawHomeFrame(_homeCurX, _homeCurY, true, true);
    }
}

void DisplayUI::drawHomeGrid(int /*onlyIdx*/) {
    drawHomeFrame(_homeCurX, _homeCurY, true);
}

void DisplayUI::noteUserActivity() {
    _lastActivityMs = millis();
}

void DisplayUI::notifyLocalVolumeChange(uint8_t /*vol*/) {
    _musicVolActiveUntilMs = millis() + 900UL;
}

void DisplayUI::updateSettings(const AppSettings& cfg) {
    bool countsChanged = (_cfg.favCount != cfg.favCount || _cfg.histCount != cfg.histCount);
    bool volChanged = (_cfg.volume != cfg.volume);
    if (_cfg.city != cfg.city) {
        _lastWeatherReqMs = 0;
    }
    uint8_t keepVcom = _cfg.vcom;
    _cfg = cfg;
    _cfg.vcom = keepVcom;
    if (_screen == Screen::HOME && countsChanged && !_slideAnimating && !_homeAnimating) {
        drawHomeFrame(_homeCurX, _homeCurY, true, true);
    } else if (_screen == Screen::SETTINGS && !_listAnimating && !_slideAnimating) {
        drawSettingsAll();
        present();
    } else if (_screen == Screen::LILY_VIEW && volChanged && _lily &&
               !_slideAnimating && !_lilyHomeAnim && _lilyCardAnim == LilyCardAnimKind::NONE) {
        drawLilyHeader(_lily->getState(), _lilyProgAnim ? _lilyProgCur : -1.0f);
        presentRect(0, 0, TFT_WIDTH, 26);
    }
}

// ============================================================================
// 7-PAGE CLOCK, LUNAR, FORECAST, CALENDAR, PC MONITOR, STOPWATCH, TIMER, ALARM
// ============================================================================
void DisplayUI::initAlarmSettings(bool on, uint8_t h, uint8_t m) {
    _clockTools.almInit(on, h, m);
}

void DisplayUI::saveAlarmNvs() {
    Preferences ap;
    ap.begin("ytplayer", false);
    ap.putBool("alm_on", _clockTools.almEnabled);
    ap.putUChar("alm_h", _clockTools.almHour);
    ap.putUChar("alm_m", _clockTools.almMin);
    ap.end();
}

void DisplayUI::wakePanelIfSleeping() {
    if (!_panelSleeping) return;
    _panelSleeping = false;
    if (_tft) {
        TftLockGuard lock;
        _tft->writecommand(0x29); // DISPON
    }
}

void DisplayUI::showClockWeather(uint8_t page) {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL)) ||
                     (_screen == Screen::PLAYER || _screen == Screen::GAME_PLAY);
    _screen = Screen::CLOCK_WEATHER;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _clockTools.tmAdjusting = false;
    _clockTools.almAdjusting = false;
    _clockTools.tmFocus = 1;
    _clockTools.almFocus = 0;
    _clockPage = page % CLOCK_PAGES;
    _calMonthOffset = 0;
    _lastClockMin = -1;
    _lastClockDay = -1;
    _lastClockTickMs = millis();
    _lastSwDrawMs = 0;
    _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
    _lastAlarmWallMin = -1;

    if (needScrub) {
        scrubLcdRetention();
    } else if (_tft) {
        TftLockGuard lock;
        _tft->startWrite();
        _tft->fillScreen(TFT_BLACK);
        _tft->endWrite();
    }

    if (_net && (_net->isConnected() || _net->hasCompanion())) {
        if (!_weather.valid || (millis() - _lastWeatherReqMs) > 60000) {
            _lastWeatherReqMs = millis();
            _net->sendRequestWeather();
        }
        if (_clockPage == 3 && _net->isConnected()) {
            _lastPcReqMs = millis();
            _net->sendRequestPcStats();
        }
    }

    drawClockPage();
}

void DisplayUI::updateWeather(const WeatherInfo& info) {
    _weather = info;
    if (_screen == Screen::CLOCK_WEATHER && (_clockPage == 0 || _clockPage == 1)) {
        drawClockPage();
    }
}

void DisplayUI::updatePcStats(const PcStats& stats) {
    bool firstValid = !_pcStats.valid && stats.valid;
    _pcStats = stats;
    if (stats.valid) {
        _pcOrbitStep = (_pcOrbitStep + 1) % 24;
        uint8_t c = (uint8_t)constrain((int)roundf(stats.cpuPct), 0, 100);
        if (_pcHistCount < PC_HIST_N) {
            _pcCpuHist[_pcHistCount++] = c;
        } else {
            memmove(_pcCpuHist, _pcCpuHist + 1, PC_HIST_N - 1);
            _pcCpuHist[PC_HIST_N - 1] = c;
        }
        bool onPcPage = (_screen == Screen::CLOCK_WEATHER && _clockPage == 3);
        if (firstValid || !s_uiCanvasReady || !onPcPage) {
            _pcFromCpu = _pcDispCpu = stats.cpuPct;
            _pcFromRam = _pcDispRam = stats.ramPct;
            _pcFromDisk = _pcDispDisk = stats.diskPct;
            _pcAnimating = false;
            if (onPcPage) {
                drawPcMonitorPage(false);
                drawPageDots(3);
                present();
            }
        } else {
            _pcFromCpu = _pcDispCpu;
            _pcFromRam = _pcDispRam;
            _pcFromDisk = _pcDispDisk;
            _pcAnimT0 = millis();
            _pcAnimating = true;
        }
    }
}

void DisplayUI::drawPageDots(uint8_t activePage) {
    int y = TFT_HEIGHT - 9;
    for (uint8_t i = 0; i < CLOCK_PAGES; ++i) {
        int x = TFT_WIDTH / 2 + (int)((i - (CLOCK_PAGES - 1) * 0.5f) * 14.0f);
        _g->fillCircle(x, y, (i == activePage) ? 3 : 2, (i == activePage) ? COL_WHITE : COL_LINE);
    }
}

void DisplayUI::drawWeatherIcon(int cx, int cy, int wmoCode, bool isDay) {
    if (wmoCode <= 1 && isDay) {
        _g->fillCircle(cx, cy, 8, COL_GOLD);
        for (int a = 0; a < 8; ++a) {
            float rad = a * 0.785398f;
            int x1 = cx + (int)roundf(cosf(rad) * 11.0f);
            int y1 = cy + (int)roundf(sinf(rad) * 11.0f);
            int x2 = cx + (int)roundf(cosf(rad) * 15.0f);
            int y2 = cy + (int)roundf(sinf(rad) * 15.0f);
            _g->drawLine(x1, y1, x2, y2, COL_GOLD);
        }
        return;
    }
    if (wmoCode <= 1 && !isDay) {
        _g->fillCircle(cx, cy, 9, COL_GOLD);
        _g->fillCircle(cx + 4, cy - 3, 8, COL_PANEL);
        return;
    }
    // Cloud
    uint16_t cc = COL_SUB;
    _g->fillCircle(cx - 7, cy + 2, 6, cc);
    _g->fillCircle(cx, cy - 3, 8, cc);
    _g->fillCircle(cx + 8, cy + 2, 6, cc);
    _g->fillRoundRect(cx - 10, cy + 1, 21, 7, 3, cc);
    if (wmoCode >= 51) {
        for (int k = -6; k <= 6; k += 6) {
            _g->drawLine(cx + k, cy + 10, cx + k - 2, cy + 15, COL_BLUE);
            _g->drawLine(cx + k + 1, cy + 10, cx + k - 1, cy + 15, COL_BLUE);
        }
    }
}

bool DisplayUI::isNightHourActive() const {
    if (!_cfg.nightMode) return false;
    time_t now = time(nullptr);
    if (now <= 1700000000L) return false;
    struct tm ti;
    localtime_r(&now, &ti);
    int hm = ti.tm_hour * 60 + ti.tm_min;
    return (hm >= (22 * 60 + 30) || hm < (6 * 60 + 30));
}

void DisplayUI::drawClockPage() {
    bool night = isNightHourActive() && (_clockPage == 0);
    _g->fillScreen(night ? (uint16_t)0x0000 : COL_BG);
    if (_clockPage == 0) {
        drawClockMainPage();
    } else if (_clockPage == 1) {
        drawForecastPage();
    } else if (_clockPage == 2) {
        drawCalendarPage();
    } else if (_clockPage == 3) {
        drawPcMonitorPage(true);
    } else if (_clockPage == 4) {
        drawStopwatchPage();
    } else if (_clockPage == 5) {
        drawTimerPage();
    } else {
        drawAlarmPage();
    }
    drawPageDots(_clockPage);
    if (_clockTools.activeAlert != AlertKind::NONE) {
        drawAlarmOverlay();
    }
    present();
}

void DisplayUI::drawClockMainPage() {
    _lastClockMin = -1;
    _lastClockDay = -1;
    drawClockTimeOnly(true);

    bool night = isNightHourActive();
    uint16_t cardBg = night ? (uint16_t)0x0841 : COL_PANEL;
    uint16_t cardBd = night ? (uint16_t)0x2104 : COL_LINE;
    uint16_t txtFg  = night ? (uint16_t)0x8C51 : COL_WHITE;
    uint16_t txtSub = night ? (uint16_t)0x528A : COL_SUB;
    uint16_t txtDim = night ? (uint16_t)0x39E7 : COL_DIM;

    time_t now = time(nullptr);
    struct tm ti;
    int wx = 0, wy = 0;
    if (now > 1700000000L) {
        localtime_r(&now, &ti);
        wx = (ti.tm_min % 3) - 1;
        wy = ((ti.tm_min / 3) % 3) - 1;
    }

    // Weather card (y = 144..216, subtle +/-1px minute micro-orbit)
    _g->fillSmoothRoundRect(12 + wx, 144 + wy, TFT_WIDTH - 24, 72, 12, cardBg);
    _g->drawRoundRect(12 + wx, 144 + wy, TFT_WIDTH - 24, 72, 12, cardBd);

    if (_weather.valid) {
        drawWeatherIcon(42 + wx, 178 + wy, _weather.code, _weather.isDay);

        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%.0f°C", _weather.tempC);
        _g->setFont(fontLarge());
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(txtFg, cardBg);
        _g->drawString(tbuf, 70 + wx, 166 + wy);

        _g->setFont(fontSmall());
        _g->setTextColor(txtDim, cardBg);
        String cond = _weather.condition + " · " + String(_weather.humidity) + "%";
        _g->drawString(fitWidth(_g, cond, 130), 70 + wx, 194 + wy);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(txtSub, cardBg);
        _g->drawString(fitWidth(_g, _weather.city, 118), TFT_WIDTH - 22 + wx, 166 + wy);

        char rbuf[24];
        snprintf(rbuf, sizeof(rbuf), "%d° - %d°", _weather.lo, _weather.hi);
        _g->setTextColor(txtDim, cardBg);
        _g->drawString(rbuf, TFT_WIDTH - 22 + wx, 194 + wy);
    } else {
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(txtDim, cardBg);
        _g->drawString("Đang tải thời tiết...", TFT_WIDTH / 2 + wx, 180 + wy);
    }
}

void DisplayUI::drawClockTimeOnly(bool forceDate) {
    bool night = isNightHourActive();
    uint16_t bgCol   = night ? (uint16_t)0x0000 : COL_BG;
    uint16_t timeCol = night ? (uint16_t)0x7800 : COL_WHITE; // Soft dark crimson at night
    uint16_t dateCol = night ? (uint16_t)0x528A : COL_SUB;
    uint16_t pillBg  = night ? (uint16_t)0x1082 : COL_GOLD_BG;
    uint16_t pillFg  = night ? (uint16_t)0x630C : COL_GOLD;

    time_t now = time(nullptr);
    struct tm ti;
    bool validTime = (now > 1700000000L);
    if (validTime) localtime_r(&now, &ti);

    int curMin = validTime ? (ti.tm_hour * 60 + ti.tm_min) : -2;
    int curDay = validTime ? ti.tm_mday : -2;
    int shiftX = validTime ? (((ti.tm_min % 5) - 2) * 2) : 0;
    int shiftY = validTime ? ((((ti.tm_min / 5) % 3) - 1) * 2) : 0;
    bool minChanged = (forceDate || curMin != _lastClockMin);

    if (minChanged) {
        _lastClockMin = curMin;
        _g->fillRect(0, 10, TFT_WIDTH, 70, bgCol);
        char hm[8];
        if (validTime) snprintf(hm, sizeof(hm), "%02d:%02d", ti.tm_hour, ti.tm_min);
        else strcpy(hm, "--:--");

        _g->setFont(fontClock());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(timeCol, bgCol);
        _g->drawString(hm, TFT_WIDTH / 2 + shiftX, 46 + shiftY);
    }

    if (minChanged || curDay != _lastClockDay) {
        _lastClockDay = curDay;
        int dx = shiftX / 2;
        int dy = shiftY / 2;
        _g->fillRect(0, 82, TFT_WIDTH, 56, bgCol);
        if (validTime) {
            static const char* DOW_VN[7] = {
                "Chủ Nhật", "Thứ Hai", "Thứ Ba", "Thứ Tư", "Thứ Năm", "Thứ Sáu", "Thứ Bảy"
            };
            char dbuf[48];
            snprintf(dbuf, sizeof(dbuf), "%s, %02d/%02d/%04d",
                     DOW_VN[ti.tm_wday % 7], ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
            _g->setFont(fontSmall());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(dateCol, bgCol);
            _g->drawString(dbuf, TFT_WIDTH / 2 + dx, 92 + dy);

            // Vietnamese Lunar Calendar Gold Pill
            LunarCal::LunarDate ld = LunarCal::solar2lunar(ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
            String lstr = "Âm lịch " + String(ld.day) + "/" + String(ld.month);
            if (ld.leap) lstr += " nhuận";
            lstr += " " + LunarCal::yearName(ld.year);
            const char* hol = LunarCal::holidayOf(ti.tm_mday, ti.tm_mon + 1, ld);
            if (hol && hol[0]) {
                lstr += " · ";
                lstr += hol;
            }
            lstr = fitWidth(_g, lstr, TFT_WIDTH - 36);
            int pw = _g->textWidth(lstr) + 22;
            int px = (TFT_WIDTH - pw) / 2 + dx;
            _g->fillSmoothRoundRect(px, 108 + dy, pw, 22, 11, pillBg);
            _g->setTextColor(pillFg, pillBg);
            _g->drawString(lstr, TFT_WIDTH / 2 + dx, 119 + dy);
        }
    }
}

void DisplayUI::drawForecastPage() {
    String hdr = "Thời tiết " + _weather.city;
    drawHeader(hdr.c_str(), "5 ngày", false, false);

    if (!_weather.valid || _weather.days.empty()) {
        drawEmptyState("clock", "Chưa có dự báo", "Đang tải dữ liệu thời tiết...");
        return;
    }

    // Left current weather card
    _g->fillSmoothRoundRect(10, 38, 114, 178, 12, COL_SEL);
    _g->drawRoundRect(10, 38, 114, 178, 12, COL_LINE);
    drawWeatherIcon(67, 74, _weather.code, _weather.isDay);

    char tbuf[16];
    snprintf(tbuf, sizeof(tbuf), "%.0f°", _weather.tempC);
    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_SEL);
    _g->drawString(tbuf, 67, 116);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_SUB, COL_SEL);
    _g->drawString(fitWidth(_g, _weather.condition, 102), 67, 146);

    char rbuf[24];
    snprintf(rbuf, sizeof(rbuf), "Mưa %d%%", _weather.rain);
    _g->setTextColor(COL_BLUE, COL_SEL);
    _g->drawString(rbuf, 67, 172);

    snprintf(rbuf, sizeof(rbuf), "Ẩm %d%%", _weather.humidity);
    _g->setTextColor(COL_DIM, COL_SEL);
    _g->drawString(rbuf, 67, 194);

    // Right 5-day forecast rows
    int n = min(5, (int)_weather.days.size());
    for (int i = 0; i < n; ++i) {
        const ForecastDay& d = _weather.days[i];
        int y = 40 + i * 35;
        _g->fillSmoothRoundRect(132, y, TFT_WIDTH - 142, 30, 7, COL_PANEL);
        _g->drawRoundRect(132, y, TFT_WIDTH - 142, 30, 7, COL_LINE);

        _g->setFont(fontSmall());
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(COL_WHITE, COL_PANEL);
        _g->drawString(d.dow, 140, y + 15);

        uint16_t dotCol = (d.code <= 1) ? COL_GOLD : (d.code < 51) ? COL_SUB : COL_BLUE;
        _g->fillCircle(172, y + 15, 5, dotCol);

        // Rain probability bar
        int bx = 186, bw = 46;
        _g->fillRoundRect(bx, y + 13, bw, 4, 2, COL_LINE);
        if (d.rain > 0) {
            int fw = max(4, (bw * d.rain) / 100);
            _g->fillRoundRect(bx, y + 13, fw, 4, 2, COL_BLUE);
        }

        char hiBuf[12], loBuf[12];
        snprintf(hiBuf, sizeof(hiBuf), "%d°", d.hi);
        snprintf(loBuf, sizeof(loBuf), "%d°", d.lo);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(COL_SUB, COL_PANEL);
        _g->drawString(loBuf, TFT_WIDTH - 16, y + 15);
        _g->setTextColor(COL_WHITE, COL_PANEL);
        _g->drawString(hiBuf, TFT_WIDTH - 44, y + 15);
    }
}

static int daysInMonth(int y, int m) {
    static const int DM[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int d = DM[(m - 1) % 12];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) d = 29;
    return d;
}

void DisplayUI::drawCalendarPage() {
    time_t now = time(nullptr);
    struct tm ti;
    if (now > 1700000000L) {
        localtime_r(&now, &ti);
    } else {
        ti.tm_year = 126; ti.tm_mon = 0; ti.tm_mday = 1;
    }

    int totalMonths = (ti.tm_year + 1900) * 12 + ti.tm_mon + _calMonthOffset;
    int year = totalMonths / 12;
    int month = (totalMonths % 12) + 1;
    if (month <= 0) { month += 12; year -= 1; }

    char hdr[32];
    snprintf(hdr, sizeof(hdr), "Tháng %d/%d", month, year);
    drawHeader(hdr, nullptr, false, false);

    // Day-of-week header
    static const char* DOW_HDR[7] = {"T2", "T3", "T4", "T5", "T6", "T7", "CN"};
    int cw = (TFT_WIDTH - 12) / 7;
    for (int i = 0; i < 7; ++i) {
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor((i == 6) ? COL_RED : COL_DIM, COL_BG);
        _g->drawString(DOW_HDR[i], 6 + i * cw + cw / 2, 42);
    }

    // Weekday of 1st day (0=Mon..6=Sun)
    int jd1 = LunarCal::jdFromDate(1, month, year);
    int firstCol = jd1 % 7; // JD 0 is Mon
    int count = daysInMonth(year, month);

    int cellH = 27;
    for (int d = 1; d <= count; ++d) {
        int idx = firstCol + (d - 1);
        int row = idx / 7;
        int col = idx % 7;
        if (row >= 6) break;

        int x = 6 + col * cw;
        int y = 54 + row * cellH;
        bool isToday = (_calMonthOffset == 0 && d == ti.tm_mday);

        LunarCal::LunarDate ld = LunarCal::solar2lunar(d, month, year);
        const char* hol = LunarCal::holidayOf(d, month, ld);
        bool isSpecial = (hol && hol[0] && ld.day != 1 && ld.day != 15);

        uint16_t cellBg = isToday ? COL_ACC : COL_BG;
        if (isToday) {
            _g->fillSmoothRoundRect(x + 2, y, cw - 4, cellH - 2, 6, COL_ACC);
        }

        char db[4];
        snprintf(db, sizeof(db), "%d", d);
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        uint16_t dCol = isToday ? COL_BG : (col == 6 || isSpecial) ? COL_RED : COL_WHITE;
        _g->setTextColor(dCol, cellBg);
        _g->drawString(db, x + cw / 2, y + 8);

        char lb[8];
        if (ld.day == 1) snprintf(lb, sizeof(lb), "%d/%d", ld.day, ld.month);
        else snprintf(lb, sizeof(lb), "%d", ld.day);
        _g->setFont(&fonts::Font0);
        uint16_t lCol = isToday ? COL_BG : (ld.day == 1 || ld.day == 15) ? COL_GOLD : COL_DIM;
        _g->setTextColor(lCol, cellBg);
        _g->drawString(lb, x + cw / 2, y + 20);
    }
}

// ============================================================================
// PC SYSTEM MONITOR PAGE (Page 4 inside Clock: CPU / RAM / Disk Rings + Net + Sparkline)
// ============================================================================
static String fmtNetRate(uint32_t bps) {
    char buf[20];
    if (bps >= 1048576UL) {
        snprintf(buf, sizeof(buf), "%.1f MB/s", (float)bps / 1048576.0f);
    } else {
        snprintf(buf, sizeof(buf), "%lu KB/s", (unsigned long)(bps / 1024UL));
    }
    return String(buf);
}

void DisplayUI::drawPcRing(int cx, int cy, int r, float pct, const char* label, const char* sub) {
    float p = pct;
    if (p < 0.0f) p = 0.0f;
    if (p > 100.0f) p = 100.0f;

    uint16_t col = (p >= 85.0f) ? COL_RED : (p >= 60.0f) ? COL_GOLD : COL_GREEN;

    // Clear ring area cleanly
    _g->fillRect(cx - r - 6, cy - r - 4, (r + 6) * 2, r * 2 + 44, COL_BG);

    // Background full ring
    _g->fillArc(cx, cy, r, r - 5, 0, 360, COL_LINE);

    // Active arc starting from 12 o'clock (270 deg)
    float sweep = (p * 360.0f) / 100.0f;
    if (sweep < 3.0f) sweep = 3.0f;
    float endAng = 270.0f + sweep;
    if (endAng <= 360.0f) {
        _g->fillArc(cx, cy, r, r - 5, 270.0f, endAng, col);
    } else {
        _g->fillArc(cx, cy, r, r - 5, 270.0f, 360.0f, col);
        _g->fillArc(cx, cy, r, r - 5, 0.0f, endAng - 360.0f, col);
    }

    char pbuf[10];
    snprintf(pbuf, sizeof(pbuf), "%.0f%%", p);
    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    _g->drawString(pbuf, cx, cy);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_SUB, COL_BG);
    _g->drawString(label, cx, cy + r + 11);

    if (sub && sub[0]) {
        _g->setFont(&fonts::Font0);
        _g->setTextColor(COL_DIM, COL_BG);
        _g->drawString(sub, cx, cy + r + 25);
    }
}

void DisplayUI::drawPcMonitorPage(bool fullClear) {
    if (fullClear) {
        drawHeader("Máy tính", _pcStats.valid ? _pcStats.host.c_str() : nullptr, false, false);
    }

    if (!_pcStats.valid) {
        if (fullClear) {
            drawEmptyState("gear", "Đang đo máy tính...", "Chờ dữ liệu từ server");
        }
        return;
    }

    if (!fullClear) {
        drawHeader("Máy tính", _pcStats.host.c_str(), false, false);
        _g->fillRect(0, 29, TFT_WIDTH, TFT_HEIGHT - 29, COL_BG);
    }

    // Subtle 4-phase (+/-1px) anti-retention pixel orbit every ~9s so ring arcs never hold static stress
    static const int8_t ORB_X[4] = {0, 1, 0, -1};
    static const int8_t ORB_Y[4] = {0, 0, 1, -1};
    int ox = ORB_X[(_pcOrbitStep / 6) & 3];
    int oy = ORB_Y[(_pcOrbitStep / 6) & 3];

    // 3 Circular Arc Gauges (CPU, RAM, Ổ đĩa) — smooth animated values
    char ramSub[24];
    snprintf(ramSub, sizeof(ramSub), "%.1f/%.0f GB", _pcStats.ramUsedGb, _pcStats.ramTotalGb);
    drawPcRing(56 + ox,  78 + oy, 28, _pcDispCpu,  "CPU",   "");
    drawPcRing(160 + ox, 78 + oy, 28, _pcDispRam,  "RAM",   ramSub);
    drawPcRing(264 + ox, 78 + oy, 28, _pcDispDisk, "Ổ đĩa", "C:");

    // Bottom Network Speed + Live CPU Sparkline Card (y = 144..220)
    const int cx0 = 12 + ox, cy0 = 144 + oy, cw = TFT_WIDTH - 24, ch = 76;
    _g->fillSmoothRoundRect(cx0, cy0, cw, ch, 10, COL_PANEL);
    _g->drawRoundRect(cx0, cy0, cw, ch, 10, COL_LINE);

    // Download (Green down arrow)
    _g->fillTriangle(22 + ox, cy0 + 10, 30 + ox, cy0 + 10, 26 + ox, cy0 + 17, COL_GREEN);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(COL_GREEN, COL_PANEL);
    _g->drawString(fmtNetRate(_pcStats.downBps), 36 + ox, cy0 + 14);

    // Upload (Gold up arrow)
    String upStr = fmtNetRate(_pcStats.upBps);
    int ux = TFT_WIDTH - 22 + ox - _g->textWidth(upStr);
    _g->fillTriangle(ux - 14, cy0 + 17, ux - 6, cy0 + 17, ux - 10, cy0 + 10, COL_GOLD);
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(COL_GOLD, COL_PANEL);
    _g->drawString(upStr, TFT_WIDTH - 22 + ox, cy0 + 14);

    // Subtle divider & 48-sample CPU History Sparkline
    _g->drawFastHLine(cx0 + 10, cy0 + 26, cw - 20, COL_LINE);
    if (_pcHistCount > 1) {
        int gx0 = cx0 + 12;
        int gw = cw - 24;
        int gyBot = cy0 + ch - 8;
        int gh = 34;
        float step = (float)gw / (float)(PC_HIST_N - 1);
        for (int i = 1; i < _pcHistCount; ++i) {
            int idx0 = (PC_HIST_N - _pcHistCount) + (i - 1);
            int idx1 = (PC_HIST_N - _pcHistCount) + i;
            int x0 = gx0 + (int)(idx0 * step);
            int x1 = gx0 + (int)(idx1 * step);
            int y0 = gyBot - (_pcCpuHist[i - 1] * gh) / 100;
            int y1 = gyBot - (_pcCpuHist[i] * gh) / 100;
            _g->drawLine(x0, y0, x1, y1, COL_ACC);
            _g->drawLine(x0, y0 + 1, x1, y1 + 1, COL_ACC);
        }
    }
}

// ============================================================================
// STOPWATCH (999h), COUNTDOWN TIMER (999h) & DAILY ALARM PAGES
// ============================================================================
void DisplayUI::drawStopwatchDigitsOnly() {
    uint64_t elMs = _clockTools.swElapsedMs(monotonicMs64());
    char hms[16], tenth[8];
    ClockTools::formatHms(elMs, hms, sizeof(hms), tenth, sizeof(tenth));

    _g->fillRect(14, 58, 292, 60, COL_PANEL);
    _g->setFont(fontClock());
    int wH = _g->textWidth(hms);
    _g->setFont(fontLarge());
    int wT = _g->textWidth(tenth);
    int totalW = wH + 2 + wT;
    int sx = (TFT_WIDTH - totalW) / 2;

    uint16_t dCol = _clockTools.swCapped ? COL_GOLD : (_clockTools.swRunning ? COL_WHITE : (elMs > 0 ? COL_SUB : COL_WHITE));
    _g->setFont(fontClock());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(dCol, COL_PANEL);
    _g->drawString(hms, sx, 90);

    _g->setFont(fontLarge());
    _g->setTextColor(_clockTools.swRunning ? COL_GREEN : COL_ACC, COL_PANEL);
    _g->drawString(tenth, sx + wH + 2, 98);
}

void DisplayUI::drawStopwatchPage() {
    uint64_t elMs = _clockTools.swElapsedMs(monotonicMs64());
    const char* hdrState = _clockTools.swRunning ? "Đang chạy"
                         : (_clockTools.swCapped ? "Đạt 999h"
                         : (elMs > 0 ? "Tạm dừng" : "999h"));
    drawHeader("Bấm giờ", hdrState, false, false);

    uint16_t bd = _clockTools.swRunning ? COL_GREEN : (elMs > 0 ? COL_GOLD : COL_LINE);
    _g->fillSmoothRoundRect(10, 34, 300, 94, 12, COL_PANEL);
    _g->drawRoundRect(10, 34, 300, 94, 12, bd);

    const char* subTxt = _clockTools.swRunning ? "ĐANG ĐẾM · TỐI ĐA 999H"
                       : (_clockTools.swCapped ? "ĐÃ ĐẠT TỐI ĐA 999 GIỜ"
                       : (elMs > 0 ? "TẠM DỪNG" : "SẴN SÀNG · TỐI ĐA 999 GIỜ"));
    uint16_t subCol = _clockTools.swRunning ? COL_GREEN : (elMs > 0 ? COL_GOLD : COL_DIM);
    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(subCol, COL_PANEL);
    _g->drawString(subTxt, 160, 46);

    drawStopwatchDigitsOnly();

    // Laps box (y=134..200)
    _g->fillSmoothRoundRect(10, 134, 300, 66, 10, COL_PANEL);
    _g->drawRoundRect(10, 134, 300, 66, 10, COL_LINE);
    if (_clockTools.swLapCount > 0) {
        int show = min<int>(3, (int)_clockTools.swLapCount);
        for (int i = 0; i < show; ++i) {
            const auto& lap = _clockTools.swLaps[i];
            int y = 146 + i * 20;
            char nbuf[12], totH[16], totT[8], spH[16], spT[8];
            snprintf(nbuf, sizeof(nbuf), "#%u", (unsigned)lap.num);
            ClockTools::formatHms(lap.totalMs, totH, sizeof(totH), totT, sizeof(totT));
            ClockTools::formatHms(lap.splitMs, spH, sizeof(spH), spT, sizeof(spT));

            _g->setFont(fontSmall());
            _g->setTextDatum(ML_DATUM);
            _g->setTextColor((i == 0) ? COL_ACC : COL_SUB, COL_PANEL);
            _g->drawString(nbuf, 20, y);

            String totStr = String(totH) + String(totT);
            _g->setTextColor((i == 0) ? COL_WHITE : COL_SUB, COL_PANEL);
            _g->drawString(totStr, 62, y);

            String spStr = "+" + String(spH) + String(spT);
            _g->setTextDatum(MR_DATUM);
            _g->setTextColor((i == 0) ? COL_GREEN : COL_DIM, COL_PANEL);
            _g->drawString(spStr, 298, y);
        }
    } else {
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(COL_DIM, COL_PANEL);
        _g->drawString("Chưa có mốc vòng", 160, 156);
        _g->setTextColor(COL_SUB, COL_PANEL);
        _g->drawString("Bấm Lên khi đang chạy để ghi vòng", 160, 178);
    }

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_DIM, COL_BG);
    _g->drawString("OK: Chạy/Dừng · Lên: Vòng · Xuống: Đặt lại", 160, 211);
}

void DisplayUI::drawTimerDigitsOnly() {
    if (!_clockTools.tmRunning && !_clockTools.tmPaused) return;
    uint64_t remMs = _clockTools.tmCurrentRemainMs(monotonicMs64());
    uint64_t dispMs = (_clockTools.tmRunning && remMs > 0ULL) ? (remMs + 999ULL) : remMs;
    char hms[16];
    ClockTools::formatHms(dispMs, hms, sizeof(hms));

    _g->fillRect(16, 58, 288, 78, COL_PANEL);
    bool urgent = _clockTools.tmRunning && remMs <= 10000ULL;
    uint16_t fg = urgent ? COL_RED : (_clockTools.tmPaused ? COL_GOLD : COL_WHITE);
    _g->setFont(fontClock());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(fg, COL_PANEL);
    _g->drawString(hms, 160, 88);

    // Slim countdown progress bar
    float frac = 1.0f;
    if (_clockTools.tmTotalMs > 0ULL && (_clockTools.tmRunning || _clockTools.tmPaused)) {
        frac = (float)remMs / (float)_clockTools.tmTotalMs;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
    }
    const int bx = 24, by = 124, bw = 272, bh = 7;
    _g->fillSmoothRoundRect(bx, by, bw, bh, 3, COL_WELL);
    int fw = (int)roundf((float)bw * frac);
    if (fw >= 6) {
        uint16_t barCol = urgent ? COL_RED : (_clockTools.tmPaused ? COL_GOLD : COL_ACC);
        _g->fillSmoothRoundRect(bx, by, fw, bh, 3, barCol);
    }
}

void DisplayUI::drawTimerPage() {
    const char* hdrState = _clockTools.tmAdjusting ? "Đang chỉnh"
                         : (_clockTools.tmRunning ? "Đếm ngược"
                         : (_clockTools.tmPaused ? "Tạm dừng" : "Sẵn sàng"));
    drawHeader("Hẹn giờ", hdrState, false, false);

    const bool isActive = _clockTools.tmRunning || _clockTools.tmPaused;
    uint16_t bd = _clockTools.tmAdjusting ? COL_GOLD
                : (_clockTools.tmRunning ? COL_ACC : (_clockTools.tmPaused ? COL_GOLD : COL_LINE));
    _g->fillSmoothRoundRect(10, 34, 300, 110, 12, COL_PANEL);
    _g->drawRoundRect(10, 34, 300, 110, 12, bd);

    if (!isActive) {
        static const int COL_X[3] = {20, 136, 224};
        static const int COL_W[3] = {102, 74, 74};
        static const char* COL_LBL[3] = {"Giờ", "Phút", "Giây"};
        char buf[3][8];
        snprintf(buf[0], sizeof(buf[0]), "%03u", (unsigned)_clockTools.tmSetH);
        snprintf(buf[1], sizeof(buf[1]), "%02u", (unsigned)_clockTools.tmSetM);
        snprintf(buf[2], sizeof(buf[2]), "%02u", (unsigned)_clockTools.tmSetS);

        for (int f = 0; f < 3; ++f) {
            bool focused = (_clockTools.tmFocus == (uint8_t)f);
            bool editing = focused && _clockTools.tmAdjusting;
            int bx = COL_X[f], bw = COL_W[f], by = 48, bh = 60;
            uint16_t boxBg = editing ? blend565(COL_SEL, COL_GOLD, 38)
                           : (focused ? COL_SEL : COL_WELL);
            _g->fillSmoothRoundRect(bx, by, bw, bh, 8, boxBg);
            if (editing) {
                _g->drawRoundRect(bx, by, bw, bh, 8, COL_GOLD);
                _g->drawRoundRect(bx + 1, by + 1, bw - 2, bh - 2, 7, COL_GOLD);
                int cx = bx + bw / 2;
                _g->fillTriangle(cx, by - 9, cx - 5, by - 3, cx + 5, by - 3, COL_GOLD);
                _g->fillTriangle(cx, by + bh + 9, cx - 5, by + bh + 3, cx + 5, by + bh + 3, COL_GOLD);
            } else if (focused) {
                _g->drawRoundRect(bx, by, bw, bh, 8, COL_ACC);
                _g->drawRoundRect(bx + 1, by + 1, bw - 2, bh - 2, 7, COL_ACC);
            } else {
                _g->drawRoundRect(bx, by, bw, bh, 8, COL_LINE);
            }
            _g->setFont(fontClock());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(editing ? COL_GOLD : (focused ? COL_WHITE : COL_SUB), boxBg);
            _g->drawString(buf[f], bx + bw / 2, by + bh / 2);

            _g->setFont(fontSmall());
            _g->setTextColor(editing ? COL_GOLD : (focused ? COL_ACC : COL_DIM), COL_PANEL);
            _g->drawString(COL_LBL[f], bx + bw / 2, 128);
        }
        _g->setFont(fontLarge());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(COL_SUB, COL_PANEL);
        _g->drawString(":", 129, 78);
        _g->drawString(":", 217, 78);
    } else {
        String statusStr;
        uint16_t sCol = COL_DIM;
        if (_clockTools.tmRunning) {
            statusStr = "ĐANG ĐẾM NGƯỢC · TỐI ĐA 999H";
            sCol = COL_ACC;
        } else {
            statusStr = "TẠM DỪNG";
            sCol = COL_GOLD;
        }
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(sCol, COL_PANEL);
        _g->drawString(statusStr, 160, 47);

        drawTimerDigitsOnly();
    }

    // Bottom Action / Status card (y=150..198)
    _g->fillSmoothRoundRect(10, 150, 300, 48, 10, COL_PANEL);
    _g->drawRoundRect(10, 150, 300, 48, 10, COL_LINE);
    if (isActive) {
        char totBuf[16];
        ClockTools::formatHms(_clockTools.tmTotalMs, totBuf, sizeof(totBuf));
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(COL_SUB, COL_PANEL);
        String msg = String("Tổng đặt: ") + String(totBuf) + (_clockTools.tmPaused ? " · Tạm dừng" : " · Đang chạy");
        _g->drawString(msg, 160, 174);
    } else {
        bool startSel = (!_clockTools.tmAdjusting && _clockTools.tmFocus == 3);
        uint16_t startBg = startSel ? COL_GREEN : blend565(COL_PANEL, COL_GREEN, 42);
        uint16_t startFg = startSel ? COL_BG : COL_GREEN;
        _g->fillSmoothRoundRect(20, 159, 156, 30, 8, startBg);
        if (startSel) {
            _g->drawRoundRect(20, 159, 156, 30, 8, COL_WHITE);
            _g->drawRoundRect(21, 160, 154, 28, 7, COL_WHITE);
        } else {
            _g->drawRoundRect(20, 159, 156, 30, 8, COL_LINE);
        }
        _g->fillTriangle(62, 169, 62, 179, 71, 174, startFg);
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(startFg, startBg);
        _g->drawString("Bắt đầu", 104, 174);

        bool preSel = (!_clockTools.tmAdjusting && _clockTools.tmFocus == 4);
        uint16_t preBg = preSel ? COL_SEL : COL_WELL;
        _g->fillSmoothRoundRect(184, 159, 116, 30, 8, preBg);
        if (preSel) {
            _g->drawRoundRect(184, 159, 116, 30, 8, COL_ACC);
            _g->drawRoundRect(185, 160, 114, 28, 7, COL_ACC);
        } else {
            _g->drawRoundRect(184, 159, 116, 30, 8, COL_LINE);
        }
        String preLbl = (_clockTools.tmPresetIdx >= 0)
            ? (String("Mốc: ") + ClockTools::presetLabelAt(_clockTools.tmPresetIdx))
            : String("Mốc nhanh");
        _g->setFont(fontSmall());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(preSel ? COL_WHITE : COL_SUB, preBg);
        _g->drawString(preLbl, 242, 174);
    }

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_DIM, COL_BG);
    const char* hint;
    if (_clockTools.tmAdjusting) {
        hint = "Lên/Xuống: Đổi giá trị · OK: Xác nhận";
    } else if (isActive) {
        hint = "OK: Tạm dừng/Tiếp · Xuống: Đặt lại";
    } else if (_clockTools.tmFocus <= 2) {
        hint = "Trái/Phải: Chọn · OK: Chỉnh · Xuống: Chạy";
    } else if (_clockTools.tmFocus == 3) {
        hint = "OK: Bắt đầu · Lên: Chọn giờ";
    } else {
        hint = "OK: Đổi mốc nhanh · Lên: Chọn giờ";
    }
    _g->drawString(hint, 160, 211);
}

void DisplayUI::drawAlarmPage() {
    const char* hdrState = _clockTools.almAdjusting ? "Đang chỉnh"
                         : (_clockTools.almEnabled ? "Đang bật" : "Đang tắt");
    drawHeader("Báo thức", hdrState, false, false);

    uint16_t bd = _clockTools.almAdjusting ? COL_GOLD
                : (_clockTools.almEnabled ? COL_GREEN : COL_LINE);
    _g->fillSmoothRoundRect(10, 34, 300, 110, 12, COL_PANEL);
    _g->drawRoundRect(10, 34, 300, 110, 12, bd);

    char hb[8], mb[8];
    snprintf(hb, sizeof(hb), "%02u", (unsigned)_clockTools.almHour);
    snprintf(mb, sizeof(mb), "%02u", (unsigned)_clockTools.almMin);
    static const char* ALM_LBL[2] = {"Giờ", "Phút"};

    for (int f = 0; f < 2; ++f) {
        bool focused = (_clockTools.almFocus == (uint8_t)f);
        bool editing = focused && _clockTools.almAdjusting;
        int bx = (f == 0) ? 66 : 176;
        int by = 48, boxW = 78, boxH = 60;
        uint16_t boxBg = editing ? blend565(COL_SEL, COL_GOLD, 38)
                       : (focused ? COL_SEL : COL_WELL);
        _g->fillSmoothRoundRect(bx, by, boxW, boxH, 8, boxBg);
        if (editing) {
            _g->drawRoundRect(bx, by, boxW, boxH, 8, COL_GOLD);
            _g->drawRoundRect(bx + 1, by + 1, boxW - 2, boxH - 2, 7, COL_GOLD);
            int cx = bx + boxW / 2;
            _g->fillTriangle(cx, by - 9, cx - 5, by - 3, cx + 5, by - 3, COL_GOLD);
            _g->fillTriangle(cx, by + boxH + 9, cx - 5, by + boxH + 3, cx + 5, by + boxH + 3, COL_GOLD);
        } else if (focused) {
            _g->drawRoundRect(bx, by, boxW, boxH, 8, COL_ACC);
            _g->drawRoundRect(bx + 1, by + 1, boxW - 2, boxH - 2, 7, COL_ACC);
        } else {
            _g->drawRoundRect(bx, by, boxW, boxH, 8, COL_LINE);
        }
        uint16_t fg = editing ? COL_GOLD
                    : (focused ? COL_WHITE : (_clockTools.almEnabled ? COL_WHITE : COL_SUB));
        _g->setFont(fontClock());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(fg, boxBg);
        _g->drawString((f == 0) ? hb : mb, bx + boxW / 2, by + boxH / 2);

        _g->setFont(fontSmall());
        _g->setTextColor(editing ? COL_GOLD : (focused ? COL_ACC : COL_DIM), COL_PANEL);
        _g->drawString(ALM_LBL[f], bx + boxW / 2, 128);
    }
    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_SUB, COL_PANEL);
    _g->drawString(":", 160, 78);

    // Bottom Toggle & Status card (y=150..198)
    _g->fillSmoothRoundRect(10, 150, 300, 48, 10, COL_PANEL);
    _g->drawRoundRect(10, 150, 300, 48, 10, COL_LINE);

    bool togSel = (!_clockTools.almAdjusting && _clockTools.almFocus == 2);
    uint16_t togBg = _clockTools.almEnabled
        ? (togSel ? COL_GREEN : blend565(COL_PANEL, COL_GREEN, 50))
        : (togSel ? COL_SEL : COL_WELL);
    _g->fillSmoothRoundRect(20, 159, 116, 30, 8, togBg);
    if (togSel) {
        uint16_t togBd = _clockTools.almEnabled ? COL_WHITE : COL_ACC;
        _g->drawRoundRect(20, 159, 116, 30, 8, togBd);
        _g->drawRoundRect(21, 160, 114, 28, 7, togBd);
    } else {
        _g->drawRoundRect(20, 159, 116, 30, 8, COL_LINE);
    }
    uint16_t togFg = (_clockTools.almEnabled && togSel) ? COL_BG
                   : (_clockTools.almEnabled ? COL_GREEN : (togSel ? COL_WHITE : COL_SUB));
    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(togFg, togBg);
    _g->drawString(_clockTools.almEnabled ? "Đang bật" : "Đang tắt", 78, 174);

    time_t nowSec = time(nullptr);
    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    if (nowSec > 1700000000L) {
        struct tm ti;
        localtime_r(&nowSec, &ti);
        _lastAlarmWallMin = ti.tm_hour * 60 + ti.tm_min;
        if (_clockTools.almEnabled) {
            int curHm = ti.tm_hour * 60 + ti.tm_min;
            int tgtHm = (int)_clockTools.almHour * 60 + (int)_clockTools.almMin;
            int diffM = tgtHm - curHm;
            if (diffM <= 0) diffM += 24 * 60;
            char rem[32];
            snprintf(rem, sizeof(rem), "Còn %d giờ %d phút", diffM / 60, diffM % 60);
            _g->setTextColor(COL_GREEN, COL_PANEL);
            _g->drawString(rem, 222, 174);
        } else {
            char cur[28];
            snprintf(cur, sizeof(cur), "Hiện tại: %02d:%02d", ti.tm_hour, ti.tm_min);
            _g->setTextColor(COL_SUB, COL_PANEL);
            _g->drawString(cur, 222, 174);
        }
    } else {
        _lastAlarmWallMin = -1;
        _g->setTextColor(COL_GOLD, COL_PANEL);
        _g->drawString("Chờ đồng bộ NTP", 222, 174);
    }

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_DIM, COL_BG);
    const char* hint;
    if (_clockTools.almAdjusting) {
        hint = "Lên/Xuống: Đổi giá trị · OK: Xác nhận";
    } else if (_clockTools.almFocus <= 1) {
        hint = "Trái/Phải: Chọn · OK: Chỉnh · Xuống: Bật/Tắt";
    } else {
        hint = "OK: Bật/Tắt báo thức · Lên: Chọn giờ";
    }
    _g->drawString(hint, 160, 211);
}

void DisplayUI::drawAlarmOverlay() {
    if (_clockTools.activeAlert == AlertKind::NONE) return;
    int mw = 252, mh = 132;
    int mx = (TFT_WIDTH - mw) / 2;
    int my = (TFT_HEIGHT - mh) / 2;
    uint16_t bd = _alarmBlinkOn ? COL_GOLD : COL_ACC;

    _g->fillSmoothRoundRect(mx, my, mw, mh, 14, COL_PANEL);
    _g->drawRoundRect(mx, my, mw, mh, 14, bd);
    _g->drawRoundRect(mx + 1, my + 1, mw - 2, mh - 2, 13, bd);

    // Vector Bell icon
    int cx = TFT_WIDTH / 2, cy = my + 24;
    _g->fillCircle(cx, cy - 10, 2, bd);
    _g->fillCircle(cx, cy, 8, bd);
    _g->fillRect(cx - 8, cy, 17, 7, bd);
    _g->fillRoundRect(cx - 11, cy + 5, 23, 4, 2, bd);
    _g->fillCircle(cx, cy + 11, 3, COL_WHITE);

    const char* heading = (_clockTools.activeAlert == AlertKind::TIMER_DONE)
                        ? "HẾT GIỜ HẸN!" : "BÁO THỨC!";
    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_PANEL);
    _g->drawString(heading, cx, my + 56);

    _g->setTextColor(COL_GOLD, COL_PANEL);
    _g->drawString(_clockTools.alertDetail, cx, my + 82);

    _g->setFont(fontSmall());
    _g->setTextColor(COL_SUB, COL_PANEL);
    _g->drawString("Bấm bất kỳ nút nào để tắt", cx, my + 110);
}

// ============================================================================
// PSRAM THUMBNAIL & MUSIC ALBUM ART DECODER
// ============================================================================
static uint16_t* s_thumbDecodeDst = nullptr;
static int       s_thumbDecodeW = 0;
static int       s_thumbDecodeH = 0;

static int thumbJpegCallback(JPEGDRAW* pDraw) {
    if (!s_thumbDecodeDst) return 0;
    int x0 = pDraw->x;
    int y0 = pDraw->y;
    int w = pDraw->iWidth;
    int h = pDraw->iHeight;
    if (x0 >= s_thumbDecodeW || y0 >= s_thumbDecodeH) return 1;
    if (x0 + w > s_thumbDecodeW) w = s_thumbDecodeW - x0;
    if (y0 + h > s_thumbDecodeH) h = s_thumbDecodeH - y0;
    if (w <= 0 || h <= 0) return 1;
    for (int row = 0; row < h; ++row) {
        memcpy(s_thumbDecodeDst + (y0 + row) * s_thumbDecodeW + x0,
               pDraw->pPixels + row * pDraw->iWidth,
               (size_t)w * sizeof(uint16_t));
    }
    return 1;
}

bool DisplayUI::decodeJpegToBuf(const uint8_t* data, uint32_t len, uint16_t* dst, int dstW, int dstH) {
    if (!data || len < 4 || !dst) return false;
    static JPEGDEC s_thumbJpeg;
    s_thumbDecodeDst = dst;
    s_thumbDecodeW = dstW;
    s_thumbDecodeH = dstH;
    memset(dst, 0, (size_t)dstW * dstH * sizeof(uint16_t));
    bool ok = false;
    if (s_thumbJpeg.openRAM((uint8_t*)data, (int)len, thumbJpegCallback)) {
        s_thumbJpeg.setPixelType(RGB565_BIG_ENDIAN);
        ok = (s_thumbJpeg.decode(0, 0, 0) != 0);
        s_thumbJpeg.close();
    }
    s_thumbDecodeDst = nullptr;
    return ok;
}

const uint16_t* DisplayUI::findThumb(const String& id) const {
    if (id.length() == 0) return nullptr;
    for (int i = 0; i < THUMB_CACHE_MAX; ++i) {
        if (_thumbCache[i].valid && id.equals(_thumbCache[i].id)) {
            return _thumbCache[i].px;
        }
    }
    return nullptr;
}

void DisplayUI::onThumbReceived(uint8_t kind, const char* id, const uint8_t* jpegData, uint32_t jpegLen) {
    if (!id || !id[0] || !jpegData || jpegLen < 4) return;

    if (kind == 1) {
        // Music Mode 66x66 square cover art
        if (_artPx && decodeJpegToBuf(jpegData, jpegLen, _artPx, ART_W, ART_H)) {
            strlcpy(_artId, id, sizeof(_artId));
            _artValid = true;
            if (_screen == Screen::PLAYER && _player && _player->isAudioOnly()) {
                const StreamMeta& meta = _player->getMeta();
                if (strcmp(meta.id, _artId) == 0) {
                    drawMusicArtBox();
                    presentRect(11, 37, ART_W + 2, ART_H + 2);
                }
            }
        }
        return;
    }

    // List thumbnail 64x36
    int slotIdx = -1;
    for (int i = 0; i < THUMB_CACHE_MAX; ++i) {
        if (_thumbCache[i].valid && strcmp(_thumbCache[i].id, id) == 0) {
            slotIdx = i;
            break;
        }
    }
    if (slotIdx < 0) {
        slotIdx = _thumbNextSlot;
        _thumbNextSlot = (_thumbNextSlot + 1) % THUMB_CACHE_MAX;
    }
    if (!_thumbCache[slotIdx].px) return;
    if (!decodeJpegToBuf(jpegData, jpegLen, _thumbCache[slotIdx].px, THUMB_W, THUMB_H)) return;
    strlcpy(_thumbCache[slotIdx].id, id, sizeof(_thumbCache[slotIdx].id));
    _thumbCache[slotIdx].valid = true;

    // Immediately repaint matching visible row if we are on a video list screen
    // (If currently animating, skip — the next 16ms frame will draw the new thumb cleanly!)
    if (!_listAnimating && !_slideAnimating &&
        (_screen == Screen::SEARCH_RESULTS || _screen == Screen::RECOMMEND ||
         _screen == Screen::HISTORY || _screen == Screen::FAVORITES)) {
        for (int i = _listScroll; i < _listScroll + 5 && i < (int)_listItems.size(); ++i) {
            if (_listItems[i].id.equals(id)) {
                drawListRow(i, i == _listSel);
                if (_toastText.length() > 0 && !timeReached32(millis(), _toastExpireMs)) {
                    drawToastOverlay();
                }
                int slot = i - _listScroll;
                presentRect(0, 34 + slot * 40, TFT_WIDTH - 6, 40);
                break;
            }
        }
    }
}

// ============================================================================
// MUSIC MODE + 32-BAR REAL-TIME FFT VISUALIZER
// ============================================================================
void DisplayUI::drawMusicArtBox() {
    const StreamMeta meta = _player->getMetaCopy();
    if (!meta.isLive && _artValid && _artPx && meta.id[0] != '\0' && strcmp(meta.id, _artId) == 0) {
        _g->pushImage(12, 38, ART_W, ART_H, (const lgfx::swap565_t*)_artPx);
        _g->drawRoundRect(11, 37, ART_W + 2, ART_H + 2, 4, COL_LINE);
    } else {
        _g->fillSmoothRoundRect(12, 38, ART_W, ART_H, 12, COL_PANEL);
        _g->drawRoundRect(12, 38, ART_W, ART_H, 12, meta.isAirPlay ? COL_ACC : COL_LINE);
        _g->fillCircle(45, 71, 22, COL_WELL_ACC);
        if (meta.isAirPlay) {
            // Crisp AirPlay wireless glyph (arcs + pointer triangle)
            _g->drawCircle(45, 65, 13, COL_ACC);
            _g->drawCircle(45, 65, 8, COL_ACC);
            _g->fillRect(31, 70, 29, 14, COL_WELL_ACC);
            _g->fillTriangle(45, 64, 37, 79, 53, 79, COL_WHITE);
        } else {
            drawGridIcon(meta.isLive ? "radio" : "note", 45, 71, COL_ACC);
        }
    }
}

void DisplayUI::drawMusicPlayerStatic() {
    const StreamMeta meta = _player->getMetaCopy();
    _g->fillScreen(COL_BG);

    const char* hdrTitle = meta.isAirPlay ? "AirPlay · Airplay-S3"
                                          : (meta.isLive ? "Radio Trực Tiếp" : "Chế Độ Nghe Nhạc");
    drawHeader(hdrTitle, nullptr, false, true);

    // Album cover art (or Radio/Note/AirPlay badge until art arrives)
    drawMusicArtBox();

    // Track title & channel (supports Vietnamese + Chinese)
    int tx = 88;
    int maxW = TFT_WIDTH - tx - 12;
    drawMixedText(_g, String(meta.title), tx, 50, COL_WHITE, COL_BG, maxW, true);

    String ch = (meta.channel[0] != '\0') ? String(meta.channel)
                                          : (meta.isAirPlay ? "iPhone · Airplay-S3"
                                                            : (meta.isLive ? "VOV Live" : "YouTube Music"));
    drawMixedText(_g, ch, tx, 72, meta.isAirPlay ? COL_ACC : COL_DIM, COL_BG, maxW, false);

    // Spectrum container frame
    _g->fillSmoothRoundRect(8, 112, 304, 66, 10, COL_PANEL);
    _g->drawRoundRect(8, 112, 304, 66, 10, COL_LINE);

    _musicStaticDrawn = true;
    _lastMusicSec = 0xFFFFFFFFUL;
    _lastMusicVol = 255;
    _musicDispVol = (float)_player->getVolume();
    _musicVolWasActive = false;
    _lastMusicPaused = !_player->isPaused();
    drawMusicProgressAndVol(true, false);
    present();
}

void DisplayUI::refreshMusicPlayerMeta() {
    if (_screen != Screen::PLAYER || !_player || !_player->isPlaying() || !_player->isAudioOnly()) return;
    if (!_musicStaticDrawn) {
        drawMusicPlayerStatic();
        return;
    }
    const StreamMeta meta = _player->getMetaCopy();
    int tx = 88;
    int maxW = TFT_WIDTH - tx - 12;
    _g->fillRect(tx, 42, TFT_WIDTH - tx, 42, COL_BG);
    drawMixedText(_g, String(meta.title), tx, 50, COL_WHITE, COL_BG, maxW, true);
    String ch = (meta.channel[0] != '\0') ? String(meta.channel) : "iPhone · Airplay-S3";
    drawMixedText(_g, ch, tx, 72, meta.isAirPlay ? COL_ACC : COL_DIM, COL_BG, maxW, false);
    presentRect(tx, 42, TFT_WIDTH - tx, 42);
    drawMusicProgressAndVol(false, true);
}

void DisplayUI::drawMusicVolumeBar(float dispVol, uint8_t targetVol, bool activeHighlight, bool pushNow) {
    const int tx = 88;
    const int vy = 84;
    const int vw = TFT_WIDTH - tx;
    const int vh = 22;

    _g->fillRect(tx, vy, vw, vh, COL_BG);

    // Crisp vector Speaker / Mute icon on the left of the volume slider
    const int ix = tx + 2;
    const int cy = vy + 11;
    uint16_t icoCol = (targetVol == 0) ? COL_RED : (activeHighlight ? COL_ACC : COL_SUB);
    _g->fillRect(ix, cy - 3, 3, 6, icoCol);
    _g->fillTriangle(ix + 2, cy - 3, ix + 7, cy - 7, ix + 7, cy + 7, icoCol);
    _g->fillTriangle(ix + 2, cy + 3, ix + 2, cy - 3, ix + 7, cy + 7, icoCol);
    if (targetVol == 0) {
        _g->drawLine(ix + 10, cy - 4, ix + 15, cy + 4, COL_RED);
        _g->drawLine(ix + 15, cy - 4, ix + 10, cy + 4, COL_RED);
    } else {
        if (targetVol >= 15) {
            _g->drawLine(ix + 10, cy - 3, ix + 11, cy, icoCol);
            _g->drawLine(ix + 11, cy, ix + 10, cy + 3, icoCol);
        }
        if (targetVol >= 55) {
            _g->drawLine(ix + 13, cy - 5, ix + 15, cy, icoCol);
            _g->drawLine(ix + 15, cy, ix + 13, cy + 5, icoCol);
        }
    }

    // Percentage label on the right (fixed right margin, zero jitter)
    char vbuf[12];
    snprintf(vbuf, sizeof(vbuf), "%u%%", targetVol);
    _g->setFont(fontSmall());
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(activeHighlight ? COL_ACC : COL_WHITE, COL_BG);
    _g->drawString(vbuf, TFT_WIDTH - 10, cy);

    // Smooth interpolated volume track + active thumb knob
    const int bx0 = tx + 22;
    const int bx1 = TFT_WIDTH - 48;
    const int barW = bx1 - bx0;
    _g->fillRoundRect(bx0, cy - 2, barW, 5, 2, COL_LINE);

    if (dispVol > 0.3f) {
        float clamped = (dispVol > 100.0f) ? 100.0f : dispVol;
        int fw = max(3, (int)roundf(((float)barW * clamped) / 100.0f));
        uint16_t fillCol = activeHighlight ? COL_ACC : COL_WHITE;
        _g->fillRoundRect(bx0, cy - 2, fw, 5, 2, fillCol);
        if (activeHighlight) {
            _g->fillCircle(bx0 + fw, cy, 4, COL_WHITE);
        }
    }

    if (pushNow) {
        presentRect(tx, vy, vw, vh);
    }
}

void DisplayUI::drawMusicProgressAndVol(bool force, bool pushNow) {
    if (!_player || !_player->isPlaying()) return;
    const StreamMeta meta = _player->getMetaCopy();

    uint8_t vol = _player->getVolume();
    bool paused = _player->isPaused();
    int32_t seekT = _player->getSeekTargetSec();
    uint32_t curSec = (seekT >= 0) ? (uint32_t)seekT : _player->getElapsedSec();
    uint32_t now = millis();
    bool volActive = !timeReached32(now, _musicVolActiveUntilMs);

    if (_musicDispVol < 0.0f || force) {
        _musicDispVol = (float)vol;
        _lastVolAnimMs = now;
    }

    float diff = (float)vol - _musicDispVol;
    bool animatingVol = (fabsf(diff) > 0.25f);
    if (animatingVol) {
        uint32_t dtMs = (now >= _lastVolAnimMs) ? (now - _lastVolAnimMs) : 16;
        if (dtMs > 100) dtMs = 100;
        float dtSec = (float)dtMs / 1000.0f;
        float alpha = (dtSec > 0.0f) ? (1.0f - expf(-dtSec / 0.038f)) : 0.42f;
        _musicDispVol += diff * alpha;
        if (fabsf((float)vol - _musicDispVol) <= 0.30f) {
            _musicDispVol = (float)vol;
        }
    } else {
        _musicDispVol = (float)vol;
    }
    _lastVolAnimMs = now;

    if (force || vol != _lastMusicVol || animatingVol || (volActive != _musicVolWasActive)) {
        _lastMusicVol = vol;
        _musicVolWasActive = volActive;
        drawMusicVolumeBar(_musicDispVol, vol, volActive, pushNow);
    }

    if (force || curSec != _lastMusicSec || paused != _lastMusicPaused) {
        _lastMusicSec = curSec;
        _lastMusicPaused = paused;
        _g->fillRect(0, 184, TFT_WIDTH, 56, COL_BG);

        int bx0 = 14, bx1 = TFT_WIDTH - 14, by = 194;
        uint16_t liveCol = meta.isAirPlay ? COL_ACC : COL_RED;
        _g->fillRoundRect(bx0, by - 2, bx1 - bx0, 5, 2, meta.isLive ? liveCol : COL_LINE);
        if (!meta.isLive && meta.durationSec > 0) {
            float frac = (float)curSec / (float)meta.durationSec;
            if (frac > 1.0f) frac = 1.0f;
            int px = bx0 + (int)((bx1 - bx0) * frac);
            if (px > bx0 + 3) _g->fillRoundRect(bx0, by - 2, px - bx0, 5, 2, COL_ACC);
            _g->fillCircle(px, by, 5, COL_WHITE);
        }

        char curBuf[16], totBuf[16];
        snprintf(curBuf, sizeof(curBuf), "%lu:%02lu", (unsigned long)(curSec / 60), (unsigned long)(curSec % 60));
        if (meta.isAirPlay) strcpy(totBuf, "AIRPLAY");
        else if (meta.isLive) strcpy(totBuf, "TRỰC TIẾP");
        else if (meta.durationSec > 0) snprintf(totBuf, sizeof(totBuf), "%lu:%02lu", (unsigned long)(meta.durationSec / 60), (unsigned long)(meta.durationSec % 60));
        else strcpy(totBuf, "--:--");

        _g->setFont(fontSmall());
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor((seekT >= 0) ? COL_GOLD : COL_WHITE, COL_BG);
        _g->drawString(curBuf, bx0, 214);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(meta.isLive ? liveCol : COL_SUB, COL_BG);
        _g->drawString(totBuf, bx1, 214);

        // Centered Play/Pause glyph
        int cx = TFT_WIDTH / 2, cy = 216;
        if (paused) {
            _g->fillTriangle(cx - 5, cy - 7, cx - 5, cy + 7, cx + 8, cy, COL_WHITE);
        } else {
            _g->fillRoundRect(cx - 6, cy - 7, 4, 14, 1, COL_WHITE);
            _g->fillRoundRect(cx + 2, cy - 7, 4, 14, 1, COL_WHITE);
        }

        if (pushNow) {
            presentRect(0, 184, TFT_WIDTH, 56);
        }
    }
}

void DisplayUI::drawMusicSpectrum() {
    if (!s_vizSpriteReady || !_player) return;
    uint32_t now = millis();
    if (now - _lastVizMs < 33) return;
    float dt = (now - _lastVizMs > 120) ? 0.12f : ((now - _lastVizMs) / 1000.0f);
    _lastVizMs = now;

    float tgt[VIZ_BARS];
    bool live = _player->computeSpectrum(tgt, VIZ_BARS);

    // Adaptive power saving: when paused/silent and all bars have settled to 0, stop redrawing (0 FPS)
    if (!live && _vizSettledZero) return;

    float up = 1.0f - expf(-dt / 0.025f);
    float down = 1.0f - expf(-dt / 0.14f);
    bool anyActive = live;
    for (int b = 0; b < VIZ_BARS; ++b) {
        float t = live ? tgt[b] : 0.0f;
        _vizLvl[b] += (t - _vizLvl[b]) * (t > _vizLvl[b] ? up : down);
        if (_vizLvl[b] < 0.005f) _vizLvl[b] = 0.0f;
        float pk = _vizPeak[b] - 0.55f * dt;
        _vizPeak[b] = (pk > _vizLvl[b]) ? pk : _vizLvl[b];
        if (_vizLvl[b] > 0.005f || _vizPeak[b] > 0.005f) anyActive = true;
    }
    _vizSettledZero = !anyActive;

    s_vizSprite.fillSprite(COL_PANEL);
    const int baseY = 58;
    const uint16_t phase = (uint16_t)((now / 28U) % 360U);
    for (int b = 0; b < VIZ_BARS; ++b) {
        int x = 8 + b * 9;
        int h = 2 + (int)(_vizLvl[b] * 48.0f);
        if (h > 52) h = 52;
        uint16_t baseHue = (uint16_t)((phase + (b * 360U) / VIZ_BARS) % 360U);
        uint8_t alpha = (uint8_t)(155 + (int)(100.0f * _vizLvl[b]));
        for (int dy = 0; dy < h; dy += 3) {
            int sliceH = (dy + 3 <= h) ? 3 : (h - dy);
            uint16_t segHue = (uint16_t)((baseHue + (dy * 40) / 50) % 360);
            int v = 165 + (dy * 90) / 50;
            if (v > 255) v = 255;
            uint16_t segCol = blend565(COL_PANEL, hsvToRgb565(segHue, 240, (uint8_t)v), alpha);
            s_vizSprite.fillRect(x, baseY - dy - sliceH, 6, sliceH, segCol);
        }

        int py = baseY - (2 + (int)(_vizPeak[b] * 48.0f)) - 3;
        if (py < 2) py = 2;
        uint16_t peakBase = hsvToRgb565((uint16_t)((baseHue + 36U) % 360U), 220, 255);
        uint16_t peakCol = blend565(peakBase, COL_WHITE, 145);
        s_vizSprite.fillRect(x, py, 6, 2, peakCol);
    }
    {
        TftLockGuard lock;
        s_vizSprite.pushSprite(_tft, 8, 114);
    }
}

// ============================================================================
// ============================================================================
// VIDEO PLAYER OSD (Zero-Flicker Double-Buffered Top & Bottom Sprites + Sleek Volume Bar)
// ============================================================================
static void drawCompactVolumeBar(LovyanGFX* dst, const lgfx::IFont* fnt, int x, int y, int w, int h, uint8_t vol, uint16_t bgCol) {
    int cy = y + h / 2;
    uint16_t barCol = (vol == 0) ? 0xFA2A : (vol <= 65) ? 0x07FE : (vol <= 88) ? COL_GOLD : 0xFA2A;
    uint16_t icoCol = (vol == 0) ? 0xFA2A : COL_WHITE;

    // Vector speaker icon on left
    int ix = x + 6;
    dst->fillRect(ix, cy - 2, 3, 5, icoCol);
    dst->fillTriangle(ix + 2, cy - 2, ix + 6, cy - 6, ix + 6, cy + 6, icoCol);
    dst->fillTriangle(ix + 2, cy + 3, ix + 2, cy - 2, ix + 6, cy + 6, icoCol);
    if (vol == 0) {
        dst->drawLine(ix + 9, cy - 3, ix + 13, cy + 3, 0xFA2A);
        dst->drawLine(ix + 13, cy - 3, ix + 9, cy + 3, 0xFA2A);
    } else {
        if (vol >= 15) dst->drawLine(ix + 9, cy - 2, ix + 10, cy + 2, barCol);
        if (vol >= 55) dst->drawLine(ix + 12, cy - 4, ix + 13, cy + 4, barCol);
    }

    // Percentage on right
    char pbuf[8];
    snprintf(pbuf, sizeof(pbuf), "%u%%", (unsigned)vol);
    dst->setFont(fnt);
    dst->setTextDatum(MR_DATUM);
    dst->setTextColor(COL_WHITE, bgCol);
    dst->drawString(pbuf, x + w - 6, cy);

    // Smooth bar track + fill + indicator dot
    int bx0 = x + 26;
    int bx1 = x + w - 38;
    int bw  = bx1 - bx0;
    if (bw > 10) {
        dst->fillRoundRect(bx0, cy - 2, bw, 5, 2, COL_LINE);
        if (vol > 0) {
            int fw = max(4, (bw * (int)vol) / 100);
            dst->fillRoundRect(bx0, cy - 2, fw, 5, 2, barCol);
            dst->fillCircle(bx0 + fw, cy, 4, COL_WHITE);
        }
    }
}

void DisplayUI::drawPlayerOSD(LGFX_ST7789* tft, const AVPlayer* player) {
    if (!tft || !player) return;
    const StreamMeta meta = player->getMetaCopy();
    if (meta.audioOnly) return;

    uint8_t vol = player->getVolume();
    int dispW = meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
    int dispH = meta.portrait ? TFT_WIDTH  : TFT_HEIGHT;
    if (tft->width() != dispW || tft->height() != dispH) return;

    if (player->isAlarmRinging()) {
        int capW = dispW - 16;
        int capH = 26;
        int capX = 8;
        int capY = 2;
        if (s_osdSpritesReady) {
            s_osdTopSprite.fillSprite(TFT_BLACK);
            s_osdTopSprite.fillSmoothRoundRect(capX, capY, capW, capH, 10, COL_SEL);
            s_osdTopSprite.drawRoundRect(capX, capY, capW, capH, 10, COL_GOLD);
            s_osdTopSprite.setFont(fontSmall());
            s_osdTopSprite.setTextDatum(MC_DATUM);
            s_osdTopSprite.setTextColor(COL_GOLD, COL_SEL);
            s_osdTopSprite.drawString("HẾT GIỜ / BÁO THỨC · Bấm nút tắt", dispW / 2, capY + capH / 2);
            tft->startWrite();
            tft->setClipRect(0, 0, dispW, 30);
            s_osdTopSprite.pushSprite(tft, 0, 0);
            tft->clearClipRect();
            tft->endWrite();
        }
        return;
    }

    // 0. Dedicated Sleek Volume-Only Bar (when adjusting volume during Video or TikTok)
    if (player->isVolumeOSDVisible() && !player->isFullOSDVisible()) {
        constexpr int VH = 24;
        int capW = meta.portrait ? 170 : 190;
        int capH = 20;
        int capX = (dispW - capW) / 2;
        int capY = 2;
        if (s_osdSpritesReady) {
            s_osdTopSprite.fillSprite(TFT_BLACK);
            s_osdTopSprite.fillSmoothRoundRect(capX, capY, capW, capH, 10, COL_HUD_BG);
            s_osdTopSprite.drawRoundRect(capX, capY, capW, capH, 10, COL_LINE);
            drawCompactVolumeBar(&s_osdTopSprite, fontSmall(), capX + 2, capY, capW - 4, capH, vol, COL_HUD_BG);
            tft->startWrite();
            tft->setClipRect(0, 0, dispW, VH);
            s_osdTopSprite.pushSprite(tft, 0, 0);
            tft->clearClipRect();
            tft->endWrite();
        } else {
            tft->startWrite();
            tft->fillRect(0, 0, dispW, VH, TFT_BLACK);
            tft->fillRoundRect(capX, capY, capW, capH, 10, COL_HUD_BG);
            tft->drawRoundRect(capX, capY, capW, capH, 10, COL_LINE);
            drawCompactVolumeBar(tft, fontSmall(), capX + 2, capY, capW - 4, capH, vol, COL_HUD_BG);
            tft->endWrite();
        }
        return;
    }

    // 1. Portrait 240x320 Ultra-Clean Compact TikTok OSD
    if (meta.portrait) {
        constexpr int PW = TFT_HEIGHT; // 240
        constexpr int PH = TFT_WIDTH;  // 320
        constexpr int TOP_H = 24;
        constexpr int BOT_H = 30;

        if (s_osdSpritesReady) {
            s_osdTopSprite.fillSprite(COL_HUD_BG);
            s_osdTopSprite.drawFastHLine(0, TOP_H - 1, PW, COL_LINE);
            char leftHdr[24];
            if (meta.tkTotal > 0) snprintf(leftHdr, sizeof(leftHdr), "For You %u/%u", (unsigned)meta.tkIdx, (unsigned)meta.tkTotal);
            else if (meta.tkIdx > 0) snprintf(leftHdr, sizeof(leftHdr), "For You #%u", (unsigned)meta.tkIdx);
            else snprintf(leftHdr, sizeof(leftHdr), "TikTok");
            s_osdTopSprite.setFont(fontSmall());
            s_osdTopSprite.setTextDatum(ML_DATUM);
            s_osdTopSprite.setTextColor(0x07FE, COL_HUD_BG);
            s_osdTopSprite.drawString(leftHdr, 8, TOP_H / 2);

            drawCompactVolumeBar(&s_osdTopSprite, fontSmall(), PW - 108, 2, 104, 20, vol, COL_HUD_BG);

            s_osdBotSprite.fillSprite(COL_HUD_BG);
            s_osdBotSprite.drawFastHLine(0, 0, PW, COL_LINE);
            String titleLine = (meta.channel[0] != '\0') ? (String(meta.channel) + " · " + String(meta.title)) : String(meta.title);
            drawMixedText(&s_osdBotSprite, titleLine, 8, 9, COL_WHITE, COL_HUD_BG, PW - 16, false);

            int cy = 23;
            if (player->isPaused()) {
                s_osdBotSprite.fillTriangle(8, cy - 3, 8, cy + 3, 14, cy, COL_WHITE);
            } else {
                s_osdBotSprite.fillRect(8, cy - 3, 2, 6, COL_WHITE);
                s_osdBotSprite.fillRect(12, cy - 3, 2, 6, COL_WHITE);
            }
            uint32_t curSec = player->getElapsedSec();
            int bx0 = 20, bx1 = PW - 8;
            s_osdBotSprite.fillRoundRect(bx0, cy - 1, bx1 - bx0, 3, 1, COL_LINE);
            if (meta.durationSec > 0) {
                float frac = min(1.0f, (float)curSec / (float)meta.durationSec);
                int ppx = bx0 + (int)((bx1 - bx0) * frac);
                if (ppx > bx0 + 2) s_osdBotSprite.fillRoundRect(bx0, cy - 1, ppx - bx0, 3, 1, 0x07FE);
                s_osdBotSprite.fillCircle(ppx, cy, 2, COL_WHITE);
            }

            tft->startWrite();
            tft->setClipRect(0, 0, PW, TOP_H);
            s_osdTopSprite.pushSprite(tft, 0, 0);
            tft->setClipRect(0, PH - BOT_H, PW, BOT_H);
            s_osdBotSprite.pushSprite(tft, 0, PH - BOT_H);
            tft->clearClipRect();
            tft->endWrite();
        }
        return;
    }

    // 2. Landscape Top 30px OSD strip (atomic push -> zero flicker)
    if (s_osdSpritesReady) {
        constexpr int TOP_H = 30;
        s_osdTopSprite.fillSprite(COL_HUD_BG);
        s_osdTopSprite.drawFastHLine(0, TOP_H - 1, TFT_WIDTH, COL_LINE);

        drawMixedText(&s_osdTopSprite, String(meta.title), 10, 15, COL_WHITE, COL_HUD_BG, TFT_WIDTH - 144, false);
        s_osdTopSprite.fillSmoothRoundRect(TFT_WIDTH - 134, 4, 128, 22, 8, COL_PANEL);
        s_osdTopSprite.drawRoundRect(TFT_WIDTH - 134, 4, 128, 22, 8, COL_LINE);
        drawCompactVolumeBar(&s_osdTopSprite, fontSmall(), TFT_WIDTH - 132, 4, 124, 22, vol, COL_PANEL);

        tft->startWrite();
        tft->setClipRect(0, 0, TFT_WIDTH, TOP_H);
        s_osdTopSprite.pushSprite(tft, 0, 0);
        tft->clearClipRect();
        tft->endWrite();
    }

    // 3. Landscape Bottom 42px HUD bar (atomic push -> zero flicker)
    int32_t seekT = player->getSeekTargetSec();
    uint32_t curSec = (seekT >= 0) ? (uint32_t)seekT : player->getElapsedSec();
    char curBuf[16], totBuf[16];
    snprintf(curBuf, sizeof(curBuf), "%lu:%02lu", (unsigned long)(curSec / 60), (unsigned long)(curSec % 60));
    if (meta.durationSec > 0) {
        snprintf(totBuf, sizeof(totBuf), "%lu:%02lu", (unsigned long)(meta.durationSec / 60), (unsigned long)(meta.durationSec % 60));
    } else {
        strcpy(totBuf, "--:--");
    }

    if (s_osdSpritesReady) {
        constexpr int BOT_H = 42;
        s_osdBotSprite.fillSprite(COL_HUD_BG);
        s_osdBotSprite.drawFastHLine(0, 0, TFT_WIDTH, COL_LINE);

        if (meta.channel[0] != '\0') {
            drawMixedText(&s_osdBotSprite, String(meta.channel), 10, 10, COL_DIM, COL_HUD_BG, TFT_WIDTH - 20, false);
        }

        int cy = 29;
        if (player->isPaused()) {
            s_osdBotSprite.fillTriangle(10, cy - 5, 10, cy + 5, 19, cy, COL_WHITE);
        } else {
            s_osdBotSprite.fillRect(10, cy - 5, 3, 10, COL_WHITE);
            s_osdBotSprite.fillRect(16, cy - 5, 3, 10, COL_WHITE);
        }

        s_osdBotSprite.setFont(fontSmall());
        s_osdBotSprite.setTextDatum(ML_DATUM);
        s_osdBotSprite.setTextColor((seekT >= 0) ? COL_GOLD : COL_WHITE, COL_HUD_BG);
        s_osdBotSprite.drawString(curBuf, 28, cy);

        s_osdBotSprite.setTextDatum(MR_DATUM);
        s_osdBotSprite.setTextColor(COL_SUB, COL_HUD_BG);
        s_osdBotSprite.drawString(totBuf, TFT_WIDTH - 10, cy);

        int bx0 = 76, bx1 = TFT_WIDTH - 58;
        s_osdBotSprite.fillRoundRect(bx0, cy - 2, bx1 - bx0, 4, 2, COL_LINE);
        if (meta.durationSec > 0) {
            float frac = (float)curSec / (float)meta.durationSec;
            if (frac > 1.0f) frac = 1.0f;
            int px = bx0 + (int)((bx1 - bx0) * frac);
            if (px > bx0 + 2) s_osdBotSprite.fillRoundRect(bx0, cy - 2, px - bx0, 4, 2, COL_ACC);
            s_osdBotSprite.fillCircle(px, cy, 4, COL_WHITE);
        }

        tft->startWrite();
        tft->setClipRect(0, TFT_HEIGHT - BOT_H, TFT_WIDTH, BOT_H);
        s_osdBotSprite.pushSprite(tft, 0, TFT_HEIGHT - BOT_H);
        tft->clearClipRect();
        tft->endWrite();
    }
}

// ============================================================================
// VIRTUAL PHONE KEYBOARD (TELEX + LIVE SUGGESTIONS)
// ============================================================================
void DisplayUI::startKbAnim(uint8_t r, uint8_t c, bool snap, bool fastRepeat) {
    int x, y, w, h;
    getKeyRect(r, c, x, y, w, h);
    if (snap || !s_uiCanvasReady) {
        _kbFromX = _kbToX = _kbCurX = (float)x;
        _kbFromY = _kbToY = _kbCurY = (float)y;
        _kbFromW = _kbToW = _kbCurW = (float)w;
        _kbFromH = _kbToH = _kbCurH = (float)h;
        _kbPrevX = x; _kbPrevY = y; _kbPrevW = w; _kbPrevH = h;
        _kbAnimating = false;
    } else {
        _kbFromX = _kbCurX; _kbFromY = _kbCurY;
        _kbFromW = _kbCurW; _kbFromH = _kbCurH;
        _kbToX = (float)x; _kbToY = (float)y;
        _kbToW = (float)w; _kbToH = (float)h;
        _kbAnimDurMs = fastRepeat ? 70UL : 120UL;
        _kbAnimT0 = millis() - 16; // Immediate first-frame motion
        _kbAnimating = true;
        _lastAnimFrameMs = 0;
    }
}

void DisplayUI::drawKbAnimFrame(float kx, float ky, float kw, float kh) {
    int ix = (int)roundf(kx), iy = (int)roundf(ky), iw = (int)roundf(kw), ih = (int)roundf(kh);
    int minX = max(0, min(_kbPrevX, ix) - 2);
    int minY = max(88, min(_kbPrevY, iy) - 2);
    int maxX = min(TFT_WIDTH, max(_kbPrevX + _kbPrevW, ix + iw) + 2);
    int maxY = min(TFT_HEIGHT, max(_kbPrevY + _kbPrevH, iy + ih) + 2);
    if (maxX <= minX || maxY <= minY) {
        _kbPrevX = ix; _kbPrevY = iy; _kbPrevW = iw; _kbPrevH = ih;
        return;
    }

    // Clear ONLY the dirty union rectangle and redraw only keys overlapping it
    _g->fillRect(minX, minY, maxX - minX, maxY - minY, COL_BG);
    _g->setClipRect(minX, minY, maxX - minX, maxY - minY);
    for (uint8_t r = 0; r < 4; ++r) {
        uint8_t cnt = getRowKeyCount(r);
        for (uint8_t c = 0; c < cnt; ++c) {
            int x, y, w, h;
            getKeyRect(r, c, x, y, w, h);
            if (x + w <= minX || x >= maxX || y + h <= minY || y >= maxY) continue;
            drawKeyboardKey(r, c, false);
        }
    }
    bool isSearch = (_kbRow == 3 && _kbCol == 3);
    _g->fillRoundRect(ix, iy, iw, ih, 6, isSearch ? COL_ACC : COL_SEL);
    _g->drawRoundRect(ix, iy, iw, ih, 6, COL_ACC);
    _g->drawRoundRect(ix + 1, iy + 1, iw - 2, ih - 2, 5, COL_ACC);

    // Draw target key label crisp on top
    int tx, ty, tw, th;
    getKeyRect(_kbRow, _kbCol, tx, ty, tw, th);
    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(isSearch ? COL_BG : COL_WHITE, isSearch ? COL_ACC : COL_SEL);
    _g->drawString(getKeyLabel(_kbRow, _kbCol), tx + tw / 2, ty + th / 2);
    _g->clearClipRect();

    // Push ONLY the union dirty rectangle (~2ms SPI -> 60+ FPS!)
    presentRect(minX, minY, maxX - minX, maxY - minY);
    _kbPrevX = ix; _kbPrevY = iy; _kbPrevW = iw; _kbPrevH = ih;
}

void DisplayUI::showKeyboard() {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::KEYBOARD;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _kbRow = 0;
    _kbCol = 0;
    _kbSymbols = false;
    _kbInSuggestBar = false;
    _kbSuggestSel = 0;
    _kbCursorOn = true;
    _lastCursorMs = millis();
    _suggestDirty = (_kbText.length() > 0);
    _lastKbEditMs = millis();
    startKbAnim(0, 0, true);

    if (needScrub) scrubLcdRetention();
    drawKeyboardAll();
    startScreenSlide(1);
}

void DisplayUI::updateLiveSuggestions(const String& query, const std::vector<String>& items) {
    if (_screen != Screen::KEYBOARD) return;
    if (query != _kbText) return;
    _liveSuggestions = items;
    if (_kbSuggestSel >= _liveSuggestions.size()) _kbSuggestSel = 0;
    if (_liveSuggestions.empty()) _kbInSuggestBar = false;
    drawKeyboardSuggestBar();
    presentRect(0, 61, TFT_WIDTH, 27);
}

void DisplayUI::drawKeyboardAll() {
    _g->fillScreen(COL_BG);
    drawHeader("Tìm kiếm", _kbTelex ? "Telex" : "ABC", false, true);
    drawKeyboardInputBox();
    drawKeyboardSuggestBar();
    for (uint8_t r = 0; r < 4; ++r) {
        uint8_t cnt = getRowKeyCount(r);
        for (uint8_t c = 0; c < cnt; ++c) {
            drawKeyboardKey(r, c, (!_kbInSuggestBar && r == _kbRow && c == _kbCol));
        }
    }
}

void DisplayUI::drawKeyboardInputBox() {
    _g->fillSmoothRoundRect(8, 33, TFT_WIDTH - 16, 26, 7, COL_PANEL);
    _g->drawRoundRect(8, 33, TFT_WIDTH - 16, 26, 7, _kbInSuggestBar ? COL_LINE : COL_ACC);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);

    String shown = _kbText;
    if (shown.length() == 0) {
        _g->setTextColor(COL_DIM, COL_PANEL);
        _g->drawString("Nhập từ khóa...", 16, 46);
    } else {
        String disp = shown + (_kbCursorOn ? "|" : "");
        _g->setTextColor(COL_WHITE, COL_PANEL);
        _g->drawString(fitWidth(_g, disp, TFT_WIDTH - 32), 16, 46);
    }
}

void DisplayUI::drawKeyboardSuggestBar() {
    _g->fillRect(0, 62, TFT_WIDTH, 24, COL_BG);
    _liveChipCount = 0;
    if (_liveSuggestions.empty()) return;

    int x = 8;
    _g->setFont(fontSmall());
    for (size_t i = 0; i < _liveSuggestions.size() && i < 3; ++i) {
        String chip = fitWidth(_g, _liveSuggestions[i], 130);
        int cw = _g->textWidth(chip) + 14;
        if (x + cw > TFT_WIDTH - 8) break;

        bool sel = (_kbInSuggestBar && (uint8_t)i == _kbSuggestSel);
        uint16_t bg = sel ? COL_ACC : COL_PANEL;
        _g->fillSmoothRoundRect(x, 63, cw, 21, 10, bg);
        if (!sel) _g->drawRoundRect(x, 63, cw, 21, 10, COL_LINE);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(sel ? COL_BG : COL_SUB, bg);
        _g->drawString(chip, x + cw / 2, 74);

        x += cw + 5;
        _liveChipCount++;
    }
}

uint8_t DisplayUI::getRowKeyCount(uint8_t r) const {
    return (r < 3) ? 10 : 4;
}

const char* DisplayUI::getKeyLabel(uint8_t r, uint8_t c) const {
    if (r < 3) return _kbSymbols ? KB_SYM[r][c] : KB_ALPHA[r][c];
    switch (c) {
        case 0: return _kbTelex ? "TELEX" : "ABC";
        case 1: return "CÁCH";
        case 2: return "XÓA";
        default: return "TÌM";
    }
}

void DisplayUI::getKeyRect(uint8_t r, uint8_t c, int& x, int& y, int& w, int& h) const {
    if (r < 3) {
        w = 29;
        h = 33;
        x = 6 + c * 31;
        y = 90 + r * 37;
    } else {
        y = 201;
        h = 33;
        if (c == 0)      { x = 6;   w = 60; }
        else if (c == 1) { x = 70;  w = 114; }
        else if (c == 2) { x = 188; w = 52; }
        else             { x = 244; w = 70; }
    }
}

void DisplayUI::drawKeyboardKey(uint8_t r, uint8_t c, bool selected) {
    int x, y, w, h;
    getKeyRect(r, c, x, y, w, h);
    const char* lbl = getKeyLabel(r, c);

    bool isSearch = (r == 3 && c == 3);
    bool isSpecial = (r == 3) || (r == 1 && c == 9) || (r == 2 && c == 0);

    uint16_t bg = COL_PANEL;
    uint16_t fg = COL_WHITE;
    if (selected) {
        bg = isSearch ? COL_ACC : COL_SEL;
        fg = isSearch ? COL_BG : COL_WHITE;
    } else if (isSearch) {
        bg = COL_WELL_ACC;
        fg = COL_ACC;
    } else if (isSpecial) {
        bg = COL_WELL;
        fg = COL_SUB;
    }

    _g->fillSmoothRoundRect(x, y, w, h, 6, bg);
    _g->drawRoundRect(x, y, w, h, 6, selected ? COL_ACC : COL_LINE);

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(fg, bg);
    _g->drawString(lbl, x + w / 2, y + h / 2);
}

void DisplayUI::pressKeyboardKey() {
    if (_kbInSuggestBar && _kbSuggestSel < _liveSuggestions.size()) {
        String chosen = _liveSuggestions[_kbSuggestSel];
        _kbText = chosen;
        showLoading("Đang tìm video...", Screen::KEYBOARD);
        _net->sendSearch(chosen);
        return;
    }

    const char* lbl = getKeyLabel(_kbRow, _kbCol);
    if (strcmp(lbl, "DEL") == 0) {
        Telex::utf8PopLast(_kbText);
    } else if (strcmp(lbl, "123") == 0 || strcmp(lbl, "ABC") == 0) {
        if (_kbRow == 3 && _kbCol == 0) {
            _kbTelex = !_kbTelex;
            drawHeader("Tìm kiếm", _kbTelex ? "Telex" : "ABC", false, true);
            drawKeyboardKey(3, 0, true);
            present();
            return;
        }
        _kbSymbols = !_kbSymbols;
        drawKeyboardAll();
        present();
        return;
    } else if (strcmp(lbl, "TELEX") == 0) {
        _kbTelex = !_kbTelex;
        drawHeader("Tìm kiếm", _kbTelex ? "Telex" : "ABC", false, true);
        drawKeyboardKey(3, 0, true);
        present();
        return;
    } else if (strcmp(lbl, "CÁCH") == 0) {
        if (_kbText.length() < 80) _kbText += ' ';
    } else if (strcmp(lbl, "XÓA") == 0) {
        _kbText = "";
        _liveSuggestions.clear();
    } else if (strcmp(lbl, "TÌM") == 0) {
        String q = _kbText;
        q.trim();
        if (q.length() > 0) {
            showLoading("Đang tìm video...", Screen::KEYBOARD, Screen::SEARCH_RESULTS);
            _net->sendSearch(q);
        } else {
            showLoading("Đang tải gợi ý...", Screen::KEYBOARD, Screen::SUGGESTIONS);
            _net->sendSuggest("", true);
        }
        return;
    } else if (lbl[0] != '\0') {
        if (_kbText.length() < 80) {
            if (_kbTelex && !_kbSymbols && strlen(lbl) == 1 && isalpha((unsigned char)lbl[0])) {
                Telex::appendTelexChar(_kbText, lbl[0], true);
            } else {
                _kbText += lbl;
            }
        }
    }

    _suggestDirty = true;
    _lastKbEditMs = millis();
    drawKeyboardInputBox();
    if (_kbText.length() == 0) drawKeyboardSuggestBar();
    present();
}

// ============================================================================
// LIST SCREENS (Suggestions, Topics, Search Results, Recommend, Favorites, History, Radio)
// ============================================================================
void DisplayUI::startListAnim(int targetSel, int targetScr, bool snap, bool fastRepeat) {
    if (snap || !s_uiCanvasReady) {
        _listFromSel = _listToSel = _listCurSel = (float)targetSel;
        _listFromScr = _listToScr = _listCurScr = (float)targetScr;
        _listPrevPillY = 34 + (targetSel - targetScr) * 40;
        _listHeaderDirty = false;
        _listAnimating = false;
    } else {
        float dSel = (float)targetSel - _listCurSel;
        if (fabsf(dSel) > 5.0f) {
            // Wrap-around jump (top <-> bottom): short damped glide instead of stuttering across 15+ rows
            float dir = (dSel > 0.0f) ? 1.0f : -1.0f;
            _listFromSel = (float)targetSel - dir * 1.25f;
            _listFromScr = (float)targetScr - dir * 1.25f;
            if (_listFromScr < 0.0f) _listFromScr = 0.0f;
            _listCurSel = _listFromSel;
            _listCurScr = _listFromScr;
        } else {
            _listFromSel = _listCurSel;
            _listFromScr = _listCurScr;
        }
        _listToSel = (float)targetSel;
        _listToScr = (float)targetScr;
        _listAnimDurMs = fastRepeat ? 85UL : 125UL; // Matches 85ms hold-repeat 1:1 for liquid scrolling!
        _listAnimT0 = millis() - 16;                // Lead by 1 frame so first tick immediately moves!
        _listHeaderDirty = true;
        _listAnimating = true;
        _lastAnimFrameMs = 0;
    }
}

void DisplayUI::drawAnimatedListFrame(float curSel, float curScr, bool isFinal) {
    const int y0 = 34, rh = 40;
    const int vis = (_screen == Screen::LILY_SCAN) ? 4 : 5;
    const int maxListBot = (_screen == Screen::LILY_SCAN) ? 212 : TFT_HEIGHT;

    int total = 0;
    if (_screen == Screen::SUGGESTIONS)       total = (int)_suggestItems.size();
    else if (_screen == Screen::TOPICS)       total = QUICK_TOPIC_COUNT;
    else if (_screen == Screen::GAMES_MENU)   total = (int)GameId::COUNT;
    else if (_screen == Screen::PC_APPS)      total = (int)_pcApps.size();
    else if (_screen == Screen::PC_SHORTCUTS) total = (int)_pcQuickList.size();
    else if (_screen == Screen::SETTINGS)     total = SETTINGS_COUNT;
    else if (_screen == Screen::LILY_SCAN)    total = getLilyScanRowCount();
    else                                      total = (int)_listItems.size();

    int selIdx = (_screen == Screen::SUGGESTIONS)  ? _suggestSel
               : (_screen == Screen::TOPICS)       ? _topicSel
               : (_screen == Screen::GAMES_MENU)   ? _gameSel
               : (_screen == Screen::PC_APPS)      ? _pcAppSel
               : (_screen == Screen::PC_SHORTCUTS) ? _pcCmdSel
               : (_screen == Screen::SETTINGS)     ? _setSel
               : (_screen == Screen::LILY_SCAN)    ? _lilyScanSel
               : _listSel;

    if (total == 0) {
        if (_screen == Screen::PC_APPS) drawPcAppsAll();
        else if (_screen == Screen::LILY_SCAN) drawLilyScanAll();
        else drawListAll();
        present();
        return;
    }

    // Ultra-fast 0.25ms counter-only header update (never redraws full 320x28 header!)
    if (_listHeaderDirty) {
        _listHeaderDirty = false;
        updateHeaderCounter(selIdx, total);
    }

    const int hy = y0 + (int)roundf((curSel - curScr) * (float)rh);
    const bool hasToast = (_toastText.length() > 0 && !timeReached32(millis(), _toastExpireMs));
    const bool scrolling = (fabsf(_listFromScr - _listToScr) > 0.001f);

    // Tight dirty-rect when only the selection pill is gliding (not scrolling the whole list):
    // Transfers only ~80px (2 rows, ~6.5ms SPI) instead of 211px -> locked 60+ FPS!
    int dirtyTop = 29;
    int dirtyBot = maxListBot;
    int dirtyW   = TFT_WIDTH;
    if (!scrolling && !hasToast) {
        int rawTop = min(_listPrevPillY, hy);
        int rawBot = max(_listPrevPillY, hy) + 36;
        int slotTop = max(0, (rawTop - y0) / rh);
        int slotBot = min(vis - 1, (rawBot - y0) / rh);
        dirtyTop = (slotTop == 0) ? 29 : max(29, y0 + slotTop * rh - 2);
        dirtyBot = (slotBot >= vis - 1) ? maxListBot : min(maxListBot, y0 + (slotBot + 1) * rh);
        dirtyW   = TFT_WIDTH - 6; // Keep scrollbar untouched
        if (dirtyBot <= dirtyTop) {
            _listPrevPillY = hy;
            return;
        }
    }

    const bool isLilyScan = (_screen == Screen::LILY_SCAN);
    const uint16_t listBg     = isLilyScan ? LILY_BG : COL_BG;
    const uint16_t listSel    = isLilyScan ? LILY_SEL_BG : COL_SEL;
    const uint16_t listAccent = isLilyScan ? LILY_SEL_BORDER : COL_ACC;

    // Clear ONLY the dirty band (never fillScreen!)
    _g->fillRect(0, dirtyTop, dirtyW, dirtyBot - dirtyTop, listBg);
    _g->setClipRect(0, dirtyTop, dirtyW, dirtyBot - dirtyTop);

    // 1. Draw unselected card outlines on LILY_SCAN, then gliding selection pill
    if (isLilyScan) {
        int f0 = max(0, (int)floorf(curScr));
        int l0 = min(total - 1, (int)ceilf(curScr) + vis);
        for (int idx = f0; idx <= l0; ++idx) {
            int cy = y0 + (int)roundf(((float)idx - curScr) * (float)rh);
            if (cy + 38 <= dirtyTop || cy >= dirtyBot) continue;
            _g->fillRoundRect(6, cy, TFT_WIDTH - 16, 36, 8, LILY_CARD_BG);
            _g->drawRoundRect(6, cy, TFT_WIDTH - 16, 36, 8, LILY_CARD_BORDER);
        }
    }
    _g->fillRoundRect(6, hy, TFT_WIDTH - 16, 36, 8, listSel);
    if (isLilyScan) {
        _g->drawRoundRect(6, hy, TFT_WIDTH - 16, 36, 8, listAccent);
    } else {
        _g->fillRect(6, hy + 6, 3, 24, listAccent);
    }

    // 2. Draw visible rows overlapping dirty band using WRITE-ONLY opaque text (ZERO PSRAM reads!)
    int first = max(0, (int)floorf(curScr));
    int last  = min(total - 1, (int)ceilf(curScr) + vis);
    for (int idx = first; idx <= last; ++idx) {
        int y = y0 + (int)roundf(((float)idx - curScr) * (float)rh);
        if (y + 38 <= dirtyTop || y >= dirtyBot) continue;

        float dist = fabsf((float)idx - curSel);
        float prox = (dist < 1.0f) ? (1.0f - dist) : 0.0f;
        uint8_t pAlpha = (uint8_t)(prox * 255.0f);
        bool selected = (prox >= 0.5f);
        uint16_t titleCol = blend565(isLilyScan ? LILY_TEXT_SUB   : COL_SUB, isLilyScan ? LILY_TEXT_MAIN : COL_WHITE, pAlpha);
        uint16_t subCol   = blend565(isLilyScan ? LILY_TEXT_MUTED : COL_DIM, isLilyScan ? LILY_TEXT_SUB  : COL_SUB,   pAlpha);

        // Exact background color directly behind each text baseline (fast write-only VLW blending!)
        uint16_t rowBaseBg = isLilyScan ? LILY_CARD_BG : listBg;
        uint16_t midBg   = (y + 18 >= hy + 2 && y + 18 < hy + 34) ? listSel : rowBaseBg;
        uint16_t titleBg = (y + 10 >= hy + 2 && y + 10 < hy + 34) ? listSel : rowBaseBg;
        uint16_t chanBg  = (y + 27 >= hy + 2 && y + 27 < hy + 34) ? listSel : rowBaseBg;

        if (_screen == Screen::SUGGESTIONS) {
            _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
            drawGridIcon("search", 24, y + 18, titleCol);
            drawMixedText(_g, _suggestItems[idx], 44, y + 18, titleCol, midBg, TFT_WIDTH - 58, false, false);
        } else if (_screen == Screen::TOPICS) {
            _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
            drawGridIcon("tag", 24, y + 18, titleCol);
            _g->setFont(fontSmall());
            _g->setTextDatum(ML_DATUM);
            _g->setTextColor(titleCol, midBg);
            _g->drawString(fitWidth(_g, String(QUICK_TOPICS[idx]), TFT_WIDTH - 58), 44, y + 18);
        } else if (_screen == Screen::GAMES_MENU) {
            GameId gid = (GameId)idx;
            _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : COL_PANEL);
            drawGridIcon("game", 26, y + 18, titleCol);
            _g->setFont(fontSmall());
            uint32_t best = _games.getBestScore(gid);
            int rightEdge = TFT_WIDTH - 16;
            if (best > 0) {
                char bbuf[16];
                snprintf(bbuf, sizeof(bbuf), "Cao %lu", (unsigned long)best);
                int bw = _g->textWidth(bbuf) + 12;
                int bx = TFT_WIDTH - 14 - bw;
                uint16_t pbg = selected ? COL_ACC : COL_PANEL;
                _g->fillRoundRect(bx, y + 8, bw, 20, 10, pbg);
                _g->setTextDatum(MC_DATUM);
                _g->setTextColor(selected ? COL_BG : COL_GOLD, pbg);
                _g->drawString(bbuf, bx + bw / 2, y + 18);
                rightEdge = bx - 6;
            }
            int maxTxtW = max(60, rightEdge - 46);
            _g->setTextDatum(ML_DATUM);
            _g->setTextColor(titleCol, titleBg);
            _g->drawString(fitWidth(_g, String(MiniGames::getGameTitle(gid)), maxTxtW), 46, y + 11);
            _g->setTextColor(subCol, chanBg);
            _g->drawString(fitWidth(_g, String(MiniGames::getGameSubtitle(gid)), maxTxtW), 46, y + 27);
        } else if (_screen == Screen::PC_APPS) {
            const PcAppItem& a = _pcApps[idx];
            bool isUrl = (a.kind == "url");
            _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : (a.running ? 0x0A42 : COL_PANEL));
            drawGridIcon(isUrl ? "web" : "pc", 26, y + 18, a.running ? COL_GREEN : titleCol);
            if (!isUrl) {
                _g->fillCircle(35, y + 9, 4, selected ? COL_SEL : COL_BG);
                _g->fillCircle(35, y + 9, 3, a.running ? COL_GREEN : COL_DIM);
            }

            String pillTxt = isUrl ? "Web" : (a.running ? "Đang mở" : "Đã đóng");
            _g->setFont(fontSmall());
            int pw = _g->textWidth(pillTxt) + 14;
            int px = TFT_WIDTH - 14 - pw;
            uint16_t pbg = a.running ? COL_GREEN : (selected ? COL_ACC : COL_PANEL);
            uint16_t pfg = (a.running || selected) ? COL_BG : COL_SUB;
            _g->fillRoundRect(px, y + 8, pw, 20, 10, pbg);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(pfg, pbg);
            _g->drawString(pillTxt, px + pw / 2, y + 18);

            int maxNameW = px - 52;
            drawCachedListText(_g, a.name, a.fitName, a.fitNameMaxPx, a.nameHasCjk,
                               46, y + 11, titleCol, titleBg, maxNameW);
            String subTxt = isUrl ? a.sub : (a.running ? "Đang mở · 2xOK: Đóng" : "Đã đóng · OK: Mở");
            drawCachedListText(_g, subTxt, a.fitSub, a.fitSubMaxPx, a.subHasCjk,
                               46, y + 27, a.running ? COL_GREEN : subCol, chanBg, maxNameW);
        } else if (_screen == Screen::PC_SHORTCUTS) {
            const PcQuickItem& q = _pcQuickList[idx];
            _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : COL_PANEL);
            drawGridIcon("ctrl", 26, y + 18, titleCol);
            _g->setFont(fontSmall());
            String bTxt = fitWidth(_g, q.badge, 76);
            int pw = _g->textWidth(bTxt) + 14;
            int px = TFT_WIDTH - 14 - pw;
            uint16_t pbg = selected ? COL_ACC : COL_PANEL;
            _g->fillRoundRect(px, y + 8, pw, 20, 10, pbg);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(selected ? COL_BG : COL_GOLD, pbg);
            _g->drawString(bTxt, px + pw / 2, y + 18);

            _g->setTextDatum(ML_DATUM);
            _g->setTextColor(titleCol, midBg);
            _g->drawString(fitWidth(_g, q.label, max(60, px - 52)), 46, y + 18);
        } else if (_screen == Screen::SETTINGS) {
            const char* label = "";
            String val = "";
            bool isAction = false;
            getSettingLabelVal(idx, label, val, isAction);
            _g->setFont(fontSmall());
            String pillTxt = isAction ? val : ("< " + val + " >");
            pillTxt = fitWidth(_g, pillTxt, 148);
            int pw = _g->textWidth(pillTxt) + 16;
            int px = TFT_WIDTH - 14 - pw;
            uint16_t pbg = selected ? COL_ACC : COL_PANEL;
            _g->fillRoundRect(px, y + 6, pw, 24, 12, pbg);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(selected ? COL_BG : COL_SUB, pbg);
            _g->drawString(pillTxt, px + pw / 2, y + 18);

            _g->setTextDatum(ML_DATUM);
            _g->setTextColor(titleCol, midBg);
            _g->drawString(fitWidth(_g, String(label), max(60, px - 22)), 16, y + 18);
        } else if (_screen == Screen::LILY_SCAN && _lily) {
            drawLilyScanRowAt(idx, y, titleCol, subCol, titleBg, chanBg, listSel, selected, false);
        } else {
            const VideoItem& it = _listItems[idx];
            int xText = 16;
            int rightLimit = TFT_WIDTH - 16;
            if (_screen == Screen::RADIO) {
                _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
                drawGridIcon("radio", 24, y + 18, titleCol);
                xText = 42;
                if (it.duration.length() > 0) {
                    _g->setFont(fontSmall());
                    String dTxt = fitWidth(_g, it.duration, 76);
                    int dw = _g->textWidth(dTxt) + 12;
                    int dx = TFT_WIDTH - 14 - dw;
                    _g->fillRoundRect(dx, y + 3, dw, 18, 5, COL_RED);
                    _g->setTextDatum(MC_DATUM);
                    _g->setTextColor(COL_WHITE, COL_RED);
                    _g->drawString(dTxt, dx + dw / 2, y + 12);
                    rightLimit = dx - 6;
                }
            } else {
                const int tx = 11, ty = y + 1;
                const uint16_t* thumb = findThumb(it.id);
                uint16_t borderCol = blend565(COL_LINE, COL_ACC, pAlpha);
                if (thumb) {
                    _g->pushImage(tx, ty, THUMB_W, THUMB_H, (const lgfx::swap565_t*)thumb);
                    _g->drawRect(tx, ty, THUMB_W, THUMB_H, borderCol);
                } else {
                    _g->fillRoundRect(tx, ty, THUMB_W, THUMB_H, 5, COL_PANEL);
                    _g->drawRoundRect(tx, ty, THUMB_W, THUMB_H, 5, borderCol);
                    _g->fillTriangle(tx + 28, ty + 12, tx + 28, ty + 24, tx + 39, ty + 18, COL_DIM);
                }
                if (it.duration.length() > 0) {
                    _g->setFont(&fonts::Font0);
                    int dw = _g->textWidth(it.duration) + 6;
                    if (dw > THUMB_W - 4) dw = THUMB_W - 4;
                    int dx = tx + THUMB_W - dw - 2;
                    int dy = ty + THUMB_H - 12;
                    _g->fillRect(dx, dy, dw, 10, COL_BG);
                    _g->setTextDatum(MC_DATUM);
                    _g->setTextColor(COL_WHITE, COL_BG);
                    _g->drawString(it.duration, dx + dw / 2, dy + 5);
                }
                xText = tx + THUMB_W + 8;
                if (_screen == Screen::FAVORITES || it.isFav) {
                    drawGridIcon("star", TFT_WIDTH - 20, y + 12, COL_GOLD);
                    rightLimit = TFT_WIDTH - 32;
                }
            }
            // Write-only cached Vietnamese & CJK text (ZERO PSRAM reads, ZERO binary search!)
            drawCachedListText(_g, it.title, it.fitTitle, it.fitTitleMaxPx, it.titleHasCjk,
                               xText, y + 10, titleCol, titleBg, rightLimit - xText);
            if (it.channel.length() > 0) {
                drawCachedListText(_g, it.channel, it.fitChannel, it.fitChanMaxPx, it.chanHasCjk,
                                   xText, y + 27, subCol, chanBg, TFT_WIDTH - 16 - xText);
            }
        }
    }

    _g->clearClipRect();
    if (scrolling || isFinal) {
        drawScrollbarFloat(34, vis * 40, curScr, vis, total);
    }
    if (hasToast) drawToastOverlay();

    _listPrevPillY = hy;

    // Push ONLY the changed vertical band (contiguous bulk DMA!)
    if (!scrolling && !hasToast) {
        presentRect(0, dirtyTop, TFT_WIDTH, dirtyBot - dirtyTop);
    } else {
        presentRect(0, 29, TFT_WIDTH, TFT_HEIGHT - 29);
    }
}

void DisplayUI::showSuggestions(const String& query, const std::vector<String>& items) {
    if (_screen != Screen::SUGGESTIONS && _screen != Screen::KEYBOARD &&
        !(_screen == Screen::LOADING && _pendingNetScreen == Screen::SUGGESTIONS)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::SUGGESTIONS;
    _suggestQuery = query;
    _suggestItems = items;
    _suggestSel = 0;
    _suggestScroll = 0;
    startListAnim(0, 0, true);
    drawSuggestionsAll();
    present();
}

void DisplayUI::drawSuggestionsAll() {
    _g->fillScreen(COL_BG);
    char cnt[12] = "";
    if (!_suggestItems.empty()) snprintf(cnt, sizeof(cnt), "%d/%d", _suggestSel + 1, (int)_suggestItems.size());
    drawHeader("Gợi ý tìm kiếm", cnt, false, true);

    if (_suggestItems.empty()) {
        drawEmptyState("search", "Chưa có gợi ý", "Thử nhập từ khóa khác");
        return;
    }
    int vis = 5;
    for (int i = 0; i < vis && (_suggestScroll + i) < (int)_suggestItems.size(); ++i) {
        int idx = _suggestScroll + i;
        drawSuggestionRow(idx, idx == _suggestSel);
    }
    drawScrollbar(34, vis * 40, _suggestScroll, vis, (int)_suggestItems.size());
}

void DisplayUI::drawSuggestionRow(int idx, bool selected) {
    int slot = idx - _suggestScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    uint16_t bg = selected ? COL_SEL : COL_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }
    _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
    drawGridIcon("search", 24, y + 18, selected ? COL_WHITE : COL_DIM);

    drawMixedText(_g, _suggestItems[idx], 44, y + 18, selected ? COL_WHITE : COL_SUB, bg, TFT_WIDTH - 58, false);
}

void DisplayUI::showTopics() {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::TOPICS;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _topicSel = 0;
    _topicScroll = 0;
    startListAnim(0, 0, true);
    if (needScrub) scrubLcdRetention();
    drawTopicsAll();
    startScreenSlide(1);
}

void DisplayUI::drawTopicsAll() {
    _g->fillScreen(COL_BG);
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%d/%d", _topicSel + 1, QUICK_TOPIC_COUNT);
    drawHeader("Chủ đề gợi ý", cnt, false, true);

    int vis = 5;
    for (int i = 0; i < vis && (_topicScroll + i) < QUICK_TOPIC_COUNT; ++i) {
        int idx = _topicScroll + i;
        drawTopicRow(idx, idx == _topicSel);
    }
    drawScrollbar(34, vis * 40, _topicScroll, vis, QUICK_TOPIC_COUNT);
}

void DisplayUI::drawTopicRow(int idx, bool selected) {
    int slot = idx - _topicScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    uint16_t bg = selected ? COL_SEL : COL_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }
    _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
    drawGridIcon("tag", 24, y + 18, selected ? COL_WHITE : COL_DIM);

    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(selected ? COL_WHITE : COL_SUB, bg);
    _g->drawString(fitWidth(_g, String(QUICK_TOPICS[idx]), TFT_WIDTH - 58), 44, y + 18);
}

void DisplayUI::showSearchResults(const String& query, const std::vector<VideoItem>& items) {
    if (_screen != Screen::SEARCH_RESULTS &&
        !(_screen == Screen::LOADING && _pendingNetScreen == Screen::SEARCH_RESULTS)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::SEARCH_RESULTS;
    _listTitle = "Tìm: " + query;
    _listItems = items;
    _listSel = 0;
    _listScroll = 0;
    startListAnim(0, 0, true);
    drawListAll();
    startScreenSlide(1);
}

void DisplayUI::showRecommend(const std::vector<VideoItem>& items) {
    if (_screen != Screen::RECOMMEND &&
        !(_screen == Screen::LOADING && _pendingNetScreen == Screen::RECOMMEND)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::RECOMMEND;
    _listTitle = "Đề xuất cho bạn";
    _listItems = items;
    _listSel = 0;
    _listScroll = 0;
    startListAnim(0, 0, true);
    drawListAll();
    startScreenSlide(1);
}

void DisplayUI::showFavorites(const std::vector<VideoItem>& items, const String& toastMsg) {
    bool alreadyFav = (_screen == Screen::FAVORITES);
    if (!alreadyFav && !(_screen == Screen::LOADING && _pendingNetScreen == Screen::FAVORITES)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::FAVORITES;
    _listTitle = "Yêu thích";
    _listItems = items;
    for (auto& it : _listItems) it.isFav = true;
    if (_listSel >= (int)_listItems.size()) _listSel = max(0, (int)_listItems.size() - 1);
    if (_listScroll > _listSel) _listScroll = _listSel;
    if (toastMsg.length() > 0) {
        _toastText = toastMsg;
        _toastExpireMs = millis() + 1400;
    }
    startListAnim(_listSel, _listScroll, true);
    drawListAll();
    drawToastOverlay();
    if (alreadyFav) present();
    else startScreenSlide(1);
}

void DisplayUI::showHistory(const std::vector<VideoItem>& items) {
    if (_screen != Screen::HISTORY &&
        !(_screen == Screen::LOADING && _pendingNetScreen == Screen::HISTORY)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::HISTORY;
    _listTitle = "Lịch sử xem";
    _listItems = items;
    _listSel = 0;
    _listScroll = 0;
    startListAnim(0, 0, true);
    drawListAll();
    startScreenSlide(1);
}

void DisplayUI::showRadio(const std::vector<VideoItem>& items) {
    if (_screen != Screen::RADIO &&
        !(_screen == Screen::LOADING && _pendingNetScreen == Screen::RADIO)) {
        return;
    }
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::RADIO;
    _listTitle = "Radio Trực Tuyến";
    _listItems = items;
    _listSel = 0;
    _listScroll = 0;
    startListAnim(0, 0, true);
    drawListAll();
    startScreenSlide(1);
}

void DisplayUI::drawListAll() {
    _g->fillScreen(COL_BG);
    char cnt[12] = "";
    if (!_listItems.empty()) snprintf(cnt, sizeof(cnt), "%d/%d", _listSel + 1, (int)_listItems.size());
    drawHeader(_listTitle.c_str(), cnt, false, true);

    if (_listItems.empty()) {
        if (_screen == Screen::FAVORITES) drawEmptyState("heart", "Chưa có yêu thích", "Bấm Phải trên video để lưu");
        else if (_screen == Screen::HISTORY) drawEmptyState("clock", "Chưa xem video nào", "Video đã phát sẽ hiện tại đây");
        else if (_screen == Screen::RADIO) drawEmptyState("radio", "Không có đài Radio", "Kiểm tra kết nối server");
        else drawEmptyState("search", "Không có kết quả", "Thử từ khóa khác");
        return;
    }

    int vis = 5;
    for (int i = 0; i < vis && (_listScroll + i) < (int)_listItems.size(); ++i) {
        int idx = _listScroll + i;
        drawListRow(idx, idx == _listSel);
    }
    drawScrollbar(34, vis * 40, _listScroll, vis, (int)_listItems.size());
}

void DisplayUI::drawListRow(int idx, bool selected) {
    int slot = idx - _listScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    const VideoItem& it = _listItems[idx];

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }

    int xText = 16;
    int rightLimit = TFT_WIDTH - 16;

    if (_screen == Screen::RADIO) {
        _g->fillCircle(24, y + 18, 11, selected ? COL_WELL_ACC : COL_PANEL);
        drawGridIcon("radio", 24, y + 18, selected ? COL_WHITE : COL_DIM);
        xText = 42;

        if (it.duration.length() > 0) {
            _g->setFont(fontSmall());
            String dTxt = fitWidth(_g, it.duration, 76);
            int dw = _g->textWidth(dTxt) + 12;
            int dx = TFT_WIDTH - 14 - dw;
            _g->fillSmoothRoundRect(dx, y + 3, dw, 18, 5, COL_RED);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(COL_WHITE, COL_RED);
            _g->drawString(dTxt, dx + dw / 2, y + 12);
            rightLimit = dx - 6;
        }
    } else {
        // 64x36 YouTube preview thumbnail on the left
        const int tx = 11, ty = y + 1;
        const uint16_t* thumb = findThumb(it.id);
        if (thumb) {
            _g->pushImage(tx, ty, THUMB_W, THUMB_H, (const lgfx::swap565_t*)thumb);
            _g->drawRect(tx, ty, THUMB_W, THUMB_H, selected ? COL_ACC : COL_LINE);
        } else {
            _g->fillSmoothRoundRect(tx, ty, THUMB_W, THUMB_H, 5, COL_PANEL);
            _g->drawRoundRect(tx, ty, THUMB_W, THUMB_H, 5, COL_LINE);
            _g->fillTriangle(tx + 28, ty + 12, tx + 28, ty + 24, tx + 39, ty + 18, COL_DIM);
        }

        // Duration pill overlaid at bottom-right of thumbnail
        if (it.duration.length() > 0) {
            _g->setFont(&fonts::Font0);
            int dw = _g->textWidth(it.duration) + 6;
            if (dw > THUMB_W - 4) dw = THUMB_W - 4;
            int dx = tx + THUMB_W - dw - 2;
            int dy = ty + THUMB_H - 12;
            _g->fillRect(dx, dy, dw, 10, COL_BG);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(COL_WHITE, COL_BG);
            _g->drawString(it.duration, dx + dw / 2, dy + 5);
        }

        xText = tx + THUMB_W + 8;

        // Favorite star badge on top-right
        if (_screen == Screen::FAVORITES || it.isFav) {
            drawGridIcon("star", TFT_WIDTH - 20, y + 12, COL_GOLD);
            rightLimit = TFT_WIDTH - 32;
        }
    }

    // Title (Vietnamese + Chinese, pre-fitted & cached for 60 FPS scrolling)
    uint16_t rowBg = selected ? COL_SEL : COL_BG;
    drawCachedListText(_g, it.title, it.fitTitle, it.fitTitleMaxPx, it.titleHasCjk,
                       xText, y + 10, selected ? COL_WHITE : COL_SUB, rowBg, rightLimit - xText);

    // Channel / sub-label (Vietnamese + Chinese)
    if (it.channel.length() > 0) {
        drawCachedListText(_g, it.channel, it.fitChannel, it.fitChanMaxPx, it.chanHasCjk,
                           xText, y + 27, selected ? COL_SUB : COL_DIM, rowBg, TFT_WIDTH - 16 - xText);
    }
}

void DisplayUI::showGamesMenu() {
    bool needScrub = (_screen == Screen::GAME_PLAY) ||
                     (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::GAMES_MENU;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    int n = (int)GameId::COUNT;
    if (_gameSel < 0 || _gameSel >= n) _gameSel = 0;
    if (_gameSel < _gameScroll) _gameScroll = _gameSel;
    if (_gameSel >= _gameScroll + 5) _gameScroll = _gameSel - 4;
    if (_gameScroll > max(0, n - 5)) _gameScroll = max(0, n - 5);
    if (_gameScroll < 0) _gameScroll = 0;
    startListAnim(_gameSel, _gameScroll, true);
    if (needScrub) scrubLcdRetention();
    drawGamesMenuAll();
    startScreenSlide(1);
}

void DisplayUI::drawGamesMenuAll() {
    _g->fillScreen(COL_BG);
    int n = (int)GameId::COUNT;
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%d/%d", _gameSel + 1, n);
    drawHeader("Trò chơi", cnt, false, true);
    const int vis = 5;
    for (int i = 0; i < vis && (_gameScroll + i) < n; ++i) {
        int idx = _gameScroll + i;
        drawGamesMenuRow(idx, idx == _gameSel);
    }
    drawScrollbar(34, vis * 40, _gameScroll, vis, n);
}

void DisplayUI::drawGamesMenuRow(int idx, bool selected) {
    int slot = idx - _gameScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    uint16_t bg = selected ? COL_SEL : COL_BG;
    GameId gid = (GameId)idx;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }
    _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : COL_PANEL);
    drawGridIcon("game", 26, y + 18, selected ? COL_WHITE : COL_DIM);

    uint32_t best = _games.getBestScore(gid);
    int rightEdge = TFT_WIDTH - 16;
    if (best > 0) {
        char bbuf[16];
        snprintf(bbuf, sizeof(bbuf), "Cao %lu", (unsigned long)best);
        int bw = _g->textWidth(bbuf) + 12;
        int bx = TFT_WIDTH - 14 - bw;
        uint16_t pbg = selected ? COL_ACC : COL_PANEL;
        _g->fillSmoothRoundRect(bx, y + 8, bw, 20, 10, pbg);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(selected ? COL_BG : COL_GOLD, pbg);
        _g->drawString(bbuf, bx + bw / 2, y + 18);
        rightEdge = bx - 6;
    }

    int maxTxtW = max(60, rightEdge - 46);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(selected ? COL_WHITE : COL_SUB, bg);
    _g->drawString(fitWidth(_g, String(MiniGames::getGameTitle(gid)), maxTxtW), 46, y + 11);
    _g->setTextColor(selected ? COL_SUB : COL_DIM, bg);
    _g->drawString(fitWidth(_g, String(MiniGames::getGameSubtitle(gid)), maxTxtW), 46, y + 27);
}

// ============================================================================
// PC APP LAUNCHER & PC QUICK SHORTCUTS (Stream Deck Style)
// ============================================================================
void DisplayUI::showPcApps(const std::vector<PcAppItem>& apps) {
    bool already = (_screen == Screen::PC_APPS);
    bool waiting = (_screen == Screen::LOADING && _pendingNetScreen == Screen::PC_APPS);
    _lastPcAppsSyncMs = millis();

    // Never hijack active video, game, clock, or home screens on background updates
    if (!already && !waiting) {
        _pcApps = apps;
        if (_pcAppSel >= (int)_pcApps.size()) _pcAppSel = max(0, (int)_pcApps.size() - 1);
        if (_pcAppScroll > _pcAppSel) _pcAppScroll = _pcAppSel;
        if (_pcAppSel >= _pcAppScroll + 5) _pcAppScroll = _pcAppSel - 4;
        if (_pcAppScroll < 0) _pcAppScroll = 0;
        return;
    }

    if (already) {
        bool sameStruct = (_pcApps.size() == apps.size());
        if (sameStruct) {
            for (size_t i = 0; i < apps.size(); ++i) {
                if (_pcApps[i].id != apps[i].id ||
                    _pcApps[i].name != apps[i].name ||
                    _pcApps[i].sub != apps[i].sub ||
                    _pcApps[i].kind != apps[i].kind) {
                    sameStruct = false;
                    break;
                }
            }
        }

        if (sameStruct) {
            std::vector<int> changedIdx;
            for (size_t i = 0; i < apps.size(); ++i) {
                if (_pcApps[i].running != apps[i].running) {
                    _pcApps[i].running = apps[i].running;
                    _pcApps[i].fitSubMaxPx = 0; // Invalidate cached subtitle
                    changedIdx.push_back((int)i);
                }
            }
            if (changedIdx.empty()) return; // Identical state: zero SPI traffic, zero flicker!

            if (_listAnimating || _slideAnimating) {
                _pcAppsDirty = true;
                return;
            }
            bool hasToast = (_toastText.length() > 0 && !timeReached32(millis(), _toastExpireMs));
            bool anyVisible = false;
            for (int idx : changedIdx) {
                int slot = idx - _pcAppScroll;
                if (slot >= 0 && slot < 5) {
                    anyVisible = true;
                    drawPcAppRow(idx, idx == _pcAppSel);
                    if (!hasToast) {
                        presentRect(0, 34 + slot * 40, TFT_WIDTH - 6, 38);
                    }
                }
            }
            if (anyVisible && hasToast) {
                drawToastOverlay();
                present();
            }
            return;
        }

        // List structure changed (add/delete/rename)
        _pcApps = apps;
        if (_pcAppSel >= (int)_pcApps.size()) _pcAppSel = max(0, (int)_pcApps.size() - 1);
        if (_pcAppScroll > _pcAppSel) _pcAppScroll = _pcAppSel;
        if (_pcAppSel >= _pcAppScroll + 5) _pcAppScroll = _pcAppSel - 4;
        if (_pcAppScroll < 0) _pcAppScroll = 0;
        if (_listAnimating || _slideAnimating) {
            _pcAppsDirty = true;
            return;
        }
        _pcAppsDirty = false;
        drawPcAppsAll();
        drawToastOverlay();
        present();
        return;
    }

    _pcApps = apps;
    if (_pcAppSel >= (int)_pcApps.size()) _pcAppSel = max(0, (int)_pcApps.size() - 1);
    if (_pcAppScroll > _pcAppSel) _pcAppScroll = _pcAppSel;
    if (_pcAppSel >= _pcAppScroll + 5) _pcAppScroll = _pcAppSel - 4;
    if (_pcAppScroll < 0) _pcAppScroll = 0;
    _pcAppsDirty = false;
    _pendingNetScreen = Screen::BOOT;
    _screen = Screen::PC_APPS;
    _screenEnterMs = millis();
    cancelAllAnims();
    startListAnim(_pcAppSel, _pcAppScroll, true);
    drawPcAppsAll();
    drawToastOverlay();
    startScreenSlide(1);
}

void DisplayUI::updatePcQuickList(const std::vector<PcQuickItem>& items) {
    if (items.empty()) return;
    _pcQuickList = items;
    int n = (int)_pcQuickList.size();
    if (_pcCmdSel >= n) _pcCmdSel = max(0, n - 1);
    if (_pcCmdScroll > _pcCmdSel) _pcCmdScroll = _pcCmdSel;
    if (_pcCmdSel >= _pcCmdScroll + 5) _pcCmdScroll = _pcCmdSel - 4;
    if (_pcCmdScroll < 0) _pcCmdScroll = 0;

    if (_screen == Screen::PC_SHORTCUTS) {
        if (_listAnimating || _slideAnimating) {
            _pcQuickDirty = true;
        } else {
            _pcQuickDirty = false;
            drawPcShortcutsAll();
            drawToastOverlay();
            present();
        }
    }
}

void DisplayUI::onPcActionResult(bool ok, const String& msg, const String& id, bool running) {
    if (id.length() > 0) {
        for (auto& a : _pcApps) {
            if (a.id == id) {
                if (a.running != running) {
                    a.running = running;
                    a.fitSubMaxPx = 0;
                }
                break;
            }
        }
    }
    if (_screen == Screen::PLAYER || _screen == Screen::GAME_PLAY) return;
    if (_screen == Screen::PC_APPS) {
        if (_listAnimating || _slideAnimating) _pcAppsDirty = true;
        else drawPcAppsAll();
    }
    String shown = msg.length() > 0 ? msg : (ok ? "Đã thực thi lệnh PC" : "Lỗi điều khiển PC");
    showToast(shown, 1600);
}

void DisplayUI::drawPcAppsAll() {
    _g->fillScreen(COL_BG);
    char cnt[12] = "";
    if (!_pcApps.empty()) snprintf(cnt, sizeof(cnt), "%d/%d", _pcAppSel + 1, (int)_pcApps.size());
    drawHeader("Mở App PC", cnt, false, true);

    if (_pcApps.empty()) {
        drawEmptyState("pc", "Chưa có ứng dụng", "Thêm ứng dụng trên Web Server");
        return;
    }
    int vis = 5;
    for (int i = 0; i < vis && (_pcAppScroll + i) < (int)_pcApps.size(); ++i) {
        int idx = _pcAppScroll + i;
        drawPcAppRow(idx, idx == _pcAppSel);
    }
    drawScrollbar(34, vis * 40, _pcAppScroll, vis, (int)_pcApps.size());
}

void DisplayUI::drawPcAppRow(int idx, bool selected) {
    int slot = idx - _pcAppScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    const PcAppItem& a = _pcApps[idx];
    bool isUrl = (a.kind == "url");
    uint16_t bg = selected ? COL_SEL : COL_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }
    _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : (a.running ? 0x0A42 : COL_PANEL));
    drawGridIcon(isUrl ? "web" : "pc", 26, y + 18, a.running ? COL_GREEN : (selected ? COL_WHITE : COL_DIM));
    if (!isUrl) {
        _g->fillCircle(35, y + 9, 4, bg);
        _g->fillCircle(35, y + 9, 3, a.running ? COL_GREEN : COL_DIM);
    }

    String pillTxt = isUrl ? "Web" : (a.running ? "Đang mở" : "Đã đóng");
    _g->setFont(fontSmall());
    int pw = _g->textWidth(pillTxt) + 14;
    int px = TFT_WIDTH - 14 - pw;
    uint16_t pbg = a.running ? COL_GREEN : (selected ? COL_ACC : COL_PANEL);
    uint16_t pfg = (a.running || selected) ? COL_BG : COL_SUB;
    _g->fillSmoothRoundRect(px, y + 8, pw, 20, 10, pbg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(pfg, pbg);
    _g->drawString(pillTxt, px + pw / 2, y + 18);

    int maxNameW = px - 52;
    drawCachedListText(_g, a.name, a.fitName, a.fitNameMaxPx, a.nameHasCjk,
                       46, y + 11, selected ? COL_WHITE : COL_SUB, bg, maxNameW);
    String subTxt = isUrl ? a.sub : (a.running ? "Đang mở · 2xOK: Đóng" : "Đã đóng · OK: Mở");
    drawCachedListText(_g, subTxt, a.fitSub, a.fitSubMaxPx, a.subHasCjk,
                       46, y + 27, a.running ? COL_GREEN : (selected ? COL_SUB : COL_DIM), bg, maxNameW);
}

void DisplayUI::showPcShortcuts() {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::PC_SHORTCUTS;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    int n = (int)_pcQuickList.size();
    _pcCmdSel = 0;
    _pcCmdScroll = 0;
    if (_pcCmdSel >= n) _pcCmdSel = max(0, n - 1);
    startListAnim(_pcCmdSel, _pcCmdScroll, true);
    if (needScrub) scrubLcdRetention();
    drawPcShortcutsAll();
    startScreenSlide(1);
    if (_net && _net->isConnected()) {
        _net->sendRequestPcQuick();
    }
}

void DisplayUI::drawPcShortcutsAll() {
    _g->fillScreen(COL_BG);
    int n = (int)_pcQuickList.size();
    char cnt[12] = "";
    if (n > 0) snprintf(cnt, sizeof(cnt), "%d/%d", _pcCmdSel + 1, n);
    drawHeader("Phím tắt PC", cnt, false, true);
    if (n == 0) {
        drawEmptyState("ctrl", "Chưa có phím tắt", "Sắp xếp trên Web Server");
        return;
    }
    int vis = 5;
    for (int i = 0; i < vis && (_pcCmdScroll + i) < n; ++i) {
        int idx = _pcCmdScroll + i;
        drawPcShortcutRow(idx, idx == _pcCmdSel);
    }
    drawScrollbar(34, vis * 40, _pcCmdScroll, vis, n);
}

void DisplayUI::drawPcShortcutRow(int idx, bool selected) {
    int slot = idx - _pcCmdScroll;
    if (slot < 0 || slot >= 5 || idx < 0 || idx >= (int)_pcQuickList.size()) return;
    int y = 34 + slot * 40;
    const PcQuickItem& q = _pcQuickList[idx];
    uint16_t bg = selected ? COL_SEL : COL_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }
    _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : COL_PANEL);
    drawGridIcon("ctrl", 26, y + 18, selected ? COL_WHITE : COL_DIM);

    _g->setFont(fontSmall());
    String bTxt = fitWidth(_g, q.badge, 76);
    int pw = _g->textWidth(bTxt) + 14;
    int px = TFT_WIDTH - 14 - pw;
    uint16_t pbg = selected ? COL_ACC : COL_PANEL;
    _g->fillSmoothRoundRect(px, y + 8, pw, 20, 10, pbg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(selected ? COL_BG : COL_GOLD, pbg);
    _g->drawString(bTxt, px + pw / 2, y + 18);

    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(selected ? COL_WHITE : COL_SUB, bg);
    _g->drawString(fitWidth(_g, q.label, max(60, px - 52)), 46, y + 18);
}

// ============================================================================
// SETTINGS SCREEN (Interactive Pills on ESP32)
// ============================================================================
void DisplayUI::showSettings() {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::SETTINGS;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _setSel = 0;
    _setScroll = 0;
    startListAnim(0, 0, true);
    if (needScrub) scrubLcdRetention();
    drawSettingsAll();
    startScreenSlide(1);
}

void DisplayUI::drawSettingsAll() {
    _g->fillScreen(COL_BG);
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%d/%d", _setSel + 1, SETTINGS_COUNT);
    drawHeader("Cài đặt", cnt, false, true);

    int vis = 5;
    for (int i = 0; i < vis && (_setScroll + i) < SETTINGS_COUNT; ++i) {
        int idx = _setScroll + i;
        drawSettingsRow(idx, idx == _setSel);
    }
    drawScrollbar(34, vis * 40, _setScroll, vis, SETTINGS_COUNT);
}

void DisplayUI::getSettingLabelVal(int idx, const char*& label, String& val, bool& isAction) const {
    isAction = false;
    switch (idx) {
        case 0: label = "Chế độ phát";       val = (_cfg.playMode == "music") ? "Nhạc" : "Video"; break;
        case 1: label = "Bước tua";          val = String(_cfg.seekStep) + "s"; break;
        case 2: label = "Tự phát bài kế";    val = _cfg.autoNext ? "Bật" : "Tắt"; break;
        case 3: label = "Cân bằng âm";       val = _cfg.norm ? "Bật" : "Tắt"; break;
        case 4: label = "Bỏ quảng cáo";      val = _cfg.sponsorBlock ? "Bật" : "Tắt"; break;
        case 5: label = "Độ sáng";           val = String((_cfg.brightness * 100) / 255) + "%"; break;
        case 6: label = "Âm lượng";          val = String(_cfg.volume) + "%"; break;
        case 7: label = "Âm thanh (EQ)";     val = AudioDsp::eqModeLabel(_cfg.eqMode); break;
        case 8: label = "Xoay màn hình";     val = (_cfg.rotation == 3) ? "180°" : "0°"; break;
        case 9: {
            static const char* const TK_DEGS[4] = {"0°", "90°", "180°", "270°"};
            label = "Xoay TikTok";
            val = TK_DEGS[_cfg.tiktokRotation & 3];
            break;
        }
        case 10: label = "Thời tiết";         val = _cfg.city; break;
        case 11: label = "Mật khẩu Web";     val = _cfg.webPassOn ? _cfg.webPassword : "Tắt"; break;
        case 12: label = "VCOM màn hình";    val = String(_cfg.vcom); break;
        case 13: label = "Chế độ đêm";       val = _cfg.nightMode ? "Bật (22:30)" : "Tắt"; break;
        case 14: {
            label = "Hẹn giờ ngủ";
            if (_cfg.sleepTimerMin == 0 || _sleepExpireMs == 0) val = "Tắt";
            else {
                int32_t remS = (int32_t)(_sleepExpireMs - millis()) / 1000;
                val = (remS > 60) ? (String((remS + 59) / 60) + "p") : (String(max(1, (int)remS)) + "s");
            }
            break;
        }
        case 15:
            label = "Cài đặt Wi-Fi";
            val = "Mở AP";
            isAction = true;
            break;
        default: label = ""; val = ""; break;
    }
}

void DisplayUI::drawSettingsRow(int idx, bool selected) {
    int slot = idx - _setScroll;
    if (slot < 0 || slot >= 5) return;
    int y = 34 + slot * 40;
    uint16_t bg = selected ? COL_SEL : COL_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, COL_BG);
    if (selected) {
        _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, COL_SEL);
        _g->fillSmoothRoundRect(6, y + 6, 3, 24, 1, COL_ACC);
    }

    const char* label = "";
    String val = "";
    bool isAction = false;
    getSettingLabelVal(idx, label, val, isAction);

    // Value pill on right
    _g->setFont(fontSmall());
    String pillTxt = isAction ? val : ("< " + val + " >");
    pillTxt = fitWidth(_g, pillTxt, 148);
    int pw = _g->textWidth(pillTxt) + 16;
    int px = TFT_WIDTH - 14 - pw;
    uint16_t pbg = selected ? COL_ACC : COL_PANEL;
    _g->fillSmoothRoundRect(px, y + 6, pw, 24, 12, pbg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(selected ? COL_BG : COL_SUB, pbg);
    _g->drawString(pillTxt, px + pw / 2, y + 18);

    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(selected ? COL_WHITE : COL_SUB, bg);
    _g->drawString(fitWidth(_g, String(label), max(60, px - 22)), 16, y + 18);
}

void DisplayUI::adjustSetting(int idx, int dir) {
    _listAnimating = false;
    if (idx == 15) {
        if (_wifiPortalCb) _wifiPortalCb();
        return;
    }
    if (idx == 7) {
        _cfg.eqMode = (uint8_t)((_cfg.eqMode + dir + 4) % 4);
        if (_player) _player->setEqMode(_cfg.eqMode);
        Preferences ep;
        ep.begin("ytplayer", false);
        ep.putUChar("eq_mode", _cfg.eqMode);
        ep.end();
        drawSettingsRow(idx, true);
        int slot = idx - _setScroll;
        presentRect(0, 34 + slot * 40, TFT_WIDTH, 40);
        return;
    }
    if (idx == 13) {
        _cfg.nightMode = !_cfg.nightMode;
        Preferences np;
        np.begin("ytplayer", false);
        np.putBool("night_mode", _cfg.nightMode);
        np.end();
        drawSettingsRow(idx, true);
        int slot = idx - _setScroll;
        presentRect(0, 34 + slot * 40, TFT_WIDTH, 40);
        return;
    }
    if (idx == 14) {
        static const uint8_t SLEEP_MINS[4] = {0, 15, 30, 60};
        int cur = (_cfg.sleepTimerMin == 15) ? 1 : (_cfg.sleepTimerMin == 30) ? 2 : (_cfg.sleepTimerMin == 60) ? 3 : 0;
        cur = (cur + dir + 4) % 4;
        _cfg.sleepTimerMin = SLEEP_MINS[cur];
        if (_cfg.sleepTimerMin > 0) {
            _sleepExpireMs = millis() + (uint32_t)_cfg.sleepTimerMin * 60000UL;
            _sleepStartVol = _player ? _player->getVolume() : _cfg.volume;
            _lastSleepFadeMs = 0;
        } else {
            _sleepExpireMs = 0;
        }
        drawSettingsRow(idx, true);
        int slot = idx - _setScroll;
        presentRect(0, 34 + slot * 40, TFT_WIDTH, 40);
        return;
    }
    if (idx == 12) {
        int v = (int)_cfg.vcom + dir;
        if (v < 8) v = 54;
        if (v > 54) v = 8;
        _cfg.vcom = (uint8_t)v;
        if (_tft) _tft->setVcom(_cfg.vcom);
        Preferences vp;
        vp.begin("ytplayer", false);
        vp.putUChar("vcom_v2", _cfg.vcom);
        vp.end();
        drawSettingsRow(idx, true);
        int slot = idx - _setScroll;
        presentRect(0, 34 + slot * 40, TFT_WIDTH, 40);
        return;
    }

    JsonDocument doc;
    switch (idx) {
        case 0:
            _cfg.playMode = (_cfg.playMode == "music") ? "video" : "music";
            doc["play_mode"] = _cfg.playMode;
            break;
        case 1: {
            static const uint8_t STEPS[3] = {10, 15, 30};
            int cur = (_cfg.seekStep == 15) ? 1 : (_cfg.seekStep == 30) ? 2 : 0;
            cur = (cur + dir + 3) % 3;
            _cfg.seekStep = STEPS[cur];
            doc["seek_step"] = _cfg.seekStep;
            break;
        }
        case 2:
            _cfg.autoNext = !_cfg.autoNext;
            doc["auto_next"] = _cfg.autoNext;
            break;
        case 3:
            _cfg.norm = !_cfg.norm;
            doc["norm"] = _cfg.norm;
            break;
        case 4:
            _cfg.sponsorBlock = !_cfg.sponsorBlock;
            doc["sponsor_block"] = _cfg.sponsorBlock;
            break;
        case 5: {
            int pct = ((_cfg.brightness * 100) / 255);
            pct = ((pct + 5) / 10) * 10 + (dir * 10);
            if (pct > 100) pct = 10;
            if (pct < 10) pct = 100;
            _cfg.brightness = (uint8_t)constrain((pct * 255) / 100, 25, 255);
            _tft->setBrightness(_cfg.brightness);
            {
                Preferences bp;
                bp.begin("ytplayer", false);
                bp.putUChar("bright", _cfg.brightness);
                bp.end();
            }
            doc["brightness"] = _cfg.brightness;
            break;
        }
        case 6: {
            int v = (int)_cfg.volume + dir * 5;
            if (v > 100) v = 0;
            if (v < 0) v = 100;
            _cfg.volume = (uint8_t)v;
            _player->setVolume(_cfg.volume);
            {
                Preferences vp;
                vp.begin("ytplayer", false);
                vp.putUChar("vol", _cfg.volume);
                vp.end();
            }
            doc["volume"] = _cfg.volume;
            break;
        }
        case 8:
            _cfg.rotation = (_cfg.rotation == 3) ? 1 : 3;
            {
                TftLockGuard lock;
                _tft->setRotation(_cfg.rotation);
            }
            {
                Preferences rp;
                rp.begin("ytplayer", false);
                rp.putUChar("rot", _cfg.rotation);
                rp.end();
            }
            doc["rotation"] = _cfg.rotation;
            break;
        case 9:
            _cfg.tiktokRotation = (uint8_t)((_cfg.tiktokRotation + dir + 4) & 3);
            {
                Preferences rp;
                rp.begin("ytplayer", false);
                rp.putUChar("tk_rot", _cfg.tiktokRotation);
                rp.end();
            }
            doc["tiktok_rotation"] = _cfg.tiktokRotation;
            break;
        case 10: {
            int cur = 0;
            for (int i = 0; i < CITY_COUNT; ++i) {
                if (_cfg.city == CITY_LIST[i]) { cur = i; break; }
            }
            cur = (cur + dir + CITY_COUNT) % CITY_COUNT;
            _cfg.city = CITY_LIST[cur];
            _lastWeatherReqMs = 0;
            doc["city"] = _cfg.city;
            break;
        }
        case 11:
            _cfg.webPassOn = !_cfg.webPassOn;
            doc["web_pass_on"] = _cfg.webPassOn;
            break;
    }

    String patch;
    serializeJson(doc, patch);
    if (_net && _net->isConnected()) {
        _net->sendSettingUpdate(patch);
    }

    if (idx == 8) {
        drawSettingsAll();
        present();
    } else {
        drawSettingsRow(idx, true);
        int slot = idx - _setScroll;
        presentRect(0, 34 + slot * 40, TFT_WIDTH, 40);
    }
}

// ============================================================================
// LILYGO T-DISPLAY-S3 SCANNER & HYBRID NATIVE 320x240 FLASHCARD UI
// ============================================================================
static void drawDpadArrow(lgfx::LGFXBase* g, int cx, int cy, char dir, uint16_t col) {
    if (!g) return;
    if (dir == 'L')      g->fillTriangle(cx - 3, cy, cx + 3, cy - 4, cx + 3, cy + 4, col);
    else if (dir == 'R') g->fillTriangle(cx + 3, cy, cx - 3, cy - 4, cx - 3, cy + 4, col);
    else if (dir == 'U') g->fillTriangle(cx, cy - 4, cx - 4, cy + 3, cx + 4, cy + 3, col);
    else if (dir == 'D') g->fillTriangle(cx, cy + 4, cx - 4, cy - 3, cx + 4, cy - 3, col);
}

static void drawSpeakerIcon(lgfx::LGFXBase* g, int x, int yMid, bool on, uint16_t col) {
    if (!g) return;
    g->fillRect(x, yMid - 2, 3, 5, col);
    g->fillTriangle(x + 2, yMid - 2, x + 6, yMid - 5, x + 6, yMid + 5, col);
    g->fillTriangle(x + 2, yMid + 2, x + 2, yMid - 2, x + 6, yMid + 5, col);
    if (on) {
        g->drawFastVLine(x + 8, yMid - 2, 5, col);
        g->drawFastVLine(x + 10, yMid - 4, 9, col);
    } else {
        g->drawLine(x + 8, yMid - 3, x + 12, yMid + 2, col);
        g->drawLine(x + 12, yMid - 3, x + 8, yMid + 2, col);
    }
}

static void drawBatteryIcon(lgfx::LGFXBase* g, int x, int yMid, uint8_t pct, bool usb, uint16_t col) {
    if (!g) return;
    const int w = 13, h = 8;
    const int y0 = yMid - 4;
    g->drawRect(x, y0, w, h, col);
    g->fillRect(x + w, yMid - 2, 2, 4, col); // Positive terminal cap
    uint8_t fillPct = usb ? 100 : min<uint8_t>(pct, 100);
    int fw = ((w - 4) * (int)fillPct + 50) / 100;
    if (fillPct > 0 && fw < 1) fw = 1;
    if (fw > 0) {
        g->fillRect(x + 2, y0 + 2, fw, h - 4, col);
    }
}

static void formatIntervalDays(uint16_t days, char* out, size_t outSize) {
    if (days == 0)       snprintf(out, outSize, "<1m");
    else if (days < 30)  snprintf(out, outSize, "%ud", (unsigned)days);
    else if (days < 365) snprintf(out, outSize, "%um", (unsigned)((days + 15) / 30));
    else                 snprintf(out, outSize, "%uy", (unsigned)((days + 180) / 365));
}

int DisplayUI::getLilyScanRowCount() const {
    if (_lilyModePicker) return 2;
    if (!_lily) return 0;
    int c = (int)_lily->getDevices().size();
    if (_lily->getSavedIp().length() > 0) c += 1;
    return c;
}

void DisplayUI::showLilyScan() {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _screen = Screen::LILY_SCAN;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _lilyModePicker = true;
    _lilyScanSel = 0;
    _lilyScanScroll = 0;
    _lilyScanEmptyHintDrawn = false;
    if (_lily) _lily->stopScan();
    _lilyScanLastCnt = 0;
    startListAnim(0, 0, true);
    if (needScrub) scrubLcdRetention();
    drawLilyScanAll();
    startScreenSlide(1);
}

void DisplayUI::drawLilyScanAll() {
    _g->fillScreen(LILY_BG);
    int total = getLilyScanRowCount();
    char cnt[16];
    if (total > 0) snprintf(cnt, sizeof(cnt), "%d/%d", _lilyScanSel + 1, total);
    else           snprintf(cnt, sizeof(cnt), "Quét...");
    drawHeader(_lilyModePicker ? "LilyGO / HSK 1-9" : "Kết nối LilyGO", cnt, false, true);

    if (total == 0) {
        bool waited = (_lily && (millis() - _lily->getScanStartMs() >= 1800UL));
        if (waited) {
            drawEmptyState("search", "Chưa thấy thiết bị LilyGO", "Bật 'Kết nối S3 Mini' trong Cài đặt LilyGO");
        } else {
            drawEmptyState("search", "Đang quét LilyGO trong LAN...", "Vui lòng đợi 1-2 giây");
        }
    } else {
        int vis = 4;
        for (int i = 0; i < vis && (_lilyScanScroll + i) < total; ++i) {
            int idx = _lilyScanScroll + i;
            drawLilyScanRow(idx, idx == _lilyScanSel);
        }
        if (!_lilyModePicker) drawScrollbar(34, vis * 40, _lilyScanScroll, vis, total);
    }

    // Footer bar (y=212..239) using crisp 14px Vietnamese font
    _g->fillRect(0, 212, TFT_WIDTH, 28, LILY_BAR_BOT);
    _g->drawFastHLine(0, 212, TFT_WIDTH, LILY_CARD_BORDER);
    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);

    int x = 14;
    _g->setTextColor(LILY_CYAN, LILY_BAR_BOT);
    _g->drawString(_lilyModePicker ? "OK: Chọn" : "OK: Kết nối", x, 226);
    x += _g->textWidth(_lilyModePicker ? "OK: Chọn" : "OK: Kết nối") + 16;

    if (!_lilyModePicker) {
        drawDpadArrow(_g, x + 4, 226, 'R', LILY_WARM);
        _g->setTextColor(LILY_WARM, LILY_BAR_BOT);
        _g->drawString("Quét lại", x + 11, 226);
    }

    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
    _g->drawString(_lilyModePicker ? "Back: Trang chủ" : "Back: Quay lại", TFT_WIDTH - 14, 226);
}

void DisplayUI::drawLilyScanRowAt(int idx, int y, uint16_t titleCol, uint16_t subCol,
                                  uint16_t titleBg, uint16_t chanBg, uint16_t pillBg, bool selected, bool smooth) {
    if (_lilyModePicker) {
        _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : LILY_BOX_BG);
        drawGridIcon(idx == 0 ? "pc" : "star", 26, y + 18,
                     selected ? LILY_TEXT_MAIN : (idx == 0 ? LILY_GRN : LILY_YEL));
        const char* badge = (idx == 0) ? "LilyGO" : "N16R8";
        _g->setFont(fontSmall());
        int pw = _g->textWidth(badge) + 14;
        int px = TFT_WIDTH - 14 - pw;
        uint16_t pbg = selected ? LILY_CYAN : LILY_BOX_BG;
        uint16_t pfg = selected ? (uint16_t)0x0000 : (idx == 0 ? LILY_GRN : LILY_YEL);
        if (smooth) _g->fillSmoothRoundRect(px, y + 7, pw, 22, 10, pbg);
        else        _g->fillRoundRect(px, y + 7, pw, 22, 10, pbg);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(pfg, pbg);
        _g->drawString(badge, px + pw / 2, y + 18);

        int maxW = px - 52;
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(titleCol, titleBg);
        _g->drawString(fitWidth(_g, String(idx == 0 ? "Ghép nối LilyGO" : "Kho HSK 1-9 (N16R8)"), maxW), 46, y + 11);
        _g->setTextColor(subCol, chanBg);
        String subTxt = (idx == 0)
            ? String("Quét & chiếu màn hình LilyGO T-Display S3")
            : ((_net && _net->hasCompanion())
                ? ("11.504 từ HSK 1-9 • " + _net->getCompanionIp())
                : String("11.504 từ vựng HSK 1-9 (tự tìm N16R8)"));
        _g->drawString(fitWidth(_g, subTxt, maxW), 46, y + 27);
        (void)pillBg;
        return;
    }
    if (!_lily) return;
    bool hasSaved = (_lily->getSavedIp().length() > 0);
    if (hasSaved && idx == 0) {
        _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : LILY_BOX_BG);
        drawGridIcon("star", 26, y + 18, selected ? LILY_TEXT_MAIN : LILY_YEL);
        const char* badge = "1 chạm";
        _g->setFont(fontSmall());
        int pw = _g->textWidth(badge) + 14;
        int px = TFT_WIDTH - 14 - pw;
        int maxW = px - 52;
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(titleCol, titleBg);
        _g->drawString(fitWidth(_g, String("Nối nhanh (IP đã lưu)"), maxW), 46, y + 11);
        _g->setTextColor(subCol, chanBg);
        _g->drawString(fitWidth(_g, _lily->getSavedIp(), maxW), 46, y + 27);
        uint16_t pbg = selected ? LILY_CYAN : LILY_BOX_BG;
        uint16_t pfg = selected ? (uint16_t)0x0000 : LILY_YEL;
        if (smooth) _g->fillSmoothRoundRect(px, y + 7, pw, 22, 10, pbg);
        else        _g->fillRoundRect(px, y + 7, pw, 22, 10, pbg);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(pfg, pbg);
        _g->drawString(badge, px + pw / 2, y + 18);
    } else {
        int devIdx = idx - (hasSaved ? 1 : 0);
        const auto& devs = _lily->getDevices();
        if (devIdx < 0 || devIdx >= (int)devs.size()) return;
        const auto& d = devs[devIdx];
        _g->fillCircle(26, y + 18, 12, selected ? COL_WELL_ACC : LILY_BOX_BG);
        drawGridIcon("pc", 26, y + 18, selected ? LILY_TEXT_MAIN : LILY_GRN);

        char batStr[16];
        if (d.usb) snprintf(batStr, sizeof(batStr), "USB");
        else       snprintf(batStr, sizeof(batStr), "%u%%", (unsigned)d.bat);
        _g->setFont(fontSmall());
        int pw = _g->textWidth(batStr) + 14;
        int px = TFT_WIDTH - 14 - pw;
        uint16_t pbg = selected ? LILY_CYAN : LILY_BOX_BG;
        uint16_t pfg = selected ? (uint16_t)0x0000 : (d.usb ? LILY_CYAN : (d.bat <= 20 ? LILY_RED : LILY_GRN));
        if (smooth) _g->fillSmoothRoundRect(px, y + 7, pw, 22, 10, pbg);
        else        _g->fillRoundRect(px, y + 7, pw, 22, 10, pbg);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(pfg, pbg);
        _g->drawString(batStr, px + pw / 2, y + 18);

        int maxW = px - 52;
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(titleCol, titleBg);
        _g->drawString(fitWidth(_g, d.name, maxW), 46, y + 11);
        _g->setTextColor(subCol, chanBg);
        char subB[48];
        snprintf(subB, sizeof(subB), "%s • %lu thẻ", d.ip.c_str(), (unsigned long)d.cards);
        _g->drawString(fitWidth(_g, String(subB), maxW), 46, y + 27);
    }
    (void)pillBg;
}

void DisplayUI::drawLilyScanRow(int idx, bool selected) {
    if (!_lily) return;
    int slot = idx - _lilyScanScroll;
    if (slot < 0 || slot >= 4) return;
    int y = 34 + slot * 40;
    uint16_t bg = selected ? LILY_SEL_BG : LILY_CARD_BG;

    _g->fillRect(0, y, TFT_WIDTH - 6, 38, LILY_BG);
    _g->fillSmoothRoundRect(6, y, TFT_WIDTH - 16, 36, 8, bg);
    _g->drawRoundRect(6, y, TFT_WIDTH - 16, 36, 8, selected ? LILY_SEL_BORDER : LILY_CARD_BORDER);
    drawLilyScanRowAt(idx, y,
                      selected ? LILY_TEXT_MAIN : LILY_TEXT_SUB,
                      selected ? LILY_TEXT_SUB  : LILY_TEXT_MUTED,
                      bg, bg, LILY_SEL_BG, selected, true);
}

void DisplayUI::showLilyView() {
    _screen = Screen::LILY_VIEW;
    _pendingNetScreen = Screen::BOOT;
    _screenEnterMs = millis();
    cancelAllAnims();
    _lilyHomeScroll = 0;
    _lilyLastToast = "";
    _lilyLastCardId = 0xFFFF;
    _lilyLastScr = "";
    _lilyLastCat = "";
    _lilyHomeTargetSel = 0;
    _lilyLastCatCount = -1;
    _lilyLastScrOff = false;
    _lilyHomeLeftDirty = false;
    _lilyLastGradeDir = 1;
    _lilyLastHint = false;
    _lilyProgFrom = _lilyProgTo = _lilyProgCur = 0.0f;
    _lilyCardGuardMs = millis() + 180UL;
    _lilyVolOsdActive = false;
    scrubLcdRetention();
    drawLilyViewAll();
    startScreenSlide(1);
}

void DisplayUI::drawHanziBitmapCentered(uint16_t cardId, const String& fallbackHz,
                                        int centerX, int topY, uint16_t fgCol, uint16_t bgCol,
                                        int clipX0, int clipY0, int clipX1, int clipY1) {
    int cX0 = max(0, clipX0);
    int cY0 = max(0, clipY0);
    int cX1 = min(TFT_WIDTH, clipX1);
    int cY1 = min(TFT_HEIGHT, clipY1);
    if (cX1 <= cX0 || cY1 <= cY0) return;

    const uint8_t* bmp = nullptr;
    uint16_t bw = 0, bh = 0;
    if (_lily && _lily->getHanziBitmap(cardId, bmp, bw, bh)) {
        int x0 = centerX - (int)bw / 2;
        size_t stride = (bw + 1U) / 2U;

        if (s_uiCanvasReady && _g == &s_uiCanvas) {
            uint16_t lut[16];
            lut[0] = 0;
            for (int n = 1; n < 15; ++n) {
                lut[n] = __builtin_bswap16(blend565(bgCol, fgCol, (uint8_t)(n * 17U)));
            }
            lut[15] = __builtin_bswap16(fgCol);
            uint16_t* fb = (uint16_t*)s_uiCanvas.getBuffer();

            int pyStart = max(0, cY0 - topY);
            int pyEnd   = min((int)bh, cY1 - topY);
            int pxStart = max(0, cX0 - x0);
            int pxEnd   = min((int)bw, cX1 - x0);
            if (pyStart >= pyEnd || pxStart >= pxEnd) return;

            for (int py = pyStart; py < pyEnd; ++py) {
                const uint8_t* row = bmp + (size_t)py * stride;
                uint16_t* dstRow = fb + (size_t)(topY + py) * TFT_WIDTH + x0;
                for (int px = pxStart; px < pxEnd; ++px) {
                    uint8_t n = ((px & 1) == 0) ? (row[px >> 1] >> 4) : (row[px >> 1] & 0x0F);
                    if (n != 0) dstRow[px] = lut[n];
                }
            }
        } else {
            for (uint16_t py = 0; py < bh; ++py) {
                int dy = topY + (int)py;
                if (dy < cY0 || dy >= cY1) continue;
                const uint8_t* row = bmp + (size_t)py * stride;
                for (uint16_t px = 0; px < bw; ++px) {
                    uint8_t n = ((px & 1) == 0) ? (row[px >> 1] >> 4) : (row[px >> 1] & 0x0F);
                    if (n == 0) continue;
                    int dx = x0 + (int)px;
                    if (dx < cX0 || dx >= cX1) continue;
                    uint8_t alpha = (uint8_t)(n * 17U);
                    uint16_t col = (alpha >= 240) ? fgCol : blend565(bgCol, fgCol, alpha);
                    _g->drawPixel(dx, dy, col);
                }
            }
        }
        return;
    }

    if (fallbackHz.length() > 0) {
        _g->setClipRect(cX0, cY0, cX1 - cX0, cY1 - cY0);
        _g->setFont(&fonts::efontCN_16);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(fgCol, bgCol);
        _g->drawString(fallbackHz, centerX, topY + 20);
        _g->clearClipRect();
    }
}

void DisplayUI::drawLilyProgBar(float prog, bool pushNow) {
    _g->fillRect(0, 26, TFT_WIDTH, 3, LILY_BOX_BG);
    if (prog > 0.0f) {
        float clamped = min(prog, 1000.0f);
        int fw = (int)roundf((float)TFT_WIDTH * clamped / 1000.0f);
        if (fw > 0) _g->fillRect(0, 26, fw, 3, LILY_CYAN);
    }
    if (pushNow) {
        presentRect(0, 26, TFT_WIDTH, 3);
    }
}

void DisplayUI::startLilyProgAnim(uint16_t targetProg, bool snap) {
    float tgt = (float)min<uint16_t>(targetProg, 1000U);
    if (snap || !s_uiCanvasReady) {
        _lilyProgFrom = _lilyProgTo = _lilyProgCur = tgt;
        _lilyProgAnim = false;
    } else if (fabsf(tgt - _lilyProgTo) >= 0.5f) {
        _lilyProgFrom = _lilyProgCur;
        _lilyProgTo = tgt;
        _lilyProgAnimT0 = millis() - 16;
        _lilyProgAnim = true;
        _lastAnimFrameMs = 0;
    }
}

void DisplayUI::drawLilyFlashBar(int barW, bool pushNow) {
    _g->fillRect(0, 212, TFT_WIDTH, 2, LILY_BAR_BOT);
    _g->drawFastHLine(0, 212, TFT_WIDTH, LILY_CARD_BORDER);
    if (barW > 0) {
        int w = min(barW, TFT_WIDTH);
        int x0 = (TFT_WIDTH - w) / 2;
        _g->fillRect(x0, 212, w, 2, _lilyFlashCol);
    }
    if (pushNow) {
        presentRect(0, 212, TFT_WIDTH, 3);
    }
}

void DisplayUI::startLilyFlashAnim(uint16_t col) {
    _lilyFlashCol = col;
    _lilyFlashAnimT0 = millis() - 16;
    _lilyFlashAnim = true;
    _lastAnimFrameMs = 0;
    drawLilyFlashBar(TFT_WIDTH, true);
}

void DisplayUI::drawLilyVolHeaderOverlay() {
    uint8_t vol = _player ? _player->getVolume() : _cfg.volume;
    _g->fillRect(0, 0, TFT_WIDTH, 26, LILY_BAR_TOP);

    uint16_t col = (vol > 0) ? LILY_CYAN : LILY_TEXT_MUTED;
    drawSpeakerIcon(_g, 10, 13, vol > 0, col);

    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(LILY_TEXT_MAIN, LILY_BAR_TOP);
    _g->drawString("Âm lượng", 27, 13);

    const int bx = 96, bw = 166, by = 10, bh = 6;
    _g->fillRoundRect(bx, by, bw, bh, 3, LILY_CARD_BG);
    _g->drawRoundRect(bx, by, bw, bh, 3, LILY_CARD_BORDER);
    if (vol > 0) {
        int fw = max(6, (int)roundf(((float)bw * (float)vol) / 100.0f));
        if (fw > bw) fw = bw;
        _g->fillRoundRect(bx, by, fw, bh, 3, LILY_CYAN);
        _g->fillCircle(bx + fw, 13, 4, LILY_TEXT_MAIN);
    }

    char vb[10];
    snprintf(vb, sizeof(vb), "%u%%", (unsigned)vol);
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(col, LILY_BAR_TOP);
    _g->drawString(vb, TFT_WIDTH - 10, 13);
}

void DisplayUI::adjustLilyVolume(int dir) {
    if (!_player) return;
    int v = (int)_player->getVolume();
    if (dir > 0) {
        v = (v < 20) ? min(20, v + 2) : min(100, v + 5);
    } else {
        v = (v <= 20) ? max(0, v - 2) : max(20, v - 5);
    }
    _player->setVolume((uint8_t)v);
    _cfg.volume = (uint8_t)v;
    uint32_t now = millis();
    _lilyVolDirty = true;
    _lilyVolChangedMs = now;
    _lilyVolOsdActive = true;
    _lilyVolOsdUntilMs = now + 1100UL;

    drawLilyVolHeaderOverlay();
    presentRect(0, 0, TFT_WIDTH, 26);
}

static bool isLilyListScr(const String& s) {
    return (s == "home" || s == "quiz_pick" || s == "loop_pick" || s == "reset_pick");
}

void DisplayUI::drawLilyHeader(const LilyState& st, float progOverride) {
    if (_lilyVolOsdActive && (int32_t)(_lilyVolOsdUntilMs - millis()) > 0) {
        drawLilyVolHeaderOverlay();
    } else {
        _g->fillRect(0, 0, TFT_WIDTH, 26, LILY_BAR_TOP);

        // 1. Right group: N16R8 pill (HSK mode) OR [Battery] XX%/USB (LilyGO) -> [Speaker] YY% -> optional bg music ♪
        int rightCur = TFT_WIDTH - 8;
        bool isN16 = (_lily && _lily->isN16R8Mode());
        if (isN16) {
            const int pw = 42;
            _g->fillRoundRect(rightCur - pw, 6, pw, 14, 4, LILY_GRN);
            _g->setFont(&fonts::Font0);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(0x0000, LILY_GRN);
            _g->drawString("N16R8", rightCur - pw / 2, 13);
            rightCur -= (pw + 6);
            _g->setFont(fontSmall());
        } else {
            char batBuf[12];
            uint16_t batCol = LILY_GRN;
            if (st.usb) {
                snprintf(batBuf, sizeof(batBuf), "USB");
                batCol = LILY_CYAN;
            } else {
                snprintf(batBuf, sizeof(batBuf), "%u%%", (unsigned)st.bat);
                if (st.bat <= 20)      batCol = LILY_RED;
                else if (st.bat <= 45) batCol = LILY_YEL;
            }
            _g->setFont(fontSmall());
            int batW = _g->textWidth(batBuf);
            _g->setTextDatum(MR_DATUM);
            _g->setTextColor(batCol, LILY_BAR_TOP);
            _g->drawString(batBuf, rightCur, 13);
            rightCur -= (batW + 3);

            drawBatteryIcon(_g, rightCur - 15, 13, st.bat, st.usb, batCol);
            rightCur -= 22;
        }

        // Live ESP32 speaker volume indicator next to LilyGO battery
        uint8_t curVol = _player ? _player->getVolume() : _cfg.volume;
        char volBuf[8];
        snprintf(volBuf, sizeof(volBuf), "%u%%", (unsigned)curVol);
        uint16_t spkCol = (_lilyAutoTts && curVol > 0) ? LILY_CYAN : LILY_TEXT_MUTED;
        int volW = _g->textWidth(volBuf);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(spkCol, LILY_BAR_TOP);
        _g->drawString(volBuf, rightCur, 13);
        rightCur -= (volW + 3);

        drawSpeakerIcon(_g, rightCur - 12, 13, _lilyAutoTts && curVol > 0, spkCol);
        rightCur -= 18;

        // Background Music indicator (♪)
        if (_player && _player->isPlaying() && _player->isAudioOnly()) {
            uint16_t mc = _player->isPaused() ? LILY_YEL : LILY_GRN;
            _g->fillCircle(rightCur - 5, 16, 2, mc);
            _g->drawFastVLine(rightCur - 3, 9, 7, mc);
            _g->drawLine(rightCur - 3, 9, rightCur + 1, 11, mc);
            rightCur -= 12;
        }

        if (isN16 && st.autoLoop && !isLilyListScr(st.scr) && st.scr != "quiz") {
            const int aw = 34;
            _g->fillRoundRect(rightCur - aw, 6, aw, 14, 4, LILY_CYAN);
            _g->setFont(&fonts::Font0);
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(0x0000, LILY_CYAN);
            _g->drawString("AUTO", rightCur - aw / 2, 13);
            rightCur -= (aw + 4);
            _g->setFont(fontSmall());
        }

        // 2. Left label (matching LilyGO top-left cyan style)
        char leftBuf[48];
        if (!st.valid || st.scr == "empty") {
            snprintf(leftBuf, sizeof(leftBuf), isN16 ? "Kho HSK 1-9" : "Flashcard Tiếng Trung");
        } else if (st.scr == "home") {
            snprintf(leftBuf, sizeof(leftBuf), isN16 ? "Kho HSK 1-9" : "Flashcard Tiếng Trung");
        } else if (st.scr == "quiz_pick") {
            snprintf(leftBuf, sizeof(leftBuf), "Quiz · Chọn cấp HSK");
        } else if (st.scr == "loop_pick") {
            snprintf(leftBuf, sizeof(leftBuf), "Nghe · Chọn cấp HSK");
        } else if (st.scr == "reset_pick") {
            snprintf(leftBuf, sizeof(leftBuf), "Reset · Chọn cấp HSK");
        } else if (st.scr == "quiz") {
            snprintf(leftBuf, sizeof(leftBuf), "Quiz · %u điểm", (unsigned)st.quizScore);
        } else {
            snprintf(leftBuf, sizeof(leftBuf), "Ôn: %u | Mới: %u", (unsigned)st.due, (unsigned)st.newLeft);
        }
        _g->setFont(fontSmall());
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(LILY_CYAN, LILY_BAR_TOP);
        int leftW = _g->textWidth(leftBuf);
        int maxLeftW = rightCur - 16;
        if (leftW > maxLeftW && maxLeftW > 40) {
            _g->drawString(fitWidth(_g, String(leftBuf), maxLeftW), 8, 13);
            leftW = maxLeftW;
        } else {
            _g->drawString(leftBuf, 8, 13);
        }

        // 3. Center label (deck index on list screens, active category on study)
        String centerStr;
        if (st.valid && isLilyListScr(st.scr) && !st.cats.empty()) {
            centerStr = String(st.sel + 1) + " / " + String(st.cats.size());
        } else if (st.valid && !isLilyListScr(st.scr)) {
            centerStr = (st.cat.length() > 0) ? st.cat : String("Tất cả");
        }
        int centerMax = rightCur - (14 + leftW) - 8;
        if (centerStr.length() > 0 && centerMax >= 28) {
            _g->setTextDatum(MR_DATUM);
            _g->setTextColor(LILY_TEXT_MUTED, LILY_BAR_TOP);
            _g->drawString(fitWidth(_g, centerStr, centerMax), rightCur - 2, 13);
        }
    }

    // 4. Progress bar (y=26..28, height 3px)
    float progVal = (progOverride >= 0.0f) ? progOverride : (st.valid ? (float)((st.scr == "done") ? 1000 : st.prog) : 0.0f);
    drawLilyProgBar(progVal, false);
}

void DisplayUI::drawLilyBottomBar(const LilyState& st, int flashW) {
    _g->fillRect(0, 212, TFT_WIDTH, 28, LILY_BAR_BOT);
    int fw = flashW;
    if (fw < 0) {
        if (_lilyFlashAnim) {
            float t = (float)(millis() - _lilyFlashAnimT0) / 260.0f;
            float e = easeOutQuart(t);
            fw = max(0, (int)roundf((float)TFT_WIDTH * (1.0f - e)));
        } else {
            fw = 0;
        }
    }
    drawLilyFlashBar(fw, false);

    _g->setFont(fontSmall());
    _g->setTextDatum(ML_DATUM);
    const int yMid = 226;

    auto drawArrowItem = [&](int& x, char dir, const char* lbl, uint16_t col, int gap = 12) {
        drawDpadArrow(_g, x + 4, yMid, dir, col);
        _g->setTextColor(col, LILY_BAR_BOT);
        _g->drawString(lbl, x + 11, yMid);
        x += 11 + _g->textWidth(lbl) + gap;
    };

    auto drawVolPair = [&](int& x, int gap = 10) {
        drawDpadArrow(_g, x + 4, yMid, 'U', LILY_TEXT_SUB);
        drawDpadArrow(_g, x + 12, yMid, 'D', LILY_TEXT_SUB);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Âm", x + 19, yMid);
        x += 19 + _g->textWidth("Âm") + gap;
    };

    if (!st.valid || st.scr == "empty") {
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Back: Ngắt kết nối", TFT_WIDTH / 2, yMid);
        return;
    }

    if (st.scr == "home") {
        bool isN16 = (_lily && _lily->isN16R8Mode());
        int x = 10;
        drawDpadArrow(_g, x + 4, yMid, 'U', LILY_TEXT_SUB);
        drawDpadArrow(_g, x + 12, yMid, 'D', LILY_TEXT_SUB);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Chọn", x + 19, yMid);
        x += 19 + _g->textWidth("Chọn") + 12;

        drawArrowItem(x, 'L', isN16 ? "Tích" : "Màn", isN16 ? LILY_GRN : LILY_CYAN, 12);
        drawArrowItem(x, 'R', _lilyAutoTts ? "TTS:Bật" : "TTS:Tắt", LILY_WARM, 10);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_GRN, LILY_BAR_BOT);
        _g->drawString("OK: Học", TFT_WIDTH - 10, yMid);
    } else if (st.scr == "quiz_pick" || st.scr == "loop_pick" || st.scr == "reset_pick") {
        bool isRst = (st.scr == "reset_pick");
        int x = 10;
        drawDpadArrow(_g, x + 4, yMid, 'U', LILY_TEXT_SUB);
        drawDpadArrow(_g, x + 12, yMid, 'D', LILY_TEXT_SUB);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Cấp", x + 19, yMid);
        x += 19 + _g->textWidth("Cấp") + 12;
        if (!isRst) drawArrowItem(x, 'L', "Tích", LILY_GRN, 12);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Back:Sảnh", x, yMid);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(isRst ? LILY_RED : ((st.scr == "quiz_pick") ? LILY_WARM : LILY_CYAN), LILY_BAR_BOT);
        _g->drawString(isRst ? "OK: Reset (x2)" : "OK: Bắt đầu", TFT_WIDTH - 10, yMid);
    } else if (st.scr == "front") {
        int x = 10;
        drawArrowItem(x, 'L', "Pinyin", LILY_CYAN, 12);
        drawArrowItem(x, 'R', "Đọc", LILY_WARM, 12);
        drawVolPair(x, 10);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_TEXT_MAIN, LILY_BAR_BOT);
        _g->drawString("OK: Lật thẻ", TFT_WIDTH - 10, yMid);
    } else if (st.scr == "back") {
        char gBuf[12], okGood[24];
        formatIntervalDays(st.goodDays, gBuf, sizeof(gBuf));
        snprintf(okGood, sizeof(okGood), "Nhớ(%s)", gBuf);

        int x = 8;
        drawArrowItem(x, 'L', "Quên", LILY_RED, 10);
        drawArrowItem(x, 'R', okGood, LILY_GRN, 10);
        drawVolPair(x, 8);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor((st.exZh.length() > 0) ? LILY_CYAN : LILY_WARM, LILY_BAR_BOT);
        _g->drawString((st.exZh.length() > 0) ? "OK:VD" : "OK:Đọc", TFT_WIDTH - 8, yMid);
    } else if (st.scr == "example") {
        int x = 8;
        drawArrowItem(x, 'L', "Quên", LILY_RED, 10);
        drawArrowItem(x, 'R', "Nhớ", LILY_GRN, 10);
        drawVolPair(x, 10);
        _g->setTextColor(LILY_TEXT_SUB, LILY_BAR_BOT);
        _g->drawString("Back:Đóng", x, yMid);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_WARM, LILY_BAR_BOT);
        _g->drawString("OK:Đọc", TFT_WIDTH - 8, yMid);
    } else if (st.scr == "quiz") {
        int qx = 12;
        static const char kNavArrows[4] = {'U', 'D', 'L', 'R'};
        for (int ai = 0; ai < 4; ++ai) {
            drawDpadArrow(_g, qx, yMid, kNavArrows[ai], LILY_WARM);
            qx += 10;
        }
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(LILY_WARM, LILY_BAR_BOT);
        _g->drawString(": Chọn", qx + 2, yMid);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_CYAN, LILY_BAR_BOT);
        _g->drawString("OK:Đọc | Back:Sảnh", TFT_WIDTH - 10, yMid);
    } else if (st.scr == "done") {
        int x = 10;
        drawArrowItem(x, 'L', "Back:Sảnh", LILY_TEXT_SUB, 12);
        drawVolPair(x, 10);

        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_GRN, LILY_BAR_BOT);
        _g->drawString("OK: Học +10 từ", TFT_WIDTH - 10, yMid);
    }
}

void DisplayUI::drawLilyHomeLeftSummary(const LilyState& st, const LilyCatItem* selCat) {
    bool isN16 = (_lily && _lily->isN16R8Mode());
    bool isQuizPick = (st.scr == "quiz_pick");
    bool isLoopPick = (st.scr == "loop_pick");
    bool isResetPick = (st.scr == "reset_pick");
    uint16_t modeAcc = isResetPick ? LILY_RED : (isQuizPick ? LILY_WARM : (isLoopPick ? LILY_CYAN : (isN16 ? LILY_GRN : LILY_CYAN)));
    uint16_t bCol = (isN16 || isQuizPick || isLoopPick || isResetPick) ? blend565(LILY_CARD_BORDER, modeAcc, 120) : LILY_CARD_BORDER;
    _g->fillSmoothRoundRect(6, 34, 112, 174, 8, LILY_CARD_BG);
    _g->drawRoundRect(6, 34, 112, 174, 8, bCol);

    _g->setFont(fontSmall());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(modeAcc, LILY_CARD_BG);
    _g->drawString(fitWidth(_g, String(isResetPick ? "RESET SRS" : (isQuizPick ? "CẤP ĐỘ QUIZ" : (isLoopPick ? "CẤP ĐỘ NGHE" : (isN16 ? "ANKI HSK 1-9" : "SẢNH CHÍNH")))), 102), 62, 48);

    _g->setTextColor(LILY_TEXT_MAIN, LILY_CARD_BG);
    String selName = selCat ? selCat->name : st.cat;
    _g->drawString(fitWidth(_g, selName, 100), 62, 72);

    uint32_t tot = selCat ? selCat->tot : st.total;
    uint32_t due = selCat ? selCat->due : st.due;
    char t1[24], t2[24];
    snprintf(t1, sizeof(t1), "%lu từ", (unsigned long)tot);
    snprintf(t2, sizeof(t2), isResetPick ? "Thuộc: %lu" : "Còn ôn: %lu", (unsigned long)due);
    _g->setTextColor(isResetPick ? LILY_TEXT_SUB : LILY_WARM, LILY_CARD_BG);
    _g->drawString(t1, 62, 95);
    _g->setTextColor(isResetPick ? LILY_RED : LILY_WARM, LILY_CARD_BG);
    _g->drawString(fitWidth(_g, String(t2), 102), 62, 113);

    if (isResetPick) {
        _g->drawFastHLine(14, 132, 96, LILY_CARD_BORDER);
        _g->setTextColor(LILY_TEXT_SUB, LILY_CARD_BG);
        _g->drawString(fitWidth(_g, String("Xóa tiến độ SRS"), 102), 62, 148);
        _g->fillSmoothRoundRect(12, 168, 100, 26, 6, blend565(LILY_CARD_BG, LILY_RED, 60));
        _g->drawRoundRect(12, 168, 100, 26, 6, LILY_RED);
        _g->setTextColor(LILY_TEXT_MAIN, blend565(LILY_CARD_BG, LILY_RED, 60));
        _g->drawString("OK x2: Reset", 62, 181);
        return;
    }

    if (isN16) {
        uint32_t done = (tot >= due) ? (tot - due) : 0;
        uint32_t pct = (tot > 0) ? (done * 100UL / tot) : 0;
        _g->fillRoundRect(16, 128, 92, 7, 3, LILY_BOX_BG);
        int fw = (int)(pct * 92UL / 100UL);
        if (fw > 0) _g->fillRoundRect(16, 128, fw, 7, 3, LILY_GRN);
        char pBuf[24];
        snprintf(pBuf, sizeof(pBuf), "Thuộc: %lu%%", (unsigned long)pct);
        _g->setTextColor(LILY_GRN, LILY_CARD_BG);
        _g->drawString(pBuf, 62, 150);

        _g->fillSmoothRoundRect(14, 170, 96, 24, 6, LILY_BOX_BG);
        _g->drawRoundRect(14, 170, 96, 24, 6, _lilyAutoTts ? LILY_GRN : LILY_CARD_BORDER);
        _g->setTextColor(_lilyAutoTts ? LILY_GRN : LILY_TEXT_SUB, LILY_BOX_BG);
        _g->drawString(_lilyAutoTts ? "TTS: Bật" : "TTS: Tắt", 62, 182);
    } else {
        _g->drawFastHLine(14, 136, 96, LILY_CARD_BORDER);
        char revB[24];
        snprintf(revB, sizeof(revB), "Đã ôn: %u", (unsigned)st.revToday);
        _g->setTextColor(LILY_GRN, LILY_CARD_BG);
        _g->drawString(revB, 62, 152);

        _g->fillSmoothRoundRect(14, 172, 96, 22, 6, LILY_BOX_BG);
        _g->drawRoundRect(14, 172, 96, 22, 6, LILY_CARD_BORDER);
        _g->setTextColor(st.scrOff ? LILY_GRN : LILY_CYAN, LILY_BOX_BG);
        _g->drawString(st.scrOff ? "Lily: Tắt màn" : "Lily: Sáng", 62, 183);
    }
}

void DisplayUI::startLilyHomeAnim(const LilyState& st, bool snap, bool fastRepeat) {
    int n = (int)st.cats.size();
    int sel = (n > 0) ? min((int)st.sel, n - 1) : 0;
    const int vis = 5;
    if (n <= vis) {
        _lilyHomeScroll = 0;
    } else {
        if (sel < _lilyHomeScroll) _lilyHomeScroll = sel;
        if (sel >= _lilyHomeScroll + vis) _lilyHomeScroll = sel - (vis - 1);
        if (_lilyHomeScroll > n - vis) _lilyHomeScroll = n - vis;
        if (_lilyHomeScroll < 0) _lilyHomeScroll = 0;
    }
    _lilyHomeTargetSel = sel;
    _lilyLastCatCount = n;
    _lilyHomeLeftDirty = true;

    if (snap || !s_uiCanvasReady || n == 0) {
        _lilySelFrom = _lilySelTo = _lilySelCur = (float)sel;
        _lilyScrFrom = _lilyScrTo = _lilyScrCur = (float)_lilyHomeScroll;
        _lilyPrevPillY = 35 + (sel - _lilyHomeScroll) * 34;
        _lilyHomeAnim = false;
    } else {
        float dSel = (float)sel - _lilySelCur;
        if (fabsf(dSel) > 5.0f) {
            float dir = (dSel > 0.0f) ? 1.0f : -1.0f;
            _lilySelFrom = (float)sel - dir * 1.25f;
            _lilyScrFrom = (float)_lilyHomeScroll - dir * 1.25f;
            if (_lilyScrFrom < 0.0f) _lilyScrFrom = 0.0f;
            _lilySelCur = _lilySelFrom;
            _lilyScrCur = _lilyScrFrom;
        } else {
            _lilySelFrom = _lilySelCur;
            _lilyScrFrom = _lilyScrCur;
        }
        _lilySelTo = (float)sel;
        _lilyScrTo = (float)_lilyHomeScroll;
        _lilyHomeAnimDurMs = fastRepeat ? 80UL : 115UL;
        _lilyHomeAnimT0 = millis() - 16;
        _lilyHomeAnim = true;
        _lastAnimFrameMs = 0;
    }
}

void DisplayUI::drawLilyHomeFrame(const LilyState& st, float curSel, float curScr, bool fullPush) {
    int n = (int)st.cats.size();
    int sel = (n > 0) ? min((int)st.sel, n - 1) : 0;
    const int vis = 5;
    const int rowH = 34;
    const int y0 = 35;

    if (fullPush) {
        drawLilyHeader(st, _lilyProgAnim ? _lilyProgCur : -1.0f);
        const LilyCatItem* selCat = (sel >= 0 && sel < n) ? &st.cats[sel] : nullptr;
        drawLilyHomeLeftSummary(st, selCat);
        _lilyHomeLeftDirty = false;
    } else if (_lilyHomeLeftDirty) {
        _lilyHomeLeftDirty = false;
        drawLilyHeader(st, _lilyProgAnim ? _lilyProgCur : -1.0f);
        presentRect(0, 0, TFT_WIDTH, 26);
        const LilyCatItem* selCat = (sel >= 0 && sel < n) ? &st.cats[sel] : nullptr;
        drawLilyHomeLeftSummary(st, selCat);
        presentRect(6, 34, 112, 174);
    }

    int hy = y0 + (int)roundf((curSel - curScr) * (float)rowH);
    bool scrolling = (fabsf(_lilyScrFrom - _lilyScrTo) > 0.001f);
    bool hasToast = (_toastText.length() > 0 && !timeReached32(millis(), _toastExpireMs));

    int dirtyTop = 34;
    int dirtyBot = 208;
    int dirtyX = 122;
    int dirtyW = 198;
    if (!fullPush && !scrolling && !hasToast) {
        dirtyTop = max(34, min(_lilyPrevPillY, hy) - 2);
        dirtyBot = min(208, max(_lilyPrevPillY, hy) + 32);
        dirtyW = 188; // Leave scrollbar at x=313 for separate 3px-wide push
        if (dirtyBot <= dirtyTop) {
            _lilyPrevPillY = hy;
            return;
        }
    }

    _g->fillRect(dirtyX, dirtyTop, dirtyW, dirtyBot - dirtyTop, LILY_BG);
    _g->setClipRect(dirtyX, dirtyTop, dirtyW, dirtyBot - dirtyTop);

    bool isResetPick = (st.scr == "reset_pick");
    if (n > 0) {
        bool isN16P = (_lily && _lily->isN16R8Mode());
        uint16_t pBorder = isResetPick ? LILY_RED : (isN16P ? blend565(LILY_SEL_BORDER, LILY_GRN, 130) : LILY_SEL_BORDER);
        _g->fillRoundRect(124, hy, 184, 30, 6, LILY_SEL_BG);
        _g->drawRoundRect(124, hy, 184, 30, 6, pBorder);
    }

    bool isN16List = (_lily && _lily->isN16R8Mode());
    int first = max(0, (int)floorf(curScr));
    int last  = min(n - 1, (int)ceilf(curScr) + vis);
    for (int idx = first; idx <= last; ++idx) {
        int y = y0 + (int)roundf(((float)idx - curScr) * (float)rowH);
        if (y + 30 <= dirtyTop || y >= dirtyBot) continue;

        float dist = fabsf((float)idx - curSel);
        float prox = (dist < 1.0f) ? (1.0f - dist) : 0.0f;
        uint8_t pAlpha = (uint8_t)(prox * 255.0f);
        bool selected = (prox >= 0.5f);
        uint16_t rowBg = (y + 15 >= hy + 2 && y + 15 < hy + 28) ? LILY_SEL_BG : LILY_BG;

        const auto& c = st.cats[idx];
        bool isPickMode = (st.scr == "quiz_pick" || st.scr == "loop_pick" || st.scr == "reset_pick");
        bool isSpecialRow = !isPickMode && isN16List && (idx >= 8);
        char badge[20];
        if (isSpecialRow) {
            snprintf(badge, sizeof(badge), (idx == 8) ? "QUIZ" : (idx == 9) ? "LOOP" : "RST");
        } else if (st.scr == "reset_pick") {
            snprintf(badge, sizeof(badge), "%u", (unsigned)c.due);
        } else if (isPickMode) {
            snprintf(badge, sizeof(badge), "%u", (unsigned)c.tot);
        } else if (isN16List) {
            if (c.due >= 1000) snprintf(badge, sizeof(badge), "%.1fk", (float)c.due / 1000.0f);
            else if (c.due > 0) snprintf(badge, sizeof(badge), "%u", (unsigned)c.due);
            else snprintf(badge, sizeof(badge), "Xong");
        } else {
            if (c.due > 0) snprintf(badge, sizeof(badge), "Ôn:%u", (unsigned)c.due);
            else           snprintf(badge, sizeof(badge), "%u", (unsigned)c.tot);
        }

        _g->setFont(fontSmall());
        int bw = _g->textWidth(badge);
        uint16_t rawBadgeCol = isSpecialRow
            ? ((idx == 8) ? LILY_WARM : (idx == 9) ? LILY_CYAN : LILY_RED)
            : (st.scr == "reset_pick")
                ? ((c.due > 0) ? LILY_RED : LILY_TEXT_MUTED)
                : (c.due > 0 ? LILY_WARM : LILY_GRN);
        uint16_t badgeCol = blend565(rawBadgeCol, LILY_TEXT_MAIN, pAlpha);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(badgeCol, rowBg);
        _g->drawString(badge, 301, y + 15);

        bool isAct = !isSpecialRow && !isResetPick && ((c.name == st.cat) || (idx == 0 && (st.cat == "Tất cả" || st.cat.length() == 0)));
        int nameX = 132;
        if (isN16List && !isSpecialRow && !isResetPick) {
            int bx = 129, by = y + 9;
            if (isAct) {
                _g->fillRoundRect(bx, by, 12, 12, 3, LILY_GRN);
                _g->drawLine(bx + 3, by + 6, bx + 5, by + 9, 0x0000);
                _g->drawLine(bx + 5, by + 9, bx + 9, by + 3, 0x0000);
                _g->drawLine(bx + 3, by + 7, bx + 5, by + 10, 0x0000);
                _g->drawLine(bx + 5, by + 10, bx + 9, by + 4, 0x0000);
            } else {
                _g->fillRoundRect(bx, by, 12, 12, 3, LILY_CARD_BG);
                _g->drawRoundRect(bx, by, 12, 12, 3, LILY_TEXT_MUTED);
            }
            nameX = 146;
        } else if (!isN16List && isAct) {
            int cx = 131, cy = y + 15;
            _g->drawLine(cx, cy, cx + 3, cy + 3, LILY_GRN);
            _g->drawLine(cx + 3, cy + 3, cx + 8, cy - 3, LILY_GRN);
            _g->drawLine(cx, cy + 1, cx + 3, cy + 4, LILY_GRN);
            _g->drawLine(cx + 3, cy + 4, cx + 8, cy - 2, LILY_GRN);
            nameX = 144;
        }

        int maxNameW = (301 - bw) - nameX - 4;
        uint16_t baseNameCol = isAct ? LILY_GRN : LILY_TEXT_SUB;
        uint16_t nameCol = blend565(baseNameCol, LILY_TEXT_MAIN, pAlpha);
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(nameCol, rowBg);
        _g->drawString(fitWidth(_g, c.name, maxNameW), nameX, y + 15);
        (void)selected;
    }

    _g->clearClipRect();

    // Scrollbar thumb matching LilyGO (smooth position during glide)
    uint16_t sbCol = isN16List ? LILY_GRN : LILY_CYAN;
    _g->fillRect(312, 36, 5, 168, LILY_BG);
    _g->fillRoundRect(313, 36, 3, 168, 1, LILY_BOX_BG);
    if (n <= vis) {
        _g->fillRoundRect(313, 36, 3, 168, 1, sbCol);
    } else {
        int th = max(20, (168 * vis) / n);
        float maxIdx = (float)max(1, n - 1);
        float ratio = curSel / maxIdx;
        if (ratio < 0.0f) ratio = 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        int ty = 36 + (int)roundf((float)(168 - th) * ratio);
        _g->fillRoundRect(313, ty, 3, th, 1, sbCol);
    }

    if (hasToast) drawToastOverlay();
    _lilyPrevPillY = hy;

    if (!fullPush) {
        if (hasToast) {
            present();
        } else {
            presentRect(dirtyX, dirtyTop, dirtyW, dirtyBot - dirtyTop);
            if (!scrolling && n > vis) {
                presentRect(313, 36, 3, 168);
            }
        }
    }
}

void DisplayUI::drawLilyCardContent(const LilyState& st, int dx, float flipProgress, float hintProgress, int exDy) {
    const int cx0 = 8, cy0 = 36, cw = 304, ch = 170;
    const int cx1 = cx0 + cw, cy1 = cy0 + ch;

    _g->fillRect(cx0, cy0, cw, ch, LILY_CARD_BG);
    _g->setClipRect(cx0, cy0, cw, ch);

    bool isN16 = (_lily && _lily->isN16R8Mode());
    int centerX = (TFT_WIDTH / 2) + dx;

    if (isN16 && st.scr == "front") {
        _g->setFont(fontSmall());
        String catLbl = fitWidth(_g, st.cat.length() > 0 ? st.cat : String("Tất cả"), 108);
        int pw = _g->textWidth(catLbl) + 12;
        if (pw < 44) pw = 44;
        _g->fillRoundRect(14 + dx, 39, pw, 18, 5, LILY_BOX_BG);
        _g->drawRoundRect(14 + dx, 39, pw, 18, 5, LILY_GRN);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(LILY_GRN, LILY_BOX_BG);
        _g->drawString(catLbl, 14 + dx + pw / 2, 48);

        char idBuf[16];
        snprintf(idBuf, sizeof(idBuf), "#%u", (unsigned)st.cardId);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_TEXT_MUTED, LILY_CARD_BG);
        _g->drawString(idBuf, 304 + dx, 48);
    } else if (isN16 && st.scr == "back") {
        _g->setFont(fontSmall());
        char idBuf[16];
        snprintf(idBuf, sizeof(idBuf), "#%u", (unsigned)st.cardId);
        _g->setTextDatum(MR_DATUM);
        _g->setTextColor(LILY_TEXT_MUTED, LILY_CARD_BG);
        _g->drawString(idBuf, 304 + dx, 45);
    }

    if (st.scr == "front") {
        float hp = (hintProgress >= 0.0f) ? hintProgress : (st.hint ? 1.0f : 0.0f);
        int hzY = (int)roundf(74.0f - 16.0f * hp);
        drawHanziBitmapCentered(st.cardId, st.hz, centerX, hzY, LILY_TEXT_MAIN, LILY_CARD_BG, cx0, cy0, cx1, cy1);

        if (hp >= 0.5f && st.py.length() > 0) {
            float appear = (hp - 0.5f) * 2.0f;
            if (appear > 1.0f) appear = 1.0f;
            uint8_t alpha = (uint8_t)(appear * 255.0f);
            int pyY = (int)roundf(156.0f - 14.0f * appear);
            uint16_t col = blend565(LILY_CARD_BG, LILY_CYAN, alpha);
            _g->setFont(fontLarge());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(col, LILY_CARD_BG);
            _g->drawString(fitWidth(_g, st.py, 290), centerX, pyY);
        } else {
            float promptVis = (0.5f - hp) * 2.0f;
            if (promptVis < 0.0f) promptVis = 0.0f;
            if (promptVis > 1.0f) promptVis = 1.0f;
            uint8_t alpha = (uint8_t)(promptVis * 255.0f);
            uint16_t col = blend565(LILY_CARD_BG, LILY_TEXT_MUTED, alpha);
            _g->setFont(fontSmall());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(col, LILY_CARD_BG);
            _g->drawString("[Bấm Trái để xem Pinyin]", centerX, 144);
        }
    } else if (st.scr == "back") {
        bool hasEx = (st.exZh.length() > 0);
        float fp = (flipProgress >= 0.0f) ? flipProgress : 1.0f;
        int startHzY = _lilyLastHint ? 58 : 74;
        int endHzY   = hasEx ? 39 : 48;
        int hzY      = (int)roundf((float)startHzY + ((float)(endHzY - startHzY)) * fp);

        drawHanziBitmapCentered(st.cardId, st.hz, centerX, hzY, LILY_TEXT_MAIN, LILY_CARD_BG, cx0, cy0, cx1, cy1);

        int endPyY   = hasEx ? 90 : 104;
        int startPyY = _lilyLastHint ? 142 : (endPyY + 18);
        int pyY      = (int)roundf((float)startPyY + ((float)(endPyY - startPyY)) * fp);
        uint8_t textAlpha = (fp >= 1.0f) ? 255 : (uint8_t)(fp * 255.0f);
        uint8_t pyAlpha   = _lilyLastHint ? 255 : textAlpha;

        _g->setFont(fontLarge());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(blend565(LILY_CARD_BG, LILY_CYAN, pyAlpha), LILY_CARD_BG);
        _g->drawString(fitWidth(_g, st.py, 292), centerX, pyY);

        int dyOff = exDy;
        if (flipProgress >= 0.0f && fp < 1.0f) {
            dyOff += (int)roundf(20.0f * (1.0f - fp));
        }
        uint16_t mnCol = blend565(LILY_CARD_BG, LILY_TEXT_MAIN, textAlpha);
        drawWrappedMixedText(_g, st.mn, 16 + dx, (hasEx ? 105 : 124) + dyOff, 288, hasEx ? 18 : 20, hasEx ? 2 : 3,
                             mnCol, LILY_CARD_BG, false, true);

        if (hasEx) {
            _g->drawFastHLine(20 + dx, 144 + dyOff, TFT_WIDTH - 40,
                              blend565(LILY_CARD_BG, LILY_CARD_BORDER, textAlpha));
            drawWrappedMixedText(_g, "VD: " + st.exZh, 14 + dx, 148 + dyOff, 292, 20, 1,
                                 blend565(LILY_CARD_BG, LILY_WARM, textAlpha), LILY_CARD_BG,
                                 false, true, &fonts::efontCN_16);
            if (st.exVi.length() > 0) {
                drawWrappedMixedText(_g, st.exVi, 14 + dx, 170 + dyOff, 292, 17, 2,
                                     blend565(LILY_CARD_BG, LILY_TEXT_SUB, textAlpha), LILY_CARD_BG, false, true);
            }
        }
    } else if (st.scr == "example") {
        drawMixedText(_g, st.hz + "  (" + st.py + ")", 16 + dx, 46 + exDy, LILY_CYAN, LILY_CARD_BG, 288, true, false);
        _g->setFont(fontSmall());
        _g->setTextDatum(ML_DATUM);
        _g->setTextColor(LILY_TEXT_SUB, LILY_CARD_BG);
        _g->drawString(fitWidth(_g, st.mn, 288), 16 + dx, 66 + exDy);

        _g->drawFastHLine(16 + dx, 78 + exDy, TFT_WIDTH - 32, LILY_CARD_BORDER);

        bool use24 = true;
        if (st.exZh.length() > 0) {
            std::vector<uint32_t> exCps;
            Telex::utf8Decode(st.exZh, exCps);
            int cjkCnt = 0;
            for (uint32_t cp : exCps) {
                if (isCjkCodepoint(cp)) cjkCnt++;
            }
            use24 = (cjkCnt <= 22);
            const lgfx::IFont* exCjkFont = use24
                ? (const lgfx::IFont*)&fonts::efontCN_24
                : (const lgfx::IFont*)&fonts::efontCN_16;
            drawWrappedMixedText(_g, "VD: " + st.exZh, 12 + dx, (use24 ? 82 : 84) + exDy,
                                 296, use24 ? 27 : 21, use24 ? 2 : 3,
                                 LILY_WARM, LILY_CARD_BG, use24, true, exCjkFont);
        } else {
            drawWrappedMixedText(_g, "(Chưa có câu ví dụ)", 14 + dx, 92 + exDy,
                                 292, 22, 2, LILY_TEXT_MUTED, LILY_CARD_BG, true, true);
        }

        if (st.exVi.length() > 0) {
            drawWrappedMixedText(_g, st.exVi, 14 + dx, (use24 ? 140 : 149) + exDy,
                                 292, use24 ? 19 : 18, 3, LILY_TEXT_MAIN, LILY_CARD_BG, false, true);
        }
    } else if (st.scr == "quiz") {
        _g->setFont(fontSmall());
        char sb[32];
        snprintf(sb, sizeof(sb), "Chuỗi: %u", (unsigned)st.quizStreak);
        int sw = max(68, (int)_g->textWidth(sb) + 12);
        _g->fillRoundRect(14 + dx, 38, sw, 17, 5, LILY_BOX_BG);
        _g->drawRoundRect(14 + dx, 38, sw, 17, 5, LILY_WARM);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(LILY_WARM, LILY_BOX_BG);
        _g->drawString(sb, 14 + dx + sw / 2, 46);

        if (st.quizRes >= 0) {
            bool okRes = (st.quizRes == 1);
            uint16_t resCol = okRes ? LILY_GRN : LILY_RED;
            uint16_t resBg  = blend565(LILY_BG, resCol, 75);
            _g->fillSmoothRoundRect(222 + dx, 38, 86, 17, 5, resBg);
            _g->drawRoundRect(222 + dx, 38, 86, 17, 5, resCol);
            _g->setFont(fontSmall());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(LILY_TEXT_MAIN, resBg);
            _g->drawString(okRes ? "Chính xác!" : "Sai rồi!", 265 + dx, 46);
        }

        drawHanziBitmapCentered(st.cardId, st.hz, centerX, 56, LILY_TEXT_MAIN, LILY_CARD_BG, cx0, cy0, cx1, cy1);

        static const char kArrows[4] = {'U', 'D', 'L', 'R'};
        for (int oi = 0; oi < 4; ++oi) {
            int colIdx = oi & 1;
            int rowIdx = oi >> 1;
            int ox = 13 + colIdx * 149 + dx;
            int oy = 108 + rowIdx * 47;
            uint16_t boxBg = LILY_BOX_BG;
            uint16_t boxBd = LILY_CARD_BORDER;
            uint16_t txtFg = LILY_TEXT_MAIN;
            if (st.quizRes >= 0) {
                if (oi == (int)st.quizCorrect) {
                    boxBg = blend565(LILY_CARD_BG, LILY_GRN, 95);
                    boxBd = LILY_GRN;
                    txtFg = LILY_TEXT_MAIN;
                } else if (st.quizRes == 0) {
                    boxBd = blend565(LILY_CARD_BORDER, LILY_RED, 110);
                }
            }
            _g->fillSmoothRoundRect(ox, oy, 144, 42, 6, boxBg);
            _g->drawRoundRect(ox, oy, 144, 42, 6, boxBd);
            drawDpadArrow(_g, ox + 11, oy + 21, kArrows[oi], (st.quizRes >= 0 && oi == (int)st.quizCorrect) ? LILY_GRN : LILY_CYAN);
            drawWrappedMixedText(_g, st.quizOpts[oi], ox + 20, oy + 5, 118, 16, 2, txtFg, boxBg, false, true);
        }
    }

    _g->clearClipRect();
    // Preserve crisp 8px rounded card border after interior redraw
    uint16_t cBorder = isN16 ? blend565(LILY_CARD_BORDER, LILY_GRN, 120) : LILY_CARD_BORDER;
    _g->drawRoundRect(6, 34, 308, 174, 8, cBorder);
}

void DisplayUI::drawLilyViewAll() {
    _g->fillScreen(LILY_BG);
    if (!_lily) return;
    const LilyState& st = _lily->getState();

    if (!st.valid) {
        drawLilyHeader(st);
        drawEmptyState("clock", "Đang đồng bộ từ LilyGO...", "Chờ gói dữ liệu đầu tiên");
    } else if (st.scr == "empty") {
        drawLilyHeader(st);
        drawEmptyState("search", "Chưa có từ vựng trên LilyGO", "Hãy nạp file vocab trên LilyGO trước");
    } else if (isLilyListScr(st.scr)) {
        startLilyHomeAnim(st, true);
        drawLilyHomeFrame(st, _lilySelCur, _lilyScrCur, true);
    } else if (st.scr == "front" || st.scr == "back" || st.scr == "example" || st.scr == "quiz") {
        drawLilyHeader(st, _lilyProgAnim ? _lilyProgCur : -1.0f);
        _g->fillSmoothRoundRect(6, 34, 308, 174, 8, LILY_CARD_BG);
        _g->drawRoundRect(6, 34, 308, 174, 8, LILY_CARD_BORDER);
        drawLilyCardContent(st, 0, -1.0f, -1.0f, 0);
    } else if (st.scr == "done") {
        drawLilyHeader(st, _lilyProgAnim ? _lilyProgCur : -1.0f);
        _g->fillSmoothRoundRect(6, 34, 308, 174, 8, LILY_CARD_BG);
        _g->drawRoundRect(6, 34, 308, 174, 8, LILY_CARD_BORDER);

        _g->setFont(fontLarge());
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(LILY_GRN, LILY_CARD_BG);
        String doneHdr = (st.cat.length() > 0 && st.cat != "Tất cả")
            ? ("Hoàn thành: " + st.cat)
            : String("Hoàn thành hôm nay!");
        _g->drawString(fitWidth(_g, doneHdr, 292), TFT_WIDTH / 2, 74);

        char s1[48], s2[48];
        snprintf(s1, sizeof(s1), "Đã ôn: %u  |  Từ mới: %u", (unsigned)st.revToday, (unsigned)st.newToday);
        snprintf(s2, sizeof(s2), "Thuộc lâu: %u / %u", (unsigned)st.mastered, (unsigned)st.total);
        _g->setFont(fontSmall());
        _g->setTextColor(LILY_TEXT_MAIN, LILY_CARD_BG);
        _g->drawString(s1, TFT_WIDTH / 2, 114);
        _g->setTextColor(LILY_CYAN, LILY_CARD_BG);
        _g->drawString(s2, TFT_WIDTH / 2, 138);

        _g->setTextColor(LILY_WARM, LILY_CARD_BG);
        _g->drawString("Bấm OK để học thêm 10 từ", TFT_WIDTH / 2, 176);
    }

    drawLilyBottomBar(st);
}
// ============================================================================
void DisplayUI::setPortraitMode(bool enable) {
    if (!_tft) return;
    if (enable) {
        uint8_t wantRot = _cfg.tiktokRotation & 3;
        if (!_inPortrait || _tft->getRotation() != wantRot) {
            _inPortrait = true;
            TftLockGuard lock;
            _tft->setVerticalScrollStart(0);
            _tft->setRotation(wantRot);
            _tft->fillScreen(TFT_BLACK);
        }
    } else if (_inPortrait) {
        _inPortrait = false;
        TftLockGuard lock;
        _tft->setVerticalScrollStart(0);
        _tft->setRotation((_cfg.rotation == 1) ? 1 : 3);
        _tft->fillScreen(TFT_BLACK);
    }
}

void DisplayUI::flipTikTokRotation() {
    uint8_t oldRot = _cfg.tiktokRotation & 3;
    uint8_t newRot = (uint8_t)((oldRot + 1) & 3);
    bool orientFlip = ((oldRot & 1) != (newRot & 1));
    _cfg.tiktokRotation = newRot;
    _tkRotChangedMs = millis();
    {
        Preferences rp;
        rp.begin("ytplayer", false);
        rp.putUChar("tk_rot", _cfg.tiktokRotation);
        rp.end();
    }
    // Stop active Core 1 stream BEFORE rotating between Portrait <-> Landscape to prevent skewed frames
    if (orientFlip && _screen == Screen::PLAYER && _player && _player->isPlaying()) {
        _player->endStream();
    }
    if (_inPortrait && _tft) {
        {
            TftLockGuard lock;
            _tft->setRotation(_cfg.tiktokRotation);
            _tft->fillScreen(TFT_BLACK);
        }
        if (_screen == Screen::TIKTOK_WAIT) {
            drawTikTokStatusScreen(_tkLastTitle.c_str(), _tkLastSub.c_str());
        }
    }
    if (_net && _net->isConnected()) {
        String p = "{\"tiktok_rotation\":" + String(_cfg.tiktokRotation) + "}";
        _net->sendSettingUpdate(p);
    }
}

void DisplayUI::drawTikTokStatusScreen(const char* title, const char* sub) {
    if (!_tft || !_inPortrait) return;
    _tkLastTitle = title ? title : "TikTok";
    _tkLastSub = sub ? sub : "";

    int dispW = _tft->width();
    int dispH = _tft->height();
    static const char* const TK_DEGS[4] = {"0°", "90°", "180°", "270°"};
    TftLockGuard lock;
    _tft->startWrite();
    _tft->fillScreen(COL_BG);

    // Clean top bar (no button hint clutter)
    _tft->fillRect(0, 0, dispW, 28, COL_PANEL);
    _tft->drawFastHLine(0, 28, dispW, COL_LINE);
    _tft->setFont(fontSmall());
    _tft->setTextDatum(ML_DATUM);
    _tft->setTextColor(0x07FE, COL_PANEL);
    _tft->drawString("TikTok", 10, 14);
    _tft->setTextDatum(MR_DATUM);
    _tft->setTextColor(COL_SUB, COL_PANEL);
    _tft->drawString(TK_DEGS[_cfg.tiktokRotation & 3], dispW - 10, 14);

    // Centered TikTok note emblem & status
    int cx = dispW / 2;
    int cy = (dispH >= 300) ? 114 : 84;
    _tft->fillCircle(cx, cy, 30, COL_PANEL);
    _tft->drawCircle(cx, cy, 30, COL_LINE);
    _tft->fillCircle(cx - 5, cy + 7, 7, 0x07FE);
    _tft->fillRect(cx + 0, cy - 12, 4, 19, 0x07FE);
    _tft->fillCircle(cx - 1, cy + 7, 7, 0xFA2A);
    _tft->fillRect(cx + 4, cy - 12, 4, 19, 0xFA2A);
    _tft->fillCircle(cx - 3, cy + 7, 7, COL_WHITE);
    _tft->fillRect(cx + 2, cy - 12, 4, 19, COL_WHITE);
    _tft->fillTriangle(cx + 6, cy - 12, cx + 6, cy - 5, cx + 14, cy - 5, 0xFA2A);

    _tft->setFont(fontLarge());
    _tft->setTextDatum(MC_DATUM);
    _tft->setTextColor(COL_WHITE, COL_BG);
    _tft->drawString(fitWidth(_tft, _tkLastTitle, dispW - 20), cx, cy + 54);

    drawWrappedMixedText(_tft, _tkLastSub, 16, cy + 80, dispW - 32, 19, 3, COL_SUB, COL_BG, true, false);
    _tft->endWrite();
}

void DisplayUI::showTikTok() {
    if (!_net || !_net->isConnected()) {
        showToast("Chưa kết nối server");
        return;
    }
    _playerReturnScreen = Screen::HOME;
    _screen = Screen::TIKTOK_WAIT;
    _pendingNetScreen = Screen::BOOT;
    _cancelStreamUntilMs = 0;
    _screenEnterMs = millis();
    _tkOkPending = false;
    cancelAllAnims();
    setPortraitMode(true);
    drawTikTokStatusScreen("TikTok Feed", "Đang tải video dọc...");
    _net->sendTikTokAction("open");
}

void DisplayUI::onTikTokStatus(bool ok, const String& status) {
    if (_screen == Screen::TIKTOK_WAIT) {
        drawTikTokStatusScreen(ok ? "Đang tải TikTok..." : "TikTok", status.c_str());
    } else if (_screen == Screen::PLAYER && !ok && status.length() > 0) {
        if (_player) _player->endStream();
        _screen = Screen::TIKTOK_WAIT;
        setPortraitMode(true);
        drawTikTokStatusScreen("Thông báo TikTok", status.c_str());
    }
}

void DisplayUI::showLoading(const String& message, Screen returnScreen, Screen expectedScreen) {
    bool needScrub = (_screen == Screen::HOME && (millis() - _screenEnterMs > 8000UL));
    _loadingReturnScreen = returnScreen;
    if (returnScreen == Screen::SEARCH_RESULTS || returnScreen == Screen::RECOMMEND ||
        returnScreen == Screen::HISTORY || returnScreen == Screen::FAVORITES ||
        returnScreen == Screen::RADIO || returnScreen == Screen::HOME) {
        _playerReturnScreen = returnScreen;
    }
    _pendingNetScreen = expectedScreen;
    _cancelStreamUntilMs = 0;
    _screen = Screen::LOADING;
    _screenEnterMs = millis();
    cancelAllAnims();
    _loadingMessage = message;
    _loadingStartMs = millis();
    _loadingTimedOut = false;
    _bootAnimStep = 0;
    _lastAnimMs = millis();

    if (needScrub) scrubLcdRetention();
    _g->fillScreen(COL_BG);
    drawHeader("Đang tải", nullptr, false, true);

    _g->setFont(fontLarge());
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(COL_WHITE, COL_BG);
    _g->drawString(fitWidth(_g, _loadingMessage, TFT_WIDTH - 28), TFT_WIDTH / 2, 166);
    drawLoadingSpinner(0);
    present();
}

void DisplayUI::drawLoadingSpinner(uint8_t step) {
    int cx = TFT_WIDTH / 2;
    int cy = 104;
    int r = 20;
    _g->fillRect(cx - 28, cy - 28, 56, 56, COL_BG);
    for (int i = 0; i < 8; ++i) {
        float ang = (i * 0.785398f);
        int x = cx + (int)roundf(cosf(ang) * r);
        int y = cy + (int)roundf(sinf(ang) * r);
        int dist = (i - (step % 8) + 8) % 8;
        uint16_t c = (dist == 0) ? COL_ACC : (dist == 1) ? COL_WHITE : (dist == 2) ? COL_SUB : COL_LINE;
        _g->fillCircle(x, y, (dist == 0) ? 4 : 3, c);
    }
}

void DisplayUI::showPlayer() {
    wakePanelIfSleeping();
    _pendingNetScreen = Screen::BOOT;
    _cancelStreamUntilMs = 0;
    _screen = Screen::PLAYER;
    _tkOkPending = false;
    cancelAllAnims();
    _musicStaticDrawn = false;
    _vizSettledZero = false;
    memset(_vizLvl, 0, sizeof(_vizLvl));
    memset(_vizPeak, 0, sizeof(_vizPeak));
    _lastVizMs = millis();

    if (_player && _player->isTikTok()) {
        setPortraitMode(true);
        return;
    }

    if (_inPortrait) {
        setPortraitMode(false);
    }

    if (_player && _player->isAirPlay()) {
        _playerReturnScreen = Screen::HOME;
    }

    if (_player && _player->isAudioOnly()) {
        drawMusicPlayerStatic();
    } else {
        {
            TftLockGuard lock;
            _tft->startWrite();
            _tft->fillScreen(TFT_BLACK);
            _tft->endWrite();
        }
        if (_player) _player->triggerOSD(OSD_TIMEOUT_MS);
    }
}

void DisplayUI::returnFromPlayer() {
    if (_inPortrait) {
        setPortraitMode(false);
        showHome(false);
        return;
    }
    scrubLcdRetention();
    if (_playerReturnScreen == Screen::SEARCH_RESULTS ||
        _playerReturnScreen == Screen::RECOMMEND ||
        _playerReturnScreen == Screen::HISTORY ||
        _playerReturnScreen == Screen::FAVORITES ||
        _playerReturnScreen == Screen::RADIO) {
        _screen = _playerReturnScreen;
        _screenEnterMs = millis();
        cancelAllAnims();
        startListAnim(_listSel, _listScroll, true);
        drawListAll();
        present();
    } else {
        showHome();
    }
}

void DisplayUI::returnFromLoading() {
    _pendingNetScreen = Screen::BOOT;
    if (_loadingReturnScreen == Screen::KEYBOARD) showKeyboard();
    else if (_loadingReturnScreen == Screen::TOPICS) showTopics();
    else if (_loadingReturnScreen == Screen::SEARCH_RESULTS ||
             _loadingReturnScreen == Screen::RECOMMEND ||
             _loadingReturnScreen == Screen::HISTORY ||
             _loadingReturnScreen == Screen::FAVORITES ||
             _loadingReturnScreen == Screen::RADIO) {
        _screen = _loadingReturnScreen;
        startListAnim(_listSel, _listScroll, true);
        drawListAll();
        present();
    } else {
        showHome();
    }
}

void DisplayUI::redrawCurrentScreen() {
    switch (_screen) {
        case Screen::HOME:           showHome(false); break;
        case Screen::CLOCK_WEATHER:  drawClockPage(); break;
        case Screen::KEYBOARD:        drawKeyboardAll(); present(); break;
        case Screen::SUGGESTIONS:     drawSuggestionsAll(); present(); break;
        case Screen::TOPICS:          drawTopicsAll(); present(); break;
        case Screen::SEARCH_RESULTS:
        case Screen::RECOMMEND:
        case Screen::FAVORITES:
        case Screen::HISTORY:
        case Screen::RADIO:           drawListAll(); present(); break;
        case Screen::GAMES_MENU:      drawGamesMenuAll(); present(); break;
        case Screen::PC_APPS:         drawPcAppsAll(); present(); break;
        case Screen::PC_SHORTCUTS:    drawPcShortcutsAll(); present(); break;
        case Screen::SETTINGS:        drawSettingsAll(); present(); break;
        case Screen::LILY_SCAN:       drawLilyScanAll(); present(); break;
        case Screen::LILY_VIEW:       drawLilyViewAll(); present(); break;
        case Screen::TIKTOK_WAIT:     drawTikTokStatusScreen(_tkLastTitle.c_str(), _tkLastSub.c_str()); break;
        case Screen::LOADING:
            _g->fillScreen(COL_BG);
            drawHeader("Đang tải", nullptr, false, true);
            _g->setFont(fontLarge());
            _g->setTextDatum(MC_DATUM);
            _g->setTextColor(COL_WHITE, COL_BG);
            _g->drawString(fitWidth(_g, _loadingMessage, TFT_WIDTH - 28), TFT_WIDTH / 2, 166);
            drawLoadingSpinner(_bootAnimStep);
            present();
            break;
        case Screen::GAME_PLAY:       _games.redraw(); break;
        case Screen::PLAYER:
            if (_player && _player->isAudioOnly()) drawMusicPlayerStatic();
            else if (_player) _player->triggerOSD(OSD_TIMEOUT_MS);
            break;
        default: break;
    }
}

// ============================================================================
// BUTTON HANDLING (6 Buttons: UP, DOWN, LEFT, RIGHT, OK, BACK)
// ============================================================================
void DisplayUI::handleButton(BtnEvent ev, bool isRepeat) {
    _lastActivityMs = millis();

    if (_panelSleeping) {
        if (!isRepeat) {
            wakePanelIfSleeping();
            redrawCurrentScreen();
        }
        return;
    }

    if (_clockTools.activeAlert != AlertKind::NONE || (_player && _player->isAlarmRinging())) {
        if (!isRepeat) {
            _clockTools.dismissAlert();
            if (_player) _player->stopAlarmRing();
            redrawCurrentScreen();
        }
        return;
    }

    if (_screen == Screen::GAME_PLAY) {
        if (!_games.handleButton(ev, isRepeat)) {
            showGamesMenu();
        }
        return;
    }

    if (_screen == Screen::CLOCK_WEATHER) {
        if (_clockPage == 5 && _clockTools.tmAdjusting) {
            if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                _clockTools.tmAdjustField((ev == BtnEvent::UP) ? 1 : -1, isRepeat);
                drawClockPage();
            } else if (ev == BtnEvent::OK && !isRepeat) {
                _clockTools.tmConfirmAdjust();
                drawClockPage();
            } else if (ev == BtnEvent::BACK && !isRepeat) {
                _clockTools.tmCancelAdjust();
                drawClockPage();
            }
            return;
        }

        if (_clockPage == 6 && _clockTools.almAdjusting) {
            if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                _clockTools.almAdjustField((ev == BtnEvent::UP) ? 1 : -1);
                drawClockPage();
            } else if (ev == BtnEvent::OK && !isRepeat) {
                _clockTools.almConfirmAdjust();
                saveAlarmNvs();
                char ab[32];
                snprintf(ab, sizeof(ab), "Đã lưu báo thức %02u:%02u",
                         (unsigned)_clockTools.almHour, (unsigned)_clockTools.almMin);
                drawClockPage();
                showToast(ab, 1200);
            } else if (ev == BtnEvent::BACK && !isRepeat) {
                _clockTools.almCancelAdjust();
                drawClockPage();
            }
            return;
        }

        int slideDir = 0;
        if (_clockPage == 5 && !_clockTools.tmRunning && !_clockTools.tmPaused) {
            if (!isRepeat) {
                if (ev == BtnEvent::LEFT) {
                    if (_clockTools.tmFocus == 1 || _clockTools.tmFocus == 2) {
                        _clockTools.tmFocus--;
                        drawClockPage();
                        return;
                    }
                    if (_clockTools.tmFocus == 4) {
                        _clockTools.tmFocus = 3;
                        drawClockPage();
                        return;
                    }
                    slideDir = -1;
                } else if (ev == BtnEvent::RIGHT) {
                    if (_clockTools.tmFocus == 0 || _clockTools.tmFocus == 1) {
                        _clockTools.tmFocus++;
                        drawClockPage();
                        return;
                    }
                    if (_clockTools.tmFocus == 3) {
                        _clockTools.tmFocus = 4;
                        drawClockPage();
                        return;
                    }
                    slideDir = 1;
                } else if (ev == BtnEvent::DOWN) {
                    if (_clockTools.tmFocus <= 2) {
                        _clockTools.tmFocus = 3;
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::UP) {
                    if (_clockTools.tmFocus == 3) {
                        _clockTools.tmFocus = 1;
                        drawClockPage();
                    } else if (_clockTools.tmFocus == 4) {
                        _clockTools.tmFocus = 2;
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::OK) {
                    if (_clockTools.tmFocus <= 2) {
                        _clockTools.tmBeginAdjust();
                        drawClockPage();
                    } else if (_clockTools.tmFocus == 3) {
                        if (_clockTools.tmStartOrToggle(monotonicMs64())) {
                            _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
                            drawClockPage();
                        } else {
                            _clockTools.tmFocus = 1;
                            drawClockPage();
                            showToast("Hãy đặt thời gian > 0", 1400);
                        }
                    } else {
                        _clockTools.tmCyclePreset(1);
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::BACK) {
                    showHome(true);
                    return;
                }
            }
            if (slideDir == 0) return;
        } else if (_clockPage == 6) {
            if (!isRepeat) {
                if (ev == BtnEvent::LEFT) {
                    if (_clockTools.almFocus == 1) {
                        _clockTools.almFocus = 0;
                        drawClockPage();
                        return;
                    }
                    slideDir = -1;
                } else if (ev == BtnEvent::RIGHT) {
                    if (_clockTools.almFocus == 0) {
                        _clockTools.almFocus = 1;
                        drawClockPage();
                        return;
                    }
                    slideDir = 1;
                } else if (ev == BtnEvent::DOWN) {
                    if (_clockTools.almFocus <= 1) {
                        _clockTools.almFocus = 2;
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::UP) {
                    if (_clockTools.almFocus == 2) {
                        _clockTools.almFocus = 0;
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::OK) {
                    if (_clockTools.almFocus <= 1) {
                        _clockTools.almBeginAdjust();
                        drawClockPage();
                    } else {
                        _clockTools.almToggle();
                        saveAlarmNvs();
                        drawClockPage();
                    }
                    return;
                } else if (ev == BtnEvent::BACK) {
                    showHome(true);
                    return;
                }
            }
            if (slideDir == 0) return;
        } else if (ev == BtnEvent::LEFT || ev == BtnEvent::RIGHT) {
            slideDir = (ev == BtnEvent::RIGHT) ? 1 : -1;
        }

        if (slideDir != 0) {
            uint8_t prevPage = _clockPage;
            _pcAnimating = false;
            _clockTools.tmAdjusting = false;
            _clockTools.almAdjusting = false;
            _clockPage = (uint8_t)((_clockPage + CLOCK_PAGES + slideDir) % CLOCK_PAGES);
            if (_clockPage == 5) _clockTools.tmFocus = (slideDir > 0) ? 1 : 2;
            else if (_clockPage == 6) _clockTools.almFocus = (slideDir > 0) ? 0 : 1;
            if (prevPage == 3 || prevPage == 0) scrubLcdRetention();
            if (_clockPage == 3 && _net && _net->isConnected()) {
                _lastPcReqMs = millis();
                _net->sendRequestPcStats();
            }
            _lastSwDrawMs = 0;
            _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
            _lastAlarmWallMin = -1;
            bool night = isNightHourActive() && (_clockPage == 0);
            _g->fillScreen(night ? (uint16_t)0x0000 : COL_BG);
            if (_clockPage == 0) drawClockMainPage();
            else if (_clockPage == 1) drawForecastPage();
            else if (_clockPage == 2) drawCalendarPage();
            else if (_clockPage == 3) drawPcMonitorPage(true);
            else if (_clockPage == 4) drawStopwatchPage();
            else if (_clockPage == 5) drawTimerPage();
            else drawAlarmPage();
            drawPageDots(_clockPage);
            startScreenSlide(slideDir);
        } else if (ev == BtnEvent::BACK) {
            showHome(true);
        } else if (_clockPage == 2) {
            if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                _calMonthOffset += (ev == BtnEvent::DOWN) ? 1 : -1;
                drawClockPage();
            } else if (ev == BtnEvent::OK && !isRepeat) {
                showHome(true);
            }
        } else if (_clockPage == 4) {
            if (!isRepeat) {
                if (ev == BtnEvent::OK) {
                    _clockTools.swToggle(monotonicMs64());
                    _lastSwDrawMs = 0;
                    drawClockPage();
                } else if (ev == BtnEvent::UP) {
                    if (_clockTools.swRecordLap(monotonicMs64())) {
                        drawClockPage();
                    }
                } else if (ev == BtnEvent::DOWN) {
                    if (_clockTools.swReset()) {
                        _lastSwDrawMs = 0;
                        drawClockPage();
                    } else {
                        showToast("Tạm dừng (OK) trước khi đặt lại", 1300);
                    }
                }
            }
        } else if (_clockPage == 5) {
            if (!isRepeat) {
                if (ev == BtnEvent::OK) {
                    _clockTools.tmStartOrToggle(monotonicMs64());
                    _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
                    drawClockPage();
                } else if (ev == BtnEvent::DOWN) {
                    _clockTools.tmReset();
                    _clockTools.tmFocus = 3;
                    _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
                    drawClockPage();
                }
            }
        } else {
            showHome(true);
        }
        return;
    }

    switch (_screen) {
        case Screen::HOME: {
            if (_slideAnimating) {
                // Finish any in-flight slide cleanly before starting partial Home tile motion
                _slideAnimating = false;
                present();
            }
            uint8_t prev = _homeSel;
            int page = _homeSel / HOME_PER_PAGE;
            int local = _homeSel % HOME_PER_PAGE;
            int row = local / HOME_COLS;
            int col = local % HOME_COLS;
            int pageCount = min(HOME_PER_PAGE, HOME_TOTAL - page * HOME_PER_PAGE);
            bool pageChanged = false;
            int slideDir = 0;

            if (ev == BtnEvent::LEFT) {
                if (col > 0 && row * HOME_COLS + (col - 1) < pageCount) {
                    col--;
                } else {
                    page = (page + HOME_PAGES - 1) % HOME_PAGES;
                    int newCnt = min(HOME_PER_PAGE, HOME_TOTAL - page * HOME_PER_PAGE);
                    int cand = min(row * HOME_COLS + (HOME_COLS - 1), newCnt - 1);
                    row = cand / HOME_COLS;
                    col = cand % HOME_COLS;
                    pageChanged = true;
                    slideDir = -1;
                }
            } else if (ev == BtnEvent::RIGHT) {
                if (col < HOME_COLS - 1 && row * HOME_COLS + (col + 1) < pageCount) {
                    col++;
                } else {
                    page = (page + 1) % HOME_PAGES;
                    int newCnt = min(HOME_PER_PAGE, HOME_TOTAL - page * HOME_PER_PAGE);
                    int cand = min(row * HOME_COLS, newCnt - 1);
                    row = cand / HOME_COLS;
                    col = cand % HOME_COLS;
                    pageChanged = true;
                    slideDir = 1;
                }
            } else if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                int candRow = (row + 1) % HOME_ROWS;
                if (candRow * HOME_COLS + col < pageCount) {
                    row = candRow;
                }
            } else if (ev == BtnEvent::BACK) {
                if (_player && _player->isPlaying() && _player->isAudioOnly()) {
                    showPlayer();
                    return;
                }
            } else if (ev == BtnEvent::OK) {
                switch (_homeSel) {
                    case 0: showKeyboard(); break;
                    case 1: showTikTok(); break;
                    case 2:
                        if (!_net->isConnected()) { _net->pokeServerDiscovery(); showToast("Chưa kết nối server"); return; }
                        showLoading("Đang tải đề xuất...", Screen::HOME, Screen::RECOMMEND);
                        _net->sendRequestRecommend();
                        break;
                    case 3:
                        if (!_net->isConnected() && !_net->hasCompanion()) { _net->pokeServerDiscovery(); showToast("Chưa kết nối server"); return; }
                        showLoading(_net->isConnected() ? "Đang tải Radio..." : "Đang tải Nhạc N16R8...", Screen::HOME, Screen::RADIO);
                        _net->sendRequestRadio();
                        break;
                    case 4:
                        if (!_net->isConnected()) { _net->pokeServerDiscovery(); showToast("Chưa kết nối server"); return; }
                        showLoading("Đang tải yêu thích...", Screen::HOME, Screen::FAVORITES);
                        _net->sendRequestFavorites();
                        break;
                    case 5:
                        if (!_net->isConnected()) { _net->pokeServerDiscovery(); showToast("Chưa kết nối server"); return; }
                        showLoading("Đang tải lịch sử...", Screen::HOME, Screen::HISTORY);
                        _net->sendRequestHistory();
                        break;
                    case 6:
                        if (!_net->isConnected()) { _net->pokeServerDiscovery(); showToast("Chưa kết nối server"); return; }
                        showLoading("Đang tải App PC...", Screen::HOME, Screen::PC_APPS);
                        _net->sendRequestPcApps();
                        break;
                    case 7: showPcShortcuts(); break;
                    case 8: showLilyScan(); break;
                    case 9: showGamesMenu(); break;
                    case 10: showClockWeather(0); break;
                    case 11: showSettings(); break;
                }
                return;
            }
            _homeSel = (uint8_t)(page * HOME_PER_PAGE + row * HOME_COLS + col);
            if (_homeSel >= HOME_TOTAL) _homeSel = 0;
            if (prev != _homeSel) {
                if (pageChanged) {
                    startHomeAnim(_homeSel, true);
                    drawHomeFrame(_homeCurX, _homeCurY, true, false);
                    startScreenSlide(slideDir);
                } else {
                    startHomeAnim(_homeSel, false, isRepeat);
                }
            }
            break;
        }

        case Screen::GAMES_MENU: {
            if (ev == BtnEvent::BACK) { showHome(true); return; }
            int n = (int)GameId::COUNT;
            int oldSel = _gameSel;
            if (ev == BtnEvent::UP)        _gameSel = (_gameSel - 1 + n) % n;
            else if (ev == BtnEvent::DOWN) _gameSel = (_gameSel + 1) % n;
            else if (ev == BtnEvent::OK) {
                _screen = Screen::GAME_PLAY;
                _listAnimating = false;
                _games.start((GameId)_gameSel);
                return;
            }
            if (_gameSel < _gameScroll) _gameScroll = _gameSel;
            if (_gameSel >= _gameScroll + 5) _gameScroll = _gameSel - 4;
            if (oldSel != _gameSel) {
                startListAnim(_gameSel, _gameScroll, false, isRepeat);
            }
            break;
        }

        case Screen::KEYBOARD: {
            if (ev == BtnEvent::BACK) { showHome(); return; }
            if (ev == BtnEvent::OK)   { pressKeyboardKey(); return; }

            if (_kbInSuggestBar) {
                if (ev == BtnEvent::LEFT && _kbSuggestSel > 0) {
                    _kbSuggestSel--;
                    drawKeyboardSuggestBar();
                    presentRect(0, 61, TFT_WIDTH, 27);
                } else if (ev == BtnEvent::RIGHT && _kbSuggestSel + 1 < _liveChipCount) {
                    _kbSuggestSel++;
                    drawKeyboardSuggestBar();
                    presentRect(0, 61, TFT_WIDTH, 27);
                } else if (ev == BtnEvent::DOWN) {
                    _kbInSuggestBar = false;
                    drawKeyboardInputBox();
                    drawKeyboardSuggestBar();
                    drawKeyboardKey(_kbRow, _kbCol, true);
                    present();
                }
                return;
            }

            uint8_t oldR = _kbRow, oldC = _kbCol;
            if (ev == BtnEvent::UP) {
                if (_kbRow == 0 && _liveChipCount > 0) {
                    _kbAnimating = false;
                    _kbInSuggestBar = true;
                    _kbSuggestSel = 0;
                    drawKeyboardKey(oldR, oldC, false);
                    drawKeyboardInputBox();
                    drawKeyboardSuggestBar();
                    present();
                    return;
                }
                _kbRow = (_kbRow == 0) ? 3 : (_kbRow - 1);
            } else if (ev == BtnEvent::DOWN) {
                _kbRow = (_kbRow + 1) % 4;
            } else if (ev == BtnEvent::LEFT) {
                uint8_t cnt = getRowKeyCount(_kbRow);
                _kbCol = (_kbCol == 0) ? (cnt - 1) : (_kbCol - 1);
            } else if (ev == BtnEvent::RIGHT) {
                uint8_t cnt = getRowKeyCount(_kbRow);
                _kbCol = (_kbCol + 1) % cnt;
            }
            uint8_t maxC = getRowKeyCount(_kbRow) - 1;
            if (_kbCol > maxC) _kbCol = maxC;

            if (oldR != _kbRow || oldC != _kbCol) {
                startKbAnim(_kbRow, _kbCol, false, isRepeat);
            }
            break;
        }

        case Screen::SUGGESTIONS: {
            if (ev == BtnEvent::BACK) { showKeyboard(); return; }
            if (_suggestItems.empty()) return;
            int n = (int)_suggestItems.size();
            int oldSel = _suggestSel, oldScr = _suggestScroll;
            if (ev == BtnEvent::UP)        _suggestSel = (_suggestSel - 1 + n) % n;
            else if (ev == BtnEvent::DOWN) _suggestSel = (_suggestSel + 1) % n;
            else if (ev == BtnEvent::OK) {
                String q = _suggestItems[_suggestSel];
                _kbText = q;
                showLoading("Đang tìm video...", Screen::SUGGESTIONS, Screen::SEARCH_RESULTS);
                _net->sendSearch(q);
                return;
            }
            if (_suggestSel < _suggestScroll) _suggestScroll = _suggestSel;
            if (_suggestSel >= _suggestScroll + 5) _suggestScroll = _suggestSel - 4;
            if (oldSel != _suggestSel) {
                startListAnim(_suggestSel, _suggestScroll, false, isRepeat);
            }
            break;
        }

        case Screen::TOPICS: {
            if (ev == BtnEvent::BACK) { showHome(); return; }
            int oldSel = _topicSel, oldScr = _topicScroll;
            if (ev == BtnEvent::UP)        _topicSel = (_topicSel - 1 + QUICK_TOPIC_COUNT) % QUICK_TOPIC_COUNT;
            else if (ev == BtnEvent::DOWN) _topicSel = (_topicSel + 1) % QUICK_TOPIC_COUNT;
            else if (ev == BtnEvent::OK) {
                String q = QUICK_TOPICS[_topicSel];
                showLoading("Đang tìm video...", Screen::TOPICS, Screen::SEARCH_RESULTS);
                _net->sendSearch(q);
                return;
            }
            if (_topicSel < _topicScroll) _topicScroll = _topicSel;
            if (_topicSel >= _topicScroll + 5) _topicScroll = _topicSel - 4;
            if (oldSel != _topicSel) {
                startListAnim(_topicSel, _topicScroll, false, isRepeat);
            }
            break;
        }

        case Screen::SEARCH_RESULTS:
        case Screen::RECOMMEND:
        case Screen::FAVORITES:
        case Screen::HISTORY:
        case Screen::RADIO: {
            if (ev == BtnEvent::BACK) {
                if (_screen == Screen::SEARCH_RESULTS) showKeyboard();
                else showHome();
                return;
            }
            if (_listItems.empty()) return;
            int n = (int)_listItems.size();
            int oldSel = _listSel, oldScr = _listScroll;
            if (ev == BtnEvent::UP) {
                _listSel = (_listSel - 1 + n) % n;
            } else if (ev == BtnEvent::DOWN) {
                _listSel = (_listSel + 1) % n;
            } else if (ev == BtnEvent::RIGHT && _screen != Screen::RADIO) {
                // Quick toggle Favorite with RIGHT button
                VideoItem& it = _listItems[_listSel];
                _net->sendToggleFavorite(it.id, it.title, it.channel, it.duration, it.url);
                return;
            } else if (ev == BtnEvent::OK) {
                const VideoItem& it = _listItems[_listSel];
                _playerReturnScreen = _screen;
                showLoading("Đang phát...", _screen, Screen::PLAYER);
                _net->sendPlay(it.id, it.url, it.title);
                return;
            }
            if (_listSel < _listScroll) _listScroll = _listSel;
            if (_listSel >= _listScroll + 5) _listScroll = _listSel - 4;
            if (oldSel != _listSel) {
                startListAnim(_listSel, _listScroll, false, isRepeat);
            }
            break;
        }

        case Screen::PC_APPS: {
            if (ev == BtnEvent::BACK) {
                _pcOkPending = false;
                _pcOkPendingIdx = -1;
                showHome(true);
                return;
            }
            if (_pcApps.empty()) return;
            int n = (int)_pcApps.size();
            int oldSel = _pcAppSel;
            if (ev == BtnEvent::UP) {
                _pcOkPending = false;
                _pcOkPendingIdx = -1;
                _pcAppSel = (_pcAppSel - 1 + n) % n;
            } else if (ev == BtnEvent::DOWN) {
                _pcOkPending = false;
                _pcOkPendingIdx = -1;
                _pcAppSel = (_pcAppSel + 1) % n;
            } else if (ev == BtnEvent::RIGHT) {
                _pcOkPending = false;
                _pcOkPendingIdx = -1;
                if (!_net->isConnected()) { showToast("Chưa kết nối server"); return; }
                const PcAppItem& a = _pcApps[_pcAppSel];
                if (a.kind == "app") {
                    _net->sendPcAppExec(a.id, "close");
                    showToast("Đang đóng " + a.name, 900);
                }
                return;
            } else if (ev == BtnEvent::OK) {
                if (!_net->isConnected()) {
                    _pcOkPending = false;
                    _pcOkPendingIdx = -1;
                    showToast("Chưa kết nối server");
                    return;
                }
                const PcAppItem& a = _pcApps[_pcAppSel];
                if (a.kind == "url") {
                    _pcOkPending = false;
                    _pcOkPendingIdx = -1;
                    _net->sendPcAppExec(a.id, "open");
                    showToast("Đang mở " + a.name, 900);
                    return;
                }
                uint32_t nowMs = millis();
                if (_pcOkPending && _pcOkPendingIdx == _pcAppSel && (nowMs - _pcOkPendingMs) <= PC_DBL_CLICK_MS) {
                    _pcOkPending = false;
                    _pcOkPendingIdx = -1;
                    _net->sendPcAppExec(a.id, "close");
                    showToast("Đang đóng " + a.name, 900);
                } else {
                    _pcOkPending = true;
                    _pcOkPendingIdx = _pcAppSel;
                    _pcOkPendingMs = nowMs;
                }
                return;
            }
            if (_pcAppSel < _pcAppScroll) _pcAppScroll = _pcAppSel;
            if (_pcAppSel >= _pcAppScroll + 5) _pcAppScroll = _pcAppSel - 4;
            if (oldSel != _pcAppSel) {
                startListAnim(_pcAppSel, _pcAppScroll, false, isRepeat);
            }
            break;
        }

        case Screen::PC_SHORTCUTS: {
            if (ev == BtnEvent::BACK) { showHome(true); return; }
            int n = (int)_pcQuickList.size();
            if (n == 0) return;
            int oldSel = _pcCmdSel;
            if (ev == BtnEvent::UP)        _pcCmdSel = (_pcCmdSel - 1 + n) % n;
            else if (ev == BtnEvent::DOWN) _pcCmdSel = (_pcCmdSel + 1) % n;
            else if (ev == BtnEvent::OK) {
                if (!_net->isConnected()) { showToast("Chưa kết nối server"); return; }
                const PcQuickItem& q = _pcQuickList[_pcCmdSel];
                _net->sendPcQuickCmd(q.cmd.c_str());
                showToast(String("Đã gửi: ") + q.label, 900);
                return;
            }
            if (_pcCmdSel < _pcCmdScroll) _pcCmdScroll = _pcCmdSel;
            if (_pcCmdSel >= _pcCmdScroll + 5) _pcCmdScroll = _pcCmdSel - 4;
            if (oldSel != _pcCmdSel) {
                startListAnim(_pcCmdSel, _pcCmdScroll, false, isRepeat);
            }
            break;
        }

        case Screen::SETTINGS: {
            if (ev == BtnEvent::BACK) { showHome(); return; }
            int oldSel = _setSel, oldScr = _setScroll;
            if (ev == BtnEvent::UP)        _setSel = (_setSel - 1 + SETTINGS_COUNT) % SETTINGS_COUNT;
            else if (ev == BtnEvent::DOWN) _setSel = (_setSel + 1) % SETTINGS_COUNT;
            else if (ev == BtnEvent::LEFT) { adjustSetting(_setSel, -1); return; }
            else if (ev == BtnEvent::RIGHT || ev == BtnEvent::OK) { adjustSetting(_setSel, 1); return; }

            if (_setSel < _setScroll) _setScroll = _setSel;
            if (_setSel >= _setScroll + 5) _setScroll = _setSel - 4;
            if (oldSel != _setSel) {
                startListAnim(_setSel, _setScroll, false, isRepeat);
            }
            break;
        }

        case Screen::LILY_SCAN: {
            if (_lilyModePicker) {
            if (ev == BtnEvent::BACK) {
                    showHome(true);
                    return;
                }
                int oldSel = _lilyScanSel;
                if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    _lilyScanSel = (_lilyScanSel == 0) ? 1 : 0;
                    if (oldSel != _lilyScanSel) startListAnim(_lilyScanSel, 0, false, isRepeat);
                } else if (ev == BtnEvent::OK) {
                    if (_lilyScanSel == 0) {
                        _lilyModePicker = false;
                        _lilyScanSel = 0;
                        _lilyScanScroll = 0;
                        _lilyScanEmptyHintDrawn = false;
                        if (_lily) {
                            _lily->startScan();
                            _lilyScanLastCnt = _lily->getDevices().size();
                        }
                        if (getLilyScanRowCount() > 0) startListAnim(0, 0, true);
                        drawLilyScanAll();
                        present();
                    } else if (_net && _lily) {
                        showToast("Đang kết nối HSK 1-9 (N16R8)...", 1200);
                        bool okConn = _net->ensureCompanionIp() &&
                                      _lily->connectTo(_net->getCompanionIp(), COMPANION_HSK_TCP_PORT, false);
                        if (!okConn) {
                            okConn = _net->rediscoverCompanion() &&
                                     _lily->connectTo(_net->getCompanionIp(), COMPANION_HSK_TCP_PORT, false);
                        }
                        if (okConn) {
                            showLilyView();
                        } else if (!_net->hasCompanion()) {
                            showToast("Không tìm thấy N16R8 trong LAN", 1800);
                        } else {
                            showToast("Không nối được N16R8:8899", 1800);
                        }
                    }
                }
                return;
            }
            if (ev == BtnEvent::BACK) {
                if (_lily) _lily->stopScan();
                _lilyModePicker = true;
                _lilyScanSel = 0;
                _lilyScanScroll = 0;
                startListAnim(0, 0, true);
                drawLilyScanAll();
                present();
                return;
            }
            if (ev == BtnEvent::RIGHT) {
                if (_lily) {
                    _lily->startScan();
                    _lilyScanSel = 0;
                    _lilyScanScroll = 0;
                    _lilyScanLastCnt = 0;
                    _lilyScanEmptyHintDrawn = false;
                }
                drawLilyScanAll();
                present();
                showToast("Đang quét lại LilyGO...", 800);
                return;
            }
            int total = getLilyScanRowCount();
            if (total == 0) return;
            int oldSel = _lilyScanSel;
            if (ev == BtnEvent::UP)        _lilyScanSel = (_lilyScanSel - 1 + total) % total;
            else if (ev == BtnEvent::DOWN) _lilyScanSel = (_lilyScanSel + 1) % total;
            else if (ev == BtnEvent::OK && _lily) {
                String targetIp;
                uint16_t targetPort = LILYLINK_TCP_PORT;
                bool hasSaved = (_lily->getSavedIp().length() > 0);
                if (hasSaved && _lilyScanSel == 0) {
                    targetIp = _lily->getSavedIp();
                } else {
                    int devIdx = _lilyScanSel - (hasSaved ? 1 : 0);
                    const auto& devs = _lily->getDevices();
                    if (devIdx >= 0 && devIdx < (int)devs.size()) {
                        targetIp = devs[devIdx].ip;
                        targetPort = devs[devIdx].port;
                    }
                }
                if (targetIp.length() > 0) {
                    showToast("Đang kết nối " + targetIp + "...", 1200);
                    if (_lily->connectTo(targetIp, targetPort)) {
                        showLilyView();
                    } else {
                        showToast("Không nối được " + targetIp, 1600);
                    }
                }
                return;
            }
            if (_lilyScanSel < _lilyScanScroll) _lilyScanScroll = _lilyScanSel;
            if (_lilyScanSel >= _lilyScanScroll + 4) _lilyScanScroll = _lilyScanSel - 3;
            if (oldSel != _lilyScanSel) {
                startListAnim(_lilyScanSel, _lilyScanScroll, false, isRepeat);
            }
            break;
        }

        case Screen::LILY_VIEW: {
            if (!_lily) { showHome(); return; }
            const LilyState& st = _lily->getState();
            uint32_t nowMs = millis();

            // Allow smooth hold-repeat on UP/DOWN (deck scroll on Home, volume +/- on study screens)
            bool allowRepeat = (ev == BtnEvent::UP || ev == BtnEvent::DOWN);
            if (isRepeat && !allowRepeat) {
                return;
            }
            // Brief guard right after card flip/advance to eliminate accidental double-tap grading
            if ((st.scr == "front" || st.scr == "back" || st.scr == "example") &&
                !timeReached32(nowMs, _lilyCardGuardMs) && ev != BtnEvent::BACK && ev != BtnEvent::UP && ev != BtnEvent::DOWN) {
                return;
            }

            if (isLilyListScr(st.scr) || !st.valid || st.scr == "empty") {
            if (ev == BtnEvent::BACK) {
                    if (st.valid && (st.scr == "quiz_pick" || st.scr == "loop_pick" || st.scr == "reset_pick")) {
                        _lily->sendCmd("go_home", 0);
                    } else {
                        _lily->disconnect(true);
                        showLilyScan();
                    }
                } else if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    if (st.valid && isLilyListScr(st.scr) && !st.cats.empty()) {
                        int delta = (ev == BtnEvent::UP) ? -1 : 1;
                        _lily->optimisticHomeStep(delta);
                        _lily->sendCmd("home_nav", delta);
                        startLilyHomeAnim(_lily->getState(), false, isRepeat);
                    } else {
                        adjustLilyVolume((ev == BtnEvent::UP) ? 1 : -1);
                    }
                } else if (ev == BtnEvent::OK) {
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("home_sel", 0);
                } else if (ev == BtnEvent::LEFT) {
                    if (_lily && _lily->isN16R8Mode()) {
                        if (st.scr == "reset_pick") {
                            showToast("Bấm OK 2 lần để reset", 900);
                        } else {
                            _lily->sendCmd("check", 0);
                            String picked = (st.sel < st.cats.size()) ? st.cats[st.sel].name : st.cat;
                            showToast("Đã chọn: " + picked, 900);
                        }
                    } else {
                        _lily->sendCmd("screen", 0);
                    }
                } else if (ev == BtnEvent::RIGHT) {
                    _lilyAutoTts = !_lilyAutoTts;
                    drawLilyHeader(_lily->getState(), _lilyProgAnim ? _lilyProgCur : -1.0f);
                    drawLilyBottomBar(_lily->getState());
                    presentRect(0, 0, TFT_WIDTH, 26);
                    presentRect(0, 212, TFT_WIDTH, 28);
                    showToast(_lilyAutoTts ? "Tự phát âm: BẬT" : "Tự phát âm: TẮT", 900);
                }
            } else if (st.scr == "front") {
            if (ev == BtnEvent::BACK) {
                    _lily->sendCmd("go_home", 0);
                } else if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    adjustLilyVolume((ev == BtnEvent::UP) ? 1 : -1);
                } else if (ev == BtnEvent::OK) {
                    _lilyLastHint = st.hint;
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("flip", 0);
                } else if (ev == BtnEvent::LEFT) {
                    bool prevH = st.hint;
                    _lily->optimisticToggleHint();
                    bool nextH = _lily->getState().hint;
                    _lilyLastHint = nextH;
                    _lilyHintFrom = prevH;
                    _lilyHintTo = nextH;
                    _lilyCardAnim = LilyCardAnimKind::HINT_GLIDE;
                    _lilyCardAnimDurMs = 115UL;
                    _lilyCardAnimT0 = nowMs - 16;
                    _lastAnimFrameMs = 0;
                    _lily->sendCmd("hint", 0);
                } else if (ev == BtnEvent::RIGHT) {
                    if (_lily && _lily->isN16R8Mode() && st.hz.length() > 0) {
                        _lily->sendTtsCmd(st.hz);
                    } else if (_net && (_net->isConnected() || _net->hasCompanion()) && st.hz.length() > 0) {
                        _net->sendTtsRequest(st.hz, "zh-CN");
                        showToast("Đang đọc: " + st.hz, 900);
                    } else {
                        showToast("Cần PC hoặc N16R8 để đọc", 1200);
                    }
                }
            } else if (st.scr == "back") {
            if (ev == BtnEvent::BACK) {
                    _lily->sendCmd("go_home", 0);
                } else if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    adjustLilyVolume((ev == BtnEvent::UP) ? 1 : -1);
                } else if (ev == BtnEvent::LEFT) {
                    _lilyLastGradeDir = -1;
                    startLilyFlashAnim(LILY_RED);
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("grade", 0); // GRADE_AGAIN
                } else if (ev == BtnEvent::RIGHT) {
                    _lilyLastGradeDir = 1;
                    startLilyFlashAnim(LILY_GRN);
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("grade", 2); // GRADE_GOOD
                } else if (ev == BtnEvent::OK) {
                    if (st.exZh.length() > 0) {
                        _lilyCardGuardMs = nowMs + 140UL;
                        _lily->sendCmd("example", 0);
                    } else if (_lily && _lily->isN16R8Mode() && st.hz.length() > 0) {
                        _lily->sendTtsCmd(st.hz);
                    } else if (_net && (_net->isConnected() || _net->hasCompanion()) && st.hz.length() > 0) {
                        _net->sendTtsRequest(st.hz, "zh-CN");
                        showToast("Đang đọc: " + st.hz, 900);
                    } else {
                        showToast("Cần PC hoặc N16R8 để đọc", 1200);
                    }
                }
            } else if (st.scr == "example") {
                if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    adjustLilyVolume((ev == BtnEvent::UP) ? 1 : -1);
                } else if (ev == BtnEvent::OK) {
                    String phrase = (st.exZh.length() > 0) ? st.exZh : st.hz;
                    if (_lily && _lily->isN16R8Mode() && phrase.length() > 0) {
                        _lily->sendTtsCmd(phrase);
                    } else if (_net && (_net->isConnected() || _net->hasCompanion()) && phrase.length() > 0) {
                        _net->sendTtsRequest(phrase, "zh-CN");
                        showToast("Đang đọc câu ví dụ...", 1100);
                    } else {
                        showToast("Cần PC hoặc N16R8 để đọc", 1200);
                    }
                } else if (ev == BtnEvent::LEFT) {
                    _lilyLastGradeDir = -1;
                    startLilyFlashAnim(LILY_RED);
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("grade", 0);
                } else if (ev == BtnEvent::RIGHT) {
                    _lilyLastGradeDir = 1;
                    startLilyFlashAnim(LILY_GRN);
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("grade", 2);
                } else if (ev == BtnEvent::BACK) {
                    _lilyCardGuardMs = nowMs + 140UL;
                    _lily->sendCmd("example", 0);
                }
            } else if (st.scr == "quiz") {
                if (isRepeat) return;
            if (ev == BtnEvent::BACK) {
                    _lily->sendCmd("go_home", 0);
                } else if (ev == BtnEvent::OK) {
                    if (st.hz.length() > 0) _lily->sendTtsCmd(st.hz);
                } else if (ev == BtnEvent::UP) {
                    _lily->sendCmd("quiz_ans", 0);
                } else if (ev == BtnEvent::DOWN) {
                    _lily->sendCmd("quiz_ans", 1);
                } else if (ev == BtnEvent::LEFT) {
                    _lily->sendCmd("quiz_ans", 2);
                } else if (ev == BtnEvent::RIGHT) {
                    _lily->sendCmd("quiz_ans", 3);
                }
            } else if (st.scr == "done") {
                if (ev == BtnEvent::UP || ev == BtnEvent::DOWN) {
                    adjustLilyVolume((ev == BtnEvent::UP) ? 1 : -1);
                } else if (ev == BtnEvent::OK || ev == BtnEvent::RIGHT) {
                    _lilyLastGradeDir = 1;
                    _lilyCardGuardMs = nowMs + 160UL;
                    _lily->sendCmd("extra", 0);
                } else if (ev == BtnEvent::BACK || ev == BtnEvent::LEFT) {
                    _lily->sendCmd("go_home", 0);
                }
            }
            break;
        }

        case Screen::TIKTOK_WAIT: {
            if (isRepeat) break;
            if (ev == BtnEvent::BACK) {
                _tkOkPending = false;
                _cancelStreamUntilMs = millis() + 1200UL;
                if (_net && _net->isConnected()) _net->sendStop();
                setPortraitMode(false);
                showHome(true);
            } else if (ev == BtnEvent::DOWN || ev == BtnEvent::UP) {
                _tkOkPending = false;
                const char* act = (ev == BtnEvent::DOWN) ? "next" : "prev";
                drawTikTokStatusScreen("TikTok Feed", (ev == BtnEvent::DOWN) ? "Đang chuyển clip kế..." : "Đang quay lại clip trước...");
                if (_net && _net->isConnected()) _net->sendTikTokAction(act);
            } else if (ev == BtnEvent::OK) {
                uint32_t nowMs = millis();
                if (_tkOkPending && (nowMs - _tkOkPendingMs) <= 320UL) {
                    _tkOkPending = false;
                    flipTikTokRotation();
                } else {
                    _tkOkPending = true;
                    _tkOkPendingMs = nowMs;
                }
            }
            break;
        }

        case Screen::LOADING: {
            if (ev == BtnEvent::BACK) {
                _cancelStreamUntilMs = millis() + 1200UL;
                _net->sendStop();
                returnFromLoading();
            }
            break;
        }

        case Screen::PLAYER: {
            if (_player && _player->isTikTok()) {
            if (ev == BtnEvent::BACK) {
                    _tkOkPending = false;
                    _player->endStream();
                    _net->sendStop();
                    returnFromPlayer();
                } else if (ev == BtnEvent::DOWN || ev == BtnEvent::UP) {
                    if (isRepeat) break;
                    _tkOkPending = false;
                    int8_t sdir = (ev == BtnEvent::DOWN) ? 1 : -1;
                    const char* act = (sdir > 0) ? "next" : "prev";
                    _player->prepareTikTokSwipe();
                    if (_net && _net->isConnected()) _net->sendTikTokAction(act);
                } else if (ev == BtnEvent::OK && !isRepeat) {
                    uint32_t nowMs = millis();
                    if (_tkOkPending && (nowMs - _tkOkPendingMs) <= 320UL) {
                        _tkOkPending = false;
                        flipTikTokRotation();
                    } else {
                        _tkOkPending = true;
                        _tkOkPendingMs = nowMs;
                    }
                }
                break;
            }
            if (_player && _player->isAirPlay()) {
                if (ev == BtnEvent::BACK) {
                    _player->endStream();
                    _net->disconnectAirPlay();
                    showHome(true);
                    showToast("Đã ngắt AirPlay-S3", 1600);
                } else if (ev == BtnEvent::OK && !isRepeat) {
                    _player->setPaused(!_player->isPaused());
                    drawMusicProgressAndVol(false, true);
                }
                break;
            }
            if (ev == BtnEvent::BACK) {
                if (_player->isAudioOnly() && !_player->isPaused()) {
                    returnFromPlayer();
                    showToast("Nhạc nền đang phát • Tạm dừng rồi BACK để tắt", 1800);
                } else {
                    _player->endStream();
                    _net->sendStop();
                    returnFromPlayer();
                }
            } else if (ev == BtnEvent::OK) {
                _player->setPaused(!_player->isPaused());
                if (_player->isAudioOnly()) {
                    drawMusicProgressAndVol(false, true);
                }
            }
            break;
        }

        default:
            break;
    }
}

// ============================================================================
// PERIODIC TICK (FFT Visualizer, Clock, Header Clock, Loading, Toast, Idle)
// ============================================================================
void DisplayUI::tick() {
    uint32_t now = millis();

    // Background 64-bit Clock Tools (999h Stopwatch + Countdown Timer + Daily Alarm) run on ALL screens
    bool swJustCapped = false;
    bool validWall = false;
    int yr = 0, mo = 0, md = 0, hr = 0, mn = 0, sc = 0;
    {
        time_t tWall = time(nullptr);
        if (tWall > 1700000000L) {
            struct tm ti;
            localtime_r(&tWall, &ti);
            validWall = true;
            yr = ti.tm_year + 1900;
            mo = ti.tm_mon + 1;
            md = ti.tm_mday;
            hr = ti.tm_hour;
            mn = ti.tm_min;
            sc = ti.tm_sec;
        }
    }
    AlertKind wasAlert = _clockTools.activeAlert;
    AlertKind firedAlert = _clockTools.tick(monotonicMs64(), validWall, yr, mo, md, hr, mn, sc, swJustCapped);

    if (swJustCapped) {
        if (_player) _player->playShortBeep();
        showToast("Đã đạt tối đa 999 giờ", 2200);
        if (_screen == Screen::CLOCK_WEATHER && _clockPage == 4) {
            drawClockPage();
        }
    }
    if (firedAlert != AlertKind::NONE) {
        wakePanelIfSleeping();
        if (_player) _player->startAlarmRing(45000UL);
        _lastAlarmBlinkMs = now;
        _alarmBlinkOn = true;
        if (_screen == Screen::CLOCK_WEATHER && _clockPage == 5 && firedAlert == AlertKind::TIMER_DONE) {
            drawClockPage();
        } else if (_screen == Screen::PLAYER && _player && !_player->isAudioOnly()) {
            _player->triggerOSD(45000UL);
        } else if (_screen != Screen::BOOT) {
            drawAlarmOverlay();
            present();
        }
    } else if (wasAlert != AlertKind::NONE && _clockTools.activeAlert == AlertKind::NONE) {
        if (_player) _player->stopAlarmRing();
        if (_screen != Screen::BOOT) {
            redrawCurrentScreen();
        }
    }
    if (_clockTools.activeAlert != AlertKind::NONE) {
        if (_screen == Screen::PLAYER && _player && !_player->isAudioOnly()) {
            if (now - _lastAlarmBlinkMs >= 800UL) {
                _lastAlarmBlinkMs = now;
                _player->triggerOSD(2000UL);
            }
        } else if (_screen != Screen::BOOT && (now - _lastAlarmBlinkMs >= 400UL)) {
            _lastAlarmBlinkMs = now;
            _alarmBlinkOn = !_alarmBlinkOn;
            drawAlarmOverlay();
            presentRect(34, 54, 252, 132);
        }
        return;
    }

    // Hold-BOOT 5s Wi-Fi overlay owns the screen while active
    if (_bootHoldActive) {
        return;
    }

    // Active 60 FPS Mini-Game loop
    if (_screen == Screen::GAME_PLAY) {
        _games.tick();
        return;
    }
    if (_screen == Screen::PLAYER && _player && _player->isSwiping()) {
        return;
    }

    // Clear any orphaned animation flag if its screen is no longer active
    if (_homeAnimating && _screen != Screen::HOME) _homeAnimating = false;
    if (_kbAnimating && (_screen != Screen::KEYBOARD || _kbInSuggestBar)) _kbAnimating = false;
    if (_pcAnimating && (_screen != Screen::CLOCK_WEATHER || _clockPage != 3)) _pcAnimating = false;
    if (_listAnimating && !(_screen == Screen::SEARCH_RESULTS || _screen == Screen::RECOMMEND ||
                            _screen == Screen::FAVORITES || _screen == Screen::HISTORY ||
                            _screen == Screen::RADIO || _screen == Screen::TOPICS ||
                            _screen == Screen::SUGGESTIONS || _screen == Screen::GAMES_MENU ||
                            _screen == Screen::PC_APPS || _screen == Screen::PC_SHORTCUTS ||
                            _screen == Screen::SETTINGS || _screen == Screen::LILY_SCAN)) _listAnimating = false;
    if ((_lilyHomeAnim || _lilyCardAnim != LilyCardAnimKind::NONE || _lilyProgAnim || _lilyFlashAnim) &&
        _screen != Screen::LILY_VIEW) {
        _lilyHomeAnim = false;
        _lilyCardAnim = LilyCardAnimKind::NONE;
        _lilyProgAnim = false;
        _lilyFlashAnim = false;
    }

    // Resolve pending single-OK vs double-OK on PC Apps screen
    if (_pcOkPending) {
        if (_screen != Screen::PC_APPS || _pcOkPendingIdx < 0 || _pcOkPendingIdx >= (int)_pcApps.size()) {
            _pcOkPending = false;
            _pcOkPendingIdx = -1;
        } else if ((now - _pcOkPendingMs) >= PC_DBL_CLICK_MS) {
            int idx = _pcOkPendingIdx;
            _pcOkPending = false;
            _pcOkPendingIdx = -1;
            if (_net && _net->isConnected()) {
                const PcAppItem& a = _pcApps[idx];
                _net->sendPcAppExec(a.id, "open");
                showToast("Đang mở " + a.name, 900);
            }
        }
    }

    // 0. 60+ FPS iOS Quartic Ease-Out Animation Engine (Slide / Home / Lists / Keyboard / PC Rings / LilyGO)
    if (now - _lastAnimFrameMs >= 10) {
        if (_slideAnimating) {
            _lastAnimFrameMs = now;
            float t = (float)(now - _slideAnimT0) / 145.0f;
            if (t >= 1.0f) {
                _slideAnimating = false;
                present();
            } else {
                float e = easeOutQuart(t);
                int dx = (int)roundf((float)_slideStartDx * (1.0f - e));
                presentSlideFrame(dx);
            }
            return;
        }
        if (_homeAnimating && _screen == Screen::HOME) {
            _lastAnimFrameMs = now;
            float t = (float)(now - _homeAnimT0) / (float)_homeAnimDurMs;
            if (t >= 1.0f) {
                t = 1.0f;
                _homeAnimating = false;
            }
            float e = easeOutQuart(t);
            _homeCurX = _homeFromX + (_homeToX - _homeFromX) * e;
            _homeCurY = _homeFromY + (_homeToY - _homeFromY) * e;
            drawHomeFrame(_homeCurX, _homeCurY, false);
            return;
        }
        if (_kbAnimating && _screen == Screen::KEYBOARD && !_kbInSuggestBar) {
            _lastAnimFrameMs = now;
            float t = (float)(now - _kbAnimT0) / (float)_kbAnimDurMs;
            if (t >= 1.0f) {
                t = 1.0f;
                _kbAnimating = false;
            }
            float e = easeOutQuart(t);
            _kbCurX = _kbFromX + (_kbToX - _kbFromX) * e;
            _kbCurY = _kbFromY + (_kbToY - _kbFromY) * e;
            _kbCurW = _kbFromW + (_kbToW - _kbFromW) * e;
            _kbCurH = _kbFromH + (_kbToH - _kbFromH) * e;
            drawKbAnimFrame(_kbCurX, _kbCurY, _kbCurW, _kbCurH);
            return;
        }
        if (_listAnimating && (_screen == Screen::SEARCH_RESULTS || _screen == Screen::RECOMMEND ||
                               _screen == Screen::FAVORITES || _screen == Screen::HISTORY ||
                               _screen == Screen::RADIO || _screen == Screen::TOPICS ||
                               _screen == Screen::SUGGESTIONS || _screen == Screen::GAMES_MENU ||
                               _screen == Screen::PC_APPS || _screen == Screen::PC_SHORTCUTS ||
                               _screen == Screen::SETTINGS || _screen == Screen::LILY_SCAN)) {
            _lastAnimFrameMs = now;
            float t = (float)(now - _listAnimT0) / (float)_listAnimDurMs;
            bool isFinal = false;
            if (t >= 1.0f) {
                t = 1.0f;
                isFinal = true;
                _listAnimating = false;
            }
            float e = easeOutQuart(t);
            _listCurSel = _listFromSel + (_listToSel - _listFromSel) * e;
            _listCurScr = _listFromScr + (_listToScr - _listFromScr) * e;
            drawAnimatedListFrame(_listCurSel, _listCurScr, isFinal);
            return;
        }
        if (_pcAnimating && _screen == Screen::CLOCK_WEATHER && _clockPage == 3) {
            _lastAnimFrameMs = now;
            float t = (float)(now - _pcAnimT0) / 300.0f;
            if (t >= 1.0f) {
                t = 1.0f;
                _pcAnimating = false;
            }
            float e = easeOutQuart(t);
            _pcDispCpu  = _pcFromCpu  + (_pcStats.cpuPct  - _pcFromCpu)  * e;
            _pcDispRam  = _pcFromRam  + (_pcStats.ramPct  - _pcFromRam)  * e;
            _pcDispDisk = _pcFromDisk + (_pcStats.diskPct - _pcFromDisk) * e;
            drawPcMonitorPage(false);
            drawPageDots(3);
            presentRect(0, 29, TFT_WIDTH, TFT_HEIGHT - 29);
            return;
        }
        if (_screen == Screen::LILY_VIEW && _lily &&
            (_lilyHomeAnim || _lilyCardAnim != LilyCardAnimKind::NONE || _lilyProgAnim || _lilyFlashAnim)) {
            _lastAnimFrameMs = now;
            const LilyState& st = _lily->getState();

            if (_lilyProgAnim) {
                float t = (float)(now - _lilyProgAnimT0) / 220.0f;
                if (t >= 1.0f) {
                    t = 1.0f;
                    _lilyProgAnim = false;
                }
                _lilyProgCur = _lilyProgFrom + (_lilyProgTo - _lilyProgFrom) * easeOutQuart(t);
                drawLilyProgBar(_lilyProgCur, true);
            }

            if (_lilyFlashAnim) {
                float t = (float)(now - _lilyFlashAnimT0) / 260.0f;
                if (t >= 1.0f) {
                    _lilyFlashAnim = false;
                    drawLilyFlashBar(0, true);
                } else {
                    int w = max(0, (int)roundf((float)TFT_WIDTH * (1.0f - easeOutQuart(t))));
                    drawLilyFlashBar(w, true);
                }
            }

            if (_lilyHomeAnim && isLilyListScr(st.scr)) {
                float t = (float)(now - _lilyHomeAnimT0) / (float)_lilyHomeAnimDurMs;
                if (t >= 1.0f) {
                    t = 1.0f;
                    _lilyHomeAnim = false;
                }
                float e = easeOutQuart(t);
                _lilySelCur = _lilySelFrom + (_lilySelTo - _lilySelFrom) * e;
                _lilyScrCur = _lilyScrFrom + (_lilyScrTo - _lilyScrFrom) * e;
                drawLilyHomeFrame(st, _lilySelCur, _lilyScrCur, false);
                return;
            }
            if (_lilyHomeAnim) _lilyHomeAnim = false;

            if (_lilyCardAnim != LilyCardAnimKind::NONE) {
                float t = (float)(now - _lilyCardAnimT0) / (float)_lilyCardAnimDurMs;
                bool done = false;
                if (t >= 1.0f) {
                    t = 1.0f;
                    done = true;
                }
                float e = easeOutQuart(t);
                LilyCardAnimKind kind = _lilyCardAnim;
                if (done) _lilyCardAnim = LilyCardAnimKind::NONE;

                if (kind == LilyCardAnimKind::SLIDE_IN) {
                    int dx = (int)roundf((float)_lilySlideFromDx * (1.0f - e));
                    drawLilyCardContent(st, dx, -1.0f, -1.0f, 0);
                } else if (kind == LilyCardAnimKind::FLIP_BACK) {
                    drawLilyCardContent(st, 0, e, -1.0f, 0);
                } else if (kind == LilyCardAnimKind::HINT_GLIDE) {
                    float fromF = _lilyHintFrom ? 1.0f : 0.0f;
                    float toF   = _lilyHintTo   ? 1.0f : 0.0f;
                    float hp    = fromF + (toF - fromF) * e;
                    drawLilyCardContent(st, 0, -1.0f, hp, 0);
                } else if (kind == LilyCardAnimKind::EXAMPLE_SLIDE) {
                    int dy = (int)roundf(18.0f * (1.0f - e));
                    drawLilyCardContent(st, 0, -1.0f, -1.0f, dy);
                }
                if (_toastText.length() > 0 && !timeReached32(now, _toastExpireMs)) {
                    drawToastOverlay();
                    present();
                } else {
                    presentRect(8, 36, 304, 170);
                }
                return;
            }
            return;
        }
    }

    // Flush deferred PC sync updates once animations finish
    if (!_listAnimating && !_slideAnimating) {
        if (_pcAppsDirty && _screen == Screen::PC_APPS) {
            _pcAppsDirty = false;
            drawPcAppsAll();
            drawToastOverlay();
            present();
        }
        if (_pcQuickDirty && _screen == Screen::PC_SHORTCUTS) {
            _pcQuickDirty = false;
            drawPcShortcutsAll();
            drawToastOverlay();
            present();
        }
    }

    // Persist debounced LilyGO-mode volume adjustments to NVS & Server
    if (_lilyVolDirty && (now - _lilyVolChangedMs >= 260UL)) {
        _lilyVolDirty = false;
        uint8_t curVol = _player ? _player->getVolume() : _cfg.volume;
        _cfg.volume = curVol;
        Preferences vp;
        vp.begin("ytplayer", false);
        vp.putUChar("vol", curVol);
        vp.end();
        if (_net && _net->isConnected()) {
            _net->sendVolume(curVol);
        }
    }

    // Track server reconnect rising edge & keep PC App list self-healed while open
    bool netConn = (_net && _net->isConnected());
    if (netConn && !_wasNetConnected) {
        if (_screen == Screen::PC_APPS) {
            _lastPcAppsSyncMs = now;
            _net->sendRequestPcApps();
        } else if (_screen == Screen::PC_SHORTCUTS) {
            _net->sendRequestPcQuick();
        }
    } else if (netConn && _screen == Screen::PC_APPS && (now - _lastPcAppsSyncMs >= 5000UL)) {
        _lastPcAppsSyncMs = now;
        _net->sendRequestPcApps();
    }
    _wasNetConnected = netConn;

    // Clear expired toast (defer while an animation is actively gliding)
    if (_toastText.length() > 0 && timeReached32(now, _toastExpireMs) && !isAnimating()) {
        _toastText = "";
        if (_screen != Screen::PLAYER && _screen != Screen::BOOT) {
            redrawCurrentScreen();
        }
    }

    // Sleep Timer countdown: 15s smooth fade-out then stop & DISPOFF (0x28)
    if (_sleepExpireMs != 0 && !_panelSleeping) {
        int32_t remMs = (int32_t)(_sleepExpireMs - now);
        if (remMs <= 0) {
            _sleepExpireMs = 0;
            _cfg.sleepTimerMin = 0;
            if (_net && _net->isConnected()) _net->sendStop();
            if (_player) {
                _player->endStream();
                _player->clearTts();
                _player->setVolume(_sleepStartVol);
            }
            _cfg.volume = _sleepStartVol;
            _panelSleeping = true;
            if (_tft) {
                TftLockGuard lock;
                _tft->writecommand(0x28); // DISPOFF
            }
            return;
        } else if (remMs <= 15000L && (now - _lastSleepFadeMs >= 250UL)) {
            _lastSleepFadeMs = now;
            uint8_t faded = (uint8_t)(((uint32_t)_sleepStartVol * (uint32_t)remMs) / 15000UL);
            if (_player) _player->setVolume(faded);
        }
    }

    // Idle 1-minute auto-transition from HOME -> Clock & Weather
    if (_screen == Screen::HOME && (!_player || !_player->isPlaying())) {
        if (now - _lastActivityMs >= IDLE_CLOCK_TIMEOUT_MS) {
            showClockWeather(0);
            return;
        }
    }

    // Live top-bar clock & Wi-Fi signal update on ALL screens with a header (0.5ms partial push)
    refreshHeaderStatusIfNeeded(now);

    // Clock, Weather, Stopwatch, Timer & Alarm live updates
    if (_screen == Screen::CLOCK_WEATHER) {
        if (_clockPage == 0 && (now - _lastClockTickMs >= 1000)) {
            _lastClockTickMs = now;
            time_t tNow = time(nullptr);
            int curMin = -2;
            if (tNow > 1700000000L) {
                struct tm ti;
                localtime_r(&tNow, &ti);
                curMin = ti.tm_hour * 60 + ti.tm_min;
            }
            if (curMin != _lastClockMin) {
                drawClockPage();
            }
        } else if (_clockPage == 4 && _clockTools.swRunning && (now - _lastSwDrawMs >= 100UL)) {
            _lastSwDrawMs = now;
            drawStopwatchDigitsOnly();
            presentRect(12, 56, 296, 62);
        } else if (_clockPage == 5 && _clockTools.tmRunning && !_clockTools.tmAdjusting) {
            uint64_t remMs = _clockTools.tmCurrentRemainMs(monotonicMs64());
            uint64_t dispSec = (remMs > 0ULL) ? ((remMs + 999ULL) / 1000ULL) : 0ULL;
            if (dispSec != _lastTmDispSec) {
                _lastTmDispSec = dispSec;
                drawTimerDigitsOnly();
                presentRect(12, 56, 296, 84);
            }
        } else if (_clockPage == 6 && !_clockTools.almAdjusting && (now - _lastClockTickMs >= 1000UL)) {
            _lastClockTickMs = now;
            time_t tNow = time(nullptr);
            if (tNow > 1700000000L) {
                struct tm ti;
                localtime_r(&tNow, &ti);
                int curMin = ti.tm_hour * 60 + ti.tm_min;
                if (curMin != _lastAlarmWallMin) {
                    drawClockPage();
                }
            }
        }
        if (_clockPage == 3 && _net && _net->isConnected() && (now - _lastPcReqMs >= 1500UL)) {
            _lastPcReqMs = now;
            _net->sendRequestPcStats();
        }
        if (_net && (_net->isConnected() || _net->hasCompanion()) && (now - _lastWeatherReqMs >= 300000UL)) {
            _lastWeatherReqMs = now;
            _net->sendRequestWeather();
        }
        return;
    }

    // Music Mode real-time 32-bar FFT spectrum + smooth 60 FPS volume + live progress (100% partial pushes!)
    if (_screen == Screen::PLAYER && _player && _player->isAudioOnly()) {
        if (!_musicStaticDrawn) drawMusicPlayerStatic();
        drawMusicSpectrum();
        drawMusicProgressAndVol(false, true);
        return;
    }

    // LilyGO Scanner & Hybrid Native View reactive updates
    if (_screen == Screen::LILY_SCAN && _lily && !_lilyModePicker) {
        size_t cnt = _lily->getDevices().size();
        bool needRedraw = (cnt != _lilyScanLastCnt);
        if (cnt == 0 && _lily->getSavedIp().length() == 0 &&
            !_lilyScanEmptyHintDrawn && (now - _lily->getScanStartMs() >= 1800UL)) {
            _lilyScanEmptyHintDrawn = true;
            needRedraw = true;
        }
        if (needRedraw && !_slideAnimating && !_listAnimating) {
            _lilyScanLastCnt = cnt;
            drawLilyScanAll();
            drawToastOverlay();
            present();
        }
    } else if (_screen == Screen::LILY_VIEW && _lily) {
        if (_lilyVolOsdActive && (int32_t)(now - _lilyVolOsdUntilMs) >= 0) {
            _lilyVolOsdActive = false;
            if (!_slideAnimating) {
                drawLilyHeader(_lily->getState(), _lilyProgAnim ? _lilyProgCur : -1.0f);
                presentRect(0, 0, TFT_WIDTH, 26);
            }
        }
        if (_lily->consumeDisconnected()) {
            bool wasN16 = _lily->wasN16R8Mode();
            bool ok = _lily->reconnectLast();
            if (!ok) {
                delay(150);
                ok = _lily->reconnectLast();
            }
            if (!ok && wasN16 && _net) {
                ok = _net->rediscoverCompanion() &&
                     _lily->connectTo(_net->getCompanionIp(), COMPANION_HSK_TCP_PORT, false);
            }
            if (ok) {
                showToast(wasN16 ? "Đã nối lại N16R8" : "Đã nối lại LilyGO", 1000);
            } else {
                showToast(wasN16 ? "Đã mất kết nối N16R8" : "Đã mất kết nối LilyGO", 1600);
                showLilyScan();
            }
            return;
        }
        String ttsText;
        if (_lily->consumeAutoTts(ttsText)) {
            if (_lilyAutoTts) {
                if (_lily->isN16R8Mode()) {
                    _lily->sendTtsCmd(ttsText);
                } else if (_net && (_net->isConnected() || _net->hasCompanion())) {
                    _net->sendTtsRequest(ttsText, "zh-CN");
                }
            }
        }
        if (_lily->consumeBmpChanged()) {
            const LilyState& st = _lily->getState();
            if (!_slideAnimating && _lilyCardAnim == LilyCardAnimKind::NONE &&
                (st.scr == "front" || st.scr == "back" || st.scr == "quiz")) {
                drawLilyCardContent(st, 0, -1.0f, -1.0f, 0);
                if (_toastText.length() > 0 && !timeReached32(now, _toastExpireMs)) {
                    drawToastOverlay();
                    present();
                } else {
                    presentRect(8, 36, 304, 170);
                }
            }
        }
        if (_lily->consumeStateChanged() && !_slideAnimating) {
            const LilyState& st = _lily->getState();
            bool gotToast = false;
            if (st.toast.length() > 0 && st.toast != _lilyLastToast) {
                _lilyLastToast = st.toast;
                _toastText = st.toast;
                _toastExpireMs = now + 1800UL;
                gotToast = true;
            } else if (st.toast.length() == 0) {
                _lilyLastToast = "";
            }

            uint16_t tgtProg = (st.scr == "done") ? 1000 : st.prog;
            bool firstState = (_lilyLastScr.length() == 0);
            if (st.valid) startLilyProgAnim(tgtProg, firstState);

            String prevScr = _lilyLastScr;
            uint16_t prevCardId = _lilyLastCardId;
            bool prevHint = _lilyLastHint;

            if (st.scr != prevScr || st.cardId != prevCardId) {
                _lilyLastCardId = st.cardId;
                _lilyLastScr = st.scr;
                _lilyCardGuardMs = now + 160UL;
            }

            if (isLilyListScr(st.scr)) {
                bool echoList = (prevScr == st.scr) &&
                                ((int)st.cats.size() == _lilyLastCatCount) &&
                                ((int)st.sel == _lilyHomeTargetSel);
                if (echoList) {
                    if (st.scrOff != _lilyLastScrOff || st.cat != _lilyLastCat) {
                        _lilyLastScrOff = st.scrOff;
                        _lilyLastCat = st.cat;
                        const LilyCatItem* selCat = (st.sel < st.cats.size()) ? &st.cats[st.sel] : nullptr;
                        drawLilyHomeLeftSummary(st, selCat);
                        presentRect(6, 34, 112, 174);
                    }
                    if (gotToast) {
                        drawToastOverlay();
                        present();
                    }
                } else if (prevScr.length() > 0 && prevScr != st.scr) {
                    _lilyCardAnim = LilyCardAnimKind::NONE;
                    _lilyLastScrOff = st.scrOff;
                    _lilyLastCat = st.cat;
                    drawLilyViewAll();
                    drawToastOverlay();
                    int slideDir = (prevScr == "home" && (st.scr == "quiz_pick" || st.scr == "loop_pick" || st.scr == "reset_pick")) ? 1 : -1;
                    startScreenSlide(slideDir);
                } else if (firstState) {
                    _lilyLastScrOff = st.scrOff;
                    _lilyLastCat = st.cat;
                    drawLilyViewAll();
                    drawToastOverlay();
                    present();
                } else {
                    _lilyLastScrOff = st.scrOff;
                    _lilyLastCat = st.cat;
                    startLilyHomeAnim(st, false, false);
                }
            } else if (st.scr == "front") {
                if (prevScr == "front" && st.cardId == prevCardId) {
                    bool echoHint = (st.hint == prevHint);
                    _lilyLastHint = st.hint;
                    if (!echoHint) {
                        _lilyHintFrom = prevHint;
                        _lilyHintTo = st.hint;
                        _lilyCardAnim = LilyCardAnimKind::HINT_GLIDE;
                        _lilyCardAnimDurMs = 115UL;
                        _lilyCardAnimT0 = now - 16;
                        _lastAnimFrameMs = 0;
                    }
                    drawLilyBottomBar(st);
                    presentRect(0, 212, TFT_WIDTH, 28);
                } else if (firstState || prevScr == "home" || prevScr == "loop_pick" || prevScr == "empty") {
                    _lilyHomeAnim = false;
                    _lilyLastHint = st.hint;
                    drawLilyViewAll();
                    drawToastOverlay();
                    if (prevScr == "home" || prevScr == "loop_pick") startScreenSlide(1);
                    else present();
                } else {
                    _lilyHomeAnim = false;
                    _lilyLastHint = st.hint;
                    _lilySlideFromDx = (_lilyLastGradeDir < 0) ? -36 : 44;
                    _lilyLastGradeDir = 1;
                    _lilyCardAnim = LilyCardAnimKind::SLIDE_IN;
                    _lilyCardAnimDurMs = 150UL;
                    _lilyCardAnimT0 = now - 16;
                    _lastAnimFrameMs = 0;
                    drawLilyHeader(st, _lilyProgCur);
                    drawLilyBottomBar(st);
                    presentRect(0, 0, TFT_WIDTH, 26);
                    presentRect(0, 212, TFT_WIDTH, 28);
                }
            } else if (st.scr == "back") {
                if (prevScr == "front" && st.cardId == prevCardId) {
                    _lilyCardAnim = LilyCardAnimKind::FLIP_BACK;
                    _lilyCardAnimDurMs = 145UL;
                    _lilyCardAnimT0 = now - 16;
                    _lastAnimFrameMs = 0;
                    drawLilyHeader(st, _lilyProgCur);
                    drawLilyBottomBar(st);
                    presentRect(0, 0, TFT_WIDTH, 26);
                    presentRect(0, 212, TFT_WIDTH, 28);
                } else if (prevScr == "example" && st.cardId == prevCardId) {
                    _lilyCardAnim = LilyCardAnimKind::EXAMPLE_SLIDE;
                    _lilyCardAnimDurMs = 125UL;
                    _lilyCardAnimT0 = now - 16;
                    _lastAnimFrameMs = 0;
                    drawLilyHeader(st, _lilyProgCur);
                    drawLilyBottomBar(st);
                    presentRect(0, 0, TFT_WIDTH, 26);
                    presentRect(0, 212, TFT_WIDTH, 28);
                } else {
                    _lilyCardAnim = LilyCardAnimKind::NONE;
                    drawLilyViewAll();
                    drawToastOverlay();
                    present();
                }
            } else if (st.scr == "example") {
                if ((prevScr == "back" || prevScr == "example") && st.cardId == prevCardId) {
                    _lilyCardAnim = LilyCardAnimKind::EXAMPLE_SLIDE;
                    _lilyCardAnimDurMs = 125UL;
                    _lilyCardAnimT0 = now - 16;
                    _lastAnimFrameMs = 0;
                    drawLilyHeader(st, _lilyProgCur);
                    drawLilyBottomBar(st);
                    presentRect(0, 0, TFT_WIDTH, 26);
                    presentRect(0, 212, TFT_WIDTH, 28);
                } else {
                    _lilyCardAnim = LilyCardAnimKind::NONE;
                    drawLilyViewAll();
                    drawToastOverlay();
                    present();
                }
            } else {
                _lilyHomeAnim = false;
                _lilyCardAnim = LilyCardAnimKind::NONE;
                drawLilyViewAll();
                drawToastOverlay();
                present();
            }
        }
    }

    // Resolve TikTok single-OK click vs 2xOK 180-deg flip
    if (_tkOkPending && (now - _tkOkPendingMs) > 320UL) {
        _tkOkPending = false;
        if (_screen == Screen::PLAYER && _player && _player->isTikTok()) {
            _player->setPaused(!_player->isPaused());
            _player->triggerOSD(OSD_TIMEOUT_MS);
        } else if (_screen == Screen::TIKTOK_WAIT) {
            drawTikTokStatusScreen("TikTok Feed", "Đang làm mới feed...");
            if (_net && _net->isConnected()) _net->sendTikTokAction("refresh");
        }
    }

    // Loading spinner + 15s timeout
    if (_screen == Screen::LOADING) {
        if (now - _lastAnimMs >= 90) {
            _lastAnimMs = now;
            _bootAnimStep++;
            drawLoadingSpinner(_bootAnimStep);
            presentRect(132, 76, 56, 56);
        }
        if (!_loadingTimedOut && (now - _loadingStartMs >= 15000)) {
            _loadingTimedOut = true;
            returnFromLoading();
        }
        return;
    }

    // Keyboard cursor blink + debounced live suggestions
    if (_screen == Screen::KEYBOARD) {
        if (now - _lastCursorMs >= 500) {
            _lastCursorMs = now;
            _kbCursorOn = !_kbCursorOn;
            drawKeyboardInputBox();
            presentRect(0, 32, TFT_WIDTH, 29);
        }
        if (_suggestDirty && (now - _lastKbEditMs >= 280)) {
            _suggestDirty = false;
            String q = _kbText;
            q.trim();
            if (q.length() > 0 && _net && _net->isConnected()) {
                _net->sendSuggest(q, false);
            }
        }
    }
}
