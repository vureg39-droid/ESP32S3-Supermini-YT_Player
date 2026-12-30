#pragma once
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "companion_store.h"
#include "https_worker.h"

class HskEngine;
class AirPlayReceiver;
struct N16TftImpl;

struct PcLiveTelemetry {
    bool playing = false;
    bool paused = false;
    bool espOnline = false;
    String title;
    String state;
    String host = "PC";
    float fps = 0.0f;
    float kbps = 0.0f;
    uint32_t posSec = 0;
    uint32_t durSec = 0;
    float cpuPct = 0.0f;
    float ramPct = 0.0f;
    float ramUsedGb = 0.0f;
    float ramTotalGb = 0.0f;
    uint32_t lastRxMs = 0;
    uint32_t lastFullTeleMs = 0;
};

class OledDashboard {
public:
    bool begin(CompanionStore* store, HttpsWorker* https, HskEngine* hsk = nullptr, AirPlayReceiver* airplay = nullptr);
    void updateTelemetry(const String& json);
    void markPcAlive(const String& pcIp);
    void tick(uint32_t nowMs);

    void setPage(int page, bool autoCycle);
    void cycleButtonPage();
    void showPortalBanner();
    void showBootHoldProgress(uint32_t heldMs, uint32_t targetMs);
    void clearBootHoldProgress();
    void showBootReleaseBanner();
    void setBacklight(uint8_t level);
    void wakeDisplay();
    void startPomodoro(int workMin = 25, int breakMin = 5);
    void stopPomodoro();
    String pomodoroJson() const;

    int getPage() const { return _page; }
    bool isAutoCycle() const { return _autoCycle; }
    bool isOledOk() const { return _oledOk; }
    bool isPcOnline() const;
    bool hasLiveTelemetry(uint32_t nowMs) const;
    bool isIdleDim() const { return _isIdleDim; }
    uint8_t getBrightness() const { return _curBrightness; }
    PcLiveTelemetry getTelemetryCopy();

    static String asciiFold(const String& s);

private:
    CompanionStore*    _store = nullptr;
    HttpsWorker*       _https = nullptr;
    HskEngine*         _hsk   = nullptr;
    AirPlayReceiver*   _airplay = nullptr;
    N16TftImpl*        _tftImpl = nullptr;
    Adafruit_NeoPixel* _led = nullptr;
    SemaphoreHandle_t  _mtx = nullptr;
    PcLiveTelemetry    _tele{};

    bool     _oledOk = false;
    int      _page = 0;
    bool     _autoCycle = true;
    uint32_t _lastPageSwitchMs = 0;
    uint32_t _lastDrawMs = 0;
    uint32_t _lastLedColor = 0xFFFFFFFFUL;
    uint32_t _lastActivityMs = 0;
    uint32_t _lastFadeMs = 0;
    uint8_t  _curBrightness = 155;
    uint8_t  _targetBrightness = 155;
    bool     _isIdleDim = false;
    bool     _wasPcPlaying = false;
    bool     _wasS3Linked = false;
    int      _scrollOffset = 0;

    bool     _pomoActive = false;
    bool     _pomoBreak = false;
    uint32_t _pomoWorkSec = 25UL * 60UL;
    uint32_t _pomoBreakSec = 5UL * 60UL;
    uint32_t _pomoEndMs = 0;
    uint32_t _pomoCycles = 0;

    bool     _bootHoldActive = false;
    uint32_t _bootHoldMs = 0;
    uint32_t _bootHoldTargetMs = 5000UL;

    void drawCurrentPage(uint32_t nowMs);
    void updateLedAndBacklight(uint32_t nowMs);
};
