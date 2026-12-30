#include "buttons.h"
#include "config.h"
#include <Arduino.h>

static volatile uint8_t s_heldMask = 0;

uint8_t Buttons::heldMask() {
    return s_heldMask;
}

void Buttons::begin() {
    const uint8_t pins[6]    = {BTN_UP_PIN, BTN_DOWN_PIN, BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_OK_PIN, BTN_BACK_PIN};
    const BtnEvent events[6] = {BtnEvent::UP, BtnEvent::DOWN, BtnEvent::LEFT, BtnEvent::RIGHT, BtnEvent::OK, BtnEvent::BACK};
    const bool rep[6]        = {true, true, true, true, false, false};

    for (int i = 0; i < 6; ++i) {
        pinMode(pins[i], INPUT_PULLUP);
    }
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);
    delay(2);

    uint32_t now = millis();
    for (int i = 0; i < 6; ++i) {
        _btns[i].pin        = pins[i];
        _btns[i].event      = events[i];
        _btns[i].repeatable = rep[i];
        _btns[i].db.init(digitalRead(pins[i]) == LOW, now);
    }
    _bootBtn.init(digitalRead(BTN_BOOT_PIN) == LOW, now);
    _bootHoldMs = 0;

    if (!_queue) _queue = xQueueCreate(16, sizeof(uint8_t));
    if (!_task) {
        // Priority 7 (> audio 6, video 4, loop 1): scanning takes microseconds,
        // so it never hurts A/V, but input is never starved by JPEG decoding.
        xTaskCreatePinnedToCore(taskEntry, "Btn_Scan", 5120, this, 7, &_task, 1);
    }
}

BtnEvent Buttons::poll() {
    if (!_queue) return BtnEvent::NONE;
    uint8_t v = 0;
    if (xQueueReceive(_queue, &v, 0) == pdTRUE) {
        _lastRepeat = (v & 0x80) != 0;
        return (BtnEvent)(v & 0x7F);
    }
    return BtnEvent::NONE;
}

void Buttons::flushQueue() {
    if (_queue) xQueueReset(_queue);
    _lastRepeat = false;
}

void Buttons::taskEntry(void* arg) {
    ((Buttons*)arg)->scanLoop();
}

void Buttons::emit(BtnEvent ev, bool isRepeat) {
    _fastRepeat = isRepeat;
    if (_fast && _fast(ev)) return;       // handled instantly (e.g. volume/seek)
    uint8_t v = ((uint8_t)ev & 0x7F) | (isRepeat ? 0x80 : 0x00);
    xQueueSend(_queue, &v, 0);            // drop if full (never blocks)
}

void Buttons::emitDirect(BtnEvent ev) {
    uint8_t v = (uint8_t)ev & 0x7F;
    if (_queue && xQueueSend(_queue, &v, 0) != pdTRUE) {
        uint8_t dropped = 0;
        xQueueReceive(_queue, &dropped, 0);
        xQueueSend(_queue, &v, 0);
    }
}

void Buttons::scanLoop() {
    const TickType_t period = pdMS_TO_TICKS(2) ? pdMS_TO_TICKS(2) : 1;

    while (true) {
        uint32_t now = millis();

        for (int i = 0; i < 6; ++i) {
            BtnState& b = _btns[i];
            bool down = (digitalRead(b.pin) == LOW);
            int8_t edge = b.db.sample(down, now, BTN_PRESS_STABLE_MS, BTN_RELEASE_STABLE_MS);
            if (edge > 0) {
                emit(b.event, false);
            } else if (b.db.stableDown && b.repeatable &&
                       b.db.checkRepeat(now, BTN_REPEAT_DELAY_MS, BTN_REPEAT_RATE_MS)) {
                emit(b.event, true);
            }
        }

        // Onboard BOOT (GPIO 0): 24ms glitch filter + 5-second Wi-Fi portal trigger
        bool bootDown = (digitalRead(BTN_BOOT_PIN) == LOW);
        _bootBtn.sample(bootDown, now, BTN_PRESS_STABLE_MS, BTN_RELEASE_STABLE_MS);
        if (_bootBtn.checkLongHold(now, BTN_BOOT_HOLD_MS)) {
            _bootHoldMs = BTN_BOOT_HOLD_MS;
            emitDirect(BtnEvent::BOOT_LONG_5S);
        } else {
            _bootHoldMs = _bootBtn.longFired ? BTN_BOOT_HOLD_MS : _bootBtn.holdElapsedMs(now);
        }

        uint8_t mask = 0;
        for (int i = 0; i < 6; ++i) {
            if (_btns[i].db.stableDown) mask |= (uint8_t)(1u << i);
        }
        s_heldMask = mask;

        if (_tick) _tick();
        vTaskDelay(period);
    }
}
