#include "oled_dashboard.h"
#include "hsk_engine.h"
#include "airplay_receiver.h"
#include "config.h"
#include "vn_fonts.h"
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <time.h>

namespace {

class LGFX_N16_ST7789 : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;
    lgfx::Light_PWM    _light;

public:
    LGFX_N16_ST7789() {
        {
            auto cfg = _bus.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 0;
            cfg.freq_write  = 40000000;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = true;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = TFT_SCLK_PIN;
            cfg.pin_mosi    = TFT_MOSI_PIN;
            cfg.pin_miso    = -1;
            cfg.pin_dc      = TFT_DC_PIN;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs           = TFT_CS_PIN;
            cfg.pin_rst          = TFT_RST_PIN;
            cfg.pin_busy         = -1;
            cfg.memory_width     = TFT_WIDTH;
            cfg.memory_height    = 320;
            cfg.panel_width      = TFT_WIDTH;
            cfg.panel_height     = TFT_HEIGHT;
            cfg.offset_x         = 0;
            cfg.offset_y         = 0;
            cfg.offset_rotation  = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits  = 1;
            cfg.readable         = false;
            cfg.invert           = true;
            cfg.rgb_order        = false;
            cfg.dlen_16bit       = false;
            cfg.bus_shared       = false;
            _panel.config(cfg);
        }
        {
            auto cfg = _light.config();
            cfg.pin_bl      = TFT_BL_PIN;
            cfg.invert      = false;
            cfg.freq        = 12000;
            cfg.pwm_channel = 7;
            _light.config(cfg);
            _panel.setLight(&_light);
        }
        setPanel(&_panel);
    }
};

constexpr uint8_t BL_ACTIVE       = 155;      // ~61% active brightness (power-saving & gentle)
constexpr uint8_t BL_IDLE         = 55;       // ~21% idle/rest dim mode
constexpr uint8_t BL_NIGHT        = 18;       // ~7% night mode (22:30 - 06:30)
constexpr uint32_t IDLE_DIM_MS    = 60000UL;  // 60s inactivity -> enter rest mode

// Clean Midnight OLED-style Palette
constexpr uint16_t C_BG     = 0x0000; // #000000 Pure Black
constexpr uint16_t C_CARD   = 0x10A4; // #101726 Elevated Slate Card
constexpr uint16_t C_BORDER = 0x1948; // #1E2B45 Hairline Border
constexpr uint16_t C_TRACK  = 0x18E6; // #182032 Progress Track
constexpr uint16_t C_TEXT   = 0xFFDF; // #F8FAFC Primary White
constexpr uint16_t C_SUB    = 0x94B7; // #94A3B8 Soft Slate
constexpr uint16_t C_DIM    = 0x5ACA; // #5B6780 Muted Text
constexpr uint16_t C_CYAN   = 0x3DF7; // #38BDF8 Sky Cyan
constexpr uint16_t C_GREEN  = 0x36B3; // #34D399 Emerald
constexpr uint16_t C_AMBER  = 0xFDE4; // #FBBF24 Warm Amber
constexpr uint16_t C_RED    = 0xFB8E; // #FB7185 Coral Red

lgfx::PointerWrapper s_vnWrap14;
lgfx::PointerWrapper s_vnWrap19;
lgfx::PointerWrapper s_vnWrap50;
lgfx::VLWfont        s_vnFont14;
lgfx::VLWfont        s_vnFont19;
lgfx::VLWfont        s_vnFont50;
bool                 s_fontsLoaded = false;

const lgfx::IFont* fontSmall() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont14 : (const lgfx::IFont*)&fonts::Font2;
}

const lgfx::IFont* fontLarge() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont19 : (const lgfx::IFont*)&fonts::Font4;
}

const lgfx::IFont* fontClock() {
    return s_fontsLoaded ? (const lgfx::IFont*)&s_vnFont50 : (const lgfx::IFont*)&fonts::Font6;
}

uint16_t blendCol(uint16_t bg, uint16_t fg, uint8_t alpha) {
    uint16_t inv = 255 - alpha;
    uint32_t br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
    uint32_t fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
    uint32_t r = (br * inv + fr * alpha) / 255;
    uint32_t g = (bgc * inv + fgc * alpha) / 255;
    uint32_t b = (bb * inv + fb * alpha) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

uint16_t pctColor(float pct) {
    if (pct >= 85.0f) return C_RED;
    if (pct >= 60.0f) return C_AMBER;
    return C_GREEN;
}

void drawSlimBar(lgfx::LGFX_Sprite* s, int x, int y, int w, int h, float pct, uint16_t col) {
    int r = max(1, h / 2);
    s->fillSmoothRoundRect(x, y, w, h, r, C_TRACK);
    float clamped = constrain(pct, 0.0f, 100.0f);
    int fillW = (int)roundf((float)w * clamped / 100.0f);
    if (fillW >= h) {
        s->fillSmoothRoundRect(x, y, fillW, h, r, col);
    } else if (fillW > 0) {
        s->fillRect(x, y, fillW, h, col);
    }
}

void drawStatusDotLabel(lgfx::LGFX_Sprite* s, int x, int yMid, uint16_t dotCol, const char* label, uint16_t txtCol) {
    s->fillCircle(x, yMid, 3, dotCol);
    s->setFont(fontSmall());
    s->setTextDatum(ML_DATUM);
    s->setTextColor(txtCol, C_BG);
    s->drawString(label, x + 7, yMid);
}

void drawWeatherIcon(lgfx::LGFX_Sprite* s, int cx, int cy, const String& cond) {
    bool isRain = (cond.indexOf("Mưa") >= 0 || cond.indexOf("mưa") >= 0 ||
                   cond.indexOf("Dông") >= 0 || cond.indexOf("dông") >= 0);
    bool isClear = (cond.indexOf("Quang") >= 0 || cond.indexOf("Nắng") >= 0 ||
                    cond.indexOf("Ít mây") >= 0);

    if (isClear) {
        s->fillCircle(cx, cy, 6, C_AMBER);
        for (int a = 0; a < 8; ++a) {
            float rad = a * 0.785398f;
            int x1 = cx + (int)roundf(cosf(rad) * 8.0f);
            int y1 = cy + (int)roundf(sinf(rad) * 8.0f);
            int x2 = cx + (int)roundf(cosf(rad) * 11.0f);
            int y2 = cy + (int)roundf(sinf(rad) * 11.0f);
            s->drawLine(x1, y1, x2, y2, C_AMBER);
        }
        return;
    }

    // Cloud body
    uint16_t cloudCol = isRain ? C_SUB : C_TEXT;
    s->fillCircle(cx - 5, cy + 1, 5, cloudCol);
    s->fillCircle(cx + 1, cy - 2, 6, cloudCol);
    s->fillCircle(cx + 6, cy + 2, 4, cloudCol);
    s->fillRect(cx - 6, cy + 2, 13, 5, cloudCol);

    if (isRain) {
        s->drawLine(cx - 4, cy + 9, cx - 6, cy + 13, C_CYAN);
        s->drawLine(cx + 1, cy + 9, cx - 1, cy + 13, C_CYAN);
        s->drawLine(cx + 6, cy + 9, cx + 4, cy + 13, C_CYAN);
    }
}

size_t nextUtf8Len(const char* p) {
    uint8_t c = (uint8_t)*p;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return p[1] ? 2 : 1;
    if ((c & 0xF0) == 0xE0) return (p[1] && p[2]) ? 3 : 1;
    if ((c & 0xF8) == 0xF0) return (p[1] && p[2] && p[3]) ? 4 : 1;
    return 1;
}

String truncateUtf8(lgfx::LGFX_Sprite* s, const String& text, int maxW) {
    if (text.length() == 0 || s->textWidth(text) <= maxW) return text;
    const char* raw = text.c_str();
    size_t len = text.length();
    size_t lastOk = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t clen = nextUtf8Len(raw + pos);
        if (pos + clen > len) break;
        String cand = text.substring(0, pos + clen) + "...";
        if (s->textWidth(cand) > maxW) break;
        pos += clen;
        lastOk = pos;
    }
    if (lastOk == 0) return "";
    return text.substring(0, lastOk) + "...";
}

inline bool isCjkCodepoint(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF);
}

inline bool isSkipSymbol(uint32_t cp) {
    return (cp >= 0x1F000) || (cp >= 0x2600 && cp <= 0x27BF) || (cp == 0xFE0F) || (cp == 0x200D);
}

void decodeUtf8(const String& text, std::vector<uint32_t>& out, bool normalizeNewlines = false) {
    out.clear();
    const unsigned char* s = (const unsigned char*)text.c_str();
    size_t i = 0, len = text.length();
    out.reserve(len);
    while (i < len) {
        uint32_t cp = 0;
        uint8_t c = s[i];
        if (c < 0x80) {
            cp = c;
            i++;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
            i += 4;
        } else {
            i++;
            continue;
        }
        if (cp == '\r') continue;
        if (cp == '\n') {
            if (normalizeNewlines) out.push_back(' ');
            continue;
        }
        if (!isSkipSymbol(cp)) out.push_back(cp);
    }
}

void appendUtf8Cp(String& out, uint32_t cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

String encodeUtf8Range(const std::vector<uint32_t>& cps, size_t from, size_t to) {
    String out;
    if (to > cps.size()) to = cps.size();
    out.reserve((to > from) ? (to - from) * 3U : 0U);
    for (size_t i = from; i < to; ++i) {
        appendUtf8Cp(out, cps[i]);
    }
    return out;
}

int countCjkCodepoints(const String& text) {
    std::vector<uint32_t> cps;
    decodeUtf8(text, cps, true);
    int cnt = 0;
    for (uint32_t cp : cps) {
        if (isCjkCodepoint(cp)) cnt++;
    }
    return cnt;
}

int measureMixedWidth(lgfx::LGFX_Sprite* s, const std::vector<uint32_t>& cps,
                      size_t from, size_t to,
                      const lgfx::IFont* vnFont, const lgfx::IFont* cjkFont) {
    if (!s || from >= to || from >= cps.size()) return 0;
    if (to > cps.size()) to = cps.size();
    int total = 0;
    size_t i = from;
    while (i < to) {
        bool cjk = isCjkCodepoint(cps[i]);
        size_t j = i + 1;
        while (j < to && isCjkCodepoint(cps[j]) == cjk) j++;
        s->setFont(cjk ? cjkFont : vnFont);
        total += s->textWidth(encodeUtf8Range(cps, i, j));
        i = j;
    }
    return total;
}

void drawMixedRuns(lgfx::LGFX_Sprite* s, const std::vector<uint32_t>& cps,
                   size_t from, size_t to, int x, int yMid,
                   uint16_t fg, uint16_t bg,
                   const lgfx::IFont* vnFont, const lgfx::IFont* cjkFont) {
    if (!s || from >= to || from >= cps.size()) return;
    if (to > cps.size()) to = cps.size();
    s->setTextDatum(ML_DATUM);
    s->setTextColor(fg, bg);
    int curX = x;
    size_t i = from;
    while (i < to) {
        bool cjk = isCjkCodepoint(cps[i]);
        size_t j = i + 1;
        while (j < to && isCjkCodepoint(cps[j]) == cjk) j++;
        s->setFont(cjk ? cjkFont : vnFont);
        String seg = encodeUtf8Range(cps, i, j);
        s->drawString(seg, curX, yMid);
        curX += s->textWidth(seg);
        i = j;
    }
}

void drawMixedLine(lgfx::LGFX_Sprite* s, const String& text, int x, int yMid, int maxW,
                   uint16_t fg, uint16_t bg, bool centered = false, bool large = false,
                   const lgfx::IFont* cjkOverride = nullptr) {
    if (!s || text.length() == 0 || maxW <= 8) return;
    const lgfx::IFont* vnFont  = large ? fontLarge() : fontSmall();
    const lgfx::IFont* cjkFont = cjkOverride ? cjkOverride : (const lgfx::IFont*)&fonts::efontCN_16;

    std::vector<uint32_t> cps;
    decodeUtf8(text, cps, true);
    while (!cps.empty() && cps.back() == ' ') cps.pop_back();
    if (cps.empty()) return;

    int fullW = measureMixedWidth(s, cps, 0, cps.size(), vnFont, cjkFont);
    if (fullW <= maxW) {
        int drawX = centered ? (x + (maxW - fullW) / 2) : x;
        drawMixedRuns(s, cps, 0, cps.size(), drawX, yMid, fg, bg, vnFont, cjkFont);
        return;
    }

    s->setFont(vnFont);
    int ellW = s->textWidth("...");
    size_t lo = 1, hi = cps.size(), best = 0;
    while (lo <= hi) {
        size_t mid = (lo + hi) >> 1;
        int w = measureMixedWidth(s, cps, 0, mid, vnFont, cjkFont);
        if (w + ellW <= maxW) {
            best = mid;
            lo = mid + 1;
        } else {
            if (mid == 0) break;
            hi = mid - 1;
        }
    }
    int drawW = ellW + (best > 0 ? measureMixedWidth(s, cps, 0, best, vnFont, cjkFont) : 0);
    int drawX = centered ? (x + max(0, (maxW - drawW) / 2)) : x;
    if (best > 0) {
        drawMixedRuns(s, cps, 0, best, drawX, yMid, fg, bg, vnFont, cjkFont);
        drawX += measureMixedWidth(s, cps, 0, best, vnFont, cjkFont);
    }
    s->setFont(vnFont);
    s->setTextDatum(ML_DATUM);
    s->setTextColor(fg, bg);
    s->drawString("...", drawX, yMid);
}

void drawMixedWrapped(lgfx::LGFX_Sprite* s, const String& text, int x, int topY, int maxW,
                      int lineH, int maxLines, uint16_t fg, uint16_t bg,
                      bool large = false, bool centered = false,
                      const lgfx::IFont* cjkOverride = nullptr) {
    if (!s || text.length() == 0 || maxW <= 16 || maxLines <= 0) return;
    const lgfx::IFont* vnFont  = large ? fontLarge() : fontSmall();
    const lgfx::IFont* cjkFont = cjkOverride ? cjkOverride : (const lgfx::IFont*)&fonts::efontCN_16;

    std::vector<uint32_t> cps;
    decodeUtf8(text, cps, true);
    if (cps.empty()) return;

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
            s->setFont(isCjkCodepoint(cp) ? cjkFont : vnFont);
            String oneChar;
            appendUtf8Cp(oneChar, cp);
            int cw = s->textWidth(oneChar);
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
        s->setFont(vnFont);
        int ellW = s->textWidth("...");
        while (last.size() > 1 && measureMixedWidth(s, last, 0, last.size(), vnFont, cjkFont) + ellW > maxW) {
            last.pop_back();
        }
        last.push_back('.');
        last.push_back('.');
        last.push_back('.');
    }

    for (size_t li = 0; li < lines.size(); ++li) {
        int lw = measureMixedWidth(s, lines[li], 0, lines[li].size(), vnFont, cjkFont);
        int drawX = centered ? (x + max(0, (maxW - lw) / 2)) : x;
        int yMid = topY + (int)li * lineH + lineH / 2;
        drawMixedRuns(s, lines[li], 0, lines[li].size(), drawX, yMid, fg, bg, vnFont, cjkFont);
    }
}

} // namespace

struct N16TftImpl {
    LGFX_N16_ST7789 tft;
    lgfx::LGFX_Sprite spr{&tft};
    bool sprOk = false;
};

String OledDashboard::asciiFold(const String& in) {
    String out;
    out.reserve(in.length());
    const unsigned char* s = (const unsigned char*)in.c_str();
    size_t i = 0, len = in.length();
    while (i < len) {
        uint8_t c = s[i];
        if (c < 0x80) {
            out += (char)c;
            i++;
            continue;
        }
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            i += 4;
            continue;
        } else {
            i++;
            continue;
        }

        if (cp == 0x0111) out += 'd';
        else if (cp == 0x0110) out += 'D';
        else if ((cp >= 0xE0 && cp <= 0xE5) || cp == 0x0103 || (cp >= 0x1EA1 && cp <= 0x1EB7 && (cp & 1) == 1) || (cp >= 0x1EA3 && cp <= 0x1EB7)) {
            out += 'a';
        } else if ((cp >= 0xC0 && cp <= 0xC5) || cp == 0x0102 || (cp >= 0x1EA0 && cp <= 0x1EB6 && (cp & 1) == 0)) {
            out += 'A';
        } else if ((cp >= 0xE8 && cp <= 0xEB) || (cp >= 0x1EB9 && cp <= 0x1EC7)) {
            out += (cp & 1 || cp < 0x1EB8) ? 'e' : 'E';
        } else if ((cp >= 0xC8 && cp <= 0xCB)) {
            out += 'E';
        } else if ((cp >= 0xEC && cp <= 0xEF) || cp == 0x0129 || cp == 0x1EC9 || cp == 0x1ECB) {
            out += 'i';
        } else if ((cp >= 0xCC && cp <= 0xCF) || cp == 0x0128 || cp == 0x1EC8 || cp == 0x1ECA) {
            out += 'I';
        } else if ((cp >= 0xF2 && cp <= 0xF6) || cp == 0x01A1 || (cp >= 0x1ECD && cp <= 0x1EE3 && (cp & 1) == 1)) {
            out += 'o';
        } else if ((cp >= 0xD2 && cp <= 0xD6) || cp == 0x01A0 || (cp >= 0x1ECC && cp <= 0x1EE2 && (cp & 1) == 0)) {
            out += 'O';
        } else if ((cp >= 0xF9 && cp <= 0xFC) || cp == 0x0169 || cp == 0x01B0 || (cp >= 0x1EE5 && cp <= 0x1EF1 && (cp & 1) == 1)) {
            out += 'u';
        } else if ((cp >= 0xD9 && cp <= 0xDC) || cp == 0x0168 || cp == 0x01AF || (cp >= 0x1EE4 && cp <= 0x1EF0 && (cp & 1) == 0)) {
            out += 'U';
        } else if (cp == 0xFD || cp == 0x1EF3 || cp == 0x1EF5 || cp == 0x1EF7 || cp == 0x1EF9) {
            out += 'y';
        } else if (cp == 0xDD || cp == 0x1EF2 || cp == 0x1EF4 || cp == 0x1EF6 || cp == 0x1EF8) {
            out += 'Y';
        } else if (cp == 0x2013 || cp == 0x2014) {
            out += '-';
        }
    }
    return out;
}

bool OledDashboard::begin(CompanionStore* store, HttpsWorker* https, HskEngine* hsk, AirPlayReceiver* airplay) {
    _store   = store;
    _https   = https;
    _hsk     = hsk;
    _airplay = airplay;
    if (!_mtx) _mtx = xSemaphoreCreateMutex();

    if (!s_fontsLoaded) {
        s_vnWrap14.set(VN_FONT_14_VLW, sizeof(VN_FONT_14_VLW));
        bool ok14 = s_vnFont14.loadFont(&s_vnWrap14);
        s_vnWrap19.set(VN_FONT_19_VLW, sizeof(VN_FONT_19_VLW));
        bool ok19 = s_vnFont19.loadFont(&s_vnWrap19);
        s_vnWrap50.set(VN_DIGIT_50_VLW, sizeof(VN_DIGIT_50_VLW));
        bool ok50 = s_vnFont50.loadFont(&s_vnWrap50);
        s_fontsLoaded = (ok14 && ok19 && ok50);
    }

    _curBrightness = BL_ACTIVE;
    _targetBrightness = BL_ACTIVE;
    _lastActivityMs = millis();

    _tftImpl = new N16TftImpl();
    if (_tftImpl) {
        _tftImpl->tft.init();
        _tftImpl->tft.setRotation(0);
        _tftImpl->tft.setBrightness(BL_ACTIVE);
        _tftImpl->tft.fillScreen(C_BG);

        _tftImpl->spr.setPsram(true);
        _tftImpl->spr.setColorDepth(16);
        _tftImpl->sprOk = (_tftImpl->spr.createSprite(TFT_WIDTH, TFT_HEIGHT) != nullptr);
        _oledOk = _tftImpl->sprOk;

        if (_tftImpl->sprOk) {
            lgfx::LGFX_Sprite& s = _tftImpl->spr;
            s.fillScreen(C_BG);
            s.fillSmoothRoundRect(18, 66, 204, 108, 14, C_CARD);
            s.drawRoundRect(18, 66, 204, 108, 14, C_BORDER);
            s.setFont(fontLarge());
            s.setTextDatum(MC_DATUM);
            s.setTextColor(C_TEXT, C_CARD);
            s.drawString("ESP32-S3 N16R8", 120, 102);
            s.setFont(fontSmall());
            s.setTextColor(C_CYAN, C_CARD);
            s.drawString("Trợ lý học tập & Phát nhạc", 120, 134);
            s.setTextColor(C_SUB, C_CARD);
            s.drawString("Đang kết nối Wi-Fi...", 120, 154);
            s.pushSprite(0, 0);
            Serial.printf("[TFT] ST7789 240x240 ready (PSRAM sprite OK, VN+CN fonts %s, BL=%u)\n",
                          s_fontsLoaded ? "OK" : "FALLBACK", (unsigned)BL_ACTIVE);
        } else {
            Serial.println("[TFT] ST7789 sprite alloc FAILED");
        }
    }

    _led = new Adafruit_NeoPixel(1, RGB_LED_PIN, NEO_GRB + NEO_KHZ800);
    _led->begin();
    _led->setBrightness(18);
    _led->setPixelColor(0, _led->Color(0, 60, 220));
    _led->show();
    return _oledOk;
}

void OledDashboard::setBacklight(uint8_t level) {
    _targetBrightness = level;
    _curBrightness = level;
    if (_tftImpl) {
        _tftImpl->tft.setBrightness(level);
    }
}

void OledDashboard::wakeDisplay() {
    _lastActivityMs = millis();
    _isIdleDim = false;
}

void OledDashboard::updateTelemetry(const String& json) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return;
    bool playingNow = doc["playing"] | false;
    if (_mtx) xSemaphoreTake(_mtx, portMAX_DELAY);
    _tele.playing    = playingNow;
    _tele.paused     = doc["paused"] | false;
    _tele.espOnline  = doc["esp_online"] | false;
    _tele.title      = String((const char*)(doc["title"] | ""));
    _tele.state      = String((const char*)(doc["state"] | "idle"));
    _tele.host       = String((const char*)(doc["host"] | "PC"));
    _tele.fps        = doc["fps"] | 0.0f;
    _tele.kbps       = doc["kbps"] | 0.0f;
    _tele.posSec     = doc["pos"] | 0;
    _tele.durSec     = doc["dur"] | 0;
    if (doc["cpu"].is<float>() || doc["cpu"].is<int>()) {
        _tele.cpuPct     = doc["cpu"] | 0.0f;
        _tele.ramPct     = doc["ram"] | 0.0f;
        _tele.ramUsedGb  = doc["ram_used"] | 0.0f;
        _tele.ramTotalGb = doc["ram_total"] | 0.0f;
    }
    _tele.lastRxMs = millis();
    _tele.lastFullTeleMs = _tele.lastRxMs;
    if (_mtx) xSemaphoreGive(_mtx);

    if (playingNow && !_wasPcPlaying) {
        wakeDisplay();
    }
    _wasPcPlaying = playingNow;
}

void OledDashboard::markPcAlive(const String& pcIp) {
    if (_mtx) xSemaphoreTake(_mtx, portMAX_DELAY);
    _tele.lastRxMs = millis();
    if ((_tele.host.isEmpty() || _tele.host == "PC") && pcIp.length() > 0) {
        _tele.host = pcIp;
    }
    if (_mtx) xSemaphoreGive(_mtx);
}

bool OledDashboard::isPcOnline() const {
    return (_tele.lastRxMs > 0) && ((millis() - _tele.lastRxMs) < 8000UL);
}

bool OledDashboard::hasLiveTelemetry(uint32_t nowMs) const {
    return (_tele.lastFullTeleMs > 0) && ((nowMs - _tele.lastFullTeleMs) < 8000UL);
}

PcLiveTelemetry OledDashboard::getTelemetryCopy() {
    if (_mtx) xSemaphoreTake(_mtx, portMAX_DELAY);
    PcLiveTelemetry copy = _tele;
    if (_mtx) xSemaphoreGive(_mtx);
    return copy;
}

void OledDashboard::setPage(int page, bool autoCycle) {
    _page = constrain(page, 0, 4);
    _autoCycle = autoCycle;
    _lastPageSwitchMs = millis();
    _lastDrawMs = 0;
    _scrollOffset = 0;
    wakeDisplay();
}

void OledDashboard::cycleButtonPage() {
    if (_autoCycle) {
        setPage(0, false);
    } else if (_page < 4) {
        setPage(_page + 1, false);
    } else {
        setPage(0, true);
    }
}

void OledDashboard::startPomodoro(int workMin, int breakMin) {
    _pomoWorkSec = (uint32_t)constrain(workMin, 1, 90) * 60UL;
    _pomoBreakSec = (uint32_t)constrain(breakMin, 1, 30) * 60UL;
    _pomoActive = true;
    _pomoBreak = false;
    _pomoEndMs = millis() + _pomoWorkSec * 1000UL;
    setPage(4, false);
}

void OledDashboard::stopPomodoro() {
    _pomoActive = false;
    _pomoBreak = false;
    _lastDrawMs = 0;
    wakeDisplay();
}

String OledDashboard::pomodoroJson() const {
    JsonDocument doc;
    uint32_t remSec = 0;
    if (_pomoActive) {
        int32_t diff = (int32_t)(_pomoEndMs - millis());
        remSec = (diff > 0) ? ((uint32_t)diff / 1000UL) : 0;
    }
    doc["active"]        = _pomoActive;
    doc["is_break"]      = _pomoBreak;
    doc["remaining_sec"] = remSec;
    doc["total_sec"]     = _pomoBreak ? _pomoBreakSec : _pomoWorkSec;
    doc["work_min"]      = _pomoWorkSec / 60UL;
    doc["break_min"]     = _pomoBreakSec / 60UL;
    doc["cycles"]        = _pomoCycles;
    String out;
    serializeJson(doc, out);
    return out;
}

void OledDashboard::showBootHoldProgress(uint32_t heldMs, uint32_t targetMs) {
    _bootHoldActive = true;
    _bootHoldMs = heldMs;
    _bootHoldTargetMs = targetMs;
    _lastDrawMs = 0;
    wakeDisplay();
}

void OledDashboard::clearBootHoldProgress() {
    if (_bootHoldActive) {
        _bootHoldActive = false;
        _lastDrawMs = 0;
    }
}

void OledDashboard::showBootReleaseBanner() {
    _bootHoldActive = false;
    wakeDisplay();
    setBacklight(BL_ACTIVE);
    if (!_oledOk || !_tftImpl || !_tftImpl->sprOk) return;

    lgfx::LGFX_Sprite& s = _tftImpl->spr;
    s.fillScreen(C_BG);
    s.fillSmoothRoundRect(16, 42, 208, 156, 14, C_CARD);
    s.drawRoundRect(16, 42, 208, 156, 14, C_GREEN);
    s.setFont(fontLarge());
    s.setTextDatum(MC_DATUM);
    s.setTextColor(C_GREEN, C_CARD);
    s.drawString("Sẵn sàng đổi Wi-Fi", 120, 74);
    s.setTextColor(C_TEXT, C_CARD);
    s.drawString("Hãy thả nút BOOT", 120, 108);
    drawSlimBar(&s, 28, 134, 184, 10, 100.0f, C_GREEN);
    s.setFont(fontSmall());
    s.setTextColor(C_SUB, C_CARD);
    s.drawString("Tự mở AP ngay khi thả", 120, 168);
    s.pushSprite(0, 0);
}

void OledDashboard::showPortalBanner() {
    wakeDisplay();
    setBacklight(BL_ACTIVE);
    if (_led) {
        _led->setPixelColor(0, _led->Color(0, 60, 230));
        _led->show();
    }
    if (!_oledOk || !_tftImpl || !_tftImpl->sprOk) return;

    lgfx::LGFX_Sprite& s = _tftImpl->spr;
    s.fillScreen(C_BG);
    s.fillSmoothRoundRect(14, 24, 212, 192, 14, C_CARD);
    s.drawRoundRect(14, 24, 212, 192, 14, C_CYAN);
    s.setFont(fontLarge());
    s.setTextDatum(MC_DATUM);
    s.setTextColor(C_CYAN, C_CARD);
    s.drawString("Cài đặt Wi-Fi", 120, 54);
    s.drawFastHLine(28, 74, 184, C_BORDER);
    s.setFont(fontSmall());
    s.setTextColor(C_SUB, C_CARD);
    s.drawString("Kết nối Wi-Fi tới mạng:", 120, 98);
    s.setTextColor(C_TEXT, C_CARD);
    s.drawString("N16R8-Companion-Setup", 120, 120);
    s.setTextColor(C_SUB, C_CARD);
    s.drawString("Sau đó mở trình duyệt:", 120, 152);
    s.setFont(fontLarge());
    s.setTextColor(C_GREEN, C_CARD);
    s.drawString("192.168.4.1", 120, 180);
    s.pushSprite(0, 0);
}

void OledDashboard::updateLedAndBacklight(uint32_t nowMs) {
    bool s3Linked = (_hsk && _hsk->isClientConnected());
    if (s3Linked && !_wasS3Linked) {
        wakeDisplay();
        _lastDrawMs = 0;
    }
    _wasS3Linked = s3Linked;
    if (_hsk && _hsk->isStreamingTts()) {
        _lastActivityMs = nowMs;
    }

    time_t nowSec = time(nullptr);
    bool nightQuiet = false;
    if (nowSec > 1700000000L) {
        struct tm ti;
        localtime_r(&nowSec, &ti);
        int hm = ti.tm_hour * 60 + ti.tm_min;
        if (hm >= (22 * 60 + 30) || hm < (6 * 60 + 30)) {
            nightQuiet = true;
        }
    }

    PcLiveTelemetry t = getTelemetryCopy();
    bool pcPlaying = ((nowMs - t.lastRxMs) < 8000UL) && t.playing && !t.paused;
    bool apConn    = (_airplay && (_airplay->isClientConnected() || _airplay->isActive()));
    bool apActive  = (_airplay && _airplay->isActive());
    bool keepAwake = pcPlaying || _pomoActive || apActive || _bootHoldActive;
    if (keepAwake) {
        _lastActivityMs = nowMs;
    }

    if (nightQuiet) {
        _isIdleDim = true;
        _targetBrightness = BL_NIGHT;
    } else if (!keepAwake && (nowMs - _lastActivityMs >= IDLE_DIM_MS)) {
        _isIdleDim = true;
        _targetBrightness = BL_IDLE;
    } else {
        _isIdleDim = false;
        _targetBrightness = BL_ACTIVE;
    }

    // Smooth non-blocking backlight ramp
    if (_tftImpl && _curBrightness != _targetBrightness && (nowMs - _lastFadeMs >= 50UL)) {
        _lastFadeMs = nowMs;
        int diff = (int)_targetBrightness - (int)_curBrightness;
        int step = constrain(diff, -12, 12);
        _curBrightness = (uint8_t)((int)_curBrightness + step);
        _tftImpl->tft.setBrightness(_curBrightness);
    }

    if (!_led) return;
    uint32_t col = 0;
    if (nightQuiet) {
        col = 0;
    } else if (WiFi.status() != WL_CONNECTED && WiFi.getMode() != WIFI_AP && WiFi.getMode() != WIFI_AP_STA) {
        col = _led->Color(0, 60, 230);
    } else if (apConn) {
        col = (_airplay && _airplay->isBridgeLinked()) ? _led->Color(0, 185, 220) : _led->Color(160, 40, 210);
    } else if (isPcOnline()) {
        col = t.playing ? _led->Color(0, 170, 200) : _led->Color(0, 160, 50);
    } else if (s3Linked) {
        col = (_hsk && _hsk->isStreamingTts()) ? _led->Color(0, 170, 200) : _led->Color(0, 150, 90);
    } else {
        col = _led->Color(190, 95, 0);
    }
    if (col != _lastLedColor) {
        _lastLedColor = col;
        _led->setPixelColor(0, col);
        _led->show();
    }
}

void OledDashboard::drawCurrentPage(uint32_t nowMs) {
    if (!_oledOk || !_tftImpl || !_tftImpl->sprOk) return;
    lgfx::LGFX_Sprite* s = &_tftImpl->spr;

    PcLiveTelemetry t = getTelemetryCopy();
    bool pcOn = (t.lastRxMs > 0) && ((nowMs - t.lastRxMs) < 8000UL);
    WeatherSummary ws = _https ? _https->getWeatherSummary() : WeatherSummary{};

    s->fillScreen(C_BG);

    if (_bootHoldActive) {
        s->fillScreen(C_BG);
        s->fillSmoothRoundRect(16, 44, 208, 152, 14, C_CARD);
        s->drawRoundRect(16, 44, 208, 152, 14, C_CYAN);
        s->setFont(fontLarge());
        s->setTextDatum(MC_DATUM);
        s->setTextColor(C_CYAN, C_CARD);
        s->drawString("Đổi mạng Wi-Fi", 120, 74);

        uint32_t remMs = (_bootHoldTargetMs > _bootHoldMs) ? (_bootHoldTargetMs - _bootHoldMs) : 0;
        uint32_t remSec = (remMs + 999UL) / 1000UL;
        char cbuf[32];
        snprintf(cbuf, sizeof(cbuf), "Giữ BOOT thêm %lus...", (unsigned long)remSec);
        s->setFont(fontSmall());
        s->setTextColor(C_AMBER, C_CARD);
        s->drawString(cbuf, 120, 108);

        float pct = (_bootHoldTargetMs > 0) ? ((float)_bootHoldMs * 100.0f / (float)_bootHoldTargetMs) : 100.0f;
        drawSlimBar(s, 28, 134, 184, 10, pct, C_CYAN);

        s->setTextColor(C_SUB, C_CARD);
        s->drawString("Thả ra để hủy", 120, 168);
        s->pushSprite(0, 0);
        return;
    }

    // 1. Minimalist Top Bar (y = 0..28)
    static const char* kPageTitles[5] = {
        "Trang chủ", "Giám sát PC", "Thời tiết & Tin", "Hệ thống", "HSK & Tập trung"
    };
    bool apConn = (_airplay && (_airplay->isClientConnected() || _airplay->isActive()));
    bool apOn   = (_airplay && _airplay->isActive());
    bool apLinked = (_airplay && _airplay->isBridgeLinked());
    bool s3Active = (pcOn && t.espOnline) || (_hsk && _hsk->isClientConnected()) || apLinked;

    const char* rawTitle = apOn ? "AirPlay" : ((_page == 4 && _pomoActive) ? "Pomodoro" : kPageTitles[_page]);
    s->setFont(fontSmall());
    s->setTextDatum(ML_DATUM);
    s->setTextColor(apOn ? C_CYAN : C_TEXT, C_BG);
    s->drawString(truncateUtf8(s, String(rawTitle), apConn ? 92 : 128), 12, 14);

    if (apConn) {
        drawStatusDotLabel(s, 112, 14, apLinked ? C_CYAN : C_GREEN, "AP", C_TEXT);
        drawStatusDotLabel(s, 154, 14, pcOn ? C_GREEN : C_DIM, "PC", pcOn ? C_SUB : C_DIM);
        drawStatusDotLabel(s, 194, 14, s3Active ? C_CYAN : C_AMBER, "S3", s3Active ? C_SUB : C_DIM);
    } else {
        drawStatusDotLabel(s, 148, 14, pcOn ? C_GREEN : C_DIM, "PC", pcOn ? C_SUB : C_DIM);
        drawStatusDotLabel(s, 192, 14, s3Active ? C_CYAN : C_AMBER, "S3", s3Active ? C_SUB : C_DIM);
    }
    s->drawFastHLine(12, 28, 216, C_BORDER);

    // 2. Main Body (y = 36..218)
    if (_page == 0 || (apOn && _autoCycle)) {
        if (apOn) {
            String apTitle = _airplay->getTitle();
            String apArtist = _airplay->getArtist();
            uint8_t apVol = _airplay->getVolume();

            s->fillSmoothRoundRect(12, 36, 216, 178, 12, C_CARD);
            s->drawRoundRect(12, 36, 216, 178, 12, C_CYAN);

            s->fillCircle(26, 54, 4, apLinked ? C_CYAN : C_AMBER);
            s->setFont(fontSmall());
            s->setTextDatum(ML_DATUM);
            s->setTextColor(C_CYAN, C_CARD);
            s->drawString("AirPlay · Airplay-S3", 36, 54);

            s->setTextDatum(MR_DATUM);
            s->setTextColor(apLinked ? C_GREEN : C_AMBER, C_CARD);
            s->drawString(apLinked ? "S3 OK" : "Đợi S3", 216, 54);

            drawMixedWrapped(s, apTitle.length() ? apTitle : String("AirPlay Audio"), 22, 74, 196, 20, 2, C_TEXT, C_CARD, false, false, &fonts::efontCN_16);

            drawMixedLine(s, apArtist.length() ? apArtist : String("iPhone"), 22, 126, 196, C_SUB, C_CARD, false, false, &fonts::efontCN_16);

            drawSlimBar(s, 22, 146, 196, 8, (float)apVol, C_CYAN);

            char vb[36];
            snprintf(vb, sizeof(vb), "Âm lượng: %u%% · Gói: %lu", (unsigned)apVol, (unsigned long)_airplay->getRxPkts());
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_TEXT, C_CARD);
            s->drawString(truncateUtf8(s, vb, 200), 120, 172);

            s->setTextColor(C_DIM, C_CARD);
            s->drawString(truncateUtf8(s, "44.1k ALAC -> 22kHz S3", 200), 120, 196);
        } else if (pcOn && t.playing && t.title.length() > 0) {
            s->fillSmoothRoundRect(12, 36, 216, 178, 12, C_CARD);
            s->drawRoundRect(12, 36, 216, 178, 12, C_BORDER);

            s->fillCircle(26, 54, 4, t.paused ? C_AMBER : C_GREEN);
            s->setFont(fontSmall());
            s->setTextDatum(ML_DATUM);
            s->setTextColor(t.paused ? C_AMBER : C_GREEN, C_CARD);
            s->drawString(t.paused ? "Tạm dừng" : "Đang phát", 36, 54);

            char rateBuf[24];
            snprintf(rateBuf, sizeof(rateBuf), "%.0f fps · %.0fK", t.fps, t.kbps);
            s->setTextDatum(MR_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString(rateBuf, 216, 54);

            drawMixedWrapped(s, t.title, 22, 72, 196, 20, 2, C_TEXT, C_CARD, false, false, &fonts::efontCN_16);

            float progPct = (t.durSec > 0) ? ((float)t.posSec * 100.0f / (float)t.durSec) : 0.0f;
            drawSlimBar(s, 22, 126, 196, 8, progPct, C_CYAN);

            char tmBuf[32];
            snprintf(tmBuf, sizeof(tmBuf), "%02lu:%02lu / %02lu:%02lu",
                     (unsigned long)(t.posSec / 60), (unsigned long)(t.posSec % 60),
                     (unsigned long)(t.durSec / 60), (unsigned long)(t.durSec % 60));
            s->setFont(fontLarge());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_TEXT, C_CARD);
            s->drawString(tmBuf, 120, 162);

            s->setFont(fontSmall());
            s->setTextColor(C_DIM, C_CARD);
            s->drawString(truncateUtf8(s, "Truyền trực tiếp SuperMini", 200), 120, 194);
        } else {
            // Big centered clock: HH:MM (50px) + :SS (19px)
            time_t nowSec = time(nullptr);
            char hmBuf[10];
            char ssBuf[8];
            char dateBuf[40];
            static const char* kWeekdays[7] = {
                "Chủ Nhật", "Thứ Hai", "Thứ Ba", "Thứ Tư", "Thứ Năm", "Thứ Sáu", "Thứ Bảy"
            };

            if (nowSec > 1700000000L) {
                struct tm ti;
                localtime_r(&nowSec, &ti);
                snprintf(hmBuf, sizeof(hmBuf), "%02d:%02d", ti.tm_hour, ti.tm_min);
                snprintf(ssBuf, sizeof(ssBuf), ":%02d", ti.tm_sec);
                snprintf(dateBuf, sizeof(dateBuf), "%s, %02d/%02d/%04d",
                         kWeekdays[ti.tm_wday % 7], ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
            } else {
                uint32_t up = nowMs / 1000UL;
                snprintf(hmBuf, sizeof(hmBuf), "%02lu:%02lu", (up / 3600) % 100, (up / 60) % 60);
                snprintf(ssBuf, sizeof(ssBuf), ":%02lu", up % 60);
                snprintf(dateBuf, sizeof(dateBuf), "Đang đồng bộ giờ NTP...");
            }

            s->setFont(fontClock());
            int wHm = s->textWidth(hmBuf);
            s->setFont(fontLarge());
            int wSs = s->textWidth(ssBuf);
            int startX = (TFT_WIDTH - (wHm + 3 + wSs)) / 2;

            s->setFont(fontClock());
            s->setTextDatum(ML_DATUM);
            s->setTextColor(C_TEXT, C_BG);
            s->drawString(hmBuf, startX, 72);

            s->setFont(fontLarge());
            s->setTextColor(C_CYAN, C_BG);
            s->drawString(ssBuf, startX + wHm + 3, 82);

            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_SUB, C_BG);
            s->drawString(dateBuf, 120, 114);

            // Bottom Weather & HSK mini cards (y=132..214)
            s->fillSmoothRoundRect(12, 132, 130, 82, 12, C_CARD);
            s->drawRoundRect(12, 132, 130, 82, 12, C_BORDER);
            if (ws.valid) {
                drawWeatherIcon(s, 30, 152, ws.condition);
                s->setFont(fontLarge());
                s->setTextDatum(TL_DATUM);
                s->setTextColor(C_AMBER, C_CARD);
                char tb[16];
                snprintf(tb, sizeof(tb), "%.1f°C", ws.tempC);
                s->drawString(tb, 48, 142);

                s->setFont(fontSmall());
                s->setTextColor(C_TEXT, C_CARD);
                s->drawString(truncateUtf8(s, ws.city, 110), 22, 170);
                char hb[28];
                snprintf(hb, sizeof(hb), "Độ ẩm %d%%", ws.humidity);
                s->setTextColor(C_SUB, C_CARD);
                s->drawString(hb, 22, 190);
            } else {
                s->setFont(fontSmall());
                s->setTextDatum(MC_DATUM);
                s->setTextColor(C_SUB, C_CARD);
                s->drawString("Đang tải thời tiết", 77, 173);
            }

            s->fillSmoothRoundRect(150, 132, 78, 82, 12, C_CARD);
            s->drawRoundRect(150, 132, 78, 82, 12, C_BORDER);
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("HSK", 189, 148);
            char mb[16];
            snprintf(mb, sizeof(mb), "%lu", (unsigned long)(_hsk ? _hsk->masteredCount() : 0));
            s->setFont(fontLarge());
            s->setTextColor(C_GREEN, C_CARD);
            s->drawString(mb, 189, 174);
            char ab[20];
            snprintf(ab, sizeof(ab), "Nhạc: %lu", (unsigned long)(_store ? _store->audioCount() : 0));
            s->setFont(fontSmall());
            s->setTextColor(C_DIM, C_CARD);
            s->drawString(truncateUtf8(s, ab, 70), 189, 198);
        }
    } else if (_page == 1) {
        if (!pcOn) {
            s->fillSmoothRoundRect(12, 46, 216, 154, 12, C_CARD);
            s->drawRoundRect(12, 46, 216, 154, 12, C_BORDER);
            s->setFont(fontLarge());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_AMBER, C_CARD);
            s->drawString("PC ngoại tuyến", 120, 98);
            s->setFont(fontSmall());
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("Chế độ độc lập sẵn sàng", 120, 132);
            s->setTextColor(C_GREEN, C_CARD);
            s->drawString("HSK 1-9 & Nhạc offline", 120, 156);
        } else {
            s->fillSmoothRoundRect(12, 36, 216, 30, 10, C_CARD);
            s->drawRoundRect(12, 36, 216, 30, 10, C_BORDER);
            s->setFont(fontSmall());
            s->setTextDatum(ML_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("Máy tính:", 22, 51);
            s->setTextColor(C_TEXT, C_CARD);
            s->drawString(truncateUtf8(s, t.host, 128), 88, 51);

            // CPU Card
            s->fillSmoothRoundRect(12, 74, 216, 54, 12, C_CARD);
            s->drawRoundRect(12, 74, 216, 54, 12, C_BORDER);
            s->setFont(fontSmall());
            s->setTextDatum(TL_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("Vi xử lý (CPU)", 22, 84);
            char cb[16];
            snprintf(cb, sizeof(cb), "%.1f%%", t.cpuPct);
            s->setFont(fontLarge());
            s->setTextDatum(TR_DATUM);
            s->setTextColor(pctColor(t.cpuPct), C_CARD);
            s->drawString(cb, 216, 80);
            drawSlimBar(s, 22, 110, 196, 8, t.cpuPct, pctColor(t.cpuPct));

            // RAM Card
            s->fillSmoothRoundRect(12, 136, 216, 54, 12, C_CARD);
            s->drawRoundRect(12, 136, 216, 54, 12, C_BORDER);
            s->setFont(fontSmall());
            s->setTextDatum(TL_DATUM);
            char rl[32];
            snprintf(rl, sizeof(rl), "RAM %.1f / %.0f GB", t.ramUsedGb, t.ramTotalGb);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString(rl, 22, 146);
            char rb[16];
            snprintf(rb, sizeof(rb), "%.1f%%", t.ramPct);
            s->setFont(fontLarge());
            s->setTextDatum(TR_DATUM);
            s->setTextColor(pctColor(t.ramPct), C_CARD);
            s->drawString(rb, 216, 142);
            drawSlimBar(s, 22, 172, 196, 8, t.ramPct, pctColor(t.ramPct));

            char txBuf[48];
            snprintf(txBuf, sizeof(txBuf), "Luồng: %.0f KB/s  ·  %.0f FPS", t.kbps, t.fps);
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_CYAN, C_BG);
            s->drawString(txBuf, 120, 206);
        }
    } else if (_page == 2) {
        // Weather Card
        s->fillSmoothRoundRect(12, 36, 216, 76, 12, C_CARD);
        s->drawRoundRect(12, 36, 216, 76, 12, C_BORDER);
        if (ws.valid) {
            drawWeatherIcon(s, 34, 58, ws.condition);
            char tb[16];
            snprintf(tb, sizeof(tb), "%.1f°C", ws.tempC);
            s->setFont(fontLarge());
            s->setTextDatum(TL_DATUM);
            s->setTextColor(C_AMBER, C_CARD);
            s->drawString(tb, 54, 46);

            s->setFont(fontSmall());
            s->setTextDatum(TR_DATUM);
            s->setTextColor(C_CYAN, C_CARD);
            s->drawString(truncateUtf8(s, ws.city, 94), 216, 46);

            char hb[24];
            snprintf(hb, sizeof(hb), "Độ ẩm %d%%", ws.humidity);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString(hb, 216, 66);

            s->setTextDatum(TL_DATUM);
            s->setTextColor(C_TEXT, C_CARD);
            s->drawString(truncateUtf8(s, ws.condition, 196), 22, 88);
        } else {
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("Đang cập nhật thời tiết...", 120, 74);
        }

        // VNExpress News Card (Full Vietnamese!)
        s->fillSmoothRoundRect(12, 120, 216, 94, 12, C_CARD);
        s->drawRoundRect(12, 120, 216, 94, 12, C_BORDER);
        s->fillCircle(24, 134, 4, C_RED);
        s->setFont(fontSmall());
        s->setTextDatum(ML_DATUM);
        s->setTextColor(C_RED, C_CARD);
        s->drawString("VNExpress Mới nhất", 34, 134);

        String news = _https ? _https->getFirstHeadline() : "";
        if (news.isEmpty()) news = "Đang tải tin tức mới nhất từ VNExpress...";
        drawMixedWrapped(s, news, 22, 148, 196, 19, 3, C_TEXT, C_CARD, false, false, &fonts::efontCN_16);
    } else if (_page == 3) {
        // IP + Chip Temp
        String ipStr = (WiFi.getMode() == WIFI_AP) ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
        s->fillSmoothRoundRect(12, 36, 216, 32, 10, C_CARD);
        s->drawRoundRect(12, 36, 216, 32, 10, C_BORDER);
        s->setFont(fontSmall());
        s->setTextDatum(ML_DATUM);
        s->setTextColor(C_SUB, C_CARD);
        s->drawString((WiFi.getMode() == WIFI_AP) ? "AP:" : "IP:", 22, 52);
        s->setTextColor(C_CYAN, C_CARD);
        s->drawString(ipStr.c_str(), 48, 52);

        char ctb[16];
        snprintf(ctb, sizeof(ctb), "%.1f°C", temperatureRead());
        s->setTextDatum(MR_DATUM);
        s->setTextColor(C_AMBER, C_CARD);
        s->drawString(ctb, 218, 52);

        // PSRAM card
        size_t psTot = ESP.getPsramSize();
        size_t psFree = ESP.getFreePsram();
        float psUsedPct = (psTot > 0) ? (float)(psTot - psFree) * 100.0f / (float)psTot : 0.0f;
        s->fillSmoothRoundRect(12, 76, 216, 52, 12, C_CARD);
        s->drawRoundRect(12, 76, 216, 52, 12, C_BORDER);
        s->setFont(fontSmall());
        s->setTextDatum(TL_DATUM);
        s->setTextColor(C_SUB, C_CARD);
        s->drawString("PSRAM trống", 22, 86);
        char pb[28];
        snprintf(pb, sizeof(pb), "%.1f / %.1f MB",
                 (float)psFree / (1024.0f * 1024.0f), (float)psTot / (1024.0f * 1024.0f));
        s->setTextDatum(TR_DATUM);
        s->setTextColor(C_TEXT, C_CARD);
        s->drawString(pb, 216, 86);
        drawSlimBar(s, 22, 110, 196, 8, psUsedPct, C_CYAN);

        // LittleFS card
        size_t fsTot = _store ? _store->totalBytes() : 0;
        size_t fsUsed = _store ? _store->usedBytes() : 0;
        float fsPct = (fsTot > 0) ? (float)fsUsed * 100.0f / (float)fsTot : 0.0f;
        s->fillSmoothRoundRect(12, 136, 216, 52, 12, C_CARD);
        s->drawRoundRect(12, 136, 216, 52, 12, C_BORDER);
        s->setFont(fontSmall());
        s->setTextDatum(TL_DATUM);
        s->setTextColor(C_SUB, C_CARD);
        s->drawString("Bộ nhớ Flash", 22, 146);
        char fb[28];
        snprintf(fb, sizeof(fb), "%.1f / %.1f MB",
                 (float)fsUsed / (1024.0f * 1024.0f), (float)fsTot / (1024.0f * 1024.0f));
        s->setTextDatum(TR_DATUM);
        s->setTextColor(C_TEXT, C_CARD);
        s->drawString(fb, 216, 146);
        drawSlimBar(s, 22, 170, 196, 8, fsPct, C_GREEN);

        char foot[48];
        snprintf(foot, sizeof(foot), "%lu thẻ HSK · %lu nhạc offline",
                 (unsigned long)(_hsk ? _hsk->cardCount() : 0),
                 (unsigned long)(_store ? _store->audioCount() : 0));
        s->setFont(fontSmall());
        s->setTextDatum(MC_DATUM);
        s->setTextColor(C_DIM, C_BG);
        s->drawString(truncateUtf8(s, foot, 224), 120, 205);
    } else {
        if (_pomoActive) {
            uint16_t modeCol = _pomoBreak ? C_GREEN : C_RED;
            s->fillSmoothRoundRect(12, 36, 216, 178, 12, C_CARD);
            s->drawRoundRect(12, 36, 216, 178, 12, modeCol);

            s->fillSmoothRoundRect(68, 46, 104, 22, 11, blendCol(C_CARD, modeCol, 45));
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(modeCol, blendCol(C_CARD, modeCol, 45));
            s->drawString(_pomoBreak ? "NGHỈ NGƠI" : "TẬP TRUNG", 120, 57);

            int32_t diff = (int32_t)(_pomoEndMs - nowMs);
            uint32_t rem = (diff > 0) ? ((uint32_t)diff / 1000UL) : 0;
            uint32_t totSec = _pomoBreak ? _pomoBreakSec : _pomoWorkSec;
            char pm[16];
            snprintf(pm, sizeof(pm), "%02lu:%02lu", (unsigned long)(rem / 60UL), (unsigned long)(rem % 60UL));
            s->setFont(fontClock());
            s->setTextColor(C_TEXT, C_CARD);
            s->drawString(pm, 120, 108);

            float pPct = (totSec > 0) ? ((float)(totSec > rem ? (totSec - rem) : 0) * 100.0f / (float)totSec) : 0.0f;
            drawSlimBar(s, 24, 152, 192, 8, pPct, modeCol);

            char cy[40];
            snprintf(cy, sizeof(cy), "Chu kỳ: %lu · BOOT: Đổi trang", (unsigned long)_pomoCycles);
            s->setFont(fontSmall());
            s->setTextColor(C_SUB, C_CARD);
            s->drawString(truncateUtf8(s, cy, 200), 120, 186);
        } else {
            uint32_t cards = _hsk ? _hsk->cardCount() : 0;
            uint32_t mast  = _hsk ? _hsk->masteredCount() : 0;
            uint32_t rev   = _hsk ? _hsk->revToday() : 0;
            uint32_t nnew  = _hsk ? _hsk->newToday() : 0;

            s->fillSmoothRoundRect(12, 36, 216, 66, 12, C_CARD);
            s->drawRoundRect(12, 36, 216, 66, 12, C_BORDER);
            s->setFont(fontSmall());
            s->setTextDatum(ML_DATUM);
            s->setTextColor(C_SUB, C_CARD);
            s->drawString("Tiến độ HSK 1-9", 22, 48);

            char mb[24];
            snprintf(mb, sizeof(mb), "%lu/%lu", (unsigned long)mast, (unsigned long)cards);
            s->setTextDatum(MR_DATUM);
            s->setTextColor(C_GREEN, C_CARD);
            s->drawString(mb, 218, 48);

            float hPct = (cards > 0) ? ((float)mast * 100.0f / (float)cards) : 0.0f;
            drawSlimBar(s, 22, 65, 196, 7, hPct, C_GREEN);

            char stBuf[40];
            snprintf(stBuf, sizeof(stBuf), "Ôn: %lu · Mới: %lu", (unsigned long)rev, (unsigned long)nnew);
            s->setFont(fontSmall());
            s->setTextDatum(MC_DATUM);
            s->setTextColor(C_CYAN, C_CARD);
            s->drawString(stBuf, 120, 87);

            String pHz, pPy, pMn;
            uint8_t pLvl = 1;
            bool pLive = false;
            bool hasPreview = (_hsk && _hsk->getPreviewCard(pHz, pPy, pMn, pLvl, pLive));
            uint16_t cardBd = pLive ? C_CYAN : C_BORDER;
            s->fillSmoothRoundRect(12, 108, 216, 108, 12, C_CARD);
            s->drawRoundRect(12, 108, 216, 108, 12, cardBd);

            if (hasPreview) {
                char lvlTag[16];
                if (pLvl >= 7) strlcpy(lvlTag, "HSK 7-9", sizeof(lvlTag));
                else snprintf(lvlTag, sizeof(lvlTag), "HSK %u", (unsigned)pLvl);
                char hdrBuf[40];
                snprintf(hdrBuf, sizeof(hdrBuf), "%s · %s",
                         pLive ? "Đang học" : "Từ vựng", lvlTag);
                s->setFont(fontSmall());
                s->setTextDatum(MC_DATUM);
                s->setTextColor(pLive ? C_CYAN : C_AMBER, C_CARD);
                s->drawString(hdrBuf, 120, 121);

                bool use24 = (countCjkCodepoints(pHz) <= 7);
                const lgfx::IFont* hzFont = use24
                    ? (const lgfx::IFont*)&fonts::efontCN_24
                    : (const lgfx::IFont*)&fonts::efontCN_16;
                drawMixedLine(s, pHz, 22, 149, 196, C_TEXT, C_CARD, true, true, hzFont);

                s->setFont(fontSmall());
                s->setTextDatum(MC_DATUM);
                s->setTextColor(C_CYAN, C_CARD);
                s->drawString(truncateUtf8(s, pPy, 196), 120, 178);

                drawMixedLine(s, pMn, 22, 198, 196, C_SUB, C_CARD, true, false, &fonts::efontCN_16);
            } else {
                s->setFont(fontSmall());
                s->setTextDatum(MC_DATUM);
                s->setTextColor(C_DIM, C_CARD);
                s->drawString("Chưa nạp kho HSK 1-9", 120, 162);
            }
        }
    }

    // 3. Minimalist Footer (y = 224..240)
    int dotStart = 120 - 28;
    for (int i = 0; i < 5; ++i) {
        int dx = dotStart + i * 14;
        if (i == _page) {
            s->fillSmoothRoundRect(dx - 7, 228, 14, 4, 2, C_CYAN);
        } else {
            s->fillCircle(dx, 230, 2, C_BORDER);
        }
    }
    s->setFont(fontSmall());
    s->setTextDatum(MR_DATUM);
    s->setTextColor(_isIdleDim ? C_DIM : (_autoCycle ? C_GREEN : C_AMBER), C_BG);
    s->drawString(_isIdleDim ? "Nghỉ" : (_autoCycle ? "Tự động" : "Khóa"), 228, 229);

    s->pushSprite(0, 0);
}

void OledDashboard::tick(uint32_t nowMs) {
    updateLedAndBacklight(nowMs);
    if (_pomoActive && (int32_t)(nowMs - _pomoEndMs) >= 0) {
        _pomoBreak = !_pomoBreak;
        if (_pomoBreak) {
            _pomoCycles++;
            _pomoEndMs = nowMs + _pomoBreakSec * 1000UL;
        } else {
            _pomoEndMs = nowMs + _pomoWorkSec * 1000UL;
        }
        _lastDrawMs = 0;
    }
    if (_autoCycle && (nowMs - _lastPageSwitchMs >= 7000UL)) {
        _lastPageSwitchMs = nowMs;
        _page = (_page + 1) % 5;
        _scrollOffset = 0;
    }
    uint32_t drawIntv = (_airplay && _airplay->isActive() && !_bootHoldActive) ? 1000UL : 500UL;
    if (nowMs - _lastDrawMs >= drawIntv) {
        _scrollOffset++;
        drawCurrentPage(nowMs);
        _lastDrawMs = millis();
    }
}
