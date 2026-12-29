#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef ARDUINO
#include <esp_timer.h>
static inline uint64_t monotonicMs64() {
    return (uint64_t)(esp_timer_get_time() / 1000ULL);
}
#endif

static inline bool timeReached32(uint32_t now, uint32_t deadline) {
    return (int32_t)(now - deadline) >= 0;
}

enum class AlertKind : uint8_t {
    NONE = 0,
    TIMER_DONE = 1,
    ALARM_FIRE = 2
};

struct ClockTools {
    static constexpr uint64_t SW_MAX_MS =
        999ULL * 3600000ULL + 59ULL * 60000ULL + 59ULL * 1000ULL + 900ULL;
    static constexpr uint64_t TM_MAX_SEC =
        999ULL * 3600ULL + 59ULL * 60ULL + 59ULL;
    static constexpr uint8_t SW_MAX_LAPS = 4;
    static constexpr int8_t TM_PRESET_COUNT = 8;
    static constexpr uint64_t ALERT_AUTO_SILENCE_MS = 45000ULL;

    struct SwLap {
        uint16_t num = 0;
        uint64_t totalMs = 0;
        uint64_t splitMs = 0;
    };

    // --- 1. Stopwatch (max 999h 59m 59.9s) ---
    bool     swRunning = false;
    uint64_t swAccumMs = 0;
    uint64_t swStartMs = 0;
    bool     swCapped = false;
    SwLap    swLaps[SW_MAX_LAPS]{};
    uint8_t  swLapCount = 0;
    uint16_t swLapSeq = 0;
    uint64_t swLastLapTotalMs = 0;

    // --- 2. Countdown Timer (max 999:59:59) ---
    uint16_t tmSetH = 0;
    uint8_t  tmSetM = 5;
    uint8_t  tmSetS = 0;
    int8_t   tmPresetIdx = 1; // Default 5p (300s)
    bool     tmRunning = false;
    bool     tmPaused = false;
    uint8_t  tmFocus = 1;     // 0=H, 1=M, 2=S, 3=Start, 4=Preset
    bool     tmAdjusting = false;
    uint16_t tmBackupVal = 0;
    uint8_t  tmRepeatStreak = 0;
    uint64_t tmTotalMs = 300000ULL;
    uint64_t tmRemainMs = 300000ULL;
    uint64_t tmEndMs = 0;

    // --- 3. Daily Alarm (HH:MM) ---
    bool     almEnabled = false;
    uint8_t  almHour = 7;
    uint8_t  almMin = 0;
    uint8_t  almFocus = 0;    // 0=H, 1=M, 2=Toggle
    bool     almAdjusting = false;
    uint8_t  almBackupVal = 0;
    int32_t  almLastFiredDay = -1;
    int32_t  almLastFiredHm = -1;

    // --- 4. Alert Overlay State ---
    AlertKind activeAlert = AlertKind::NONE;
    uint64_t  alertStartMs = 0;
    char      alertDetail[24]{};

    static uint32_t presetSecAt(int8_t idx) {
        static const uint32_t kPresets[TM_PRESET_COUNT] = {
            60, 300, 600, 900, 1500, 1800, 3600, 7200
        };
        if (idx < 0 || idx >= TM_PRESET_COUNT) return kPresets[1];
        return kPresets[idx];
    }

    static const char* presetLabelAt(int8_t idx) {
        static const char* kLabels[TM_PRESET_COUNT] = {
            "1p", "5p", "10p", "15p", "25p", "30p", "1h", "2h"
        };
        if (idx < 0 || idx >= TM_PRESET_COUNT) return "Tùy chỉnh";
        return kLabels[idx];
    }

    static void formatHms(uint64_t totalMs, char* outHms, size_t hmsSz,
                          char* outTenth = nullptr, size_t tenthSz = 0) {
        uint64_t totalTenths = totalMs / 100ULL;
        uint64_t tenths = totalTenths % 10ULL;
        uint64_t totalSec = totalTenths / 10ULL;
        uint64_t hrs = totalSec / 3600ULL;
        uint64_t mins = (totalSec / 60ULL) % 60ULL;
        uint64_t secs = totalSec % 60ULL;
        if (outHms && hmsSz > 0) {
            if (hrs >= 100ULL) {
                snprintf(outHms, hmsSz, "%03u:%02u:%02u",
                         (unsigned)hrs, (unsigned)mins, (unsigned)secs);
            } else {
                snprintf(outHms, hmsSz, "%02u:%02u:%02u",
                         (unsigned)hrs, (unsigned)mins, (unsigned)secs);
            }
        }
        if (outTenth && tenthSz > 0) {
            snprintf(outTenth, tenthSz, ".%u", (unsigned)tenths);
        }
    }

    // ---- Stopwatch methods ----
    uint64_t swElapsedMs(uint64_t nowMs) const {
        uint64_t delta = (swRunning && nowMs >= swStartMs) ? (nowMs - swStartMs) : 0ULL;
        uint64_t tot = swAccumMs + delta;
        return (tot > SW_MAX_MS) ? SW_MAX_MS : tot;
    }

    void swToggle(uint64_t nowMs) {
        if (swRunning) {
            swAccumMs = swElapsedMs(nowMs);
            swRunning = false;
            if (swAccumMs >= SW_MAX_MS) swCapped = true;
        } else {
            if (swAccumMs >= SW_MAX_MS) {
                swCapped = true;
                return;
            }
            swStartMs = nowMs;
            swRunning = true;
        }
    }

    bool swRecordLap(uint64_t nowMs) {
        if (!swRunning) return false;
        uint64_t tot = swElapsedMs(nowMs);
        uint64_t split = (tot >= swLastLapTotalMs) ? (tot - swLastLapTotalMs) : 0ULL;
        swLastLapTotalMs = tot;
        swLapSeq++;
        for (int i = SW_MAX_LAPS - 1; i > 0; --i) {
            swLaps[i] = swLaps[i - 1];
        }
        swLaps[0].num = swLapSeq;
        swLaps[0].totalMs = tot;
        swLaps[0].splitMs = split;
        if (swLapCount < SW_MAX_LAPS) swLapCount++;
        return true;
    }

    bool swReset() {
        if (swRunning) return false;
        swAccumMs = 0;
        swStartMs = 0;
        swCapped = false;
        swLapCount = 0;
        swLapSeq = 0;
        swLastLapTotalMs = 0;
        memset(swLaps, 0, sizeof(swLaps));
        return true;
    }

    // ---- Countdown Timer methods ----
    uint64_t tmConfiguredMs() const {
        return ((uint64_t)tmSetH * 3600ULL +
                (uint64_t)tmSetM * 60ULL +
                (uint64_t)tmSetS) * 1000ULL;
    }

    uint64_t tmCurrentRemainMs(uint64_t nowMs) const {
        if (tmRunning) {
            return (nowMs >= tmEndMs) ? 0ULL : (tmEndMs - nowMs);
        }
        if (tmPaused) return tmRemainMs;
        return tmConfiguredMs();
    }

    void tmSyncPresetMatch() {
        uint64_t cfgSec = tmConfiguredMs() / 1000ULL;
        tmPresetIdx = -1;
        for (int8_t i = 0; i < TM_PRESET_COUNT; ++i) {
            if ((uint64_t)presetSecAt(i) == cfgSec) {
                tmPresetIdx = i;
                break;
            }
        }
    }

    bool tmStartOrToggle(uint64_t nowMs) {
        if (tmRunning) {
            tmRemainMs = tmCurrentRemainMs(nowMs);
            tmRunning = false;
            tmPaused = true;
            return true;
        }
        if (tmPaused && tmRemainMs > 0ULL) {
            tmEndMs = nowMs + tmRemainMs;
            tmRunning = true;
            tmPaused = false;
            return true;
        }
        uint64_t cfg = tmConfiguredMs();
        if (cfg == 0ULL) {
            return false;
        }
        tmTotalMs = cfg;
        tmRemainMs = cfg;
        tmEndMs = nowMs + cfg;
        tmRunning = true;
        tmPaused = false;
        return true;
    }

    void tmReset() {
        tmRunning = false;
        tmPaused = false;
        tmAdjusting = false;
        tmRepeatStreak = 0;
        tmTotalMs = tmConfiguredMs();
        tmRemainMs = tmTotalMs;
        tmEndMs = 0;
    }

    bool tmCyclePreset(int dir) {
        if (tmRunning || tmPaused) return false;
        int8_t nextIdx = (tmPresetIdx >= 0)
            ? (int8_t)((tmPresetIdx + dir + TM_PRESET_COUNT) % TM_PRESET_COUNT)
            : (dir >= 0 ? 0 : (TM_PRESET_COUNT - 1));
        tmPresetIdx = nextIdx;
        uint32_t s = presetSecAt(nextIdx);
        tmSetH = (uint16_t)(s / 3600U);
        tmSetM = (uint8_t)((s / 60U) % 60U);
        tmSetS = (uint8_t)(s % 60U);
        tmTotalMs = (uint64_t)s * 1000ULL;
        tmRemainMs = tmTotalMs;
        return true;
    }

    bool tmBeginAdjust() {
        if (tmRunning || tmPaused || tmFocus > 2) return false;
        tmAdjusting = true;
        tmRepeatStreak = 0;
        tmBackupVal = (tmFocus == 0) ? tmSetH : ((tmFocus == 1) ? tmSetM : tmSetS);
        return true;
    }

    void tmConfirmAdjust() {
        tmAdjusting = false;
        tmRepeatStreak = 0;
        tmSyncPresetMatch();
        tmTotalMs = tmConfiguredMs();
        tmRemainMs = tmTotalMs;
    }

    void tmCancelAdjust() {
        if (tmAdjusting) {
            if (tmFocus == 0) tmSetH = tmBackupVal;
            else if (tmFocus == 1) tmSetM = (uint8_t)tmBackupVal;
            else if (tmFocus == 2) tmSetS = (uint8_t)tmBackupVal;
        }
        tmConfirmAdjust();
    }

    void tmAdjustField(int dir, bool isRepeat) {
        if (tmFocus > 2) return;
        if (isRepeat) {
            if (tmRepeatStreak < 250) tmRepeatStreak++;
        } else {
            tmRepeatStreak = 0;
        }
        int step = 1;
        if (tmFocus == 0 && isRepeat) {
            if (tmRepeatStreak >= 18) step = 10;
            else if (tmRepeatStreak >= 8) step = 5;
        }
        if (tmFocus == 0) {
            int v = ((int)tmSetH + dir * step) % 1000;
            if (v < 0) v += 1000;
            tmSetH = (uint16_t)v;
        } else if (tmFocus == 1) {
            int v = ((int)tmSetM + dir) % 60;
            if (v < 0) v += 60;
            tmSetM = (uint8_t)v;
        } else {
            int v = ((int)tmSetS + dir) % 60;
            if (v < 0) v += 60;
            tmSetS = (uint8_t)v;
        }
        tmSyncPresetMatch();
        tmTotalMs = tmConfiguredMs();
        tmRemainMs = tmTotalMs;
    }

    // ---- Daily Alarm methods ----
    void almInit(bool en, uint8_t h, uint8_t m) {
        almEnabled = en;
        almHour = (h < 24) ? h : 7;
        almMin = (m < 60) ? m : 0;
        almLastFiredDay = -1;
        almLastFiredHm = -1;
    }

    void almToggle() {
        almEnabled = !almEnabled;
        if (!almEnabled) {
            almLastFiredDay = -1;
            almLastFiredHm = -1;
        }
    }

    bool almBeginAdjust() {
        if (almFocus > 1) return false;
        almAdjusting = true;
        almBackupVal = (almFocus == 0) ? almHour : almMin;
        return true;
    }

    void almConfirmAdjust() {
        almAdjusting = false;
        almLastFiredDay = -1;
        almLastFiredHm = -1;
    }

    void almCancelAdjust() {
        if (almAdjusting) {
            if (almFocus == 0) almHour = almBackupVal;
            else if (almFocus == 1) almMin = almBackupVal;
        }
        almAdjusting = false;
    }

    void almAdjustField(int dir) {
        if (almFocus > 1) return;
        if (almFocus == 0) {
            int v = ((int)almHour + dir) % 24;
            if (v < 0) v += 24;
            almHour = (uint8_t)v;
        } else {
            int v = ((int)almMin + dir) % 60;
            if (v < 0) v += 60;
            almMin = (uint8_t)v;
        }
    }

    // ---- Unified Background Tick & Alert Dispatcher ----
    AlertKind tick(uint64_t nowMs, bool validWallTime,
                   int year, int mon, int mday, int hour, int min, int sec,
                   bool& outSwJustCapped) {
        outSwJustCapped = false;
        AlertKind newlyFired = AlertKind::NONE;

        if (swRunning && swElapsedMs(nowMs) >= SW_MAX_MS) {
            swAccumMs = SW_MAX_MS;
            swRunning = false;
            swCapped = true;
            outSwJustCapped = true;
        }

        if (tmRunning && nowMs >= tmEndMs) {
            tmRunning = false;
            tmPaused = false;
            tmRemainMs = 0;
            tmEndMs = 0;
            activeAlert = AlertKind::TIMER_DONE;
            alertStartMs = nowMs;
            formatHms(tmTotalMs, alertDetail, sizeof(alertDetail));
            newlyFired = AlertKind::TIMER_DONE;
        }

        if (almEnabled && validWallTime && hour == almHour && min == almMin && sec <= 2) {
            int32_t day = year * 10000 + mon * 100 + mday;
            int32_t hm = hour * 60 + min;
            if (day != almLastFiredDay || hm != almLastFiredHm) {
                almLastFiredDay = day;
                almLastFiredHm = hm;
                activeAlert = AlertKind::ALARM_FIRE;
                alertStartMs = nowMs;
                snprintf(alertDetail, sizeof(alertDetail), "%02u:%02u",
                         (unsigned)almHour, (unsigned)almMin);
                newlyFired = AlertKind::ALARM_FIRE;
            }
        }

        if (activeAlert != AlertKind::NONE && newlyFired == AlertKind::NONE &&
            nowMs >= alertStartMs && (nowMs - alertStartMs) >= ALERT_AUTO_SILENCE_MS) {
            activeAlert = AlertKind::NONE;
        }

        return newlyFired;
    }

    bool isAnyBackgroundActive() const {
        return swRunning || tmRunning || almEnabled;
    }

    void dismissAlert() {
        activeAlert = AlertKind::NONE;
    }
};
