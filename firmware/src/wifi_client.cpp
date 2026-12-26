#include "wifi_client.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>
#include <errno.h>

bool WifiStreamClient::begin(AVPlayer* player) {
    _player = player;
    _evtQueue    = xQueueCreate(24, sizeof(NetEvent*));
    _thumbQueue  = xQueueCreate(20, sizeof(ThumbPacket*));
    _txQueue     = xQueueCreate(24, sizeof(TxItem*));
    if (!_evtQueue || !_thumbQueue || !_txQueue) return false;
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
    prefs.end();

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
    if (WiFi.status() == WL_CONNECTED) return;

    _status = NetStatus::WIFI_CONNECTING;
    if (_tcp.connected()) _tcp.stop();
    resetTcpParser();
    clearTxQueue();

    static uint32_t lastRetryMs = 0;
    uint32_t now = millis();
    if (now - lastRetryMs > 4000) {
        lastRetryMs = now;
        WiFi.disconnect(false);
        WiFi.begin(); // Reconnect using WiFiManager NVS credentials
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
    if (_serverIp.length() > 0) {
        if (connectTcp()) return true;
        _serverIp = "";
    }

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

    uint32_t waitStart = millis();
    while (millis() - waitStart < 450) {
        int pktLen = _udp.parsePacket();
        if (pktLen > 0) {
            char buf[64]{};
            int n = _udp.read(buf, sizeof(buf) - 1);
            buf[n] = '\0';
            if (strncmp(buf, "ESPYT_SERVER:", 13) == 0) {
                _serverIp = _udp.remoteIP().toString();
                _serverPort = (uint16_t)atoi(buf + 13);
                _udp.stop();

                Preferences prefs;
                prefs.begin("ytplayer", false);
                prefs.putString("srv_ip", _serverIp);
                prefs.end();

                return connectTcp();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    _udp.stop();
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

bool WifiStreamClient::writePacketDirect(uint8_t type, const void* data, uint32_t len, uint32_t ptsMs) {
    if (!_tcp.connected()) return false;
    PacketHeader hdr{PROTO_MAGIC, type, 0, ptsMs, len};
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

void WifiStreamClient::taskLoop() {
    uint8_t busyLoops = 0;
    while (true) {
        if (WiFi.status() != WL_CONNECTED) {
            ensureWifi();
            continue;
        }

        if (!_tcp.connected()) {
            _status = NetStatus::SERVER_DISCOVERING;
            resetTcpParser();
            if (_player && _player->isPlaying()) {
                _player->endStream();
            }
            clearTxQueue();
            if (!discoverServer()) {
                vTaskDelay(pdMS_TO_TICKS(300));
                continue;
            }
        }

        // Completely non-blocking loop: drain TX queue, UDP video, and TCP stream
        flushTxQueue();

        int udpDrained = drainUdpVideo();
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
            if (_player && payload) _player->pushVideoFrame(payload, hdr.length, hdr.pts_ms);
            break;

        case PKT_AUDIO_PCM:
            if (_player && payload) _player->pushAudioPCM(payload, hdr.length, hdr.pts_ms);
            break;

        case PKT_TTS_PCM:
            if (_player && payload) _player->pushTtsPCM(payload, hdr.length, (hdr.flags & 1) != 0);
            break;

        case PKT_STREAM_START: {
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
                if (_player) _player->beginStream(meta);
            }
            pushEvent(hdr.type, payload, hdr.length);
            break;
        }

        case PKT_STREAM_END:
            if (_player) _player->endStream();
            pushEvent(hdr.type, payload, hdr.length);
            break;

        case PKT_PING:
            writePacketDirect(PKT_PONG, nullptr, 0, hdr.pts_ms);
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
    JsonDocument doc;
    doc["text"] = text;
    doc["lang"] = (lang && lang[0]) ? lang : "zh-CN";
    String out;
    serializeJson(doc, out);
    return sendPacket(PKT_TTS_REQ, out.c_str(), out.length());
}

bool WifiStreamClient::sendStop() {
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
