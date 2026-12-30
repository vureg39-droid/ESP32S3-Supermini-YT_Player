#include "airplay_receiver.h"
#include <WiFi.h>
#include <ArduinoJson.h>
#include <mdns.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <errno.h>
#include <fcntl.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/aes.h>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>

namespace {

// Standard public AirPort Express RSA-2048 private key used by RAOP/AirPlay 1 receivers
static const char kAirportRsaPem[] =
"-----BEGIN RSA PRIVATE KEY-----\n"
"MIIEpQIBAAKCAQEA59dE8qLieItsH1WgjrcFRKj6eUWqi+bGLOX1HL3U3GhC/j0Q\n"
"g90u3sG/1CUtwC5vOYvfDmFI6oSFXi5ELabWJmT2dKHzBJKa3k9ok+8t9ucRqMd6\n"
"DZHJ2YCCLlDRKSKv6kDqnw4UwPdpOMXziC/AMj3Z/lUVX1G7WSHCAWKf1zNS1eLv\n"
"qr+boEjXuBOitnZ/bDzPHrTOZz0Dew0uowxf/+sG+NCK3eQJVxqcaJ/vEHKIVd2M\n"
"+5qL71yJQ+87X6oV3eaYvt3zWZYD6z5vYTcrtij2VZ9Zmni/UAaHqn9JdsBWLUEp\n"
"VviYnhimNVvYFZeCXg/IdTQ+x4IRdiXNv5hEewIDAQABAoIBAQDl8Axy9XfWBLmk\n"
"zkEiqoSwF0PsmVrPzH9KsnwLGH+QZlvjWd8SWYGN7u1507HvhF5N3drJoVU3O14n\n"
"DY4TFQAaLlJ9VM35AApXaLyY1ERrN7u9ALKd2LUwYhM7Km539O4yUFYikE2nIPsc\n"
"EsA5ltpxOgUGCY7b7ez5NtD6nL1ZKauw7aNXmVAvmJTcuPxWmoktF3gDJKK2wxZu\n"
"NGcJE0uFQEG4Z3BrWP7yoNuSK3dii2jmlpPHr0O/KnPQtzI3eguhe0TwUem/eYSd\n"
"yzMyVx/YpwkzwtYL3sR5k0o9rKQLtvLzfAqdBxBurcizaaA/L0HIgAmOit1GJA2s\n"
"aMxTVPNhAoGBAPfgv1oeZxgxmotiCcMXFEQEWflzhWYTsXrhUIuz5jFua39GLS99\n"
"ZEErhLdrwj8rDDViRVJ5skOp9zFvlYAHs0xh92ji1E7V/ysnKBfsMrPkk5KSKPrn\n"
"jndMoPdevWnVkgJ5jxFuNgxkOLMuG9i53B4yMvDTCRiIPMQ++N2iLDaRAoGBAO9v\n"
"//mU8eVkQaoANf0ZoMjW8CN4xwWA2cSEIHkd9AfFkftuv8oyLDCG3ZAf0vrhrrtk\n"
"rfa7ef+AUb69DNggq4mHQAYBp7L+k5DKzJrKuO0r+R0YbY9pZD1+/g9dVt91d6LQ\n"
"NepUE/yY2PP5CNoFmjedpLHMOPFdVgqDzDFxU8hLAoGBANDrr7xAJbqBjHVwIzQ4\n"
"To9pb4BNeqDndk5Qe7fT3+/H1njGaC0/rXE0Qb7q5ySgnsCb3DvAcJyRM9SJ7OKl\n"
"Gt0FMSdJD5KG0XPIpAVNwgpXXH5MDJg09KHeh0kXo+QA6viFBi21y340NonnEfdf\n"
"54PX4ZGS/Xac1UK+pLkBB+zRAoGAf0AY3H3qKS2lMEI4bzEFoHeK3G895pDaK3TF\n"
"BVmD7fV0Zhov17fegFPMwOII8MisYm9ZfT2Z0s5Ro3s5rkt+nvLAdfC/PYPKzTLa\n"
"lpGSwomSNYJcB9HNMlmhkGzc1JnLYT4iyUyx6pcZBmCd8bD0iwY/FzcgNDaUmbX9\n"
"+XDvRA0CgYEAkE7pIPlE71qvfJQgoA9em0gILAuE4Pu13aKiJnfft7hIjbK+5kyb\n"
"3TysZvoyDnb3HOKvInK7vXbKuU4ISgxB2bB3HcYzQMGsz1qJ2gG0N5hvJpzwwhbh\n"
"XqFKA4zaaSrw622wDniAK5MlIE0tIAKKP4yxNGjoD2QYjhBGuhvkWKY=\n"
"-----END RSA PRIVATE KEY-----\n";

static int espHardwareRng(void*, unsigned char* buf, size_t len) {
    esp_fill_random(buf, len);
    return 0;
}

static bool setNonBlock(int fd) {
    if (fd < 0) return false;
    int flags = lwip_fcntl(fd, F_GETFL, 0);
    return lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK) >= 0;
}

static int createTcpServerSocket(uint16_t port) {
    int fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int reuse = 1;
    lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lwip_bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 || lwip_listen(fd, 2) < 0) {
        lwip_close(fd);
        return -1;
    }
    setNonBlock(fd);
    return fd;
}

static int createUdpSocket(uint16_t port, int rcvBufBytes = 65536) {
    int fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int reuse = 1;
    lwip_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (rcvBufBytes > 0) {
        lwip_setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBufBytes, sizeof(rcvBufBytes));
    }
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lwip_bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        lwip_close(fd);
        return -1;
    }
    setNonBlock(fd);
    return fd;
}

static bool decodeBase64Flexible(const String& in, uint8_t* out, size_t maxOut, size_t* outLen) {
    String b64 = in;
    b64.trim();
    while ((b64.length() & 3U) != 0) {
        b64 += '=';
    }
    size_t written = 0;
    int ret = mbedtls_base64_decode(out, maxOut, &written,
                                    (const unsigned char*)b64.c_str(), b64.length());
    if (ret != 0) return false;
    if (outLen) *outLen = written;
    return true;
}

static String findHeaderIgnoreCase(const String& headers, const char* key) {
    size_t keyLen = strlen(key);
    int pos = 0;
    int total = (int)headers.length();
    while (pos < total) {
        int eol = headers.indexOf('\n', pos);
        if (eol < 0) eol = total;
        String line = headers.substring(pos, eol);
        line.trim();
        if (line.length() > keyLen + 1 &&
            strncasecmp(line.c_str(), key, keyLen) == 0 &&
            line[keyLen] == ':') {
            String val = line.substring(keyLen + 1);
            val.trim();
            return val;
        }
        pos = eol + 1;
    }
    return "";
}

static uint16_t readBe16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t readBe32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static bool isDmapContainerTag(const char tag[4]) {
    static const char* const kContainers[] = {
        "mlit", "mlcl", "mdcl", "adbs", "cmst", "mupd", "agal", "mlog", "caci"
    };
    for (const char* c : kContainers) {
        if (memcmp(tag, c, 4) == 0) return true;
    }
    return false;
}

} // namespace

struct AirPlayReceiver::CryptoCtx {
    mbedtls_pk_context  pk;
    mbedtls_aes_context aes;
    uint8_t             aesKey[16]{};
    uint8_t             aesIv[16]{};
    bool                rsaReady = false;
    bool                aesReady = false;
};

bool AirPlayReceiver::begin() {
    if (!_mtx) _mtx = xSemaphoreCreateMutex();
    if (!_rtpSem) _rtpSem = xSemaphoreCreateMutex();
    if (!_mtx || !_rtpSem) return false;

    _crypto = new CryptoCtx();
    if (!_crypto) return false;
    mbedtls_pk_init(&_crypto->pk);
    mbedtls_aes_init(&_crypto->aes);

    int pkRet = mbedtls_pk_parse_key(
        &_crypto->pk,
        (const unsigned char*)kAirportRsaPem,
        sizeof(kAirportRsaPem),
        nullptr, 0);
    if (pkRet != 0) {
        Serial.printf("[AIRPLAY] RSA parse failed: -0x%04X\n", -pkRet);
        return false;
    }
    mbedtls_rsa_context* rsa = mbedtls_pk_rsa(_crypto->pk);
    if (!rsa || mbedtls_rsa_check_privkey(rsa) != 0) {
        Serial.println("[AIRPLAY] RSA private key check failed");
        return false;
    }
    _crypto->rsaReady = true;
    Serial.printf("[AIRPLAY] RSA-%u key loaded OK\n", (unsigned)(mbedtls_rsa_get_len(rsa) * 8));

    if (!_alac.begin()) {
        Serial.println("[AIRPLAY] ALAC scratch alloc failed");
        return false;
    }

    _pcmRing      = (uint8_t*)heap_caps_malloc(PCM_RING_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _rtpSlots     = (RtpSlot*)heap_caps_malloc(sizeof(RtpSlot) * RTP_REORDER_SLOTS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _decStereo    = (int16_t*)heap_caps_malloc(AlacDecoder::MAX_SAMPLES * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _decMono44    = (int16_t*)heap_caps_malloc((AlacDecoder::MAX_SAMPLES + 16) * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _decMono      = (int16_t*)heap_caps_malloc((AlacDecoder::MAX_SAMPLES / 2 + 16) * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _lastGoodMono = (int16_t*)heap_caps_malloc(256 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _rtspRxBuf    = (uint8_t*)heap_caps_malloc(16384, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _probeRxBuf   = (uint8_t*)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _decBuf       = (uint8_t*)heap_caps_malloc(RTP_SLOT_MAX_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _rtpStageBuf  = (uint8_t*)heap_caps_malloc(RTP_SLOT_MAX_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _udpRxBuf     = (uint8_t*)malloc(2048);
    _txFrameBuf   = (uint8_t*)malloc(sizeof(ApBridgeHdr) + BRIDGE_PCM_CHUNK);
    _ctrlQueue    = (CtrlTxItem*)calloc(CTRL_TX_QUEUE_CAP, sizeof(CtrlTxItem));

    if (!_pcmRing || !_rtpSlots || !_decStereo || !_decMono44 || !_decMono || !_lastGoodMono || !_rtspRxBuf ||
        !_probeRxBuf || !_decBuf || !_rtpStageBuf || !_udpRxBuf || !_txFrameBuf || !_ctrlQueue) {
        Serial.println("[AIRPLAY] Buffer allocation failed");
        return false;
    }
    resetAudioBuffers();

    if (!initSockets()) {
        Serial.println("[AIRPLAY] Socket init failed");
        return false;
    }
    registerMdns();
    Serial.printf("[AIRPLAY] Ready (%s @ RTSP:%u RTP:%u Bridge:%u Wake:%u)\n",
                  AIRPLAY_DEVICE_NAME, AIRPLAY_RTSP_PORT, AIRPLAY_RTP_DATA_PORT,
                  AIRPLAY_BRIDGE_TCP_PORT, AIRPLAY_WAKE_UDP_PORT);
    return true;
}

void AirPlayReceiver::startTask() {
    if (!_rxTaskHandle) {
        xTaskCreatePinnedToCore(rxTaskEntry, "AirPlayRx", 4096, this, 10, &_rxTaskHandle, 0);
    }
    if (!_taskHandle) {
        xTaskCreatePinnedToCore(taskEntry, "AirPlayTask", 12288, this, 4, &_taskHandle, 0);
    }
}

void AirPlayReceiver::taskEntry(void* arg) {
    ((AirPlayReceiver*)arg)->taskLoop();
}

void AirPlayReceiver::rxTaskEntry(void* arg) {
    ((AirPlayReceiver*)arg)->rxTaskLoop();
}

void AirPlayReceiver::registerMdns() {
    uint8_t mac[6]{};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char instanceName[48];
    snprintf(instanceName, sizeof(instanceName), "%02X%02X%02X%02X%02X%02X@%s",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], AIRPLAY_DEVICE_NAME);

    static mdns_txt_item_t txt[] = {
        {(char*)"txtvers", (char*)"1"},
        {(char*)"ch",      (char*)"2"},
        {(char*)"cn",      (char*)"0,1"},
        {(char*)"et",      (char*)"0,1"},
        {(char*)"md",      (char*)"0,2"},
        {(char*)"pw",      (char*)"false"},
        {(char*)"sr",      (char*)"44100"},
        {(char*)"ss",      (char*)"16"},
        {(char*)"tp",      (char*)"UDP"},
        {(char*)"vn",      (char*)"65537"},
        {(char*)"vs",      (char*)"105.1"},
        {(char*)"am",      (char*)"Shairport"},
        {(char*)"da",      (char*)"true"},
        {(char*)"ek",      (char*)"1"},
        {(char*)"sf",      (char*)"0x4"},
        {(char*)"sm",      (char*)"false"},
        {(char*)"sv",      (char*)"false"}
    };

    mdns_service_remove("_raop", "_tcp");
    esp_err_t err = mdns_service_add(instanceName, "_raop", "_tcp",
                                     AIRPLAY_RTSP_PORT, txt,
                                     sizeof(txt) / sizeof(txt[0]));
    if (err == ESP_OK) {
        Serial.printf("[AIRPLAY] mDNS registered: %s._raop._tcp port %u\n",
                      instanceName, AIRPLAY_RTSP_PORT);
    } else {
        Serial.printf("[AIRPLAY] mDNS add err=%d\n", (int)err);
    }
}

void AirPlayReceiver::noteSuperMiniIp(const IPAddress& ip) {
    uint32_t ipNbo = (uint32_t)ip;
    if (ipNbo != 0 && ipNbo != 0xFFFFFFFFUL) {
        _lastS3IpNbo = ipNbo;
    }
}

void AirPlayReceiver::logEvent(const String& line) {
    if (!_mtx) return;
    xSemaphoreTake(_mtx, portMAX_DELAY);
    uint32_t seq = ++_dbgSeq;
    char ts[24];
    snprintf(ts, sizeof(ts), "#%lu %.1fs ", (unsigned long)seq, (float)millis() / 1000.0f);
    _dbgRing[_dbgHead] = String(ts) + line;
    _dbgHead = (_dbgHead + 1) % DEBUG_RING_CAP;
    xSemaphoreGive(_mtx);
}

String AirPlayReceiver::getDebugLog() const {
    if (!_mtx) return "";
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String out;
    out.reserve(1024);
    for (int i = 0; i < DEBUG_RING_CAP; ++i) {
        int idx = (_dbgHead + i) % DEBUG_RING_CAP;
        if (_dbgRing[idx].length() > 0) {
            out += _dbgRing[idx];
            out += '\n';
        }
    }
    xSemaphoreGive(_mtx);
    return out;
}

bool AirPlayReceiver::isClientConnected() const {
    return (_rtspClientFd >= 0);
}

bool AirPlayReceiver::isActive() const {
    return _streaming;
}

bool AirPlayReceiver::isBridgeLinked() const {
    return _streaming && (_bridgeClientFd >= 0);
}

String AirPlayReceiver::getTitle() const {
    if (!_mtx) return _title;
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String copy = _title;
    xSemaphoreGive(_mtx);
    return copy;
}

String AirPlayReceiver::getArtist() const {
    if (!_mtx) return _artist;
    xSemaphoreTake(_mtx, portMAX_DELAY);
    String copy = _artist;
    xSemaphoreGive(_mtx);
    return copy;
}

uint8_t AirPlayReceiver::getVolume() const {
    return _volume;
}

uint32_t AirPlayReceiver::getRxPkts() const {
    return _rxPkts;
}

uint32_t AirPlayReceiver::getDropPkts() const {
    return _dropPkts;
}

bool AirPlayReceiver::initSockets() {
    _rtspListenFd   = createTcpServerSocket(AIRPLAY_RTSP_PORT);
    _bridgeListenFd = createTcpServerSocket(AIRPLAY_BRIDGE_TCP_PORT);
    _rtpDataFd      = createUdpSocket(AIRPLAY_RTP_DATA_PORT, 65536);
    _rtpCtrlFd      = createUdpSocket(AIRPLAY_RTP_CTRL_PORT, 32768);
    _rtpTimeFd      = createUdpSocket(AIRPLAY_RTP_TIME_PORT, 8192);
    _wakeUdpFd      = lwip_socket(AF_INET, SOCK_DGRAM, 0);
    if (_wakeUdpFd >= 0) {
        int bcast = 1;
        lwip_setsockopt(_wakeUdpFd, SOL_SOCKET, SO_BROADCAST, &bcast, sizeof(bcast));
        setNonBlock(_wakeUdpFd);
    }
    return (_rtspListenFd >= 0 && _bridgeListenFd >= 0 &&
            _rtpDataFd >= 0 && _rtpCtrlFd >= 0 && _rtpTimeFd >= 0 && _wakeUdpFd >= 0);
}

void AirPlayReceiver::resetAudioBuffers() {
    if (_rtpSem) xSemaphoreTake(_rtpSem, portMAX_DELAY);
    _pcmHead = 0;
    _pcmTail = 0;
    _pcmCount = 0;
    _hasExpectedSeq = false;
    _expectedSeq = 0;
    _lastGoodLen = 0;
    memset(_dsHist, 0, sizeof(_dsHist));
    if (_rtpSlots) {
        for (int i = 0; i < RTP_REORDER_SLOTS; ++i) {
            _rtpSlots[i].valid = false;
        }
    }
    if (_rtpSem) xSemaphoreGive(_rtpSem);
}

void AirPlayReceiver::closeRtspClient() {
    if (_rtspClientFd >= 0) {
        lwip_close(_rtspClientFd);
        _rtspClientFd = -1;
    }
    _rtspRxLen = 0;
    _rtspSkipRemaining = 0;
    _rtspSkipCseq = "";
}

void AirPlayReceiver::closeProbeClient() {
    if (_probeFd >= 0) {
        lwip_close(_probeFd);
        _probeFd = -1;
    }
    _probeRxLen = 0;
}

void AirPlayReceiver::closeBridgeClient(bool sendStopFirst) {
    if (_bridgeClientFd >= 0) {
        if (sendStopFirst && _txFrameBuf && _txFrameOff == _txFrameLen) {
            ApBridgeHdr hdr{AP_BRIDGE_MAGIC, AP_MSG_STOP, 0, 0};
            lwip_send(_bridgeClientFd, &hdr, sizeof(hdr), MSG_DONTWAIT);
        }
        lwip_close(_bridgeClientFd);
        _bridgeClientFd = -1;
    }
    _brHdrPos = 0;
    _brPayNeed = 0;
    _brPayPos = 0;
    _bridgePrimed = false;
    _txFrameLen = 0;
    _txFrameOff = 0;
    _ctrlQHead = 0;
    _ctrlQTail = 0;
    _ctrlQCount = 0;
    _s3BufPct = 0;
}

void AirPlayReceiver::stopSession(bool notifyBridge, uint32_t cooldownMs) {
    _streaming = false;
    _encrypted = false;
    _crypto->aesReady = false;
    closeRtspClient();
    closeBridgeClient(notifyBridge);
    resetAudioBuffers();
    if (cooldownMs > 0) {
        _rejectUntilMs = millis() + cooldownMs;
    }
    xSemaphoreTake(_mtx, portMAX_DELAY);
    _title = "AirPlay Audio";
    _artist = "iPhone";
    xSemaphoreGive(_mtx);
}

void AirPlayReceiver::rxTaskLoop() {
    while (true) {
        fd_set rfds;
        FD_ZERO(&rfds);
        int maxFd = -1;
        if (_rtpDataFd >= 0) { FD_SET(_rtpDataFd, &rfds); if (_rtpDataFd > maxFd) maxFd = _rtpDataFd; }
        if (_rtpCtrlFd >= 0) { FD_SET(_rtpCtrlFd, &rfds); if (_rtpCtrlFd > maxFd) maxFd = _rtpCtrlFd; }
        if (_rtpTimeFd >= 0) { FD_SET(_rtpTimeFd, &rfds); if (_rtpTimeFd > maxFd) maxFd = _rtpTimeFd; }
        if (maxFd < 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        struct timeval tv{0, 15000};
        int sel = lwip_select(maxFd + 1, &rfds, nullptr, nullptr, &tv);
        if (sel > 0) {
            if (_rtpTimeFd >= 0 && FD_ISSET(_rtpTimeFd, &rfds)) {
                handleUdpTiming();
            }
            if ((_rtpCtrlFd >= 0 && FD_ISSET(_rtpCtrlFd, &rfds)) ||
                (_rtpDataFd >= 0 && FD_ISSET(_rtpDataFd, &rfds))) {
                drainUdpRtpSockets();
            }
        }
    }
}

void AirPlayReceiver::taskLoop() {
    while (true) {
        handleRtspAccept();
        if (_rtspClientFd >= 0) {
            handleRtspData();
        }
        if (_probeFd >= 0) {
            handleProbeData();
        }

        handleBridgeAccept();
        if (_bridgeClientFd >= 0) {
            handleBridgeRx();
        }

        uint32_t loopNow = millis();
        if (_probeFd >= 0 && (int32_t)(loopNow - _probeStartMs) >= 15000L) {
            closeProbeClient();
        }
        if (!_streaming && _rtspClientFd >= 0 && (int32_t)(loopNow - _lastActivityMs) >= 60000L) {
            logEvent("Idle RTSP socket cleanup");
            stopSession(true, 0);
        }

        if (_streaming) {
            drainOrderedRtp(loopNow);

            if (_bridgeClientFd >= 0) {
                flushBridgeTx(millis());
            } else {
                emitWakeBeacon(loopNow);
            }

            uint32_t idleNow = millis();
            if ((int32_t)(idleNow - _lastActivityMs) >= (int32_t)SESSION_IDLE_MS &&
                (_lastRtpRxMs == 0 || (int32_t)(idleNow - _lastRtpRxMs) >= (int32_t)SESSION_IDLE_MS)) {
                logEvent("Session timed out");
                Serial.println("[AIRPLAY] Session timed out, resetting");
                stopSession(true, 0);
            }
            bool busy = (_pcmCount >= BRIDGE_PCM_CHUNK && _bridgeClientFd >= 0) ||
                        (_txFrameOff < _txFrameLen) || (_ctrlQCount > 0);
            vTaskDelay(pdMS_TO_TICKS(busy ? 1 : 3));
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void AirPlayReceiver::handleRtspAccept() {
    if (_rtspListenFd < 0) return;
    struct sockaddr_in cliAddr{};
    socklen_t cliLen = sizeof(cliAddr);
    int fd = lwip_accept(_rtspListenFd, (struct sockaddr*)&cliAddr, &cliLen);
    if (fd < 0) return;

    int nodelay = 1, ka = 1, kaIdle = 10, kaIntvl = 3, kaCnt = 3;
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    lwip_setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
    setNonBlock(fd);

    if ((int32_t)(_rejectUntilMs - millis()) > 0) {
        // SuperMini recently pressed BACK: briefly refuse instant reconnect
        const char* busyResp =
            "RTSP/1.0 503 Service Unavailable\r\n"
            "Server: AirTunes/105.1\r\n"
            "Connection: close\r\n\r\n";
        lwip_send(fd, busyResp, strlen(busyResp), 0);
        lwip_close(fd);
        logEvent("503 rejected during BACK cooldown");
        Serial.println("[AIRPLAY] Rejected reconnect during BACK cooldown");
        return;
    }

    if (_rtspClientFd >= 0) {
        uint8_t peek = 0;
        int pk = lwip_recv(_rtspClientFd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
        if (pk == 0 || (pk < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            logEvent("Replacing dead RTSP socket");
            stopSession(true, 0);
        } else {
            // Keep active session alive while answering secondary iOS AirPlay probe
            closeProbeClient();
            _probeFd = fd;
            _probeRxLen = 0;
            _probeStartMs = millis();
            logEvent(String("Secondary probe RTSP accepted (") + IPAddress(cliAddr.sin_addr.s_addr).toString() + ")");
            return;
        }
    }

    _rtspClientFd = fd;
    _rtspRxLen = 0;
    _rtspSkipRemaining = 0;
    _rtspSkipCseq = "";
    _clientIpNbo = cliAddr.sin_addr.s_addr;
    _lastActivityMs = millis();
    _lastRtpRxMs = 0;
    logEvent(String("RTSP connected from ") + IPAddress(_clientIpNbo).toString());
    Serial.printf("[AIRPLAY] iPhone RTSP connected (%s)\n",
                  IPAddress(_clientIpNbo).toString().c_str());
}

void AirPlayReceiver::handleRtspData() {
    for (int r = 0; r < 6 && _rtspClientFd >= 0; ++r) {
        if (_rtspSkipRemaining > 0) {
            uint8_t discard[512];
            uint32_t want = (_rtspSkipRemaining < sizeof(discard)) ? _rtspSkipRemaining : sizeof(discard);
            int n = lwip_recv(_rtspClientFd, discard, want, MSG_DONTWAIT);
            if (n > 0) {
                _rtspSkipRemaining -= (uint32_t)n;
                _lastActivityMs = millis();
                if (_rtspSkipRemaining == 0) {
                    logEvent("Finished oversized RTSP body skip -> 200 OK");
                    sendRtspResponse(200, "OK", _rtspSkipCseq);
                    _rtspSkipCseq = "";
                }
                continue;
            } else if (n == 0) {
                logEvent("iPhone closed RTSP during oversized skip");
                Serial.println("[AIRPLAY] iPhone closed RTSP");
                stopSession(true, 0);
                return;
            } else {
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    logEvent(String("RTSP recv err during skip: ") + String(errno));
                    stopSession(true, 0);
                }
                return;
            }
        }

        if (_rtspRxLen >= 16380) {
            logEvent("RTSP RX overflow -> reset");
            Serial.println("[AIRPLAY] RTSP RX overflow, dropping client");
            stopSession(true, 0);
            return;
        }
        int n = lwip_recv(_rtspClientFd, _rtspRxBuf + _rtspRxLen, 16380 - _rtspRxLen, MSG_DONTWAIT);
        if (n > 0) {
            _rtspRxLen += (uint32_t)n;
            _rtspRxBuf[_rtspRxLen] = '\0';
            _lastActivityMs = millis();
            while (_rtspClientFd >= 0 && _rtspSkipRemaining == 0 && tryConsumeRtspRequest()) {}
        } else if (n == 0) {
            logEvent("iPhone closed RTSP (EOF)");
            Serial.println("[AIRPLAY] iPhone closed RTSP");
            stopSession(true, 0);
            return;
        } else {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                logEvent(String("RTSP recv err=") + String(errno));
                Serial.printf("[AIRPLAY] RTSP recv err=%d\n", errno);
                stopSession(true, 0);
            }
            return;
        }
    }
}

void AirPlayReceiver::handleProbeData() {
    if (_probeFd < 0 || !_probeRxBuf) return;
    for (int r = 0; r < 4 && _probeFd >= 0; ++r) {
        if (_probeRxLen >= 4090) {
            closeProbeClient();
            return;
        }
        int n = lwip_recv(_probeFd, _probeRxBuf + _probeRxLen, 4090 - _probeRxLen, MSG_DONTWAIT);
        if (n > 0) {
            _probeRxLen += (uint32_t)n;
            _probeRxBuf[_probeRxLen] = '\0';
            _probeStartMs = millis();
            while (_probeFd >= 0) {
                const char* buf = (const char*)_probeRxBuf;
                const char* sep = strstr(buf, "\r\n\r\n");
                size_t sepLen = 4;
                if (!sep) { sep = strstr(buf, "\n\n"); sepLen = 2; }
                if (!sep) break;

                size_t hdrBytes = (size_t)(sep - buf);
                String hdrBlock;
                hdrBlock.reserve(hdrBytes + 1);
                hdrBlock.concat(buf, hdrBytes);
                size_t bodyLen = (size_t)findHeaderIgnoreCase(hdrBlock, "Content-Length").toInt();
                if (bodyLen > 2048 || hdrBytes + sepLen + bodyLen > 4090) {
                    closeProbeClient();
                    return;
                }
                if (_probeRxLen < hdrBytes + sepLen + bodyLen) break;

                int eol = hdrBlock.indexOf('\n');
                String reqLine = (eol >= 0) ? hdrBlock.substring(0, eol) : hdrBlock;
                reqLine.trim();
                int sp = reqLine.indexOf(' ');
                String method = (sp > 0) ? reqLine.substring(0, sp) : reqLine;
                method.toUpperCase();
                String cseq = findHeaderIgnoreCase(hdrBlock, "CSeq");
                logEvent(String("Probe RTSP ") + method + " CSeq=" + cseq);

                if (method == "ANNOUNCE" || method == "SETUP") {
                    // Promote probe socket to active RTSP client cleanly
                    int promotedFd = _probeFd;
                    uint32_t movedLen = _probeRxLen;
                    _probeFd = -1;
                    _probeRxLen = 0;
                    stopSession(true, 0);
                    _rtspClientFd = promotedFd;
                    memcpy(_rtspRxBuf, _probeRxBuf, movedLen);
                    _rtspRxLen = movedLen;
                    _rtspRxBuf[_rtspRxLen] = '\0';
                    _lastActivityMs = millis();
                    while (_rtspClientFd >= 0 && _rtspSkipRemaining == 0 && tryConsumeRtspRequest()) {}
                    return;
                }

                if (method == "OPTIONS") {
                    sendRtspResponseToFd(_probeFd, 200, "OK", cseq, buildOptionsExtraHeaders(_probeFd, hdrBlock));
                } else if (method == "GET_PARAMETER") {
                    sendRtspResponseToFd(_probeFd, 200, "OK", cseq, "Content-Type: text/parameters\r\n", buildGetParamVolumeBody());
                } else if (method == "TEARDOWN") {
                    sendRtspResponseToFd(_probeFd, 200, "OK", cseq, "Connection: close\r\n");
                    closeProbeClient();
                    return;
                } else {
                    sendRtspResponseToFd(_probeFd, 200, "OK", cseq);
                }

                size_t tot = hdrBytes + sepLen + bodyLen;
                if (_probeRxLen > tot) {
                    memmove(_probeRxBuf, _probeRxBuf + tot, _probeRxLen - tot);
                    _probeRxLen -= (uint32_t)tot;
                    _probeRxBuf[_probeRxLen] = '\0';
                } else {
                    _probeRxLen = 0;
                    _probeRxBuf[0] = '\0';
                }
            }
        } else if (n == 0) {
            closeProbeClient();
            return;
        } else {
            if (errno != EAGAIN && errno != EWOULDBLOCK) closeProbeClient();
            return;
        }
    }
}

bool AirPlayReceiver::tryConsumeRtspRequest() {
    if (_rtspRxLen < 4) return false;
    const char* buf = (const char*)_rtspRxBuf;
    const char* sep = strstr(buf, "\r\n\r\n");
    size_t sepLen = 4;
    if (!sep) {
        sep = strstr(buf, "\n\n");
        sepLen = 2;
    }
    if (!sep) return false;

    size_t hdrBytes = (size_t)(sep - buf);
    String headerBlock;
    headerBlock.reserve(hdrBytes + 1);
    headerBlock.concat(buf, hdrBytes);

    String clStr = findHeaderIgnoreCase(headerBlock, "Content-Length");
    size_t bodyLen = (clStr.length() > 0) ? (size_t)clStr.toInt() : 0;

    int firstLineEnd = headerBlock.indexOf('\n');
    String reqLine = (firstLineEnd >= 0) ? headerBlock.substring(0, firstLineEnd) : headerBlock;
    reqLine.trim();
    int sp = reqLine.indexOf(' ');
    String method = (sp > 0) ? reqLine.substring(0, sp) : reqLine;
    method.toUpperCase();

    if (bodyLen > 12288) {
        // Oversized payload (e.g., iPhone album cover art image/jpeg): stream-discard cleanly without disconnecting!
        String cseq = findHeaderIgnoreCase(headerBlock, "CSeq");
        String ctype = findHeaderIgnoreCase(headerBlock, "Content-Type");
        logEvent(String("Skip large ") + method + " " + ctype + " (" + String((unsigned)bodyLen) + " B)");
        Serial.printf("[AIRPLAY] Skipping oversized %s body (%u B, %s)\n",
                      method.c_str(), (unsigned)bodyLen, ctype.c_str());

        size_t availBody = (_rtspRxLen > hdrBytes + sepLen) ? (_rtspRxLen - hdrBytes - sepLen) : 0;
        if (availBody >= bodyLen) {
            size_t totalMsgLen = hdrBytes + sepLen + bodyLen;
            if (_rtspRxLen > totalMsgLen) {
                memmove(_rtspRxBuf, _rtspRxBuf + totalMsgLen, _rtspRxLen - totalMsgLen);
                _rtspRxLen -= (uint32_t)totalMsgLen;
                _rtspRxBuf[_rtspRxLen] = '\0';
            } else {
                _rtspRxLen = 0;
                _rtspRxBuf[0] = '\0';
            }
            sendRtspResponse(200, "OK", cseq);
        } else {
            _rtspSkipRemaining = (uint32_t)(bodyLen - availBody);
            _rtspSkipCseq = cseq;
            _rtspRxLen = 0;
            _rtspRxBuf[0] = '\0';
            return false;
        }
        return (_rtspClientFd >= 0);
    }

    size_t totalMsgLen = hdrBytes + sepLen + bodyLen;
    if (_rtspRxLen < totalMsgLen) return false;

    dispatchRtsp(method, headerBlock, _rtspRxBuf + hdrBytes + sepLen, bodyLen);

    if (_rtspClientFd >= 0) {
        if (_rtspRxLen > totalMsgLen) {
            memmove(_rtspRxBuf, _rtspRxBuf + totalMsgLen, _rtspRxLen - totalMsgLen);
            _rtspRxLen -= (uint32_t)totalMsgLen;
            _rtspRxBuf[_rtspRxLen] = '\0';
        } else {
            _rtspRxLen = 0;
            _rtspRxBuf[0] = '\0';
        }
    }
    return (_rtspClientFd >= 0);
}

void AirPlayReceiver::sendRtspResponse(int statusCode, const char* statusText, const String& cseq,
                                       const String& extraHeaders, const String& body) {
    sendRtspResponseToFd(_rtspClientFd, statusCode, statusText, cseq, extraHeaders, body);
}

void AirPlayReceiver::sendRtspResponseToFd(int fd, int statusCode, const char* statusText, const String& cseq,
                                           const String& extraHeaders, const String& body) {
    if (fd < 0) return;
    String resp;
    resp.reserve(256 + extraHeaders.length() + body.length());
    resp += "RTSP/1.0 ";
    resp += String(statusCode);
    resp += ' ';
    resp += statusText;
    resp += "\r\nServer: AirTunes/105.1\r\n";
    if (cseq.length() > 0) {
        resp += "CSeq: ";
        resp += cseq;
        resp += "\r\n";
    }
    resp += extraHeaders;
    if (body.length() > 0) {
        resp += "Content-Length: ";
        resp += String(body.length());
        resp += "\r\n\r\n";
        resp += body;
    } else {
        resp += "\r\n";
    }

    const uint8_t* ptr = (const uint8_t*)resp.c_str();
    size_t rem = resp.length();
    uint32_t t0 = millis();
    while (rem > 0 && (millis() - t0 < 1500UL)) {
        int w = lwip_send(fd, ptr, rem, 0);
        if (w > 0) {
            ptr += w;
            rem -= (size_t)w;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            vTaskDelay(pdMS_TO_TICKS(1));
        } else {
            break;
        }
    }
}

String AirPlayReceiver::buildOptionsExtraHeaders(int fd, const String& headers) {
    String extra = "Public: ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER\r\n";
    String chal = findHeaderIgnoreCase(headers, "Apple-Challenge");
    if (chal.length() > 0 && _crypto->rsaReady) {
        uint8_t chalRaw[64]{};
        size_t chalLen = 0;
        if (decodeBase64Flexible(chal, chalRaw, sizeof(chalRaw) - 16, &chalLen)) {
            struct sockaddr_in localSa{};
            socklen_t saLen = sizeof(localSa);
            uint32_t localIpNbo = 0;
            if (fd >= 0 && lwip_getsockname(fd, (struct sockaddr*)&localSa, &saLen) == 0) {
                localIpNbo = localSa.sin_addr.s_addr;
            }
            if (localIpNbo == 0) {
                localIpNbo = (WiFi.getMode() == WIFI_AP) ? (uint32_t)WiFi.softAPIP() : (uint32_t)WiFi.localIP();
            }
            uint8_t mac[6]{};
            esp_read_mac(mac, ESP_MAC_WIFI_STA);

            uint8_t msg[64]{};
            size_t mpos = (chalLen <= 32) ? chalLen : 32;
            memcpy(msg, chalRaw, mpos);
            memcpy(msg + mpos, &localIpNbo, 4);
            mpos += 4;
            memcpy(msg + mpos, mac, 6);
            mpos += 6;
            if (mpos < 32) mpos = 32;

            mbedtls_rsa_context* rsa = mbedtls_pk_rsa(_crypto->pk);
            size_t rsaLen = mbedtls_rsa_get_len(rsa);
            if (rsaLen <= 512 && mpos + 11 <= rsaLen) {
                uint8_t block[512];
                uint8_t sig[512];
                size_t psLen = rsaLen - mpos - 3;
                block[0] = 0x00;
                block[1] = 0x01;
                memset(block + 2, 0xFF, psLen);
                block[2 + psLen] = 0x00;
                memcpy(block + 3 + psLen, msg, mpos);

                if (mbedtls_rsa_private(rsa, espHardwareRng, nullptr, block, sig) == 0) {
                    char b64Out[720]{};
                    size_t b64Len = 0;
                    if (mbedtls_base64_encode((unsigned char*)b64Out, sizeof(b64Out),
                                              &b64Len, sig, rsaLen) == 0) {
                        while (b64Len > 0 && b64Out[b64Len - 1] == '=') {
                            b64Out[--b64Len] = '\0';
                        }
                        extra += "Apple-Response: ";
                        extra += b64Out;
                        extra += "\r\n";
                    }
                }
            }
        }
    }
    return extra;
}

String AirPlayReceiver::buildGetParamVolumeBody() const {
    float db = (_volume == 0) ? -144.0f : (-30.0f + ((float)_volume * 30.0f / 100.0f));
    char buf[36];
    snprintf(buf, sizeof(buf), "volume: %.6f\r\n", db);
    return String(buf);
}

void AirPlayReceiver::dispatchRtsp(const String& method, const String& headers,
                                   const uint8_t* body, size_t bodyLen) {
    String cseq = findHeaderIgnoreCase(headers, "CSeq");
    String ctype = findHeaderIgnoreCase(headers, "Content-Type");
    logEvent(method + " CSeq=" + cseq + " len=" + String((unsigned)bodyLen) +
             (ctype.length() ? (String(" ") + ctype) : String("")));
    Serial.printf("[AIRPLAY] RTSP %s (CSeq=%s, len=%u)\n", method.c_str(), cseq.c_str(), (unsigned)bodyLen);

    if (method == "OPTIONS") {
        sendRtspResponse(200, "OK", cseq, buildOptionsExtraHeaders(_rtspClientFd, headers));
        return;
    }

    if (method == "ANNOUNCE") {
        _isL16 = false;
        _encrypted = false;
        _crypto->aesReady = false;
        xSemaphoreTake(_mtx, portMAX_DELAY);
        _title = "AirPlay Audio";
        _artist = "iPhone";
        xSemaphoreGive(_mtx);

        if (body && bodyLen > 0) {
            parseSdpAnnounce((const char*)body, bodyLen);
        }
        sendRtspResponse(200, "OK", cseq);
        return;
    }

    if (method == "SETUP") {
        String tr = findHeaderIgnoreCase(headers, "Transport");
        auto extractPort = [&](const char* key) -> uint16_t {
            int idx = tr.indexOf(key);
            if (idx < 0) return 0;
            return (uint16_t)atoi(tr.c_str() + idx + strlen(key));
        };
        _clientCtrlPort = extractPort("control_port=");
        _clientTimePort = extractPort("timing_port=");
        resetAudioBuffers();
        _rxPkts = 0;
        _dropPkts = 0;
        _resendReq = 0;
        _resendRx = 0;
        _s3Underruns = 0;

        char extra[192];
        snprintf(extra, sizeof(extra),
                 "Transport: RTP/AVP/UDP;unicast;mode=record;server_port=%u;control_port=%u;timing_port=%u\r\n"
                 "Session: 1\r\n"
                 "Audio-Jack-Status: connected; type=analog\r\n",
                 AIRPLAY_RTP_DATA_PORT, AIRPLAY_RTP_CTRL_PORT, AIRPLAY_RTP_TIME_PORT);
        sendRtspResponse(200, "OK", cseq, extra);
        return;
    }

    if (method == "GET_PARAMETER") {
        String extra;
        String respBody;
        bool wantVol = false;
        if (body && bodyLen > 0) {
            String reqBody;
            reqBody.reserve(bodyLen + 1);
            reqBody.concat((const char*)body, bodyLen);
            if (reqBody.indexOf("volume") >= 0) wantVol = true;
        } else {
            wantVol = true;
        }
        if (wantVol) {
            extra = "Content-Type: text/parameters\r\n";
            respBody = buildGetParamVolumeBody();
        }
        sendRtspResponse(200, "OK", cseq, extra, respBody);
        return;
    }

    if (method == "PAUSE") {
        resetAudioBuffers();
        if (_bridgeClientFd >= 0) {
            sendBridgePacket(AP_MSG_FLUSH, nullptr, 0);
        }
        sendRtspResponse(200, "OK", cseq);
        return;
    }

    if (method == "RECORD") {
        String rtpInfo = findHeaderIgnoreCase(headers, "RTP-Info");
        int seqIdx = rtpInfo.indexOf("seq=");
        if (seqIdx >= 0) {
            _expectedSeq = (uint16_t)atoi(rtpInfo.c_str() + seqIdx + 4);
            _hasExpectedSeq = true;
        } else {
            _hasExpectedSeq = false;
        }
        _streaming = true;
        _lastRtpRxMs = millis();
        _lastWakeBeaconMs = 0; // Trigger immediate wake beacon to SuperMini!
        if (_bridgeClientFd >= 0) {
            sendBridgeMeta(true);
            uint8_t v = _volume;
            sendBridgePacket(AP_MSG_VOL, &v, 1);
            _bridgePrimed = false;
            _bridgeConnectMs = millis();
        } else {
            emitWakeBeacon(millis());
        }
        sendRtspResponse(200, "OK", cseq, "Audio-Latency: 11025\r\n");
        return;
    }

    if (method == "SET_PARAMETER") {
        String ctype = findHeaderIgnoreCase(headers, "Content-Type");
        ctype.toLowerCase();
        if (ctype.indexOf("x-dmap-tagged") >= 0 && body && bodyLen > 8) {
            String newTitle, newArtist;
            parseDmapMetadata(body, bodyLen, newTitle, newArtist);
            if (newTitle.length() > 0 || newArtist.length() > 0) {
                String logTitle, logArtist;
                xSemaphoreTake(_mtx, portMAX_DELAY);
                if (newTitle.length() > 0) _title = newTitle;
                if (newArtist.length() > 0) _artist = newArtist;
                logTitle = _title;
                logArtist = _artist;
                xSemaphoreGive(_mtx);
                Serial.printf("[AIRPLAY] Meta: %s - %s\n", logTitle.c_str(), logArtist.c_str());
                if (_streaming && _bridgeClientFd >= 0) {
                    sendBridgeMeta(false);
                }
            }
        } else if (body && bodyLen > 0) {
            String param;
            param.reserve(bodyLen + 1);
            param.concat((const char*)body, bodyLen);
            int vIdx = param.indexOf("volume:");
            if (vIdx >= 0) {
                float db = strtof(param.c_str() + vIdx + 7, nullptr);
                uint8_t vol = 0;
                if (db <= -140.0f) {
                    vol = 0;
                } else {
                    float clamped = constrain(db, -30.0f, 0.0f);
                    vol = (uint8_t)roundf((clamped + 30.0f) * 100.0f / 30.0f);
                }
                _volume = vol;
                if (_streaming && _bridgeClientFd >= 0) {
                    sendBridgePacket(AP_MSG_VOL, &vol, 1);
                }
            }
        }
        sendRtspResponse(200, "OK", cseq);
        return;
    }

    if (method == "FLUSH") {
        String rtpInfo = findHeaderIgnoreCase(headers, "RTP-Info");
        resetAudioBuffers();
        int seqIdx = rtpInfo.indexOf("seq=");
        if (seqIdx >= 0) {
            _expectedSeq = (uint16_t)atoi(rtpInfo.c_str() + seqIdx + 4);
            _hasExpectedSeq = true;
        }
        _bridgePrimed = false;
        _bridgeConnectMs = millis();
        if (_bridgeClientFd >= 0) {
            sendBridgePacket(AP_MSG_FLUSH, nullptr, 0);
        }
        sendRtspResponse(200, "OK", cseq);
        return;
    }

    if (method == "TEARDOWN") {
        sendRtspResponse(200, "OK", cseq, "Connection: close\r\n");
        Serial.println("[AIRPLAY] iPhone TEARDOWN");
        stopSession(true, 0);
        return;
    }

    sendRtspResponse(200, "OK", cseq);
}

void AirPlayReceiver::parseSdpAnnounce(const char* sdp, size_t len) {
    String text;
    text.reserve(len + 1);
    text.concat(sdp, len);

    int pos = 0;
    while (pos < (int)text.length()) {
        int eol = text.indexOf('\n', pos);
        if (eol < 0) eol = (int)text.length();
        String line = text.substring(pos, eol);
        line.trim();
        pos = eol + 1;

        if (line.startsWith("a=rtpmap:")) {
            if (line.indexOf("L16/") >= 0) _isL16 = true;
            else if (line.indexOf("AppleLossless") >= 0) _isL16 = false;
        } else if (line.startsWith("a=fmtp:")) {
            _alac.configureFromFmtp(line.c_str() + 7);
        } else if (line.startsWith("a=rsaaeskey:") && _crypto->rsaReady) {
            uint8_t encKey[512]{};
            size_t encLen = 0;
            mbedtls_rsa_context* rsa = mbedtls_pk_rsa(_crypto->pk);
            size_t rsaLen = mbedtls_rsa_get_len(rsa);
            if (decodeBase64Flexible(line.substring(12), encKey, sizeof(encKey), &encLen) &&
                encLen == rsaLen) {
                mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA1);
                size_t olen = 0;
                int decRet = mbedtls_rsa_rsaes_oaep_decrypt(
                    rsa, espHardwareRng, nullptr, MBEDTLS_RSA_PRIVATE,
                    nullptr, 0, &olen, encKey, _crypto->aesKey, sizeof(_crypto->aesKey));
                if (decRet == 0 && olen == 16) {
                    mbedtls_aes_setkey_dec(&_crypto->aes, _crypto->aesKey, 128);
                    _crypto->aesReady = true;
                    _encrypted = true;
                    Serial.println("[AIRPLAY] AES-128 session key decrypted OK");
                } else {
                    Serial.printf("[AIRPLAY] RSA OAEP decrypt err=-0x%04X olen=%u\n",
                                  -decRet, (unsigned)olen);
                }
            }
        } else if (line.startsWith("a=aesiv:")) {
            uint8_t iv[32]{};
            size_t ivLen = 0;
            if (decodeBase64Flexible(line.substring(8), iv, sizeof(iv), &ivLen) && ivLen >= 16) {
                memcpy(_crypto->aesIv, iv, 16);
            }
        }
    }
}

void AirPlayReceiver::parseDmapMetadata(const uint8_t* data, size_t len,
                                        String& outTitle, String& outArtist) {
    size_t pos = 0;
    while (pos + 8 <= len) {
        char tag[5]{};
        memcpy(tag, data + pos, 4);
        uint32_t itemLen = readBe32(data + pos + 4);
        pos += 8;
        if (itemLen > len - pos) break;

        if (isDmapContainerTag(tag)) {
            parseDmapMetadata(data + pos, itemLen, outTitle, outArtist);
        } else if (memcmp(tag, "minm", 4) == 0 && itemLen > 0) {
            outTitle = "";
            size_t take = (itemLen < 120U) ? itemLen : 120U;
            outTitle.concat((const char*)(data + pos), take);
        } else if (memcmp(tag, "asar", 4) == 0 && itemLen > 0) {
            outArtist = "";
            size_t take = (itemLen < 60U) ? itemLen : 60U;
            outArtist.concat((const char*)(data + pos), take);
        }
        pos += itemLen;
    }
}

void AirPlayReceiver::handleUdpTiming() {
    if (_rtpTimeFd < 0) return;
    for (int i = 0; i < 4; ++i) {
        struct sockaddr_in from{};
        socklen_t flen = sizeof(from);
        int n = lwip_recvfrom(_rtpTimeFd, _udpRxBuf, 64, MSG_DONTWAIT,
                              (struct sockaddr*)&from, &flen);
        if (n <= 0) break;
        if (n >= 32 && (_udpRxBuf[1] & 0x7F) == 0x52) {
            uint8_t resp[32]{};
            resp[0] = 0x80;
            resp[1] = 0xD3;
            resp[2] = 0x00;
            resp[3] = 0x07;
            // Bytes 4..7 zero; echo client Transmit Timestamp (bytes 24..31) into Reference Timestamp (bytes 8..15)
            memcpy(resp + 8, _udpRxBuf + 24, 8);
            uint32_t ms = millis();
            uint32_t sec = 0x83AA7E80UL + (ms / 1000UL);
            uint32_t frac = (uint32_t)(((uint64_t)(ms % 1000UL) << 32) / 1000ULL);
            uint8_t ntp[8] = {
                (uint8_t)(sec >> 24), (uint8_t)(sec >> 16), (uint8_t)(sec >> 8), (uint8_t)sec,
                (uint8_t)(frac >> 24), (uint8_t)(frac >> 16), (uint8_t)(frac >> 8), (uint8_t)frac
            };
            memcpy(resp + 16, ntp, 8);
            memcpy(resp + 24, ntp, 8);
            lwip_sendto(_rtpTimeFd, resp, 32, 0, (struct sockaddr*)&from, flen);
        }
    }
}

void AirPlayReceiver::drainUdpRtpSockets() {
    // High-priority UDP drain: empties lwIP 6-slot mailboxes immediately into PSRAM reorder ring
    if (_rtpCtrlFd >= 0) {
        for (int i = 0; i < 16; ++i) {
            struct sockaddr_in from{};
            socklen_t flen = sizeof(from);
            int n = lwip_recvfrom(_rtpCtrlFd, _udpRxBuf, 2048, MSG_DONTWAIT,
                                  (struct sockaddr*)&from, &flen);
            if (n <= 0) break;
            if (_streaming && n >= 16 && (_udpRxBuf[1] & 0x7F) == 0x56) {
                uint32_t rxNow = millis();
                _lastRtpRxMs = rxNow;
                _lastActivityMs = rxNow;
                _resendRx++;
                storeRtpPacket(_udpRxBuf + 4, (size_t)(n - 4), rxNow);
            }
        }
    }
    if (_rtpDataFd >= 0) {
        for (int i = 0; i < 32; ++i) {
            struct sockaddr_in from{};
            socklen_t flen = sizeof(from);
            int n = lwip_recvfrom(_rtpDataFd, _udpRxBuf, 2048, MSG_DONTWAIT,
                                  (struct sockaddr*)&from, &flen);
            if (n <= 0) break;
            if (_streaming && n > 12) {
                if (from.sin_addr.s_addr != 0) _clientIpNbo = from.sin_addr.s_addr;
                uint32_t rxNow = millis();
                _lastRtpRxMs = rxNow;
                _lastActivityMs = rxNow;
                storeRtpPacket(_udpRxBuf, (size_t)n, rxNow);
            }
        }
    }
}

void AirPlayReceiver::storeRtpPacket(const uint8_t* pkt, size_t len, uint32_t nowMs) {
    if (!pkt || len <= 12 || len > RTP_SLOT_MAX_LEN || !_rtpSlots || !_rtpSem) return;
    uint8_t pt = pkt[1] & 0x7F;
    if (pt != 0x60 && pt != 96) return;

    uint16_t seq = readBe16(pkt + 2);
    _rxPkts++;

    xSemaphoreTake(_rtpSem, portMAX_DELAY);
    if (!_hasExpectedSeq) {
        _expectedSeq = seq;
        _hasExpectedSeq = true;
    }

    int16_t diff = (int16_t)(seq - _expectedSeq);
    if (diff < 0) {
        xSemaphoreGive(_rtpSem);
        return; // Late / duplicate packet already passed
    }
    if (diff >= RTP_REORDER_SLOTS) {
        // Advance window only if far ahead so newest ring tail stays intact
        _expectedSeq = (uint16_t)(seq - (RTP_REORDER_SLOTS / 2));
    }

    RtpSlot& slot = _rtpSlots[seq & (RTP_REORDER_SLOTS - 1)];
    if (!slot.valid || slot.seq != seq) {
        memcpy(slot.data, pkt, len);
        slot.seq = seq;
        slot.len = (uint16_t)len;
        slot.rxMs = nowMs;
        slot.lastResendMs = 0;
        slot.valid = true;
    }
    xSemaphoreGive(_rtpSem);
}

void AirPlayReceiver::drainOrderedRtp(uint32_t nowMs) {
    if (!_hasExpectedSeq || !_rtpSlots || !_rtpSem || !_rtpStageBuf) return;

    for (int iter = 0; iter < 24; ++iter) {
        bool havePacket = false;
        uint16_t pktLen = 0;
        bool doSkip = false;
        uint16_t resendSeq = 0;
        uint16_t resendCount = 0;

        xSemaphoreTake(_rtpSem, portMAX_DELAY);
        RtpSlot& slot = _rtpSlots[_expectedSeq & (RTP_REORDER_SLOTS - 1)];
        if (slot.valid && slot.seq == _expectedSeq) {
            pktLen = slot.len;
            memcpy(_rtpStageBuf, slot.data, pktLen);
            slot.valid = false;
            _expectedSeq++;
            havePacket = true;
        } else {
            bool newerReady = false;
            uint32_t oldestNewerRx = nowMs;
            int firstGapOff = -1;
            int validCount = 0;
            for (int off = 1; off < RTP_REORDER_SLOTS; ++off) {
                uint16_t s = (uint16_t)(_expectedSeq + off);
                const RtpSlot& ns = _rtpSlots[s & (RTP_REORDER_SLOTS - 1)];
                if (ns.valid && ns.seq == s) {
                    if (!newerReady) firstGapOff = off;
                    newerReady = true;
                    validCount++;
                    if ((int32_t)(ns.rxMs - oldestNewerRx) < 0) oldestNewerRx = ns.rxMs;
                }
            }
            if (newerReady) {
                if ((int32_t)(nowMs - oldestNewerRx) >= 360L || validCount > 96) {
                    slot.valid = false;
                    _expectedSeq++;
                    doSkip = true;
                } else if ((int32_t)(nowMs - slot.lastResendMs) >= 40L) {
                    slot.lastResendMs = nowMs;
                    resendSeq = _expectedSeq;
                    int cnt = (firstGapOff > 0 && firstGapOff <= 16) ? firstGapOff : 1;
                    resendCount = (uint16_t)cnt;
                }
            }
        }
        xSemaphoreGive(_rtpSem);

        if (havePacket) {
            decodeRtpAndPushPcm(_rtpStageBuf, pktLen);
            continue;
        }
        if (doSkip) {
            _dropPkts++;
            // Smooth Packet Loss Concealment (PLC): tapered attenuation of last good frame instead of click-causing zeroing
            int silPairs = (_lastGoodLen > 0) ? _lastGoodLen : (int)(_alac.config().frameLength / 2U);
            if (silPairs > 0 && silPairs <= 256) {
                if (_lastGoodLen == silPairs && _lastGoodMono) {
                    for (int i = 0; i < silPairs; ++i) {
                        int32_t scale = 192 - (i * 128) / silPairs; // 0.75 -> 0.25 decay
                        int32_t s = ((int32_t)_lastGoodMono[i] * scale) >> 8;
                        _lastGoodMono[i] = (int16_t)s;
                        _decMono[i] = (int16_t)s;
                    }
                } else {
                    memset(_decMono, 0, (size_t)silPairs * sizeof(int16_t));
                }
                pushPcmMono(_decMono, silPairs);
            }
            continue;
        }
        if (resendCount > 0) {
            _resendReq++;
            requestResend(resendSeq, resendCount);
        }
        break;
    }
}

void AirPlayReceiver::requestResend(uint16_t firstSeq, uint16_t count) {
    if (_rtpCtrlFd < 0 || _clientIpNbo == 0 || _clientCtrlPort == 0) return;
    uint8_t req[8] = {
        0x80, 0xD5, 0x00, 0x01,
        (uint8_t)(firstSeq >> 8), (uint8_t)(firstSeq & 0xFF),
        (uint8_t)(count >> 8),    (uint8_t)(count & 0xFF)
    };
    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(_clientCtrlPort);
    dst.sin_addr.s_addr = _clientIpNbo;
    lwip_sendto(_rtpCtrlFd, req, sizeof(req), 0, (struct sockaddr*)&dst, sizeof(dst));
}

void AirPlayReceiver::decodeRtpAndPushPcm(const uint8_t* pkt, size_t len) {
    if (len <= 12 || !_decBuf) return;
    const uint8_t* pay = pkt + 12;
    size_t payLen = len - 12;

    const uint8_t* plain = pay;
    if (_encrypted && _crypto->aesReady) {
        size_t encLen = payLen & ~15U;
        uint8_t iv[16];
        memcpy(iv, _crypto->aesIv, 16);
        if (encLen > 0) {
            mbedtls_aes_crypt_cbc(&_crypto->aes, MBEDTLS_AES_DECRYPT, encLen, iv, pay, _decBuf);
        }
        if (payLen > encLen) {
            // RAOP leaves trailing bytes (<16 B) unencrypted verbatim
            memcpy(_decBuf + encLen, pay + encLen, payLen - encLen);
        }
        plain = _decBuf;
    }

    int stereoFrames = _isL16
        ? AlacDecoder::decodeL16Stereo(plain, payLen, _decStereo, AlacDecoder::MAX_SAMPLES)
        : _alac.decodeFrame(plain, payLen, _decStereo, AlacDecoder::MAX_SAMPLES);
    if (stereoFrames <= 1) return;

    // Continuous 15-tap Hamming-windowed sinc FIR anti-aliasing downsampler (44.1 kHz Stereo -> 22.05 kHz Mono)
    if (!_decMono44 || stereoFrames > AlacDecoder::MAX_SAMPLES) return;
    memcpy(_decMono44, _dsHist, 14 * sizeof(int16_t));
    for (int k = 0; k < stereoFrames; ++k) {
        _decMono44[14 + k] = (int16_t)(((int32_t)_decStereo[k * 2] + (int32_t)_decStereo[k * 2 + 1]) >> 1);
    }
    int monoFrames = stereoFrames / 2;
    for (int i = 0; i < monoFrames; ++i) {
        const int16_t* p = &_decMono44[7 + i * 2];
        int32_t acc = (int32_t)(29)    * ((int32_t)p[-7] + (int32_t)p[7]) +
                      (int32_t)(218)   * ((int32_t)p[-6] + (int32_t)p[6]) +
                      (int32_t)(141)   * ((int32_t)p[-5] + (int32_t)p[5]) +
                      (int32_t)(-982)  * ((int32_t)p[-4] + (int32_t)p[4]) +
                      (int32_t)(-1585) * ((int32_t)p[-3] + (int32_t)p[3]) +
                      (int32_t)(2138)  * ((int32_t)p[-2] + (int32_t)p[2]) +
                      (int32_t)(9602)  * ((int32_t)p[-1] + (int32_t)p[1]) +
                      (int32_t)(13646) * (int32_t)p[0] + 16384;
        int32_t s = acc >> 15;
        if (s > 32767) s = 32767;
        else if (s < -32768) s = -32768;
        _decMono[i] = (int16_t)s;
    }
    int totalValid = 14 + monoFrames * 2;
    memcpy(_dsHist, _decMono44 + (totalValid - 14), 14 * sizeof(int16_t));
    if (_lastGoodMono && monoFrames > 0 && monoFrames <= 256) {
        memcpy(_lastGoodMono, _decMono, (size_t)monoFrames * sizeof(int16_t));
        _lastGoodLen = monoFrames;
    }
    pushPcmMono(_decMono, monoFrames);
}

void AirPlayReceiver::pushPcmMono(const int16_t* samples, int count) {
    if (!samples || count <= 0 || !_pcmRing) return;
    uint32_t bytes = (uint32_t)count * sizeof(int16_t);
    if (bytes >= PCM_RING_BYTES) {
        const uint8_t* tailPtr = (const uint8_t*)samples + (bytes - PCM_RING_BYTES);
        memcpy(_pcmRing, tailPtr, PCM_RING_BYTES);
        _pcmHead = 0;
        _pcmTail = 0;
        _pcmCount = PCM_RING_BYTES;
        return;
    }
    if (_pcmCount + bytes > PCM_RING_BYTES) {
        uint32_t drop = (_pcmCount + bytes) - PCM_RING_BYTES;
        drop &= ~1U;
        dropPcmMono(drop);
    }
    const uint8_t* src = (const uint8_t*)samples;
    uint32_t first = PCM_RING_BYTES - _pcmHead;
    if (first > bytes) first = bytes;
    memcpy(_pcmRing + _pcmHead, src, first);
    if (bytes > first) {
        memcpy(_pcmRing, src + first, bytes - first);
    }
    _pcmHead = (_pcmHead + bytes) % PCM_RING_BYTES;
    _pcmCount += bytes;
}

uint32_t AirPlayReceiver::peekPcmMono(uint8_t* dst, uint32_t maxBytes) const {
    if (!_pcmRing || !dst || _pcmCount == 0) return 0;
    uint32_t avail = (_pcmCount < maxBytes) ? _pcmCount : maxBytes;
    avail &= ~1U;
    if (avail == 0) return 0;
    uint32_t first = PCM_RING_BYTES - _pcmTail;
    if (first > avail) first = avail;
    memcpy(dst, _pcmRing + _pcmTail, first);
    if (avail > first) {
        memcpy(dst + first, _pcmRing, avail - first);
    }
    return avail;
}

void AirPlayReceiver::dropPcmMono(uint32_t bytes) {
    if (bytes >= _pcmCount) {
        _pcmHead = 0;
        _pcmTail = 0;
        _pcmCount = 0;
        return;
    }
    _pcmTail = (_pcmTail + bytes) % PCM_RING_BYTES;
    _pcmCount -= bytes;
}

void AirPlayReceiver::emitWakeBeacon(uint32_t nowMs) {
    if (_wakeUdpFd < 0) return;
    if (_lastWakeBeaconMs != 0 && (nowMs - _lastWakeBeaconMs < 250UL)) return;
    _lastWakeBeaconMs = nowMs;

    bool isAp = (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA);
    IPAddress local = isAp ? WiFi.softAPIP() : WiFi.localIP();
    if ((uint32_t)local == 0) return;

    char msg[64];
    int msgLen = snprintf(msg, sizeof(msg), "ESPYT_AIRPLAY:%s:%u",
                          local.toString().c_str(), AIRPLAY_BRIDGE_TCP_PORT);

    auto sendTo = [&](uint32_t ipNbo) {
        if (ipNbo == 0) return;
        struct sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(AIRPLAY_WAKE_UDP_PORT);
        dst.sin_addr.s_addr = ipNbo;
        lwip_sendto(_wakeUdpFd, msg, msgLen, 0, (struct sockaddr*)&dst, sizeof(dst));
    };

    if (_lastS3IpNbo != 0) sendTo(_lastS3IpNbo);

    IPAddress sub = WiFi.subnetMask();
    IPAddress dirBcast(local[0] | ~sub[0], local[1] | ~sub[1], local[2] | ~sub[2], local[3] | ~sub[3]);
    sendTo((uint32_t)dirBcast);
    sendTo(0xFFFFFFFFUL);
}

void AirPlayReceiver::handleBridgeAccept() {
    if (_bridgeListenFd < 0) return;
    struct sockaddr_in cliAddr{};
    socklen_t cliLen = sizeof(cliAddr);
    int fd = lwip_accept(_bridgeListenFd, (struct sockaddr*)&cliAddr, &cliLen);
    if (fd < 0) return;

    if (_bridgeClientFd >= 0) {
        lwip_close(_bridgeClientFd);
    }
    int nodelay = 1, ka = 1, kaIdle = 6, kaIntvl = 2, kaCnt = 3;
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    lwip_setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kaIdle, sizeof(kaIdle));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kaIntvl, sizeof(kaIntvl));
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kaCnt, sizeof(kaCnt));
    setNonBlock(fd);

    _bridgeClientFd = fd;
    _lastS3IpNbo = cliAddr.sin_addr.s_addr;
    _brHdrPos = 0;
    _brPayNeed = 0;
    _brPayPos = 0;
    _bridgePrimed = false;
    _bridgeConnectMs = millis();
    _lastBridgeTxMs = _bridgeConnectMs;
    _txFrameLen = 0;
    _txFrameOff = 0;
    _ctrlQHead = 0;
    _ctrlQTail = 0;
    _ctrlQCount = 0;
    _s3BufPct = 0;

    Serial.printf("[AIRPLAY] SuperMini Bridge linked (%s)\n",
                  IPAddress(_lastS3IpNbo).toString().c_str());

    if (_streaming) {
        sendBridgeMeta(true);
        uint8_t v = _volume;
        sendBridgePacket(AP_MSG_VOL, &v, 1);
    } else {
        closeBridgeClient(true);
    }
}

void AirPlayReceiver::handleBridgeRx() {
    if (_bridgeClientFd < 0) return;
    uint8_t buf[64];
    for (int r = 0; r < 4 && _bridgeClientFd >= 0; ++r) {
        int n = lwip_recv(_bridgeClientFd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n > 0) {
            for (int i = 0; i < n; ++i) {
                uint8_t b = buf[i];
                if (_brPayNeed == 0) {
                    _brHdrBuf[_brHdrPos++] = b;
                    if (_brHdrPos == sizeof(ApBridgeHdr)) {
                        ApBridgeHdr h{};
                        memcpy(&h, _brHdrBuf, sizeof(h));
                        _brHdrPos = 0;
                        if (h.magic != AP_BRIDGE_MAGIC || h.len > sizeof(_brPayBuf)) {
                            closeBridgeClient(false);
                            return;
                        }
                        if (h.len == 0) {
                            if (h.type == AP_CMD_DISCONNECT) {
                                Serial.println("[AIRPLAY] SuperMini BACK -> disconnecting iPhone");
                                stopSession(false, BACK_COOLDOWN_MS);
                                return;
                            }
                        } else {
                            _brPayNeed = h.len;
                            _brPayPos = 0;
                            _brHdrBuf[2] = h.type;
                        }
                    }
                } else {
                    _brPayBuf[_brPayPos++] = b;
                    if (_brPayPos == _brPayNeed) {
                        uint8_t cmdType = _brHdrBuf[2];
                        if (cmdType == AP_CMD_DISCONNECT) {
                            Serial.println("[AIRPLAY] SuperMini BACK -> disconnecting iPhone");
                            stopSession(false, BACK_COOLDOWN_MS);
                            return;
                        } else if (cmdType == AP_CMD_VOL && _brPayNeed >= 1) {
                            uint8_t v = _brPayBuf[0];
                            if (v <= 100) _volume = v;
                        } else if (cmdType == AP_CMD_STAT && _brPayNeed >= 4) {
                            _s3BufPct = _brPayBuf[0];
                            _s3Underruns = (uint16_t)_brPayBuf[2] | ((uint16_t)_brPayBuf[3] << 8);
                        }
                        _brPayNeed = 0;
                        _brPayPos = 0;
                    }
                }
            }
        } else if (n == 0) {
            Serial.println("[AIRPLAY] SuperMini Bridge closed");
            closeBridgeClient(false);
            return;
        } else {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                closeBridgeClient(false);
            }
            return;
        }
    }
}

void AirPlayReceiver::flushBridgeTx(uint32_t nowMs) {
    if (_bridgeClientFd < 0 || !_txFrameBuf) return;

    // 1. Finish any in-flight partial frame first (completely non-blocking!)
    if (_txFrameOff < _txFrameLen) {
        int w = lwip_send(_bridgeClientFd, _txFrameBuf + _txFrameOff,
                          _txFrameLen - _txFrameOff, MSG_DONTWAIT);
        if (w > 0) {
            _txFrameOff += (size_t)w;
            _lastBridgeTxMs = nowMs;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return;
        } else {
            closeBridgeClient(false);
            return;
        }
        if (_txFrameOff < _txFrameLen) return;
    }

    if (!_bridgePrimed) {
        if (_pcmCount >= 4096U || (int32_t)(nowMs - _bridgeConnectMs) >= 160L) {
            _bridgePrimed = true;
        }
    }

    // Periodic heartbeat PING when idle/paused so SuperMini keeps bridge linked cleanly
    if (_ctrlQCount == 0 && _pcmCount < BRIDGE_PCM_CHUNK &&
        (int32_t)(nowMs - _lastBridgeTxMs) >= 3000L) {
        sendBridgePacket(AP_MSG_PING, nullptr, 0);
        _lastBridgeTxMs = nowMs;
    }

    // 2. Stage & send control messages first, then 1024 B MSS-aligned PCM bursts (up to 6/tick)
    for (int burst = 0; burst < 6 && _bridgeClientFd >= 0; ++burst) {
        if (_ctrlQCount > 0 && _ctrlQueue) {
            const CtrlTxItem& item = _ctrlQueue[_ctrlQTail];
            ApBridgeHdr hdr{AP_BRIDGE_MAGIC, item.type, 0, item.len};
            memcpy(_txFrameBuf, &hdr, sizeof(hdr));
            if (item.len > 0) memcpy(_txFrameBuf + sizeof(hdr), item.data, item.len);
            _txFrameLen = sizeof(hdr) + item.len;
            _txFrameOff = 0;
            _ctrlQTail = (_ctrlQTail + 1) % CTRL_TX_QUEUE_CAP;
            _ctrlQCount--;
        } else if (_streaming && _bridgePrimed && _pcmCount >= BRIDGE_PCM_CHUNK) {
            ApBridgeHdr hdr{AP_BRIDGE_MAGIC, AP_MSG_PCM, 0, (uint16_t)BRIDGE_PCM_CHUNK};
            memcpy(_txFrameBuf, &hdr, sizeof(hdr));
            uint32_t got = peekPcmMono(_txFrameBuf + sizeof(hdr), BRIDGE_PCM_CHUNK);
            if (got != BRIDGE_PCM_CHUNK) break;
            dropPcmMono(got);
            _txFrameLen = sizeof(hdr) + got;
            _txFrameOff = 0;
        } else {
            break;
        }

        int w = lwip_send(_bridgeClientFd, _txFrameBuf, _txFrameLen, MSG_DONTWAIT);
        if (w > 0) {
            _lastBridgeTxMs = nowMs;
            _txFrameOff = (size_t)w;
            if (_txFrameOff < _txFrameLen) return; // Continue seamlessly next tick
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return;
        } else {
            closeBridgeClient(false);
            return;
        }
    }
}

bool AirPlayReceiver::sendBridgePacket(uint8_t type, const void* data, uint16_t len) {
    if (_bridgeClientFd < 0 || !_ctrlQueue || len > 256) return false;
    if (_ctrlQCount >= CTRL_TX_QUEUE_CAP) {
        // Drop oldest control message if overloaded (never drop AP_MSG_STOP cleanly)
        _ctrlQTail = (_ctrlQTail + 1) % CTRL_TX_QUEUE_CAP;
        _ctrlQCount--;
    }
    CtrlTxItem& dst = _ctrlQueue[_ctrlQHead];
    dst.type = type;
    dst.len  = len;
    if (len > 0 && data) memcpy(dst.data, data, len);
    _ctrlQHead = (_ctrlQHead + 1) % CTRL_TX_QUEUE_CAP;
    _ctrlQCount++;
    return true;
}

void AirPlayReceiver::sendBridgeMeta(bool isStart) {
    JsonDocument doc;
    doc["title"]  = getTitle();
    doc["artist"] = getArtist();
    doc["vol"]    = _volume;
    String out;
    serializeJson(doc, out);
    sendBridgePacket(isStart ? AP_MSG_START : AP_MSG_META, out.c_str(), (uint16_t)out.length());
}
