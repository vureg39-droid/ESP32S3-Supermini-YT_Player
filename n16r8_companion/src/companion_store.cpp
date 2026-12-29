#include "companion_store.h"
#include <ArduinoJson.h>

static const int8_t kImaIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const int16_t kImaStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

bool CompanionStore::begin() {
    if (!_mtx) _mtx = xSemaphoreCreateMutex();
    if (!LittleFS.begin(true)) {
        Serial.println("[STORE] LittleFS mount failed!");
        return false;
    }

    // One-time cleanup of legacy /tts Flash cache directory (avoids noisy VFS open() errors on every boot)
    Preferences cleanPrefs;
    cleanPrefs.begin("companion", false);
    if (!cleanPrefs.getBool("tts_clean", false)) {
        if (LittleFS.exists("/tts")) {
            File dir = LittleFS.open("/tts");
            if (dir && dir.isDirectory()) {
                while (File f = dir.openNextFile()) {
                    String p = String(f.path());
                    f.close();
                    LittleFS.remove(p);
                }
                dir.close();
            }
            LittleFS.rmdir("/tts");
        }
        cleanPrefs.putBool("tts_clean", true);
    }
    cleanPrefs.end();

    if (!LittleFS.exists("/audio")) LittleFS.mkdir("/audio");

    Preferences prefs;
    prefs.begin("companion", true);
    _cachedCity = prefs.isKey("city") ? prefs.getString("city", "Hà Nội") : String("Hà Nội");
    prefs.end();

    if (LittleFS.exists("/weather.json")) {
        File f = LittleFS.open("/weather.json", "r");
        if (f) {
            _cachedWeather = f.readString();
            f.close();
        }
    }

    xSemaphoreTake(_mtx, portMAX_DELAY);
    _audioCount = (uint32_t)loadAudioIndexLocked().size();
    refreshFsStats();
    xSemaphoreGive(_mtx);

    Serial.printf("[STORE] LittleFS %u/%u KB | Audio=%lu (No TTS Flash cache)\n",
                  (unsigned)(_fsUsedBytes / 1024),
                  (unsigned)(_fsTotalBytes / 1024),
                  (unsigned long)_audioCount);
    return true;
}

void CompanionStore::refreshFsStats() {
    _fsTotalBytes = LittleFS.totalBytes();
    _fsUsedBytes  = LittleFS.usedBytes();
}

void CompanionStore::decodeAdpcmBlock(const uint8_t* in132, int16_t* out256) {
    int32_t predictor = (int16_t)((uint16_t)in132[0] | ((uint16_t)in132[1] << 8));
    int32_t index = (int32_t)in132[2];
    if (index < 0) index = 0;
    if (index > 88) index = 88;

    auto decodeNibble = [&](uint8_t code) -> int16_t {
        int32_t step = kImaStepTable[index];
        int32_t diff = step >> 3;
        if (code & 1) diff += step >> 2;
        if (code & 2) diff += step >> 1;
        if (code & 4) diff += step;
        if (code & 8) predictor -= diff;
        else          predictor += diff;
        if (predictor > 32767) predictor = 32767;
        else if (predictor < -32768) predictor = -32768;
        index += kImaIndexTable[code & 0x0F];
        if (index < 0) index = 0;
        else if (index > 88) index = 88;
        return (int16_t)predictor;
    };

    for (int i = 0; i < 128; ++i) {
        uint8_t b = in132[4 + i];
        out256[i * 2]     = decodeNibble(b & 0x0F);
        out256[i * 2 + 1] = decodeNibble((b >> 4) & 0x0F);
    }
}

std::vector<AudioEntry> CompanionStore::loadAudioIndexLocked() {
    std::vector<AudioEntry> out;
    if (!LittleFS.exists("/audio/index.json")) return out;
    File f = LittleFS.open("/audio/index.json", "r");
    if (!f) return out;
    JsonDocument doc;
    if (!deserializeJson(doc, f)) {
        for (JsonObject o : doc.as<JsonArray>()) {
            AudioEntry e;
            e.file   = o["f"] | "";
            e.name   = o["n"] | "Offline Track";
            e.bytes  = o["b"] | 0;
            e.durSec = o["d"] | 0;
            if (e.file.length() > 0 && LittleFS.exists("/audio/" + e.file)) {
                out.push_back(e);
            }
        }
    }
    f.close();
    return out;
}

void CompanionStore::saveAudioIndexLocked(const std::vector<AudioEntry>& items) {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (const auto& e : items) {
        JsonObject o = arr.add<JsonObject>();
        o["f"] = e.file;
        o["n"] = e.name;
        o["b"] = e.bytes;
        o["d"] = e.durSec;
    }
    File f = LittleFS.open("/audio/index.json", "w");
    if (f) {
        serializeJson(doc, f);
        f.close();
    }
    _audioCount = (uint32_t)items.size();
}

String CompanionStore::nextAudioFilename(const String& rawName) {
    String clean;
    for (size_t i = 0; i < rawName.length() && clean.length() < 24; ++i) {
        char c = rawName[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            clean += c;
        } else if (c == ' ') {
            clean += '_';
        }
    }
    if (clean.isEmpty()) clean = "track";
    char buf[40];
    snprintf(buf, sizeof(buf), "%s_%04lx.adp", clean.c_str(), (unsigned long)(millis() & 0xFFFF));
    return String(buf);
}

bool CompanionStore::registerAudio(const String& file, const String& name, uint32_t bytes, uint32_t durSec) {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    auto items = loadAudioIndexLocked();
    items.push_back({file, name, bytes, durSec});
    saveAudioIndexLocked(items);
    refreshFsStats();
    xSemaphoreGive(_mtx);
    return true;
}

bool CompanionStore::deleteAudio(const String& file) {
    if (file.indexOf("..") >= 0 || file.indexOf('/') >= 0) return false;
    xSemaphoreTake(_mtx, portMAX_DELAY);
    LittleFS.remove("/audio/" + file);
    auto items = loadAudioIndexLocked();
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].file == file) {
            items.erase(items.begin() + i);
            break;
        }
    }
    saveAudioIndexLocked(items);
    refreshFsStats();
    xSemaphoreGive(_mtx);
    return true;
}

String CompanionStore::listAudioJson() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    auto items = loadAudioIndexLocked();
    xSemaphoreGive(_mtx);

    JsonDocument doc;
    JsonArray arr = doc["tracks"].to<JsonArray>();
    for (const auto& e : items) {
        JsonObject o = arr.add<JsonObject>();
        o["file"]  = e.file;
        o["name"]  = e.name;
        o["bytes"] = e.bytes;
        o["dur"]   = e.durSec;
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String CompanionStore::listRadioStationsJson() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    auto items = loadAudioIndexLocked();
    xSemaphoreGive(_mtx);

    JsonDocument doc;
    JsonArray arr = doc["stations"].to<JsonArray>();
    for (size_t i = 0; i < items.size(); ++i) {
        JsonObject o = arr.add<JsonObject>();
        o["id"]      = items[i].file;
        o["title"]   = items[i].name;
        o["channel"] = "N16R8 Offline";
        char dBuf[16];
        uint32_t m = items[i].durSec / 60;
        uint32_t s = items[i].durSec % 60;
        snprintf(dBuf, sizeof(dBuf), "%lu:%02lu", (unsigned long)m, (unsigned long)s);
        o["duration"] = String(dBuf);
        o["url"]      = "n16r8://" + items[i].file;
    }
    String out;
    serializeJson(doc, out);
    return out;
}

String CompanionStore::getWeatherJson() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String copy = _cachedWeather;
    xSemaphoreGive(_mtx);
    return copy;
}

void CompanionStore::saveWeatherJson(const String& json) {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    _cachedWeather = json;
    File f = LittleFS.open("/weather.json", "w");
    if (f) {
        f.print(json);
        f.close();
    }
    refreshFsStats();
    xSemaphoreGive(_mtx);
}

String CompanionStore::getCity() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String copy = _cachedCity;
    xSemaphoreGive(_mtx);
    return copy;
}

void CompanionStore::setCity(const String& city) {
    if (city.isEmpty()) return;
    xSemaphoreTake(_mtx, portMAX_DELAY);
    _cachedCity = city;
    xSemaphoreGive(_mtx);

    Preferences prefs;
    prefs.begin("companion", false);
    prefs.putString("city", city);
    prefs.end();
}

String CompanionStore::getFlashcardJson() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String out = "{\"mastered\":0,\"streak\":0,\"notes\":[]}";
    if (LittleFS.exists("/flashcard.json")) {
        File f = LittleFS.open("/flashcard.json", "r");
        if (f) {
            String tmp = f.readString();
            f.close();
            if (tmp.length() > 2) out = tmp;
        }
    }
    xSemaphoreGive(_mtx);
    return out;
}

void CompanionStore::saveFlashcardJson(const String& json) {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    File f = LittleFS.open("/flashcard.json", "w");
    if (f) {
        f.print(json);
        f.close();
    }
    refreshFsStats();
    xSemaphoreGive(_mtx);
}
