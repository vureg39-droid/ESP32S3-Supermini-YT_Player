#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <vector>
#include "config.h"

class AVPlayer;

#define LILY_PROTO_MAGIC 0x4C46  // 'LF'

enum LilyPktType : uint8_t {
    LILY_PKT_STATE     = 0x01,
    LILY_PKT_HANZI_BMP = 0x02,
    LILY_PKT_PING      = 0x03,
    LILY_PKT_TTS_PCM   = 0x04,
    LILY_PKT_CMD       = 0x81,
    LILY_PKT_PONG      = 0x82
};

struct __attribute__((packed)) LilyPktHdr {
    uint16_t magic;
    uint8_t  type;
    uint8_t  flags;
    uint32_t len;
};

struct LilyCatItem {
    String   name;
    uint16_t due = 0;
    uint16_t tot = 0;
};

struct LilyDeviceInfo {
    String   name;
    String   ip;
    uint16_t port = LILYLINK_TCP_PORT;
    uint8_t  bat = 100;
    bool     usb = true;
    uint32_t cards = 0;
    uint32_t seenMs = 0;
};

struct LilyState {
    bool     valid = false;
    String   scr = "home"; // home | front | back | example | done | empty
    uint8_t  bat = 100;
    bool     usb = true;
    bool     scrOff = false;
    String   cat = "Tất cả";
    uint16_t prog = 0;
    uint16_t due = 0;
    uint16_t newLeft = 0;
    uint16_t revToday = 0;
    uint16_t newToday = 0;
    uint16_t mastered = 0;
    uint16_t total = 0;
    String   toast;

    // Home
    uint8_t  sel = 0;
    std::vector<LilyCatItem> cats;

    // Card
    uint16_t cardId = 0;
    String   hz;
    String   py;
    bool     hint = false;
    String   mn;
    String   exZh;
    String   exVi;
    uint16_t goodDays = 1;
    uint16_t hardDays = 1;
    uint16_t easyDays = 4;

    // Hands-free Audio Loop & 4-choice HSK Quiz
    bool     autoLoop = false;
    String   quizOpts[4];
    int8_t   quizRes = -1;
    uint8_t  quizCorrect = 0;
    uint16_t quizStreak = 0;
    uint16_t quizScore = 0;
};

class LilyClient {
public:
    bool begin(AVPlayer* player = nullptr);
    void poll();

    void startScan();
    void stopScan();
    bool isScanning() const { return _scanning; }
    uint32_t getScanStartMs() const { return _scanStartMs; }

    bool connectTo(const String& ip, uint16_t port = LILYLINK_TCP_PORT, bool saveAsLilyIp = true);
    bool reconnectLast();
    void disconnect(bool notifyBye = true);
    bool isConnected() const { return _connected; }
    bool isN16R8Mode() const { return _connected && _isN16R8; }
    bool wasN16R8Mode() const { return _lastWasN16R8; }
    const String& getConnectedIp() const { return _connectedIp; }
    const String& getSavedIp() const { return _savedIp; }

    bool sendCmd(const char* cmd, int32_t arg = 0);
    bool sendTtsCmd(const String& text);
    void optimisticHomeStep(int delta);
    void optimisticToggleHint();
    void clearToast() { _state.toast = ""; }

    bool consumeStateChanged();
    bool consumeBmpChanged();
    bool consumeDisconnected();
    bool consumeAutoTts(String& outText);

    const std::vector<LilyDeviceInfo>& getDevices() const { return _devices; }
    const LilyState& getState() const { return _state; }

    bool getHanziBitmap(uint16_t cardId, const uint8_t*& outData, uint16_t& outW, uint16_t& outH) const;

private:
    AVPlayer* _player = nullptr;
    WiFiUDP   _udp;
    WiFiClient _tcp;
    bool      _udpOpen = false;
    bool      _scanning = false;
    bool      _connected = false;
    bool      _isN16R8 = false;
    bool      _stateDirty = false;
    bool      _bmpDirty = false;
    bool      _justDisconnected = false;
    bool      _autoTtsPending = false;
    String    _autoTtsText;

    String    _savedIp;
    String    _connectedIp;
    String    _lastIp;
    uint16_t  _lastPort = LILYLINK_TCP_PORT;
    bool      _lastWasN16R8 = false;
    uint32_t  _scanStartMs = 0;
    uint32_t  _lastProbeMs = 0;
    uint32_t  _lastRxMs = 0;
    uint32_t  _lastPingSentMs = 0;

    std::vector<LilyDeviceInfo> _devices;
    LilyState _state;

    // Buffers in PSRAM
    static constexpr size_t RX_BUF_CAP = 8192;
    uint8_t*  _rxBuf = nullptr;
    uint8_t   _hdrBuf[sizeof(LilyPktHdr)]{};
    uint8_t   _hdrPos = 0;
    bool      _hasHdr = false;
    LilyPktHdr _hdr{};
    uint32_t  _payPos = 0;

    uint8_t*  _bmpBuf = nullptr;
    uint16_t  _bmpCardId = 0;
    uint16_t  _bmpW = 0;
    uint16_t  _bmpH = 0;
    bool      _bmpReady = false;

    void sendDiscoveryProbes();
    void drainUdpReplies();
    bool sendPacket(uint8_t type, const void* data, uint32_t len);
    void handlePacket(uint8_t type, uint8_t flags, const uint8_t* payload, uint32_t len);
    void handleDisconnectEvent();
};
