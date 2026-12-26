#include "TimeManager.h"
#include "PinConfig.h"
#include <Preferences.h>
#include <time.h>

namespace {
  const char* NVS_NAMESPACE_TIME = "fc_time";
  const time_t VALID_EPOCH_THRESHOLD = 1700000000; // ~11/2023
  const uint32_t DEFAULT_OFFLINE_DAY = 20450;      // ~12/2025 neu chua tung sync NTP
}

TimeManager::TimeManager()
  : _baseDay(DEFAULT_OFFLINE_DAY),
    _baseMillis(0),
    _statDay(DEFAULT_OFFLINE_DAY),
    _newToday(0),
    _revToday(0),
    _ntpSynced(false),
    _lastPersistDay(0),
    _statsDirty(false),
    _lastStatsDirtyMs(0) {}

void TimeManager::begin() {
  loadFromPrefs();
  _baseMillis = millis();

  // Kiem tra RTC noi bo co giu duoc gio sau Deep Sleep khong
  time_t nowSec = time(nullptr);
  if (nowSec >= VALID_EPOCH_THRESHOLD) {
    uint32_t rtcDay = static_cast<uint32_t>((nowSec + NTP_GMT_OFFSET_SEC) / 86400L);
    if (rtcDay >= _baseDay) {
      _baseDay = rtcDay;
      _ntpSynced = true;
    }
  }

  _lastPersistDay = getCurrentDay();
  checkDayRollover();
}

void TimeManager::loadFromPrefs() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE_TIME, true);
  _baseDay  = prefs.getUInt("baseDay", DEFAULT_OFFLINE_DAY);
  _statDay  = prefs.getUInt("statDay", _baseDay);
  _newToday = prefs.getUShort("newToday", 0);
  _revToday = prefs.getUShort("revToday", 0);
  prefs.end();

  if (_baseDay < 19000) {
    _baseDay = DEFAULT_OFFLINE_DAY;
  }
}

void TimeManager::saveStatsToPrefs() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE_TIME, false);
  prefs.putUInt("baseDay", _baseDay);
  prefs.putUInt("statDay", _statDay);
  prefs.putUShort("newToday", _newToday);
  prefs.putUShort("revToday", _revToday);
  prefs.end();
  _statsDirty = false;
}

void TimeManager::flushStatsIfDirty(bool force) {
  if (!_statsDirty) {
    return;
  }
  if (!force && (millis() - _lastStatsDirtyMs) < 4500UL) {
    return;
  }
  saveStatsToPrefs();
}

uint32_t TimeManager::getCurrentDay() const {
  time_t nowSec = time(nullptr);
  if (nowSec >= VALID_EPOCH_THRESHOLD) {
    return static_cast<uint32_t>((nowSec + NTP_GMT_OFFSET_SEC) / 86400L);
  }
  uint32_t elapsedDays = (millis() - _baseMillis) / 86400000UL;
  return _baseDay + elapsedDays;
}

void TimeManager::tick() {
  uint32_t curDay = getCurrentDay();
  if (curDay != _lastPersistDay) {
    _lastPersistDay = curDay;
    _baseDay = curDay;
    _baseMillis = millis();
    checkDayRollover();
  }
}

void TimeManager::checkDayRollover() {
  uint32_t curDay = getCurrentDay();
  if (curDay > _statDay) {
    _statDay = curDay;
    _newToday = 0;
    _revToday = 0;
    _baseDay = curDay;
    _baseMillis = millis();
    saveStatsToPrefs();
  }
}

bool TimeManager::syncNTP(uint32_t timeoutMs) {
  configTime(NTP_GMT_OFFSET_SEC, 0, NTP_SERVER_1, NTP_SERVER_2);
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    time_t nowSec = time(nullptr);
    if (nowSec >= VALID_EPOCH_THRESHOLD) {
      _ntpSynced = true;
      _baseDay = static_cast<uint32_t>((nowSec + NTP_GMT_OFFSET_SEC) / 86400L);
      _baseMillis = millis();
      _lastPersistDay = _baseDay;
      if (_statDay > _baseDay) {
        _statDay = _baseDay;
      }
      checkDayRollover();
      saveStatsToPrefs();
      Serial.printf("[Time] NTP sync OK, day=%lu (%s)\n",
                    static_cast<unsigned long>(_baseDay),
                    getFormattedDate().c_str());
      return true;
    }
    delay(50);
  }
  Serial.println("[Time] NTP sync timeout.");
  return false;
}

String TimeManager::getFormattedDate() const {
  time_t nowSec = time(nullptr);
  if (nowSec >= VALID_EPOCH_THRESHOLD) {
    struct tm tmInfo;
    localtime_r(&nowSec, &tmInfo);
    char buf[24];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
             tmInfo.tm_year + 1900, tmInfo.tm_mon + 1, tmInfo.tm_mday,
             tmInfo.tm_hour, tmInfo.tm_min);
    return String(buf);
  }
  char buf[24];
  snprintf(buf, sizeof(buf), "Day #%lu (Offline)", static_cast<unsigned long>(getCurrentDay()));
  return String(buf);
}

void TimeManager::recordNewCard() {
  checkDayRollover();
  _newToday++;
  _revToday++;
  _statsDirty = true;
  _lastStatsDirtyMs = millis();
}

void TimeManager::recordReview() {
  checkDayRollover();
  _revToday++;
  _statsDirty = true;
  _lastStatsDirtyMs = millis();
}

void TimeManager::advanceDayManually() {
  _baseDay = getCurrentDay() + 1;
  _baseMillis = millis();
  checkDayRollover();
}

void TimeManager::resetTodayStats() {
  _statDay = getCurrentDay();
  _newToday = 0;
  _revToday = 0;
  saveStatsToPrefs();
}
