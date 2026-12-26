#include "LilyLink.h"
#include <esp_heap_caps.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
  LV_FONT_DECLARE(font_hanzi_48);
}

namespace {
  constexpr size_t LILY_BMP_BUF_CAP = 8192;

  uint32_t utf8NextCp(const char*& p) {
    const uint8_t* s = reinterpret_cast<const uint8_t*>(p);
    if (!s || *s == 0) return 0;
    uint32_t c = s[0];
    if (c < 0x80) {
      p += 1;
      return c;
    }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
      p += 2;
      return ((c & 0x1F) << 6) | (s[1] & 0x3F);
    }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
      p += 3;
      return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    }
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
      p += 4;
      return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    p += 1;
    return c;
  }

  bool extractJsonStr(const char* json, const char* key, char* out, size_t outCap) {
    if (!json || !key || !out || outCap == 0) return false;
    out[0] = '\0';
    char pat[36];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* k = strstr(json, pat);
    if (!k) return false;
    const char* col = strchr(k + strlen(pat), ':');
    if (!col) return false;
    const char* q1 = strchr(col + 1, '"');
    if (!q1) return false;
    q1++;
    size_t i = 0;
    while (*q1 && *q1 != '"' && i + 1 < outCap) {
      out[i++] = *q1++;
    }
    out[i] = '\0';
    return true;
  }

  bool extractJsonInt(const char* json, const char* key, int32_t& outVal) {
    if (!json || !key) return false;
    char pat[36];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* k = strstr(json, pat);
    if (!k) return false;
    const char* col = strchr(k + strlen(pat), ':');
    if (!col) return false;
    col++;
    while (*col == ' ' || *col == '\t') col++;
    if (*col == 't') { outVal = 1; return true; }
    if (*col == 'f') { outVal = 0; return true; }
    if ((*col >= '0' && *col <= '9') || *col == '-' || *col == '+') {
      outVal = static_cast<int32_t>(strtol(col, nullptr, 10));
      return true;
    }
    return false;
  }
}

LilyLink::LilyLink()
  : _storage(nullptr),
    _timeMgr(nullptr),
    _ui(nullptr),
    _server(LILYLINK_TCP_PORT),
    _active(false),
    _wifiReady(false),
    _clientConnected(false),
    _screenBlanked(false),
    _pendingSyncCmd(false),
    _lastPingMs(0),
    _lastRxMs(0),
    _autoOffAtMs(0),
    _lastSentBmpCardId(0xFFFF),
    _bmpBuf(nullptr),
    _bmpBufCap(0),
    _rxHdrPos(0),
    _rxHasHdr(false),
    _rxPayPos(0) {
  memset(&_rxHdr, 0, sizeof(_rxHdr));
  memset(_rxHdrBuf, 0, sizeof(_rxHdrBuf));
  memset(_rxPayBuf, 0, sizeof(_rxPayBuf));
}

LilyLink::~LilyLink() {
  stop();
  if (_bmpBuf != nullptr) {
    free(_bmpBuf);
    _bmpBuf = nullptr;
    _bmpBufCap = 0;
  }
}

bool LilyLink::connectWifiWithTimeout(const char* ssid, const char* pass, uint32_t timeoutMs) {
  if (!ssid || ssid[0] == '\0') return false;
  _ssid = ssid;
  _ipStr = "...";
  _statusMsg = "Đang kết nối Wi-Fi...";
  refreshLinkUi();

  WiFi.disconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(ssid, pass ? pass : "");

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < timeoutMs) {
    if (_ui) _ui->loop();
    delay(16);
  }
  return WiFi.status() == WL_CONNECTED;
}

void LilyLink::start(StorageManager* storage, TimeManager* timeMgr, DisplayUI* ui) {
  _storage = storage;
  _timeMgr = timeMgr;
  _ui = ui;
  _active = true;
  _wifiReady = false;
  _clientConnected = false;
  _screenBlanked = false;
  _pendingSyncCmd = false;
  _autoOffAtMs = 0;
  _lastSentBmpCardId = 0xFFFF;
  _rxHdrPos = 0;
  _rxHasHdr = false;
  _rxPayPos = 0;

  if (_bmpBuf == nullptr) {
    _bmpBuf = static_cast<uint8_t*>(
      psramFound() ? ps_malloc(LILY_BMP_BUF_CAP) : malloc(LILY_BMP_BUF_CAP)
    );
    if (!_bmpBuf) _bmpBuf = static_cast<uint8_t*>(malloc(LILY_BMP_BUF_CAP));
    if (_bmpBuf) _bmpBufCap = LILY_BMP_BUF_CAP;
  }

  const AppConfig& cfg = _storage->getConfig();
  bool ok = false;
  if (strlen(cfg.wifiSsid) > 0) {
    ok = connectWifiWithTimeout(cfg.wifiSsid, cfg.wifiPass, 8500);
  }
  if (!ok && strlen(LILYLINK_FALLBACK_SSID) > 0 && strcmp(cfg.wifiSsid, LILYLINK_FALLBACK_SSID) != 0) {
    ok = connectWifiWithTimeout(LILYLINK_FALLBACK_SSID, LILYLINK_FALLBACK_PASS, 8500);
  }

  if (ok) {
    _wifiReady = true;
    _ssid = WiFi.SSID();
    _ipStr = WiFi.localIP().toString();
    _udp.begin(LILYLINK_UDP_PORT);
    _server.begin(LILYLINK_TCP_PORT);
    _server.setNoDelay(true);
    _statusMsg = "Đang chờ S3 Mini quét...";
    Serial.printf("[LilyLink] Ready at %s:%u (UDP %u)\n",
                  _ipStr.c_str(), LILYLINK_TCP_PORT, LILYLINK_UDP_PORT);
  } else {
    _wifiReady = false;
    _ipStr = "Chưa có IP";
    _statusMsg = "Lỗi Wi-Fi! Hãy cấu hình Wi-Fi trước";
    Serial.println("[LilyLink] Wi-Fi connect failed.");
  }
  refreshLinkUi();
}

void LilyLink::stop() {
  if (!_active) return;
  if (_screenBlanked) {
    setScreenBlanked(false);
  }
  if (_client.connected()) {
    _client.stop();
  }
  _server.stop();
  _udp.stop();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);

  _active = false;
  _wifiReady = false;
  _clientConnected = false;
  _pendingSyncCmd = false;
  _autoOffAtMs = 0;
  _lastSentBmpCardId = 0xFFFF;
  Serial.println("[LilyLink] Stopped & Wi-Fi OFF.");
}

void LilyLink::setScreenBlanked(bool blanked) {
  if (_screenBlanked == blanked) return;
  _screenBlanked = blanked;
  if (_ui && _storage) {
    if (blanked) {
      _ui->setBrightness(0);
    } else {
      _ui->setBrightness(_storage->getConfig().brightness);
      refreshLinkUi();
    }
  }
}

void LilyLink::refreshLinkUi() {
  if (!_ui || !_active || _screenBlanked) return;
  const char* title = _clientConnected ? "Đang chia sẻ sang S3" : "Chia sẻ ESP32-S3 Mini";
  _ui->showLinkScreen(title, _ssid.c_str(), _ipStr.c_str(), _statusMsg.c_str(), _clientConnected);
  _ui->loop();
}

void LilyLink::handleUdpDiscovery() {
  int pktSize = _udp.parsePacket();
  while (pktSize > 0) {
    char req[48]{};
    int n = _udp.read(req, sizeof(req) - 1);
    if (n > 0) {
      req[n] = '\0';
      if (strstr(req, "LILYFC_DISCOVER") != nullptr) {
        uint8_t bat = _ui ? _ui->readBatteryPercent() : 100;
        bool usb = _ui ? _ui->isUsbPowered() : true;
        uint32_t cards = _storage ? static_cast<uint32_t>(_storage->getCardCount()) : 0;
        char resp[192];
        snprintf(
          resp, sizeof(resp),
          "{\"name\":\"LilyGO Flashcard\",\"ip\":\"%s\",\"port\":%u,\"bat\":%u,\"usb\":%s,\"cards\":%lu}",
          _ipStr.c_str(), LILYLINK_TCP_PORT, static_cast<unsigned>(bat),
          usb ? "true" : "false", static_cast<unsigned long>(cards)
        );
        _udp.beginPacket(_udp.remoteIP(), _udp.remotePort());
        _udp.print(resp);
        _udp.endPacket();
      }
    }
    pktSize = _udp.parsePacket();
  }
}

void LilyLink::disconnectClient(const char* reason) {
  if (_client) {
    _client.stop();
  }
  _clientConnected = false;
  _pendingSyncCmd = false;
  _autoOffAtMs = 0;
  _lastSentBmpCardId = 0xFFFF;
  _rxHdrPos = 0;
  _rxHasHdr = false;
  _rxPayPos = 0;
  _statusMsg = reason ? reason : "Đã ngắt kết nối • Đang chờ S3...";
  if (_screenBlanked) {
    setScreenBlanked(false);
  } else {
    refreshLinkUi();
  }
}

bool LilyLink::sendPacket(uint8_t type, const void* data, uint32_t len, uint8_t flags) {
  if (!_clientConnected || !_client.connected()) return false;
  LilyPktHdr hdr{LILY_PROTO_MAGIC, type, flags, len};
  if (_client.write(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr)) != sizeof(hdr)) {
    return false;
  }
  if (len > 0 && data != nullptr) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    uint32_t sent = 0;
    while (sent < len) {
      size_t chunk = (len - sent > 1024U) ? 1024U : (len - sent);
      size_t w = _client.write(ptr + sent, chunk);
      if (w == 0) {
        if (!_client.connected()) return false;
        delay(1);
        continue;
      }
      sent += static_cast<uint32_t>(w);
    }
  }
  return true;
}

void LilyLink::parseCmdJson(const char* json, LilyLinkCmd& outCmd) {
  outCmd.type = LILY_CMD_NONE;
  outCmd.arg = 0;

  char cmdName[24]{};
  if (!extractJsonStr(json, "cmd", cmdName, sizeof(cmdName))) return;

  int32_t arg = 0;
  extractJsonInt(json, "arg", arg);
  outCmd.arg = arg;

  if (strcmp(cmdName, "home_nav") == 0)      outCmd.type = LILY_CMD_HOME_NAV;
  else if (strcmp(cmdName, "home_sel") == 0) outCmd.type = LILY_CMD_HOME_SEL;
  else if (strcmp(cmdName, "flip") == 0)     outCmd.type = LILY_CMD_FLIP;
  else if (strcmp(cmdName, "hint") == 0)     outCmd.type = LILY_CMD_HINT;
  else if (strcmp(cmdName, "grade") == 0)    outCmd.type = LILY_CMD_GRADE;
  else if (strcmp(cmdName, "example") == 0)  outCmd.type = LILY_CMD_EXAMPLE;
  else if (strcmp(cmdName, "extra") == 0)    outCmd.type = LILY_CMD_EXTRA;
  else if (strcmp(cmdName, "go_home") == 0)  outCmd.type = LILY_CMD_GO_HOME;
  else if (strcmp(cmdName, "sync") == 0)     outCmd.type = LILY_CMD_SYNC;
  else if (strcmp(cmdName, "screen") == 0)   outCmd.type = LILY_CMD_SCREEN;
  else if (strcmp(cmdName, "bye") == 0)      outCmd.type = LILY_CMD_BYE;
}

bool LilyLink::poll(LilyLinkCmd& outCmd) {
  outCmd.type = LILY_CMD_NONE;
  outCmd.arg = 0;
  if (!_active || !_wifiReady) return false;

  handleUdpDiscovery();

  if (_server.hasClient()) {
    WiFiClient incoming = _server.accept();
    if (incoming) {
      if (_client) _client.stop();
      _client = incoming;
      _client.setNoDelay(true);
      _clientConnected = true;
      _rxHdrPos = 0;
      _rxHasHdr = false;
      _rxPayPos = 0;
      _lastRxMs = millis();
      _lastPingMs = millis();
      _lastSentBmpCardId = 0xFFFF;
      _pendingSyncCmd = true;
      _autoOffAtMs = millis() + 650;
      _statusMsg = "Đã nối S3 Mini (" + _client.remoteIP().toString() + ")";
      refreshLinkUi();
      Serial.printf("[LilyLink] Client connected: %s\n", _client.remoteIP().toString().c_str());
    }
  }

  if (_pendingSyncCmd) {
    _pendingSyncCmd = false;
    outCmd.type = LILY_CMD_SYNC;
    return true;
  }

  uint32_t now = millis();
  if (_clientConnected && !_screenBlanked && _autoOffAtMs != 0 && static_cast<int32_t>(now - _autoOffAtMs) >= 0) {
    _autoOffAtMs = 0;
    setScreenBlanked(true);
    _pendingSyncCmd = true;
  }

  if (!_clientConnected) return false;

  if (!_client.connected()) {
    disconnectClient("S3 Mini đã ngắt kết nối");
    return false;
  }

  if (now - _lastRxMs > 7500UL) {
    disconnectClient("Mất tín hiệu S3 Mini");
    return false;
  }

  if (now - _lastPingMs >= 2500UL) {
    _lastPingMs = now;
    if (!sendPacket(LILY_PKT_PING, nullptr, 0)) {
      disconnectClient("Lỗi gửi ping sang S3");
      return false;
    }
  }

  while (_client.available() > 0) {
    if (!_rxHasHdr) {
      int b = _client.read();
      if (b < 0) break;
      _rxHdrBuf[_rxHdrPos++] = static_cast<uint8_t>(b);
      if (_rxHdrPos >= sizeof(LilyPktHdr)) {
        memcpy(&_rxHdr, _rxHdrBuf, sizeof(LilyPktHdr));
        _rxHdrPos = 0;
        if (_rxHdr.magic != LILY_PROTO_MAGIC || _rxHdr.len > 512U) {
          disconnectClient("Sai giao thức từ S3");
          return false;
        }
        _rxHasHdr = true;
        _rxPayPos = 0;
      }
    } else {
      uint32_t need = _rxHdr.len - _rxPayPos;
      if (need > 0) {
        int got = _client.read(reinterpret_cast<uint8_t*>(_rxPayBuf + _rxPayPos), need);
        if (got <= 0) break;
        _rxPayPos += static_cast<uint32_t>(got);
      }
      if (_rxPayPos >= _rxHdr.len) {
        _rxHasHdr = false;
        _lastRxMs = millis();
        if (_rxHdr.type == LILY_PKT_CMD) {
          _rxPayBuf[_rxHdr.len] = '\0';
          parseCmdJson(_rxPayBuf, outCmd);
          if (outCmd.type == LILY_CMD_BYE) {
            disconnectClient("S3 Mini đã thoát chế độ");
            return false;
          }
          if (outCmd.type != LILY_CMD_NONE) {
            return true;
          }
        }
      }
    }
  }

  return false;
}

void LilyLink::appendJsonEscaped(String& dst, const char* src) {
  if (!src) return;
  while (*src) {
    char c = *src++;
    if (c == '"') dst += "\\\"";
    else if (c == '\\') dst += "\\\\";
    else if (c == '\n') dst += "\\n";
    else if (c == '\r') { /* skip */ }
    else if (c == '\t') dst += " ";
    else if (static_cast<uint8_t>(c) >= 0x20) dst += c;
  }
}

void LilyLink::sendHanziBitmap(const VocabCard& card) {
  if (!_bmpBuf || _bmpBufCap < 64 || !card.hanzi || card.hanzi[0] == '\0') return;

  uint32_t cps[12]{};
  lv_font_glyph_dsc_t dscs[12]{};
  int count = 0;
  const char* p = card.hanzi;
  while (*p && count < 12) {
    uint32_t cp = utf8NextCp(p);
    if (cp == 0) break;
    cps[count++] = cp;
  }
  if (count == 0) return;

  int32_t totalW = 0;
  for (int i = 0; i < count; ++i) {
    uint32_t nextCp = (i + 1 < count) ? cps[i + 1] : 0;
    if (!lv_font_get_glyph_dsc(&font_hanzi_48, &dscs[i], cps[i], nextCp)) {
      memset(&dscs[i], 0, sizeof(lv_font_glyph_dsc_t));
      dscs[i].adv_w = 18;
    }
    totalW += dscs[i].adv_w;
  }
  if (totalW < 8) totalW = 8;
  if (totalW > 288) totalW = 288;

  int32_t h = font_hanzi_48.line_height;
  if (h < 16) h = 38;
  if (h > 48) h = 48;

  const uint16_t outW = static_cast<uint16_t>(totalW);
  const uint16_t outH = static_cast<uint16_t>(h);
  const size_t stride = (outW + 1U) / 2U;
  const size_t pixBytes = stride * outH;
  if (6U + pixBytes > _bmpBufCap) return;

  // Header: [cardId u16][w u16][h u16]
  _bmpBuf[0] = static_cast<uint8_t>(card.id & 0xFF);
  _bmpBuf[1] = static_cast<uint8_t>((card.id >> 8) & 0xFF);
  _bmpBuf[2] = static_cast<uint8_t>(outW & 0xFF);
  _bmpBuf[3] = static_cast<uint8_t>((outW >> 8) & 0xFF);
  _bmpBuf[4] = static_cast<uint8_t>(outH & 0xFF);
  _bmpBuf[5] = static_cast<uint8_t>((outH >> 8) & 0xFF);
  uint8_t* dst = _bmpBuf + 6;
  memset(dst, 0, pixBytes);

  const int32_t baselineY = static_cast<int32_t>(font_hanzi_48.line_height) - static_cast<int32_t>(font_hanzi_48.base_line);
  int32_t penX = 0;

  for (int i = 0; i < count; ++i) {
    const lv_font_glyph_dsc_t& d = dscs[i];
    if (d.box_w > 0 && d.box_h > 0 && d.bpp > 0) {
      const uint8_t* srcBmp = lv_font_get_glyph_bitmap(&font_hanzi_48, cps[i]);
      if (srcBmp != nullptr) {
        const int32_t gx0 = penX + d.ofs_x;
        const int32_t gy0 = baselineY - static_cast<int32_t>(d.box_h) - d.ofs_y;

        for (uint16_t py = 0; py < d.box_h; ++py) {
          int32_t dy = gy0 + py;
          if (dy < 0 || dy >= outH) continue;
          uint8_t* rowPtr = dst + static_cast<size_t>(dy) * stride;

          for (uint16_t px = 0; px < d.box_w; ++px) {
            int32_t dx = gx0 + px;
            if (dx < 0 || dx >= outW) continue;

            uint32_t idx = static_cast<uint32_t>(py) * d.box_w + px;
            uint8_t val4 = 0;
            if (d.bpp == 2) {
              uint8_t val2 = (srcBmp[idx >> 2] >> (6U - ((idx & 3U) << 1))) & 0x03U;
              val4 = static_cast<uint8_t>(val2 * 5U);
            } else if (d.bpp == 4) {
              val4 = (idx & 1U) ? (srcBmp[idx >> 1] & 0x0FU) : (srcBmp[idx >> 1] >> 4);
            } else if (d.bpp == 1) {
              uint8_t bit = (srcBmp[idx >> 3] >> (7U - (idx & 7U))) & 1U;
              val4 = bit ? 15 : 0;
            } else if (d.bpp == 8) {
              val4 = srcBmp[idx] >> 4;
            }

            if (val4 > 0) {
              size_t byteIdx = static_cast<size_t>(dx) >> 1;
              if ((dx & 1) == 0) {
                uint8_t cur = rowPtr[byteIdx] >> 4;
                if (val4 > cur) rowPtr[byteIdx] = (val4 << 4) | (rowPtr[byteIdx] & 0x0F);
              } else {
                uint8_t cur = rowPtr[byteIdx] & 0x0F;
                if (val4 > cur) rowPtr[byteIdx] = (rowPtr[byteIdx] & 0xF0) | val4;
              }
            }
          }
        }
      }
    }
    penX += d.adv_w;
    if (penX >= outW) break;
  }

  if (sendPacket(LILY_PKT_HANZI_BMP, _bmpBuf, static_cast<uint32_t>(6U + pixBytes))) {
    _lastSentBmpCardId = card.id;
  }
}

void LilyLink::pushFullState(
  uint8_t viewMode,
  uint8_t homeIndex,
  bool showPinyinHint,
  bool showingExample,
  const SRSEngine& srs,
  const char* toastMsg,
  bool autoTts
) {
  if (!_active || !_clientConnected || !_storage || !_timeMgr) return;

  const char* scrStr = "home";
  const bool emptyVocab = (_storage->getCardCount() == 0);
  if (emptyVocab) {
    scrStr = "empty";
  } else if (viewMode == 0) {
    scrStr = "home";
  } else if (!srs.hasCurrentCard() || viewMode == 3) {
    scrStr = "done";
  } else if (viewMode == 2) {
    scrStr = showingExample ? "example" : "back";
  } else {
    scrStr = "front";
  }

  uint8_t batPct = _ui ? _ui->readBatteryPercent() : 100;
  bool usbOn = _ui ? _ui->isUsbPowered() : true;
  const char* activeCat = _storage->getConfig().activeCategory;
  uint16_t revToday = _timeMgr->getReviewedToday();
  uint16_t newToday = _timeMgr->getNewCardsToday();
  uint32_t today = _timeMgr->getCurrentDay();

  String js;
  js.reserve(1400);
  js += "{\"scr\":\"";
  js += scrStr;
  js += "\",\"bat\":";
  js += String(batPct);
  js += ",\"usb\":";
  js += (usbOn ? "true" : "false");
  js += ",\"scr_off\":";
  js += (_screenBlanked ? "true" : "false");
  js += ",\"cat\":\"";
  appendJsonEscaped(js, (activeCat && activeCat[0]) ? activeCat : "Tất cả");
  js += "\",\"prog\":";
  js += String(srs.getSessionProgressPermille());
  js += ",\"due\":";
  js += String(srs.getDueRemaining());
  js += ",\"new\":";
  js += String(srs.getNewRemaining());
  js += ",\"rev\":";
  js += String(revToday);
  js += ",\"new_today\":";
  js += String(newToday);
  js += ",\"mastered\":";
  js += String(srs.getMasteredCount());
  js += ",\"total\":";
  js += String(srs.getActiveTotalCount());
  js += ",\"toast\":\"";
  if (toastMsg && toastMsg[0]) appendJsonEscaped(js, toastMsg);
  js += "\"";

  if (strcmp(scrStr, "home") == 0) {
    js += ",\"sel\":";
    js += String(homeIndex);
    js += ",\"cats\":[";
    uint16_t perCat[MAX_CATEGORIES]{};
    uint16_t totalDue = 0;
    _storage->computeCategoryDueCounts(today, perCat, totalDue);

    // Index 0: All categories
    js += "{\"n\":\"Tất cả\",\"due\":";
    js += String(totalDue);
    js += ",\"tot\":";
    js += String(_storage->getCategoryTotalCountByIdx(-1));
    js += "}";

    size_t catCnt = _storage->getCategoryCount();
    for (size_t i = 0; i < catCnt; ++i) {
      js += ",{\"n\":\"";
      appendJsonEscaped(js, _storage->getCategoryName(i));
      js += "\",\"due\":";
      js += String((i < MAX_CATEGORIES) ? perCat[i] : 0);
      js += ",\"tot\":";
      js += String(_storage->getCategoryTotalCountByIdx(static_cast<int8_t>(i)));
      js += "}";
    }
    js += "]";
  } else if (strcmp(scrStr, "front") == 0 || strcmp(scrStr, "back") == 0 || strcmp(scrStr, "example") == 0) {
    const VocabCard& card = srs.getCurrentCard();
    const CardProgress& prog = srs.getCurrentProgress();
    js += ",\"id\":";
    js += String(card.id);
    js += ",\"hz\":\"";
    appendJsonEscaped(js, card.hanzi);
    js += "\",\"py\":\"";
    appendJsonEscaped(js, card.pinyin);
    js += "\",\"hint\":";
    js += (showPinyinHint ? "true" : "false");
    js += ",\"mn\":\"";
    appendJsonEscaped(js, card.meaning);
    js += "\",\"ex_zh\":\"";
    appendJsonEscaped(js, card.exampleZh);
    js += "\",\"ex_vi\":\"";
    appendJsonEscaped(js, card.exampleVi);
    js += "\",\"good_d\":";
    js += String(srs.previewInterval(prog, GRADE_GOOD));
    js += ",\"hard_d\":";
    js += String(srs.previewInterval(prog, GRADE_HARD));
    js += ",\"easy_d\":";
    js += String(srs.previewInterval(prog, GRADE_EASY));
    js += ",\"auto_tts\":";
    js += (autoTts ? "true" : "false");
  }
  js += "}";

  sendPacket(LILY_PKT_STATE, js.c_str(), js.length());

  if (strcmp(scrStr, "front") == 0 || strcmp(scrStr, "back") == 0 || strcmp(scrStr, "example") == 0) {
    const VocabCard& card = srs.getCurrentCard();
    if (card.id != _lastSentBmpCardId) {
      sendHanziBitmap(card);
    }
  }
}
