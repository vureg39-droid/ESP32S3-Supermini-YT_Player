#include "lily_client.h"
#include "av_player.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>
#include <string.h>

bool LilyClient::begin(AVPlayer* player) {
    _player = player;
    Preferences prefs;
    prefs.begin("ytplayer", true);
    _savedIp = prefs.getString("lily_ip", "");
    prefs.end();

    if (!_rxBuf) {
        _rxBuf = (uint8_t*)heap_caps_malloc(RX_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!_rxBuf) _rxBuf = (uint8_t*)malloc(RX_BUF_CAP);
    }
    if (!_bmpBuf) {
        _bmpBuf = (uint8_t*)heap_caps_malloc(RX_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!_bmpBuf) _bmpBuf = (uint8_t*)malloc(RX_BUF_CAP);
    }
    return (_rxBuf != nullptr && _bmpBuf != nullptr);
}

void LilyClient::startScan() {
    _devices.clear();
    _scanning = true;
    _scanStartMs = millis();
    _lastProbeMs = 0;
    if (WiFi.status() == WL_CONNECTED && !_udpOpen) {
        _udpOpen = (_udp.begin(LILYLINK_UDP_PORT + 1) != 0);
    }
    sendDiscoveryProbes();
}

void LilyClient::stopScan() {
    _scanning = false;
    if (_udpOpen) {
        _udp.stop();
        _udpOpen = false;
    }
}

void LilyClient::sendDiscoveryProbes() {
    if (WiFi.status() != WL_CONNECTED || !_udpOpen) return;
    static const char kProbe[] = "LILYFC_DISCOVER";

    IPAddress bcast(255, 255, 255, 255);
    _udp.beginPacket(bcast, LILYLINK_UDP_PORT);
    _udp.write((const uint8_t*)kProbe, sizeof(kProbe) - 1);
    _udp.endPacket();

    // Subnet broadcast as backup
    IPAddress localIp = WiFi.localIP();
    IPAddress mask = WiFi.subnetMask();
    IPAddress subBcast(
        (localIp[0] & mask[0]) | (~mask[0]),
        (localIp[1] & mask[1]) | (~mask[1]),
        (localIp[2] & mask[2]) | (~mask[2]),
        (localIp[3] & mask[3]) | (~mask[3])
    );
    _udp.beginPacket(subBcast, LILYLINK_UDP_PORT);
    _udp.write((const uint8_t*)kProbe, sizeof(kProbe) - 1);
    _udp.endPacket();

    // Unicast directly to last known IP for near-instant discovery
    if (_savedIp.length() > 0) {
        IPAddress saved;
        if (saved.fromString(_savedIp)) {
            _udp.beginPacket(saved, LILYLINK_UDP_PORT);
            _udp.write((const uint8_t*)kProbe, sizeof(kProbe) - 1);
            _udp.endPacket();
        }
    }
    _lastProbeMs = millis();
}

void LilyClient::drainUdpReplies() {
    if (!_udpOpen) return;
    int sz = _udp.parsePacket();
    while (sz > 0) {
        char buf[320]{};
        int n = _udp.read(buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            JsonDocument doc;
            if (!deserializeJson(doc, buf)) {
                String ip = doc["ip"] | _udp.remoteIP().toString();
                if (ip.length() > 0) {
                    LilyDeviceInfo dev;
                    dev.name = doc["name"] | "LilyGO Flashcard";
                    dev.ip = ip;
                    dev.port = doc["port"] | LILYLINK_TCP_PORT;
                    dev.bat = doc["bat"] | 100;
                    dev.usb = doc["usb"] | true;
                    dev.cards = doc["cards"] | 0;
                    dev.seenMs = millis();

                    bool updated = false;
                    for (auto& existing : _devices) {
                        if (existing.ip == dev.ip) {
                            existing = dev;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated && _devices.size() < 8) {
                        _devices.push_back(dev);
                    }
                }
            }
        }
        sz = _udp.parsePacket();
    }
}

bool LilyClient::connectTo(const String& ip, uint16_t port, bool saveAsLilyIp) {
    if (WiFi.status() != WL_CONNECTED || ip.length() == 0) return false;
    stopScan();
    if (_connected) disconnect(true);

    _tcp.stop();
    if (!_tcp.connect(ip.c_str(), port, 1200)) {
        return false;
    }
    _tcp.setNoDelay(true);
    _tcp.setTimeout(1);
    int fd = _tcp.fd();
    if (fd >= 0) {
        int ka = 1, kaIdle = 5, kaIntvl = 2, kaCnt = 3;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
    }
    _connected = true;
    _isN16R8 = !saveAsLilyIp;
    _lastWasN16R8 = _isN16R8;
    _connectedIp = ip;
    _lastIp = ip;
    _lastPort = port;
    _hdrPos = 0;
    _hasHdr = false;
    _payPos = 0;
    _bmpReady = false;
    _bmpCardId = 0;
    _state = LilyState{};
    _stateDirty = false;
    _bmpDirty = false;
    _justDisconnected = false;
    _autoTtsPending = false;
    _lastRxMs = millis();
    _lastPingSentMs = _lastRxMs;

    if (saveAsLilyIp && _savedIp != ip) {
        _savedIp = ip;
        Preferences prefs;
        prefs.begin("ytplayer", false);
        prefs.putString("lily_ip", _savedIp);
        prefs.end();
    }

    sendCmd("sync", 0);
    return true;
}

bool LilyClient::reconnectLast() {
    if (_lastIp.length() == 0 || WiFi.status() != WL_CONNECTED) return false;
    return connectTo(_lastIp, _lastPort, !_lastWasN16R8);
}

void LilyClient::disconnect(bool notifyBye) {
    if (_connected && notifyBye && _tcp.connected()) {
        sendCmd("bye", 0);
        _tcp.flush();
    }
    _tcp.stop();
    _connected = false;
    _isN16R8 = false;
    _connectedIp = "";
    _hdrPos = 0;
    _hasHdr = false;
    _payPos = 0;
    _bmpReady = false;
    _bmpDirty = false;
    _autoTtsPending = false;
    _state.valid = false;
}

void LilyClient::handleDisconnectEvent() {
    disconnect(false);
    _justDisconnected = true;
}

bool LilyClient::sendPacket(uint8_t type, const void* data, uint32_t len) {
    if (!_connected || !_tcp.connected()) return false;
    LilyPktHdr hdr{LILY_PROTO_MAGIC, type, 0, len};
    if (len > 0 && data && len <= 512) {
        uint8_t pkt[sizeof(LilyPktHdr) + 512];
        memcpy(pkt, &hdr, sizeof(hdr));
        memcpy(pkt + sizeof(hdr), data, len);
        size_t total = sizeof(hdr) + (size_t)len;
        if (_tcp.write(pkt, total) != total) {
            handleDisconnectEvent();
            return false;
        }
        return true;
    }
    if (_tcp.write((const uint8_t*)&hdr, sizeof(hdr)) != sizeof(hdr)) {
        handleDisconnectEvent();
        return false;
    }
    if (len > 0 && data) {
        if (_tcp.write((const uint8_t*)data, len) != len) {
            handleDisconnectEvent();
            return false;
        }
    }
    return true;
}

bool LilyClient::sendCmd(const char* cmd, int32_t arg) {
    if (!_connected || !cmd) return false;
    JsonDocument doc;
    doc["cmd"] = cmd;
    doc["arg"] = arg;
    String out;
    serializeJson(doc, out);
    return sendPacket(LILY_PKT_CMD, out.c_str(), out.length());
}

bool LilyClient::sendTtsCmd(const String& text) {
    if (!_connected || text.length() == 0) return false;
    JsonDocument doc;
    doc["cmd"] = "tts";
    doc["text"] = text;
    String out;
    serializeJson(doc, out);
    return sendPacket(LILY_PKT_CMD, out.c_str(), out.length());
}

void LilyClient::optimisticHomeStep(int delta) {
    bool isList = (_state.scr == "home" || _state.scr == "quiz_pick" ||
                   _state.scr == "loop_pick" || _state.scr == "reset_pick");
    if (!_state.valid || !isList || _state.cats.empty() || delta == 0) return;
    int n = (int)_state.cats.size();
    int next = (((int)_state.sel + delta) % n + n) % n;
    _state.sel = (uint8_t)next;
}

void LilyClient::optimisticToggleHint() {
    if (!_state.valid || _state.scr != "front") return;
    _state.hint = !_state.hint;
}

void LilyClient::handlePacket(uint8_t type, uint8_t flags, const uint8_t* payload, uint32_t len) {
    if (type == LILY_PKT_PING) {
        sendPacket(LILY_PKT_PONG, nullptr, 0);
        return;
    }

    if (type == LILY_PKT_TTS_PCM) {
        if (_player && payload && len > 0) {
            _player->pushTtsPCM(payload, len, (flags & 1) != 0);
        }
        return;
    }

    if (type == LILY_PKT_HANZI_BMP) {
        if (!_bmpBuf || len < 6) return;
        uint16_t cardId = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
        uint16_t w = (uint16_t)payload[2] | ((uint16_t)payload[3] << 8);
        uint16_t h = (uint16_t)payload[4] | ((uint16_t)payload[5] << 8);
        size_t stride = (w + 1U) / 2U;
        size_t need = stride * h;
        if (w > 0 && w <= 300 && h > 0 && h <= 64 && len >= (uint32_t)(6 + need) && need <= RX_BUF_CAP) {
            memcpy(_bmpBuf, payload + 6, need);
            _bmpCardId = cardId;
            _bmpW = w;
            _bmpH = h;
            _bmpReady = true;
            _bmpDirty = true;
        }
        return;
    }

    if (type == LILY_PKT_STATE) {
        JsonDocument doc;
        if (deserializeJson(doc, payload, len)) return;

        _state.valid = true;
        _state.scr = doc["scr"] | "home";
        _state.bat = doc["bat"] | 100;
        _state.usb = doc["usb"] | true;
        _state.scrOff = doc["scr_off"] | false;
        _state.cat = doc["cat"] | "Tất cả";
        _state.prog = doc["prog"] | 0;
        _state.due = doc["due"] | 0;
        _state.newLeft = doc["new"] | 0;
        _state.revToday = doc["rev"] | 0;
        _state.newToday = doc["new_today"] | 0;
        _state.mastered = doc["mastered"] | 0;
        _state.total = doc["total"] | 0;
        _state.toast = doc["toast"] | "";

        if (_state.scr == "home" || _state.scr == "quiz_pick" || _state.scr == "loop_pick" || _state.scr == "reset_pick") {
            _state.sel = doc["sel"] | 0;
            _state.cats.clear();
            JsonArray arr = doc["cats"].as<JsonArray>();
            for (JsonVariant v : arr) {
                LilyCatItem item;
                item.name = v["n"] | "";
                item.due = v["due"] | 0;
                item.tot = v["tot"] | 0;
                if (item.name.length() > 0) _state.cats.push_back(item);
            }
        } else if (_state.scr == "front" || _state.scr == "back" || _state.scr == "example" || _state.scr == "quiz") {
            _state.cardId = doc["id"] | 0;
            _state.hz = doc["hz"] | "";
            _state.py = doc["py"] | "";
            _state.hint = doc["hint"] | false;
            _state.mn = doc["mn"] | "";
            _state.exZh = doc["ex_zh"] | "";
            _state.exVi = doc["ex_vi"] | "";
            _state.goodDays = doc["good_d"] | 1;
            _state.hardDays = doc["hard_d"] | 1;
            _state.easyDays = doc["easy_d"] | 4;
            _state.autoLoop = doc["auto_loop"] | false;
            if (_state.scr == "quiz") {
                JsonArray qOpts = doc["quiz_opts"].as<JsonArray>();
                for (int oi = 0; oi < 4; ++oi) {
                    _state.quizOpts[oi] = (oi < (int)qOpts.size()) ? String(qOpts[oi].as<const char*>()) : String("");
                }
                _state.quizRes     = (int8_t)(doc["quiz_res"] | -1);
                _state.quizCorrect = (uint8_t)(doc["quiz_correct"] | 0);
                _state.quizStreak  = (uint16_t)(doc["quiz_streak"] | 0);
                _state.quizScore   = (uint16_t)(doc["quiz_score"] | 0);
            }
            if (doc["auto_tts"] | false) {
                if (_state.hz.length() > 0) {
                    _autoTtsText = _state.hz;
                    _autoTtsPending = true;
                }
            }
        }
        _stateDirty = true;
    }
}

void LilyClient::poll() {
    uint32_t now = millis();

    if (_scanning) {
        if (now - _lastProbeMs >= 700UL) {
            sendDiscoveryProbes();
        }
        drainUdpReplies();
    }

    if (!_connected) return;

    if (WiFi.status() != WL_CONNECTED || !_tcp.connected()) {
        handleDisconnectEvent();
        return;
    }

    if (now - _lastRxMs > 12000UL) {
        handleDisconnectEvent();
        return;
    }
    if ((now - _lastRxMs >= 4500UL) && (now - _lastPingSentMs >= 2500UL)) {
        _lastPingSentMs = now;
        if (!sendPacket(LILY_PKT_PING, nullptr, 0)) return;
    }

    int maxPkts = 16;
    while (_connected && _tcp.available() > 0 && maxPkts > 0) {
        if (!_hasHdr) {
            size_t need = sizeof(LilyPktHdr) - _hdrPos;
            int got = (need > 0) ? _tcp.read(_hdrBuf + _hdrPos, need) : 0;
            if (got <= 0) break;
            _hdrPos += (uint8_t)got;
            if (_hdrPos >= sizeof(LilyPktHdr)) {
                memcpy(&_hdr, _hdrBuf, sizeof(LilyPktHdr));
                _hdrPos = 0;
                if (_hdr.magic != LILY_PROTO_MAGIC || _hdr.len > RX_BUF_CAP) {
                    handleDisconnectEvent();
                    return;
                }
                _hasHdr = true;
                _payPos = 0;
                if (_hdr.len == 0) {
                    _hasHdr = false;
                    _lastRxMs = millis();
                    maxPkts--;
                    handlePacket(_hdr.type, _hdr.flags, nullptr, 0);
                }
            }
        } else {
            uint32_t need = _hdr.len - _payPos;
            int got = (need > 0 && _rxBuf) ? _tcp.read(_rxBuf + _payPos, need) : 0;
            if (got <= 0) break;
            _payPos += (uint32_t)got;
            if (_payPos >= _hdr.len) {
                _hasHdr = false;
                _lastRxMs = millis();
                maxPkts--;
                handlePacket(_hdr.type, _hdr.flags, _rxBuf, _hdr.len);
            }
        }
    }
}

bool LilyClient::consumeStateChanged() {
    if (!_stateDirty) return false;
    _stateDirty = false;
    return true;
}

bool LilyClient::consumeBmpChanged() {
    if (!_bmpDirty) return false;
    _bmpDirty = false;
    return true;
}

bool LilyClient::consumeDisconnected() {
    if (!_justDisconnected) return false;
    _justDisconnected = false;
    return true;
}

bool LilyClient::consumeAutoTts(String& outText) {
    if (!_autoTtsPending) return false;
    outText = _autoTtsText;
    _autoTtsText = "";
    _autoTtsPending = false;
    return outText.length() > 0;
}

bool LilyClient::getHanziBitmap(uint16_t cardId, const uint8_t*& outData, uint16_t& outW, uint16_t& outH) const {
    if (!_bmpReady || !_bmpBuf || _bmpCardId != cardId) return false;
    outData = _bmpBuf;
    outW = _bmpW;
    outH = _bmpH;
    return true;
}
