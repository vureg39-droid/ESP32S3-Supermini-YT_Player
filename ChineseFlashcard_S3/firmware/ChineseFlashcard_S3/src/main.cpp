#include <Arduino.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <string.h>

#include "PinConfig.h"
#include "StorageManager.h"
#include "TimeManager.h"
#include "SRSEngine.h"
#include "DisplayUI.h"
#include "WebPortal.h"
#include "LilyLink.h"

enum AppState : uint8_t {
  STATE_HOME = 0,
  STATE_FRONT,
  STATE_BACK,
  STATE_DONE,
  STATE_WEBSYNC,
  STATE_SETTINGS,
  STATE_LINK
};

struct ButtonFsm {
  uint8_t  pin;
  bool     rawState;
  bool     stablePressed;
  uint32_t rawChangeMs;
  uint32_t pressDownMs;
  uint32_t releaseUpMs;
  uint8_t  pendingClicks;
  bool     longFired;
  bool     consumedByCombo;
};

namespace {
  constexpr uint32_t BTN_DEBOUNCE_MS   = 12;
  constexpr uint32_t BTN_DOUBLE_MS     = 230;
  constexpr uint32_t BTN_LONG_MS       = 520;
  constexpr uint32_t BTN_COMBO_MS      = 300;
  constexpr uint8_t  SETTINGS_ITEM_CNT = 8;
}

StorageManager storage;
TimeManager    timeMgr;
SRSEngine      srs;
DisplayUI      displayUI;
WebPortal      webPortal;
LilyLink       lilyLink;

ButtonFsm btnL = {PIN_BTN_LEFT,  false, false, 0, 0, 0, 0, false, false};
ButtonFsm btnR = {PIN_BTN_RIGHT, false, false, 0, 0, 0, 0, false, false};

AppState  appState             = STATE_HOME;
AppState  returnState          = STATE_HOME;
AppState  linkView             = STATE_HOME;
bool      showPinyinHint       = false;
bool      showingExampleDetail = false;
uint8_t   settingsIndex        = 0;
uint8_t   homeIndex            = 0;
bool      confirmReset         = false;
AppConfig editingCfg;
CardAnim  pendingCardAnim      = CARD_ANIM_NONE;
bool      pendingFlipAnim      = false;

uint32_t  lastActivityMs   = 0;
uint32_t  lastBatPollMs    = 0;
uint32_t  lastUsbCheckMs   = 0;
uint32_t  lastTimeTickMs   = 0;
uint32_t  bothDownStartMs  = 0;
bool      lastUsbPlugged   = false;
bool      isDimmed         = false;

void touchActivity();
bool wakeIfDimmed();
bool leftNeedsDoubleClick();
void syncHomeIndexToActiveCategory();
void renderCurrentState();
void enterHomeState();
void enterStudyState();
void enterSettingsState();
void enterWebSyncState();
void enterLinkState();
void enterDeepSleep();
void handleGrade(SRSGrade grade);
void onBothLongPress();
void onLeftClick();
void onLeftDoubleClick();
void onLeftLongPress();
void onRightClick();
void onRightLongPress();
void pollButtons(uint32_t now);

// ============================================================================
// Quan ly nang luong & Hien thi theo trang thai
// ============================================================================

void touchActivity() {
  lastActivityMs = millis();
  if (isDimmed) {
    isDimmed = false;
    displayUI.setBrightness(storage.getConfig().brightness);
  }
}

bool wakeIfDimmed() {
  if (isDimmed) {
    touchActivity();
    return true;
  }
  touchActivity();
  return false;
}

bool leftNeedsDoubleClick() {
  return (appState == STATE_BACK && !showingExampleDetail);
}

void syncHomeIndexToActiveCategory() {
  const char* activeCat = storage.getConfig().activeCategory;
  homeIndex = 0;
  if (activeCat[0] != '\0') {
    for (size_t i = 0; i < storage.getCategoryCount(); ++i) {
      if (strcmp(activeCat, storage.getCategoryName(i)) == 0) {
        homeIndex = static_cast<uint8_t>(i + 1);
        break;
      }
    }
  }
}

void renderCurrentState() {
  if (storage.getCardCount() == 0 &&
      appState != STATE_WEBSYNC &&
      appState != STATE_SETTINGS) {
    pendingCardAnim = CARD_ANIM_NONE;
    pendingFlipAnim = false;
    displayUI.showNoVocabError();
    return;
  }

  const char* activeCat = storage.getConfig().activeCategory;

  switch (appState) {
    case STATE_HOME: {
      displayUI.showHome(homeIndex, storage, timeMgr.getCurrentDay(), timeMgr.getReviewedToday());
      break;
    }

    case STATE_FRONT: {
      if (!srs.hasCurrentCard()) {
        appState = STATE_DONE;
        displayUI.showDone(
          timeMgr.getReviewedToday(),
          timeMgr.getNewCardsToday(),
          srs.getMasteredCount(),
          srs.getActiveTotalCount(),
          activeCat
        );
        break;
      }
      displayUI.showFront(
        srs.getCurrentCard(),
        showPinyinHint,
        srs.getDueRemaining(),
        srs.getNewRemaining(),
        activeCat,
        pendingCardAnim
      );
      break;
    }

    case STATE_BACK: {
      if (!srs.hasCurrentCard()) {
        showingExampleDetail = false;
        appState = STATE_DONE;
        displayUI.showDone(
          timeMgr.getReviewedToday(),
          timeMgr.getNewCardsToday(),
          srs.getMasteredCount(),
          srs.getActiveTotalCount(),
          activeCat
        );
        break;
      }
      if (showingExampleDetail) {
        displayUI.showExampleDetail(
          srs.getCurrentCard(),
          srs.getDueRemaining(),
          srs.getNewRemaining(),
          activeCat
        );
        break;
      }
      const CardProgress& prog = srs.getCurrentProgress();
      uint16_t goodDays = srs.previewInterval(prog, GRADE_GOOD);
      displayUI.showBack(
        srs.getCurrentCard(),
        goodDays,
        srs.getDueRemaining(),
        srs.getNewRemaining(),
        activeCat,
        pendingFlipAnim
      );
      break;
    }

    case STATE_DONE: {
      displayUI.showDone(
        timeMgr.getReviewedToday(),
        timeMgr.getNewCardsToday(),
        srs.getMasteredCount(),
        srs.getActiveTotalCount(),
        activeCat
      );
      break;
    }

    case STATE_SETTINGS: {
      displayUI.showSettings(settingsIndex, editingCfg, confirmReset);
      break;
    }

    case STATE_WEBSYNC: {
      // WebPortal tu cap nhat man hinh khi co thay doi trang thai
      break;
    }
  }

  pendingCardAnim = CARD_ANIM_NONE;
  pendingFlipAnim = false;
}

void enterHomeState() {
  showPinyinHint = false;
  showingExampleDetail = false;
  pendingCardAnim = CARD_ANIM_NONE;
  pendingFlipAnim = false;
  btnL.pendingClicks = 0;
  btnR.pendingClicks = 0;

  if (storage.getCardCount() > 0) {
    syncHomeIndexToActiveCategory();
    displayUI.prepareHomeCache(storage, timeMgr.getCurrentDay());
  }
  displayUI.setSessionProgress(srs.getSessionProgressPermille());
  appState = STATE_HOME;
  renderCurrentState();
}

void enterStudyState() {
  showPinyinHint = false;
  showingExampleDetail = false;
  pendingCardAnim = CARD_ANIM_NONE;
  pendingFlipAnim = false;
  btnL.pendingClicks = 0;
  btnR.pendingClicks = 0;
  appState = srs.hasCurrentCard() ? STATE_FRONT : STATE_DONE;
  displayUI.setSessionProgress(srs.getSessionProgressPermille());
  renderCurrentState();
}

void enterSettingsState() {
  returnState = (appState == STATE_HOME || appState == STATE_DONE) ? appState : STATE_FRONT;
  editingCfg = storage.getConfig();
  settingsIndex = 0;
  confirmReset = false;
  btnL.pendingClicks = 0;
  btnR.pendingClicks = 0;
  appState = STATE_SETTINGS;
  renderCurrentState();
}

void enterWebSyncState() {
  storage.flushProgressIfDirty(true);
  timeMgr.flushStatsIfDirty(true);
  returnState = (appState == STATE_HOME || appState == STATE_DONE) ? appState : STATE_FRONT;
  btnL.pendingClicks = 0;
  btnR.pendingClicks = 0;
  appState = STATE_WEBSYNC;
  webPortal.start(&storage, &timeMgr, &displayUI);
}

void enterLinkState() {
  storage.flushProgressIfDirty(true);
  timeMgr.flushStatsIfDirty(true);
  returnState = (appState == STATE_HOME || appState == STATE_DONE) ? appState : STATE_FRONT;
  linkView = returnState;
  btnL.pendingClicks = 0;
  btnR.pendingClicks = 0;
  if (storage.getCardCount() > 0) {
    syncHomeIndexToActiveCategory();
    displayUI.prepareHomeCache(storage, timeMgr.getCurrentDay());
  }
  appState = STATE_LINK;
  lilyLink.start(&storage, &timeMgr, &displayUI);
}

void enterDeepSleep() {
  displayUI.showSplash("Đang lưu & ngủ...", "Nhấn nút để bật lại");
  delay(200);

  storage.flushProgressIfDirty(true);
  timeMgr.flushStatsIfDirty(true);
  if (lilyLink.isActive()) {
    lilyLink.stop();
  }
  if (webPortal.isActive()) {
    webPortal.stop();
  }
  displayUI.displayOff();

  while (digitalRead(PIN_BTN_LEFT) == LOW || digitalRead(PIN_BTN_RIGHT) == LOW) {
    delay(10);
  }

  rtc_gpio_pullup_en(static_cast<gpio_num_t>(PIN_BTN_LEFT));
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(PIN_BTN_LEFT));
  rtc_gpio_pullup_en(static_cast<gpio_num_t>(PIN_BTN_RIGHT));
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(PIN_BTN_RIGHT));

#ifdef ESP_EXT1_WAKEUP_ANY_LOW
  const uint64_t wakeMask = (1ULL << PIN_BTN_LEFT) | (1ULL << PIN_BTN_RIGHT);
  esp_sleep_enable_ext1_wakeup(wakeMask, ESP_EXT1_WAKEUP_ANY_LOW);
#else
  esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(PIN_BTN_RIGHT), 0);
#endif

  digitalWrite(PIN_POWER_ON, LOW);
  esp_deep_sleep_start();
}

// ============================================================================
// Xu ly su kien 2 nut bam
// ============================================================================

void handleGrade(SRSGrade grade) {
  showingExampleDetail = false;
  displayUI.flashGradeFeedback(static_cast<uint8_t>(grade));
  pendingCardAnim = (grade == GRADE_AGAIN) ? CARD_ANIM_RETRY : CARD_ANIM_NEXT;
  srs.rateCurrentCard(grade);
  displayUI.setSessionProgress(srs.getSessionProgressPermille());
  showPinyinHint = false;
  appState = srs.hasCurrentCard() ? STATE_FRONT : STATE_DONE;
  renderCurrentState();
}

void onBothLongPress() {
  if (wakeIfDimmed()) return;

  if ((appState == STATE_FRONT || appState == STATE_BACK) &&
      storage.getCardCount() > 0 &&
      srs.hasCurrentCard()) {
    uint16_t masteredDays = srs.previewInterval(srs.getCurrentProgress(), GRADE_MASTERED);
    handleGrade(GRADE_MASTERED);
    displayUI.showMasteredToast(masteredDays);
  }
}

void onLeftClick() {
  if (wakeIfDimmed()) return;

  switch (appState) {
    case STATE_HOME: {
      if (storage.getCardCount() == 0) break;
      uint8_t totalItems = static_cast<uint8_t>(1 + storage.getCategoryCount());
      homeIndex = (totalItems > 0) ? ((homeIndex + 1) % totalItems) : 0;
      renderCurrentState();
      break;
    }

    case STATE_FRONT:
      if (storage.getCardCount() > 0 && srs.hasCurrentCard()) {
        showPinyinHint = !showPinyinHint;
        pendingCardAnim = showPinyinHint ? CARD_ANIM_HINT : CARD_ANIM_NONE;
        renderCurrentState();
      }
      break;

    case STATE_BACK:
      if (showingExampleDetail) {
        showingExampleDetail = false;
        pendingFlipAnim = false;
        renderCurrentState();
      } else {
        handleGrade(GRADE_AGAIN);
      }
      break;

    case STATE_DONE:
      enterHomeState();
      break;

    case STATE_SETTINGS:
      confirmReset = false;
      settingsIndex = (settingsIndex + 1) % SETTINGS_ITEM_CNT;
      renderCurrentState();
      break;

    case STATE_WEBSYNC:
      if (webPortal.didVocabChange()) {
        webPortal.clearVocabChanged();
        srs.buildSessionQueue();
      }
      webPortal.stop();
      enterHomeState();
      break;

    case STATE_LINK:
      if (lilyLink.isScreenBlanked()) {
        lilyLink.setScreenBlanked(false);
        lilyLink.pushFullState(
          static_cast<uint8_t>(linkView),
          homeIndex, showPinyinHint, showingExampleDetail, srs, nullptr, false
        );
        break;
      }
      lilyLink.stop();
      enterHomeState();
      break;
  }
}

void onLeftDoubleClick() {
  if (wakeIfDimmed()) return;

  if (appState == STATE_BACK) {
    if (showingExampleDetail) {
      showingExampleDetail = false;
      pendingFlipAnim = false;
      renderCurrentState();
    } else {
      handleGrade(GRADE_HARD);
    }
  }
}

void onLeftLongPress() {
  if (wakeIfDimmed()) return;

  if (appState == STATE_HOME || appState == STATE_DONE) {
    enterSettingsState();
  } else if (appState == STATE_FRONT || appState == STATE_BACK) {
    enterHomeState();
  } else if (appState == STATE_SETTINGS) {
    const uint16_t prevLimit = storage.getConfig().dailyNewLimit;
    storage.setConfig(editingCfg);
    displayUI.setBrightness(editingCfg.brightness);
    displayUI.setFlipped(editingCfg.flipScreen);
    if (editingCfg.dailyNewLimit != prevLimit) {
      srs.buildSessionQueue();
    }
    if (returnState == STATE_HOME) {
      enterHomeState();
    } else {
      appState = (returnState == STATE_DONE || !srs.hasCurrentCard()) ? STATE_DONE : STATE_FRONT;
      displayUI.setSessionProgress(srs.getSessionProgressPermille());
      renderCurrentState();
    }
  } else if (appState == STATE_WEBSYNC) {
    if (webPortal.didVocabChange()) {
      webPortal.clearVocabChanged();
      srs.buildSessionQueue();
    }
    webPortal.stop();
    enterHomeState();
  } else if (appState == STATE_LINK) {
    lilyLink.stop();
    enterHomeState();
  }
}

void onRightClick() {
  if (wakeIfDimmed()) return;

  switch (appState) {
    case STATE_HOME: {
      if (storage.getCardCount() == 0) break;
      AppConfig cfg = storage.getConfig();
      if (homeIndex == 0) {
        cfg.activeCategory[0] = '\0';
      } else {
        strlcpy(cfg.activeCategory, storage.getCategoryName(homeIndex - 1), sizeof(cfg.activeCategory));
      }
      storage.setConfig(cfg);
      editingCfg = cfg;
      srs.buildSessionQueue();
      enterStudyState();
      break;
    }

    case STATE_FRONT:
      if (storage.getCardCount() > 0 && srs.hasCurrentCard()) {
        appState = STATE_BACK;
        pendingFlipAnim = true;
        renderCurrentState();
      }
      break;

    case STATE_BACK:
      if (showingExampleDetail) {
        showingExampleDetail = false;
        pendingFlipAnim = false;
        renderCurrentState();
      } else {
        handleGrade(GRADE_GOOD);
      }
      break;

    case STATE_DONE:
      if (storage.getCardCount() > 0) {
        uint16_t added = srs.addExtraCards(10);
        if (added > 0) {
          showPinyinHint = false;
          pendingCardAnim = CARD_ANIM_NEXT;
          appState = STATE_FRONT;
          displayUI.setSessionProgress(srs.getSessionProgressPermille());
          renderCurrentState();
        }
      }
      break;

    case STATE_SETTINGS:
      switch (settingsIndex) {
        case 0: { // Do sang: 20 -> 40 -> 60 -> 80 -> 100
          uint8_t nextB = editingCfg.brightness + 20;
          if (nextB > 100) nextB = 20;
          editingCfg.brightness = nextB;
          displayUI.setBrightness(editingCfg.brightness);
          break;
        }
        case 1: { // Xoay man hinh 180 do: Tat <-> Bat
          editingCfg.flipScreen = !editingCfg.flipScreen;
          displayUI.setFlipped(editingCfg.flipScreen);
          break;
        }
        case 2: { // Tu moi / ngay: 10 -> 20 -> 30 -> 50 -> 5
          if (editingCfg.dailyNewLimit < 10) editingCfg.dailyNewLimit = 10;
          else if (editingCfg.dailyNewLimit < 20) editingCfg.dailyNewLimit = 20;
          else if (editingCfg.dailyNewLimit < 30) editingCfg.dailyNewLimit = 30;
          else if (editingCfg.dailyNewLimit < 50) editingCfg.dailyNewLimit = 50;
          else editingCfg.dailyNewLimit = 5;
          break;
        }
        case 3: { // Tu ngu: 1 -> 3 -> 5 -> 10 -> 0 (Tat)
          if (editingCfg.sleepTimeoutMin == 0) editingCfg.sleepTimeoutMin = 1;
          else if (editingCfg.sleepTimeoutMin < 3) editingCfg.sleepTimeoutMin = 3;
          else if (editingCfg.sleepTimeoutMin < 5) editingCfg.sleepTimeoutMin = 5;
          else if (editingCfg.sleepTimeoutMin < 10) editingCfg.sleepTimeoutMin = 10;
          else editingCfg.sleepTimeoutMin = 0;
          break;
        }
        case 4: { // Ket noi S3 Mini
          storage.setConfig(editingCfg);
          enterLinkState();
          return;
        }
        case 5: { // Dong bo Wi-Fi
          storage.setConfig(editingCfg);
          enterWebSyncState();
          return;
        }
        case 6: { // Ngu sau ngay
          storage.setConfig(editingCfg);
          enterDeepSleep();
          return;
        }
        case 7: { // Xoa tien do hoc (xac nhan 2 lan)
          if (!confirmReset) {
            confirmReset = true;
          } else {
            confirmReset = false;
            storage.resetAllProgress();
            timeMgr.resetTodayStats();
            srs.buildSessionQueue();
            displayUI.prepareHomeCache(storage, timeMgr.getCurrentDay());
            displayUI.showSplash("Đã xóa toàn bộ tiến độ!", "Đang tải lại...");
            delay(800);
          }
          break;
        }
      }
      renderCurrentState();
      break;

    case STATE_WEBSYNC:
      webPortal.syncWithLanServer();
      if (webPortal.didVocabChange()) {
        webPortal.clearVocabChanged();
        srs.buildSessionQueue();
        displayUI.prepareHomeCache(storage, timeMgr.getCurrentDay());
      }
      break;

    case STATE_LINK:
      if (lilyLink.isScreenBlanked()) {
        lilyLink.setScreenBlanked(false);
        lilyLink.pushFullState(
          static_cast<uint8_t>(linkView),
          homeIndex, showPinyinHint, showingExampleDetail, srs, nullptr, false
        );
      } else if (lilyLink.isClientConnected()) {
        lilyLink.setScreenBlanked(true);
        lilyLink.pushFullState(
          static_cast<uint8_t>(linkView),
          homeIndex, showPinyinHint, showingExampleDetail, srs, nullptr, false
        );
      }
      break;
  }
}

void onRightLongPress() {
  if (wakeIfDimmed()) return;

  if (appState == STATE_BACK) {
    showingExampleDetail = !showingExampleDetail;
    pendingFlipAnim = false;
    renderCurrentState();
  } else if (appState == STATE_HOME || appState == STATE_FRONT || appState == STATE_DONE) {
    enterWebSyncState();
  }
}

void pollButtons(uint32_t now) {
  auto updateDebounce = [&](ButtonFsm& b) {
    bool raw = (digitalRead(b.pin) == LOW);
    if (raw != b.rawState) {
      b.rawState = raw;
      b.rawChangeMs = now;
    }
    if (raw != b.stablePressed && (now - b.rawChangeMs >= BTN_DEBOUNCE_MS)) {
      b.stablePressed = raw;
      if (b.stablePressed) {
        b.pressDownMs = now;
        b.longFired = false;
        b.consumedByCombo = false;
      } else {
        if (b.longFired || b.consumedByCombo) {
          b.longFired = false;
          b.consumedByCombo = false;
          b.pendingClicks = 0;
        } else {
          bool allowDbl = (&b == &btnL) && leftNeedsDoubleClick();
          if (!allowDbl) {
            b.pendingClicks = 0;
            if (&b == &btnL) onLeftClick();
            else onRightClick();
          } else if (b.pendingClicks == 1 && (now - b.releaseUpMs <= BTN_DOUBLE_MS)) {
            b.pendingClicks = 0;
            onLeftDoubleClick();
          } else {
            b.pendingClicks = 1;
            b.releaseUpMs = now;
          }
        }
      }
    }
  };

  updateDebounce(btnL);
  updateDebounce(btnR);

  // To hop giu dong thoi [L + R] (>= 300ms) khong nuot click khi nhan goi nhau ngan
  if (btnL.stablePressed && btnR.stablePressed &&
      !btnL.consumedByCombo && !btnR.consumedByCombo &&
      !btnL.longFired && !btnR.longFired) {
    if (bothDownStartMs == 0) {
      bothDownStartMs = now;
    } else if (now - bothDownStartMs >= BTN_COMBO_MS) {
      btnL.consumedByCombo = true;
      btnR.consumedByCombo = true;
      btnL.pendingClicks = 0;
      btnR.pendingClicks = 0;
      bothDownStartMs = 0;
      onBothLongPress();
    }
  } else {
    bothDownStartMs = 0;
  }

  // Giu lau don nut (chi kich hoat khi nut kia khong bam)
  if (btnL.stablePressed && !btnR.stablePressed && !btnL.longFired && !btnL.consumedByCombo) {
    if (now - btnL.pressDownMs >= BTN_LONG_MS) {
      btnL.longFired = true;
      btnL.pendingClicks = 0;
      onLeftLongPress();
    }
  }
  if (btnR.stablePressed && !btnL.stablePressed && !btnR.longFired && !btnR.consumedByCombo) {
    if (now - btnR.pressDownMs >= BTN_LONG_MS) {
      btnR.longFired = true;
      btnR.pendingClicks = 0;
      onRightLongPress();
    }
  }

  // Het thoi gian cho double-click -> kich hoat single click
  if (!btnL.stablePressed && btnL.pendingClicks == 1) {
    if (!leftNeedsDoubleClick() || (now - btnL.releaseUpMs >= BTN_DOUBLE_MS)) {
      btnL.pendingClicks = 0;
      onLeftClick();
    }
  }
}

// ============================================================================
// setup() & loop()
// ============================================================================

void setup() {
  // BAT BUOC: Cap nguon giu mach va man hinh ngay lap tuc khi chay bang pin LiPo
  pinMode(PIN_POWER_ON, OUTPUT);
  digitalWrite(PIN_POWER_ON, HIGH);

  pinMode(PIN_BTN_LEFT, INPUT_PULLUP);
  pinMode(PIN_BTN_RIGHT, INPUT_PULLUP);

  Serial.begin(115200);
  delay(50);
  Serial.println("\n=== ChineseFlashcard_S3 Booting ===");

  displayUI.begin();
  displayUI.showSplash("Flashcard Tiếng Trung", "Đang nạp từ vựng...");

  storage.begin();
  timeMgr.begin();
  displayUI.setFlipped(storage.getConfig().flipScreen);
  displayUI.setBrightness(storage.getConfig().brightness);

  srs.begin(&storage, &timeMgr);

  lastActivityMs = millis();
  lastBatPollMs = lastActivityMs;
  lastUsbCheckMs = lastActivityMs;
  lastTimeTickMs = lastActivityMs;
  lastUsbPlugged = displayUI.isUsbPowered();

  enterHomeState();
}

void loop() {
  uint32_t now = millis();
  pollButtons(now);

  if (now - lastTimeTickMs >= 1000) {
    lastTimeTickMs = now;
    timeMgr.tick();
  }
  uint32_t nextLvMs = displayUI.loop();

  if (appState == STATE_WEBSYNC) {
    webPortal.handleClient();
  } else if (appState == STATE_LINK) {
    LilyLinkCmd cmd{};
    bool dirtySync = false;
    char linkToast[48] = {0};
    bool triggerTts = false;

    while (lilyLink.poll(cmd)) {
      switch (cmd.type) {
        case LILY_CMD_SYNC:
          dirtySync = true;
          break;
        case LILY_CMD_HOME_NAV:
          if (storage.getCardCount() > 0) {
            uint8_t totalItems = static_cast<uint8_t>(1 + storage.getCategoryCount());
            if (totalItems > 0) {
              int next = (static_cast<int>(homeIndex) + cmd.arg) % totalItems;
              if (next < 0) next += totalItems;
              homeIndex = static_cast<uint8_t>(next);
            }
            linkView = STATE_HOME;
            dirtySync = true;
          }
          break;
        case LILY_CMD_HOME_SEL:
          if (storage.getCardCount() > 0) {
            AppConfig cfg = storage.getConfig();
            if (homeIndex == 0) cfg.activeCategory[0] = '\0';
            else strlcpy(cfg.activeCategory, storage.getCategoryName(homeIndex - 1), sizeof(cfg.activeCategory));
            storage.setConfig(cfg);
            editingCfg = cfg;
            srs.buildSessionQueue();
            showPinyinHint = false;
            showingExampleDetail = false;
            linkView = srs.hasCurrentCard() ? STATE_FRONT : STATE_DONE;
            triggerTts = (linkView == STATE_FRONT);
            dirtySync = true;
          }
          break;
        case LILY_CMD_FLIP:
          if (storage.getCardCount() > 0 && srs.hasCurrentCard()) {
            showingExampleDetail = false;
            linkView = STATE_BACK;
            dirtySync = true;
          }
          break;
        case LILY_CMD_HINT:
          if (linkView == STATE_FRONT && storage.getCardCount() > 0 && srs.hasCurrentCard()) {
            showPinyinHint = !showPinyinHint;
            dirtySync = true;
          }
          break;
        case LILY_CMD_GRADE:
          if (storage.getCardCount() > 0 && srs.hasCurrentCard()) {
            uint8_t g = static_cast<uint8_t>(cmd.arg);
            if (g > GRADE_MASTERED) g = GRADE_GOOD;
            if (g == GRADE_MASTERED) {
              uint16_t d = srs.previewInterval(srs.getCurrentProgress(), GRADE_MASTERED);
              snprintf(linkToast, sizeof(linkToast), "Đã thuộc (%u ngày)", static_cast<unsigned>(d));
            }
            showingExampleDetail = false;
            showPinyinHint = false;
            srs.rateCurrentCard(static_cast<SRSGrade>(g));
            linkView = srs.hasCurrentCard() ? STATE_FRONT : STATE_DONE;
            triggerTts = (linkView == STATE_FRONT);
            dirtySync = true;
          }
          break;
        case LILY_CMD_EXAMPLE:
          if (linkView == STATE_BACK && storage.getCardCount() > 0 && srs.hasCurrentCard()) {
            showingExampleDetail = !showingExampleDetail;
            dirtySync = true;
          }
          break;
        case LILY_CMD_EXTRA:
          if (storage.getCardCount() > 0) {
            uint16_t added = srs.addExtraCards(10);
            if (added > 0) {
              showPinyinHint = false;
              showingExampleDetail = false;
              linkView = STATE_FRONT;
              triggerTts = true;
              dirtySync = true;
            }
          }
          break;
        case LILY_CMD_GO_HOME:
          showPinyinHint = false;
          showingExampleDetail = false;
          if (storage.getCardCount() > 0) {
            syncHomeIndexToActiveCategory();
            displayUI.prepareHomeCache(storage, timeMgr.getCurrentDay());
          }
          linkView = STATE_HOME;
          dirtySync = true;
          break;
        case LILY_CMD_SCREEN:
          lilyLink.setScreenBlanked(cmd.arg != 0 ? (cmd.arg > 0) : !lilyLink.isScreenBlanked());
          dirtySync = true;
          break;
        default:
          break;
      }
    }

    if (dirtySync) {
      uint8_t mode = 0;
      if (linkView == STATE_FRONT) mode = 1;
      else if (linkView == STATE_BACK) mode = 2;
      else if (linkView == STATE_DONE) mode = 3;
      lilyLink.pushFullState(mode, homeIndex, showPinyinHint, showingExampleDetail, srs, linkToast, triggerTts);
    }
  }

  // Ghi tien do tre khi he thong dang ranh (khong ghi luc dang chay hoat canh 60 FPS)
  if (!displayUI.isAnimating()) {
    storage.flushProgressIfDirty(false);
    timeMgr.flushStatsIfDirty(false);
  }

  // Phat hien cam/rut cong USB may tinh tuc thi (0.5s), khong ton chi phi ADC
  if (now - lastUsbCheckMs >= 500) {
    lastUsbCheckMs = now;
    bool usbNow = displayUI.isUsbPowered();
    if (usbNow != lastUsbPlugged) {
      lastUsbPlugged = usbNow;
      lastBatPollMs = now;
      displayUI.refreshBatteryIndicator();
    }
  }

  // Cap nhat muc pin LiPo moi 10 giay (bo qua do ADC khi dang cam USB may tinh)
  if (now - lastBatPollMs >= 10000) {
    lastBatPollMs = now;
    if (!lastUsbPlugged) {
      displayUI.refreshBatteryIndicator();
    }
  }

  // Tiet kiem pin: giam do sang va Deep Sleep khi khong thao tac
  if (appState != STATE_WEBSYNC && appState != STATE_LINK) {
    uint32_t idleMs = now - lastActivityMs;
    if (!isDimmed && idleMs >= IDLE_DIM_MS) {
      isDimmed = true;
      displayUI.setBrightness(15);
    }

    uint8_t sleepMin = storage.getConfig().sleepTimeoutMin;
    if (sleepMin > 0 && idleMs >= static_cast<uint32_t>(sleepMin) * 60000UL) {
      enterDeepSleep();
    }
  }

  const bool btnActive = btnL.rawState || btnR.rawState || btnL.stablePressed || btnR.stablePressed || (btnL.pendingClicks > 0);
  if (btnActive || displayUI.isAnimating()) {
    delay(1);
  } else if (appState == STATE_WEBSYNC || appState == STATE_LINK) {
    delay(2);
  } else {
    uint32_t waitMs = (nextLvMs < 1) ? 1 : ((nextLvMs > 2) ? 2 : nextLvMs);
    delay(waitMs);
  }
}
