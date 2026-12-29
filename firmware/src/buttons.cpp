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
        _btns[i] = {pins[i], events[i], rep[i], false, 0, 0, 0, false, false};
    }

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

void Buttons::scanLoop() {
    const TickType_t period = pdMS_TO_TICKS(2) ? pdMS_TO_TICKS(2) : 1;

    while (true) {
        uint32_t now = millis();

        for (int i = 0; i < 6; ++i) {
            BtnState& b = _btns[i];
            bool down = (digitalRead(b.pin) == LOW);

            if (down != b.pressed) {
                // Leading-edge debounce: accept the first change immediately,
                // then ignore further changes for BTN_DEBOUNCE_MS (kills contact bounce).
                if ((now - b.lastChangeMs) >= BTN_DEBOUNCE_MS) {
                    b.pressed = down;
                    b.lastChangeMs = now;
                    if (down) {
                        b.pressedAtMs = now;
                        b.lastRepeatMs = now;
                        b.repeatStarted = false;
                        b.longFired = false;
                        emit(b.event, false);
                    }
                }
            } else if (down) {
                uint32_t heldMs = now - b.pressedAtMs;
                if (b.event == BtnEvent::OK) {
                    if (!b.longFired && heldMs >= 3000) {
                        b.longFired = true;
                        emit(BtnEvent::OK_LONG_3S, false);
                    }
                } else if (b.repeatable) {
                    if (!b.repeatStarted) {
                        if (heldMs >= BTN_REPEAT_DELAY_MS) {
                            b.repeatStarted = true;
                            b.lastRepeatMs = now;
                            emit(b.event, true);
                        }
                    } else if ((now - b.lastRepeatMs) >= BTN_REPEAT_RATE_MS) {
                        b.lastRepeatMs += BTN_REPEAT_RATE_MS;   // steady cadence, no drift
                        if ((now - b.lastRepeatMs) > BTN_REPEAT_RATE_MS) b.lastRepeatMs = now;
                        emit(b.event, true);
                    }
                }
            }
        }

        uint8_t mask = 0;
        for (int i = 0; i < 6; ++i) {
            if (_btns[i].pressed) mask |= (uint8_t)(1u << i);
        }
        s_heldMask = mask;

        if (_tick) _tick();
        vTaskDelay(period);
    }
}
