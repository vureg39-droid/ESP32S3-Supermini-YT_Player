#ifndef STORAGE_MANAGER_H
#define STORAGE_MANAGER_H

#include <Arduino.h>
#include <stdint.h>
#include "PinConfig.h"

struct __attribute__((packed)) CardProgress {
  uint16_t id;
  uint8_t  reps;
  uint16_t interval;
  uint16_t ease_x100; // Mac dinh 250 (= 2.50), toi thieu 130
  uint32_t dueDay;    // UnixTime / 86400
};

static_assert(sizeof(CardProgress) == 11, "CardProgress size must be 11 bytes");

struct VocabCard {
  uint16_t    id;
  uint8_t     categoryIdx;
  const char* hanzi;
  const char* pinyin;
  const char* meaning;
  const char* category;
  const char* exampleZh;
  const char* exampleVi;
};

struct AppConfig {
  uint8_t  brightness;        // 10..100
  uint16_t dailyNewLimit;     // 5..100
  uint8_t  sleepTimeoutMin;   // 0 (Tat) hoac 1..30 phut
  bool     flipScreen;        // false: chuan (rotation 3), true: xoay 180 do (rotation 1)
  char     wifiSsid[64];
  char     wifiPass[64];
  char     serverUrl[128];    // Vi du: http://192.168.1.10:5000
  char     activeCategory[32];// "" = Tat ca cap do
};

class StorageManager {
public:
  StorageManager();
  ~StorageManager();

  bool begin();
  bool reloadAll();

  size_t getCardCount() const { return _cardCount; }
  const VocabCard& getCard(size_t index) const { return _cards[index]; }
  const CardProgress& getProgress(size_t index) const { return _progress[index]; }
  CardProgress& getProgressMut(size_t index) { return _progress[index]; }

  size_t getCategoryCount() const { return _categoryCount; }
  const char* getCategoryName(size_t index) const;
  int8_t getActiveCategoryIndex() const { return _activeCategoryIdx; }
  bool cardMatchesCategory(size_t cardIdx, const char* cat) const;
  bool cardMatchesActiveCategory(size_t cardIdx) const;
  uint16_t getCategoryTotalCount(const char* cat) const;
  uint16_t getCategoryTotalCountByIdx(int8_t catIdx) const;
  uint16_t getCategoryDueCount(const char* cat, uint32_t today) const;
  uint16_t getCategoryNewCount(const char* cat) const;
  void computeCategoryDueCounts(uint32_t today, uint16_t outPerCat[MAX_CATEGORIES], uint16_t& outTotalDue) const;

  int findIndexById(uint16_t id) const;
  bool isUsingPsram() const { return _usingPsram; }

  void markProgressDirty();
  bool isProgressDirty() const { return _progressDirty; }
  bool flushProgressIfDirty(bool force = false);
  bool saveProgressAtomic();
  bool resetAllProgress();
  bool replaceVocabFromTempFile();

  const AppConfig& getConfig() const { return _config; }
  void setConfig(const AppConfig& cfg);
  void saveConfig();
  void loadConfig();

private:
  char*         _vocabTextBuf;
  VocabCard*    _cards;
  CardProgress* _progress;
  size_t        _cardCount;
  const char*   _categories[MAX_CATEGORIES];
  uint16_t      _catTotalCount[MAX_CATEGORIES];
  size_t        _categoryCount;
  int8_t        _activeCategoryIdx;
  bool          _idsSorted;
  bool          _usingPsram;
  bool          _progressDirty;
  uint16_t      _dirtyCount;
  uint32_t      _lastDirtyMs;
  AppConfig     _config;

  void* allocMem(size_t bytes);
  void  freeBuffers();
  bool  loadVocabToPSRAM();
  bool  loadProgress();
  void  rebuildCategoryIndex();
  void  updateActiveCategoryIndex();
  bool  validateVocabFile(const char* path);
};

#endif // STORAGE_MANAGER_H
