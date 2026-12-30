#pragma once
#include <Arduino.h>
#include <IPAddress.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "alac_decoder.h"
#include "config.h"

// Shared binary framing between N16R8 AirPlay Bridge (:8897) and ESP32-S3 SuperMini
static constexpr uint16_t AP_BRIDGE_MAGIC = 0xA55A;

enum ApBridgeMsg : uint8_t {
    AP_MSG_START      = 0x01, // N16 -> S3: JSON {"title","artist","vol"}
    AP_MSG_PCM        = 0x02, // N16 -> S3: raw 22050Hz 16-bit mono PCM (<= 4096 B)
    AP_MSG_META       = 0x03, // N16 -> S3: JSON {"title","artist"}
    AP_MSG_VOL        = 0x04, // N16 -> S3: 1 byte 0..100
    AP_MSG_FLUSH      = 0x05, // N16 -> S3: 0 bytes (clear audio ring)
    AP_MSG_STOP       = 0x06, // N16 -> S3: 0 bytes (iPhone disconnected)
    AP_MSG_PING       = 0x07, // N16 -> S3: 0 bytes
    AP_CMD_DISCONNECT = 0x81, // S3 -> N16: 0 bytes (user pressed BACK -> teardown iPhone!)
    AP_CMD_VOL        = 0x82, // S3 -> N16: 1 byte 0..100
    AP_CMD_PONG       = 0x83, // S3 -> N16: 0 bytes
    AP_CMD_STAT       = 0x84, // S3 -> N16: 4 bytes {uint8_t bufPct, uint8_t res, uint16_t underruns}
};

#pragma pack(push, 1)
struct ApBridgeHdr {
    uint16_t magic;
    uint8_t  type;
    uint8_t  flags;
    uint16_t len;
};
#pragma pack(pop)
static_assert(sizeof(ApBridgeHdr) == 6, "ApBridgeHdr must be 6 bytes");

class AirPlayReceiver {
public:
    bool begin();
    void startTask();
    void registerMdns();
    void noteSuperMiniIp(const IPAddress& ip);

    // Status getters for OledDashboard & WebPortal (thread-safe)
    bool     isClientConnected() const;
    bool     isActive() const;
    bool     isBridgeLinked() const;
    String   getTitle() const;
    String   getArtist() const;
    uint8_t  getVolume() const;
    uint32_t getRxPkts() const;
    uint32_t getDropPkts() const;
    uint32_t getResendReqCount() const { return _resendReq; }
    uint32_t getResendRxCount() const { return _resendRx; }
    uint32_t getPcmBufferMs() const { return (_pcmCount * 1000UL) / 44100UL; }
    uint8_t  getS3BufPct() const { return _s3BufPct; }
    uint16_t getS3Underruns() const { return _s3Underruns; }
    String   getDebugLog() const;

private:
    static constexpr size_t   PCM_RING_BYTES    = 524288; // 512 KB PSRAM (~11.9s @ 22050Hz mono)
    static constexpr int      RTP_REORDER_SLOTS = 128;    // Power of 2 (~1.02s @ 8ms/pkt)
    static constexpr size_t   RTP_SLOT_MAX_LEN  = 1600;
    static constexpr size_t   BRIDGE_PCM_CHUNK  = 1024;   // Fits inside single TCP MSS (1440 B)
    static constexpr int      CTRL_TX_QUEUE_CAP = 8;
    static constexpr uint32_t BACK_COOLDOWN_MS  = 2500UL;
    static constexpr uint32_t SESSION_IDLE_MS   = 45000UL;
    static constexpr int      DEBUG_RING_CAP    = 16;

    struct RtpSlot {
        uint16_t seq;
        uint16_t len;
        uint32_t rxMs;
        uint32_t lastResendMs;
        bool     valid;
        uint8_t  data[RTP_SLOT_MAX_LEN];
    };

    struct CtrlTxItem {
        uint8_t  type;
        uint16_t len;
        uint8_t  data[256];
    };

    struct CryptoCtx; // Opaque mbedTLS RSA-2048 + AES-128-CBC state

    mutable SemaphoreHandle_t _mtx = nullptr;
    SemaphoreHandle_t         _rtpSem = nullptr;
    TaskHandle_t              _taskHandle = nullptr;
    TaskHandle_t              _rxTaskHandle = nullptr;
    CryptoCtx*                _crypto = nullptr;
    AlacDecoder               _alac;

    // PSRAM / heap buffers
    uint8_t*           _pcmRing      = nullptr;
    uint32_t           _pcmHead      = 0;
    uint32_t           _pcmTail      = 0;
    volatile uint32_t  _pcmCount     = 0;
    RtpSlot*  _rtpSlots     = nullptr;
    int16_t*  _decStereo    = nullptr;
    int16_t*  _decMono44    = nullptr;
    int16_t*  _decMono      = nullptr;
    int16_t*  _lastGoodMono = nullptr;
    int       _lastGoodLen  = 0;
    int16_t   _dsHist[14]{};
    uint8_t*  _rtspRxBuf    = nullptr;
    uint8_t*  _probeRxBuf   = nullptr;
    uint8_t*  _udpRxBuf     = nullptr;
    uint8_t*  _rtpStageBuf  = nullptr;
    uint8_t*  _decBuf       = nullptr;
    uint8_t*  _txFrameBuf   = nullptr;
    size_t    _txFrameLen   = 0;
    size_t    _txFrameOff   = 0;
    CtrlTxItem* _ctrlQueue  = nullptr;
    int       _ctrlQHead    = 0;
    int       _ctrlQTail    = 0;
    int       _ctrlQCount   = 0;

    // Sockets
    int          _rtspListenFd   = -1;
    volatile int _rtspClientFd   = -1;
    int          _probeFd        = -1;
    int          _rtpDataFd      = -1;
    int          _rtpCtrlFd      = -1;
    int          _rtpTimeFd      = -1;
    int          _bridgeListenFd = -1;
    volatile int _bridgeClientFd = -1;
    int          _wakeUdpFd      = -1;

    // RAOP Session state
    volatile bool     _streaming         = false;
    bool              _isL16             = false;
    bool              _encrypted         = false;
    bool              _hasExpectedSeq    = false;
    uint16_t          _expectedSeq       = 0;
    uint16_t          _clientCtrlPort    = 0;
    uint16_t          _clientTimePort    = 0;
    uint32_t          _clientIpNbo       = 0;
    uint32_t          _rtspRxLen         = 0;
    uint32_t          _rtspSkipRemaining = 0;
    String            _rtspSkipCseq;
    uint32_t          _probeRxLen        = 0;
    uint32_t          _probeStartMs      = 0;
    volatile uint32_t _lastActivityMs    = 0;
    volatile uint32_t _lastRtpRxMs       = 0;
    uint32_t          _lastWakeBeaconMs  = 0;
    uint32_t          _rejectUntilMs     = 0;
    uint32_t          _bridgeConnectMs   = 0;
    uint32_t          _lastBridgeTxMs    = 0;
    bool              _bridgePrimed      = false;

    // SuperMini IP tracking + Metadata + Telemetry
    uint32_t          _lastS3IpNbo       = 0;
    String            _title             = "AirPlay Audio";
    String            _artist            = "iPhone";
    volatile uint8_t  _volume            = 75;
    volatile uint32_t _rxPkts   = 0;
    volatile uint32_t _dropPkts = 0;
    volatile uint32_t _resendReq = 0;
    volatile uint32_t _resendRx  = 0;
    volatile uint8_t  _s3BufPct  = 0;
    volatile uint16_t _s3Underruns = 0;

    // Bridge client RX command parser
    uint8_t  _brHdrBuf[6]{};
    uint8_t  _brHdrPos          = 0;
    uint16_t _brPayNeed         = 0;
    uint16_t _brPayPos          = 0;
    uint8_t  _brPayBuf[64]{};
    String   _dbgRing[DEBUG_RING_CAP];
    int      _dbgHead           = 0;
    uint32_t _dbgSeq            = 0;

    static void taskEntry(void* arg);
    static void rxTaskEntry(void* arg);
    void taskLoop();
    void rxTaskLoop();

    void logEvent(const String& line);
    bool initSockets();
    void closeRtspClient();
    void closeProbeClient();
    void closeBridgeClient(bool sendStopFirst);
    void stopSession(bool notifyBridge, uint32_t cooldownMs = 0);
    void resetAudioBuffers();

    void handleRtspAccept();
    void handleRtspData();
    void handleProbeData();
    bool tryConsumeRtspRequest();
    void dispatchRtsp(const String& method, const String& headers, const uint8_t* body, size_t bodyLen);
    void sendRtspResponse(int statusCode, const char* statusText, const String& cseq,
                          const String& extraHeaders = "", const String& body = "");
    void sendRtspResponseToFd(int fd, int statusCode, const char* statusText, const String& cseq,
                              const String& extraHeaders = "", const String& body = "");
    String buildOptionsExtraHeaders(int fd, const String& headers);
    String buildGetParamVolumeBody() const;

    void handleUdpTiming();
    void drainUdpRtpSockets();
    void storeRtpPacket(const uint8_t* pkt, size_t len, uint32_t nowMs);
    void drainOrderedRtp(uint32_t nowMs);
    void decodeRtpAndPushPcm(const uint8_t* pkt, size_t len);
    void requestResend(uint16_t firstSeq, uint16_t count);

    void pushPcmMono(const int16_t* samples, int count);
    uint32_t peekPcmMono(uint8_t* dst, uint32_t maxBytes) const;
    void dropPcmMono(uint32_t bytes);

    void emitWakeBeacon(uint32_t nowMs);
    void handleBridgeAccept();
    void handleBridgeRx();
    void flushBridgeTx(uint32_t nowMs);
    bool sendBridgePacket(uint8_t type, const void* data, uint16_t len);
    void sendBridgeMeta(bool isStart);

    void parseSdpAnnounce(const char* sdp, size_t len);
    void parseDmapMetadata(const uint8_t* data, size_t len, String& outTitle, String& outArtist);
};
