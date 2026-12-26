#include "WebPortal.h"
#include "PinConfig.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <LittleFS.h>

WebPortal::WebPortal()
  : _server(80),
    _storage(nullptr),
    _timeMgr(nullptr),
    _ui(nullptr),
    _active(false),
    _isStaMode(false),
    _vocabChanged(false),
    _uploadOk(false) {}

String WebPortal::htmlEscape(const char* input) {
  if (input == nullptr) return "";
  String out;
  while (*input != '\0') {
    char c = *input++;
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

void WebPortal::refreshScreen() {
  if (_ui == nullptr) return;
  const char* modeTitle = _isStaMode ? "Chế độ: Wi-Fi STA" : "Chế độ: Phát Wi-Fi (AP)";
  _ui->showWebSync(modeTitle, _activeSsid.c_str(), _activeIp.c_str(), _lastStatus.c_str());
  _ui->loop();
}

void WebPortal::start(StorageManager* storage, TimeManager* timeMgr, DisplayUI* ui) {
  _storage = storage;
  _timeMgr = timeMgr;
  _ui = ui;
  _active = true;
  _isStaMode = false;
  _vocabChanged = false;

  const AppConfig& cfg = _storage->getConfig();
  bool connected = false;

  if (strlen(cfg.wifiSsid) > 0) {
    _activeSsid = cfg.wifiSsid;
    _activeIp = "...";
    _lastStatus = "Đang kết nối Wi-Fi...";
    _isStaMode = true;
    refreshScreen();

    WiFi.mode(WIFI_STA);
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);

    uint32_t startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < 10000) {
      if (_ui != nullptr) _ui->loop();
      delay(16);
    }

    if (WiFi.status() == WL_CONNECTED) {
      connected = true;
      _activeIp = WiFi.localIP().toString();
      _lastStatus = "Bấm [R] để đồng bộ LAN";
      Serial.printf("[WebPortal] STA OK: %s\n", _activeIp.c_str());
    }
  }

  if (!connected) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP);
    WiFi.softAP(SOFTAP_SSID, SOFTAP_PASS);
    _isStaMode = false;
    _activeSsid = String(SOFTAP_SSID) + " (MK:" + SOFTAP_PASS + ")";
    _activeIp = WiFi.softAPIP().toString();
    _lastStatus = "Mở trình duyệt để cấu hình";
    Serial.printf("[WebPortal] SoftAP OK: %s\n", _activeIp.c_str());
  }

  setupRoutes();
  _server.begin();
  refreshScreen();
}

void WebPortal::stop() {
  if (!_active) return;
  _server.stop();
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  _active = false;
  _isStaMode = false;
  Serial.println("[WebPortal] Da tat Wi-Fi.");
}

void WebPortal::handleClient() {
  if (_active) {
    _server.handleClient();
  }
}

String WebPortal::buildDashboardHtml() const {
  const AppConfig& cfg = _storage->getConfig();
  String html;
  html.reserve(2400);
  html += F(
    "<!DOCTYPE html><html lang='vi'><head><meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Flashcard S3 Portal</title>"
    "<style>"
    "body{font-family:system-ui,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:16px}"
    ".wrap{max-width:560px;margin:auto}.card{background:#1e293b;border-radius:10px;padding:16px;margin-bottom:14px}"
    "h1{font-size:20px;color:#38bdf8;margin:0 0 8px}h2{font-size:16px;margin:0 0 10px;color:#f8fafc}"
    "label{display:block;font-size:13px;margin:8px 0 4px;color:#94a3b8}"
    "input{width:100%;box-sizing:border-box;padding:9px;border-radius:6px;border:1px solid #334155;background:#0f172a;color:#fff}"
    "button,.btn{display:inline-block;margin-top:10px;padding:9px 14px;border:none;border-radius:6px;background:#0284c7;color:#fff;font-weight:600;cursor:pointer;text-decoration:none;font-size:14px}"
    ".btn-g{background:#16a34a}.btn-s{background:#475569}.msg{padding:10px;border-radius:6px;background:#0c4a6e;margin-bottom:12px;font-size:14px}"
    "</style></head><body><div class='wrap'>"
    "<h1>LILYGO T-Display-S3 Flashcard</h1>"
  );

  if (_lastStatus.length() > 0) {
    html += "<div class='msg'>Trạng thái: " + htmlEscape(_lastStatus.c_str()) + "</div>";
  }

  html += "<div class='card'><h2>Thông tin thiết bị</h2>";
  html += "<div>Tổng số thẻ trong PSRAM: <b>" + String(_storage->getCardCount()) + "</b></div>";
  html += "<div>Ngày hệ thống: <b>" + _timeMgr->getFormattedDate() + "</b></div>";
  html += "</div>";

  html += "<div class='card'><h2>Cấu hình Wi-Fi & LAN Server</h2>"
          "<form method='POST' action='/api/config'>"
          "<label>Wi-Fi SSID</label><input name='ssid' value='" + htmlEscape(cfg.wifiSsid) + "' placeholder='Ten Wi-Fi'>"
          "<label>Mật khẩu Wi-Fi</label><input name='pass' type='password' value='" + htmlEscape(cfg.wifiPass) + "'>"
          "<label>URL LAN Server (server/app.py)</label><input name='serverUrl' value='" + htmlEscape(cfg.serverUrl) + "' placeholder='http://192.168.1.10:5000'>"
          "<button type='submit'>Lưu cấu hình</button></form></div>";

  html += F(
    "<div class='card'><h2>Đồng bộ với LAN Server</h2>"
    "<form style='display:inline' method='POST' action='/api/sync-vocab'><button class='btn-g' type='submit'>Tải vocab.txt từ LAN</button></form> "
    "<form style='display:inline' method='POST' action='/api/backup-progress'><button type='submit'>Sao lưu progress.bin lên LAN</button></form>"
    "</div>"
    "<div class='card'><h2>Upload / Backup thủ công</h2>"
    "<form method='POST' action='/api/upload-vocab' enctype='multipart/form-data'>"
    "<label>Chọn file vocab.txt (UTF-8)</label><input type='file' name='vocab' accept='.txt' required>"
    "<button class='btn-g' type='submit'>Nạp vocab.txt</button></form>"
    "<a class='btn btn-s' href='/api/download-progress'>Tải progress.bin về máy</a>"
    "</div></div></body></html>"
  );
  return html;
}

void WebPortal::setupRoutes() {
  _server.on("/", HTTP_GET, [this]() {
    _server.send(200, "text/html; charset=utf-8", buildDashboardHtml());
  });

  _server.on("/api/config", HTTP_POST, [this]() {
    AppConfig cfg = _storage->getConfig();
    if (_server.hasArg("ssid")) {
      strlcpy(cfg.wifiSsid, _server.arg("ssid").c_str(), sizeof(cfg.wifiSsid));
    }
    if (_server.hasArg("pass")) {
      strlcpy(cfg.wifiPass, _server.arg("pass").c_str(), sizeof(cfg.wifiPass));
    }
    if (_server.hasArg("serverUrl")) {
      String u = _server.arg("serverUrl");
      u.trim();
      while (u.endsWith("/")) u.remove(u.length() - 1);
      strlcpy(cfg.serverUrl, u.c_str(), sizeof(cfg.serverUrl));
    }
    _storage->setConfig(cfg);
    _lastStatus = "Đã lưu cấu hình Wi-Fi & Server!";
    refreshScreen();
    _server.sendHeader("Location", "/");
    _server.send(303);
  });

  _server.on("/api/sync-vocab", HTTP_POST, [this]() {
    pullVocabFromServer();
    _server.sendHeader("Location", "/");
    _server.send(303);
  });

  _server.on("/api/backup-progress", HTTP_POST, [this]() {
    pushBackupToServer();
    _server.sendHeader("Location", "/");
    _server.send(303);
  });

  _server.on("/api/download-progress", HTTP_GET, [this]() {
    _storage->flushProgressIfDirty(true);
    if (!LittleFS.exists(PROGRESS_FILE_PATH) && _storage->getCardCount() > 0) {
      _storage->saveProgressAtomic();
    }
    if (!LittleFS.exists(PROGRESS_FILE_PATH)) {
      _server.send(404, "text/plain; charset=utf-8", "Chua co progress.bin");
      return;
    }
    File f = LittleFS.open(PROGRESS_FILE_PATH, FILE_READ);
    if (!f) {
      _server.send(500, "text/plain; charset=utf-8", "Loi mo progress.bin");
      return;
    }
    _server.sendHeader("Content-Disposition", "attachment; filename=\"progress.bin\"");
    _server.streamFile(f, "application/octet-stream");
    f.close();
  });

  _server.on(
    "/api/upload-vocab",
    HTTP_POST,
    [this]() {
      if (_uploadOk && _storage->replaceVocabFromTempFile()) {
        _vocabChanged = true;
        _lastStatus = "Đã upload từ vựng!";
      } else {
        LittleFS.remove(VOCAB_TMP_PATH);
        _lastStatus = "Lỗi đồng bộ từ vựng";
      }
      refreshScreen();
      _server.sendHeader("Location", "/");
      _server.send(303);
    },
    [this]() {
      HTTPUpload& upload = _server.upload();
      static File uploadFile;
      if (upload.status == UPLOAD_FILE_START) {
        _uploadOk = true;
        if (LittleFS.exists(VOCAB_TMP_PATH)) LittleFS.remove(VOCAB_TMP_PATH);
        uploadFile = LittleFS.open(VOCAB_TMP_PATH, FILE_WRITE);
        if (!uploadFile) _uploadOk = false;
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (uploadFile) {
          if (uploadFile.write(upload.buf, upload.currentSize) != upload.currentSize) {
            _uploadOk = false;
          }
        }
      } else if (upload.status == UPLOAD_FILE_END) {
        if (uploadFile) {
          uploadFile.flush();
          uploadFile.close();
        }
      } else if (upload.status == UPLOAD_FILE_ABORTED) {
        if (uploadFile) uploadFile.close();
        LittleFS.remove(VOCAB_TMP_PATH);
        _uploadOk = false;
      }
    }
  );
}

bool WebPortal::pullVocabFromServer() {
  if (!_isStaMode || WiFi.status() != WL_CONNECTED) {
    _lastStatus = "Lỗi: Chưa kết nối Wi-Fi STA";
    refreshScreen();
    return false;
  }
  const char* baseUrl = _storage->getConfig().serverUrl;
  if (strlen(baseUrl) == 0) {
    _lastStatus = "Lỗi: Chưa đặt URL Server";
    refreshScreen();
    return false;
  }

  _lastStatus = "Đang tải từ vựng...";
  refreshScreen();

  String url = String(baseUrl) + "/api/vocab";
  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(url)) {
    _lastStatus = "Lỗi đồng bộ từ vựng";
    refreshScreen();
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    _lastStatus = "Lỗi đồng bộ từ vựng";
    refreshScreen();
    return false;
  }

  if (LittleFS.exists(VOCAB_TMP_PATH)) {
    LittleFS.remove(VOCAB_TMP_PATH);
  }
  File tmp = LittleFS.open(VOCAB_TMP_PATH, FILE_WRITE);
  if (!tmp) {
    http.end();
    _lastStatus = "Lỗi đồng bộ từ vựng";
    refreshScreen();
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  int remaining = http.getSize();
  uint8_t buf[2048];
  uint32_t lastRxMs = millis();
  uint32_t lastUiMs = millis();
  while (http.connected() && (remaining > 0 || remaining == -1)) {
    size_t avail = stream->available();
    if (avail > 0) {
      size_t toRead = (avail > sizeof(buf)) ? sizeof(buf) : avail;
      int rd = stream->readBytes(buf, toRead);
      if (rd > 0) {
        tmp.write(buf, rd);
        if (remaining > 0) remaining -= rd;
        lastRxMs = millis();
      }
      if (_ui != nullptr && millis() - lastUiMs >= 16) {
        _ui->loop();
        lastUiMs = millis();
      }
    } else {
      if (remaining == -1 && (!stream->connected() || millis() - lastRxMs > 2000)) {
        break;
      }
      if (millis() - lastRxMs > 8000) {
        break;
      }
      if (_ui != nullptr && millis() - lastUiMs >= 16) {
        _ui->loop();
        lastUiMs = millis();
      }
      delay(2);
    }
  }
  tmp.flush();
  tmp.close();
  http.end();

  if (!_storage->replaceVocabFromTempFile()) {
    _lastStatus = "Lỗi đồng bộ từ vựng";
    refreshScreen();
    return false;
  }

  _vocabChanged = true;
  _lastStatus = "Đã tải từ vựng mới!";
  refreshScreen();
  return true;
}

bool WebPortal::pushBackupToServer() {
  if (!_isStaMode || WiFi.status() != WL_CONNECTED) {
    _lastStatus = "Lỗi: Chưa kết nối Wi-Fi STA";
    refreshScreen();
    return false;
  }
  const char* baseUrl = _storage->getConfig().serverUrl;
  if (strlen(baseUrl) == 0) {
    _lastStatus = "Lỗi: Chưa đặt URL Server";
    refreshScreen();
    return false;
  }

  _storage->flushProgressIfDirty(true);
  if (!LittleFS.exists(PROGRESS_FILE_PATH) && _storage->getCardCount() > 0) {
    _storage->saveProgressAtomic();
  }
  if (!LittleFS.exists(PROGRESS_FILE_PATH)) {
    _lastStatus = "Lỗi sao lưu tiến độ";
    refreshScreen();
    return false;
  }

  _lastStatus = "Đang sao lưu tiến độ...";
  refreshScreen();

  File f = LittleFS.open(PROGRESS_FILE_PATH, FILE_READ);
  if (!f) {
    _lastStatus = "Lỗi sao lưu tiến độ";
    refreshScreen();
    return false;
  }

  size_t len = f.size();
  uint8_t* payload = psramFound()
                       ? static_cast<uint8_t*>(ps_malloc(len > 0 ? len : 1))
                       : static_cast<uint8_t*>(malloc(len > 0 ? len : 1));
  if (payload == nullptr) {
    f.close();
    _lastStatus = "Lỗi sao lưu tiến độ";
    refreshScreen();
    return false;
  }
  size_t readBytes = f.read(payload, len);
  f.close();

  String url = String(baseUrl) + "/api/backup";
  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(url)) {
    free(payload);
    _lastStatus = "Lỗi sao lưu tiến độ";
    refreshScreen();
    return false;
  }

  http.addHeader("Content-Type", "application/octet-stream");
  int code = http.POST(payload, readBytes);
  http.end();
  free(payload);

  if (code >= 200 && code < 300) {
    _lastStatus = "Đồng bộ thành công!";
    refreshScreen();
    return true;
  }

  _lastStatus = "Lỗi sao lưu tiến độ";
  refreshScreen();
  return false;
}

bool WebPortal::syncWithLanServer() {
  if (!_isStaMode || WiFi.status() != WL_CONNECTED) {
    _lastStatus = "Lỗi: Chưa kết nối Wi-Fi STA";
    refreshScreen();
    return false;
  }
  if (strlen(_storage->getConfig().serverUrl) == 0) {
    _lastStatus = "Lỗi: Chưa đặt URL Server";
    refreshScreen();
    return false;
  }

  _lastStatus = "Đang đồng bộ NTP...";
  refreshScreen();
  _timeMgr->syncNTP(5000);

  bool vocabOk = pullVocabFromServer();
  bool backupOk = pushBackupToServer();

  if (vocabOk && backupOk) {
    _lastStatus = "Đồng bộ thành công!";
    refreshScreen();
    return true;
  }
  return false;
}
