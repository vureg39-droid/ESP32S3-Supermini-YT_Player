#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <sys/time.h>
#include <time.h>
#include "config.h"
#include "protocol.h"
#include "display_driver.h"
#include "buttons.h"
#include "av_player.h"
#include "wifi_client.h"
#include "lily_client.h"
#include "display_ui.h"

LGFX_ST7789      tft;
Buttons          buttons;
AVPlayer         avPlayer;
WifiStreamClient netClient;
LilyClient       lilyClient;
DisplayUI        ui;

static uint32_t lastTelemetryMs = 0;
static uint32_t bootWaitStartMs = 0;
static bool     bootCompleted = false;
static volatile bool     volSendPending = false;
static volatile uint32_t volChangedMs = 0;
static uint8_t           lastSavedNvsVol = 255;
static uint8_t           lastSavedNvsBr  = 255;
static uint8_t           lastSavedNvsRot = 255;
static uint8_t           lastSavedNvsTkRot = 255;

static void triggerWifiConfigPortal(bool waitBootRelease);
static void triggerWifiPortalFromMenu() {
    triggerWifiConfigPortal(false);
}

static void applySettingsJson(const String& jsonStr) {
    JsonDocument doc;
    if (deserializeJson(doc, jsonStr)) return;

    Preferences prefs;
    prefs.begin("ytplayer", false);

    AppSettings cfg = ui.getSettings();

    if (doc["volume"].is<int>()) {
        // Ignore stale server echo while user is actively pressing hardware UP/DOWN buttons
        bool recentLocal = ((volChangedMs != 0) && ((millis() - volChangedMs) < 900UL)) ||
                           ui.isLocalVolumeRecent(900UL);
        if (!recentLocal) {
            uint8_t vol = constrain(doc["volume"].as<int>(), 0, 100);
            cfg.volume = vol;
            avPlayer.setVolume(vol);
            ui.notifyLocalVolumeChange(vol);
            if (vol != lastSavedNvsVol) {
                prefs.putUChar("vol", vol);
                lastSavedNvsVol = vol;
            }
            if (avPlayer.isPlaying() && !avPlayer.isAudioOnly()) {
                avPlayer.triggerOSD(OSD_TIMEOUT_MS);
            }
        }
    }
    if (doc["brightness"].is<int>()) {
        uint8_t br = constrain(doc["brightness"].as<int>(), 10, 255);
        cfg.brightness = br;
        tft.setBrightness(br);
        if (br != lastSavedNvsBr) {
            prefs.putUChar("bright", br);
            lastSavedNvsBr = br;
        }
    }
    if (doc["rotation"].is<int>()) {
        int rot = doc["rotation"].as<int>();
        if (rot == 1 || rot == 3) {
            int oldRot = cfg.rotation;
            cfg.rotation = (uint8_t)rot;
            if (!avPlayer.isTikTok() && ui.getCurrentScreen() != Screen::TIKTOK_WAIT) {
                TftLockGuard lock;
                tft.setRotation(rot);
            }
            if ((uint8_t)rot != lastSavedNvsRot) {
                prefs.putUChar("rot", (uint8_t)rot);
                lastSavedNvsRot = (uint8_t)rot;
            }
            if (rot != oldRot && !avPlayer.isTikTok() && ui.getCurrentScreen() != Screen::TIKTOK_WAIT) {
                ui.redrawCurrentScreen();
            }
        }
    }
    if (doc["tiktok_rotation"].is<int>()) {
        uint8_t tkRot = (uint8_t)(doc["tiktok_rotation"].as<int>() & 3);
        if (tkRot != cfg.tiktokRotation && !ui.isLocalTkRotRecent()) {
            uint8_t oldRot = cfg.tiktokRotation;
            bool orientFlip = ((oldRot & 1) != (tkRot & 1));
            cfg.tiktokRotation = tkRot;
            if (tkRot != lastSavedNvsTkRot) {
                prefs.putUChar("tk_rot", tkRot);
                lastSavedNvsTkRot = tkRot;
            }
            if (avPlayer.isTikTok() || ui.getCurrentScreen() == Screen::TIKTOK_WAIT) {
                if (orientFlip && avPlayer.isTikTok() && avPlayer.isPlaying()) {
                    avPlayer.endStream();
                }
                TftLockGuard lock;
                tft.setVerticalScrollStart(0);
                tft.setRotation(tkRot);
                tft.fillScreen(TFT_BLACK);
                if (ui.getCurrentScreen() == Screen::TIKTOK_WAIT) ui.redrawCurrentScreen();
            }
        }
    }
    if (doc["play_mode"].is<const char*>()) {
        cfg.playMode = doc["play_mode"].as<String>();
    }
    if (doc["seek_step"].is<int>()) {
        int s = doc["seek_step"].as<int>();
        if (s == 10 || s == 15 || s == 30) cfg.seekStep = (uint8_t)s;
    }
    if (doc["auto_next"].is<bool>()) {
        cfg.autoNext = doc["auto_next"].as<bool>();
    }
    if (doc["norm"].is<bool>()) {
        cfg.norm = doc["norm"].as<bool>();
    }
    if (doc["sponsor_block"].is<bool>()) {
        cfg.sponsorBlock = doc["sponsor_block"].as<bool>();
    }
    if (doc["city"].is<const char*>()) {
        cfg.city = doc["city"].as<String>();
    }
    if (doc["web_pass_on"].is<bool>()) {
        cfg.webPassOn = doc["web_pass_on"].as<bool>();
    }
    if (doc["web_password"].is<const char*>()) {
        cfg.webPassword = doc["web_password"].as<String>();
    }
    if (doc["fav_count"].is<int>()) {
        cfg.favCount = doc["fav_count"].as<int>();
    }
    if (doc["hist_count"].is<int>()) {
        cfg.histCount = doc["hist_count"].as<int>();
    }

    prefs.end();
    ui.updateSettings(cfg);
}

// ---------------------------------------------------------------------------
// Fast path for volume & seek buttons during playback
// ---------------------------------------------------------------------------
static bool fastButtonHandler(BtnEvent ev) {
    if (!bootCompleted) return false;
    ui.noteUserActivity();
    if (ui.getCurrentScreen() != Screen::PLAYER) return false;

    bool isTkMode = avPlayer.isTikTok();
    BtnEvent volUpEv   = isTkMode ? BtnEvent::RIGHT : BtnEvent::UP;
    BtnEvent volDownEv = isTkMode ? BtnEvent::LEFT  : BtnEvent::DOWN;

    if (ev == volUpEv || ev == volDownEv) {
        if (!avPlayer.isPlaying()) return false;
        int v = avPlayer.getVolume();
        if (ev == volUpEv) {
            v = (v < 20) ? min(20, v + 2) : min(100, v + 5);
        } else {
            v = (v <= 20) ? max(0, v - 2) : max(20, v - 5);
        }
        avPlayer.setVolume((uint8_t)v);
        ui.notifyLocalVolumeChange((uint8_t)v);
        if (!avPlayer.isAudioOnly()) {
            avPlayer.triggerVolumeOSD(1600);
        }
        volChangedMs = millis();
        volSendPending = true;
        return true;
    }

    if (isTkMode) {
        // Let UP/DOWN pass through to DisplayUI::handleButton for Prev/Next TikTok clip!
        return false;
    }

    if (ev == BtnEvent::LEFT || ev == BtnEvent::RIGHT) {
        if (buttons.isFastRepeat()) return true;
        if (!avPlayer.isPlaying() && avPlayer.getSeekTargetSec() < 0) return false;

        const StreamMeta& meta = avPlayer.getMeta();
        if (meta.isLive) return true; // Cannot seek live radio

        int32_t step = (int32_t)ui.getSettings().seekStep;
        if (step <= 0) step = 10;
        int32_t curSeek = avPlayer.getSeekTargetSec();
        int32_t base = (curSeek >= 0) ? curSeek : (int32_t)avPlayer.getElapsedSec();
        int32_t target = base + ((ev == BtnEvent::RIGHT) ? step : -step);
        if (target < 0) target = 0;
        if (meta.durationSec > 0 && target >= (int32_t)meta.durationSec) {
            target = (meta.durationSec > 2) ? (int32_t)(meta.durationSec - 2) : 0;
        }
        avPlayer.setSeekTargetSec(target);
        netClient.sendSeek((uint32_t)target);
        return true;
    }

    return false;
}

static void fastButtonTick() {
    // Handled safely on main loopTask to persist NVS + sync UI & Server cleanly
}

static void rgbLedTaskEntry(void* /*arg*/) {
    float hue = 0.0f;
    float curPulse = 0.0f;
    uint32_t lastBeatMs = 0;
    uint8_t prevR = 255, prevG = 255, prevB = 255;

    while (true) {
        uint32_t now = millis();

        if (avPlayer.isAlarmRinging()) {
            // Crisp alternating gold/cyan 4 Hz beacon while Timer or Alarm is ringing
            uint8_t phase = (uint8_t)((now / 250UL) & 1UL);
            uint8_t r8 = phase ? 255 : 0;
            uint8_t g8 = phase ? 185 : 220;
            uint8_t b8 = phase ? 20  : 255;
            uint8_t bright = 56;
            uint8_t r = (uint8_t)(((uint16_t)r8 * bright) / 255);
            uint8_t g = (uint8_t)(((uint16_t)g8 * bright) / 255);
            uint8_t b = (uint8_t)(((uint16_t)b8 * bright) / 255);
            if (r != prevR || g != prevG || b != prevB) {
                neopixelWrite(RGB_LED_PIN, r, g, b);
                prevR = r; prevG = g; prevB = b;
            }
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }

        if (!ui.isNightHourActive() && !ui.isPanelSleeping() && avPlayer.isAudioOutputActive() && avPlayer.getVolume() > 0) {
            float bass = avPlayer.getBassLevel();
            if (bass > 0.14f && bass >= curPulse) {
                // Rising bass hit: snap flash on immediately and shift color on new beats
                if (curPulse < 0.25f && (now - lastBeatMs) >= 95UL) {
                    hue += 235.0f;
                    if (hue >= 1536.0f) hue -= 1536.0f;
                    lastBeatMs = now;
                }
                curPulse = bass;
            } else {
                // Fast exponential decay so LED turns completely OFF between bass beats
                curPulse *= 0.74f;
                if (curPulse < 0.05f) curPulse = 0.0f;
            }
        } else {
            // Completely OFF when idle, paused, silent, or muted
            curPulse = 0.0f;
        }

        uint8_t r = 0, g = 0, b = 0;
        if (curPulse > 0.0f) {
            int h = (int)hue;
            int sector = h / 256;
            int f = h & 255;
            uint8_t r8 = 0, g8 = 0, b8 = 0;
            switch (sector) {
                case 0: r8 = 255;     g8 = f;       b8 = 0;       break;
                case 1: r8 = 255 - f; g8 = 255;     b8 = 0;       break;
                case 2: r8 = 0;       g8 = 255;     b8 = f;       break;
                case 3: r8 = 0;       g8 = 255 - f; b8 = 255;     break;
                case 4: r8 = f;       g8 = 0;       b8 = 255;     break;
                default: r8 = 255;    g8 = 0;       b8 = 255 - f; break;
            }

            // Scale flash peak by volume (punchy curve so bass flashes clearly)
            float volNorm = (float)avPlayer.getVolume() / 100.0f;
            float volScale = 0.35f + 0.65f * volNorm;
            float bright = (curPulse * curPulse * 0.45f + curPulse * 0.55f) * volScale * (float)RGB_LED_MAX_BRIGHT;
            uint16_t scale = (uint16_t)(bright + 0.5f);
            if (scale > RGB_LED_MAX_BRIGHT) scale = RGB_LED_MAX_BRIGHT;

            r = (uint8_t)(((uint16_t)r8 * scale) / 255);
            g = (uint8_t)(((uint16_t)g8 * scale) / 255);
            b = (uint8_t)(((uint16_t)b8 * scale) / 255);
        }

        if (r != prevR || g != prevG || b != prevB) {
            neopixelWrite(RGB_LED_PIN, r, g, b);
            prevR = r;
            prevG = g;
            prevB = b;
        }
        vTaskDelay(pdMS_TO_TICKS((curPulse > 0.0f || avPlayer.isAudioOutputActive()) ? 10 : 50)); // 100Hz on bass beats, 20Hz idle
    }
}

static std::vector<VideoItem> parseVideoArray(JsonArray arr) {
    std::vector<VideoItem> items;
    for (JsonObject obj : arr) {
        VideoItem it;
        it.id       = obj["id"] | "";
        it.title    = obj["title"] | "Untitled";
        it.channel  = obj["channel"] | "";
        it.duration = obj["duration_str"] | "";
        it.url      = obj["url"] | "";
        items.push_back(it);
    }
    return items;
}

static void processNetEvents() {
    ThumbPacket tp;
    int thumbBudget = (ui.isAnimating() || ui.isGameHighFps()) ? 0 : 1; // decode 1 thumb per idle tick so buttons stay instant
    while (thumbBudget-- > 0 && netClient.popThumb(tp)) {
        ui.onThumbReceived(tp.kind, tp.id, tp.jpeg, tp.len);
        if (tp.jpeg) free(tp.jpeg);
    }

    NetEvent evt;
    while (netClient.popEvent(evt)) {
        switch (evt.type) {
            case PKT_STREAM_START:
                if (!avPlayer.isAirPlay() && ui.isStreamStartSuppressed()) {
                    avPlayer.endStream();
                    if (netClient.isConnected()) netClient.sendStop();
                    break;
                }
                if (avPlayer.isAirPlay() ||
                    (ui.getCurrentScreen() != Screen::LILY_VIEW &&
                     ui.getCurrentScreen() != Screen::LILY_SCAN)) {
                    buttons.flushQueue();
                    ui.showPlayer();
                }
                break;

            case PKT_AIRPLAY_META: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    if (doc["vol"].is<int>()) {
                        uint8_t v = (uint8_t)constrain(doc["vol"].as<int>(), 0, 100);
                        ui.notifyLocalVolumeChange(v);
                    }
                    ui.refreshMusicPlayerMeta();
                }
                break;
            }

            case PKT_STREAM_END:
                if (ui.getCurrentScreen() == Screen::PLAYER) {
                    buttons.flushQueue();
                    ui.returnFromPlayer();
                } else if (ui.getCurrentScreen() == Screen::LOADING) {
                    buttons.flushQueue();
                    ui.returnFromLoading();
                }
                break;

            case PKT_SUGGEST_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    String q = doc["query"] | "";
                    bool openList = doc["open_list"] | false;
                    std::vector<String> items;
                    JsonArray arr = doc["suggestions"].as<JsonArray>();
                    for (JsonVariant v : arr) {
                        String s = v.as<String>();
                        if (s.length() > 0) items.push_back(s);
                    }
                    if (openList) ui.showSuggestions(q, items);
                    else ui.updateLiveSuggestions(q, items);
                }
                break;
            }

            case PKT_SEARCH_RESULT: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    String q = doc["query"] | "";
                    ui.showSearchResults(q, parseVideoArray(doc["results"].as<JsonArray>()));
                }
                break;
            }

            case PKT_HISTORY_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    ui.showHistory(parseVideoArray(doc["history"].as<JsonArray>()));
                }
                break;
            }

            case PKT_FAVORITES_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    String toast = doc["toast"] | "";
                    if (toast.length() > 0 && ui.getCurrentScreen() != Screen::FAVORITES) {
                        ui.showToast(toast, 1500);
                    } else {
                        ui.showFavorites(parseVideoArray(doc["favorites"].as<JsonArray>()), toast);
                    }
                }
                break;
            }

            case PKT_RADIO_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    ui.showRadio(parseVideoArray(doc["stations"].as<JsonArray>()));
                }
                break;
            }

            case PKT_RECOMMEND_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    ui.showRecommend(parseVideoArray(doc["videos"].as<JsonArray>()));
                }
                break;
            }

            case PKT_WEATHER_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    WeatherInfo w;
                    w.valid     = doc["ok"] | false;
                    w.tempC     = doc["temp_c"] | 0.0f;
                    w.humidity  = doc["humidity"] | 0;
                    w.windKmh   = doc["wind_kmh"] | 0.0f;
                    w.code      = doc["code"] | 0;
                    w.lo        = doc["lo"] | 0;
                    w.hi        = doc["hi"] | 0;
                    w.rain      = doc["rain"] | 0;
                    w.isDay     = (doc["is_day"] | 1) != 0;
                    w.city      = doc["city"] | "Hà Nội";
                    w.condition = doc["condition"] | "Nhiều mây";
                    w.icon      = doc["icon"] | "cloud";
                    JsonArray dArr = doc["days"].as<JsonArray>();
                    for (JsonObject d : dArr) {
                        ForecastDay fd;
                        fd.dow  = d["dow"] | "--";
                        fd.code = d["code"] | 0;
                        fd.hi   = d["hi"] | 0;
                        fd.lo   = d["lo"] | 0;
                        fd.rain = d["rain"] | 0;
                        w.days.push_back(fd);
                    }
                    long long epoch = doc["epoch"] | 0LL;
                    if (epoch > 1700000000LL && time(nullptr) < 1700000000L) {
                        struct timeval tv{ (time_t)epoch, 0 };
                        settimeofday(&tv, nullptr);
                    }
                    ui.updateWeather(w);
                }
                break;
            }

            case PKT_PC_STATS_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    PcStats pc;
                    pc.valid     = doc["ok"] | false;
                    pc.host      = doc["host"] | "PC";
                    pc.cpuPct    = doc["cpu"] | 0.0f;
                    pc.ramPct    = doc["ram"] | 0.0f;
                    pc.ramUsedGb = doc["used"] | 0.0f;
                    pc.ramTotalGb = doc["total"] | 0.0f;
                    pc.diskPct   = doc["disk"] | 0.0f;
                    pc.downBps   = doc["down"] | 0UL;
                    pc.upBps     = doc["up"] | 0UL;
                    ui.updatePcStats(pc);
                }
                break;
            }

            case PKT_PC_APPS_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    std::vector<PcAppItem> apps;
                    JsonArray arr = doc["apps"].as<JsonArray>();
                    for (JsonObject obj : arr) {
                        PcAppItem a;
                        a.id      = obj["id"] | "";
                        a.name    = obj["name"] | "App";
                        a.sub     = obj["sub"] | "";
                        a.kind    = obj["kind"] | "app";
                        a.running = obj["running"] | false;
                        if (a.id.length() > 0) apps.push_back(a);
                    }
                    ui.showPcApps(apps);
                }
                break;
            }

            case PKT_PC_ACTION_RESP: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    bool ok      = doc["ok"] | false;
                    String msg   = doc["msg"] | "";
                    String id    = doc["id"] | "";
                    bool running = doc["running"] | false;
                    ui.onPcActionResult(ok, msg, id, running);
                }
                break;
            }

            case PKT_PC_QUICK_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    std::vector<PcQuickItem> items;
                    JsonArray arr = doc["quick"].as<JsonArray>();
                    for (JsonObject obj : arr) {
                        PcQuickItem q;
                        q.cmd   = obj["cmd"] | "";
                        q.label = obj["name"] | "";
                        q.badge = obj["badge"] | "";
                        if (q.cmd.length() > 0 && q.label.length() > 0) items.push_back(q);
                    }
                    ui.updatePcQuickList(items);
                }
                break;
            }

            case PKT_SETTINGS:
                applySettingsJson(evt.json);
                break;

            case PKT_TIKTOK_DATA: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    bool ok = doc["ok"] | false;
                    String status = doc["status"] | "";
                    ui.onTikTokStatus(ok, status);
                }
                break;
            }

            case PKT_CONTROL: {
                JsonDocument doc;
                if (!deserializeJson(doc, evt.json)) {
                    String action = doc["action"] | "";
                    if (action == "pause") avPlayer.setPaused(true);
                    else if (action == "resume") avPlayer.setPaused(false);
                    else if (action == "osd") avPlayer.triggerOSD(OSD_TIMEOUT_MS);
                    else if (action == "stop" || action == "home") {
                        avPlayer.endStream();
                        ui.showHome();
                    }
                }
                break;
            }

            default:
                break;
        }
    }
}

static void triggerWifiConfigPortal(bool waitBootRelease) {
    Serial.println("[WIFI] Opening WiFiManager Config Portal...");
    if (avPlayer.isPlaying()) avPlayer.endStream();
    lilyClient.disconnect(true);
    if (netClient.isConnected()) netClient.sendStop();

    Preferences prefs;
    prefs.begin("ytplayer", false);
    prefs.putBool("force_portal", true);
    prefs.end();

    if (waitBootRelease && digitalRead(BTN_BOOT_PIN) == LOW) {
        ui.showBootReleasePrompt();
        uint32_t highSinceMs = 0;
        while (true) {
            if (digitalRead(BTN_BOOT_PIN) == HIGH) {
                if (highSinceMs == 0) highSinceMs = millis();
                else if ((millis() - highSinceMs) >= 120UL) break;
            } else {
                highSinceMs = 0;
            }
            delay(10);
        }
    }

    ui.showWifiPortal("ESP32-YouTube-Setup", "192.168.4.1", true);
    delay(400);
    ESP.restart();
}

void setup() {
    Serial.begin(115200);
    delay(80);
    Serial.println("\n=== ESP32-S3 YouTube Player Boot ===");

    Preferences prefs;
    prefs.begin("ytplayer", false);
    uint8_t savedVol = prefs.getUChar("vol", DEFAULT_VOLUME);
    lastSavedNvsVol = savedVol;
    uint8_t savedRot = prefs.getUChar("rot", TFT_ROTATION);
    if (savedRot != 1 && savedRot != 3) savedRot = TFT_ROTATION;
    lastSavedNvsRot = savedRot;
    uint8_t savedTkRot = prefs.getUChar("tk_rot", 0);
    if (savedTkRot > 3) savedTkRot = 0;
    lastSavedNvsTkRot = savedTkRot;
    uint8_t savedBr  = prefs.getUChar("bright", 220);
    lastSavedNvsBr = savedBr;
    uint8_t savedVcom = prefs.getUChar("vcom_v2", LGFX_ST7789::DEFAULT_VCOM);
    if (savedVcom < 8 || savedVcom > 54) savedVcom = LGFX_ST7789::DEFAULT_VCOM;
    bool savedNight = prefs.isKey("night_mode") ? prefs.getBool("night_mode", true) : true;
    uint8_t savedEq = prefs.getUChar("eq_mode", 0);
    if (savedEq > 3) savedEq = 0;
    bool savedAlmOn = prefs.isKey("alm_on") ? prefs.getBool("alm_on", false) : false;
    uint8_t savedAlmH = prefs.getUChar("alm_h", 7);
    uint8_t savedAlmM = prefs.getUChar("alm_m", 0);
    String savedStaSsid = prefs.getString("sta_ssid", "");
    String savedStaPass = prefs.getString("sta_pass", "");
    bool forcePortal = prefs.getBool("force_portal", false);
    String savedSrvIp = prefs.getString("srv_ip", SERVER_HOST);
    if (forcePortal) {
        prefs.putBool("force_portal", false);
    }
    prefs.end();

    tft.init();
    tftSpiMutex();
    tft.setVcom(savedVcom);
    tft.setRotation(savedRot);
    tft.setBrightness(savedBr);

    pinMode(BTN_BACK_PIN, INPUT_PULLUP);
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);

    ui.begin(&tft, &avPlayer, &netClient, &lilyClient);
    avPlayer.setEqMode(savedEq);
    ui.initHardwareSettings(savedVol, savedBr, savedRot, savedVcom, savedTkRot, savedNight, savedEq);
    ui.initAlarmSettings(savedAlmOn, savedAlmH, savedAlmM);
    ui.setWifiPortalCallback(triggerWifiPortalFromMenu);

    // Terminal Hardware Check Boot Sequence
    ui.bootTermInit();

    char detail[48];
    snprintf(detail, sizeof(detail), " %dx%d ST7789", (int)tft.width(), (int)tft.height());
    ui.bootTermStep("Screen", tft.width() > 0 && tft.height() > 0, detail);

    size_t psramMb = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / (1024 * 1024);
    snprintf(detail, sizeof(detail), " PSRAM %uMB", (unsigned)psramMb);
    ui.bootTermStep("Memory", psramMb > 0, detail);

    bool avOk = avPlayer.begin(&tft);
    snprintf(detail, sizeof(detail), " I2S %uHz", (unsigned)AUDIO_SAMPLE_RATE);
    ui.bootTermStep("Audio", avOk, detail);
    avPlayer.setVolume(savedVol);

    // Start 100Hz bass-reactive RGB LED task on Core 0 (4KB stack for safe RMT driver calls)
    xTaskCreatePinnedToCore(rgbLedTaskEntry, "Led_RGB", 4096, nullptr, 1, nullptr, 0);

    ui.bootTermStatus("WiFi", "...");

    // WiFiManager setup (preserve real router credentials before N16R8-Direct fallback)
    WiFi.mode(WIFI_STA);
    String routerSsid = savedStaSsid;
    String routerPass = savedStaPass;
    {
        wifi_config_t curCfg{};
        if (esp_wifi_get_config(WIFI_IF_STA, &curCfg) == ESP_OK && curCfg.sta.ssid[0] != '\0') {
            String curSsid = String(reinterpret_cast<const char*>(curCfg.sta.ssid));
            String curPass = String(reinterpret_cast<const char*>(curCfg.sta.password));
            if (curSsid.length() > 0 && curSsid != "N16R8-Direct") {
                routerSsid = curSsid;
                routerPass = curPass;
            }
        }
    }

    WiFiManager wm;
    wm.setDebugOutput(false);
    wm.setConnectTimeout(12);

    WiFiManagerParameter customSrvIp("server_ip", "Server IP (PC - tuy chon)", savedSrvIp.c_str(), 40);
    wm.addParameter(&customSrvIp);
    wm.setAPCallback([](WiFiManager* myWm) {
        ui.showWifiPortal(myWm->getConfigPortalSSID().c_str(), WiFi.softAPIP().toString().c_str());
    });

    auto reprintBootSummary = [&]() {
        ui.bootTermInit();
        snprintf(detail, sizeof(detail), " %dx%d ST7789", (int)tft.width(), (int)tft.height());
        ui.bootTermStep("Screen", tft.width() > 0 && tft.height() > 0, detail);
        snprintf(detail, sizeof(detail), " PSRAM %uMB", (unsigned)psramMb);
        ui.bootTermStep("Memory", psramMb > 0, detail);
        snprintf(detail, sizeof(detail), " I2S %uHz", (unsigned)AUDIO_SAMPLE_RATE);
        ui.bootTermStep("Audio", avOk, detail);
        ui.bootTermStatus("WiFi", "...");
    };

    auto runInteractivePortal = [&](uint32_t timeoutSec) -> bool {
        WiFi.persistent(true);
        wm.setConfigPortalTimeout(timeoutSec);
        wm.setConfigPortalBlocking(false);
        wm.startConfigPortal("ESP32-YouTube-Setup");

        uint32_t portalStartMs = millis();
        uint32_t backLowSince = 0;
        int lastRemSec = -1;
        while (wm.getConfigPortalActive()) {
            wm.process();
            uint32_t elSec = (millis() - portalStartMs) / 1000UL;
            if (elSec >= timeoutSec) {
                wm.stopConfigPortal();
                break;
            }
            int remSec = (int)(timeoutSec - elSec);
            if (remSec != lastRemSec) {
                lastRemSec = remSec;
                ui.showWifiPortal(wm.getConfigPortalSSID().c_str(),
                                  WiFi.softAPIP().toString().c_str(), false, remSec);
            }
            if (digitalRead(BTN_BACK_PIN) == LOW) {
                if (backLowSince == 0) backLowSince = millis();
                else if ((millis() - backLowSince) >= 40UL) {
                    wm.stopConfigPortal();
                    break;
                }
            } else {
                backLowSince = 0;
            }
            delay(10);
        }
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        return (WiFi.status() == WL_CONNECTED);
    };

    bool wifiOk = false;
    bool showedPortalUi = false;
    if (forcePortal) {
        showedPortalUi = true;
        wifiOk = runInteractivePortal(300);
        if (!wifiOk && routerSsid.length() > 0) {
            WiFi.persistent(false);
            WiFi.mode(WIFI_STA);
            WiFi.begin(routerSsid.c_str(), routerPass.c_str());
            uint32_t tRouter = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - tRouter < 6000UL)) {
                delay(150);
            }
            wifiOk = (WiFi.status() == WL_CONNECTED);
        }
        if (!wifiOk) {
            WiFi.persistent(false);
            WiFi.begin("N16R8-Direct", "12345678");
            uint32_t tAp = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - tAp < 5500UL)) {
                delay(150);
            }
            wifiOk = (WiFi.status() == WL_CONNECTED);
        }
    } else if (routerSsid.length() > 0) {
        ui.bootTermStatus("WiFi", (String(" ") + routerSsid).c_str());
        WiFi.persistent(false);
        WiFi.begin(routerSsid.c_str(), routerPass.c_str());
        uint32_t tRouter = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - tRouter < 10000UL)) {
            delay(150);
        }
        wifiOk = (WiFi.status() == WL_CONNECTED);
        if (!wifiOk) {
            ui.bootTermStatus("WiFi", " N16R8-Direct...");
            WiFi.persistent(false);
            WiFi.begin("N16R8-Direct", "12345678");
            uint32_t tAp = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - tAp < 5500UL)) {
                delay(150);
            }
            wifiOk = (WiFi.status() == WL_CONNECTED);
        }
    } else {
        showedPortalUi = true;
        wifiOk = runInteractivePortal(180);
        if (!wifiOk) {
            WiFi.persistent(false);
            WiFi.begin("N16R8-Direct", "12345678");
            uint32_t tAp = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - tAp < 5500UL)) {
                delay(150);
            }
            wifiOk = (WiFi.status() == WL_CONNECTED);
        }
    }

    if (showedPortalUi) {
        reprintBootSummary();
    }

    if (wifiOk && WiFi.SSID().length() > 0 && WiFi.SSID() != "N16R8-Direct") {
        wifi_config_t curCfg{};
        if (esp_wifi_get_config(WIFI_IF_STA, &curCfg) == ESP_OK && curCfg.sta.ssid[0] != '\0') {
            String curSsid = String(reinterpret_cast<const char*>(curCfg.sta.ssid));
            String curPass = String(reinterpret_cast<const char*>(curCfg.sta.password));
            if (curSsid.length() > 0 && (curSsid != savedStaSsid || curPass != savedStaPass)) {
                routerSsid = curSsid;
                routerPass = curPass;
                Preferences wp;
                wp.begin("ytplayer", false);
                wp.putString("sta_ssid", routerSsid);
                wp.putString("sta_pass", routerPass);
                wp.end();
            }
        }
    }
    netClient.setRouterCredentials(routerSsid, routerPass);

    String newSrvIp = customSrvIp.getValue();
    newSrvIp.trim();
    if (newSrvIp.length() > 0 && newSrvIp != savedSrvIp) {
        Preferences wp;
        wp.begin("ytplayer", false);
        wp.putString("srv_ip", newSrvIp);
        wp.end();
    }

    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);

    // Configure GMT+7 NTP clock
    configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com", "vn.pool.ntp.org");

    snprintf(detail, sizeof(detail), " %s", wifiOk ? WiFi.localIP().toString().c_str() : "Offline");
    ui.bootTermStep("WiFi", wifiOk, detail);

    ui.bootTermStatus("Server", "...");

    buttons.setFastHandler(fastButtonHandler);
    buttons.setTickCallback(fastButtonTick);
    buttons.begin();

    netClient.begin(&avPlayer);
    lilyClient.begin(&avPlayer);
    netClient.startTask();
    avPlayer.startTasks();
    Serial.printf("[SYS] Ready — Free PSRAM: %u B | Free SRAM: %u B\n",
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    bootWaitStartMs = millis();
}

void loop() {
    // 1. Handle Boot -> Home transition once Server connects (or 6s offline fallback so Games/Clock work standalone!)
    if (!bootCompleted) {
        NetStatus st = netClient.getStatus();
        if (st == NetStatus::CONNECTED) {
            char detail[48];
            snprintf(detail, sizeof(detail), " %s", netClient.getServerIp().c_str());
            ui.bootTermStep("Server", true, detail);
            ui.bootTermStep("Ready", true, " ESP32-S3 YouTube");
            delay(400);
            bootCompleted = true;
            buttons.flushQueue();
            ui.showHome(false);
        } else if (millis() - bootWaitStartMs >= 6000UL) {
            ui.bootTermStep("Server", false, " Offline (tự kết nối nền)");
            delay(450);
            bootCompleted = true;
            buttons.flushQueue();
            ui.showHome(false);
        }
    }

    // 2. Process incoming server events & LilyGO Flashcard Link
    processNetEvents();
    lilyClient.poll();

    // 2b. Live BOOT (GPIO 0) 5-second Wi-Fi portal hold overlay
    if (bootCompleted) {
        uint32_t bootHeld = buttons.bootHoldMs();
        if (bootHeld >= 800UL) {
            ui.showBootHoldOverlay(bootHeld, BTN_BOOT_HOLD_MS);
        } else if (ui.isBootHoldActive()) {
            ui.clearBootHoldOverlay();
        }
    }

    // 3. Drain up to 6 queued hardware button events for zero-lag response
    for (int i = 0; i < 6; ++i) {
        BtnEvent ev = buttons.poll();
        if (ev == BtnEvent::NONE) break;
        if (ev == BtnEvent::BOOT_LONG_5S) {
            triggerWifiConfigPortal(true);
            return;
        }
        if (bootCompleted && !ui.isBootHoldActive()) {
            ui.handleButton(ev, buttons.isLastRepeat());
        }
    }

    // 4. Periodic UI animations & 60 FPS mini-games
    ui.tick();

    // 4b. Debounced volume commit (NVS save + Settings sync + Server report, zero flash wear)
    uint32_t now = millis();
    if (volSendPending && (now - volChangedMs >= 260UL)) {
        volSendPending = false;
        uint8_t curVol = avPlayer.getVolume();
        ui.syncVolumeSetting(curVol);
        if (curVol != lastSavedNvsVol) {
            Preferences vp;
            vp.begin("ytplayer", false);
            vp.putUChar("vol", curVol);
            vp.end();
            lastSavedNvsVol = curVol;
        }
        if (netClient.isAirPlayActive()) {
            netClient.sendAirPlayVolume(curVol);
        }
        if (netClient.isConnected()) {
            netClient.sendVolume(curVol);
        }
    }

    // 5. Adaptive telemetry cadence: 250ms while streaming (PLL sync), 1500ms while idle
    uint32_t telePeriod = avPlayer.isPlaying() ? TELEMETRY_PERIOD_MS : 1500UL;
    if (netClient.isConnected() && (now - lastTelemetryMs >= telePeriod)) {
        lastTelemetryMs = now;
        netClient.sendTelemetry(ui.getScreenName());
    }

    // 6. ProMotion-style adaptive loop pacing (1ms while TTS/LilyLink N16R8 or animations run)
    if (ui.isAnimating() || ui.isGameHighFps() || avPlayer.isTtsActive() || lilyClient.isN16R8Mode()) {
        delay(1);
    } else if (ui.isHighRefreshActive() || avPlayer.isPlaying()) {
        delay(3);
    } else {
        delay(12);
    }
}
