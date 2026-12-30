#pragma once
#include <stdint.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "button_debounce.h"

enum class BtnEvent : uint8_t {
    NONE = 0,
    UP,
    DOWN,
    LEFT,
    RIGHT,
    OK,
    BACK,
    BOOT_LONG_5S
};

static constexpr uint8_t BTN_HOLD_UP    = (1u << 0);
static constexpr uint8_t BTN_HOLD_DOWN  = (1u << 1);
static constexpr uint8_t BTN_HOLD_LEFT  = (1u << 2);
static constexpr uint8_t BTN_HOLD_RIGHT = (1u << 3);
static constexpr uint8_t BTN_HOLD_OK    = (1u << 4);
static constexpr uint8_t BTN_HOLD_BACK  = (1u << 5);

class Buttons {
public:
    // Creates the event queue and a dedicated high-priority scan task (core 1).
    void begin();

    // Non-blocking: pops one queued event (called from loop()).
    BtnEvent poll();
    void flushQueue();
    static uint8_t heldMask();
    uint32_t bootHoldMs() const { return _bootHoldMs; }

    // Optional "fast path": called inside the button task the moment a press/repeat
    // is detected. Return true if the event was fully handled (not queued).
    // Used for volume so it never waits for loop() while video decoding hogs the CPU.
    void setFastHandler(bool (*fn)(BtnEvent)) { _fast = fn; }

    // Optional callback invoked every scan cycle (~2ms) from the button task.
    void setTickCallback(void (*fn)()) { _tick = fn; }
    bool isLastRepeat() const { return _lastRepeat; }
    bool isFastRepeat() const { return _fastRepeat; }

private:
    struct BtnState {
        uint8_t        pin;
        BtnEvent       event;
        bool           repeatable;
        DebouncedInput db;
    };

    BtnState          _btns[6];
    DebouncedInput    _bootBtn;
    QueueHandle_t     _queue = nullptr;
    TaskHandle_t      _task = nullptr;
    bool            (*_fast)(BtnEvent) = nullptr;
    void            (*_tick)() = nullptr;
    volatile bool     _lastRepeat = false;
    volatile bool     _fastRepeat = false;
    volatile uint32_t _bootHoldMs = 0;

    static void taskEntry(void* arg);
    void scanLoop();
    void emit(BtnEvent ev, bool isRepeat);
    void emitDirect(BtnEvent ev);
};
