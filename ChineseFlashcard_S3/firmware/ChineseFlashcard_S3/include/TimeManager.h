#ifndef TIME_MANAGER_H
#define TIME_MANAGER_H

#include <Arduino.h>
#include <stdint.h>

class TimeManager {
public:
  TimeManager();

  void begin();
  void tick();

  uint32_t getCurrentDay() const;
  bool     isNtpSynced() const { return _ntpSynced; }
  bool     syncNTP(uint32_t timeoutMs = 8000);
  String   getFormattedDate() const;

  uint16_t getNewCardsToday() const { return _newToday; }
  uint16_t getReviewedToday() const { return _revToday; }

  void recordNewCard();
  void recordReview();
  void flushStatsIfDirty(bool force = false);
  void checkDayRollover();
  void advanceDayManually();
  void resetTodayStats();

private:
  uint32_t _baseDay;
  uint32_t _baseMillis;
  uint32_t _statDay;
  uint16_t _newToday;
  uint16_t _revToday;
  bool     _ntpSynced;
  uint32_t _lastPersistDay;
  bool     _statsDirty;
  uint32_t _lastStatsDirtyMs;

  void loadFromPrefs();
  void saveStatsToPrefs();
};

#endif // TIME_MANAGER_H
