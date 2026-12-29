#include "https_worker.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

struct CityCoord {
    const char* name;
    const char* lat;
    const char* lon;
};

static const CityCoord kCities[] = {
    {"Hà Nội",          "21.0285", "105.8542"},
    {"TP. Hồ Chí Minh", "10.8231", "106.6297"},
    {"Đà Nẵng",         "16.0544", "108.2022"},
    {"Hải Phòng",       "20.8449", "106.6881"},
    {"Cần Thơ",         "10.0452", "105.7469"},
    {"Huế",             "16.4637", "107.5909"},
    {"Nha Trang",       "12.2388", "109.1967"},
    {"Đà Lạt",          "11.9404", "108.4583"},
    {"Vũng Tàu",        "10.4114", "107.1362"},
    {"Nghệ An",         "18.6796", "105.6813"},
    {"Thanh Hóa",       "19.8067", "105.7852"},
    {"Quảng Ninh",      "20.9510", "107.0748"},
    {"Bắc Ninh",        "21.1861", "106.0763"},
    {"Đồng Nai",        "10.9574", "106.8427"}
};

static void mapWmoWeather(int code, int isDay, const char*& outCond, const char*& outIcon) {
    if (code == 0) {
        outCond = isDay ? "Trời quang" : "Đêm quang";
        outIcon = isDay ? "sun" : "moon";
    } else if (code == 1 || code == 2) {
        outCond = "Ít mây";
        outIcon = isDay ? "partly" : "moon";
    } else if (code == 3) {
        outCond = "Nhiều mây";
        outIcon = "cloud";
    } else if (code == 45 || code == 48) {
        outCond = "Sương mù";
        outIcon = "fog";
    } else if (code >= 51 && code <= 57) {
        outCond = "Mưa phùn";
        outIcon = "rain";
    } else if (code >= 61 && code <= 67) {
        outCond = "Mưa";
        outIcon = "rain";
    } else if (code >= 80 && code <= 82) {
        outCond = "Mưa rào";
        outIcon = "rain";
    } else if (code >= 95) {
        outCond = "Dông bão";
        outIcon = "storm";
    } else {
        outCond = "Có mây";
        outIcon = "cloud";
    }
}

static const char* kDowShort[7] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};

static String dateStrToDow(const char* dateStr) {
    if (!dateStr || strlen(dateStr) < 10) return "--";
    struct tm tmVal{};
    int y = atoi(dateStr);
    int m = atoi(dateStr + 5);
    int d = atoi(dateStr + 8);
    tmVal.tm_year = y - 1900;
    tmVal.tm_mon = m - 1;
    tmVal.tm_mday = d;
    tmVal.tm_hour = 12;
    mktime(&tmVal);
    int wday = tmVal.tm_wday;
    if (wday < 0 || wday > 6) return "--";
    return String(kDowShort[wday]);
}

bool HttpsWorker::begin(CompanionStore* store) {
    _store = store;
    if (!_mtx) _mtx = xSemaphoreCreateMutex();
    // Parse existing cached weather summary if available
    String cached = _store->getWeatherJson();
    if (cached.length() > 20) {
        JsonDocument doc;
        if (!deserializeJson(doc, cached) && (doc["ok"] | false)) {
            _wSum.valid     = true;
            _wSum.city      = String((const char*)(doc["city"] | "Hà Nội"));
            _wSum.tempC     = doc["temp_c"] | 0.0f;
            _wSum.humidity  = doc["humidity"] | 0;
            _wSum.condition = String((const char*)(doc["condition"] | "--"));
        }
    }
    return true;
}

void HttpsWorker::startTask() {
    xTaskCreatePinnedToCore(taskEntry, "HttpsWorker", 12288, this, 1, nullptr, 0);
}

void HttpsWorker::taskEntry(void* arg) {
    ((HttpsWorker*)arg)->taskLoop();
}

bool HttpsWorker::fetchWeather() {
    if (WiFi.status() != WL_CONNECTED) return false;
    String city = _store->getCity();
    const char* lat = kCities[0].lat;
    const char* lon = kCities[0].lon;
    for (const auto& c : kCities) {
        if (city.equalsIgnoreCase(c.name)) {
            lat = c.lat;
            lon = c.lon;
            break;
        }
    }

    String url = String("https://api.open-meteo.com/v1/forecast?latitude=") + lat +
                 "&longitude=" + lon +
                 "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,weather_code,is_day"
                 "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
                 "&timezone=Asia%2FBangkok&forecast_days=6";

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);
    if (!http.begin(client, url)) return false;

    int code = http.GET();
    if (code != 200) {
        http.end();
        Serial.printf("[HTTPS] Weather HTTP %d\n", code);
        return false;
    }

    String body = http.getString();
    http.end();

    JsonDocument raw;
    if (deserializeJson(raw, body)) return false;

    JsonObject cur = raw["current"];
    JsonObject daily = raw["daily"];
    float tempC = cur["temperature_2m"] | 0.0f;
    int hum = cur["relative_humidity_2m"] | 0;
    float wind = cur["wind_speed_10m"] | 0.0f;
    int wcode = cur["weather_code"] | 0;
    int isDay = cur["is_day"] | 1;

    const char* cond = "Nhiều mây";
    const char* icon = "cloud";
    mapWmoWeather(wcode, isDay, cond, icon);

    JsonArray times = daily["time"].as<JsonArray>();
    JsonArray codes = daily["weather_code"].as<JsonArray>();
    JsonArray highs = daily["temperature_2m_max"].as<JsonArray>();
    JsonArray lows  = daily["temperature_2m_min"].as<JsonArray>();
    JsonArray rains = daily["precipitation_probability_max"].as<JsonArray>();

    int todayLo = lows.size() > 0 ? (int)roundf(lows[0] | tempC) : (int)roundf(tempC);
    int todayHi = highs.size() > 0 ? (int)roundf(highs[0] | tempC) : (int)roundf(tempC);
    int todayRain = rains.size() > 0 ? (int)(rains[0] | 0) : 0;

    JsonDocument out;
    out["ok"]        = true;
    out["city"]      = city;
    out["temp_c"]    = roundf(tempC * 10.0f) / 10.0f;
    out["humidity"]  = hum;
    out["wind_kmh"]  = roundf(wind * 10.0f) / 10.0f;
    out["code"]      = wcode;
    out["lo"]        = todayLo;
    out["hi"]        = todayHi;
    out["rain"]      = todayRain;
    out["is_day"]    = isDay;
    out["condition"] = cond;
    out["icon"]      = icon;
    out["epoch"]     = (long long)time(nullptr);

    JsonArray days = out["days"].to<JsonArray>();
    for (size_t i = 0; i < times.size() && i < 6; ++i) {
        JsonObject d = days.add<JsonObject>();
        d["dow"]  = dateStrToDow(times[i] | "");
        d["code"] = (i < codes.size()) ? (int)(codes[i] | 0) : 0;
        d["hi"]   = (i < highs.size()) ? (int)roundf(highs[i] | 0.0f) : todayHi;
        d["lo"]   = (i < lows.size())  ? (int)roundf(lows[i]  | 0.0f) : todayLo;
        d["rain"] = (i < rains.size()) ? (int)(rains[i] | 0) : 0;
    }

    String outJson;
    serializeJson(out, outJson);
    _store->saveWeatherJson(outJson);

    xSemaphoreTake(_mtx, portMAX_DELAY);
    _wSum.valid = true;
    _wSum.city = city;
    _wSum.tempC = tempC;
    _wSum.humidity = hum;
    _wSum.condition = String(cond);
    xSemaphoreGive(_mtx);

    Serial.printf("[HTTPS] Weather synced: %s %.1fC (%s)\n", city.c_str(), tempC, cond);
    return true;
}

static String cleanXmlTitle(String s) {
    s.replace("<![CDATA[", "");
    s.replace("]]>", "");
    s.replace("&amp;", "&");
    s.replace("&quot;", "\"");
    s.replace("&#39;", "'");
    s.replace("&lt;", "<");
    s.replace("&gt;", ">");
    s.trim();
    return s;
}

bool HttpsWorker::fetchNews() {
    if (WiFi.status() != WL_CONNECTED) return false;
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);
    if (!http.begin(client, "https://vnexpress.net/rss/tin-moi-nhat.rss")) return false;

    int code = http.GET();
    if (code != 200) {
        http.end();
        Serial.printf("[HTTPS] News HTTP %d\n", code);
        return false;
    }

    // Read up to 24KB cleanly into PSRAM-backed String
    WiFiClient* stream = http.getStreamPtr();
    String xml;
    xml.reserve(24576);
    uint8_t buf[512];
    uint32_t t0 = millis();
    while (http.connected() && xml.length() < 24576 && (millis() - t0 < 5000)) {
        size_t avail = stream->available();
        if (avail > 0) {
            int n = stream->readBytes(buf, min(avail, sizeof(buf) - 1));
            if (n > 0) {
                buf[n] = '\0';
                xml += (const char*)buf;
            }
        } else {
            if (!stream->connected()) break;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    http.end();

    std::vector<String> list;
    int pos = 0;
    while (list.size() < 8) {
        int itemIdx = xml.indexOf("<item>", pos);
        if (itemIdx < 0) break;
        int tStart = xml.indexOf("<title>", itemIdx);
        int tEnd = (tStart >= 0) ? xml.indexOf("</title>", tStart) : -1;
        if (tStart < 0 || tEnd < 0) break;
        String title = cleanXmlTitle(xml.substring(tStart + 7, tEnd));
        if (title.length() > 4) {
            list.push_back(title);
        }
        pos = tEnd + 8;
    }

    if (!list.empty()) {
        xSemaphoreTake(_mtx, portMAX_DELAY);
        _headlines = std::move(list);
        xSemaphoreGive(_mtx);
        Serial.printf("[HTTPS] VNExpress synced: %u headlines\n", (unsigned)_headlines.size());
        return true;
    }
    return false;
}

void HttpsWorker::taskLoop() {
    bool ntpStarted = false;
    uint32_t lastRunMs = 0;
    while (true) {
        if (WiFi.status() != WL_CONNECTED) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (!ntpStarted) {
            configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com");
            ntpStarted = true;
        }

        uint32_t now = millis();
        if (_forceRefresh || lastRunMs == 0 || (now - lastRunMs >= 900000UL)) {
            if (_busyCheckFn && _busyCheckFn()) {
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
            _forceRefresh = false;
            lastRunMs = now;
            fetchWeather();
            vTaskDelay(pdMS_TO_TICKS(200));
            if (_busyCheckFn && _busyCheckFn()) {
                for (int w = 0; w < 20 && _busyCheckFn(); ++w) {
                    vTaskDelay(pdMS_TO_TICKS(250));
                }
            }
            fetchNews();
            _lastSyncMs = millis();
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

WeatherSummary HttpsWorker::getWeatherSummary() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    WeatherSummary copy = _wSum;
    xSemaphoreGive(_mtx);
    return copy;
}

std::vector<String> HttpsWorker::getHeadlines() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    auto copy = _headlines;
    xSemaphoreGive(_mtx);
    return copy;
}

String HttpsWorker::getFirstHeadline() {
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String first = _headlines.empty() ? "" : _headlines[0];
    xSemaphoreGive(_mtx);
    return first;
}

String HttpsWorker::getNewsJson() {
    auto list = getHeadlines();
    JsonDocument doc;
    JsonArray arr = doc["headlines"].to<JsonArray>();
    for (const auto& h : list) arr.add(h);
    doc["sync_ms"] = _lastSyncMs;
    String out;
    serializeJson(doc, out);
    return out;
}
