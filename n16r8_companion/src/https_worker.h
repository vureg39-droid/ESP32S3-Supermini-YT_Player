#pragma once
#include <Arduino.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "companion_store.h"

struct WeatherSummary {
    bool valid = false;
    String city = "Hà Nội";
    float tempC = 0.0f;
    int humidity = 0;
    String condition = "--";
};

class HttpsWorker {
public:
    bool begin(CompanionStore* store);
    void startTask();
    void triggerRefresh() { _forceRefresh = true; }
    void setBusyCheck(bool (*fn)()) { _busyCheckFn = fn; }

    WeatherSummary getWeatherSummary();
    String getNewsJson();
    std::vector<String> getHeadlines();
    String getFirstHeadline();
    uint32_t getLastSyncMs() const { return _lastSyncMs; }

private:
    CompanionStore* _store = nullptr;
    SemaphoreHandle_t _mtx = nullptr;
    WeatherSummary _wSum{};
    std::vector<String> _headlines;
    volatile bool _forceRefresh = true;
    volatile uint32_t _lastSyncMs = 0;
    bool (*_busyCheckFn)() = nullptr;

    static void taskEntry(void* arg);
    void taskLoop();
    bool fetchWeather();
    bool fetchNews();
};
