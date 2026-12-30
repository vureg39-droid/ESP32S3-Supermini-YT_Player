#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <freertos/semphr.h>
#include "config.h"
#include "protocol.h"
#include "av_player.h"

enum class NetStatus : uint8_t {
    WIFI_CONNECTING = 0,
    SERVER_DISCOVERING,
    CONNECTED
};

struct NetEvent {
    uint8_t type;
    String  json;
};

struct ThumbPacket {
    uint8_t  kind;       // 0 = list 64x36, 1 = music art 66x66
    char     id[20];
    uint8_t* jpeg;       // PSRAM-allocated, freed by consumer
    uint32_t len;
};

struct TxItem {
    uint8_t  type;
    uint32_t ptsMs;
    uint32_t len;
    uint8_t* data;
};

class WifiStreamClient {
public:
    bool begin(AVPlayer* player);
    void startTask();

    NetStatus getStatus() const { return _status; }
    bool isConnected() const { return _status == NetStatus::CONNECTED; }
    bool isAirPlayActive() const { return _apActive; }
    void disconnectAirPlay();
    void sendAirPlayVolume(uint8_t vol);
    bool hasCompanion() const;
    String getCompanionIp() const;
    bool ensureCompanionIp();
    bool rediscoverCompanion();
    int8_t getRssi() const { return (WiFi.status() == WL_CONNECTED) ? (int8_t)WiFi.RSSI() : -100; }
    float getRxKbps() const { return _rxKbps; }
    String getServerIp() const;
    void setRouterCredentials(const String& ssid, const String& pass);
    void pokeServerDiscovery() { _lastServerDiscMs = 0; _serverDiscIntervalMs = 4000UL; }

    bool sendPacket(uint8_t type, const void* data, uint32_t len, uint32_t ptsMs = 0);
    bool sendSearch(const String& query);
    bool sendSuggest(const String& query, bool openList = false);
    bool sendPlay(const String& id, const String& url, const String& title);
    bool sendRequestHistory();
    bool sendRequestRecommend();
    bool sendRequestWeather();
    bool sendRequestFavorites();
    bool sendToggleFavorite(const String& id, const String& title, const String& channel, const String& durationStr, const String& url);
    bool sendRequestRadio();
    bool sendRequestPcStats();
    bool sendRequestPcApps();
    bool sendRequestPcQuick();
    bool sendPcAppExec(const String& id, const char* action);
    bool sendPcQuickCmd(const char* cmd);
    bool sendSettingUpdate(const String& jsonPatch);
    bool sendTtsRequest(const String& text, const char* lang = "zh-CN");
    bool sendTikTokAction(const char* action);
    bool sendStop();
    bool sendVolume(uint8_t vol);
    bool sendSeek(uint32_t targetSec);
    bool sendTelemetry(const char* uiState);

    bool popEvent(NetEvent& outEvt);
    bool popThumb(ThumbPacket& outThumb);

private:
    static constexpr int UDP_FRAME_SLOTS = 6;

    struct UdpFrameSlot {
        uint8_t* buf;
        uint16_t frameId;
        uint32_t ptsMs;
        uint16_t totalLen;
        uint32_t chunkMask;
        uint32_t expectedMask;
        uint32_t lastUpdateMs;
        bool     active;
    };

    AVPlayer*     _player = nullptr;
    WiFiClient    _tcp;
    WiFiUDP       _udp;
    int           _udpVidFd = -1;
    QueueHandle_t _evtQueue    = nullptr;
    QueueHandle_t _thumbQueue  = nullptr;
    QueueHandle_t _txQueue     = nullptr;
    TaskHandle_t  _taskHandle  = nullptr;

    volatile NetStatus _status = NetStatus::WIFI_CONNECTING;
    String        _serverIp;
    uint16_t      _serverPort = SERVER_TCP_PORT;

    // Non-blocking TCP stream parser state
    uint8_t*      _rxBuf = nullptr;
    uint8_t*      _sockBuf = nullptr;
    uint8_t*      _udpPktBuf = nullptr;
    uint8_t       _hdrBuf[12]{};
    uint8_t       _hdrPos = 0;
    uint32_t      _payPos = 0;
    PacketHeader  _curHdr{};
    bool          _readingPayload = false;

    uint32_t      _rxBytesAccum = 0;
    uint32_t      _rxWindowStartMs = 0;
    volatile float _rxKbps = 0.0f;

    // Parallel N16R8 Companion Offline Fallback (only used when PC Server is offline)
    SemaphoreHandle_t _compMtx = nullptr;
    SemaphoreHandle_t _discMtx = nullptr;
    String        _routerSsid;
    String        _routerPass;
    String        _companionIp;
    uint8_t       _compFailCount = 0;
    uint8_t       _wifiFailCount = 0;
    uint8_t       _cachedTcpFailStreak = 0;
    uint8_t       _serverProbeCount = 0;
    uint32_t      _lastCompanionProbeMs = 0;
    uint32_t      _lastServerDiscMs = 0;
    uint32_t      _serverDiscIntervalMs = 4000UL;
    volatile bool _needOfflineWeather = false;
    volatile bool _needOfflineRadio = false;
    volatile bool _needOfflineTts = false;
    String        _offlineTtsLang;
    String        _offlineTtsText;
    volatile bool _needOfflineAudio = false;
    volatile bool _stopOfflineAudio = false;
    String        _offlineAudioFile;
    String        _offlineAudioTitle;

    // N16R8 AirPlay Bridge state (zero extra FreeRTOS tasks / zero extra PSRAM)
    WiFiClient    _apTcp;
    int           _apWakeFd = -1;
    volatile bool _apActive = false;
    volatile bool _apWantDisconnect = false;
    volatile bool _apWantVolSend = false;
    volatile uint8_t _apPendingVol = DEFAULT_VOLUME;
    uint32_t      _apCooldownUntilMs = 0;
    uint32_t      _apLastRxMs = 0;
    uint32_t      _apLastStatMs = 0;
    uint8_t       _apHdrBuf[6]{};
    uint8_t       _apHdrPos = 0;
    uint8_t       _apType = 0;
    uint16_t      _apNeed = 0;
    uint16_t      _apGot = 0;
    uint8_t       _apPcmCarry = 0;
    bool          _apHasCarry = false;
    uint8_t       _apMetaBuf[512]{};

    UdpFrameSlot  _udpSlots[UDP_FRAME_SLOTS]{};

    static void taskEntry(void* arg);
    void taskLoop();

    void ensureWifi();
    bool discoverServer();
    bool discoverCompanion();
    void serviceOfflineCompanion();
    bool initAirPlayWakeSocket();
    bool serviceAirPlay();
    void closeAirPlayBridge(bool pushEndEvent);
    bool feedAirPlayBytes(const uint8_t* data, uint32_t len);
    void handleAirPlayMetaJson(const uint8_t* payload, uint16_t len, bool isStart);
    bool sendAirPlayBridgeCmd(uint8_t type, const void* data, uint16_t len);
    bool connectTcp();
    bool initUdpVideoSocket();
    void resetTcpParser();
    bool feedTcpBytes(const uint8_t* data, uint32_t len);
    int  drainUdpVideo();
    void flushTxQueue();
    void clearTxQueue();
    bool writePacketDirect(uint8_t type, const void* data, uint32_t len, uint32_t ptsMs = 0);
    void handlePacket(const PacketHeader& hdr, const uint8_t* payload);
    void pushEvent(uint8_t type, const uint8_t* payload, uint32_t len);
};
