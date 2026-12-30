#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <LittleFS.h>
#include "companion_store.h"
#include "https_worker.h"
#include "oled_dashboard.h"
#include "hsk_engine.h"
#include "airplay_receiver.h"

class WebPortal {
public:
    void begin(CompanionStore* store, HttpsWorker* https, OledDashboard* oled, HskEngine* hsk, AirPlayReceiver* airplay = nullptr, void (*onWifiReset)() = nullptr);
    void setBgTickCallback(void (*fn)(uint32_t)) { _bgTick = fn; }
    void handleClient();

private:
    WebServer _srv{80};
    CompanionStore* _store = nullptr;
    HttpsWorker*    _https = nullptr;
    OledDashboard*   _oled    = nullptr;
    HskEngine*       _hsk     = nullptr;
    AirPlayReceiver* _airplay = nullptr;
    void (*_onWifiReset)() = nullptr;
    void (*_bgTick)(uint32_t) = nullptr;

    static constexpr size_t UP_BUF_SZ = 16384;
    File     _upFile;
    String   _upSavedName;
    String   _upTitle;
    uint32_t _upDurSec = 0;
    uint32_t _upBytes = 0;
    bool     _upActive = false;
    uint8_t* _upBuf = nullptr;
    size_t   _upBufUsed = 0;
    size_t   _upMaxBytes = 0;

    void handleRoot();
    void handleStatus();
    void handleAirPlayDebug();
    void handleOledSet();
    void handleWeatherGet();
    void handleWeatherCity();
    void handleNewsGet();
    void handleTtsStream();
    void handleOfflineTracks();
    void handleOfflineStream();
    void handleAudioUploadDone();
    void handleAudioUploadChunk();
    void handleAudioDelete();
    void handleFlashcardGet();
    void handleFlashcardPost();
    void handleWifiReset();
    void handleHskStats();
    void handleHskLevels();
    void handleHskSrsBackup();
    void handleHskSrsRestoreChunk();
    void handleHskSrsRestoreDone();
    void handleHskSrsReset();
    void handlePomodoroGet();
    void handlePomodoroPost();
    void handleHskReload();
    void handleHskUploadChunk();
    void handleHskUploadDone();
};
