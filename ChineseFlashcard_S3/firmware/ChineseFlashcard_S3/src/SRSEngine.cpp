#include "SRSEngine.h"
#include "PinConfig.h"
#include <esp_heap_caps.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

SRSEngine::SRSEngine()
  : _storage(nullptr),
    _timeMgr(nullptr),
    _queue(nullptr),
    _queueCap(0),
    _queueCount(0),
    _sessionInitialTotal(0) {}

SRSEngine::~SRSEngine() {
  if (_queue != nullptr) {
    free(_queue);
    _queue = nullptr;
  }
}

void SRSEngine::allocateQueue(size_t capacity) {
  if (_queue != nullptr && _queueCap >= capacity) {
    return;
  }
  if (_queue != nullptr) {
    free(_queue);
    _queue = nullptr;
  }
  _queueCap = (capacity > 0) ? capacity : 1;
  size_t bytes = _queueCap * sizeof(uint16_t);
  _queue = psramFound()
             ? static_cast<uint16_t*>(ps_malloc(bytes))
             : static_cast<uint16_t*>(malloc(bytes));
  if (_queue == nullptr) {
    _queueCap = 0;
  }
}

bool SRSEngine::begin(StorageManager* storage, TimeManager* timeMgr) {
  _storage = storage;
  _timeMgr = timeMgr;
  if (_storage == nullptr || _timeMgr == nullptr) {
    return false;
  }
  buildSessionQueue();
  return true;
}

bool SRSEngine::isInQueue(uint16_t cardIndex) const {
  for (size_t i = 0; i < _queueCount; ++i) {
    if (_queue[i] == cardIndex) {
      return true;
    }
  }
  return false;
}

void SRSEngine::buildSessionQueue() {
  _queueCount = 0;
  if (_storage == nullptr || _timeMgr == nullptr) {
    return;
  }

  _timeMgr->checkDayRollover();
  const size_t total = _storage->getCardCount();
  if (total == 0) {
    return;
  }

  allocateQueue(total);
  if (_queue == nullptr) {
    return;
  }

  const uint32_t today = _timeMgr->getCurrentDay();
  const uint16_t dailyLimit = _storage->getConfig().dailyNewLimit;
  const uint16_t newToday = _timeMgr->getNewCardsToday();
  const uint16_t remainingNewQuota = (dailyLimit > newToday) ? (dailyLimit - newToday) : 0;

  // 1. Thu thap cac the den han / qua han trong cap do dang chon
  for (size_t i = 0; i < total; ++i) {
    if (!_storage->cardMatchesActiveCategory(i)) continue;
    const CardProgress& p = _storage->getProgress(i);
    if (p.reps > 0 && p.dueDay <= today) {
      _queue[_queueCount++] = static_cast<uint16_t>(i);
    }
  }

  // Sap xep Shell Sort the qua han lau nhat len dau O(K log^2 K)
  for (size_t gap = _queueCount / 2; gap > 0; gap /= 2) {
    for (size_t i = gap; i < _queueCount; ++i) {
      uint16_t keyIdx = _queue[i];
      uint32_t keyDue = _storage->getProgress(keyIdx).dueDay;
      size_t j = i;
      while (j >= gap && _storage->getProgress(_queue[j - gap]).dueDay > keyDue) {
        _queue[j] = _queue[j - gap];
        j -= gap;
      }
      _queue[j] = keyIdx;
    }
  }

  // 2. Bo sung the moi trong gioi han trong ngay (theo cap do dang chon)
  uint16_t addedNew = 0;
  for (size_t i = 0; i < total && addedNew < remainingNewQuota; ++i) {
    if (!_storage->cardMatchesActiveCategory(i)) continue;
    const CardProgress& p = _storage->getProgress(i);
    if (p.reps == 0 && p.dueDay == 0) {
      _queue[_queueCount++] = static_cast<uint16_t>(i);
      addedNew++;
    }
  }

  _sessionInitialTotal = static_cast<uint16_t>(_queueCount);
  Serial.printf("[SRS] Hang doi phien hoc: %u the (Han muc moi con lai: %u)\n",
                static_cast<unsigned>(_queueCount),
                static_cast<unsigned>(remainingNewQuota));
}

uint16_t SRSEngine::addExtraCards(uint16_t count) {
  if (_storage == nullptr || _timeMgr == nullptr || count == 0) {
    return 0;
  }
  const size_t total = _storage->getCardCount();
  if (total == 0) {
    return 0;
  }
  allocateQueue(total);
  if (_queue == nullptr) {
    return 0;
  }

  uint16_t added = 0;

  // Uu tien lay them the moi chua hoc trong cap do dang chon
  for (size_t i = 0; i < total && added < count; ++i) {
    if (!_storage->cardMatchesActiveCategory(i)) continue;
    const CardProgress& p = _storage->getProgress(i);
    uint16_t idx = static_cast<uint16_t>(i);
    if (p.reps == 0 && p.dueDay == 0 && !isInQueue(idx)) {
      _queue[_queueCount++] = idx;
      added++;
    }
  }

  // Neu het the moi, cho phep on tu do cac the co dueDay som nhat trong cap do
  while (added < count && _queueCount < total) {
    int bestIdx = -1;
    uint32_t bestDue = UINT32_MAX;
    for (size_t i = 0; i < total; ++i) {
      if (!_storage->cardMatchesActiveCategory(i)) continue;
      uint16_t idx = static_cast<uint16_t>(i);
      if (isInQueue(idx)) continue;
      uint32_t d = _storage->getProgress(i).dueDay;
      if (d < bestDue) {
        bestDue = d;
        bestIdx = static_cast<int>(i);
      }
    }
    if (bestIdx < 0) {
      break;
    }
    _queue[_queueCount++] = static_cast<uint16_t>(bestIdx);
    added++;
  }

  if (added > 0) {
    if (_queueCount == added) {
      _sessionInitialTotal = static_cast<uint16_t>(_queueCount);
    } else {
      _sessionInitialTotal = static_cast<uint16_t>(_sessionInitialTotal + added);
    }
  }
  return added;
}

uint16_t SRSEngine::getCurrentCardIndex() const {
  if (_queueCount == 0 || _queue == nullptr) {
    return 0;
  }
  return _queue[0];
}

const VocabCard& SRSEngine::getCurrentCard() const {
  return _storage->getCard(getCurrentCardIndex());
}

const CardProgress& SRSEngine::getCurrentProgress() const {
  return _storage->getProgress(getCurrentCardIndex());
}

void SRSEngine::computeNextState(CardProgress& p, SRSGrade grade, uint32_t today) const {
  uint16_t ease = p.ease_x100;
  if (ease < MIN_EASE_X100) ease = DEFAULT_EASE_X100;

  switch (grade) {
    case GRADE_AGAIN: {
      p.reps = 0;
      p.interval = 0;
      p.ease_x100 = (ease > MIN_EASE_X100 + 20) ? (ease - 20) : MIN_EASE_X100;
      p.dueDay = today;
      break;
    }
    case GRADE_HARD: {
      uint16_t nextInt = (p.reps == 0)
                           ? 1
                           : static_cast<uint16_t>(fmaxf(1.0f, roundf(p.interval * 1.2f)));
      p.interval = nextInt;
      p.ease_x100 = (ease > MIN_EASE_X100 + 15) ? (ease - 15) : MIN_EASE_X100;
      if (p.reps < 255) p.reps++;
      p.dueDay = today + p.interval;
      break;
    }
    case GRADE_GOOD: {
      uint16_t nextInt = 1;
      if (p.reps == 0) {
        nextInt = 1;
      } else if (p.reps == 1) {
        nextInt = 6;
      } else {
        float scaled = p.interval * (ease / 100.0f);
        uint16_t calc = static_cast<uint16_t>(roundf(scaled));
        nextInt = (calc > p.interval) ? calc : (p.interval + 1);
      }
      p.interval = nextInt;
      p.ease_x100 = ease;
      if (p.reps < 255) p.reps++;
      p.dueDay = today + p.interval;
      break;
    }
    case GRADE_EASY: {
      uint16_t nextInt = 4;
      if (p.reps == 0) {
        nextInt = 4;
      } else {
        float base = (p.interval == 0) ? 1.0f : static_cast<float>(p.interval);
        float scaled = base * (ease / 100.0f) * 1.3f;
        uint16_t calc = static_cast<uint16_t>(roundf(scaled));
        nextInt = (calc > p.interval + 1) ? calc : (p.interval + 2);
      }
      p.interval = nextInt;
      p.ease_x100 = (ease + 15 <= MAX_EASE_X100) ? (ease + 15) : MAX_EASE_X100;
      if (p.reps < 255) p.reps++;
      p.dueDay = today + p.interval;
      break;
    }
    case GRADE_MASTERED: {
      uint16_t nextInt = (p.interval < 30)
                           ? 30
                           : ((p.interval <= 1825) ? static_cast<uint16_t>(p.interval * 2) : 3650);
      p.interval = nextInt;
      p.ease_x100 = (ease < 280)
                      ? 280
                      : ((ease + 15 <= MAX_EASE_X100) ? (ease + 15) : MAX_EASE_X100);
      p.reps = (p.reps < 4) ? 4 : ((p.reps < 255) ? static_cast<uint8_t>(p.reps + 1) : 255);
      p.dueDay = today + p.interval;
      break;
    }
  }
}

uint16_t SRSEngine::previewInterval(const CardProgress& progress, SRSGrade grade) const {
  CardProgress copy = progress;
  uint32_t today = (_timeMgr != nullptr) ? _timeMgr->getCurrentDay() : 0;
  computeNextState(copy, grade, today);
  return copy.interval;
}

void SRSEngine::rateCurrentCard(SRSGrade grade) {
  if (_queueCount == 0 || _storage == nullptr || _timeMgr == nullptr) {
    return;
  }

  _timeMgr->checkDayRollover();
  const uint32_t today = _timeMgr->getCurrentDay();
  const uint16_t cardIdx = _queue[0];
  CardProgress& p = _storage->getProgressMut(cardIdx);
  const bool wasBrandNew = (p.reps == 0 && p.dueDay == 0);

  computeNextState(p, grade, today);

  if (grade == GRADE_AGAIN) {
    // Day lai the vao sau 3 the trong phien hien tai de on lai ngay
    if (_queueCount > 1) {
      size_t insertPos = (_queueCount - 1 >= 3) ? 3 : (_queueCount - 1);
      memmove(&_queue[0], &_queue[1], insertPos * sizeof(uint16_t));
      _queue[insertPos] = cardIdx;
    }
  } else {
    if (_queueCount > 1) {
      memmove(&_queue[0], &_queue[1], (_queueCount - 1) * sizeof(uint16_t));
    }
    _queueCount--;
  }

  if (wasBrandNew) {
    _timeMgr->recordNewCard();
  } else {
    _timeMgr->recordReview();
  }

  _storage->markProgressDirty();
}

uint16_t SRSEngine::getSessionProgressPermille() const {
  if (_sessionInitialTotal == 0) {
    return 1000;
  }
  if (_queueCount >= _sessionInitialTotal) {
    return 0;
  }
  return static_cast<uint16_t>(((_sessionInitialTotal - _queueCount) * 1000UL) / _sessionInitialTotal);
}

uint16_t SRSEngine::getDueRemaining() const {
  if (_storage == nullptr) return 0;
  uint16_t cnt = 0;
  for (size_t i = 0; i < _queueCount; ++i) {
    const CardProgress& p = _storage->getProgress(_queue[i]);
    if (p.reps > 0 || p.dueDay > 0) {
      cnt++;
    }
  }
  return cnt;
}

uint16_t SRSEngine::getNewRemaining() const {
  if (_storage == nullptr) return 0;
  uint16_t cnt = 0;
  for (size_t i = 0; i < _queueCount; ++i) {
    const CardProgress& p = _storage->getProgress(_queue[i]);
    if (p.reps == 0 && p.dueDay == 0) {
      cnt++;
    }
  }
  return cnt;
}

uint16_t SRSEngine::getMasteredCount() const {
  if (_storage == nullptr) return 0;
  uint16_t cnt = 0;
  const size_t total = _storage->getCardCount();
  for (size_t i = 0; i < total; ++i) {
    if (_storage->cardMatchesActiveCategory(i) && _storage->getProgress(i).interval >= 21) {
      cnt++;
    }
  }
  return cnt;
}

uint16_t SRSEngine::getLearnedCount() const {
  if (_storage == nullptr) return 0;
  uint16_t cnt = 0;
  const size_t total = _storage->getCardCount();
  for (size_t i = 0; i < total; ++i) {
    if (_storage->cardMatchesActiveCategory(i) && _storage->getProgress(i).reps > 0) {
      cnt++;
    }
  }
  return cnt;
}

uint16_t SRSEngine::getActiveTotalCount() const {
  if (_storage == nullptr) return 0;
  return _storage->getCategoryTotalCount(_storage->getConfig().activeCategory);
}
