#ifndef SRS_ENGINE_H
#define SRS_ENGINE_H

#include <Arduino.h>
#include <stdint.h>
#include "StorageManager.h"
#include "TimeManager.h"

enum SRSGrade : uint8_t {
  GRADE_AGAIN    = 0,
  GRADE_HARD     = 1,
  GRADE_GOOD     = 2,
  GRADE_EASY     = 3,
  GRADE_MASTERED = 4
};

class SRSEngine {
public:
  SRSEngine();
  ~SRSEngine();

  bool begin(StorageManager* storage, TimeManager* timeMgr);
  void buildSessionQueue();
  uint16_t addExtraCards(uint16_t count);

  bool hasCurrentCard() const { return _queueCount > 0; }
  uint16_t getCurrentCardIndex() const;
  const VocabCard& getCurrentCard() const;
  const CardProgress& getCurrentProgress() const;

  void rateCurrentCard(SRSGrade grade);
  uint16_t previewInterval(const CardProgress& progress, SRSGrade grade) const;

  uint16_t getDueRemaining() const;
  uint16_t getNewRemaining() const;
  uint16_t getTotalRemaining() const { return static_cast<uint16_t>(_queueCount); }
  uint16_t getSessionProgressPermille() const;
  uint16_t getMasteredCount() const;
  uint16_t getLearnedCount() const;
  uint16_t getActiveTotalCount() const;

private:
  StorageManager* _storage;
  TimeManager*    _timeMgr;
  uint16_t*       _queue;
  size_t          _queueCap;
  size_t          _queueCount;
  uint16_t        _sessionInitialTotal;

  void allocateQueue(size_t capacity);
  void computeNextState(CardProgress& p, SRSGrade grade, uint32_t today) const;
  bool isInQueue(uint16_t cardIndex) const;
};

#endif // SRS_ENGINE_H
