#include "hsk_engine.h"
#include "config.h"
#include "tts_synth.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>
#include <time.h>

static const char* kDeckNames[8] = {
    "Tất cả", "HSK 1", "HSK 2", "HSK 3", "HSK 4", "HSK 5", "HSK 6", "HSK 7-9"
};

static const uint8_t kGoodIntervals[6] = {1, 3, 7, 14, 30, 60};

bool HskEngine::begin() {
    if (!LittleFS.exists("/hsk")) LittleFS.mkdir("/hsk");
    Preferences prefs;
    prefs.begin("companion", true);
    _activeCat = prefs.isKey("hsk_cat")  ? prefs.getUChar("hsk_cat", 0)  : 0;
    _quizCat   = prefs.isKey("quiz_cat") ? prefs.getUChar("quiz_cat", 0) : 0;
    _loopCat   = prefs.isKey("loop_cat") ? prefs.getUChar("loop_cat", 0) : 0;
    prefs.end();
    if (_activeCat >= 8) _activeCat = 0;
    if (_quizCat >= 8)   _quizCat = 0;
    if (_loopCat >= 8)   _loopCat = 0;
    _selCat = _activeCat;

    if (!_rxBuf) {
        _rxBuf = (uint8_t*)ps_malloc(4096);
        if (!_rxBuf) _rxBuf = (uint8_t*)malloc(4096);
    }
    if (!_bmpScratch) {
        _bmpScratch = (uint8_t*)ps_malloc(300 * 48 / 2 + 16);
        if (!_bmpScratch) _bmpScratch = (uint8_t*)malloc(300 * 48 / 2 + 16);
    }
    bool ok = reload();
    if (!_srvStarted) {
        _srv.begin();
        _srv.setNoDelay(true);
        _srvStarted = true;
        Serial.printf("[HSK] LilyLink server listening on TCP %u\n", (unsigned)LILYLINK_TCP_PORT);
    }
    return ok;
}

void HskEngine::freeAssets() {
    if (_fontFile) _fontFile.close();
    if (_tsvBuf) { free(_tsvBuf); _tsvBuf = nullptr; }
    if (_cards)  { free(_cards);  _cards = nullptr; }
    if (_srs)    { free(_srs);    _srs = nullptr; }
    if (_fontCps){ free(_fontCps);_fontCps = nullptr; }
    _tsvLen = 0;
    _cardCount = 0;
    _fontCount = 0;
}

bool HskEngine::reload() {
    flushSrsIfDirty();
    if (_clientConnected) {
        _client.stop();
        _clientConnected = false;
    }
    freeAssets();
    bool cOk = loadCards();
    bool fOk = loadFont();
    if (cOk) loadSrs();
    Serial.printf("[HSK] Loaded cards=%lu fontGlyphs=%lu\n",
                  (unsigned long)_cardCount, (unsigned long)_fontCount);
    return cOk && fOk;
}

bool HskEngine::loadCards() {
    File f = LittleFS.open("/hsk/cards.tsv", "r");
    if (!f) return false;
    size_t sz = f.size();
    if (sz < 8) { f.close(); return false; }

    _tsvBuf = (char*)ps_malloc(sz + 2);
    if (!_tsvBuf) _tsvBuf = (char*)malloc(sz + 2);
    if (!_tsvBuf) { f.close(); return false; }

    size_t rd = f.read((uint8_t*)_tsvBuf, sz);
    f.close();
    _tsvBuf[rd] = '\n';
    _tsvBuf[rd + 1] = '\0';
    _tsvLen = rd;

    uint32_t lines = 0;
    for (size_t i = 0; i < rd; ++i) {
        if (_tsvBuf[i] == '\n') lines++;
    }
    if (lines == 0) lines = 1;

    _cards = (HskCardRec*)ps_malloc((lines + 1) * sizeof(HskCardRec));
    if (!_cards) _cards = (HskCardRec*)malloc((lines + 1) * sizeof(HskCardRec));
    if (!_cards) return false;

    uint32_t count = 0;
    size_t pos = 0;
    while (pos < rd) {
        size_t lineEnd = pos;
        while (lineEnd < rd && _tsvBuf[lineEnd] != '\n') lineEnd++;
        _tsvBuf[lineEnd] = '\0';
        if (lineEnd > pos && _tsvBuf[lineEnd - 1] == '\r') _tsvBuf[lineEnd - 1] = '\0';

        // Parse 6 tab-separated fields: lvl\thz\tpy\tmn\tex_zh\tex_vi
        uint32_t fOff[6]{};
        size_t cur = pos;
        int fi = 0;
        fOff[fi++] = (uint32_t)cur;
        while (cur < lineEnd && fi < 6) {
            if (_tsvBuf[cur] == '\t') {
                _tsvBuf[cur] = '\0';
                fOff[fi++] = (uint32_t)(cur + 1);
            }
            cur++;
        }
        // Null-terminate any remaining tab inside last field
        if (fi == 6) {
            uint8_t lvl = (uint8_t)atoi(_tsvBuf + fOff[0]);
            if (lvl < 1) lvl = 1;
            if (lvl > 7) lvl = 7;
            if (_tsvBuf[fOff[1]] != '\0') {
                HskCardRec& rec = _cards[count++];
                rec.level   = lvl;
                rec.hzOff   = fOff[1];
                rec.pyOff   = fOff[2];
                rec.mnOff   = fOff[3];
                rec.exZhOff = fOff[4];
                rec.exViOff = fOff[5];
            }
        }
        pos = lineEnd + 1;
    }
    _cardCount = count;
    return _cardCount > 0;
}

bool HskEngine::loadFont() {
    _fontFile = LittleFS.open("/hsk/font48.bin", "r");
    if (!_fontFile) return false;
    uint8_t hdr[16];
    if (_fontFile.read(hdr, 16) != 16 || memcmp(hdr, "HF48", 4) != 0) {
        _fontFile.close();
        return false;
    }
    uint32_t cnt = 0;
    uint16_t w = 48, h = 48;
    memcpy(&cnt, hdr + 4, 4);
    memcpy(&w, hdr + 8, 2);
    memcpy(&h, hdr + 10, 2);
    if (cnt == 0 || cnt > 20000 || w != 48 || h != 48) {
        _fontFile.close();
        return false;
    }
    _fontCps = (uint32_t*)ps_malloc(cnt * sizeof(uint32_t));
    if (!_fontCps) _fontCps = (uint32_t*)malloc(cnt * sizeof(uint32_t));
    if (!_fontCps) { _fontFile.close(); return false; }

    size_t need = cnt * sizeof(uint32_t);
    if (_fontFile.read((uint8_t*)_fontCps, need) != need) {
        free(_fontCps);
        _fontCps = nullptr;
        _fontFile.close();
        return false;
    }
    _fontCount = cnt;
    _fontW = w;
    _fontH = h;
    return true;
}

bool HskEngine::loadSrs() {
    if (_cardCount == 0) return false;
    size_t bytes = (size_t)_cardCount * sizeof(HskSrsRec);
    _srs = (HskSrsRec*)ps_malloc(bytes);
    if (!_srs) _srs = (HskSrsRec*)malloc(bytes);
    if (!_srs) return false;
    memset(_srs, 0, bytes);

    File f = LittleFS.open("/hsk/srs.bin", "r");
    if (f) {
        if (f.size() == bytes) {
            f.read((uint8_t*)_srs, bytes);
        }
        f.close();
    }
    recomputeMasteredLocked();
    return true;
}

void HskEngine::recomputeMasteredLocked() {
    uint32_t m = 0;
    if (_srs && _cardCount > 0) {
        for (uint32_t i = 0; i < _cardCount; ++i) {
            if (_srs[i].reps > 0) m++;
        }
    }
    _masteredCache = m;
}

void HskEngine::saveSrs() {
    if (!_srs || _cardCount == 0) return;
    size_t bytes = (size_t)_cardCount * sizeof(HskSrsRec);
    File f = LittleFS.open("/hsk/srs.tmp", "w");
    if (f) {
        size_t w = f.write((const uint8_t*)_srs, bytes);
        f.close();
        if (w == bytes) {
            LittleFS.remove("/hsk/srs.bin");
            if (LittleFS.rename("/hsk/srs.tmp", "/hsk/srs.bin")) {
                _srsDirty = false;
                return;
            }
        }
        LittleFS.remove("/hsk/srs.tmp");
    }
    File fb = LittleFS.open("/hsk/srs.bin", "w");
    if (fb) {
        fb.write((const uint8_t*)_srs, bytes);
        fb.close();
    }
    _srsDirty = false;
}

void HskEngine::flushSrsIfDirty() {
    if (_srsDirty) saveSrs();
}

bool HskEngine::resetSrs(uint8_t catIdx, bool notify) {
    if (!_cards || !_srs || _cardCount == 0) return false;
    if (catIdx > 7) catIdx = 0;
    for (uint32_t i = 0; i < _cardCount; ++i) {
        if (catIdx == 0 || _cards[i].level == catIdx) {
            _srs[i].reps = 0;
            _srs[i].intervalDays = 0;
            _srs[i].dueDay = 0;
        }
    }
    if (catIdx == 0) {
        _revToday = 0;
        _newToday = 0;
        _quizStreak = 0;
        _quizScore = 0;
    }
    _curCard = 0;
    recomputeMasteredLocked();
    saveSrs();
    if (notify && _clientConnected && (_scr == "home" || _scr == "reset_pick")) {
        sendState(false);
    }
    return true;
}

void HskEngine::saveActiveCat() {
    saveModeCat("hsk_cat", _activeCat);
}

void HskEngine::saveModeCat(const char* key, uint8_t val) {
    Preferences prefs;
    prefs.begin("companion", false);
    prefs.putUChar(key, val);
    prefs.end();
}

uint16_t HskEngine::todayDay() const {
    time_t now = time(nullptr);
    if (now > 1700000000L) {
        return (uint16_t)((now - 1700000000L) / 86400L + 1L);
    }
    return 1;
}

uint32_t HskEngine::masteredCount() const {
    return _masteredCache;
}

void HskEngine::deckCounts(uint8_t catIdx, uint32_t& outRevDue, uint32_t& outNewLeft, uint32_t& outTot) const {
    outRevDue = 0;
    outNewLeft = 0;
    outTot = 0;
    if (!_cards || !_srs || _cardCount == 0) return;
    uint16_t today = todayDay();
    for (uint32_t i = 0; i < _cardCount; ++i) {
        if (catIdx > 0 && _cards[i].level != catIdx) continue;
        outTot++;
        if (_srs[i].reps == 0) {
            outNewLeft++;
        } else if (_srs[i].dueDay <= today) {
            outRevDue++;
        }
    }
}

bool HskEngine::pickNextCard(uint8_t catIdx, bool advancePastCurrent) {
    if (!_cards || !_srs || _cardCount == 0) return false;
    uint16_t today = todayDay();
    uint32_t start = advancePastCurrent ? ((_curCard + 1) % _cardCount) : 0;

    // Pass 1: due reviews or unseen cards
    for (uint32_t off = 0; off < _cardCount; ++off) {
        uint32_t idx = (start + off) % _cardCount;
        if (catIdx > 0 && _cards[idx].level != catIdx) continue;
        if (_extraPractice || _srs[idx].reps == 0 || _srs[idx].dueDay <= today) {
            _curCard = idx;
            return true;
        }
    }
    return false;
}

const char* HskEngine::peekDeckCardHanzi(uint8_t catIdx, uint32_t startIdx, int skipMatches) const {
    if (!_cards || !_srs || !_tsvBuf || _cardCount == 0) return nullptr;
    uint16_t today = todayDay();
    uint32_t start = startIdx % _cardCount;
    int seen = 0;
    for (uint32_t off = 0; off < _cardCount; ++off) {
        uint32_t idx = (start + off) % _cardCount;
        if (catIdx > 0 && _cards[idx].level != catIdx) continue;
        if (_extraPractice || _srs[idx].reps == 0 || _srs[idx].dueDay <= today) {
            if (seen == skipMatches) {
                return _tsvBuf + _cards[idx].hzOff;
            }
            seen++;
        }
    }
    return nullptr;
}

void HskEngine::dropClient() {
    cancelTtsStream();
    clearTtsPrefetchQueue();
    flushSrsIfDirty();
    _client.stop();
    _clientConnected = false;
    _hdrPos = 0;
    _hasHdr = false;
    _payPos = 0;
}

void HskEngine::cancelTtsStream() {
    if (_ttsStreamBuf) {
        free(_ttsStreamBuf);
        _ttsStreamBuf = nullptr;
    }
    _ttsStreamLen = 0;
    _ttsStreamOff = 0;
    _ttsStreamFirst = false;
    _ttsLastChunkMs = 0;
    _ttsStreamStartMs = 0;
    _pendingTtsActive = false;
    _pendingTtsText = "";
}

void HskEngine::startTtsForText(const String& text) {
    cancelTtsStream();
    if (!_clientConnected || text.length() == 0) return;

    uint8_t* buf = nullptr;
    size_t len = 0;
    if (getTtsPcmFromRam("zh-CN", text, buf, len) && buf && len > 0) {
        _ttsStreamBuf = buf;
        _ttsStreamLen = len;
        _ttsStreamOff = 0;
        _ttsStreamFirst = true;
        _ttsLastChunkMs = 0;
        _ttsStreamStartMs = 0;
        setTtsPrefetchPaused(true);
        pumpTtsStream(millis());
    } else {
        requestTtsPriority("zh-CN", text);
        _pendingTtsText = text;
        _pendingTtsActive = true;
        _pendingTtsStartMs = millis();
    }
}

void HskEngine::pumpTtsStream(uint32_t nowMs) {
    if (!_clientConnected) {
        cancelTtsStream();
        return;
    }
    if (_pendingTtsActive) {
        uint8_t* buf = nullptr;
        size_t len = 0;
        if (getTtsPcmFromRam("zh-CN", _pendingTtsText, buf, len) && buf && len > 0) {
            _pendingTtsActive = false;
            _pendingTtsText = "";
            _ttsStreamBuf = buf;
            _ttsStreamLen = len;
            _ttsStreamOff = 0;
            _ttsStreamFirst = true;
            _ttsLastChunkMs = 0;
            _ttsStreamStartMs = 0;
        } else if (nowMs - _pendingTtsStartMs > 6500UL) {
            _pendingTtsActive = false;
            _pendingTtsText = "";
        }
    }

    if (!_ttsStreamBuf || _ttsStreamOff >= _ttsStreamLen) return;

    if (_ttsStreamOff == 0) {
        _ttsStreamStartMs = nowMs;
    }

    // Exact real-time lead pacing: 44250 B/s (~0.3% above 44100 B/s DAC) + 44 KB (~1.02 s) lead.
    // Peaks ~48 KB inside SuperMini's 96 KB ring: 48 KB overflow headroom & ~1.02 s anti-underrun!
    constexpr uint64_t TTS_PACE_BPS   = 44250ULL;
    constexpr uint64_t TTS_LEAD_BYTES = 45056ULL; // 44 KB
    uint64_t elapsedMs = (uint64_t)(nowMs - _ttsStreamStartMs);
    uint64_t allowed   = (elapsedMs * TTS_PACE_BPS) / 1000ULL + TTS_LEAD_BYTES;
    if ((uint64_t)_ttsStreamOff >= allowed) return;

    int maxChunks = (_ttsStreamOff == 0) ? 8 : 2;
    for (int b = 0; b < maxChunks && _ttsStreamOff < _ttsStreamLen && (uint64_t)_ttsStreamOff < allowed; ++b) {
        size_t chunk = min((size_t)2048, _ttsStreamLen - _ttsStreamOff);
        uint8_t fl = _ttsStreamFirst ? 1 : 0;
        if (!sendPacket(LILY_PKT_TTS_PCM, _ttsStreamBuf + _ttsStreamOff, (uint32_t)chunk, fl)) {
            cancelTtsStream();
            return;
        }
        _ttsStreamFirst = false;
        _ttsStreamOff += chunk;
        _ttsLastChunkMs = nowMs;
        yield();
    }
    if (_ttsStreamOff >= _ttsStreamLen) {
        free(_ttsStreamBuf);
        _ttsStreamBuf = nullptr;
        _ttsStreamLen = 0;
        _ttsStreamOff = 0;
    }
}

int HskEngine::findGlyphIndex(uint32_t cp) const {
    if (!_fontCps || _fontCount == 0) return -1;
    int lo = 0, hi = (int)_fontCount - 1;
    while (lo <= hi) {
        int mid = lo + ((hi - lo) >> 1);
        uint32_t v = _fontCps[mid];
        if (v == cp) return mid;
        if (v < cp) lo = mid + 1;
        else        hi = mid - 1;
    }
    return -1;
}

bool HskEngine::sendPacket(uint8_t type, const void* data, uint32_t len, uint8_t flags) {
    if (!_clientConnected || !_client.connected()) return false;
    LilyPktHdr hdr{LILY_PROTO_MAGIC, type, flags, len};
    if (len > 0 && data && len <= 2048) {
        memcpy(_txPktBuf, &hdr, sizeof(hdr));
        memcpy(_txPktBuf + sizeof(hdr), data, len);
        size_t total = sizeof(hdr) + (size_t)len;
        if (_client.write(_txPktBuf, total) != total) {
            dropClient();
            return false;
        }
        return true;
    }
    if (_client.write((const uint8_t*)&hdr, sizeof(hdr)) != sizeof(hdr)) {
        dropClient();
        return false;
    }
    if (len > 0 && data) {
        if (_client.write((const uint8_t*)data, len) != len) {
            dropClient();
            return false;
        }
    }
    return true;
}

bool HskEngine::sendHanziBitmap(uint16_t cardId, const char* hzUtf8) {
    if (!_fontFile || !_fontCps || !_bmpScratch || !hzUtf8) return false;

    uint32_t cps[6]{};
    int nChars = 0;
    const unsigned char* p = (const unsigned char*)hzUtf8;
    while (*p && nChars < 6) {
        uint32_t cp = 0;
        if (*p < 0x80) {
            cp = *p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            cp = ((*p & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            cp = ((*p & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            cp = ((*p & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            p += 4;
        } else {
            p++;
            continue;
        }
        if (cp >= 0x20) cps[nChars++] = cp;
    }
    if (nChars == 0) return false;

    uint16_t w = (uint16_t)(nChars * 48);
    uint16_t h = 48;
    size_t dstStride = w / 2U; // 24 * nChars
    size_t pixBytes = dstStride * h;
    uint8_t* dst = _bmpScratch + 6;
    memset(dst, 0, pixBytes);

    uint8_t glyph[48 * 24];
    size_t tableBase = 16UL + (size_t)_fontCount * 4UL;
    for (int ci = 0; ci < nChars; ++ci) {
        int gi = findGlyphIndex(cps[ci]);
        if (gi < 0) continue;
        size_t fOff = tableBase + (size_t)gi * (48UL * 24UL);
        _fontFile.seek(fOff);
        if (_fontFile.read(glyph, sizeof(glyph)) != sizeof(glyph)) continue;
        for (int row = 0; row < 48; ++row) {
            memcpy(dst + (size_t)row * dstStride + (size_t)ci * 24UL, glyph + (size_t)row * 24UL, 24);
        }
    }

    memcpy(_bmpScratch + 0, &cardId, 2);
    memcpy(_bmpScratch + 2, &w, 2);
    memcpy(_bmpScratch + 4, &h, 2);
    return sendPacket(LILY_PKT_HANZI_BMP, _bmpScratch, (uint32_t)(6 + pixBytes));
}

bool HskEngine::sendState(bool autoTts, const char* toastMsg) {
    if (!_clientConnected) return false;

    JsonDocument doc;
    uint8_t modeCat = (_scr == "quiz" || _scr == "quiz_pick") ? _quizCat
                    : (_scr == "loop_pick" || _autoLoop)    ? _loopCat
                    : _activeCat;
    doc["bat"] = 100;
    doc["usb"] = true;
    doc["scr_off"] = false;
    doc["cat"] = kDeckNames[modeCat];
    doc["rev"] = _revToday;
    doc["new_today"] = _newToday;
    doc["mastered"] = masteredCount();
    doc["total"] = _cardCount;
    if (toastMsg && toastMsg[0]) doc["toast"] = toastMsg;

    if (!isReady()) {
        doc["scr"] = "empty";
        doc["due"] = 0;
        doc["new"] = 0;
        doc["prog"] = 0;
    } else if (_scr == "home") {
        uint32_t revD = 0, newL = 0, tot = 0;
        deckCounts(_activeCat, revD, newL, tot);
        doc["scr"] = "home";
        doc["due"] = revD;
        doc["new"] = newL;
        doc["prog"] = (tot > 0) ? ((tot - min(tot, revD + newL)) * 1000UL / tot) : 0;
        doc["sel"] = _selCat;
        JsonArray cats = doc["cats"].to<JsonArray>();
        for (uint8_t c = 0; c < 8; ++c) {
            uint32_t cr = 0, cn = 0, ct = 0;
            deckCounts(c, cr, cn, ct);
            JsonObject o = cats.add<JsonObject>();
            o["n"] = kDeckNames[c];
            o["due"] = cr + cn;
            o["tot"] = ct;
        }
        JsonObject qz = cats.add<JsonObject>();
        qz["n"] = "Trắc nghiệm Quiz";
        qz["due"] = 0;
        qz["tot"] = 0;
        JsonObject al = cats.add<JsonObject>();
        al["n"] = "Nghe thụ động";
        al["due"] = 0;
        al["tot"] = 0;
        JsonObject rs = cats.add<JsonObject>();
        rs["n"] = "Reset tiến độ";
        rs["due"] = 0;
        rs["tot"] = 0;
    } else if (_scr == "quiz_pick" || _scr == "loop_pick" || _scr == "reset_pick") {
        uint32_t revD = 0, newL = 0, tot = 0;
        deckCounts(modeCat, revD, newL, tot);
        doc["scr"] = _scr;
        doc["due"] = revD;
        doc["new"] = newL;
        doc["prog"] = (tot > 0) ? ((tot - min(tot, revD + newL)) * 1000UL / tot) : 0;
        doc["sel"] = _selCat;
        JsonArray cats = doc["cats"].to<JsonArray>();
        for (uint8_t c = 0; c < 8; ++c) {
            uint32_t cr = 0, cn = 0, ct = 0;
            deckCounts(c, cr, cn, ct);
            uint32_t dueVal = cr + cn;
            if (_scr == "reset_pick" && _cards && _srs) {
                uint32_t mast = 0;
                for (uint32_t i = 0; i < _cardCount; ++i) {
                    if ((c == 0 || _cards[i].level == c) && _srs[i].reps > 0) mast++;
                }
                dueVal = mast;
            }
            JsonObject o = cats.add<JsonObject>();
            o["n"] = kDeckNames[c];
            o["due"] = dueVal;
            o["tot"] = ct;
        }
    } else if (_scr == "done") {
        doc["scr"] = "done";
        doc["due"] = 0;
        doc["new"] = 0;
        doc["prog"] = 1000;
    } else {
        if (_curCard >= _cardCount) _curCard = 0;
        uint32_t revD = 0, newL = 0, tot = 0;
        deckCounts(modeCat, revD, newL, tot);
        const HskCardRec& c = _cards[_curCard];
        const HskSrsRec& s = _srs[_curCard];
        uint16_t cardId = (uint16_t)((_curCard + 1U) & 0xFFFFU);
        const char* hz = _tsvBuf + c.hzOff;

        if (_scr == "front" || (_scr == "quiz" && _quizResult < 0)) {
            if (autoTts) sendHanziBitmap(cardId, hz);
            if (_scr == "front") {
                const char* exZh = _tsvBuf + c.exZhOff;
                if (exZh[0]) prefetchTtsAsync("zh-CN", exZh);
                if (!_autoLoop) {
                    const char* next1 = peekDeckCardHanzi(modeCat, _curCard + 1, 0);
                    if (next1 && next1[0]) prefetchTtsAsync("zh-CN", next1);
                    const char* next2 = peekDeckCardHanzi(modeCat, _curCard + 1, 1);
                    if (next2 && next2[0]) prefetchTtsAsync("zh-CN", next2);
                }
            }
            if (!autoTts) prefetchTtsAsync("zh-CN", hz);
        }

        doc["scr"] = _scr;
        doc["due"] = revD;
        doc["new"] = newL;
        doc["prog"] = (tot > 0) ? ((tot - min(tot, revD + newL)) * 1000UL / tot) : 0;
        doc["id"] = cardId;
        doc["hz"] = hz;
        doc["py"] = _tsvBuf + c.pyOff;
        doc["hint"] = _hint;
        doc["mn"] = _tsvBuf + c.mnOff;
        doc["ex_zh"] = _tsvBuf + c.exZhOff;
        doc["ex_vi"] = _tsvBuf + c.exViOff;
        doc["auto_loop"] = _autoLoop;
        int nextIdx = min(5, (int)s.reps);
        doc["good_d"] = kGoodIntervals[nextIdx];
        doc["hard_d"] = 1;
        doc["easy_d"] = kGoodIntervals[min(5, nextIdx + 1)];
        if (autoTts && (_scr == "front" || (_scr == "quiz" && _quizResult < 0))) doc["auto_tts"] = true;
        if (_scr == "quiz") {
            JsonArray opts = doc["quiz_opts"].to<JsonArray>();
            for (int oi = 0; oi < 4; ++oi) opts.add(_quizOpts[oi]);
            doc["quiz_res"]     = _quizResult;
            doc["quiz_correct"] = _quizCorrectIdx;
            doc["quiz_streak"]  = _quizStreak;
            doc["quiz_score"]   = _quizScore;
        }
    }

    String out;
    serializeJson(doc, out);
    return sendPacket(LILY_PKT_STATE, out.c_str(), out.length());
}

uint32_t HskEngine::pickRandomQuizCard(uint8_t catIdx, uint32_t excludeCard) const {
    if (!isReady()) return 0;
    uint32_t matchCnt = 0;
    for (uint32_t i = 0; i < _cardCount; ++i) {
        if (catIdx == 0 || _cards[i].level == catIdx) matchCnt++;
    }
    if (matchCnt == 0) return 0;

    uint32_t chosen = 0;
    for (int tries = 0; tries < 4; ++tries) {
        uint32_t targetSkip = esp_random() % matchCnt;
        uint32_t seen = 0;
        for (uint32_t i = 0; i < _cardCount; ++i) {
            if (catIdx > 0 && _cards[i].level != catIdx) continue;
            if (seen == targetSkip) {
                chosen = i;
                break;
            }
            seen++;
        }
        if (matchCnt <= 1 || chosen != excludeCard) break;
    }
    return chosen;
}

void HskEngine::prefetchNextQuizCard(uint8_t catIdx, uint32_t excludeCard) {
    if (!isReady() || !_tsvBuf) return;
    _quizNextCard = pickRandomQuizCard(catIdx, excludeCard);
    _quizNextValid = true;
    const char* nextHz = _tsvBuf + _cards[_quizNextCard].hzOff;
    if (nextHz && nextHz[0]) prefetchTtsAsync("zh-CN", nextHz);
}

bool HskEngine::startQuizRound() {
    if (!isReady()) return false;
    if (_quizNextValid && _quizNextCard < _cardCount &&
        (_quizCat == 0 || _cards[_quizNextCard].level == _quizCat)) {
        _curCard = _quizNextCard;
    } else {
        _curCard = pickRandomQuizCard(_quizCat, _curCard);
    }
    _quizNextValid = false;

    const HskCardRec& target = _cards[_curCard];
    String targetMn = String(_tsvBuf + target.mnOff);
    String dist[3];
    int got = 0;
    uint8_t lvl = target.level;
    for (int attempt = 0; attempt < 400 && got < 3; ++attempt) {
        uint32_t idx = esp_random() % _cardCount;
        if (idx == _curCard) continue;
        if (attempt < 250 && _cards[idx].level != lvl) continue;
        String cand = String(_tsvBuf + _cards[idx].mnOff);
        if (cand.isEmpty() || cand == targetMn) continue;
        bool dup = false;
        for (int k = 0; k < got; ++k) {
            if (dist[k] == cand) { dup = true; break; }
        }
        if (!dup) dist[got++] = cand;
    }
    while (got < 3) {
        dist[got] = "Từ HSK #" + String(got + 1);
        got++;
    }

    String pool[4] = {targetMn, dist[0], dist[1], dist[2]};
    uint8_t ord[4] = {0, 1, 2, 3};
    for (int i = 3; i > 0; --i) {
        int j = (int)(esp_random() % (uint32_t)(i + 1));
        uint8_t tmp = ord[i];
        ord[i] = ord[j];
        ord[j] = tmp;
    }
    for (int i = 0; i < 4; ++i) {
        _quizOpts[i] = pool[ord[i]];
        if (ord[i] == 0) _quizCorrectIdx = (uint8_t)i;
    }
    _quizResult = -1;
    _quizNextAtMs = 0;
    _autoLoop = false;
    _scr = "quiz";
    _hint = false;
    bool ok = sendState(true);
    prefetchNextQuizCard(_quizCat, _curCard);
    return ok;
}

void HskEngine::advanceAutoLoop(uint32_t nowMs) {
    if (!_autoLoop || !_clientConnected || !isReady()) return;
    if (_scr != "front" && _scr != "example") return;
    if (isStreamingTts() || _pendingTtsActive) {
        _autoLoopNextMs = 0;
        return;
    }
    if (_autoLoopNextMs == 0) {
        // Account for SuperMini's ~0.93s ring lead + 0.19s I2S DMA tail so long sentences finish completely cleanly
        _autoLoopNextMs = nowMs + ((_scr == "front") ? 2200UL : 3400UL);
        return;
    }
    if ((int32_t)(nowMs - _autoLoopNextMs) < 0) return;
    _autoLoopNextMs = 0;

    if (_scr == "front") {
        if (_curCard >= _cardCount) _curCard = 0;
        _scr = "example";
        sendState(false);
        String ex(_tsvBuf + _cards[_curCard].exZhOff);
        if (ex.isEmpty()) ex = String(_tsvBuf + _cards[_curCard].hzOff);
        startTtsForText(ex);
        const char* nextHz = peekDeckCardHanzi(_loopCat, _curCard + 1, 0);
        if (nextHz && nextHz[0]) prefetchTtsAsync("zh-CN", nextHz);
    } else {
        if (!pickNextCard(_loopCat, true)) {
            _curCard = 0;
            bool prevExtra = _extraPractice;
            _extraPractice = true;
            pickNextCard(_loopCat, false);
            _extraPractice = prevExtra;
        }
        _scr = "front";
        _hint = false;
        sendState(true);
    }
}

void HskEngine::handleCommand(const String& cmd, int32_t arg, const String& textArg) {
    if (cmd == "bye") {
        _autoLoop = false;
        _quizNextAtMs = 0;
        _resetArmedCat = -1;
        dropClient();
        return;
    }
    if (cmd == "tts") {
        if (!isReady()) return;
        if (_curCard >= _cardCount) _curCard = 0;
        String phrase = textArg;
        if (phrase.isEmpty()) phrase = String(_tsvBuf + _cards[_curCard].hzOff);
        startTtsForText(phrase);
        return;
    }
    if (cmd == "sync") {
        _autoLoop = false;
        _quizNextAtMs = 0;
        _resetArmedCat = -1;
        if (!isReady()) {
            _scr = "empty";
            sendState(false, "Chưa nạp bộ thẻ HSK 1-9 lên N16R8");
            return;
        }
        _scr = "home";
        _selCat = _activeCat;
        const char* firstHz = peekDeckCardHanzi(_activeCat, 0, 0);
        if (firstHz && firstHz[0]) prefetchTtsAsync("zh-CN", firstHz);
        sendState(false);
        return;
    }
    if (!isReady()) {
        _scr = "empty";
        sendState(false);
        return;
    }

    if (cmd == "home_nav") {
        uint8_t mod = (_scr == "home") ? 11 : 8;
        _selCat = (uint8_t)((((int)_selCat + (int)arg) % mod + mod) % mod);
        _resetArmedCat = -1;
        if (_scr != "quiz_pick" && _scr != "loop_pick" && _scr != "reset_pick") _scr = "home";
        if (_scr == "quiz_pick") {
            prefetchNextQuizCard(_selCat, 0xFFFFFFFFUL);
        } else if (_selCat < 8) {
            const char* firstHz = peekDeckCardHanzi(_selCat, 0, 0);
            if (firstHz && firstHz[0]) prefetchTtsAsync("zh-CN", firstHz);
        }
        sendState(false);
    } else if (cmd == "check") {
        if (_scr == "home" && _selCat < 8) {
            if (_activeCat != _selCat) {
                _activeCat = _selCat;
                saveActiveCat();
            }
            const char* firstHz = peekDeckCardHanzi(_activeCat, 0, 0);
            if (firstHz && firstHz[0]) prefetchTtsAsync("zh-CN", firstHz);
            sendState(false);
        } else if (_scr == "quiz_pick" && _selCat < 8) {
            if (_quizCat != _selCat) {
                _quizCat = _selCat;
                saveModeCat("quiz_cat", _quizCat);
            }
            sendState(false);
        } else if (_scr == "loop_pick" && _selCat < 8) {
            if (_loopCat != _selCat) {
                _loopCat = _selCat;
                saveModeCat("loop_cat", _loopCat);
            }
            sendState(false);
        }
    } else if (cmd == "quiz_start") {
        cancelTtsStream();
        clearTtsPrefetchQueue();
        _quizStreak = 0;
        _quizScore = 0;
        startQuizRound();
    } else if (cmd == "quiz_ans") {
        if (_scr == "quiz" && _quizResult < 0 && arg >= 0 && arg < 4) {
            if ((uint8_t)arg == _quizCorrectIdx) {
                _quizResult = 1;
                _quizStreak++;
                _quizScore += 10;
            } else {
                _quizResult = 0;
                _quizStreak = 0;
            }
            _quizNextAtMs = millis() + 1300UL;
            sendState(false);
        }
    } else if (cmd == "auto_loop") {
        _autoLoop = !_autoLoop;
        _autoLoopNextMs = 0;
        sendState(false, _autoLoop ? "Nghe thụ động: Bật" : "Nghe thụ động: Tắt");
    } else if (cmd == "home_sel" || cmd == "screen") {
        cancelTtsStream();
        clearTtsPrefetchQueue();
        if (_scr == "quiz_pick") {
            _quizCat = (_selCat < 8) ? _selCat : 0;
            saveModeCat("quiz_cat", _quizCat);
            _quizStreak = 0;
            _quizScore = 0;
            startQuizRound();
            return;
        }
        if (_scr == "loop_pick") {
            _loopCat = (_selCat < 8) ? _selCat : 0;
            saveModeCat("loop_cat", _loopCat);
            _autoLoop = true;
            _autoLoopNextMs = 0;
            _extraPractice = true;
            pickNextCard(_loopCat, false);
            _scr = "front";
            _hint = false;
            sendState(true, "Nghe thụ động: Bật");
            return;
        }
        if (_scr == "reset_pick") {
            uint8_t target = (_selCat < 8) ? _selCat : 0;
            if (_resetArmedCat != (int8_t)target) {
                _resetArmedCat = (int8_t)target;
                String msg = String("Bấm OK lần nữa để reset ") + kDeckNames[target];
                sendState(false, msg.c_str());
            } else {
                _resetArmedCat = -1;
                resetSrs(target, false);
                _scr = "home";
                _selCat = target;
                String msg = String("Đã reset tiến độ ") + kDeckNames[target] + "!";
                sendState(false, msg.c_str());
            }
            return;
        }
        if (_selCat == 8) {
            _autoLoop = false;
            _scr = "quiz_pick";
            _selCat = _quizCat;
            prefetchNextQuizCard(_quizCat, 0xFFFFFFFFUL);
            sendState(false);
            return;
        }
        if (_selCat == 9) {
            _autoLoop = false;
            _scr = "loop_pick";
            _selCat = _loopCat;
            sendState(false);
            return;
        }
        if (_selCat == 10) {
            _autoLoop = false;
            _scr = "reset_pick";
            _selCat = _activeCat;
            _resetArmedCat = -1;
            sendState(false);
            return;
        }
        _autoLoop = false;
        if (_activeCat != _selCat) {
            _activeCat = _selCat;
            saveActiveCat();
        }
        _extraPractice = false;
        if (pickNextCard(_activeCat, false)) {
            _scr = "front";
            _hint = false;
            sendState(true);
        } else {
            _scr = "done";
            sendState(false);
        }
    } else if (cmd == "go_home") {
        bool wasAutoLoop = _autoLoop;
        String prevScr = _scr;
        _autoLoop = false;
        _autoLoopNextMs = 0;
        _quizNextAtMs = 0;
        _resetArmedCat = -1;
        cancelTtsStream();
        clearTtsPrefetchQueue();
        flushSrsIfDirty();
        if (prevScr == "quiz") {
            _scr = "quiz_pick";
            _selCat = _quizCat;
        } else if (wasAutoLoop && (prevScr == "front" || prevScr == "example")) {
            _scr = "loop_pick";
            _selCat = _loopCat;
        } else {
            _scr = "home";
            _selCat = _activeCat;
        }
        sendState(false);
    } else if (cmd == "flip") {
        _autoLoop = false;
        if (_scr == "front") _scr = "back";
        sendState(false);
    } else if (cmd == "hint") {
        if (_scr == "front") _hint = !_hint;
        sendState(false);
    } else if (cmd == "example") {
        _autoLoop = false;
        if (_scr == "back") _scr = "example";
        else if (_scr == "example") _scr = "back";
        sendState(false);
    } else if (cmd == "extra") {
        _autoLoop = false;
        cancelTtsStream();
        _extraPractice = true;
        if (pickNextCard(_activeCat, true)) {
            _scr = "front";
            _hint = false;
            sendState(true, "Ôn tập mở rộng HSK");
        } else {
            _scr = "home";
            sendState(false);
        }
    } else if (cmd == "grade") {
        _autoLoop = false;
        cancelTtsStream();
        if (_curCard >= _cardCount) _curCard = 0;
        HskSrsRec& s = _srs[_curCard];
        bool wasMastered = (s.reps > 0);
        uint16_t today = todayDay();
        if (s.reps == 0) _newToday++;
        else             _revToday++;

        if (arg == 0) {
            // Again: keep due today and move to next card
            s.reps = 0;
            s.intervalDays = 0;
            s.dueDay = today;
        } else if (arg == 1) {
            // Hard: keep 1-day interval matching UI badge
            if (s.reps == 0) s.reps = 1;
            s.intervalDays = 1;
            s.dueDay = (uint16_t)(today + 1);
        } else {
            // Good / Easy
            if (s.reps < 250) s.reps++;
            int idx = min(5, (int)s.reps - 1);
            if (arg >= 3 && idx < 5) idx++;
            s.intervalDays = kGoodIntervals[idx];
            s.dueDay = (uint16_t)(today + s.intervalDays);
        }
        bool nowMastered = (s.reps > 0);
        if (!wasMastered && nowMastered) _masteredCache++;
        else if (wasMastered && !nowMastered && _masteredCache > 0) _masteredCache--;
        _srsDirty = true;
        _srsDirtyMs = millis();

        if (pickNextCard(_activeCat, true)) {
            _scr = "front";
            _hint = false;
            sendState(true);
        } else {
            flushSrsIfDirty();
            _scr = "done";
            sendState(false);
        }
    }
}

void HskEngine::handlePacket(uint8_t type, const uint8_t* payload, uint32_t len) {
    if (type == LILY_PKT_PONG || type == LILY_PKT_PING) {
        if (type == LILY_PKT_PING) sendPacket(LILY_PKT_PONG, nullptr, 0);
        return;
    }
    if (type == LILY_PKT_CMD && payload && len > 0) {
        JsonDocument doc;
        if (!deserializeJson(doc, payload, len)) {
            String cmd = String((const char*)(doc["cmd"] | ""));
            int32_t arg = doc["arg"] | 0;
            String textArg = String((const char*)(doc["text"] | ""));
            handleCommand(cmd, arg, textArg);
        }
    }
}

void HskEngine::tick() {
    uint32_t now = millis();
    if (_srsDirty && (now - _srsDirtyMs >= 3000UL)) {
        saveSrs();
    }
    bool netUp = (WiFi.status() == WL_CONNECTED || WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA);
    if (!_srvStarted || !netUp) {
        if (_clientConnected) dropClient();
        return;
    }

    WiFiClient incoming = _srv.available();
    if (incoming) {
        if (_clientConnected) {
            dropClient();
        }
        _client = incoming;
        _client.setNoDelay(true);
        _client.setTimeout(1);
        int fd = _client.fd();
        if (fd >= 0) {
            int ka = 1, kaIdle = 5, kaIntvl = 2, kaCnt = 3;
            struct timeval sndTo{1, 0};
            setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &sndTo, sizeof(sndTo));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
        }
        _clientConnected = true;
        _hdrPos = 0;
        _hasHdr = false;
        _payPos = 0;
        _lastRxMs = now;
        _lastPingMs = now;
        Serial.printf("[HSK] SuperMini connected from %s\n", _client.remoteIP().toString().c_str());
    }

    if (!_clientConnected) return;
    if (!_client.connected() || (now - _lastRxMs > 12000UL)) {
        if (_client.connected()) {
            Serial.println("[HSK] Client heartbeat timeout, closing stale socket");
        }
        dropClient();
        return;
    }

    pumpTtsStream(now);
    if (_scr == "quiz" && _quizResult >= 0 && _quizNextAtMs > 0 && (int32_t)(now - _quizNextAtMs) >= 0) {
        _quizNextAtMs = 0;
        startQuizRound();
    }
    advanceAutoLoop(now);
    if (now - _lastPingMs >= 3000UL) {
        _lastPingMs = now;
        if (!sendPacket(LILY_PKT_PING, nullptr, 0)) return;
    }

    int maxPkts = 12;
    while (_clientConnected && _client.available() > 0 && maxPkts > 0) {
        if (!_hasHdr) {
            size_t need = sizeof(LilyPktHdr) - _hdrPos;
            int got = (need > 0) ? _client.read(_hdrBuf + _hdrPos, need) : 0;
            if (got <= 0) break;
            _hdrPos += (uint8_t)got;
            if (_hdrPos >= sizeof(LilyPktHdr)) {
                memcpy(&_curHdr, _hdrBuf, sizeof(LilyPktHdr));
                _hdrPos = 0;
                if (_curHdr.magic != LILY_PROTO_MAGIC || _curHdr.len > 4096) {
                    dropClient();
                    return;
                }
                _hasHdr = true;
                _payPos = 0;
                if (_curHdr.len == 0) {
                    _hasHdr = false;
                    _lastRxMs = millis();
                    maxPkts--;
                    handlePacket(_curHdr.type, nullptr, 0);
                }
            }
        } else {
            uint32_t need = _curHdr.len - _payPos;
            int got = (need > 0 && _rxBuf) ? _client.read(_rxBuf + _payPos, need) : 0;
            if (got <= 0) break;
            _payPos += (uint32_t)got;
            if (_payPos >= _curHdr.len) {
                _hasHdr = false;
                _lastRxMs = millis();
                maxPkts--;
                handlePacket(_curHdr.type, _rxBuf, _curHdr.len);
            }
        }
    }
}

String HskEngine::statsJson() const {
    JsonDocument doc;
    doc["ready"]    = isReady();
    doc["cards"]    = _cardCount;
    doc["glyphs"]   = _fontCount;
    doc["mastered"] = masteredCount();
    doc["rev_today"]= _revToday;
    doc["new_today"]= _newToday;
    String out;
    serializeJson(doc, out);
    return out;
}

bool HskEngine::reloadSrsFromFlash() {
    if (_cardCount == 0 || !_srs) return false;
    size_t bytes = (size_t)_cardCount * sizeof(HskSrsRec);
    File f = LittleFS.open("/hsk/srs.bin", "r");
    if (!f || f.size() != bytes) {
        if (f) f.close();
        return false;
    }
    f.read((uint8_t*)_srs, bytes);
    f.close();
    _srsDirty = false;
    recomputeMasteredLocked();
    return true;
}

bool HskEngine::ensureSrsSaved() {
    if (_cardCount == 0 || !_srs) return false;
    if (_srsDirty || !LittleFS.exists("/hsk/srs.bin")) {
        saveSrs();
    }
    return LittleFS.exists("/hsk/srs.bin");
}

String HskEngine::levelStatsJson() const {
    JsonDocument doc;
    doc["ready"] = isReady();
    JsonArray levels = doc["levels"].to<JsonArray>();
    for (uint8_t lv = 1; lv <= 7; ++lv) {
        uint32_t revD = 0, newL = 0, tot = 0;
        deckCounts(lv, revD, newL, tot);
        uint32_t mast = 0;
        if (_cards && _srs) {
            for (uint32_t i = 0; i < _cardCount; ++i) {
                if (_cards[i].level == lv && _srs[i].reps > 0) mast++;
            }
        }
        JsonObject o = levels.add<JsonObject>();
        o["name"]     = kDeckNames[lv];
        o["total"]    = tot;
        o["mastered"] = mast;
        o["due"]      = revD;
        o["new_left"] = newL;
    }
    String out;
    serializeJson(doc, out);
    return out;
}

bool HskEngine::getPreviewCard(String& outHz, String& outPy, String& outMn, uint8_t& outLevel, bool& outLiveStudy) const {
    if (!isReady() || !_tsvBuf || !_cards || !_srs || _cardCount == 0) return false;
    uint32_t idx = 0;
    if (_clientConnected &&
        (_scr == "front" || _scr == "back" || _scr == "example" || _scr == "quiz") &&
        _curCard < _cardCount) {
        outLiveStudy = true;
        idx = _curCard;
    } else {
        outLiveStudy = false;
        uint8_t cat = _activeCat;
        uint32_t matchCnt = 0;
        for (uint32_t i = 0; i < _cardCount; ++i) {
            if (cat == 0 || _cards[i].level == cat) matchCnt++;
        }
        if (matchCnt == 0) {
            cat = 0;
            matchCnt = _cardCount;
        }
        uint32_t slot = (millis() / 30000UL) % matchCnt;
        uint32_t seen = 0;
        for (uint32_t i = 0; i < _cardCount; ++i) {
            if (cat == 0 || _cards[i].level == cat) {
                if (seen == slot) {
                    idx = i;
                    break;
                }
                seen++;
            }
        }
    }
    const HskCardRec& c = _cards[idx];
    outHz    = String(_tsvBuf + c.hzOff);
    outPy    = String(_tsvBuf + c.pyOff);
    outMn    = String(_tsvBuf + c.mnOff);
    outLevel = c.level;
    return outHz.length() > 0;
}
