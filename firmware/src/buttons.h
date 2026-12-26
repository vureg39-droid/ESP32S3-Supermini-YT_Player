#pragma once
#include <stdint.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

enum class BtnEvent : uint8_t {
    NONE = 0,
    UP,
    DOWN,
    LEFT,
    RIGHT,
    OK,
    BACK,
    OK_LONG_3S
};

class Buttons {
public:
    // Creates the event queue and a dedicated high-priority scan task (core 1).
    void begin();

    // Non-blocking: pops one queued event (called from loop()).
    BtnEvent poll();
    void flushQueue();

    // Optional "fast path": called inside the button task the moment a press/repeat
    // is detected. Return true if the event was fully handled (not queued).
    // Used for volume so it never waits for loop() while video decoding hogs the CPU.
    void setFastHandler(bool (*fn)(BtnEvent)) { _fast = fn; }

    // Optional callback invoked every scan cycle (~2ms) from the button task.
    void setTickCallback(void (*fn)()) { _tick = fn; }
    bool isLastRepeat() const { return _lastRepeat; }

private:
    struct BtnState {
        uint8_t  pin;
        BtnEvent event;
        bool     repeatable;
        bool     pressed;
        uint32_t lastChangeMs;
        uint32_t pressedAtMs;
        uint32_t lastRepeatMs;
        bool     repeatStarted;
        bool     longFired;
    };

    BtnState      _btns[6];
    QueueHandle_t _queue = nullptr;
    TaskHandle_t  _task = nullptr;
    bool        (*_fast)(BtnEvent) = nullptr;
    void        (*_tick)() = nullptr;
    volatile bool _lastRepeat = false;

    static void taskEntry(void* arg);
    void scanLoop();
    void emit(BtnEvent ev, bool isRepeat);
};
