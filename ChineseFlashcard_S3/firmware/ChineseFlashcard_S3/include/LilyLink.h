#ifndef LILY_LINK_H
#define LILY_LINK_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include "PinConfig.h"
#include "StorageManager.h"
#include "TimeManager.h"
#include "SRSEngine.h"
#include "DisplayUI.h"

#define LILY_PROTO_MAGIC 0x4C46  // 'LF'

enum LilyPktType : uint8_t {
  LILY_PKT_STATE     = 0x01,
  LILY_PKT_HANZI_BMP = 0x02,
  LILY_PKT_PING      = 0x03,
  LILY_PKT_CMD       = 0x81,
  LILY_PKT_PONG      = 0x82
};

struct __attribute__((packed)) LilyPktHdr {
  uint16_t magic;
  uint8_t  type;
  uint8_t  flags;
  uint32_t len;
};

static_assert(sizeof(LilyPktHdr) == 8, "LilyPktHdr must be 8 bytes");

enum LilyLinkCmdType : uint8_t {
  LILY_CMD_NONE = 0,
  LILY_CMD_HOME_NAV,
  LILY_CMD_HOME_SEL,
  LILY_CMD_FLIP,
  LILY_CMD_HINT,
  LILY_CMD_GRADE,
  LILY_CMD_EXAMPLE,
  LILY_CMD_EXTRA,
  LILY_CMD_GO_HOME,
  LILY_CMD_SYNC,
  LILY_CMD_SCREEN,
  LILY_CMD_BYE
};

struct LilyLinkCmd {
  LilyLinkCmdType type;
  int32_t         arg;
};

class LilyLink {
public:
  LilyLink();
  ~LilyLink();

  void start(StorageManager* storage, TimeManager* timeMgr, DisplayUI* ui);
  void stop();
  bool isActive() const { return _active; }
  bool isClientConnected() const { return _clientConnected; }
  bool isScreenBlanked() const { return _screenBlanked; }
  void setScreenBlanked(bool blanked);
  void refreshLinkUi();

  bool poll(LilyLinkCmd& outCmd);
  void pushFullState(
    uint8_t viewMode,
    uint8_t homeIndex,
    bool showPinyinHint,
    bool showingExample,
    const SRSEngine& srs,
    const char* toastMsg = nullptr,
    bool autoTts = false
  );

private:
  StorageManager* _storage;
  TimeManager*    _timeMgr;
  DisplayUI*      _ui;
  WiFiUDP         _udp;
  WiFiServer      _server;
  WiFiClient      _client;

  bool            _active;
  bool            _wifiReady;
  bool            _clientConnected;
  bool            _screenBlanked;
  bool            _pendingSyncCmd;
  String          _ssid;
  String          _ipStr;
  String          _statusMsg;

  uint32_t        _lastPingMs;
  uint32_t        _lastRxMs;
  uint32_t        _autoOffAtMs;
  uint16_t        _lastSentBmpCardId;

  uint8_t*        _bmpBuf;
  size_t          _bmpBufCap;

  // Non-blocking TCP receive parser
  uint8_t         _rxHdrBuf[sizeof(LilyPktHdr)];
  uint8_t         _rxHdrPos;
  bool            _rxHasHdr;
  LilyPktHdr      _rxHdr;
  char            _rxPayBuf[520];
  uint32_t        _rxPayPos;

  bool connectWifiWithTimeout(const char* ssid, const char* pass, uint32_t timeoutMs);
  void handleUdpDiscovery();
  void disconnectClient(const char* reason);
  bool sendPacket(uint8_t type, const void* data, uint32_t len, uint8_t flags = 0);
  void sendHanziBitmap(const VocabCard& card);
  void parseCmdJson(const char* json, LilyLinkCmd& outCmd);
  static void appendJsonEscaped(String& dst, const char* src);
};

#endif // LILY_LINK_H
