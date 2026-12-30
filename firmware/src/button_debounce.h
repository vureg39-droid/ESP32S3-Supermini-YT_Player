#pragma once
#include <stdint.h>

// Pure C++11 consecutive-sample debouncer & hold detector (zero Arduino dependency).
// A transition only commits after the signal stays continuously in the target state
// for `pressStableMs` (or `releaseStableMs`), eliminating EMI / SPI / RF microsecond glitches.
struct DebouncedInput {
    bool     stableDown    = false;
    bool     rawLast       = false;
    uint32_t rawChangeMs   = 0;
    uint32_t pressedAtMs   = 0;
    uint32_t lastRepeatMs  = 0;
    bool     repeatStarted = false;
    bool     longFired     = false;

    void init(bool initialDown, uint32_t nowMs) {
        stableDown    = initialDown;
        rawLast       = initialDown;
        rawChangeMs   = nowMs;
        pressedAtMs   = nowMs;
        lastRepeatMs  = nowMs;
        repeatStarted = false;
        // If held DOWN at boot, arm longFired=true so boot strap hold never triggers a long action.
        longFired     = initialDown;
    }

    // Returns +1 on confirmed press, -1 on confirmed release, 0 otherwise.
    int8_t sample(bool rawDown, uint32_t nowMs, uint32_t pressStableMs, uint32_t releaseStableMs) {
        if (rawDown != rawLast) {
            rawLast     = rawDown;
            rawChangeMs = nowMs;
            return 0;
        }
        if (rawDown != stableDown) {
            uint32_t req = rawDown ? pressStableMs : releaseStableMs;
            if ((uint32_t)(nowMs - rawChangeMs) >= req) {
                stableDown = rawDown;
                if (rawDown) {
                    pressedAtMs   = nowMs;
                    lastRepeatMs  = nowMs;
                    repeatStarted = false;
                    longFired     = false;
                    return 1;
                }
                repeatStarted = false;
                longFired     = false;
                return -1;
            }
        }
        return 0;
    }

    bool checkRepeat(uint32_t nowMs, uint32_t delayMs, uint32_t rateMs) {
        if (!stableDown) return false;
        uint32_t heldMs = (uint32_t)(nowMs - pressedAtMs);
        if (!repeatStarted) {
            if (heldMs >= delayMs) {
                repeatStarted = true;
                lastRepeatMs  = nowMs;
                return true;
            }
            return false;
        }
        if ((uint32_t)(nowMs - lastRepeatMs) >= rateMs) {
            lastRepeatMs += rateMs;
            if ((uint32_t)(nowMs - lastRepeatMs) > rateMs) {
                lastRepeatMs = nowMs;
            }
            return true;
        }
        return false;
    }

    bool checkLongHold(uint32_t nowMs, uint32_t holdMs) {
        if (!stableDown || longFired) return false;
        if ((uint32_t)(nowMs - pressedAtMs) >= holdMs) {
            longFired = true;
            return true;
        }
        return false;
    }

    uint32_t holdElapsedMs(uint32_t nowMs) const {
        if (!stableDown || longFired) return 0UL;
        return (uint32_t)(nowMs - pressedAtMs);
    }
};
