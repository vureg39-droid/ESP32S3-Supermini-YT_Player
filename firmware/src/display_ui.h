#pragma once
#include <Arduino.h>
#include <vector>
#include "display_driver.h"
#include "buttons.h"
#include "av_player.h"
#include "wifi_client.h"
#include "lily_client.h"
#include "games.h"
#include "clock_tools.h"

enum class Screen : uint8_t {
    BOOT = 0,
    HOME,
    CLOCK_WEATHER,
    KEYBOARD,
    SUGGESTIONS,
    TOPICS,
    RECOMMEND,
    SEARCH_RESULTS,
    FAVORITES,
    HISTORY,
    RADIO,
    GAMES_MENU,
    GAME_PLAY,
    PC_APPS,
    PC_SHORTCUTS,
    SETTINGS,
    LILY_SCAN,
    LILY_VIEW,
    TIKTOK_WAIT,
    LOADING,
    PLAYER
};

struct ForecastDay {
    String dow;
    int    code = 0;
    int    hi = 0;
    int    lo = 0;
    int    rain = 0;
};

struct WeatherInfo {
    bool   valid = false;
    float  tempC = 0.0f;
    int    humidity = 0;
    float  windKmh = 0.0f;
    int    code = 0;
    int    lo = 0;
    int    hi = 0;
    int    rain = 0;
    bool   isDay = true;
    String city = "Hà Nội";
    String condition = "Đang tải...";
    String icon = "partly";
    std::vector<ForecastDay> days;
};

struct PcStats {
    bool     valid = false;
    String   host = "PC";
    float    cpuPct = 0.0f;
    float    ramPct = 0.0f;
    float    ramUsedGb = 0.0f;
    float    ramTotalGb = 0.0f;
    float    diskPct = 0.0f;
    uint32_t downBps = 0;
    uint32_t upBps = 0;
};

struct PcAppItem {
    String  id;
    String  name;
    String  sub;
    String  kind; // "app" | "url"
    bool    running = false;
    mutable String  fitName;
    mutable String  fitSub;
    mutable int16_t fitNameMaxPx = 0;
    mutable int16_t fitSubMaxPx = 0;
    mutable bool    nameHasCjk = false;
    mutable bool    subHasCjk = false;
};

struct PcQuickItem {
    String cmd;
    String label;
    String badge;
};

struct VideoItem {
    String id;
    String title;
    String channel;
    String duration;
    String url;
    bool   isFav = false;
    // Pre-fitted text cache for zero-allocation 60 FPS list scrolling
    mutable String  fitTitle;
    mutable String  fitChannel;
    mutable int16_t fitTitleMaxPx = 0;
    mutable int16_t fitChanMaxPx = 0;
    mutable bool    titleHasCjk = false;
    mutable bool    chanHasCjk = false;
};

struct AppSettings {
    String  playMode = "video";   // "video" | "music"
    uint8_t seekStep = 10;        // 10 | 15 | 30
    bool    autoNext = true;
    bool    norm = true;
    bool    sponsorBlock = true;
    uint8_t brightness = 220;
    uint8_t volume = 75;
    uint8_t rotation = 3;
    uint8_t tiktokRotation = 0; // 0..3 (0, 90, 180, 270 deg)
    uint8_t vcom = LGFX_ST7789::DEFAULT_VCOM;
    String  city = "Tự động";
    bool    webPassOn = true;
    String  webPassword = "1510";
    bool    nightMode = true;
    uint8_t sleepTimerMin = 0; // 0 | 15 | 30 | 60
    uint8_t eqMode = 0;        // 0=WarmBass, 1=DeepBass, 2=SoftSmooth, 3=Flat
    int     favCount = 0;
    int     histCount = 0;
};

class DisplayUI {
public:
    void begin(LGFX_ST7789* tft, AVPlayer* player, WifiStreamClient* net, LilyClient* lily = nullptr);

    // Terminal hardware-check Boot screen
    void bootTermInit();
    void bootTermStep(const char* label, bool ok, const char* detail = "");
    void bootTermStatus(const char* label, const char* detail = "...");
    void showWifiPortal(const char* apName, const char* apIp, bool restarting = false, int remainSec = -1);
    void showBootHoldOverlay(uint32_t heldMs, uint32_t targetMs);
    void clearBootHoldOverlay();
    void showBootReleasePrompt();
    bool isBootHoldActive() const { return _bootHoldActive; }

    // Navigation & Screens
    void showHome(bool animate = true);
    void showClockWeather(uint8_t page = 0);
    void updateWeather(const WeatherInfo& info);
    void updatePcStats(const PcStats& stats);
    void updateSettings(const AppSettings& cfg);
    void onThumbReceived(uint8_t kind, const char* id, const uint8_t* jpegData, uint32_t jpegLen);
    const AppSettings& getSettings() const { return _cfg; }
    void noteUserActivity();
    void notifyLocalVolumeChange(uint8_t vol);
    void syncVolumeSetting(uint8_t vol) { _cfg.volume = vol; }
    bool isLocalVolumeRecent(uint32_t windowMs = 900UL) const {
        return (_lilyVolChangedMs != 0) && ((millis() - _lilyVolChangedMs) < windowMs);
    }
    bool isLocalTkRotRecent(uint32_t windowMs = 1200UL) const {
        return (_tkRotChangedMs != 0) && ((millis() - _tkRotChangedMs) < windowMs);
    }
    void setInitialVcom(uint8_t vcom) { _cfg.vcom = vcom; }
    void initHardwareSettings(uint8_t vol, uint8_t br, uint8_t rot, uint8_t vcom, uint8_t tkRot = 0, bool nightMode = true, uint8_t eqMode = 0) {
        _cfg.volume = vol;
        _cfg.brightness = br;
        _cfg.rotation = rot;
        _cfg.vcom = vcom;
        _cfg.tiktokRotation = (uint8_t)(tkRot & 3);
        _cfg.nightMode = nightMode;
        _cfg.eqMode = (eqMode < 4) ? eqMode : 0;
    }
    bool isNightHourActive() const;
    bool isPanelSleeping() const { return _panelSleeping; }
    void initAlarmSettings(bool on, uint8_t h, uint8_t m);
    void showToast(const String& msg, uint32_t durationMs = 1500);

    void showKeyboard();
    void updateLiveSuggestions(const String& query, const std::vector<String>& items);
    void showSuggestions(const String& query, const std::vector<String>& items);
    void showTopics();
    void showSearchResults(const String& query, const std::vector<VideoItem>& items);
    void showFavorites(const std::vector<VideoItem>& items, const String& toastMsg = "");
    void showHistory(const std::vector<VideoItem>& items);
    void showRecommend(const std::vector<VideoItem>& items);
    void showRadio(const std::vector<VideoItem>& items);
    void showGamesMenu();
    void showPcApps(const std::vector<PcAppItem>& apps);
    void updatePcQuickList(const std::vector<PcQuickItem>& items);
    void onPcActionResult(bool ok, const String& msg, const String& id, bool running);
    void showPcShortcuts();
    void showSettings();
    void showTikTok();
    void onTikTokStatus(bool ok, const String& status);
    void showLilyScan();
    void showLilyView();
    void showLoading(const String& message, Screen returnScreen, Screen expectedScreen = Screen::PLAYER);
    bool isStreamStartSuppressed() const {
        return (_cancelStreamUntilMs != 0) && ((int32_t)(_cancelStreamUntilMs - millis()) > 0);
    }
    void showPlayer();
    void refreshMusicPlayerMeta();
    void returnFromPlayer();
    void returnFromLoading();
    void redrawCurrentScreen();

    void setWifiPortalCallback(void (*cb)()) { _wifiPortalCb = cb; }

    Screen getCurrentScreen() const { return _screen; }
    const char* getScreenName() const;
    bool isAnimating() const {
        if (_slideAnimating) return true;
        if (_homeAnimating && _screen == Screen::HOME) return true;
        if (_kbAnimating && _screen == Screen::KEYBOARD && !_kbInSuggestBar) return true;
        if (_pcAnimating && _screen == Screen::CLOCK_WEATHER && _clockPage == 3) return true;
        if (_listAnimating && (_screen == Screen::SEARCH_RESULTS || _screen == Screen::RECOMMEND ||
                               _screen == Screen::FAVORITES || _screen == Screen::HISTORY ||
                               _screen == Screen::RADIO || _screen == Screen::TOPICS ||
                               _screen == Screen::SUGGESTIONS || _screen == Screen::GAMES_MENU ||
                               _screen == Screen::PC_APPS || _screen == Screen::PC_SHORTCUTS ||
                               _screen == Screen::SETTINGS || _screen == Screen::LILY_SCAN)) return true;
        if (_screen == Screen::LILY_VIEW &&
            (_lilyHomeAnim || _lilyCardAnim != LilyCardAnimKind::NONE || _lilyProgAnim || _lilyFlashAnim)) return true;
        return false;
    }
    bool isGameHighFps() const { return _screen == Screen::GAME_PLAY && _games.needsHighFps(); }
    bool isHighRefreshActive() const;

    void handleButton(BtnEvent ev, bool isRepeat = false);
    void tick();

    static void drawPlayerOSD(LGFX_ST7789* tft, const AVPlayer* player);

private:
    LGFX_ST7789*      _tft = nullptr;
    lgfx::LGFXBase*   _g   = nullptr; // Full-screen 320x240 PSRAM double-buffer canvas (fallback _tft)
    AVPlayer*         _player = nullptr;
    WifiStreamClient* _net = nullptr;
    LilyClient*       _lily = nullptr;
    void (*_wifiPortalCb)() = nullptr;

    void present();
    void presentRect(int x, int y, int w, int h);
    void scrubLcdRetention();
    void cancelAllAnims();

    // 60 FPS iOS Quartic Ease-Out Animation Engine (non-blocking, interruptible)
    static constexpr uint32_t UI_ANIM_MS = 200;
    bool     _homeAnimating = false;
    uint32_t _homeAnimT0 = 0;
    uint32_t _homeAnimDurMs = UI_ANIM_MS;
    float    _homeFromX = 8, _homeFromY = 36;
    float    _homeToX = 8,   _homeToY = 36;
    float    _homeCurX = 8,  _homeCurY = 36;
    int      _homePrevDrawX = 8, _homePrevDrawY = 36;

    bool     _listAnimating = false;
    uint32_t _listAnimT0 = 0;
    uint32_t _listAnimDurMs = 155;
    float    _listFromSel = 0, _listToSel = 0, _listCurSel = 0;
    float    _listFromScr = 0, _listToScr = 0, _listCurScr = 0;
    int      _listPrevPillY = 34;
    bool     _listHeaderDirty = false;

    bool     _kbAnimating = false;
    uint32_t _kbAnimT0 = 0;
    uint32_t _kbAnimDurMs = 120;
    float    _kbFromX = 6, _kbFromY = 90, _kbFromW = 29, _kbFromH = 33;
    float    _kbToX = 6,   _kbToY = 90,   _kbToW = 29,   _kbToH = 33;
    float    _kbCurX = 6,  _kbCurY = 90,  _kbCurW = 29,  _kbCurH = 33;
    int      _kbPrevX = 6, _kbPrevY = 90, _kbPrevW = 29, _kbPrevH = 33;

    bool     _pcAnimating = false;
    uint32_t _pcAnimT0 = 0;
    float    _pcFromCpu = 0, _pcFromRam = 0, _pcFromDisk = 0;
    float    _pcDispCpu = 0, _pcDispRam = 0, _pcDispDisk = 0;

    bool     _slideAnimating = false;
    uint32_t _slideAnimT0 = 0;
    int      _slideStartDx = 0;

    uint32_t _lastAnimFrameMs = 0;

    static float easeOutQuart(float t);
    void startHomeAnim(uint8_t targetIdx, bool snap = false, bool fastRepeat = false);
    void startListAnim(int targetSel, int targetScr, bool snap = false, bool fastRepeat = false);
    void startKbAnim(uint8_t r, uint8_t c, bool snap = false, bool fastRepeat = false);
    void startScreenSlide(int dir); // +1 = slide in from right, -1 = slide in from left
    void presentSlideFrame(int dx);
    void drawHomeFrame(float selX, float selY, bool fullPush = false, bool pushNow = true);
    void drawAnimatedListFrame(float curSel, float curScr, bool isFinal = false);
    void drawKbAnimFrame(float kx, float ky, float kw, float kh);

    Screen _screen = Screen::BOOT;
    Screen _loadingReturnScreen = Screen::HOME;
    Screen _playerReturnScreen = Screen::HOME;
    Screen _pendingNetScreen = Screen::BOOT;
    String _loadingMessage;
    uint32_t _loadingStartMs = 0;
    bool     _loadingTimedOut = false;
    uint32_t _cancelStreamUntilMs = 0;
    bool     _bootHoldActive = false;
    bool     _bootHoldWasPortrait = false;
    uint32_t _bootHoldLastDrawMs = 0;

    // Terminal boot state
    int    _termRow = 0;

    // App settings synced with server
    AppSettings _cfg;

    // Toast overlay
    String   _toastText;
    uint32_t _toastExpireMs = 0;

    // Home 2-page 3x2 Grid state (0..11)
    uint8_t  _homeSel = 0;
    uint8_t  _homePage = 0;
    volatile uint32_t _lastActivityMs = 0;
    uint32_t _lastHeaderMin = 0xFFFFFFFFUL;
    int8_t   _lastHeaderBars = -1;
    bool     _lastHeaderMusic = false;
    bool     _lastHeaderAirPlay = false;
    bool     _lastHeaderTimer = false;
    uint32_t _lastHeaderCheckMs = 0;
    uint32_t _lastAnimMs = 0;
    uint8_t  _bootAnimStep = 0;

    // Clock & Weather 7-page state (0=Clock+Lunar+Weather, 1=5-Day Forecast, 2=Calendar, 3=PC Monitor, 4=Stopwatch, 5=Timer, 6=Alarm)
    static constexpr uint8_t CLOCK_PAGES = 7;
    ClockTools  _clockTools;
    uint32_t    _lastSwDrawMs = 0;
    uint64_t    _lastTmDispSec = 0xFFFFFFFFFFFFFFFFULL;
    uint32_t    _lastAlarmBlinkMs = 0;
    bool        _alarmBlinkOn = false;
    int         _lastAlarmWallMin = -1;
    WeatherInfo _weather;
    PcStats     _pcStats;
    static constexpr int PC_HIST_N = 48;
    uint8_t     _pcCpuHist[PC_HIST_N]{};
    uint8_t     _pcHistCount = 0;
    uint8_t     _pcOrbitStep = 0;
    uint32_t    _lastPcReqMs = 0;
    uint32_t    _screenEnterMs = 0;
    uint8_t  _clockPage = 0;
    int      _calMonthOffset = 0;
    int      _lastClockMin = -1;
    int      _lastClockDay = -1;
    uint32_t _lastWeatherReqMs = 0;
    uint32_t _lastClockTickMs = 0;

    // Music Mode + 32-bar FFT Visualizer + Smooth 60 FPS Volume Bar state
    static constexpr int VIZ_BARS = 32;
    float    _vizLvl[VIZ_BARS]{};
    float    _vizPeak[VIZ_BARS]{};
    uint32_t _lastVizMs = 0;
    bool     _vizSettledZero = false;
    uint32_t _lastMusicSec = 0xFFFFFFFFUL;
    uint8_t  _lastMusicVol = 255;
    float    _musicDispVol = -1.0f;
    uint32_t _lastVolAnimMs = 0;
    volatile uint32_t _musicVolActiveUntilMs = 0;
    bool     _musicVolWasActive = false;
    bool     _lastMusicPaused = false;
    bool     _musicStaticDrawn = false;

    // Virtual Phone Keyboard state (Telex + live suggestions)
    String  _kbText;
    uint8_t _kbRow = 0;
    uint8_t _kbCol = 0;
    bool    _kbSymbols = false;
    bool    _kbTelex = true;
    bool    _kbCursorOn = true;
    bool    _kbInSuggestBar = false;
    uint8_t _kbSuggestSel = 0;
    uint32_t _lastCursorMs = 0;
    bool     _suggestDirty = false;
    uint32_t _lastKbEditMs = 0;
    std::vector<String> _liveSuggestions;
    uint8_t             _liveChipCount = 0;

    // Lists (Suggestions, Topics, Videos, Favorites, History, Radio, Settings)
    std::vector<String>    _suggestItems;
    String                 _suggestQuery;
    int                    _suggestSel = 0;
    int                    _suggestScroll = 0;

    std::vector<VideoItem> _listItems;
    String  _listTitle;
    int     _listSel = 0;
    int     _listScroll = 0;

    int     _topicSel = 0;
    int     _topicScroll = 0;

    int     _setSel = 0;
    int     _setScroll = 0;

    int       _gameSel = 0;
    int       _gameScroll = 0;
    MiniGames _games;

    // PC Apps & Quick Shortcuts state
    std::vector<PcAppItem>   _pcApps;
    std::vector<PcQuickItem> _pcQuickList;
    int       _pcAppSel = 0;
    int       _pcAppScroll = 0;
    int       _pcCmdSel = 0;
    int       _pcCmdScroll = 0;
    bool      _pcOkPending = false;
    int       _pcOkPendingIdx = -1;
    uint32_t  _pcOkPendingMs = 0;
    bool      _pcAppsDirty = false;
    bool      _pcQuickDirty = false;
    bool      _wasNetConnected = false;
    uint32_t  _lastPcAppsSyncMs = 0;
    static constexpr uint32_t PC_DBL_CLICK_MS = 430;

    // LilyGO Flashcard Link UI state & 60 FPS Animation Engine
    enum class LilyCardAnimKind : uint8_t {
        NONE = 0,
        SLIDE_IN,
        FLIP_BACK,
        HINT_GLIDE,
        EXAMPLE_SLIDE
    };

    bool      _lilyModePicker = true;
    int       _lilyScanSel = 0;
    int       _lilyScanScroll = 0;
    size_t    _lilyScanLastCnt = 0;
    bool      _lilyScanEmptyHintDrawn = false;
    int       _lilyHomeScroll = 0;
    bool      _lilyAutoTts = true;
    String    _lilyLastToast;
    uint16_t  _lilyLastCardId = 0xFFFF;
    String    _lilyLastScr;
    String    _lilyLastCat;
    uint32_t  _lilyCardGuardMs = 0;

    // LilyGO Home Deck Selection & Scroll Glide
    bool      _lilyHomeAnim = false;
    uint32_t  _lilyHomeAnimT0 = 0;
    uint32_t  _lilyHomeAnimDurMs = 115;
    float     _lilySelFrom = 0, _lilySelTo = 0, _lilySelCur = 0;
    float     _lilyScrFrom = 0, _lilyScrTo = 0, _lilyScrCur = 0;
    int       _lilyPrevPillY = 35;
    int       _lilyHomeTargetSel = 0;
    int       _lilyLastCatCount = -1;
    bool      _lilyLastScrOff = false;
    bool      _lilyHomeLeftDirty = false;

    // LilyGO Card Flip / Slide / Hint / Example Motion
    LilyCardAnimKind _lilyCardAnim = LilyCardAnimKind::NONE;
    uint32_t  _lilyCardAnimT0 = 0;
    uint32_t  _lilyCardAnimDurMs = 145;
    int       _lilySlideFromDx = 0;
    int8_t    _lilyLastGradeDir = 1; // +1 = next/good (right->left), -1 = again (left->right)
    bool      _lilyLastHint = false;
    bool      _lilyHintFrom = false;
    bool      _lilyHintTo = false;

    // LilyGO Smooth Progress Bar Glide
    bool      _lilyProgAnim = false;
    uint32_t  _lilyProgAnimT0 = 0;
    float     _lilyProgFrom = 0.0f;
    float     _lilyProgTo = 0.0f;
    float     _lilyProgCur = 0.0f;

    // LilyGO Grade Feedback Shrink Bar
    bool      _lilyFlashAnim = false;
    uint32_t  _lilyFlashAnimT0 = 0;
    uint16_t  _lilyFlashCol = 0;

    // LilyGO Volume Control Overlay & Debounced Persistence
    bool      _lilyVolOsdActive = false;
    uint32_t  _lilyVolOsdUntilMs = 0;
    bool      _lilyVolDirty = false;
    uint32_t  _lilyVolChangedMs = 0;

    // TikTok portrait & 2xOK 180-deg flip state
    bool      _inPortrait = false;
    bool      _tkOkPending = false;
    uint32_t  _tkOkPendingMs = 0;
    uint32_t  _tkRotChangedMs = 0;
    String    _tkLastTitle;
    String    _tkLastSub;

    // Sleep Timer & Night Mode panel state
    uint32_t  _sleepExpireMs = 0;
    uint8_t   _sleepStartVol = 75;
    uint32_t  _lastSleepFadeMs = 0;
    bool      _panelSleeping = false;

    void setPortraitMode(bool enable);
    void flipTikTokRotation();
    void drawTikTokStatusScreen(const char* title, const char* sub);

    static void staticPresentBridge();
    static DisplayUI* s_uiInst;

    static const lgfx::IFont* fontSmall();
    static const lgfx::IFont* fontLarge();
    static const lgfx::IFont* fontClock();
    static String fitWidth(lgfx::LGFXBase* g, const String& s, int maxPx);

    void drawHeader(const char* title, const char* rightHint = nullptr, bool logo = false, bool chev = true);
    void updateHeaderCounter(int selIdx, int total);
    void drawStatusIcons(int rightX, int y);
    void refreshHeaderStatusIfNeeded(uint32_t now);
    void drawToastOverlay();
    void drawEmptyState(const char* iconKind, const char* title, const char* sub);
    void drawScrollbar(int y0, int trackH, int first, int vis, int total);
    void drawScrollbarFloat(int y0, int trackH, float first, int vis, int total);
    void drawGridIcon(const char* kind, int cx, int cy, uint16_t col);
    void drawHomeTileIcon(const char* kind, int cx, int cy, bool sel);

    void drawHomeGrid(int onlyIdx = -1);

    // 7-page Clock, Weather, Calendar, PC Monitor, Stopwatch, Timer & Alarm
    void wakePanelIfSleeping();
    void saveAlarmNvs();
    void drawClockPage();
    void drawClockMainPage();
    void drawClockTimeOnly(bool forceDate);
    void drawForecastPage();
    void drawCalendarPage();
    void drawPcMonitorPage(bool fullClear = true);
    void drawPcRing(int cx, int cy, int r, float pct, const char* label, const char* sub);
    void drawStopwatchPage();
    void drawStopwatchDigitsOnly();
    void drawTimerPage();
    void drawTimerDigitsOnly();
    void drawAlarmPage();
    void drawAlarmOverlay();
    void drawPageDots(uint8_t activePage);
    void drawWeatherIcon(int cx, int cy, int wmoCode, bool isDay);

    // Music Mode + FFT
    void drawMusicPlayerStatic();
    void drawMusicArtBox();
    void drawMusicVolumeBar(float dispVol, uint8_t targetVol, bool activeHighlight, bool pushNow);
    void drawMusicProgressAndVol(bool force, bool pushNow = false);
    void drawMusicSpectrum();

    // PSRAM Thumbnail & Album Art Cache
    static constexpr int THUMB_W = 64;
    static constexpr int THUMB_H = 36;
    static constexpr int ART_W   = 66;
    static constexpr int ART_H   = 66;
    static constexpr int THUMB_CACHE_MAX = 24;

    struct ThumbSlot {
        char      id[20];
        uint16_t* px;
        bool      valid;
    };
    ThumbSlot _thumbCache[THUMB_CACHE_MAX]{};
    int       _thumbNextSlot = 0;
    char      _artId[20]{};
    uint16_t* _artPx = nullptr;
    bool      _artValid = false;

    const uint16_t* findThumb(const String& id) const;
    bool decodeJpegToBuf(const uint8_t* data, uint32_t len, uint16_t* dst, int dstW, int dstH);

    void drawLoadingSpinner(uint8_t step);

    // Keyboard
    void drawKeyboardAll();
    void drawKeyboardInputBox();
    void drawKeyboardSuggestBar();
    void drawKeyboardKey(uint8_t r, uint8_t c, bool selected);
    const char* getKeyLabel(uint8_t r, uint8_t c) const;
    uint8_t getRowKeyCount(uint8_t r) const;
    void getKeyRect(uint8_t r, uint8_t c, int& x, int& y, int& w, int& h) const;
    void pressKeyboardKey();

    // Lists
    void drawSuggestionsAll();
    void drawSuggestionRow(int idx, bool selected);
    void drawTopicsAll();
    void drawTopicRow(int idx, bool selected);
    void drawListAll();
    void drawListRow(int idx, bool selected);
    void drawSettingsAll();
    void drawSettingsRow(int idx, bool selected);
    void getSettingLabelVal(int idx, const char*& label, String& val, bool& isAction) const;
    void adjustSetting(int idx, int dir);
    void drawLilyScanAll();
    void drawLilyScanRow(int idx, bool selected);
    void drawLilyScanRowAt(int idx, int y, uint16_t titleCol, uint16_t subCol,
                           uint16_t titleBg, uint16_t chanBg, uint16_t pillBg, bool selected, bool smooth);
    int  getLilyScanRowCount() const;
    void drawLilyViewAll();
    void drawLilyHeader(const LilyState& st, float progOverride = -1.0f);
    void drawLilyBottomBar(const LilyState& st, int flashW = -1);
    void startLilyHomeAnim(const LilyState& st, bool snap = false, bool fastRepeat = false);
    void drawLilyHomeLeftSummary(const LilyState& st, const LilyCatItem* selCat);
    void drawLilyHomeFrame(const LilyState& st, float curSel, float curScr, bool fullPush = false);
    void drawLilyCardContent(const LilyState& st, int dx, float flipProgress, float hintProgress, int exDy);
    void startLilyProgAnim(uint16_t targetProg, bool snap = false);
    void drawLilyProgBar(float prog, bool pushNow = true);
    void startLilyFlashAnim(uint16_t col);
    void drawLilyFlashBar(int barW, bool pushNow = true);
    void adjustLilyVolume(int dir);
    void drawLilyVolHeaderOverlay();
    void drawHanziBitmapCentered(uint16_t cardId, const String& fallbackHz, int centerX, int topY,
                                 uint16_t fgCol, uint16_t bgCol,
                                 int clipX0 = 0, int clipY0 = 0, int clipX1 = TFT_WIDTH, int clipY1 = TFT_HEIGHT);
    void drawGamesMenuAll();
    void drawGamesMenuRow(int idx, bool selected);
    void drawPcAppsAll();
    void drawPcAppRow(int idx, bool selected);
    void drawPcShortcutsAll();
    void drawPcShortcutRow(int idx, bool selected);

    static String truncateText(const String& s, size_t maxChars);
};
