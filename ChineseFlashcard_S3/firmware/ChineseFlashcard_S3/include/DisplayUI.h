#ifndef DISPLAY_UI_H
#define DISPLAY_UI_H

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <lvgl.h>
#include "PinConfig.h"
#include "StorageManager.h"

enum CardAnim : uint8_t {
  CARD_ANIM_NONE = 0,
  CARD_ANIM_NEXT,
  CARD_ANIM_RETRY,
  CARD_ANIM_HINT
};

class DisplayUI {
public:
  DisplayUI();
  ~DisplayUI();

  bool begin();
  uint32_t loop();
  bool isAnimating() const { return lv_anim_count_running() > 0; }

  void setBrightness(uint8_t percent);
  void setFlipped(bool flipped);
  bool isFlipped() const { return _flipped; }
  void displayOff();

  uint16_t readBatteryMilliVolts() const;
  uint8_t  readBatteryPercent() const;
  bool     isUsbHostConnected() const;
  bool     isUsbPowered() const;
  void     refreshBatteryIndicator();

  void setSessionProgress(uint16_t permille);
  void flashGradeFeedback(uint8_t grade);
  void showMasteredToast(uint16_t intervalDays);
  void prepareHomeCache(const StorageManager& storage, uint32_t today);

  void showSplash(const char* title, const char* subtitle);
  void showNoVocabError();
  void showHome(uint8_t selectedIndex, const StorageManager& storage, uint32_t today, uint16_t reviewedToday);
  void showFront(const VocabCard& card, bool showPinyinHint, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory, CardAnim anim = CARD_ANIM_NONE);
  void showBack(const VocabCard& card, uint16_t goodDays, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory, bool animateFlip = true);
  void showExampleDetail(const VocabCard& card, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory);
  void showDone(uint16_t reviewedToday, uint16_t newToday, uint16_t masteredCount, uint16_t totalCards, const char* activeCategory);
  void showWebSync(const char* modeTitle, const char* ssid, const char* ipAddr, const char* statusMsg);
  void showLinkScreen(const char* title, const char* ssid, const char* ipAddr, const char* statusMsg, bool connected);
  void showSettings(uint8_t selectedIndex, const AppConfig& cfg, bool confirmReset);

private:
  Arduino_DataBus* _bus;
  Arduino_GFX*     _gfx;

  lv_disp_draw_buf_t _drawBuf;
  lv_disp_drv_t      _dispDrv;
  lv_color_t*        _buf1;
  uint8_t            _blLevel;
  bool               _flipped;

  // Cache trang thai UI & Pin
  lv_obj_t* _activePanel;
  uint16_t  _batMv;
  bool      _batInitialized;
  int8_t    _lastBatPct;
  uint16_t  _lastBatPctMv;
  char      _lastBatText[12];
  uint32_t  _lastBatColor;
  int16_t   _lastHomeStart;
  int16_t   _lastHomeSelRow;
  int16_t   _lastHomeIdx;
  int16_t   _lastSetStart;
  int16_t   _lastSetSelRow;
  bool      _homeCacheValid;
  uint16_t  _homeTotalDueCache;
  uint16_t  _homeDueCache[MAX_CATEGORIES];
  bool      _toastVisible;
  uint32_t  _toastHideAtMs;

  // Cac thanh phan UI
  lv_obj_t* _lblTopLeft;
  lv_obj_t* _lblTopCenter;
  lv_obj_t* _lblTopBat;
  lv_obj_t* _progressBar;
  lv_obj_t* _botAccent;
  lv_obj_t* _lblBotLeft;
  lv_obj_t* _lblBotRight;
  lv_obj_t* _toastBox;
  lv_obj_t* _toastLbl;

  lv_obj_t* _panelSplash;
  lv_obj_t* _lblSplashTitle;
  lv_obj_t* _lblSplashSub;

  lv_obj_t* _panelHome;
  lv_obj_t* _homeSummaryCard;
  lv_obj_t* _lblHomeTitle;
  lv_obj_t* _lblHomeDeckName;
  lv_obj_t* _lblHomeDeckInfo;
  lv_obj_t* _lblHomeToday;
  lv_obj_t* _homeSelBar;
  lv_obj_t* _homeScrollThumb;
  lv_obj_t* _rowHome[4];
  lv_obj_t* _lblHomeItem[4];
  lv_obj_t* _lblHomeBadge[4];

  lv_obj_t* _panelStudy;
  lv_obj_t* _cardBox;
  lv_obj_t* _lblHanzi;
  lv_obj_t* _lblPinyin;
  lv_obj_t* _lblMeaning;
  lv_obj_t* _lblExample;

  lv_obj_t* _panelExample;
  lv_obj_t* _lblExHeader;
  lv_obj_t* _lblExMeaning;
  lv_obj_t* _lblExBody;

  lv_obj_t* _panelDone;
  lv_obj_t* _lblDoneTitle;
  lv_obj_t* _lblDoneStats;

  lv_obj_t* _panelWeb;
  lv_obj_t* _lblWebTitle;
  lv_obj_t* _lblWebInfo;
  lv_obj_t* _lblWebStatus;

  lv_obj_t* _panelSettings;
  lv_obj_t* _lblSetTitle;
  lv_obj_t* _setSelBar;
  lv_obj_t* _rowSet[4];
  lv_obj_t* _lblSet[4];

  void initBacklight();
  void buildWidgets();
  void setActivePanel(lv_obj_t* panel);
  void updateTopCounts(uint16_t dueLeft, uint16_t newLeft, const char* centerLabel);
  void formatInterval(uint16_t days, char* out, size_t outSize) const;
  uint16_t sampleBatteryMilliVolts(uint8_t samples) const;
  uint8_t mvToLipo500Percent(uint16_t mv) const;
  void setLabelTextIfChanged(lv_obj_t* lbl, const char* text);
  void animateCoord(lv_obj_t* obj, lv_anim_exec_xcb_t execCb, int32_t from, int32_t to, uint16_t durationMs);

  static void dispFlushCb(lv_disp_drv_t* disp, const lv_area_t* area, lv_color_t* color_p);
  static DisplayUI* _instance;
};

#endif // DISPLAY_UI_H
