#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <vector>

struct AudioEntry {
    String file;
    String name;
    uint32_t bytes;
    uint32_t durSec;
};

class CompanionStore {
public:
    bool begin();

    static void decodeAdpcmBlock(const uint8_t* in132, int16_t* out256);

    // Offline IMA-ADPCM Audio (/audio/<file>.adp)
    bool registerAudio(const String& file, const String& name, uint32_t bytes, uint32_t durSec);
    bool deleteAudio(const String& file);
    String listAudioJson();
    String listRadioStationsJson();
    String nextAudioFilename(const String& rawName);
    uint32_t audioCount() const { return _audioCount; }

    // Weather cache & city
    String getWeatherJson();
    void saveWeatherJson(const String& json);
    String getCity();
    void setCity(const String& city);

    // Flashcard progress & notes
    String getFlashcardJson();
    void saveFlashcardJson(const String& json);

    void refreshFsStats();
    size_t totalBytes() const { return _fsTotalBytes; }
    size_t usedBytes() const { return _fsUsedBytes; }

private:
    SemaphoreHandle_t _mtx = nullptr;
    String _cachedWeather;
    String _cachedCity;
    volatile uint32_t _audioCount = 0;
    volatile size_t _fsTotalBytes = 0;
    volatile size_t _fsUsedBytes  = 0;

    std::vector<AudioEntry> loadAudioIndexLocked();
    void saveAudioIndexLocked(const std::vector<AudioEntry>& items);
};
