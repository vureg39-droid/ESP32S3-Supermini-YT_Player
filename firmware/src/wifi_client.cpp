#include "wifi_client.h"
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>
#include <errno.h>

static String urlEncodeUtf8(const String& s) {
    static const char* hex = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3);
    for (size_t i = 0; i < s.length(); ++i) {
        uint8_t c = (uint8_t)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[(c >> 4) & 0x0F];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

bool WifiStreamClient::begin(AVPlayer* player) {
    _player = player;
    _compMtx     = xSemaphoreCreateMutex();
    _discMtx     = xSemaphoreCreateMutex();
    _evtQueue    = xQueueCreate(24, sizeof(NetEvent*));
    _thumbQueue  = xQueueCreate(20, sizeof(ThumbPacket*));
    _txQueue     = xQueueCreate(24, sizeof(TxItem*));
    if (!_compMtx || !_discMtx || !_evtQueue || !_thumbQueue || !_txQueue) return false;
    _rxBuf = (uint8_t*)heap_caps_malloc(65536, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_rxBuf) _rxBuf = (uint8_t*)malloc(65536);
    _sockBuf   = (uint8_t*)malloc(16384);
    _udpPktBuf = (uint8_t*)malloc(1536);
    if (!_rxBuf || !_sockBuf || !_udpPktBuf) return false;

    for (int i = 0; i < UDP_FRAME_SLOTS; ++i) {
        _udpSlots[i].buf = (uint8_t*)heap_caps_malloc(VIDEO_MAX_FRAME_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!_udpSlots[i].buf) _udpSlots[i].buf = (uint8_t*)malloc(VIDEO_MAX_FRAME_SZ);
        if (!_udpSlots[i].buf) return false;
        _udpSlots[i].active = false;
    }

    Preferences prefs;
    prefs.begin("ytplayer", true);
    String cachedIp = prefs.getString("srv_ip", "");
    _companionIp = prefs.getString("comp_ip", "");
    if (_routerSsid.isEmpty()) {
        _routerSsid = prefs.getString("sta_ssid", "");
        _routerPass = prefs.getString("sta_pass", "");
    }
    prefs.end();

    if (_routerSsid.isEmpty() && WiFi.status() == WL_CONNECTED &&
        WiFi.SSID().length() > 0 && WiFi.SSID() != "N16R8-Direct") {
        wifi_config_t cfg{};
        if (esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0] != '\0') {
            _routerSsid = String(reinterpret_cast<const char*>(cfg.sta.ssid));
            _routerPass = String(reinterpret_cast<const char*>(cfg.sta.password));
        }
    }

    // Prefer last discovered/configured PC IP first, then fallback to default SERVER_HOST
    if (cachedIp.length() > 0) {
        _serverIp = cachedIp;
    } else if (strlen(SERVER_HOST) > 0) {
        _serverIp = SERVER_HOST;
    }

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t) {
        if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED ||
            event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            esp_wifi_set_ps(WIFI_PS_NONE);
            WiFi.setSleep(false);
            WiFi.setTxPower(WIFI_POWER_19_5dBm);
        }
    });

    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    esp_wifi_set_ps(WIFI_PS_NONE);

#if USE_STATIC_IP
    IPAddress ip(STATIC_IP_ADDR), gw(STATIC_GATEWAY), sn(STATIC_SUBNET), dns(STATIC_DNS);
    WiFi.config(ip, gw, sn, dns);
#endif

    if (WiFi.status() != WL_CONNECTED) {
        WiFi.begin(); // Use credentials saved by WiFiManager in NVS
    }
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    _rxWindowStartMs = millis();
    return true;
}

void WifiStreamClient::startTask() {
    xTaskCreatePinnedToCore(taskEntry, "Net_Rx", 8192, this, 5, &_taskHandle, 0);
}

void WifiStreamClient::taskEntry(void* arg) {
    ((WifiStreamClient*)arg)->taskLoop();
}

void WifiStreamClient::resetTcpParser() {
    _hdrPos = 0;
    _payPos = 0;
    _readingPayload = false;
}

void WifiStreamClient::ensureWifi() {
    if (WiFi.status() == WL_CONNECTED) {
        _wifiFailCount = 0;
        return;
    }

    _status = NetStatus::WIFI_CONNECTING;
    if (_tcp.connected()) _tcp.stop();
    resetTcpParser();
    clearTxQueue();

    static uint32_t lastRetryMs = 0;
    uint32_t now = millis();
    if (now - lastRetryMs >= 8000UL) {
        lastRetryMs = now;
        _wifiFailCount++;
        WiFi.persistent(false);
        if (WiFi.status() != WL_IDLE_STATUS && WiFi.status() != WL_DISCONNECTED) {
            WiFi.disconnect(false);
        }
        if (_wifiFailCount >= 4 && (_wifiFailCount % 4) == 0) {
            WiFi.begin("N16R8-Direct", "12345678");
        } else if (_routerSsid.length() > 0) {
            WiFi.begin(_routerSsid.c_str(), _routerPass.c_str());
        } else {
            WiFi.begin(); // Reconnect using WiFiManager NVS credentials
        }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
}

bool WifiStreamClient::initUdpVideoSocket() {
    if (_udpVidFd >= 0) return true;
    int fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    int reuse = 1;
    lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    int rcvBuf = 98304;
    lwip_setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(UDP_VIDEO_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lwip_bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        lwip_close(fd);
        return false;
    }

    int flags = lwip_fcntl(fd, F_GETFL, 0);
    lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    _udpVidFd = fd;
    return true;
}

bool WifiStreamClient::discoverServer() {
    // Broadcast UDP discovery to find PC Server on LAN
    _udp.begin(SERVER_UDP_PORT + 1);
    IPAddress bcast(255, 255, 255, 255);
    _udp.beginPacket(bcast, SERVER_UDP_PORT);
    _udp.print("ESPYT_DISCOVER");
    _udp.endPacket();

    IPAddress local = WiFi.localIP();
    IPAddress sub = WiFi.subnetMask();
    IPAddress dirBcast(
        local[0] | ~sub[0],
        local[1] | ~sub[1],
        local[2] | ~sub[2],
        local[3] | ~sub[3]
    );
    _udp.beginPacket(dirBcast, SERVER_UDP_PORT);
    _udp.print("ESPYT_DISCOVER");
    _udp.endPacket();

    bool foundPc = false;
    String pcIp;
    uint16_t pcPort = SERVER_TCP_PORT;

    uint32_t waitMs = (_serverIp.length() > 0) ? 260UL : 450UL;
    uint32_t waitStart = millis();
    while (millis() - waitStart < waitMs) {
        if (_needOfflineWeather || _needOfflineRadio || _needOfflineTts || _needOfflineAudio) {
            _udp.stop();
            return false;
        }
        if (_apWakeFd >= 0) {
            char wk[16]{};
            if (lwip_recv(_apWakeFd, wk, sizeof(wk) - 1, MSG_PEEK | MSG_DONTWAIT) > 0) {
                _udp.stop();
                return false;
            }
        }
        int pktLen = _udp.parsePacket();
        if (pktLen > 0) {
            char buf[64]{};
            int n = _udp.read(buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                if (strncmp(buf, "ESPYT_SERVER:", 13) == 0) {
                    foundPc = true;
                    pcIp = _udp.remoteIP().toString();
                    pcPort = (uint16_t)atoi(buf + 13);
                    break;
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    _udp.stop();

    if (foundPc) {
        _cachedTcpFailStreak = 0;
        if (_compMtx) xSemaphoreTake(_compMtx, portMAX_DELAY);
        _serverIp = pcIp;
        _serverPort = pcPort;
        if (_compMtx) xSemaphoreGive(_compMtx);
        Preferences prefs;
        prefs.begin("ytplayer", false);
        prefs.putString("srv_ip", pcIp);
        prefs.end();
        if (connectTcp()) return true;
    }

    // Fallback to cached PC Server IP if UDP broadcast was missed (skip repeated blocking after 2 fails)
    _serverProbeCount++;
    if (_cachedTcpFailStreak < 2 || (_serverProbeCount % 6U) == 0U) {
        Preferences prefs;
        prefs.begin("ytplayer", true);
        String cachedIp = prefs.getString("srv_ip", "");
        prefs.end();
        if (cachedIp.isEmpty() && strlen(SERVER_HOST) > 0) cachedIp = SERVER_HOST;
        if (cachedIp.length() > 0) {
            if (_compMtx) xSemaphoreTake(_compMtx, portMAX_DELAY);
            _serverIp = cachedIp;
            _serverPort = SERVER_TCP_PORT;
            if (_compMtx) xSemaphoreGive(_compMtx);
            if (connectTcp()) {
                _cachedTcpFailStreak = 0;
                return true;
            }
            if (_cachedTcpFailStreak < 250) _cachedTcpFailStreak++;
        }
    }
    if (_compMtx) xSemaphoreTake(_compMtx, portMAX_DELAY);
    _serverIp = "";
    if (_compMtx) xSemaphoreGive(_compMtx);
    return false;
}

bool WifiStreamClient::connectTcp() {
    if (_serverIp.isEmpty()) return false;
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setSleep(false);

    _tcp.setTimeout(1);
    if (!_tcp.connect(_serverIp.c_str(), _serverPort, 450)) {
        return false;
    }
    _tcp.setNoDelay(true);
    int fd = _tcp.fd();
    if (fd >= 0) {
        int rcvBuf = 131072;
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf));
        // Enable TCP Keepalive so silent server crashes or Wi-Fi drops recover in ~17s
        int ka = 1, kaIdle = 8, kaIntvl = 3, kaCnt = 3;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
    }
    resetTcpParser();

    initUdpVideoSocket();
    for (int s = 0; s < UDP_FRAME_SLOTS; ++s) {
        _udpSlots[s].active = false;
    }

    _serverDiscIntervalMs = 4000UL;
    _status = NetStatus::CONNECTED;
    Serial.printf("[NET] Connected to %s:%u (UDP video :%u)\n",
                  _serverIp.c_str(), _serverPort, UDP_VIDEO_PORT);

    JsonDocument doc;
    doc["device"] = "ESP32-S3 SuperMini";
    doc["fw"] = "1.0.8";
    doc["psram"] = ESP.getPsramSize();
    doc["udp_video_port"] = UDP_VIDEO_PORT;
    String out;
    serializeJson(doc, out);
    writePacketDirect(PKT_HELLO, out.c_str(), out.length());
    return true;
}

bool WifiStreamClient::feedTcpBytes(const uint8_t* data, uint32_t len) {
    uint32_t pos = 0;
    while (pos < len) {
        if (!_readingPayload) {
            uint32_t need = sizeof(PacketHeader) - _hdrPos;
            uint32_t take = (len - pos < need) ? (len - pos) : need;
            memcpy(_hdrBuf + _hdrPos, data + pos, take);
            _hdrPos += (uint8_t)take;
            pos += take;

            if (_hdrPos == sizeof(PacketHeader)) {
                memcpy(&_curHdr, _hdrBuf, sizeof(PacketHeader));
                _hdrPos = 0;
                if (_curHdr.magic != PROTO_MAGIC || _curHdr.length > 65536) {
                    Serial.printf("[NET] Bad header magic=0x%04X len=%u\n",
                                  _curHdr.magic, _curHdr.length);
                    return false;
                }
                if (_curHdr.length == 0) {
                    handlePacket(_curHdr, nullptr);
                } else {
                    _payPos = 0;
                    _readingPayload = true;
                }
            }
        } else {
            uint32_t need = _curHdr.length - _payPos;
            uint32_t take = (len - pos < need) ? (len - pos) : need;
            memcpy(_rxBuf + _payPos, data + pos, take);
            _payPos += take;
            pos += take;

            if (_payPos == _curHdr.length) {
                _readingPayload = false;
                _payPos = 0;
                handlePacket(_curHdr, _rxBuf);
            }
        }
    }
    return true;
}

int WifiStreamClient::drainUdpVideo() {
    if (_udpVidFd < 0) return 0;
    int drained = 0;

    for (int i = 0; i < 32; ++i) {
        int n = lwip_recv(_udpVidFd, _udpPktBuf, 1536, MSG_DONTWAIT);
        if (n <= 0) break;
        drained++;
        _rxBytesAccum += (uint32_t)n;

        if (n <= (int)sizeof(UdpVideoHeader)) continue;
        UdpVideoHeader vh{};
        memcpy(&vh, _udpPktBuf, sizeof(vh));
        if (vh.magic != UDP_VIDEO_MAGIC || vh.total_len == 0 || vh.total_len > VIDEO_MAX_FRAME_SZ) {
            continue;
        }
        uint16_t chunkLen = (uint16_t)(n - sizeof(UdpVideoHeader));
        if ((uint32_t)vh.offset + chunkLen > vh.total_len) continue;
        if ((vh.offset % UDP_VIDEO_CHUNK_SZ) != 0) continue;

        uint8_t numChunks = (uint8_t)((vh.total_len + UDP_VIDEO_CHUNK_SZ - 1) / UDP_VIDEO_CHUNK_SZ);
        uint8_t chunkIdx  = (uint8_t)(vh.offset / UDP_VIDEO_CHUNK_SZ);
        if (numChunks == 0 || numChunks > 31 || chunkIdx >= numChunks) continue;

        UdpFrameSlot* slot = nullptr;
        UdpFrameSlot* freeSlot = nullptr;
        UdpFrameSlot* oldestSlot = &_udpSlots[0];
        uint32_t nowMs = millis();

        for (int s = 0; s < UDP_FRAME_SLOTS; ++s) {
            if (_udpSlots[s].active && (nowMs - _udpSlots[s].lastUpdateMs) > 220) {
                _udpSlots[s].active = false;
            }
            if (_udpSlots[s].active) {
                if (_udpSlots[s].frameId == vh.frame_id) {
                    slot = &_udpSlots[s];
                    break;
                }
                if (_udpSlots[s].lastUpdateMs < oldestSlot->lastUpdateMs) {
                    oldestSlot = &_udpSlots[s];
                }
            } else if (!freeSlot) {
                freeSlot = &_udpSlots[s];
            }
        }

        if (!slot) {
            slot = freeSlot ? freeSlot : oldestSlot;
            slot->active       = true;
            slot->frameId      = vh.frame_id;
            slot->ptsMs        = vh.pts_ms;
            slot->totalLen     = vh.total_len;
            slot->chunkMask    = 0;
            slot->expectedMask = (1UL << numChunks) - 1UL;
        }

        uint32_t bit = (1UL << chunkIdx);
        if ((slot->chunkMask & bit) == 0) {
            memcpy(slot->buf + vh.offset, _udpPktBuf + sizeof(UdpVideoHeader), chunkLen);
            slot->chunkMask |= bit;
        }
        slot->lastUpdateMs = nowMs;

        if (slot->chunkMask == slot->expectedMask) {
            slot->active = false;
            if (slot->totalLen >= 4 &&
                slot->buf[0] == 0xFF && slot->buf[1] == 0xD8 &&
                slot->buf[slot->totalLen - 2] == 0xFF && slot->buf[slot->totalLen - 1] == 0xD9) {
                if (_player) _player->pushVideoFrame(slot->buf, slot->totalLen, slot->ptsMs);
            }
        }
    }
    return drained;
}

bool WifiStreamClient::hasCompanion() const {
    if (!_compMtx) return _companionIp.length() > 0;
    xSemaphoreTake(_compMtx, portMAX_DELAY);
    bool has = _companionIp.length() > 0;
    xSemaphoreGive(_compMtx);
    return has;
}

String WifiStreamClient::getCompanionIp() const {
    if (!_compMtx) return _companionIp;
    xSemaphoreTake(_compMtx, portMAX_DELAY);
    String copy = _companionIp;
    xSemaphoreGive(_compMtx);
    return copy;
}

String WifiStreamClient::getServerIp() const {
    if (!_compMtx) return _serverIp;
    xSemaphoreTake(_compMtx, portMAX_DELAY);
    String copy = _serverIp;
    xSemaphoreGive(_compMtx);
    return copy;
}

void WifiStreamClient::setRouterCredentials(const String& ssid, const String& pass) {
    if (ssid.length() > 0 && ssid != "N16R8-Direct") {
        _routerSsid = ssid;
        _routerPass = pass;
    }
}

bool WifiStreamClient::writePacketDirect(uint8_t type, const void* data, uint32_t len, uint32_t ptsMs) {
    if (!_tcp.connected()) return false;
    PacketHeader hdr{PROTO_MAGIC, type, 0, ptsMs, len};
    if (len > 0 && data && len <= 512) {
        uint8_t pkt[sizeof(PacketHeader) + 512];
        memcpy(pkt, &hdr, sizeof(hdr));
        memcpy(pkt + sizeof(hdr), data, len);
        size_t tot = sizeof(hdr) + (size_t)len;
        bool ok = (_tcp.write(pkt, tot) == tot);
        if (!ok) _tcp.stop();
        return ok;
    }
    size_t w1 = _tcp.write((const uint8_t*)&hdr, sizeof(hdr));
    size_t w2 = (len > 0 && data) ? _tcp.write((const uint8_t*)data, len) : 0;
    bool ok = (w1 == sizeof(hdr)) && (w2 == len);
    if (!ok) {
        _tcp.stop(); // Prevent binary TCP framing desync on partial write
    }
    return ok;
}

void WifiStreamClient::flushTxQueue() {
    if (!_txQueue) return;
    TxItem* item = nullptr;
    while (xQueueReceive(_txQueue, &item, 0) == pdTRUE && item) {
        writePacketDirect(item->type, item->data, item->len, item->ptsMs);
        if (item->data) free(item->data);
        delete item;
    }
}

void WifiStreamClient::clearTxQueue() {
    if (!_txQueue) return;
    TxItem* item = nullptr;
    while (xQueueReceive(_txQueue, &item, 0) == pdTRUE && item) {
        if (item->data) free(item->data);
        delete item;
    }
}

bool WifiStreamClient::ensureCompanionIp() {
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == "N16R8-Direct") {
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        _companionIp = "192.168.4.1";
        _compFailCount = 0;
        xSemaphoreGive(_compMtx);
        return true;
    }
    if (hasCompanion()) return true;
    return discoverCompanion();
}

bool WifiStreamClient::rediscoverCompanion() {
    xSemaphoreTake(_compMtx, portMAX_DELAY);
    _companionIp = "";
    _compFailCount = 0;
    xSemaphoreGive(_compMtx);
    return discoverCompanion();
}

bool WifiStreamClient::discoverCompanion() {
    if (WiFi.status() != WL_CONNECTED) return false;
    if (WiFi.SSID() == "N16R8-Direct") {
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        _companionIp = "192.168.4.1";
        _compFailCount = 0;
        xSemaphoreGive(_compMtx);
        return true;
    }
    if (_discMtx && xSemaphoreTake(_discMtx, pdMS_TO_TICKS(2000)) != pdTRUE) {
        return hasCompanion();
    }
    WiFiUDP probe;
    if (!probe.begin(8893) && !probe.begin(8894)) {
        if (_discMtx) xSemaphoreGive(_discMtx);
        return false;
    }

    IPAddress bcast(255, 255, 255, 255);
    IPAddress local = WiFi.localIP();
    IPAddress sub = WiFi.subnetMask();
    IPAddress dirBcast(local[0] | ~sub[0], local[1] | ~sub[1], local[2] | ~sub[2], local[3] | ~sub[3]);

    bool found = false;
    String foundIp;
    uint32_t t0 = millis();
    uint32_t lastSend = 0;
    while (millis() - t0 < 350UL) {
        uint32_t now = millis();
        if (lastSend == 0 || (now - lastSend >= 160UL)) {
            lastSend = now;
            probe.beginPacket(dirBcast, 8896);
            probe.print("ESPYT_COMPANION_DISCOVER");
            probe.endPacket();

            probe.beginPacket(bcast, 8896);
            probe.print("ESPYT_COMPANION_DISCOVER");
            probe.endPacket();
        }
        int plen = probe.parsePacket();
        if (plen > 0) {
            char buf[64]{};
            int n = probe.read(buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = '\0';
                if (strncmp(buf, "ESPYT_COMPANION:", 16) == 0) {
                    const char* rest = buf + 16;
                    const char* colon = strchr(rest, ':');
                    foundIp = colon ? String(rest).substring(0, (unsigned int)(colon - rest))
                                    : probe.remoteIP().toString();
                    if (foundIp.length() > 0) {
                        found = true;
                        break;
                    }
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    probe.stop();

    if (!found) {
        static bool s_mdnsInit = false;
        if (!s_mdnsInit) s_mdnsInit = MDNS.begin("s3mini");
        IPAddress mdnsIp = MDNS.queryHost("n16r8", 600);
        if (mdnsIp != IPAddress(0, 0, 0, 0)) {
            foundIp = mdnsIp.toString();
            found = true;
        }
    }

    if (found && foundIp.length() > 0) {
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        _companionIp = foundIp;
        _compFailCount = 0;
        xSemaphoreGive(_compMtx);

        Preferences prefs;
        prefs.begin("ytplayer", false);
        prefs.putString("comp_ip", foundIp);
        prefs.end();
        Serial.printf("[COMP] N16R8 Companion ready at %s\n", foundIp.c_str());
    }
    if (_discMtx) xSemaphoreGive(_discMtx);
    return found;
}

void WifiStreamClient::serviceOfflineCompanion() {
    String compIp = getCompanionIp();
    if (compIp.isEmpty() || WiFi.status() != WL_CONNECTED) return;

    auto noteCompResult = [&](bool ok) {
        if (ok) {
            _compFailCount = 0;
        } else if (++_compFailCount >= 2) {
            _compFailCount = 0;
            xSemaphoreTake(_compMtx, portMAX_DELAY);
            _companionIp = "";
            xSemaphoreGive(_compMtx);
            Serial.println("[COMP] Companion unreachable, clearing stale IP");
        }
    };

    if (_needOfflineWeather) {
        _needOfflineWeather = false;
        HTTPClient http;
        http.setTimeout(2500);
        bool ok = false;
        if (http.begin("http://" + compIp + "/api/weather")) {
            if (http.GET() == 200) {
                ok = true;
                String body = http.getString();
                if (body.length() > 10) pushEvent(PKT_WEATHER_DATA, (const uint8_t*)body.c_str(), body.length());
            }
            http.end();
        }
        noteCompResult(ok);
    }

    if (_needOfflineRadio) {
        _needOfflineRadio = false;
        HTTPClient http;
        http.setTimeout(2500);
        bool ok = false;
        if (http.begin("http://" + compIp + "/api/offline/tracks?fmt=radio")) {
            if (http.GET() == 200) {
                ok = true;
                String body = http.getString();
                if (body.length() > 10) pushEvent(PKT_RADIO_DATA, (const uint8_t*)body.c_str(), body.length());
            }
            http.end();
        }
        noteCompResult(ok);
    }

    if (_needOfflineTts) {
        _needOfflineTts = false;
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        String lang = _offlineTtsLang.length() ? _offlineTtsLang : String("zh-CN");
        String text = _offlineTtsText;
        xSemaphoreGive(_compMtx);
        if (text.length() > 0 && _player) {
            HTTPClient http;
            http.setTimeout(7000);
            String url = "http://" + compIp + "/api/tts?lang=" + urlEncodeUtf8(lang) +
                         "&text=" + urlEncodeUtf8(text);
            bool ok = false;
            if (http.begin(url)) {
                if (http.GET() == 200) {
                    ok = true;
                    WiFiClient* st = http.getStreamPtr();
                    int rem = http.getSize();
                    uint8_t buf[2048];
                    bool first = true;
                    uint32_t t0 = millis();
                    while (!_needOfflineTts && http.connected() && (rem > 0 || rem == -1) && (millis() - t0 < 8000)) {
                        size_t avail = st->available();
                        if (avail > 0) {
                            int n = st->readBytes(buf, min(avail, sizeof(buf)));
                            if (n > 0) {
                                int off = 0;
                                while (off < n && !_needOfflineTts) {
                                    uint32_t pushed = _player->pushTtsPCM(buf + off, (uint32_t)(n - off), first);
                                    first = false;
                                    if (pushed > 0) {
                                        off += (int)pushed;
                                    } else {
                                        vTaskDelay(pdMS_TO_TICKS(15));
                                    }
                                }
                                if (rem > 0) rem -= n;
                                t0 = millis();
                            }
                        } else {
                            if (rem == 0 || !st->connected()) break;
                            vTaskDelay(pdMS_TO_TICKS(5));
                        }
                    }
                }
                http.end();
            }
            noteCompResult(ok);
        }
    }

    if (_needOfflineAudio && _player) {
        _needOfflineAudio = false;
        _stopOfflineAudio = false;
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        String file = _offlineAudioFile;
        String title = _offlineAudioTitle;
        xSemaphoreGive(_compMtx);
        if (file.length() > 0) {
            HTTPClient http;
            http.setTimeout(4000);
            bool ok = false;
            if (http.begin("http://" + compIp + "/api/offline/stream?file=" + urlEncodeUtf8(file))) {
                if (http.GET() == 200) {
                    ok = true;
                    int rem = http.getSize();
                    StreamMeta meta{};
                    strlcpy(meta.id, file.c_str(), sizeof(meta.id));
                    strlcpy(meta.title, title.length() ? title.c_str() : "N16R8 Offline", sizeof(meta.title));
                    strlcpy(meta.channel, "N16R8 Offline", sizeof(meta.channel));
                    meta.durationSec = (rem > 0) ? (uint32_t)(rem / 44100UL) : 0;
                    meta.audioOnly = true;
                    meta.isLive = (rem <= 0);
                    _player->beginStream(meta);
                    pushEvent(PKT_STREAM_START, nullptr, 0);

                    WiFiClient* st = http.getStreamPtr();
                    uint8_t buf[2048];
                    uint32_t pushedBytes = 0;
                    uint32_t t0 = millis();
                    while (!_stopOfflineAudio && WiFi.status() == WL_CONNECTED &&
                           http.connected() && (rem > 0 || rem == -1) && (millis() - t0 < 5000)) {
                        if (_apWakeFd >= 0) {
                            char wk[20]{};
                            int wn = lwip_recv(_apWakeFd, wk, sizeof(wk) - 1, MSG_PEEK | MSG_DONTWAIT);
                            if (wn >= 14 && strncmp(wk, "ESPYT_AIRPLAY:", 14) == 0) {
                                _stopOfflineAudio = true;
                                break;
                            }
                        }
                        if (_player->getAudioBufferPct() > 75) {
                            vTaskDelay(pdMS_TO_TICKS(25));
                            t0 = millis();
                            continue;
                        }
                        size_t avail = st->available();
                        if (avail > 0) {
                            int n = st->readBytes(buf, min(avail, sizeof(buf)));
                            if (n > 0) {
                                uint32_t ptsMs = (pushedBytes / 2) * 1000UL / 22050UL;
                                _player->pushAudioPCM(buf, (uint32_t)n, ptsMs);
                                pushedBytes += (uint32_t)n;
                                if (rem > 0) rem -= n;
                                t0 = millis();
                            }
                        } else {
                            if (rem == 0 || !st->connected()) break;
                            vTaskDelay(pdMS_TO_TICKS(5));
                        }
                    }
                    if (!_stopOfflineAudio && _player->isPlaying()) {
                        vTaskDelay(pdMS_TO_TICKS(400));
                    }
                    _player->endStream();
                    pushEvent(PKT_STREAM_END, nullptr, 0);
                }
                http.end();
            }
            noteCompResult(ok);
        }
    }
}

bool WifiStreamClient::initAirPlayWakeSocket() {
    if (_apWakeFd >= 0) return true;
    int fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    int reuse = 1;
    lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(AIRPLAY_WAKE_UDP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lwip_bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        lwip_close(fd);
        return false;
    }
    int flags = lwip_fcntl(fd, F_GETFL, 0);
    lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    _apWakeFd = fd;
    return true;
}

bool WifiStreamClient::sendAirPlayBridgeCmd(uint8_t type, const void* data, uint16_t len) {
    if (!_apTcp.connected()) return false;
    struct __attribute__((packed)) {
        uint16_t magic;
        uint8_t  type;
        uint8_t  flags;
        uint16_t len;
    } hdr{0xA55A, type, 0, len};
    if (_apTcp.write((const uint8_t*)&hdr, sizeof(hdr)) != sizeof(hdr)) return false;
    if (len > 0 && data) {
        if (_apTcp.write((const uint8_t*)data, len) != len) return false;
    }
    return true;
}

void WifiStreamClient::disconnectAirPlay() {
    _apCooldownUntilMs = millis() + 2500UL;
    _apWantDisconnect = true;
}

void WifiStreamClient::sendAirPlayVolume(uint8_t vol) {
    _apPendingVol = (vol > 100) ? 100 : vol;
    _apWantVolSend = true;
}

void WifiStreamClient::closeAirPlayBridge(bool pushEndEvent) {
    if (_apTcp.connected()) {
        _apTcp.stop();
    }
    bool wasAirPlay = _apActive || (_player && _player->isAirPlay());
    _apActive = false;
    _apHdrPos = 0;
    _apNeed = 0;
    _apGot = 0;
    _apHasCarry = false;
    if (pushEndEvent && wasAirPlay && _player) {
        _player->endStream();
        pushEvent(PKT_STREAM_END, nullptr, 0);
    }
}

void WifiStreamClient::handleAirPlayMetaJson(const uint8_t* payload, uint16_t len, bool /*isStart*/) {
    if (!_player || !payload || len == 0) return;
    JsonDocument doc;
    if (deserializeJson(doc, payload, len)) return;
    const char* title = doc["title"] | "AirPlay Audio";
    const char* artist = doc["artist"] | "iPhone · Airplay-S3";
    _player->updateStreamMeta(title, artist);
    if (doc["vol"].is<int>()) {
        uint8_t vol = (uint8_t)constrain(doc["vol"].as<int>(), 0, 100);
        _player->setVolume(vol);
    }
    pushEvent(PKT_AIRPLAY_META, payload, len);
}

bool WifiStreamClient::feedAirPlayBytes(const uint8_t* data, uint32_t len) {
    uint32_t pos = 0;
    while (pos < len) {
        if (_apNeed == 0) {
            uint8_t need = (uint8_t)(6 - _apHdrPos);
            uint32_t take = (len - pos < need) ? (len - pos) : need;
            memcpy(_apHdrBuf + _apHdrPos, data + pos, take);
            _apHdrPos += (uint8_t)take;
            pos += take;

            if (_apHdrPos == 6) {
                uint16_t magic = (uint16_t)_apHdrBuf[0] | ((uint16_t)_apHdrBuf[1] << 8);
                uint8_t  type  = _apHdrBuf[2];
                uint16_t plen  = (uint16_t)_apHdrBuf[4] | ((uint16_t)_apHdrBuf[5] << 8);
                _apHdrPos = 0;
                if (magic != 0xA55A || plen > 8192U) {
                    Serial.printf("[AIRPLAY] Bad bridge magic=0x%04X len=%u\n", magic, plen);
                    return false;
                }
                _apType = type;
                _apNeed = plen;
                _apGot = 0;
                _apHasCarry = false;

                if (plen == 0) {
                    if (type == 0x05) { // AP_MSG_FLUSH
                        if (_player) _player->flushAudio();
                    } else if (type == 0x06) { // AP_MSG_STOP
                        return false;
                    } else if (type == 0x07) { // AP_MSG_PING
                        sendAirPlayBridgeCmd(0x83, nullptr, 0);
                    }
                }
            }
        } else if (_apType == 0x02) { // AP_MSG_PCM (stream directly without extra RAM)
            uint32_t rem = _apNeed - _apGot;
            uint32_t take = (len - pos < rem) ? (len - pos) : rem;
            if (_player && take > 0) {
                const uint8_t* ptr = data + pos;
                uint32_t n = take;
                if (_apHasCarry) {
                    uint8_t pair[2] = {_apPcmCarry, ptr[0]};
                    _player->pushAudioPCM(pair, 2, 0);
                    _apHasCarry = false;
                    ptr++;
                    n--;
                }
                uint32_t even = n & ~1U;
                if (even > 0) {
                    _player->pushAudioPCM(ptr, even, 0);
                }
                if (n & 1U) {
                    _apPcmCarry = ptr[even];
                    _apHasCarry = true;
                }
            }
            _apGot += (uint16_t)take;
            pos += take;
            if (_apGot == _apNeed) {
                _apNeed = 0;
                _apGot = 0;
                _apHasCarry = false;
            }
        } else {
            uint32_t rem = _apNeed - _apGot;
            uint32_t take = (len - pos < rem) ? (len - pos) : rem;
            if (_apGot < sizeof(_apMetaBuf)) {
                uint32_t space = sizeof(_apMetaBuf) - _apGot;
                uint32_t cp = (take < space) ? take : space;
                memcpy(_apMetaBuf + _apGot, data + pos, cp);
            }
            _apGot += (uint16_t)take;
            pos += take;
            if (_apGot == _apNeed) {
                uint16_t validLen = (_apNeed < sizeof(_apMetaBuf)) ? _apNeed : (uint16_t)(sizeof(_apMetaBuf) - 1);
                if (_apType == 0x01 || _apType == 0x03) {
                    handleAirPlayMetaJson(_apMetaBuf, validLen, _apType == 0x01);
                } else if (_apType == 0x04 && _apNeed >= 1) {
                    uint8_t vol = (_apMetaBuf[0] > 100) ? 100 : _apMetaBuf[0];
                    if (_player) _player->setVolume(vol);
                    char jb[24];
                    int jl = snprintf(jb, sizeof(jb), "{\"vol\":%u}", (unsigned)vol);
                    pushEvent(PKT_AIRPLAY_META, (const uint8_t*)jb, (uint32_t)jl);
                }
                _apNeed = 0;
                _apGot = 0;
            }
        }
    }
    return true;
}

bool WifiStreamClient::serviceAirPlay() {
    initAirPlayWakeSocket();
    uint32_t now = millis();

    if (_apWantDisconnect) {
        _apWantDisconnect = false;
        if (_apTcp.connected()) {
            sendAirPlayBridgeCmd(0x81, nullptr, 0); // AP_CMD_DISCONNECT
            _apTcp.flush();
        }
        closeAirPlayBridge(false);
        return false;
    }

    // Drain AirPlay wake beacons on UDP :8898
    if (_apWakeFd >= 0) {
        for (int i = 0; i < 4; ++i) {
            char buf[96]{};
            int n = lwip_recv(_apWakeFd, buf, sizeof(buf) - 1, MSG_DONTWAIT);
            if (n <= 0) break;
            buf[n] = '\0';
            if (!_apActive && (int32_t)(now - _apCooldownUntilMs) >= 0 &&
                strncmp(buf, "ESPYT_AIRPLAY:", 14) == 0) {
                char* colon = strchr(buf + 14, ':');
                if (colon) {
                    *colon = '\0';
                    const char* ipStr = buf + 14;
                    uint16_t port = (uint16_t)atoi(colon + 1);
                    if (port == 0) port = AIRPLAY_BRIDGE_TCP_PORT;

                    if (_tcp.connected() && _player && _player->isPlaying() && !_player->isAirPlay()) {
                        writePacketDirect(PKT_STOP_REQ, nullptr, 0);
                        _player->endStream();
                    }
                    _stopOfflineAudio = true;
                    _needOfflineAudio = false;

                    _apTcp.setTimeout(1);
                    if (_apTcp.connect(ipStr, port, 400)) {
                        _apTcp.setNoDelay(true);
                        int fd = _apTcp.fd();
                        if (fd >= 0) {
                            int rcvBuf = 32768;
                            int ka = 1, kaIdle = 6, kaIntvl = 2, kaCnt = 3;
                            setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf));
                            setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
                            setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
                            setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
                            setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
                        }
                        _apActive = true;
                        _apLastRxMs = millis();
                        _apLastStatMs = _apLastRxMs;
                        _apHdrPos = 0;
                        _apNeed = 0;
                        _apGot = 0;
                        _apHasCarry = false;
                        Serial.printf("[AIRPLAY] Auto-connected to %s:%u\n", ipStr, port);

                        StreamMeta meta{};
                        strlcpy(meta.id, "airplay", sizeof(meta.id));
                        strlcpy(meta.title, "AirPlay Audio", sizeof(meta.title));
                        strlcpy(meta.channel, "iPhone · Airplay-S3", sizeof(meta.channel));
                        meta.audioOnly = true;
                        meta.isLive = true;
                        meta.isAirPlay = true;
                        if (_player) _player->beginStream(meta);
                        pushEvent(PKT_STREAM_START, nullptr, 0);
                        break;
                    }
                }
            }
        }
    }

    if (!_apActive) return false;

    if (!_apTcp.connected()) {
        Serial.println("[AIRPLAY] Bridge TCP closed");
        closeAirPlayBridge(true);
        return false;
    }

    if ((int32_t)(now - _apLastRxMs) >= 10500L) {
        Serial.println("[AIRPLAY] Bridge heartbeat timeout");
        closeAirPlayBridge(true);
        return false;
    }

    if (_apWantVolSend) {
        _apWantVolSend = false;
        uint8_t v = _apPendingVol;
        sendAirPlayBridgeCmd(0x82, &v, 1); // AP_CMD_VOL
    }

    if (_player && (int32_t)(now - _apLastStatMs) >= 500L) {
        _apLastStatMs = now;
        uint16_t ur = _player->getAirPlayUnderruns();
        uint8_t stat[4] = {
            _player->getAudioBufferPct(),
            0,
            (uint8_t)(ur & 0xFF),
            (uint8_t)(ur >> 8)
        };
        sendAirPlayBridgeCmd(0x84, stat, sizeof(stat)); // AP_CMD_STAT
    }

    int fd = _apTcp.fd();
    if (fd >= 0 && (!_player || _player->getAudioBufferPct() < 75)) {
        for (int r = 0; r < 16 && _apTcp.connected(); ++r) {
            int n = lwip_recv(fd, _sockBuf, 8192, MSG_DONTWAIT);
            if (n > 0) {
                _rxBytesAccum += (uint32_t)n;
                _apLastRxMs = millis();
                if (!feedAirPlayBytes(_sockBuf, (uint32_t)n)) {
                    closeAirPlayBridge(true);
                    return false;
                }
            } else if (n == 0) {
                closeAirPlayBridge(true);
                return false;
            } else {
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    closeAirPlayBridge(true);
                    return false;
                }
                break;
            }
        }
    }
    return true;
}

void WifiStreamClient::taskLoop() {
    uint8_t busyLoops = 0;
    while (true) {
        if (WiFi.status() != WL_CONNECTED) {
            if (_apActive) closeAirPlayBridge(true);
            ensureWifi();
            continue;
        }
        _wifiFailCount = 0;

        bool apBusy = serviceAirPlay();

        if (!_tcp.connected()) {
            _status = NetStatus::SERVER_DISCOVERING;
            resetTcpParser();
            if (_player && _player->isPlaying() && !_player->isAirPlay()) {
                _player->endStream();
            }
            clearTxQueue();
            if (apBusy) {
                vTaskDelay(pdMS_TO_TICKS(1));
                continue;
            }
            bool onN16Ap = (WiFi.SSID() == "N16R8-Direct");
            if (onN16Ap) {
                ensureCompanionIp();
                serviceOfflineCompanion();
                vTaskDelay(pdMS_TO_TICKS(15));
                continue;
            }
            if (!hasCompanion()) {
                uint32_t nowC = millis();
                if (_lastCompanionProbeMs == 0 || (nowC - _lastCompanionProbeMs >= 4000UL)) {
                    _lastCompanionProbeMs = nowC;
                    discoverCompanion();
                }
            }
            serviceOfflineCompanion();
            uint32_t nowS = millis();
            bool triedServer = false;
            if (_lastServerDiscMs == 0 || (nowS - _lastServerDiscMs >= _serverDiscIntervalMs)) {
                _lastServerDiscMs = nowS;
                triedServer = discoverServer();
                if (!triedServer && _serverDiscIntervalMs < 12000UL) {
                    _serverDiscIntervalMs = min<uint32_t>(12000UL, _serverDiscIntervalMs + 4000UL);
                }
            }
            if (!triedServer) {
                serviceOfflineCompanion();
                vTaskDelay(pdMS_TO_TICKS(15));
                continue;
            }
        }

        // Completely non-blocking loop: drain TX queue, UDP video, and TCP stream
        flushTxQueue();

        int udpDrained = apBusy ? 0 : drainUdpVideo();
        int tcpDrained = 0;
        int fd = _tcp.fd();
        if (fd >= 0) {
            for (int r = 0; r < 8; ++r) {
                int n = lwip_recv(fd, _sockBuf, 16384, MSG_DONTWAIT);
                if (n > 0) {
                    tcpDrained++;
                    _rxBytesAccum += (uint32_t)n;
                    if (!feedTcpBytes(_sockBuf, (uint32_t)n)) {
                        _tcp.stop();
                        break;
                    }
                } else if (n == 0) {
                    _tcp.stop();
                    break;
                } else {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) {
                        _tcp.stop();
                    }
                    break;
                }
            }
        }

        uint32_t now = millis();
        uint32_t dt = now - _rxWindowStartMs;
        if (dt >= 500) {
            _rxKbps = (_rxBytesAccum / 1024.0f) * (1000.0f / (float)dt);
            _rxBytesAccum = 0;
            _rxWindowStartMs = now;
        }

        if (udpDrained == 0 && tcpDrained == 0) {
            busyLoops = 0;
            vTaskDelay(pdMS_TO_TICKS(1));
        } else if (++busyLoops >= 16) {
            // Feed Core 0 Idle WDT during sustained 100% network bursts
            busyLoops = 0;
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
}

void WifiStreamClient::handlePacket(const PacketHeader& hdr, const uint8_t* payload) {
    switch (hdr.type) {
        case PKT_VIDEO_FRAME:
            if (_apActive) break;
            if (_player && payload) _player->pushVideoFrame(payload, hdr.length, hdr.pts_ms);
            break;

        case PKT_AUDIO_PCM:
            if (_apActive) break;
            if (_player && payload) _player->pushAudioPCM(payload, hdr.length, hdr.pts_ms);
            break;

        case PKT_TTS_PCM:
            if (_player && payload) _player->pushTtsPCM(payload, hdr.length, (hdr.flags & 1) != 0);
            break;

        case PKT_STREAM_START: {
            if (_apActive) {
                if (_apTcp.connected()) {
                    sendAirPlayBridgeCmd(0x81, nullptr, 0);
                    _apTcp.flush();
                }
                closeAirPlayBridge(false);
            }
            for (int s = 0; s < UDP_FRAME_SLOTS; ++s) {
                _udpSlots[s].active = false;
            }
            JsonDocument doc;
            if (payload && !deserializeJson(doc, payload, hdr.length)) {
                StreamMeta meta{};
                strlcpy(meta.id, doc["id"] | "", sizeof(meta.id));
                strlcpy(meta.title, doc["title"] | "YouTube Video", sizeof(meta.title));
                strlcpy(meta.channel, doc["channel"] | "", sizeof(meta.channel));
                meta.durationSec = doc["duration"] | 0;
                meta.startOffsetSec = doc["start_sec"] | 0;
                meta.streamGen = doc["gen"] | 0;
                meta.targetFps = doc["fps"] | 16;
                strlcpy(meta.scaleMode, doc["scale_mode"] | "fit", sizeof(meta.scaleMode));
                meta.audioOnly = doc["audio_only"] | false;
                meta.isLive = doc["is_live"] | false;
                meta.isFav = doc["is_fav"] | false;
                meta.portrait = doc["portrait"] | false;
                meta.isTikTok = doc["tiktok"] | false;
                meta.tkIdx = doc["tk_idx"] | 0;
                meta.tkTotal = doc["tk_total"] | 0;
                meta.slideDir = (int8_t)(doc["slide_dir"] | 0);
                if (_player) _player->beginStream(meta);
            }
            pushEvent(hdr.type, payload, hdr.length);
            break;
        }

        case PKT_STREAM_END:
            if (_apActive) break;
            if (_player) _player->endStream();
            pushEvent(hdr.type, payload, hdr.length);
            break;

        case PKT_PING:
            writePacketDirect(PKT_PONG, nullptr, 0, hdr.pts_ms);
            break;

        case PKT_CONTROL:
            if (_apActive) break;
            pushEvent(hdr.type, payload, hdr.length);
            break;

        case PKT_THUMB_DATA: {
            if (_thumbQueue && payload && hdr.length > 4) {
                uint8_t kind = payload[0];
                uint8_t idLen = payload[1];
                if (idLen > 0 && idLen < 20 && hdr.length > (uint32_t)(2 + idLen)) {
                    uint32_t jpgLen = hdr.length - 2 - idLen;
                    if (jpgLen <= 14000) {
                        uint8_t* buf = (uint8_t*)heap_caps_malloc(jpgLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                        if (!buf) buf = (uint8_t*)malloc(jpgLen);
                        if (buf) {
                            memcpy(buf, payload + 2 + idLen, jpgLen);
                            ThumbPacket* tp = new ThumbPacket();
                            tp->kind = kind;
                            memcpy(tp->id, payload + 2, idLen);
                            tp->id[idLen] = '\0';
                            tp->jpeg = buf;
                            tp->len = jpgLen;
                            if (xQueueSend(_thumbQueue, &tp, 0) != pdTRUE) {
                                free(buf);
                                delete tp;
                            }
                        }
                    }
                }
            }
            break;
        }

        default:
            pushEvent(hdr.type, payload, hdr.length);
            break;
    }
}

void WifiStreamClient::pushEvent(uint8_t type, const uint8_t* payload, uint32_t len) {
    if (!_evtQueue) return;
    NetEvent* evt = new NetEvent();
    evt->type = type;
    if (payload && len > 0) {
        evt->json.reserve(len + 1);
        evt->json.concat((const char*)payload, len);
    }
    if (xQueueSend(_evtQueue, &evt, 0) != pdTRUE) {
        NetEvent* stale = nullptr;
        if (xQueueReceive(_evtQueue, &stale, 0) == pdTRUE && stale) {
            delete stale;
        }
        if (xQueueSend(_evtQueue, &evt, 0) != pdTRUE) {
            delete evt;
        }
    }
}

bool WifiStreamClient::popEvent(NetEvent& outEvt) {
    NetEvent* ptr = nullptr;
    if (xQueueReceive(_evtQueue, &ptr, 0) == pdTRUE && ptr) {
        outEvt = *ptr;
        delete ptr;
        return true;
    }
    return false;
}

bool WifiStreamClient::popThumb(ThumbPacket& outThumb) {
    if (!_thumbQueue) return false;
    ThumbPacket* ptr = nullptr;
    if (xQueueReceive(_thumbQueue, &ptr, 0) == pdTRUE && ptr) {
        outThumb = *ptr;
        delete ptr;
        return true;
    }
    return false;
}

bool WifiStreamClient::sendPacket(uint8_t type, const void* data, uint32_t len, uint32_t ptsMs) {
    if (_status != NetStatus::CONNECTED || !_txQueue) return false;
    TxItem* item = new TxItem();
    item->type = type;
    item->ptsMs = ptsMs;
    item->len = len;
    item->data = nullptr;
    if (len > 0 && data) {
        item->data = (uint8_t*)malloc(len);
        if (!item->data) {
            delete item;
            return false;
        }
        memcpy(item->data, data, len);
    }
    if (xQueueSend(_txQueue, &item, 0) != pdTRUE) {
        if (item->data) free(item->data);
        delete item;
        return false;
    }
    return true;
}

bool WifiStreamClient::sendSearch(const String& query) {
    JsonDocument doc;
    doc["query"] = query;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_SEARCH_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendSuggest(const String& query, bool openList) {
    JsonDocument doc;
    doc["query"] = query;
    doc["open_list"] = openList;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_SUGGEST_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendPlay(const String& id, const String& url, const String& title) {
    if (!isConnected() && hasCompanion() && url.startsWith("n16r8://")) {
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        _offlineAudioFile = url.substring(8);
        _offlineAudioTitle = title;
        xSemaphoreGive(_compMtx);
        _stopOfflineAudio = false;
        _needOfflineAudio = true;
        return true;
    }
    JsonDocument doc;
    doc["id"] = id;
    doc["url"] = url;
    doc["title"] = title;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_PLAY_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendRequestHistory() {
    return sendPacket(PKT_HISTORY_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestRecommend() {
    return sendPacket(PKT_RECOMMEND_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestWeather() {
    if (!isConnected() && hasCompanion()) {
        _needOfflineWeather = true;
        return true;
    }
    return sendPacket(PKT_WEATHER_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestFavorites() {
    return sendPacket(PKT_FAVORITES_REQ, nullptr, 0);
}

bool WifiStreamClient::sendToggleFavorite(const String& id, const String& title, const String& channel, const String& durationStr, const String& url) {
    JsonDocument doc;
    doc["id"] = id;
    doc["title"] = title;
    doc["channel"] = channel;
    doc["duration_str"] = durationStr;
    doc["url"] = url;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_FAV_TOGGLE, out.c_str(), out.length());
}

bool WifiStreamClient::sendRequestRadio() {
    if (!isConnected() && hasCompanion()) {
        _needOfflineRadio = true;
        return true;
    }
    return sendPacket(PKT_RADIO_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestPcStats() {
    return sendPacket(PKT_PC_STATS_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestPcApps() {
    return sendPacket(PKT_PC_APPS_REQ, nullptr, 0);
}

bool WifiStreamClient::sendRequestPcQuick() {
    return sendPacket(PKT_PC_QUICK_REQ, nullptr, 0);
}

bool WifiStreamClient::sendPcAppExec(const String& id, const char* action) {
    JsonDocument doc;
    doc["id"] = id;
    doc["action"] = (action && action[0]) ? action : "open";
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_PC_APP_EXEC, out.c_str(), out.length());
}

bool WifiStreamClient::sendPcQuickCmd(const char* cmd) {
    JsonDocument doc;
    doc["cmd"] = cmd ? cmd : "";
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_PC_QUICK_CMD, out.c_str(), out.length());
}

bool WifiStreamClient::sendSettingUpdate(const String& jsonPatch) {
    return sendPacket(PKT_SETTING_UPDATE, jsonPatch.c_str(), jsonPatch.length());
}

bool WifiStreamClient::sendTtsRequest(const String& text, const char* lang) {
    if (text.length() == 0) return false;
    const char* l = (lang && lang[0]) ? lang : "zh-CN";
    if (!isConnected() && hasCompanion()) {
        xSemaphoreTake(_compMtx, portMAX_DELAY);
        _offlineTtsLang = l;
        _offlineTtsText = text;
        xSemaphoreGive(_compMtx);
        _needOfflineTts = true;
        return true;
    }
    JsonDocument doc;
    doc["text"] = text;
    doc["lang"] = l;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_TTS_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendTikTokAction(const char* action) {
    JsonDocument doc;
    doc["action"] = (action && action[0]) ? action : "open";
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_TIKTOK_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendStop() {
    _stopOfflineAudio = true;
    _needOfflineAudio = false;
    if (!isConnected()) return true;
    return sendPacket(PKT_STOP_REQ, nullptr, 0);
}

bool WifiStreamClient::sendVolume(uint8_t vol) {
    JsonDocument doc;
    doc["volume"] = vol;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_VOLUME_SET, out.c_str(), out.length());
}

bool WifiStreamClient::sendSeek(uint32_t targetSec) {
    JsonDocument doc;
    doc["seek_sec"] = targetSec;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_SEEK_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendTelemetry(const char* uiState) {
    if (_status != NetStatus::CONNECTED || !_player) return false;
    if (_txQueue && uxQueueMessagesWaiting(_txQueue) >= 12) return false;
    JsonDocument doc;
    doc["fps"] = roundf(_player->getActualFps() * 10.0f) / 10.0f;
    doc["rx_kbps"] = roundf(_rxKbps * 10.0f) / 10.0f;
    doc["audio_buf_pct"] = _player->getAudioBufferPct();
    doc["av_sync_ms"] = _player->getLastSyncOffsetMs();
    doc["audio_ms"] = _player->getAudioClockMs();
    doc["gen"] = _player->getStreamGen();
    doc["playing"] = _player->isPlaying();
    doc["rssi"] = getRssi();
    doc["free_psram"] = ESP.getFreePsram();
    doc["free_heap"] = ESP.getFreeHeap();
    doc["volume"] = _player->getVolume();
    doc["state"] = uiState;
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_TELEMETRY, out.c_str(), out.length());
}
