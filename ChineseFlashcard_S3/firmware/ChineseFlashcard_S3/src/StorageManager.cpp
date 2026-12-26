#include "StorageManager.h"
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <stdlib.h>

namespace {
  const char* NVS_NAMESPACE_CFG = "fc_cfg";
}

StorageManager::StorageManager()
  : _vocabTextBuf(nullptr),
    _cards(nullptr),
    _progress(nullptr),
    _cardCount(0),
    _categoryCount(0),
    _activeCategoryIdx(-1),
    _idsSorted(true),
    _usingPsram(false),
    _progressDirty(false),
    _dirtyCount(0),
    _lastDirtyMs(0) {
  memset(&_config, 0, sizeof(_config));
  memset(_categories, 0, sizeof(_categories));
  memset(_catTotalCount, 0, sizeof(_catTotalCount));
  _config.brightness = DEFAULT_BRIGHTNESS;
  _config.dailyNewLimit = DEFAULT_DAILY_NEW;
  _config.sleepTimeoutMin = DEFAULT_SLEEP_MIN;
}

StorageManager::~StorageManager() {
  freeBuffers();
}

void* StorageManager::allocMem(size_t bytes) {
  if (bytes == 0) {
    bytes = 1;
  }
  if (psramFound()) {
    void* ptr = ps_malloc(bytes);
    if (ptr != nullptr) {
      _usingPsram = true;
      return ptr;
    }
  }
  _usingPsram = false;
  Serial.println("[Storage] Canh bao: Khong cap phat duoc PSRAM, dung heap thuong.");
  return malloc(bytes);
}

void StorageManager::freeBuffers() {
  if (_progress != nullptr) {
    free(_progress);
    _progress = nullptr;
  }
  if (_cards != nullptr) {
    free(_cards);
    _cards = nullptr;
  }
  if (_vocabTextBuf != nullptr) {
    free(_vocabTextBuf);
    _vocabTextBuf = nullptr;
  }
  _cardCount = 0;
  _categoryCount = 0;
  _activeCategoryIdx = -1;
  _idsSorted = true;
  _progressDirty = false;
  _dirtyCount = 0;
  _lastDirtyMs = 0;
  memset(_categories, 0, sizeof(_categories));
  memset(_catTotalCount, 0, sizeof(_catTotalCount));
}

bool StorageManager::begin() {
  if (!LittleFS.begin(true)) {
    Serial.println("[Storage] Loi mount LittleFS!");
    return false;
  }
  loadConfig();
  return reloadAll();
}

bool StorageManager::reloadAll() {
  freeBuffers();
  if (!loadVocabToPSRAM()) {
    return false;
  }
  loadProgress();
  return true;
}

void StorageManager::loadConfig() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE_CFG, true);
  _config.brightness = prefs.getUChar("bright", DEFAULT_BRIGHTNESS);
  if (_config.brightness < 10 || _config.brightness > 100) {
    _config.brightness = DEFAULT_BRIGHTNESS;
  }
  _config.dailyNewLimit = prefs.getUShort("dailyNew", DEFAULT_DAILY_NEW);
  if (_config.dailyNewLimit < 1 || _config.dailyNewLimit > 500) {
    _config.dailyNewLimit = DEFAULT_DAILY_NEW;
  }
  _config.sleepTimeoutMin = prefs.getUChar("sleepMin", DEFAULT_SLEEP_MIN);
  if (_config.sleepTimeoutMin > 60) {
    _config.sleepTimeoutMin = DEFAULT_SLEEP_MIN;
  }
  _config.flipScreen = prefs.getBool("flip180", false);

  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  String url  = prefs.getString("srvUrl", "");
  String cat  = prefs.getString("activeCat", "");

  strlcpy(_config.wifiSsid, ssid.c_str(), sizeof(_config.wifiSsid));
  strlcpy(_config.wifiPass, pass.c_str(), sizeof(_config.wifiPass));
  strlcpy(_config.serverUrl, url.c_str(), sizeof(_config.serverUrl));
  strlcpy(_config.activeCategory, cat.c_str(), sizeof(_config.activeCategory));
  prefs.end();
}

void StorageManager::saveConfig() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE_CFG, false);
  prefs.putUChar("bright", _config.brightness);
  prefs.putUShort("dailyNew", _config.dailyNewLimit);
  prefs.putUChar("sleepMin", _config.sleepTimeoutMin);
  prefs.putBool("flip180", _config.flipScreen);
  prefs.putString("ssid", _config.wifiSsid);
  prefs.putString("pass", _config.wifiPass);
  prefs.putString("srvUrl", _config.serverUrl);
  prefs.putString("activeCat", _config.activeCategory);
  prefs.end();
}

void StorageManager::setConfig(const AppConfig& cfg) {
  AppConfig nextCfg = cfg;
  if (nextCfg.brightness < 10) nextCfg.brightness = 10;
  if (nextCfg.brightness > 100) nextCfg.brightness = 100;
  if (nextCfg.dailyNewLimit < 1) nextCfg.dailyNewLimit = 1;

  if (memcmp(&_config, &nextCfg, sizeof(AppConfig)) != 0) {
    _config = nextCfg;
    saveConfig();
  }
  updateActiveCategoryIndex();
}

void StorageManager::updateActiveCategoryIndex() {
  _activeCategoryIdx = -1;
  if (_config.activeCategory[0] == '\0') {
    return;
  }
  for (size_t j = 0; j < _categoryCount; ++j) {
    if (strcmp(_categories[j], _config.activeCategory) == 0) {
      _activeCategoryIdx = static_cast<int8_t>(j);
      return;
    }
  }
}

void StorageManager::rebuildCategoryIndex() {
  _categoryCount = 0;
  memset(_categories, 0, sizeof(_categories));
  memset(_catTotalCount, 0, sizeof(_catTotalCount));

  for (size_t i = 0; i < _cardCount; ++i) {
    const char* cat = _cards[i].category;
    if (cat == nullptr || cat[0] == '\0') continue;

    bool exists = false;
    for (size_t j = 0; j < _categoryCount; ++j) {
      if (strcmp(_categories[j], cat) == 0) {
        exists = true;
        break;
      }
    }
    if (!exists && _categoryCount < MAX_CATEGORIES) {
      _categories[_categoryCount++] = cat;
    }
  }

  // Sap xep danh sach cap do theo thu tu tu dien (HSK 1, HSK 2, HSK 3...)
  for (size_t i = 1; i < _categoryCount; ++i) {
    const char* key = _categories[i];
    size_t j = i;
    while (j > 0 && strcmp(_categories[j - 1], key) > 0) {
      _categories[j] = _categories[j - 1];
      j--;
    }
    _categories[j] = key;
  }

  // Gan chi muc cap do O(1) va tinh truoc tong so the theo tung cap do
  for (size_t i = 0; i < _cardCount; ++i) {
    _cards[i].categoryIdx = 0xFF;
    const char* cat = _cards[i].category;
    if (cat == nullptr || cat[0] == '\0') continue;
    for (size_t j = 0; j < _categoryCount; ++j) {
      if (strcmp(_categories[j], cat) == 0) {
        _cards[i].categoryIdx = static_cast<uint8_t>(j);
        _catTotalCount[j]++;
        break;
      }
    }
  }

  updateActiveCategoryIndex();
  // Neu cap do dang chon khong con ton tai trong vocab moi thi quay ve Tat ca
  if (_config.activeCategory[0] != '\0' && _activeCategoryIdx < 0) {
    _config.activeCategory[0] = '\0';
    saveConfig();
  }
}

bool StorageManager::loadVocabToPSRAM() {
  if (!LittleFS.exists(VOCAB_FILE_PATH)) {
    Serial.println("[Storage] Chua co /vocab.txt trong LittleFS.");
    return false;
  }

  File file = LittleFS.open(VOCAB_FILE_PATH, FILE_READ);
  if (!file) {
    Serial.println("[Storage] Khong mo duoc /vocab.txt.");
    return false;
  }

  size_t fileSize = file.size();
  if (fileSize == 0) {
    file.close();
    Serial.println("[Storage] /vocab.txt rong.");
    return false;
  }

  _vocabTextBuf = static_cast<char*>(allocMem(fileSize + 1));
  if (_vocabTextBuf == nullptr) {
    file.close();
    Serial.println("[Storage] Khong du bo nho cho vocab buffer.");
    return false;
  }

  size_t bytesRead = file.readBytes(_vocabTextBuf, fileSize);
  file.close();
  _vocabTextBuf[bytesRead] = '\0';

  // Bo UTF-8 BOM neu vo tinh co
  char* parseStart = _vocabTextBuf;
  if (bytesRead >= 3 &&
      static_cast<uint8_t>(parseStart[0]) == 0xEF &&
      static_cast<uint8_t>(parseStart[1]) == 0xBB &&
      static_cast<uint8_t>(parseStart[2]) == 0xBF) {
    parseStart += 3;
  }

  size_t lineCount = 0;
  for (char* p = parseStart; *p != '\0'; ++p) {
    if (*p == '\n') {
      lineCount++;
    }
  }
  if (bytesRead > 0 && _vocabTextBuf[bytesRead - 1] != '\n') {
    lineCount++;
  }
  if (lineCount > MAX_VOCAB_CARDS) {
    lineCount = MAX_VOCAB_CARDS;
  }
  if (lineCount == 0) {
    freeBuffers();
    return false;
  }

  _cards = static_cast<VocabCard*>(allocMem(lineCount * sizeof(VocabCard)));
  _progress = static_cast<CardProgress*>(allocMem(lineCount * sizeof(CardProgress)));
  if (_cards == nullptr || _progress == nullptr) {
    freeBuffers();
    Serial.println("[Storage] Khong du bo nho cap phat mang the.");
    return false;
  }

  _cardCount = 0;
  _idsSorted = true;
  uint16_t prevId = 0;

  char* cursor = parseStart;
  while (*cursor != '\0' && _cardCount < lineCount) {
    char* lineEnd = strchr(cursor, '\n');
    if (lineEnd != nullptr) {
      *lineEnd = '\0';
    }

    size_t len = strlen(cursor);
    if (len > 0 && cursor[len - 1] == '\r') {
      cursor[len - 1] = '\0';
    }

    if (cursor[0] != '\0' && cursor[0] != '#') {
      char* sep1 = strchr(cursor, '|');
      char* sep2 = (sep1 != nullptr) ? strchr(sep1 + 1, '|') : nullptr;
      char* sep3 = (sep2 != nullptr) ? strchr(sep2 + 1, '|') : nullptr;

      if (sep1 != nullptr && sep2 != nullptr && sep3 != nullptr) {
        *sep1 = '\0';
        *sep2 = '\0';
        *sep3 = '\0';

        char* sep4 = strchr(sep3 + 1, '|');
        const char* category = DEFAULT_CATEGORY_NAME;
        const char* exampleZh = "";
        const char* exampleVi = "";
        if (sep4 != nullptr) {
          *sep4 = '\0';
          char* catPtr = sep4 + 1;
          char* sep5 = strchr(catPtr, '|');
          if (sep5 != nullptr) {
            *sep5 = '\0';
            char* ezPtr = sep5 + 1;
            char* sep6 = strchr(ezPtr, '|');
            if (sep6 != nullptr) {
              *sep6 = '\0';
              char* evPtr = sep6 + 1;
              char* extraPipe = strchr(evPtr, '|');
              if (extraPipe != nullptr) {
                *extraPipe = '\0';
              }
              if (evPtr[0] != '\0') {
                exampleVi = evPtr;
              }
            }
            if (ezPtr[0] != '\0') {
              exampleZh = ezPtr;
            }
          }
          while (*catPtr == ' ') catPtr++;
          size_t catLen = strlen(catPtr);
          while (catLen > 0 && catPtr[catLen - 1] == ' ') {
            catPtr[--catLen] = '\0';
          }
          if (catPtr[0] != '\0') {
            category = catPtr;
          }
        }

        uint16_t id = static_cast<uint16_t>(strtoul(cursor, nullptr, 10));
        const char* hanzi = sep1 + 1;
        const char* pinyin = sep2 + 1;
        const char* meaning = sep3 + 1;

        if (id > 0 && hanzi[0] != '\0' && meaning[0] != '\0') {
          if (_cardCount > 0 && id <= prevId) {
            _idsSorted = false;
          }
          prevId = id;

          _cards[_cardCount].id = id;
          _cards[_cardCount].categoryIdx = 0xFF;
          _cards[_cardCount].hanzi = hanzi;
          _cards[_cardCount].pinyin = pinyin;
          _cards[_cardCount].meaning = meaning;
          _cards[_cardCount].category = category;
          _cards[_cardCount].exampleZh = exampleZh;
          _cards[_cardCount].exampleVi = exampleVi;

          _progress[_cardCount].id = id;
          _progress[_cardCount].reps = 0;
          _progress[_cardCount].interval = 0;
          _progress[_cardCount].ease_x100 = DEFAULT_EASE_X100;
          _progress[_cardCount].dueDay = 0;

          _cardCount++;
        }
      }
    }

    if (lineEnd == nullptr) {
      break;
    }
    cursor = lineEnd + 1;
  }

  rebuildCategoryIndex();
  Serial.printf("[Storage] Da nap %u the (%u cap do) vao %s.\n",
                static_cast<unsigned>(_cardCount),
                static_cast<unsigned>(_categoryCount),
                _usingPsram ? "PSRAM" : "SRAM");
  return _cardCount > 0;
}

const char* StorageManager::getCategoryName(size_t index) const {
  if (index >= _categoryCount) return "";
  return _categories[index];
}

bool StorageManager::cardMatchesCategory(size_t cardIdx, const char* cat) const {
  if (cardIdx >= _cardCount) return false;
  if (cat == nullptr || cat[0] == '\0') return true;
  return strcmp(_cards[cardIdx].category, cat) == 0;
}

bool StorageManager::cardMatchesActiveCategory(size_t cardIdx) const {
  if (cardIdx >= _cardCount) return false;
  if (_activeCategoryIdx < 0) return true;
  return _cards[cardIdx].categoryIdx == static_cast<uint8_t>(_activeCategoryIdx);
}

uint16_t StorageManager::getCategoryTotalCountByIdx(int8_t catIdx) const {
  if (catIdx < 0) return static_cast<uint16_t>(_cardCount);
  if (static_cast<size_t>(catIdx) >= _categoryCount) return 0;
  return _catTotalCount[catIdx];
}

uint16_t StorageManager::getCategoryTotalCount(const char* cat) const {
  if (cat == nullptr || cat[0] == '\0') {
    return static_cast<uint16_t>(_cardCount);
  }
  for (size_t j = 0; j < _categoryCount; ++j) {
    if (strcmp(_categories[j], cat) == 0) {
      return _catTotalCount[j];
    }
  }
  return 0;
}

uint16_t StorageManager::getCategoryDueCount(const char* cat, uint32_t today) const {
  int16_t targetIdx = -1;
  if (cat != nullptr && cat[0] != '\0') {
    for (size_t j = 0; j < _categoryCount; ++j) {
      if (strcmp(_categories[j], cat) == 0) {
        targetIdx = static_cast<int16_t>(j);
        break;
      }
    }
    if (targetIdx < 0) return 0;
  }

  uint16_t cnt = 0;
  for (size_t i = 0; i < _cardCount; ++i) {
    if (targetIdx >= 0 && _cards[i].categoryIdx != static_cast<uint8_t>(targetIdx)) continue;
    if (_progress[i].reps > 0 && _progress[i].dueDay <= today) {
      cnt++;
    }
  }
  return cnt;
}

uint16_t StorageManager::getCategoryNewCount(const char* cat) const {
  int16_t targetIdx = -1;
  if (cat != nullptr && cat[0] != '\0') {
    for (size_t j = 0; j < _categoryCount; ++j) {
      if (strcmp(_categories[j], cat) == 0) {
        targetIdx = static_cast<int16_t>(j);
        break;
      }
    }
    if (targetIdx < 0) return 0;
  }

  uint16_t cnt = 0;
  for (size_t i = 0; i < _cardCount; ++i) {
    if (targetIdx >= 0 && _cards[i].categoryIdx != static_cast<uint8_t>(targetIdx)) continue;
    if (_progress[i].reps == 0 && _progress[i].dueDay == 0) {
      cnt++;
    }
  }
  return cnt;
}

void StorageManager::computeCategoryDueCounts(uint32_t today, uint16_t outPerCat[MAX_CATEGORIES], uint16_t& outTotalDue) const {
  memset(outPerCat, 0, sizeof(uint16_t) * MAX_CATEGORIES);
  outTotalDue = 0;
  for (size_t i = 0; i < _cardCount; ++i) {
    if (_progress[i].reps > 0 && _progress[i].dueDay <= today) {
      outTotalDue++;
      uint8_t idx = _cards[i].categoryIdx;
      if (idx < _categoryCount) {
        outPerCat[idx]++;
      }
    }
  }
}

int StorageManager::findIndexById(uint16_t id) const {
  if (_cardCount == 0 || _cards == nullptr) {
    return -1;
  }
  if (_idsSorted) {
    size_t low = 0;
    size_t high = _cardCount - 1;
    while (low <= high) {
      size_t mid = low + (high - low) / 2;
      uint16_t midId = _cards[mid].id;
      if (midId == id) {
        return static_cast<int>(mid);
      }
      if (midId < id) {
        low = mid + 1;
      } else {
        if (mid == 0) break;
        high = mid - 1;
      }
    }
    return -1;
  }

  for (size_t i = 0; i < _cardCount; ++i) {
    if (_cards[i].id == id) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool StorageManager::loadProgress() {
  if (_cardCount == 0 || _progress == nullptr) {
    return false;
  }
  if (!LittleFS.exists(PROGRESS_FILE_PATH)) {
    Serial.println("[Storage] Chua co /progress.bin, khoi tao moi.");
    return true;
  }

  File file = LittleFS.open(PROGRESS_FILE_PATH, FILE_READ);
  if (!file) {
    Serial.println("[Storage] Khong mo duoc /progress.bin.");
    return false;
  }

  size_t fileSize = file.size();
  size_t recordCount = fileSize / sizeof(CardProgress);
  size_t matched = 0;

  CardProgress rec;
  for (size_t i = 0; i < recordCount; ++i) {
    if (file.read(reinterpret_cast<uint8_t*>(&rec), sizeof(CardProgress)) != sizeof(CardProgress)) {
      break;
    }
    int idx = findIndexById(rec.id);
    if (idx >= 0) {
      if (rec.ease_x100 < MIN_EASE_X100) rec.ease_x100 = MIN_EASE_X100;
      if (rec.ease_x100 > MAX_EASE_X100) rec.ease_x100 = MAX_EASE_X100;
      _progress[idx] = rec;
      matched++;
    }
  }
  file.close();

  Serial.printf("[Storage] Da khoi phuc tien do %u/%u the.\n",
                static_cast<unsigned>(matched),
                static_cast<unsigned>(_cardCount));
  return true;
}

void StorageManager::markProgressDirty() {
  _progressDirty = true;
  if (_dirtyCount < 65535) {
    _dirtyCount++;
  }
  _lastDirtyMs = millis();
}

bool StorageManager::flushProgressIfDirty(bool force) {
  if (!_progressDirty) {
    return true;
  }
  if (!force && _dirtyCount < 20 && (millis() - _lastDirtyMs) < 4500UL) {
    return true;
  }
  return saveProgressAtomic();
}

bool StorageManager::saveProgressAtomic() {
  if (_cardCount == 0 || _progress == nullptr) {
    return false;
  }

  if (LittleFS.exists(PROGRESS_TMP_PATH)) {
    LittleFS.remove(PROGRESS_TMP_PATH);
  }

  File tmp = LittleFS.open(PROGRESS_TMP_PATH, FILE_WRITE);
  if (!tmp) {
    Serial.println("[Storage] Loi mo /progress.tmp de ghi.");
    return false;
  }

  const size_t totalBytes = _cardCount * sizeof(CardProgress);
  const uint8_t* raw = reinterpret_cast<const uint8_t*>(_progress);
  size_t written = tmp.write(raw, totalBytes);
  tmp.flush();
  tmp.close();

  if (written != totalBytes) {
    Serial.println("[Storage] Loi ghi khong du du lieu /progress.tmp.");
    LittleFS.remove(PROGRESS_TMP_PATH);
    return false;
  }

  if (LittleFS.exists(PROGRESS_FILE_PATH)) {
    LittleFS.remove(PROGRESS_FILE_PATH);
  }
  if (!LittleFS.rename(PROGRESS_TMP_PATH, PROGRESS_FILE_PATH)) {
    Serial.println("[Storage] Loi doi ten /progress.tmp -> /progress.bin.");
    return false;
  }
  _progressDirty = false;
  _dirtyCount = 0;
  return true;
}

bool StorageManager::resetAllProgress() {
  if (_progress != nullptr) {
    for (size_t i = 0; i < _cardCount; ++i) {
      _progress[i].id = _cards[i].id;
      _progress[i].reps = 0;
      _progress[i].interval = 0;
      _progress[i].ease_x100 = DEFAULT_EASE_X100;
      _progress[i].dueDay = 0;
    }
  }
  if (LittleFS.exists(PROGRESS_FILE_PATH)) {
    LittleFS.remove(PROGRESS_FILE_PATH);
  }
  return saveProgressAtomic();
}

bool StorageManager::validateVocabFile(const char* path) {
  File f = LittleFS.open(path, FILE_READ);
  if (!f || f.size() == 0) {
    if (f) f.close();
    return false;
  }

  bool hasValidLine = false;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;

    int p1 = line.indexOf('|');
    int p2 = (p1 > 0) ? line.indexOf('|', p1 + 1) : -1;
    int p3 = (p2 > p1) ? line.indexOf('|', p2 + 1) : -1;
    if (p1 > 0 && p2 > p1 + 1 && p3 > p2) {
      int p4 = line.indexOf('|', p3 + 1);
      String meaning = (p4 > p3) ? line.substring(p3 + 1, p4) : line.substring(p3 + 1);
      long id = line.substring(0, p1).toInt();
      if (id > 0 && meaning.length() > 0) {
        hasValidLine = true;
        break;
      }
    }
  }
  f.close();
  return hasValidLine;
}

bool StorageManager::replaceVocabFromTempFile() {
  if (!validateVocabFile(VOCAB_TMP_PATH)) {
    Serial.println("[Storage] File vocab tam khong hop le, huy thay the.");
    LittleFS.remove(VOCAB_TMP_PATH);
    return false;
  }

  if (_cardCount > 0 && _progress != nullptr && (_progressDirty || !LittleFS.exists(PROGRESS_FILE_PATH))) {
    saveProgressAtomic();
  }

  if (LittleFS.exists(VOCAB_FILE_PATH)) {
    LittleFS.remove(VOCAB_FILE_PATH);
  }
  if (!LittleFS.rename(VOCAB_TMP_PATH, VOCAB_FILE_PATH)) {
    Serial.println("[Storage] Loi doi ten /vocab.tmp -> /vocab.txt.");
    return false;
  }

  if (!reloadAll()) {
    return false;
  }
  saveProgressAtomic();
  return true;
}
