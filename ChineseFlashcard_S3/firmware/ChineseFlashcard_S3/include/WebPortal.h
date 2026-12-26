#ifndef WEB_PORTAL_H
#define WEB_PORTAL_H

#include <Arduino.h>
#include <WebServer.h>
#include "StorageManager.h"
#include "TimeManager.h"
#include "DisplayUI.h"

class WebPortal {
public:
  WebPortal();

  void start(StorageManager* storage, TimeManager* timeMgr, DisplayUI* ui);
  void stop();
  void handleClient();

  bool syncWithLanServer();
  bool isActive() const { return _active; }
  bool didVocabChange() const { return _vocabChanged; }
  void clearVocabChanged() { _vocabChanged = false; }

private:
  WebServer       _server;
  StorageManager* _storage;
  TimeManager*    _timeMgr;
  DisplayUI*      _ui;
  bool            _active;
  bool            _isStaMode;
  bool            _vocabChanged;
  String          _activeSsid;
  String          _activeIp;
  String          _lastStatus;
  bool            _uploadOk;

  void setupRoutes();
  void refreshScreen();
  bool pullVocabFromServer();
  bool pushBackupToServer();
  String buildDashboardHtml() const;
  static String htmlEscape(const char* input);
};

#endif // WEB_PORTAL_H
