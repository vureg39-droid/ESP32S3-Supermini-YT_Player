#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <FS.h>
#include <LittleFS.h>
#include <vector>

#define LILY_PROTO_MAGIC 0x4C46

enum LilyPktType : uint8_t {
    LILY_PKT_STATE     = 0x01,
    LILY_PKT_HANZI_BMP = 0x02,
    LILY_PKT_PING      = 0x03,
    LILY_PKT_TTS_PCM   = 0x04,
    LILY_PKT_CMD       = 0x81,
    LILY_PKT_PONG      = 0x82
};

struct __attribute__((packed)) LilyPktHdr {
    uint16_t magic;
    uint8_t  type;
    uint8_t  flags;
    uint32_t len;
};

struct HskCardRec {
    uint32_t hzOff;
    uint32_t pyOff;
    uint32_t mnOff;
    uint32_t exZhOff;
    uint32_t exViOff;
    uint8_t  level; // 1..7 (7 = HSK 7-9)
};

struct __attribute__((packed)) HskSrsRec {
    uint8_t  reps;
    uint8_t  intervalDays;
    uint16_t dueDay;
};

class HskEngine {
public:
    bool begin();
    bool reload();
    void tick();

    uint32_t cardCount() const { return _cardCount; }
    uint32_t fontGlyphCount() const { return _fontCount; }
    uint32_t masteredCount() const;
    uint32_t revToday() const { return _revToday; }
    uint32_t newToday() const { return _newToday; }
    bool     isReady() const { return _cardCount > 0 && _fontCount > 0; }
    bool     isClientConnected() const { return _clientConnected; }
    bool     isAutoLoop() const { return _autoLoop; }
    bool     isStreamingTts() const { return _ttsStreamBuf != nullptr && _ttsStreamOff < _ttsStreamLen; }
    bool     isBurstingTts() const { return _ttsStreamBuf != nullptr && _ttsStreamOff < _ttsStreamLen && _ttsStreamOff < 32768U; }
    String   statsJson() const;
    String   levelStatsJson() const;
    bool     reloadSrsFromFlash();
    bool     ensureSrsSaved();
    bool     resetSrs(uint8_t catIdx = 0, bool notify = true);
    bool     getPreviewCard(String& outHz, String& outPy, String& outMn, uint8_t& outLevel, bool& outLiveStudy) const;

private:
    WiFiServer  _srv{8899};
    WiFiClient  _client;
    bool        _srvStarted = false;
    bool        _clientConnected = false;

    char*       _tsvBuf = nullptr;
    size_t      _tsvLen = 0;
    HskCardRec* _cards = nullptr;
    uint32_t    _cardCount = 0;
    HskSrsRec*  _srs = nullptr;
    uint32_t    _masteredCache = 0;

    File        _fontFile;
    uint32_t*   _fontCps = nullptr;
    uint32_t    _fontCount = 0;
    uint16_t    _fontW = 48;
    uint16_t    _fontH = 48;
    uint8_t*    _bmpScratch = nullptr;

    // LilyLink Session State
    String      _scr = "home"; // home | quiz_pick | loop_pick | front | back | example | quiz | done | empty
    uint8_t     _activeCat = 0; // Ticked/selected HSK level (0=Tat ca, 1..7=HSK 1..7-9)
    uint8_t     _quizCat = 0;   // Dedicated HSK level for Quiz
    uint8_t     _loopCat = 0;   // Dedicated HSK level for Hands-free Audio Loop
    uint8_t     _selCat = 0;    // Home cursor position
    uint32_t    _curCard = 0;
    bool        _hint = false;
    bool        _extraPractice = false;
    bool        _srsDirty = false;
    uint32_t    _srsDirtyMs = 0;
    uint32_t    _revToday = 0;
    uint32_t    _newToday = 0;

    // TCP RX framing
    uint8_t     _hdrBuf[8]{};
    uint8_t     _hdrPos = 0;
    bool        _hasHdr = false;
    LilyPktHdr  _curHdr{};
    uint8_t*    _rxBuf = nullptr;
    uint32_t    _payPos = 0;
    uint32_t    _lastPingMs = 0;
    uint32_t    _lastRxMs = 0;

    // Non-blocking LilyLink TTS PCM streamer
    uint8_t*    _ttsStreamBuf = nullptr;
    size_t      _ttsStreamLen = 0;
    size_t      _ttsStreamOff = 0;
    bool        _ttsStreamFirst = false;
    uint32_t    _ttsLastChunkMs = 0;
    uint32_t    _ttsStreamStartMs = 0;
    uint8_t     _txPktBuf[sizeof(LilyPktHdr) + 2048]{};
    String      _pendingTtsText;
    bool        _pendingTtsActive = false;
    uint32_t    _pendingTtsStartMs = 0;

    // 4-Choice HSK Quiz & Hands-Free Audio Loop
    String      _quizOpts[4];
    uint8_t     _quizCorrectIdx = 0;
    int8_t      _quizResult = -1;
    uint16_t    _quizStreak = 0;
    uint16_t    _quizScore = 0;
    uint32_t    _quizNextAtMs = 0;
    uint32_t    _quizNextCard = 0;
    bool        _quizNextValid = false;
    int8_t      _resetArmedCat = -1;
    bool        _autoLoop = false;
    uint32_t    _autoLoopNextMs = 0;

    void freeAssets();
    void dropClient();
    void cancelTtsStream();
    void startTtsForText(const String& text);
    void pumpTtsStream(uint32_t nowMs);
    uint32_t pickRandomQuizCard(uint8_t catIdx, uint32_t excludeCard) const;
    void     prefetchNextQuizCard(uint8_t catIdx, uint32_t excludeCard);
    bool startQuizRound();
    void advanceAutoLoop(uint32_t nowMs);
    bool loadCards();
    bool loadFont();
    bool loadSrs();
    void recomputeMasteredLocked();
    void saveSrs();
    void flushSrsIfDirty();
    void saveActiveCat();
    void saveModeCat(const char* key, uint8_t val);

    uint16_t todayDay() const;
    void deckCounts(uint8_t catIdx, uint32_t& outRevDue, uint32_t& outNewLeft, uint32_t& outTot) const;
    bool pickNextCard(uint8_t catIdx, bool advancePastCurrent);
    const char* peekDeckCardHanzi(uint8_t catIdx, uint32_t startIdx, int skipMatches) const;

    bool sendPacket(uint8_t type, const void* data, uint32_t len, uint8_t flags = 0);
    bool sendState(bool autoTts = false, const char* toastMsg = "");
    bool sendHanziBitmap(uint16_t cardId, const char* hzUtf8);
    int  findGlyphIndex(uint32_t cp) const;

    void handlePacket(uint8_t type, const uint8_t* payload, uint32_t len);
    void handleCommand(const String& cmd, int32_t arg, const String& textArg);
};
