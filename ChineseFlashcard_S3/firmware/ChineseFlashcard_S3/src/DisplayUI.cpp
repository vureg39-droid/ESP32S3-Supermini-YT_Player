#include "DisplayUI.h"
#include <esp_heap_caps.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if ARDUINO_USB_MODE && (CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3)
#include <HWCDC.h>
#endif

extern "C" {
  LV_FONT_DECLARE(font_hanzi_48);
  LV_FONT_DECLARE(font_ui_18);
}

DisplayUI* DisplayUI::_instance = nullptr;

namespace {
  // Bang mau Dark Slate hien dai, do tuong phan cao
  constexpr uint32_t COL_BG          = 0x090E1A;
  constexpr uint32_t COL_BAR_TOP     = 0x0F172A;
  constexpr uint32_t COL_BAR_BOT     = 0x111827;
  constexpr uint32_t COL_CARD_BG     = 0x131F38;
  constexpr uint32_t COL_CARD_BORDER = 0x243B61;
  constexpr uint32_t COL_TEXT_MAIN   = 0xF8FAFC;
  constexpr uint32_t COL_TEXT_SUB    = 0xCBD5E1;
  constexpr uint32_t COL_TEXT_MUTED  = 0x94A3B8;
  constexpr uint32_t COL_ACCENT_CYAN = 0x38BDF8;
  constexpr uint32_t COL_ACCENT_GRN  = 0x4ADE80;
  constexpr uint32_t COL_ACCENT_YEL  = 0xFACC15;
  constexpr uint32_t COL_ACCENT_WARM = 0xFDE68A;
  constexpr uint32_t COL_ACCENT_RED  = 0xF87171;
  constexpr uint32_t COL_SEL_BG      = 0x1D4ED8;
  constexpr uint32_t COL_SEL_BORDER  = 0x60A5FA;

  constexpr int16_t TOP_BAR_H        = 23;
  constexpr int16_t PROG_BAR_H       = 2;
  constexpr int16_t CENTER_Y         = TOP_BAR_H + PROG_BAR_H; // 25
  constexpr int16_t BOT_BAR_H        = 26;
  constexpr int16_t CENTER_H         = SCREEN_H - CENTER_Y - BOT_BAR_H; // 119
  constexpr int16_t CARD_X           = 6;
  constexpr int16_t CARD_Y           = 2;
  constexpr int16_t CARD_W           = SCREEN_W - 12; // 308
  constexpr int16_t CARD_H           = CENTER_H - 4; // 115
  constexpr int16_t CARD_INNER_X     = 6;
  constexpr int16_t CARD_INNER_W     = CARD_W - 12; // 296
  constexpr int16_t LIST_ROW_Y0      = 24;
  constexpr int16_t LIST_ROW_STEP    = 23;
  constexpr int16_t HOME_ROW_Y0      = 4;
  constexpr int16_t HOME_ROW_STEP    = 27;
  constexpr int16_t HOME_SCROLL_Y    = 6;
  constexpr int16_t HOME_SCROLL_H    = 106;

  void animSetX(void* obj, int32_t v) {
    lv_obj_set_x(static_cast<lv_obj_t*>(obj), static_cast<lv_coord_t>(v));
  }

  void animSetY(void* obj, int32_t v) {
    lv_obj_set_y(static_cast<lv_obj_t*>(obj), static_cast<lv_coord_t>(v));
  }

  void animSetW(void* obj, int32_t v) {
    lv_obj_set_width(static_cast<lv_obj_t*>(obj), static_cast<lv_coord_t>(v));
  }
}

DisplayUI::DisplayUI()
  : _bus(nullptr),
    _gfx(nullptr),
    _buf1(nullptr),
    _blLevel(0),
    _flipped(false),
    _activePanel(nullptr),
    _batMv(0),
    _batInitialized(false),
    _lastBatPct(-1),
    _lastBatPctMv(0),
    _lastBatColor(0),
    _lastHomeStart(-1),
    _lastHomeSelRow(-1),
    _lastHomeIdx(-1),
    _lastSetStart(-1),
    _lastSetSelRow(-1),
    _homeCacheValid(false),
    _homeTotalDueCache(0),
    _toastVisible(false),
    _toastHideAtMs(0),
    _lblTopLeft(nullptr),
    _lblTopCenter(nullptr),
    _lblTopBat(nullptr),
    _progressBar(nullptr),
    _botAccent(nullptr),
    _lblBotLeft(nullptr),
    _lblBotRight(nullptr),
    _toastBox(nullptr),
    _toastLbl(nullptr),
    _panelSplash(nullptr),
    _lblSplashTitle(nullptr),
    _lblSplashSub(nullptr),
    _panelHome(nullptr),
    _homeSummaryCard(nullptr),
    _lblHomeTitle(nullptr),
    _lblHomeDeckName(nullptr),
    _lblHomeDeckInfo(nullptr),
    _lblHomeToday(nullptr),
    _homeSelBar(nullptr),
    _homeScrollThumb(nullptr),
    _panelStudy(nullptr),
    _cardBox(nullptr),
    _lblHanzi(nullptr),
    _lblPinyin(nullptr),
    _lblMeaning(nullptr),
    _lblExample(nullptr),
    _panelExample(nullptr),
    _lblExHeader(nullptr),
    _lblExMeaning(nullptr),
    _lblExBody(nullptr),
    _panelDone(nullptr),
    _lblDoneTitle(nullptr),
    _lblDoneStats(nullptr),
    _panelWeb(nullptr),
    _lblWebTitle(nullptr),
    _lblWebInfo(nullptr),
    _lblWebStatus(nullptr),
    _panelSettings(nullptr),
    _lblSetTitle(nullptr),
    _setSelBar(nullptr) {
  _lastBatText[0] = '\0';
  memset(_homeDueCache, 0, sizeof(_homeDueCache));
  for (int i = 0; i < 4; ++i) {
    _rowHome[i] = nullptr;
    _lblHomeItem[i] = nullptr;
    _lblHomeBadge[i] = nullptr;
    _rowSet[i] = nullptr;
    _lblSet[i] = nullptr;
  }
}

DisplayUI::~DisplayUI() {
  if (_buf1 != nullptr) {
    free(_buf1);
    _buf1 = nullptr;
  }
}

void DisplayUI::initBacklight() {
  pinMode(PIN_LCD_BL, OUTPUT);
  digitalWrite(PIN_LCD_BL, LOW);
  delay(4); // Reset IC dieu khien den nen AW9364 ve trang thai tat
  _blLevel = 0;
  setBrightness(DEFAULT_BRIGHTNESS);
}

void DisplayUI::setBrightness(uint8_t percent) {
  constexpr uint8_t BL_STEPS = 16;

  if (percent == 0) {
    digitalWrite(PIN_LCD_BL, LOW);
    delay(4); // Giu LOW > 2.5ms de tat han den nen
    _blLevel = 0;
    return;
  }

  if (percent > 100) percent = 100;
  uint8_t targetLevel = static_cast<uint8_t>((static_cast<uint16_t>(percent) * BL_STEPS + 50U) / 100U);
  if (targetLevel < 1) targetLevel = 1;
  if (targetLevel > BL_STEPS) targetLevel = BL_STEPS;

  if (targetLevel == _blLevel) {
    return;
  }

  if (_blLevel == 0) {
    digitalWrite(PIN_LCD_BL, HIGH);
    delayMicroseconds(30); // Bat AW9364 o muc toi da (step 16)
    _blLevel = BL_STEPS;
  }

  int fromStep = BL_STEPS - _blLevel;
  int toStep = BL_STEPS - targetLevel;
  int pulses = (BL_STEPS + toStep - fromStep) % BL_STEPS;

  if (pulses > 0) {
    noInterrupts();
    for (int i = 0; i < pulses; ++i) {
      digitalWrite(PIN_LCD_BL, LOW);
      delayMicroseconds(2);
      digitalWrite(PIN_LCD_BL, HIGH);
      delayMicroseconds(2);
    }
    interrupts();
  }
  _blLevel = targetLevel;
}

void DisplayUI::setFlipped(bool flipped) {
  if (_flipped == flipped) {
    return;
  }
  _flipped = flipped;
  if (_gfx != nullptr) {
    const uint8_t rot = _flipped ? static_cast<uint8_t>((LCD_ROTATION + 2) % 4) : LCD_ROTATION;
    _gfx->setRotation(rot);
  }
  lv_obj_t* scr = lv_scr_act();
  if (scr != nullptr) {
    lv_obj_invalidate(scr);
  }
}

void DisplayUI::displayOff() {
  setBrightness(0);
  if (_gfx != nullptr) {
    _gfx->displayOff();
  }
}

void DisplayUI::dispFlushCb(lv_disp_drv_t* disp, const lv_area_t* area, lv_color_t* color_p) {
  if (_instance != nullptr && _instance->_gfx != nullptr) {
    uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);
#if (LV_COLOR_16_SWAP != 0)
    _instance->_gfx->draw16bitBeRGBBitmap(area->x1, area->y1, reinterpret_cast<uint16_t*>(&color_p->full), w, h);
#else
    _instance->_gfx->draw16bitRGBBitmap(area->x1, area->y1, reinterpret_cast<uint16_t*>(&color_p->full), w, h);
#endif
  }
  lv_disp_flush_ready(disp);
}

bool DisplayUI::begin() {
  _instance = this;
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_BAT_VOLT, ADC_11db);

  _bus = new Arduino_ESP32PAR8Q(
    PIN_LCD_DC, PIN_LCD_CS, PIN_LCD_WR, PIN_LCD_RD,
    PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3,
    PIN_LCD_D4, PIN_LCD_D5, PIN_LCD_D6, PIN_LCD_D7
  );

  _gfx = new Arduino_ST7789(
    _bus,
    PIN_LCD_RST,
    LCD_ROTATION,
    true,
    LCD_NATIVE_W,
    LCD_NATIVE_H,
    LCD_COL_OFFSET,
    LCD_ROW_OFFSET,
    LCD_COL_OFFSET,
    LCD_ROW_OFFSET
  );

  if (!_gfx->begin()) {
    Serial.println("[Display] Loi khoi tao ST7789!");
    return false;
  }
  _gfx->fillScreen(0x0000);
  initBacklight();

  lv_init();

  // Dung 1 bo dem SRAM noi bo lon (68 dong) de giam so lan flush va dat 60 FPS muot ma
  const size_t bufPixels = SCREEN_W * 68;
  const size_t bufBytes = bufPixels * sizeof(lv_color_t);
  _buf1 = static_cast<lv_color_t*>(heap_caps_malloc(bufBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (_buf1 == nullptr) {
    _buf1 = static_cast<lv_color_t*>(malloc(bufBytes));
  }

  lv_disp_draw_buf_init(&_drawBuf, _buf1, nullptr, bufPixels);
  lv_disp_drv_init(&_dispDrv);
  _dispDrv.hor_res = SCREEN_W;
  _dispDrv.ver_res = SCREEN_H;
  _dispDrv.flush_cb = dispFlushCb;
  _dispDrv.draw_buf = &_drawBuf;
  lv_disp_drv_register(&_dispDrv);

  buildWidgets();
  refreshBatteryIndicator();
  Serial.printf("[Power] USB_Host=%d, Vbat=%umV (%u%%)\n",
                isUsbHostConnected() ? 1 : 0,
                static_cast<unsigned>(_batMv),
                static_cast<unsigned>(mvToLipo500Percent(_batMv)));
  return true;
}

uint32_t DisplayUI::loop() {
  if (_toastVisible && static_cast<int32_t>(millis() - _toastHideAtMs) >= 0) {
    if (_toastBox != nullptr) {
      lv_anim_del(_toastBox, animSetY);
      lv_obj_add_flag(_toastBox, LV_OBJ_FLAG_HIDDEN);
    }
    _toastVisible = false;
  }
  return lv_timer_handler();
}

void DisplayUI::setLabelTextIfChanged(lv_obj_t* lbl, const char* text) {
  const char* safeText = (text != nullptr) ? text : "";
  const char* cur = lv_label_get_text(lbl);
  if (cur != nullptr && strcmp(cur, safeText) == 0) {
    return;
  }
  lv_label_set_text(lbl, safeText);
}

void DisplayUI::animateCoord(lv_obj_t* obj, lv_anim_exec_xcb_t execCb, int32_t from, int32_t to, uint16_t durationMs) {
  lv_anim_del(obj, execCb);
  if (from == to || durationMs == 0) {
    execCb(obj, to);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, obj);
  lv_anim_set_exec_cb(&a, execCb);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_time(&a, durationMs);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

void DisplayUI::buildWidgets() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Thanh trang thai tren (23px)
  lv_obj_t* topBar = lv_obj_create(scr);
  lv_obj_set_size(topBar, SCREEN_W, TOP_BAR_H);
  lv_obj_set_pos(topBar, 0, 0);
  lv_obj_set_style_bg_color(topBar, lv_color_hex(COL_BAR_TOP), 0);
  lv_obj_set_style_bg_opa(topBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(topBar, 0, 0);
  lv_obj_set_style_radius(topBar, 0, 0);
  lv_obj_set_style_pad_all(topBar, 0, 0);
  lv_obj_clear_flag(topBar, LV_OBJ_FLAG_SCROLLABLE);

  _lblTopLeft = lv_label_create(topBar);
  lv_obj_set_style_text_font(_lblTopLeft, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblTopLeft, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_align(_lblTopLeft, LV_ALIGN_LEFT_MID, 8, 0);

  _lblTopCenter = lv_label_create(topBar);
  lv_obj_set_style_text_font(_lblTopCenter, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblTopCenter, lv_color_hex(COL_TEXT_MUTED), 0);
  lv_obj_set_width(_lblTopCenter, 108);
  lv_label_set_long_mode(_lblTopCenter, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(_lblTopCenter, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblTopCenter, LV_ALIGN_CENTER, 28, 0);

  _lblTopBat = lv_label_create(topBar);
  lv_obj_set_style_text_font(_lblTopBat, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblTopBat, lv_color_hex(COL_ACCENT_GRN), 0);
  lv_obj_align(_lblTopBat, LV_ALIGN_RIGHT_MID, -8, 0);

  // Thanh tien do phien hoc (2px)
  _progressBar = lv_bar_create(scr);
  lv_obj_set_size(_progressBar, SCREEN_W, PROG_BAR_H);
  lv_obj_set_pos(_progressBar, 0, TOP_BAR_H);
  lv_bar_set_range(_progressBar, 0, 1000);
  lv_bar_set_value(_progressBar, 0, LV_ANIM_OFF);
  lv_obj_set_style_radius(_progressBar, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(_progressBar, lv_color_hex(COL_BAR_BOT), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(_progressBar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(_progressBar, 0, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(_progressBar, lv_color_hex(COL_ACCENT_CYAN), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(_progressBar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_anim_time(_progressBar, 220, 0);

  // Thanh huong dan nut duoi (26px)
  lv_obj_t* botBar = lv_obj_create(scr);
  lv_obj_set_size(botBar, SCREEN_W, BOT_BAR_H);
  lv_obj_set_pos(botBar, 0, SCREEN_H - BOT_BAR_H);
  lv_obj_set_style_bg_color(botBar, lv_color_hex(COL_BAR_BOT), 0);
  lv_obj_set_style_bg_opa(botBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(botBar, 0, 0);
  lv_obj_set_style_radius(botBar, 0, 0);
  lv_obj_set_style_pad_all(botBar, 0, 0);
  lv_obj_clear_flag(botBar, LV_OBJ_FLAG_SCROLLABLE);

  _botAccent = lv_obj_create(botBar);
  lv_obj_set_size(_botAccent, 0, 2);
  lv_obj_set_pos(_botAccent, 0, 0);
  lv_obj_set_style_bg_opa(_botAccent, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_botAccent, 0, 0);
  lv_obj_set_style_radius(_botAccent, 0, 0);
  lv_obj_set_style_pad_all(_botAccent, 0, 0);
  lv_obj_clear_flag(_botAccent, LV_OBJ_FLAG_SCROLLABLE);

  _lblBotLeft = lv_label_create(botBar);
  lv_obj_set_style_text_font(_lblBotLeft, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblBotLeft, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_align(_lblBotLeft, LV_ALIGN_LEFT_MID, 8, 1);

  _lblBotRight = lv_label_create(botBar);
  lv_obj_set_style_text_font(_lblBotRight, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblBotRight, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_align(_lblBotRight, LV_ALIGN_RIGHT_MID, -8, 1);

  auto makeCenterPanel = [&]() -> lv_obj_t* {
    lv_obj_t* p = lv_obj_create(scr);
    lv_obj_set_size(p, SCREEN_W, CENTER_H);
    lv_obj_set_pos(p, 0, CENTER_Y);
    lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_set_style_pad_all(p, 0, 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
  };

  auto buildListPanel = [&](lv_obj_t*& panel, lv_obj_t*& titleLbl, const char* titleText,
                            lv_obj_t*& selBar, lv_obj_t* rows[4], lv_obj_t* lbls[4]) {
    panel = makeCenterPanel();
    titleLbl = lv_label_create(panel);
    lv_obj_set_style_text_font(titleLbl, &font_ui_18, 0);
    lv_obj_set_style_text_color(titleLbl, lv_color_hex(COL_ACCENT_CYAN), 0);
    lv_obj_set_width(titleLbl, SCREEN_W);
    lv_obj_set_style_text_align(titleLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(titleLbl, titleText);
    lv_obj_set_pos(titleLbl, 0, 2);

    selBar = lv_obj_create(panel);
    lv_obj_set_size(selBar, SCREEN_W - 20, 22);
    lv_obj_set_pos(selBar, 10, LIST_ROW_Y0);
    lv_obj_set_style_bg_color(selBar, lv_color_hex(COL_SEL_BG), 0);
    lv_obj_set_style_bg_opa(selBar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(selBar, 1, 0);
    lv_obj_set_style_border_color(selBar, lv_color_hex(COL_SEL_BORDER), 0);
    lv_obj_set_style_radius(selBar, 5, 0);
    lv_obj_set_style_pad_all(selBar, 0, 0);
    lv_obj_clear_flag(selBar, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 4; ++i) {
      rows[i] = lv_obj_create(panel);
      lv_obj_set_size(rows[i], SCREEN_W - 20, 22);
      lv_obj_set_pos(rows[i], 10, LIST_ROW_Y0 + i * LIST_ROW_STEP);
      lv_obj_set_style_bg_opa(rows[i], LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(rows[i], 0, 0);
      lv_obj_set_style_radius(rows[i], 5, 0);
      lv_obj_set_style_pad_all(rows[i], 0, 0);
      lv_obj_clear_flag(rows[i], LV_OBJ_FLAG_SCROLLABLE);

      lbls[i] = lv_label_create(rows[i]);
      lv_obj_set_style_text_font(lbls[i], &font_ui_18, 0);
      lv_obj_set_width(lbls[i], SCREEN_W - 36);
      lv_label_set_long_mode(lbls[i], LV_LABEL_LONG_DOT);
      lv_obj_set_pos(lbls[i], 8, 1);
    }
  };

  // 1. Panel Splash / Error
  _panelSplash = makeCenterPanel();
  _lblSplashTitle = lv_label_create(_panelSplash);
  lv_obj_set_style_text_font(_lblSplashTitle, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblSplashTitle, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_align(_lblSplashTitle, LV_ALIGN_CENTER, 0, -14);

  _lblSplashSub = lv_label_create(_panelSplash);
  lv_obj_set_style_text_font(_lblSplashSub, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblSplashSub, lv_color_hex(COL_TEXT_SUB), 0);
  lv_obj_align(_lblSplashSub, LV_ALIGN_CENTER, 0, 14);

  // 2. Panel Hoc Flashcard (Front & Back) voi the bo goc hien dai
  _panelStudy = makeCenterPanel();
  _cardBox = lv_obj_create(_panelStudy);
  lv_obj_set_size(_cardBox, CARD_W, CARD_H);
  lv_obj_set_pos(_cardBox, CARD_X, CARD_Y);
  lv_obj_set_style_bg_color(_cardBox, lv_color_hex(COL_CARD_BG), 0);
  lv_obj_set_style_bg_opa(_cardBox, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_cardBox, 1, 0);
  lv_obj_set_style_border_color(_cardBox, lv_color_hex(COL_CARD_BORDER), 0);
  lv_obj_set_style_radius(_cardBox, 8, 0);
  lv_obj_set_style_pad_all(_cardBox, 0, 0);
  lv_obj_clear_flag(_cardBox, LV_OBJ_FLAG_SCROLLABLE);

  _lblHanzi = lv_label_create(_cardBox);
  lv_obj_set_style_text_font(_lblHanzi, &font_hanzi_48, 0);
  lv_obj_set_style_text_color(_lblHanzi, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_set_width(_lblHanzi, CARD_INNER_W);
  lv_obj_set_style_text_align(_lblHanzi, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblHanzi, CARD_INNER_X, 22);

  _lblPinyin = lv_label_create(_cardBox);
  lv_obj_set_style_text_font(_lblPinyin, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblPinyin, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_set_width(_lblPinyin, CARD_INNER_W);
  lv_obj_set_style_text_align(_lblPinyin, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblPinyin, CARD_INNER_X, 80);

  _lblMeaning = lv_label_create(_cardBox);
  lv_obj_set_style_text_font(_lblMeaning, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblMeaning, lv_color_hex(COL_TEXT_SUB), 0);
  lv_obj_set_width(_lblMeaning, CARD_INNER_W);
  lv_label_set_long_mode(_lblMeaning, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblMeaning, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblMeaning, CARD_INNER_X, 56);

  _lblExample = lv_label_create(_cardBox);
  lv_obj_set_style_text_font(_lblExample, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblExample, lv_color_hex(COL_ACCENT_WARM), 0);
  lv_obj_set_size(_lblExample, CARD_INNER_W, 38);
  lv_obj_set_style_text_line_space(_lblExample, -2, 0);
  lv_label_set_long_mode(_lblExample, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(_lblExample, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblExample, CARD_INNER_X, 76);
  lv_obj_add_flag(_lblExample, LV_OBJ_FLAG_HIDDEN);

  // 2b. Panel Chi Tiet Vi Du
  _panelExample = makeCenterPanel();
  _lblExHeader = lv_label_create(_panelExample);
  lv_obj_set_style_text_font(_lblExHeader, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblExHeader, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_set_width(_lblExHeader, SCREEN_W - 16);
  lv_label_set_long_mode(_lblExHeader, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(_lblExHeader, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblExHeader, LV_ALIGN_TOP_MID, 0, 2);

  _lblExMeaning = lv_label_create(_panelExample);
  lv_obj_set_style_text_font(_lblExMeaning, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblExMeaning, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_set_width(_lblExMeaning, SCREEN_W - 16);
  lv_label_set_long_mode(_lblExMeaning, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblExMeaning, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblExMeaning, LV_ALIGN_TOP_MID, 0, 24);

  _lblExBody = lv_label_create(_panelExample);
  lv_obj_set_style_text_font(_lblExBody, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblExBody, lv_color_hex(COL_ACCENT_WARM), 0);
  lv_obj_set_width(_lblExBody, SCREEN_W - 16);
  lv_label_set_long_mode(_lblExBody, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblExBody, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblExBody, LV_ALIGN_TOP_MID, 0, 62);

  // 3. Panel Hoan Thanh (STATE_DONE)
  _panelDone = makeCenterPanel();
  _lblDoneTitle = lv_label_create(_panelDone);
  lv_obj_set_style_text_font(_lblDoneTitle, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblDoneTitle, lv_color_hex(COL_ACCENT_GRN), 0);
  lv_obj_align(_lblDoneTitle, LV_ALIGN_TOP_MID, 0, 14);

  _lblDoneStats = lv_label_create(_panelDone);
  lv_obj_set_style_text_font(_lblDoneStats, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblDoneStats, lv_color_hex(COL_TEXT_SUB), 0);
  lv_obj_set_width(_lblDoneStats, SCREEN_W - 20);
  lv_label_set_long_mode(_lblDoneStats, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblDoneStats, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblDoneStats, LV_ALIGN_CENTER, 0, 14);

  // 4. Panel WebSync (STATE_WEBSYNC)
  _panelWeb = makeCenterPanel();
  _lblWebTitle = lv_label_create(_panelWeb);
  lv_obj_set_style_text_font(_lblWebTitle, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblWebTitle, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_align(_lblWebTitle, LV_ALIGN_TOP_MID, 0, 6);

  _lblWebInfo = lv_label_create(_panelWeb);
  lv_obj_set_style_text_font(_lblWebInfo, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblWebInfo, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_set_width(_lblWebInfo, SCREEN_W - 20);
  lv_label_set_long_mode(_lblWebInfo, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblWebInfo, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblWebInfo, LV_ALIGN_TOP_MID, 0, 32);

  _lblWebStatus = lv_label_create(_panelWeb);
  lv_obj_set_style_text_font(_lblWebStatus, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblWebStatus, lv_color_hex(COL_ACCENT_YEL), 0);
  lv_obj_set_width(_lblWebStatus, SCREEN_W - 20);
  lv_label_set_long_mode(_lblWebStatus, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(_lblWebStatus, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(_lblWebStatus, LV_ALIGN_BOTTOM_MID, 0, -8);

  // 5. Panel Cai dat (STATE_SETTINGS)
  buildListPanel(_panelSettings, _lblSetTitle, "CÀI ĐẶT HỆ THỐNG", _setSelBar, _rowSet, _lblSet);

  // 6. Panel Sanh chinh (STATE_HOME - bo cuc 2 cot voi danh sach HSK truc quan)
  _panelHome = makeCenterPanel();

  _homeSummaryCard = lv_obj_create(_panelHome);
  lv_obj_set_size(_homeSummaryCard, 114, 113);
  lv_obj_set_pos(_homeSummaryCard, 6, 3);
  lv_obj_set_style_bg_color(_homeSummaryCard, lv_color_hex(COL_CARD_BG), 0);
  lv_obj_set_style_bg_opa(_homeSummaryCard, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_homeSummaryCard, 1, 0);
  lv_obj_set_style_border_color(_homeSummaryCard, lv_color_hex(COL_CARD_BORDER), 0);
  lv_obj_set_style_radius(_homeSummaryCard, 8, 0);
  lv_obj_set_style_pad_all(_homeSummaryCard, 0, 0);
  lv_obj_clear_flag(_homeSummaryCard, LV_OBJ_FLAG_SCROLLABLE);

  _lblHomeTitle = lv_label_create(_homeSummaryCard);
  lv_obj_set_style_text_font(_lblHomeTitle, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblHomeTitle, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_set_width(_lblHomeTitle, 102);
  lv_obj_set_style_text_align(_lblHomeTitle, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(_lblHomeTitle, "SẢNH CHÍNH");
  lv_obj_set_pos(_lblHomeTitle, 6, 6);

  _lblHomeDeckName = lv_label_create(_homeSummaryCard);
  lv_obj_set_style_text_font(_lblHomeDeckName, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblHomeDeckName, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_set_width(_lblHomeDeckName, 102);
  lv_label_set_long_mode(_lblHomeDeckName, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(_lblHomeDeckName, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblHomeDeckName, 6, 28);

  _lblHomeDeckInfo = lv_label_create(_homeSummaryCard);
  lv_obj_set_style_text_font(_lblHomeDeckInfo, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblHomeDeckInfo, lv_color_hex(COL_ACCENT_WARM), 0);
  lv_obj_set_width(_lblHomeDeckInfo, 102);
  lv_obj_set_style_text_line_space(_lblHomeDeckInfo, -1, 0);
  lv_obj_set_style_text_align(_lblHomeDeckInfo, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblHomeDeckInfo, 6, 48);

  lv_obj_t* homeDiv = lv_obj_create(_homeSummaryCard);
  lv_obj_set_size(homeDiv, 94, 1);
  lv_obj_set_pos(homeDiv, 10, 88);
  lv_obj_set_style_bg_color(homeDiv, lv_color_hex(COL_CARD_BORDER), 0);
  lv_obj_set_style_bg_opa(homeDiv, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(homeDiv, 0, 0);
  lv_obj_set_style_pad_all(homeDiv, 0, 0);

  _lblHomeToday = lv_label_create(_homeSummaryCard);
  lv_obj_set_style_text_font(_lblHomeToday, &font_ui_18, 0);
  lv_obj_set_style_text_color(_lblHomeToday, lv_color_hex(COL_ACCENT_GRN), 0);
  lv_obj_set_width(_lblHomeToday, 102);
  lv_obj_set_style_text_align(_lblHomeToday, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(_lblHomeToday, 6, 91);

  _homeSelBar = lv_obj_create(_panelHome);
  lv_obj_set_size(_homeSelBar, 188, 25);
  lv_obj_set_pos(_homeSelBar, 124, HOME_ROW_Y0);
  lv_obj_set_style_bg_color(_homeSelBar, lv_color_hex(COL_SEL_BG), 0);
  lv_obj_set_style_bg_opa(_homeSelBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_homeSelBar, 1, 0);
  lv_obj_set_style_border_color(_homeSelBar, lv_color_hex(COL_SEL_BORDER), 0);
  lv_obj_set_style_radius(_homeSelBar, 6, 0);
  lv_obj_set_style_pad_all(_homeSelBar, 0, 0);
  lv_obj_clear_flag(_homeSelBar, LV_OBJ_FLAG_SCROLLABLE);

  for (int i = 0; i < 4; ++i) {
    _rowHome[i] = lv_obj_create(_panelHome);
    lv_obj_set_size(_rowHome[i], 188, 25);
    lv_obj_set_pos(_rowHome[i], 124, HOME_ROW_Y0 + i * HOME_ROW_STEP);
    lv_obj_set_style_bg_opa(_rowHome[i], LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(_rowHome[i], 0, 0);
    lv_obj_set_style_pad_all(_rowHome[i], 0, 0);
    lv_obj_clear_flag(_rowHome[i], LV_OBJ_FLAG_SCROLLABLE);

    _lblHomeItem[i] = lv_label_create(_rowHome[i]);
    lv_obj_set_style_text_font(_lblHomeItem[i], &font_ui_18, 0);
    lv_obj_set_width(_lblHomeItem[i], 116);
    lv_label_set_long_mode(_lblHomeItem[i], LV_LABEL_LONG_DOT);
    lv_obj_set_pos(_lblHomeItem[i], 8, 2);

    _lblHomeBadge[i] = lv_label_create(_rowHome[i]);
    lv_obj_set_style_text_font(_lblHomeBadge[i], &font_ui_18, 0);
    lv_obj_set_width(_lblHomeBadge[i], 56);
    lv_obj_set_style_text_align(_lblHomeBadge[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(_lblHomeBadge[i], 124, 2);
  }

  lv_obj_t* scrollTrack = lv_obj_create(_panelHome);
  lv_obj_set_size(scrollTrack, 3, HOME_SCROLL_H);
  lv_obj_set_pos(scrollTrack, 315, HOME_SCROLL_Y);
  lv_obj_set_style_bg_color(scrollTrack, lv_color_hex(COL_BAR_TOP), 0);
  lv_obj_set_style_bg_opa(scrollTrack, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(scrollTrack, 0, 0);
  lv_obj_set_style_radius(scrollTrack, 1, 0);
  lv_obj_set_style_pad_all(scrollTrack, 0, 0);

  _homeScrollThumb = lv_obj_create(_panelHome);
  lv_obj_set_size(_homeScrollThumb, 3, 28);
  lv_obj_set_pos(_homeScrollThumb, 315, HOME_SCROLL_Y);
  lv_obj_set_style_bg_color(_homeScrollThumb, lv_color_hex(COL_ACCENT_CYAN), 0);
  lv_obj_set_style_bg_opa(_homeScrollThumb, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_homeScrollThumb, 0, 0);
  lv_obj_set_style_radius(_homeScrollThumb, 1, 0);
  lv_obj_set_style_pad_all(_homeScrollThumb, 0, 0);

  // 7. Toast phan hoi danh dau Thuoc lau (nam tren cung moi panel)
  _toastBox = lv_obj_create(scr);
  lv_obj_set_size(_toastBox, 196, 22);
  lv_obj_set_pos(_toastBox, (SCREEN_W - 196) / 2, CENTER_Y + 4);
  lv_obj_set_style_bg_color(_toastBox, lv_color_hex(0x065F46), 0);
  lv_obj_set_style_bg_opa(_toastBox, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(_toastBox, 1, 0);
  lv_obj_set_style_border_color(_toastBox, lv_color_hex(0x34D399), 0);
  lv_obj_set_style_radius(_toastBox, 11, 0);
  lv_obj_set_style_pad_all(_toastBox, 0, 0);
  lv_obj_clear_flag(_toastBox, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(_toastBox, LV_OBJ_FLAG_HIDDEN);

  _toastLbl = lv_label_create(_toastBox);
  lv_obj_set_style_text_font(_toastLbl, &font_ui_18, 0);
  lv_obj_set_style_text_color(_toastLbl, lv_color_hex(COL_TEXT_MAIN), 0);
  lv_obj_center(_toastLbl);
}

void DisplayUI::setActivePanel(lv_obj_t* panel) {
  if (_activePanel == panel) {
    return;
  }

  lv_obj_t* allPanels[7] = {
    _panelSplash, _panelHome, _panelStudy, _panelExample, _panelDone, _panelWeb, _panelSettings
  };
  for (int i = 0; i < 7; ++i) {
    if (allPanels[i] == panel) {
      lv_obj_clear_flag(allPanels[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_anim_del(allPanels[i], animSetY);
      lv_obj_add_flag(allPanels[i], LV_OBJ_FLAG_HIDDEN);
    }
  }

  _activePanel = panel;
  if (panel == _panelHome) {
    _lastHomeStart = -1;
    _lastHomeSelRow = -1;
    _lastHomeIdx = -1;
  } else if (panel == _panelSettings) {
    _lastSetStart = -1;
    _lastSetSelRow = -1;
  }

  if (panel != nullptr && panel != _panelSplash) {
    animateCoord(panel, animSetY, CENTER_Y + 9, CENTER_Y, 125);
  } else if (panel != nullptr) {
    lv_obj_set_y(panel, CENTER_Y);
  }
}

void DisplayUI::setSessionProgress(uint16_t permille) {
  if (_progressBar == nullptr) return;
  if (permille > 1000) permille = 1000;
  lv_bar_set_value(_progressBar, static_cast<int32_t>(permille), LV_ANIM_ON);
}

void DisplayUI::flashGradeFeedback(uint8_t grade) {
  if (_botAccent == nullptr) return;
  uint32_t col = COL_ACCENT_GRN;
  if (grade == 0) col = COL_ACCENT_RED;
  else if (grade == 1) col = COL_ACCENT_YEL;
  else if (grade == 3) col = COL_ACCENT_CYAN;
  else if (grade == 4) col = 0x34D399;

  lv_obj_set_style_bg_color(_botAccent, lv_color_hex(col), 0);
  animateCoord(_botAccent, animSetW, SCREEN_W, 0, 260);
}

void DisplayUI::showMasteredToast(uint16_t intervalDays) {
  if (_toastBox == nullptr || _toastLbl == nullptr) return;
  char ivBuf[12], msgBuf[48];
  formatInterval(intervalDays, ivBuf, sizeof(ivBuf));
  snprintf(msgBuf, sizeof(msgBuf), "✓ Đã thuộc lâu (%s)", ivBuf);
  setLabelTextIfChanged(_toastLbl, msgBuf);
  lv_obj_clear_flag(_toastBox, LV_OBJ_FLAG_HIDDEN);
  animateCoord(_toastBox, animSetY, CENTER_Y - 12, CENTER_Y + 4, 130);
  _toastVisible = true;
  _toastHideAtMs = millis() + 950UL;
}

void DisplayUI::prepareHomeCache(const StorageManager& storage, uint32_t today) {
  storage.computeCategoryDueCounts(today, _homeDueCache, _homeTotalDueCache);
  _homeCacheValid = true;
}

uint16_t DisplayUI::sampleBatteryMilliVolts(uint8_t samples) const {
  constexpr uint8_t kMaxSamples = 16;
  if (samples < 4) samples = 4;
  if (samples > kMaxSamples) samples = kMaxSamples;

  uint16_t buf[kMaxSamples];
  for (uint8_t i = 0; i < samples; ++i) {
    buf[i] = static_cast<uint16_t>(analogReadMilliVolts(PIN_BAT_VOLT));
  }
  for (uint8_t i = 1; i < samples; ++i) {
    uint16_t key = buf[i];
    int8_t j = static_cast<int8_t>(i) - 1;
    while (j >= 0 && buf[j] > key) {
      buf[j + 1] = buf[j];
      j--;
    }
    buf[j + 1] = key;
  }

  const uint8_t trim = samples / 4;
  uint32_t sum = 0;
  for (uint8_t i = trim; i < samples - trim; ++i) {
    sum += buf[i];
  }
  const uint8_t kept = samples - static_cast<uint8_t>(trim * 2);
  const uint32_t avgMv = (sum + kept / 2U) / kept;
  return static_cast<uint16_t>(avgMv * BAT_DIVIDER_RATIO);
}

uint8_t DisplayUI::mvToLipo500Percent(uint16_t mv) const {
  struct VoltPct {
    uint16_t mv;
    uint8_t  pct;
  };
  static constexpr VoltPct kLut[] = {
    {4200, 100}, {4150, 95}, {4100, 90}, {4040, 82}, {3980, 74},
    {3920, 65},  {3860, 55}, {3800, 42}, {3750, 30}, {3700, 18},
    {3640, 10},  {3550, 5},  {3420, 2},  {3300, 0}
  };
  constexpr size_t N = sizeof(kLut) / sizeof(kLut[0]);

  if (mv >= kLut[0].mv) return 100;
  if (mv <= kLut[N - 1].mv) return 0;

  for (size_t i = 0; i + 1 < N; ++i) {
    if (mv >= kLut[i + 1].mv) {
      uint32_t dV = kLut[i].mv - kLut[i + 1].mv;
      uint32_t dP = kLut[i].pct - kLut[i + 1].pct;
      return static_cast<uint8_t>(kLut[i + 1].pct + ((mv - kLut[i + 1].mv) * dP + (dV / 2U)) / dV);
    }
  }
  return 0;
}

uint16_t DisplayUI::readBatteryMilliVolts() const {
  return _batInitialized ? _batMv : sampleBatteryMilliVolts(12);
}

bool DisplayUI::isUsbHostConnected() const {
#if ARDUINO_USB_MODE && (CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3)
  return HWCDC::isPlugged();
#else
  return false;
#endif
}

bool DisplayUI::isUsbPowered() const {
  return isUsbHostConnected();
}

uint8_t DisplayUI::readBatteryPercent() const {
  return mvToLipo500Percent(readBatteryMilliVolts());
}

void DisplayUI::refreshBatteryIndicator() {
  char buf[12];
  uint32_t col = COL_ACCENT_GRN;

  if (isUsbHostConnected()) {
    if (!_batInitialized) {
      _batMv = sampleBatteryMilliVolts(8);
      _batInitialized = true;
    }
    _lastBatPct = -1;
    snprintf(buf, sizeof(buf), "USB");
    col = COL_ACCENT_CYAN;
  } else {
    uint16_t sample = sampleBatteryMilliVolts(_batInitialized ? 12 : 16);
    if (!_batInitialized) {
      _batMv = sample;
      _batInitialized = true;
    } else {
      _batMv = static_cast<uint16_t>((static_cast<uint32_t>(_batMv) * 3U + sample) / 4U);
    }

    uint8_t rawPct = mvToLipo500Percent(_batMv);
    int diffPct = (_lastBatPct >= 0) ? abs(static_cast<int>(rawPct) - static_cast<int>(_lastBatPct)) : 100;
    int diffMv = (_lastBatPct >= 0) ? abs(static_cast<int>(_batMv) - static_cast<int>(_lastBatPctMv)) : 1000;
    if (_lastBatPct < 0 || rawPct == 0 || rawPct == 100 || diffPct >= 2 || diffMv >= 18) {
      _lastBatPct = static_cast<int8_t>(rawPct);
      _lastBatPctMv = _batMv;
    }

    uint8_t pct = static_cast<uint8_t>(_lastBatPct);
    snprintf(buf, sizeof(buf), "%u%%", pct);
    if (pct <= 20) col = COL_ACCENT_RED;
    else if (pct <= 45) col = COL_ACCENT_YEL;
  }

  if (strcmp(_lastBatText, buf) != 0) {
    strlcpy(_lastBatText, buf, sizeof(_lastBatText));
    lv_label_set_text(_lblTopBat, buf);
  }
  if (_lastBatColor != col) {
    _lastBatColor = col;
    lv_obj_set_style_text_color(_lblTopBat, lv_color_hex(col), 0);
  }
}

void DisplayUI::updateTopCounts(uint16_t dueLeft, uint16_t newLeft, const char* centerLabel) {
  char leftBuf[36];
  snprintf(leftBuf, sizeof(leftBuf), "Ôn: %u | Mới: %u", dueLeft, newLeft);
  setLabelTextIfChanged(_lblTopLeft, leftBuf);
  setLabelTextIfChanged(_lblTopCenter, (centerLabel != nullptr) ? centerLabel : "");
}

void DisplayUI::formatInterval(uint16_t days, char* out, size_t outSize) const {
  if (days == 0) {
    snprintf(out, outSize, "<1m");
  } else if (days < 30) {
    snprintf(out, outSize, "%ud", days);
  } else if (days < 365) {
    snprintf(out, outSize, "%um", static_cast<unsigned>((days + 15) / 30));
  } else {
    snprintf(out, outSize, "%uy", static_cast<unsigned>((days + 180) / 365));
  }
}

void DisplayUI::showSplash(const char* title, const char* subtitle) {
  if (_toastVisible && _toastBox != nullptr) {
    lv_anim_del(_toastBox, animSetY);
    lv_obj_add_flag(_toastBox, LV_OBJ_FLAG_HIDDEN);
    _toastVisible = false;
  }
  setActivePanel(_panelSplash);
  setLabelTextIfChanged(_lblTopLeft, "Flashcard Tiếng Trung");
  setLabelTextIfChanged(_lblTopCenter, "");
  lv_label_set_text(_lblSplashTitle, title);
  lv_label_set_text(_lblSplashSub, subtitle);
  setLabelTextIfChanged(_lblBotLeft, "");
  setLabelTextIfChanged(_lblBotRight, "");
  loop();
}

void DisplayUI::showNoVocabError() {
  setActivePanel(_panelSplash);
  setLabelTextIfChanged(_lblTopLeft, "Không có dữ liệu");
  setLabelTextIfChanged(_lblTopCenter, "");
  lv_label_set_text(_lblSplashTitle, "Không có dữ liệu");
  lv_label_set_text(_lblSplashSub, "Nạp vocab.txt vào LittleFS");
  setLabelTextIfChanged(_lblBotLeft, "[L] Cài đặt");
  setLabelTextIfChanged(_lblBotRight, "[R giữ] Đồng bộ");
}

void DisplayUI::showFront(const VocabCard& card, bool showPinyinHint, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory, CardAnim anim) {
  setActivePanel(_panelStudy);
  const char* centerText = (activeCategory != nullptr && activeCategory[0] != '\0') ? activeCategory : card.category;
  updateTopCounts(dueLeft, newLeft, centerText);

  // Huy moi hoat canh vi tri cu truoc khi xep bo cuc Front
  lv_anim_del(_lblHanzi, animSetY);
  lv_anim_del(_lblPinyin, animSetY);
  lv_anim_del(_lblMeaning, animSetY);
  lv_anim_del(_lblExample, animSetY);

  setLabelTextIfChanged(_lblHanzi, card.hanzi);
  lv_obj_set_pos(_lblHanzi, CARD_INNER_X, 22);

  if (showPinyinHint) {
    setLabelTextIfChanged(_lblPinyin, card.pinyin);
    lv_obj_set_style_text_color(_lblPinyin, lv_color_hex(COL_ACCENT_CYAN), 0);
    setLabelTextIfChanged(_lblBotLeft, "[L] Ẩn | Giữ: Sảnh");
  } else {
    setLabelTextIfChanged(_lblPinyin, "[Bấm Trái để xem Pinyin]");
    lv_obj_set_style_text_color(_lblPinyin, lv_color_hex(COL_TEXT_MUTED), 0);
    setLabelTextIfChanged(_lblBotLeft, "[L] Gợi ý | Giữ: Sảnh");
  }

  lv_obj_add_flag(_lblMeaning, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(_lblExample, LV_OBJ_FLAG_HIDDEN);
  setLabelTextIfChanged(_lblBotRight, "[R] Lật thẻ");

  if (anim == CARD_ANIM_HINT) {
    animateCoord(_lblPinyin, animSetY, 92, 80, 115);
  } else {
    lv_obj_set_pos(_lblPinyin, CARD_INNER_X, 80);
  }

  if (anim == CARD_ANIM_NEXT) {
    animateCoord(_cardBox, animSetX, CARD_X + 54, CARD_X, 155);
  } else if (anim == CARD_ANIM_RETRY) {
    animateCoord(_cardBox, animSetX, CARD_X - 38, CARD_X, 155);
  } else {
    lv_anim_del(_cardBox, animSetX);
    lv_obj_set_x(_cardBox, CARD_X);
  }
}

void DisplayUI::showBack(const VocabCard& card, uint16_t goodDays, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory, bool animateFlip) {
  setActivePanel(_panelStudy);
  const char* centerText = (activeCategory != nullptr && activeCategory[0] != '\0') ? activeCategory : card.category;
  updateTopCounts(dueLeft, newLeft, centerText);

  lv_anim_del(_cardBox, animSetX);
  lv_obj_set_x(_cardBox, CARD_X);

  setLabelTextIfChanged(_lblHanzi, card.hanzi);
  setLabelTextIfChanged(_lblPinyin, card.pinyin);
  lv_obj_set_style_text_color(_lblPinyin, lv_color_hex(COL_ACCENT_CYAN), 0);

  lv_obj_clear_flag(_lblMeaning, LV_OBJ_FLAG_HIDDEN);
  const bool hasExample = (card.exampleZh != nullptr && card.exampleZh[0] != '\0');
  const int16_t hanziEndY = hasExample ? 0 : 4;
  const int16_t pinyinEndY = hasExample ? 37 : 44;
  const int16_t meaningEndY = hasExample ? 56 : 66;
  const int16_t exampleEndY = 76;

  if (hasExample) {
    lv_label_set_long_mode(_lblMeaning, LV_LABEL_LONG_DOT);
    lv_obj_set_size(_lblMeaning, CARD_INNER_W, 20);
    lv_label_set_text(_lblMeaning, card.meaning);

    lv_obj_clear_flag(_lblExample, LV_OBJ_FLAG_HIDDEN);
    char exBuf[256];
    if (card.exampleVi != nullptr && card.exampleVi[0] != '\0') {
      snprintf(exBuf, sizeof(exBuf), "VD: %s\n%s", card.exampleZh, card.exampleVi);
    } else {
      snprintf(exBuf, sizeof(exBuf), "VD: %s", card.exampleZh);
    }
    lv_label_set_text(_lblExample, exBuf);
  } else {
    lv_label_set_long_mode(_lblMeaning, LV_LABEL_LONG_WRAP);
    lv_obj_set_size(_lblMeaning, CARD_INNER_W, LV_SIZE_CONTENT);
    lv_label_set_text(_lblMeaning, card.meaning);
    lv_anim_del(_lblExample, animSetY);
    lv_obj_add_flag(_lblExample, LV_OBJ_FLAG_HIDDEN);
  }

  if (animateFlip) {
    animateCoord(_lblHanzi, animSetY, 22, hanziEndY, 145);
    animateCoord(_lblPinyin, animSetY, 64, pinyinEndY, 150);
    animateCoord(_lblMeaning, animSetY, 74, meaningEndY, 155);
    if (hasExample) {
      animateCoord(_lblExample, animSetY, 92, exampleEndY, 165);
    }
  } else {
    lv_anim_del(_lblHanzi, animSetY);
    lv_anim_del(_lblPinyin, animSetY);
    lv_anim_del(_lblMeaning, animSetY);
    lv_obj_set_pos(_lblHanzi, CARD_INNER_X, hanziEndY);
    lv_obj_set_pos(_lblPinyin, CARD_INNER_X, pinyinEndY);
    lv_obj_set_pos(_lblMeaning, CARD_INNER_X, meaningEndY);
    if (hasExample) {
      lv_anim_del(_lblExample, animSetY);
      lv_obj_set_pos(_lblExample, CARD_INNER_X, exampleEndY);
    }
  }

  char gBuf[12], rightHint[32];
  formatInterval(goodDays, gBuf, sizeof(gBuf));
  snprintf(rightHint, sizeof(rightHint), "[R] Nhớ (%s)", gBuf);

  setLabelTextIfChanged(_lblBotLeft, "[L] Quên | 2x: Khó");
  setLabelTextIfChanged(_lblBotRight, rightHint);
}

void DisplayUI::showExampleDetail(const VocabCard& card, uint16_t dueLeft, uint16_t newLeft, const char* activeCategory) {
  setActivePanel(_panelExample);
  const char* centerText = (activeCategory != nullptr && activeCategory[0] != '\0') ? activeCategory : card.category;
  updateTopCounts(dueLeft, newLeft, centerText);

  char hdr[160];
  snprintf(hdr, sizeof(hdr), "%s  (%s)", card.hanzi, card.pinyin);
  lv_label_set_text(_lblExHeader, hdr);
  lv_label_set_text(_lblExMeaning, card.meaning);

  char exBuf[256];
  if (card.exampleZh != nullptr && card.exampleZh[0] != '\0') {
    if (card.exampleVi != nullptr && card.exampleVi[0] != '\0') {
      snprintf(exBuf, sizeof(exBuf), "VD: %s\n%s", card.exampleZh, card.exampleVi);
    } else {
      snprintf(exBuf, sizeof(exBuf), "VD: %s", card.exampleZh);
    }
  } else {
    snprintf(exBuf, sizeof(exBuf), "(Chưa có câu ví dụ)");
  }
  lv_label_set_text(_lblExBody, exBuf);

  setLabelTextIfChanged(_lblBotLeft, "[L/R] Quay lại thẻ");
  setLabelTextIfChanged(_lblBotRight, "[R giữ] Đóng ví dụ");
}

void DisplayUI::showDone(uint16_t reviewedToday, uint16_t newToday, uint16_t masteredCount, uint16_t totalCards, const char* activeCategory) {
  setActivePanel(_panelDone);
  const bool hasCat = (activeCategory != nullptr && activeCategory[0] != '\0');
  updateTopCounts(0, 0, hasCat ? activeCategory : "Tất cả");
  setSessionProgress(1000);

  if (hasCat) {
    char titleBuf[56];
    snprintf(titleBuf, sizeof(titleBuf), "Hoàn thành: %s", activeCategory);
    setLabelTextIfChanged(_lblDoneTitle, titleBuf);
  } else {
    setLabelTextIfChanged(_lblDoneTitle, "Hoàn thành hôm nay!");
  }

  char statsBuf[128];
  snprintf(statsBuf, sizeof(statsBuf),
           "Đã ôn: %u | Từ mới: %u\nThuộc lâu: %u / %u",
           reviewedToday, newToday, masteredCount, totalCards);
  setLabelTextIfChanged(_lblDoneStats, statsBuf);

  setLabelTextIfChanged(_lblBotLeft, "[L] Sảnh | Giữ: Cài đặt");
  setLabelTextIfChanged(_lblBotRight, "[R] Học +10 từ");
}

void DisplayUI::showHome(uint8_t selectedIndex, const StorageManager& storage, uint32_t today, uint16_t reviewedToday) {
  setActivePanel(_panelHome);
  setLabelTextIfChanged(_lblTopLeft, "Flashcard Tiếng Trung");

  if (!_homeCacheValid) {
    prepareHomeCache(storage, today);
  }

  const uint8_t totalItems = static_cast<uint8_t>(1 + storage.getCategoryCount());
  if (selectedIndex >= totalItems) selectedIndex = 0;

  char posBuf[16];
  snprintf(posBuf, sizeof(posBuf), "%u / %u", selectedIndex + 1, totalItems);
  setLabelTextIfChanged(_lblTopCenter, posBuf);

  // Cap nhat the tong quan ben trai theo cap do dang chon
  const char* selName = (selectedIndex == 0) ? "Tất cả" : storage.getCategoryName(selectedIndex - 1);
  uint16_t selTotal = (selectedIndex == 0)
                        ? storage.getCategoryTotalCountByIdx(-1)
                        : storage.getCategoryTotalCountByIdx(static_cast<int8_t>(selectedIndex - 1));
  uint16_t selDue = (selectedIndex == 0)
                      ? _homeTotalDueCache
                      : ((selectedIndex - 1 < MAX_CATEGORIES) ? _homeDueCache[selectedIndex - 1] : 0);

  setLabelTextIfChanged(_lblHomeDeckName, selName);
  char infoBuf[40];
  snprintf(infoBuf, sizeof(infoBuf), "%u từ\nÔn: %u", selTotal, selDue);
  setLabelTextIfChanged(_lblHomeDeckInfo, infoBuf);

  char todayBuf[24];
  snprintf(todayBuf, sizeof(todayBuf), "Đã ôn: %u", reviewedToday);
  setLabelTextIfChanged(_lblHomeToday, todayBuf);

  uint8_t startIdx = 0;
  if (totalItems > 4 && selectedIndex >= 3) {
    startIdx = selectedIndex - 2;
    if (startIdx + 4 > totalItems) {
      startIdx = totalItems - 4;
    }
  }

  const char* activeCat = storage.getConfig().activeCategory;
  int16_t selRow = static_cast<int16_t>(selectedIndex - startIdx);

  for (int row = 0; row < 4; ++row) {
    uint8_t itemIdx = startIdx + row;
    if (itemIdx >= totalItems) {
      lv_obj_add_flag(_rowHome[row], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(_rowHome[row], LV_OBJ_FLAG_HIDDEN);

    char nameBuf[44], badgeBuf[20];
    uint16_t rowDue = 0;
    if (itemIdx == 0) {
      uint16_t tot = storage.getCategoryTotalCountByIdx(-1);
      rowDue = _homeTotalDueCache;
      bool isActive = (activeCat[0] == '\0');
      snprintf(nameBuf, sizeof(nameBuf), "%sTất cả", isActive ? "✓ " : "");
      if (rowDue > 0) snprintf(badgeBuf, sizeof(badgeBuf), "Ôn:%u", rowDue);
      else snprintf(badgeBuf, sizeof(badgeBuf), "%u", tot);
    } else {
      uint8_t catIdx = itemIdx - 1;
      const char* catName = storage.getCategoryName(catIdx);
      uint16_t tot = storage.getCategoryTotalCountByIdx(static_cast<int8_t>(catIdx));
      rowDue = (catIdx < MAX_CATEGORIES) ? _homeDueCache[catIdx] : 0;
      bool isActive = (strcmp(activeCat, catName) == 0);
      snprintf(nameBuf, sizeof(nameBuf), "%s%s", isActive ? "✓ " : "", catName);
      if (rowDue > 0) snprintf(badgeBuf, sizeof(badgeBuf), "Ôn:%u", rowDue);
      else snprintf(badgeBuf, sizeof(badgeBuf), "%u", tot);
    }

    setLabelTextIfChanged(_lblHomeItem[row], nameBuf);
    setLabelTextIfChanged(_lblHomeBadge[row], badgeBuf);

    bool isSel = (itemIdx == selectedIndex);
    lv_obj_set_style_text_color(_lblHomeItem[row], lv_color_hex(isSel ? COL_TEXT_MAIN : COL_TEXT_SUB), 0);
    lv_obj_set_style_text_color(_lblHomeBadge[row],
      lv_color_hex(isSel ? COL_TEXT_MAIN : (rowDue > 0 ? COL_ACCENT_WARM : COL_TEXT_MUTED)), 0);
  }

  const int32_t targetY = HOME_ROW_Y0 + selRow * HOME_ROW_STEP;
  if (_lastHomeSelRow < 0) {
    lv_anim_del(_homeSelBar, animSetY);
    lv_obj_set_y(_homeSelBar, targetY);
  } else if (_lastHomeSelRow != selRow || _lastHomeStart != startIdx) {
    int32_t curY = lv_obj_get_y(_homeSelBar);
    animateCoord(_homeSelBar, animSetY, curY, targetY, 115);
  }

  if (totalItems <= 4) {
    lv_obj_set_height(_homeScrollThumb, HOME_SCROLL_H);
    lv_anim_del(_homeScrollThumb, animSetY);
    lv_obj_set_y(_homeScrollThumb, HOME_SCROLL_Y);
  } else {
    int16_t thumbH = static_cast<int16_t>((HOME_SCROLL_H * 4) / totalItems);
    if (thumbH < 18) thumbH = 18;
    lv_obj_set_height(_homeScrollThumb, thumbH);
    const int32_t targetThumbY = HOME_SCROLL_Y + ((HOME_SCROLL_H - thumbH) * selectedIndex) / (totalItems - 1);
    if (_lastHomeIdx < 0) {
      lv_anim_del(_homeScrollThumb, animSetY);
      lv_obj_set_y(_homeScrollThumb, targetThumbY);
    } else if (_lastHomeIdx != selectedIndex) {
      animateCoord(_homeScrollThumb, animSetY, lv_obj_get_y(_homeScrollThumb), targetThumbY, 115);
    }
  }

  _lastHomeStart = startIdx;
  _lastHomeSelRow = selRow;
  _lastHomeIdx = selectedIndex;

  setLabelTextIfChanged(_lblBotLeft, "[L] Chọn | Giữ: Cài đặt");
  setLabelTextIfChanged(_lblBotRight, "[R] Học | Giữ: Wi-Fi");
}

void DisplayUI::showWebSync(const char* modeTitle, const char* ssid, const char* ipAddr, const char* statusMsg) {
  setActivePanel(_panelWeb);
  setLabelTextIfChanged(_lblTopLeft, "ĐỒNG BỘ & CẤU HÌNH");
  setLabelTextIfChanged(_lblTopCenter, "");

  lv_label_set_text(_lblWebTitle, modeTitle);

  char infoBuf[140];
  snprintf(infoBuf, sizeof(infoBuf), "Mạng: %s\nTruy cập: http://%s", ssid, ipAddr);
  lv_label_set_text(_lblWebInfo, infoBuf);
  lv_label_set_text(_lblWebStatus, statusMsg);

  setLabelTextIfChanged(_lblBotLeft, "[L] Thoát");
  setLabelTextIfChanged(_lblBotRight, "[R] Sync LAN");
}

void DisplayUI::showLinkScreen(const char* title, const char* ssid, const char* ipAddr, const char* statusMsg, bool connected) {
  setActivePanel(_panelWeb);
  setLabelTextIfChanged(_lblTopLeft, "CHIA SẺ S3 MINI");
  setLabelTextIfChanged(_lblTopCenter, connected ? "ĐÃ NỐI" : "CHỜ KẾT NỐI");

  lv_label_set_text(_lblWebTitle, title);

  char infoBuf[140];
  snprintf(infoBuf, sizeof(infoBuf), "Wi-Fi: %s\nIP: %s:%u", ssid, ipAddr, LILYLINK_TCP_PORT);
  lv_label_set_text(_lblWebInfo, infoBuf);
  lv_label_set_text(_lblWebStatus, statusMsg);

  setLabelTextIfChanged(_lblBotLeft, "[L] Thoát");
  setLabelTextIfChanged(_lblBotRight, connected ? "[R] Tắt/Bật màn" : "[R] Đợi S3...");
}

void DisplayUI::showSettings(uint8_t selectedIndex, const AppConfig& cfg, bool confirmReset) {
  setActivePanel(_panelSettings);
  setLabelTextIfChanged(_lblTopLeft, "CÀI ĐẶT HỆ THỐNG");
  setLabelTextIfChanged(_lblTopCenter, "");

  char itemBuf[8][48];
  snprintf(itemBuf[0], sizeof(itemBuf[0]), "Độ sáng: %u%%", cfg.brightness);
  snprintf(itemBuf[1], sizeof(itemBuf[1]), "Xoay 180°: %s", cfg.flipScreen ? "Bật" : "Tắt");
  snprintf(itemBuf[2], sizeof(itemBuf[2]), "Từ mới/ngày: %u", cfg.dailyNewLimit);
  if (cfg.sleepTimeoutMin == 0) {
    snprintf(itemBuf[3], sizeof(itemBuf[3]), "Tự ngủ: Tắt");
  } else {
    snprintf(itemBuf[3], sizeof(itemBuf[3]), "Tự ngủ: %u phút", cfg.sleepTimeoutMin);
  }
  snprintf(itemBuf[4], sizeof(itemBuf[4]), "Kết nối S3 Mini");
  snprintf(itemBuf[5], sizeof(itemBuf[5]), "Đồng bộ Wi-Fi");
  snprintf(itemBuf[6], sizeof(itemBuf[6]), "Ngủ sâu ngay");
  snprintf(itemBuf[7], sizeof(itemBuf[7]), "%s",
           confirmReset ? "Bấm [R] lần nữa để xóa!" : "Xóa tiến độ học");

  const uint8_t totalItems = 8;
  if (selectedIndex >= totalItems) selectedIndex = 0;

  uint8_t startIdx = 0;
  if (selectedIndex >= 3) {
    startIdx = selectedIndex - 2;
    if (startIdx + 4 > totalItems) {
      startIdx = totalItems - 4;
    }
  }

  int16_t selRow = static_cast<int16_t>(selectedIndex - startIdx);

  for (int row = 0; row < 4; ++row) {
    uint8_t itemIdx = startIdx + row;
    setLabelTextIfChanged(_lblSet[row], itemBuf[itemIdx]);
    bool isSel = (itemIdx == selectedIndex);

    if (itemIdx == 7 && confirmReset) {
      lv_obj_set_style_text_color(_lblSet[row], lv_color_hex(COL_ACCENT_RED), 0);
    } else {
      lv_obj_set_style_text_color(_lblSet[row], lv_color_hex(isSel ? COL_TEXT_MAIN : COL_TEXT_SUB), 0);
    }
  }

  const int32_t targetY = LIST_ROW_Y0 + selRow * LIST_ROW_STEP;
  if (_lastSetSelRow < 0) {
    lv_anim_del(_setSelBar, animSetY);
    lv_obj_set_y(_setSelBar, targetY);
  } else if (_lastSetSelRow != selRow || _lastSetStart != startIdx) {
    int32_t curY = lv_obj_get_y(_setSelBar);
    animateCoord(_setSelBar, animSetY, curY, targetY, 115);
  }
  _lastSetStart = startIdx;
  _lastSetSelRow = selRow;

  setLabelTextIfChanged(_lblBotLeft, "[L] Chọn mục | Giữ: Lưu");
  setLabelTextIfChanged(_lblBotRight, "[R] Thay đổi");
}
