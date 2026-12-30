#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>
#include <WiFiManager.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include "config.h"
#include "companion_store.h"
#include "https_worker.h"
#include "oled_dashboard.h"
#include "web_portal.h"
#include "hsk_engine.h"
#include "tts_synth.h"
#include "airplay_receiver.h"

static CompanionStore  store;
static HttpsWorker     httpsWorker;
static OledDashboard   oled;
static WebPortal       portal;
static HskEngine       hskEngine;
static AirPlayReceiver airplay;

static WiFiUDP teleUdp;
static WiFiUDP discUdp;
static IPAddress lastPcIp;
static uint32_t lastPcProbeMs = 0;
static volatile bool s_needNetRefresh = false;
static bool s_hasSavedRouter = false;
static uint32_t s_apEnteredMs = 0;

static void triggerWifiPortal(bool waitBootRelease) {
    Serial.println("[WIFI] Opening N16R8-Companion-Setup portal...");
    Preferences prefs;
    prefs.begin("companion", false);
    prefs.putBool("force_portal", true);
    prefs.end();
    if (waitBootRelease && digitalRead(BOOT_BTN_PIN) == LOW) {
        oled.showBootReleaseBanner();
        uint32_t highSinceMs = 0;
        while (true) {
            if (digitalRead(BOOT_BTN_PIN) == HIGH) {
                if (highSinceMs == 0) highSinceMs = millis();
                else if ((millis() - highSinceMs) >= 120UL) break;
            } else {
                highSinceMs = 0;
            }
            delay(10);
        }
    }
    delay(200);
    ESP.restart();
}

static void triggerWifiPortalFromWeb() {
    triggerWifiPortal(false);
}

static void connectWifi() {
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);

    Preferences prefs;
    prefs.begin("companion", false);
    bool forcePortal = prefs.isKey("force_portal") ? prefs.getBool("force_portal", false) : false;
    if (forcePortal) prefs.putBool("force_portal", false);
    prefs.end();

    if (forcePortal) {
        WiFi.persistent(true);
        oled.showPortalBanner();
        WiFiManager wm;
        wm.setConfigPortalTimeout(180);
        wm.startConfigPortal("N16R8-Companion-Setup");
        ESP.restart();
    }

    wifi_config_t staCfg{};
    if (esp_wifi_get_config(WIFI_IF_STA, &staCfg) == ESP_OK && staCfg.sta.ssid[0] != '\0') {
        const char* saved = reinterpret_cast<const char*>(staCfg.sta.ssid);
        if (strcmp(saved, "YOUR_WIFI_SSID") != 0 && strcmp(saved, "N16R8-Direct") != 0) {
            s_hasSavedRouter = true;
        }
    }

    // Prioritize latest Wi-Fi credentials saved in NVS (12s wait)
    WiFi.begin();
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 12000UL)) {
        oled.tick(millis());
        delay(100);
    }

    // Fallback to compile-time Wi-Fi only if real credentials are configured
    if (WiFi.status() != WL_CONNECTED &&
        strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0) {
        s_hasSavedRouter = true;
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        t0 = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 6000UL)) {
            oled.tick(millis());
            delay(100);
        }
    }

    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[WIFI] Router unreachable, starting N16R8-Direct SoftAP fallback (192.168.4.1)...");
        WiFi.mode(WIFI_AP);
        WiFi.softAP("N16R8-Direct", "12345678");
        s_apEnteredMs = millis();
        Serial.printf("[WIFI] SoftAP Ready IP=%s\n", WiFi.softAPIP().toString().c_str());
    } else {
        s_hasSavedRouter = true;
        Serial.printf("[WIFI] Connected IP=%s RSSI=%d\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
}

static void handleBootButton(uint32_t nowMs);
static void serviceDiscUdp();

static void serviceBackgroundTick(uint32_t nowMs) {
    handleBootButton(nowMs);
    serviceDiscUdp();
    hskEngine.tick();
}

void setup() {
    Serial.begin(115200);
    delay(250);
    Serial.println("\n=== ESP32-S3 N16R8 Companion Node ===");
    Serial.printf("[SYS] Flash=%u MB, PSRAM=%u bytes\n",
                  (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
                  (unsigned)ESP.getPsramSize());

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t) {
        if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED ||
            event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            WiFi.setSleep(false);
            esp_wifi_set_ps(WIFI_PS_NONE);
            WiFi.setTxPower(WIFI_POWER_19_5dBm);
            if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
                s_needNetRefresh = true;
            }
        }
    });

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    store.begin();
    httpsWorker.begin(&store);
    oled.begin(&store, &httpsWorker, &hskEngine, &airplay);

    connectWifi();
    if (MDNS.begin(COMPANION_MDNS)) {
        MDNS.addService("http", "tcp", COMPANION_HTTP_PORT);
        Serial.printf("[MDNS] http://%s.local/\n", COMPANION_MDNS);
    }

    teleUdp.begin(COMPANION_TELE_UDP_PORT);
    discUdp.begin(COMPANION_DISC_UDP_PORT);
    initTtsSynth();
    hskEngine.begin();
    airplay.begin();
    airplay.startTask();
    httpsWorker.setBusyCheck([]() -> bool { return hskEngine.isStreamingTts() || airplay.isActive(); });
    httpsWorker.startTask();
    portal.setBgTickCallback(serviceBackgroundTick);
    portal.begin(&store, &httpsWorker, &oled, &hskEngine, &airplay, triggerWifiPortalFromWeb);
    s_needNetRefresh = false; // Initial connectWifi() already registered mDNS above
}

static void maintainWifi(uint32_t nowMs) {
    static uint32_t lastReconnectMs = 0;
    static uint8_t  staFailCount = 0;
    static uint32_t lastApProbeMs = 0;

    if (WiFi.getMode() == WIFI_AP) {
        if (s_hasSavedRouter && WiFi.softAPgetStationNum() == 0 &&
            (nowMs - s_apEnteredMs >= 60000UL) &&
            (lastApProbeMs == 0 || (nowMs - lastApProbeMs >= 60000UL))) {
            lastApProbeMs = nowMs;
            Serial.println("[WIFI] Re-probing saved router from SoftAP...");
            WiFi.persistent(false);
            WiFi.mode(WIFI_STA);
            WiFi.setSleep(false);
            esp_wifi_set_ps(WIFI_PS_NONE);
            WiFi.begin();
            uint32_t t0 = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - t0 < 8000UL)) {
                oled.tick(millis());
                delay(100);
            }
            if (WiFi.status() != WL_CONNECTED) {
                WiFi.mode(WIFI_AP);
                WiFi.softAP("N16R8-Direct", "12345678");
                s_apEnteredMs = millis();
            } else {
                staFailCount = 0;
                s_needNetRefresh = true;
            }
        }
        return;
    }

    if (WiFi.getMode() != WIFI_STA) return;
    if (WiFi.status() == WL_CONNECTED) {
        staFailCount = 0;
        if (s_needNetRefresh) {
            s_needNetRefresh = false;
            MDNS.end();
            if (MDNS.begin(COMPANION_MDNS)) {
                MDNS.addService("http", "tcp", COMPANION_HTTP_PORT);
                airplay.registerMdns();
            }
            lastPcProbeMs = 0;
            Serial.printf("[WIFI] Link ready IP=%s RSSI=%d\n",
                          WiFi.localIP().toString().c_str(), WiFi.RSSI());
        }
        return;
    }
    if (nowMs - lastReconnectMs >= 10000UL) {
        lastReconnectMs = nowMs;
        staFailCount++;
        Serial.printf("[WIFI] Link lost, reconnecting (#%u)...\n", (unsigned)staFailCount);
        WiFi.persistent(false);
        if ((staFailCount % 3U) == 0U) {
            WiFi.disconnect(false);
            WiFi.begin();
        } else {
            WiFi.reconnect();
        }
    }
}

static void handleBootButton(uint32_t nowMs) {
    static bool initialized = false;
    static bool stableDown = false;
    static bool rawLast = false;
    static uint32_t rawChangeMs = 0;
    static uint32_t pressStartMs = 0;
    static uint32_t lastProgressMs = 0;
    static bool longTriggered = false;

    bool rawDown = (digitalRead(BOOT_BTN_PIN) == LOW);
    if (!initialized) {
        initialized = true;
        stableDown = rawDown;
        rawLast = rawDown;
        rawChangeMs = nowMs;
        pressStartMs = nowMs;
        longTriggered = rawDown;
        return;
    }

    if (rawDown != rawLast) {
        rawLast = rawDown;
        rawChangeMs = nowMs;
        return;
    }

    if (rawDown != stableDown) {
        if ((uint32_t)(nowMs - rawChangeMs) >= 24UL) {
            stableDown = rawDown;
            if (rawDown) {
                pressStartMs = nowMs;
                lastProgressMs = 0;
                longTriggered = false;
            } else {
                oled.clearBootHoldProgress();
                if (!longTriggered && pressStartMs > 0) {
                    uint32_t dur = nowMs - pressStartMs;
                    if (dur < 1500UL) oled.cycleButtonPage();
                }
                pressStartMs = 0;
            }
        }
    } else if (stableDown && !longTriggered && pressStartMs > 0) {
        uint32_t held = nowMs - pressStartMs;
        if (held >= 5000UL) {
            longTriggered = true;
            oled.clearBootHoldProgress();
            triggerWifiPortal(true);
        } else if (held >= 800UL && (lastProgressMs == 0 || (nowMs - lastProgressMs >= 100UL))) {
            lastProgressMs = nowMs;
            oled.showBootHoldProgress(held, 5000UL);
        }
    }
}

static void sendCompanionHelloTo(const IPAddress& ip, uint16_t port) {
    bool isAp = (WiFi.getMode() == WIFI_AP);
    if ((!isAp && WiFi.status() != WL_CONNECTED) || !ip) return;
    String ipStr = isAp ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    String hello = String("ESPYT_COMPANION:") + ipStr + ":" + String(COMPANION_HTTP_PORT);
    discUdp.beginPacket(ip, port);
    discUdp.print(hello);
    discUdp.endPacket();
}

static void probePcServer(uint32_t nowMs) {
    if (WiFi.status() != WL_CONNECTED || hskEngine.isStreamingTts() || airplay.isActive()) return;
    bool online = oled.isPcOnline();
    bool hasTele = oled.hasLiveTelemetry(nowMs);
    uint32_t interval = online ? (hasTele ? 30000UL : 10000UL) : 5000UL;
    if (lastPcProbeMs != 0 && (nowMs - lastPcProbeMs < interval)) return;
    lastPcProbeMs = nowMs;

    IPAddress localIp = WiFi.localIP();
    IPAddress mask = WiFi.subnetMask();
    IPAddress subBcast(
        (localIp[0] & mask[0]) | (~mask[0]),
        (localIp[1] & mask[1]) | (~mask[1]),
        (localIp[2] & mask[2]) | (~mask[2]),
        (localIp[3] & mask[3]) | (~mask[3])
    );

    static const char kDisc[] = "ESPYT_DISCOVER";
    if (lastPcIp) {
        discUdp.beginPacket(lastPcIp, PC_DISCOVER_UDP_PORT);
        discUdp.write((const uint8_t*)kDisc, sizeof(kDisc) - 1);
        discUdp.endPacket();
        sendCompanionHelloTo(lastPcIp, PC_DISCOVER_UDP_PORT);
    }

    IPAddress bcast(255, 255, 255, 255);
    if (subBcast != bcast) {
        discUdp.beginPacket(subBcast, PC_DISCOVER_UDP_PORT);
        discUdp.write((const uint8_t*)kDisc, sizeof(kDisc) - 1);
        discUdp.endPacket();
        sendCompanionHelloTo(subBcast, PC_DISCOVER_UDP_PORT);
    }

    discUdp.beginPacket(bcast, PC_DISCOVER_UDP_PORT);
    discUdp.write((const uint8_t*)kDisc, sizeof(kDisc) - 1);
    discUdp.endPacket();
    sendCompanionHelloTo(bcast, PC_DISCOVER_UDP_PORT);
}

static void serviceDiscUdp() {
    int dLen = discUdp.parsePacket();
    while (dLen > 0) {
        if (dLen < 128) {
            char buf[128];
            int n = discUdp.read(buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                bool canReply = (WiFi.status() == WL_CONNECTED || WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA);
                if (strncmp(buf, "ESPYT_COMPANION_DISCOVER", 24) == 0 && canReply) {
                    airplay.noteSuperMiniIp(discUdp.remoteIP());
                    sendCompanionHelloTo(discUdp.remoteIP(), discUdp.remotePort());
                } else if (strncmp(buf, "ESPYT_SERVER:", 13) == 0 && WiFi.status() == WL_CONNECTED) {
                    lastPcIp = discUdp.remoteIP();
                    oled.markPcAlive(lastPcIp.toString());
                    sendCompanionHelloTo(lastPcIp, PC_DISCOVER_UDP_PORT);
                }
            }
        } else {
            discUdp.flush();
        }
        dLen = discUdp.parsePacket();
    }
}

void loop() {
    uint32_t now = millis();
    maintainWifi(now);
    handleBootButton(now);
    probePcServer(now);

    int tLen = teleUdp.parsePacket();
    while (tLen > 0) {
        if (tLen < 1024) {
            char buf[1024];
            int n = teleUdp.read(buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                oled.updateTelemetry(String(buf));
            }
        } else {
            teleUdp.flush();
        }
        tLen = teleUdp.parsePacket();
    }

    serviceDiscUdp();

    portal.handleClient();
    hskEngine.tick();
    {
        static bool s_lastTtsPaused = false;
        bool wantPause = hskEngine.isStreamingTts() || airplay.isActive();
        if (wantPause != s_lastTtsPaused) {
            s_lastTtsPaused = wantPause;
            setTtsPrefetchPaused(wantPause);
        }
    }
    if (!hskEngine.isStreamingTts()) {
        oled.tick(now);
    }
    delay(hskEngine.isStreamingTts() ? 1 : 2);
}
