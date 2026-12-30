#include "av_player.h"
#include <driver/i2s.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>

AVPlayer* AVPlayer::_instance = nullptr;

static constexpr uint8_t OSD_TOP_H        = 30;
static constexpr uint8_t OSD_BOTTOM_H     = 42;
static constexpr uint8_t TK_OSD_TOP_H     = 24;
static constexpr uint8_t TK_OSD_BOTTOM_H  = 30;
static constexpr uint8_t VOL_OSD_TOP_H    = 24;

bool AVPlayer::begin(LGFX_ST7789* tft) {
    _tft = tft;
    _instance = this;
    _initialized = false;
    setVolume(_volume);

    Serial.printf("[AV] Total PSRAM: %u bytes, Free PSRAM: %u bytes\n",
                  ESP.getPsramSize(), ESP.getFreePsram());

    for (int i = 0; i < VIDEO_RING_SLOTS; ++i) {
        _videoSlots[i].data = (uint8_t*)heap_caps_malloc(VIDEO_MAX_FRAME_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!_videoSlots[i].data) {
            Serial.printf("[AV] Failed to alloc video slot %d in PSRAM\n", i);
            return false;
        }
        _videoSlots[i].len = 0;
        _videoSlots[i].ptsMs = 0;
        _videoSlots[i].ready = false;
    }

    _pushStageBuf = (uint8_t*)heap_caps_malloc(VIDEO_MAX_FRAME_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_pushStageBuf) {
        Serial.println("[AV] Failed to alloc push stage buffer in PSRAM");
        return false;
    }

    _audioRing = (uint8_t*)heap_caps_malloc(AUDIO_RING_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_audioRing) {
        Serial.println("[AV] Failed to alloc audio ring buffer in PSRAM");
        return false;
    }

    _ttsRingSize = TTS_RING_BYTES;
    _ttsRing = (uint8_t*)heap_caps_malloc(_ttsRingSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_ttsRing) {
        _ttsRingSize = 49152;
        _ttsRing = (uint8_t*)heap_caps_malloc(_ttsRingSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!_ttsRing) {
        _ttsRingSize = 32768;
        _ttsRing = (uint8_t*)malloc(_ttsRingSize);
    }
    if (!_ttsRing) {
        _ttsRingSize = 0;
        Serial.println("[AV] Warning: TTS buffer alloc failed, continuing without TTS");
    }

    _frameBuf = (uint16_t*)heap_caps_malloc(TFT_WIDTH * TFT_HEIGHT * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_frameBuf) {
        Serial.println("[AV] Failed to alloc 320x240 RGB565 framebuffer in PSRAM");
        return false;
    }
    memset(_frameBuf, 0, TFT_WIDTH * TFT_HEIGHT * sizeof(uint16_t));

    // Ping-pong Internal-SRAM DMA strip buffers (2 x 10 KB) + 36 KB zero-wait JPEG decode buffer
    _dmaStripBuf[0] = (uint16_t*)heap_caps_malloc(TFT_WIDTH * 16 * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    _dmaStripBuf[1] = (uint16_t*)heap_caps_malloc(TFT_WIDTH * 16 * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    _jpegDecodeBuf  = (uint8_t*)heap_caps_malloc(VIDEO_MAX_FRAME_SZ, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    initI2S();
    _dsp.configure(_eqMode, (float)AUDIO_SAMPLE_RATE);
    _dsp.reset();
    _eqDirty = false;
    _initialized = true;
    Serial.printf("[AV] PSRAM buffers OK. Free PSRAM: %u B | Free SRAM: %u B\n",
                  ESP.getFreePsram(), heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
}

void AVPlayer::initI2S() {
    i2s_config_t i2s_cfg = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = AUDIO_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_cfg = {
        .bck_io_num = I2S_BCLK_PIN,
        .ws_io_num = I2S_LRC_PIN,
        .data_out_num = I2S_DOUT_PIN,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    i2s_driver_install(I2S_NUM_0, &i2s_cfg, 0, nullptr);
    i2s_set_pin(I2S_NUM_0, &pin_cfg);
    i2s_zero_dma_buffer(I2S_NUM_0);
}

void AVPlayer::startTasks() {
    if (!_initialized) return;
    xTaskCreatePinnedToCore(audioTaskEntry, "AV_Audio", 6144, this, 6, &_audioTaskHandle, 1);
    xTaskCreatePinnedToCore(videoTaskEntry, "AV_Video", 16384, this, 4, &_videoTaskHandle, 1);
}

void AVPlayer::beginStream(const StreamMeta& meta) {
    if (!_initialized) return;

    // Stop active Core 1 A/V tasks and flush DMA cleanly before resetting buffers
    if (_playing) {
        endStream();
    } else {
        portENTER_CRITICAL(&_vMux);
        _vHead = 0;
        _vTail = 0;
        _vCount = 0;
        for (int i = 0; i < VIDEO_RING_SLOTS; ++i) _videoSlots[i].ready = false;
        portEXIT_CRITICAL(&_vMux);

        portENTER_CRITICAL(&_aMux);
        _aHead = 0;
        _aTail = 0;
        _aCount = 0;
        portEXIT_CRITICAL(&_aMux);
    }

    int16_t newDispW = meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
    int16_t newDispH = meta.portrait ? TFT_WIDTH  : TFT_HEIGHT;
    bool hwDimMatch = (_tft && _tft->width() == newDispW && _tft->height() == newDispH);
    bool sameTkLayout = (_meta.isTikTok && meta.isTikTok && _meta.portrait == meta.portrait && _lastImgW > 0 && hwDimMatch);
    if (!sameTkLayout && _frameBuf) {
        memset(_frameBuf, 0, TFT_WIDTH * TFT_HEIGHT * sizeof(uint16_t));
    }
    _swipeInProgress = false;

    portENTER_CRITICAL(&_metaMux);
    _meta = meta;
    portEXIT_CRITICAL(&_metaMux);
    _audioSamplesPlayed = 0;
    _audioStarted = false;
    _audioRebuffering = false;
    _airplayUnderruns = 0;
    _streamEnded = false;
    _paused = false;
    _actualFps = 0.0f;
    _lastSyncOffsetMs = 0;
    _fpsFrameCount = 0;
    _fpsWindowStartMs = millis();
    _streamBeginMs = millis();
    _lastImgW = 0;
    _lastImgH = 0;
    _seekTargetSec = -1;
    _lastOsdSec = 0xFFFFFFFFUL;
    _lastSoundMs = 0;
    _needFullClear = !sameTkLayout;
    _needClearMargins = !sameTkLayout;
    _volOsdVisible = false;
    _volOsdDirty = false;
    _osdVisible = false;
    _osdDirty = false;
    _pendingSlideInDir = meta.isTikTok ? meta.slideDir : 0;
    _eqDirty = true;
    _videoSuspended = false;
    _isAirPlay = meta.isAirPlay;
    _isTikTok = meta.isTikTok;
    _playing = true;

    if (!meta.isTikTok) {
        triggerOSD(OSD_TIMEOUT_MS);
    }
}

void AVPlayer::endStream() {
    _playing = false;
    _paused = false;
    _videoSuspended = false;
    _isAirPlay = false;
    _isTikTok = false;
    _osdVisible = false;
    _osdDirty = false;
    _volOsdVisible = false;
    _volOsdDirty = false;
    _seekTargetSec = -1;
    _lastSoundMs = 0;
    _actualFps = 0.0f;
    _bassPulse = 0.0f;
    _audioStarted = false;
    _audioRebuffering = false;
    _streamEnded = true;

    uint32_t t0 = millis();
    while (_videoTaskBusy && (millis() - t0 < 200)) {
        delay(2);
    }

    if (_hwScrolled && _tft) {
        TftLockGuard lock;
        _tft->setVerticalScrollStart(0);
        _hwScrolled = false;
    }
    _swipeInProgress = false;

    portENTER_CRITICAL(&_vMux);
    _vHead = 0;
    _vTail = 0;
    _vCount = 0;
    for (int i = 0; i < VIDEO_RING_SLOTS; ++i) _videoSlots[i].ready = false;
    portEXIT_CRITICAL(&_vMux);

    portENTER_CRITICAL(&_aMux);
    _aHead = 0;
    _aTail = 0;
    _aCount = 0;
    portEXIT_CRITICAL(&_aMux);

    if (_initialized) {
        i2s_zero_dma_buffer(I2S_NUM_0);
    }
}

void AVPlayer::setPaused(bool paused) {
    _paused = paused;
    if (paused && _initialized) {
        i2s_zero_dma_buffer(I2S_NUM_0);
    }
    triggerOSD(OSD_TIMEOUT_MS);
}

void AVPlayer::flushAudio() {
    if (!_initialized) return;
    portENTER_CRITICAL(&_aMux);
    _aHead = 0;
    _aTail = 0;
    _aCount = 0;
    portEXIT_CRITICAL(&_aMux);
    _audioStarted = false;
    _audioRebuffering = false;
    _streamBeginMs = millis();
    _bassPulse = 0.0f;
    _eqDirty = true;
    i2s_zero_dma_buffer(I2S_NUM_0);
}

void AVPlayer::updateStreamMeta(const char* title, const char* channel) {
    portENTER_CRITICAL(&_metaMux);
    if (title && title[0]) {
        strlcpy(_meta.title, title, sizeof(_meta.title));
    }
    if (channel && channel[0]) {
        strlcpy(_meta.channel, channel, sizeof(_meta.channel));
    }
    portEXIT_CRITICAL(&_metaMux);
}

StreamMeta AVPlayer::getMetaCopy() const {
    portENTER_CRITICAL(&_metaMux);
    StreamMeta copy = _meta;
    portEXIT_CRITICAL(&_metaMux);
    return copy;
}

bool AVPlayer::isAudioOutputActive() const {
    if (_alarmRinging || _shortBeepReq) return true;
    if (_volume == 0) return false;
    if (_ttsCount > 0) return true;
    if (!_playing || _paused || !_audioStarted || _audioRebuffering) {
        return false;
    }
    return (millis() - _lastSoundMs) <= 450;
}

void AVPlayer::startAlarmRing(uint32_t maxDurationMs) {
    _alarmStopMs = millis() + maxDurationMs;
    _alarmRinging = true;
}

void AVPlayer::stopAlarmRing() {
    _alarmRinging = false;
    _shortBeepReq = false;
}

void AVPlayer::playShortBeep() {
    _shortBeepReq = true;
}

void AVPlayer::setVolume(uint8_t vol) {
    if (vol > 100) vol = 100;
    _volume = vol;
    if (vol == 0) {
        _volQ15 = 0;
        return;
    }
    // Natural perceptual hybrid dB curve: audible whisper at 2..20%, rich & distortion-free at 75..100%
    float norm = (float)vol / 100.0f;
    _volQ15 = (int32_t)(norm * (0.20f + 0.80f * norm) * 26200.0f);
}

void AVPlayer::setEqMode(uint8_t mode) {
    uint8_t m = (mode < 4U) ? mode : 0U;
    _eqMode = m;
    _eqDirty = true;
}

void AVPlayer::triggerOSD(uint32_t durationMs) {
    _osdVisible = true;
    _osdDirty = true;
    _osdExpireMs = millis() + durationMs;
}

void AVPlayer::triggerVolumeOSD(uint32_t durationMs) {
    _volOsdVisible = true;
    _volOsdDirty = true;
    _volOsdExpireMs = millis() + durationMs;
}

void AVPlayer::prepareTikTokSwipe() {
    endStream();
}

void AVPlayer::pushRectDma(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* src, int16_t srcStride) {
    if (!_tft || !src || w <= 0 || h <= 0) return;
    if ((!_dmaStripBuf[0]) || w > TFT_WIDTH) {
        if (w == srcStride) {
            _tft->pushImage(x, y, w, h, (const lgfx::swap565_t*)src);
        } else {
            for (int16_t r = 0; r < h; ++r) {
                _tft->pushImage(x, y + r, w, 1, (const lgfx::swap565_t*)(src + r * srcStride));
            }
        }
        return;
    }

    if (_dmaStripBuf[1]) {
        int bufIdx = 0;
        bool dmaActive = false;
        int16_t row = 0;
        while (row < h) {
            int16_t chunk = h - row;
            if (chunk > 16) chunk = 16;
            uint16_t* dst = _dmaStripBuf[bufIdx];
            if (w == srcStride) {
                memcpy(dst, src + row * srcStride, (size_t)w * (size_t)chunk * sizeof(uint16_t));
            } else {
                for (int16_t r = 0; r < chunk; ++r) {
                    memcpy(dst + r * w, src + (row + r) * srcStride, (size_t)w * sizeof(uint16_t));
                }
            }
            if (dmaActive) {
                _tft->waitDMA();
            }
            _tft->pushImageDMA(x, y + row, w, chunk, (const lgfx::swap565_t*)dst);
            dmaActive = true;
            bufIdx ^= 1;
            row += chunk;
        }
        if (dmaActive) {
            _tft->waitDMA();
        }
        return;
    }

    int16_t row = 0;
    while (row < h) {
        int16_t chunk = h - row;
        if (chunk > 16) chunk = 16;
        uint16_t* dst = _dmaStripBuf[0];
        if (w == srcStride) {
            memcpy(dst, src + row * srcStride, (size_t)w * (size_t)chunk * sizeof(uint16_t));
        } else {
            for (int16_t r = 0; r < chunk; ++r) {
                memcpy(dst + r * w, src + (row + r) * srcStride, (size_t)w * sizeof(uint16_t));
            }
        }
        _tft->pushImage(x, y + row, w, chunk, (const lgfx::swap565_t*)dst);
        row += chunk;
    }
}

bool AVPlayer::pushVideoFrame(const uint8_t* data, uint32_t len, uint32_t ptsMs) {
    if (!_initialized || !_playing || !_pushStageBuf || !data || len == 0 || len > VIDEO_MAX_FRAME_SZ) return false;

    // Copy 36KB frame OUTSIDE spinlock so Core 0 Wi-Fi/WDT interrupts are NEVER disabled!
    memcpy(_pushStageBuf, data, len);

    portENTER_CRITICAL(&_vMux);
    if (_vCount >= VIDEO_RING_SLOTS) {
        _vTail = (_vTail + 1) % VIDEO_RING_SLOTS;
        _vCount--;
    }
    VideoSlot& slot = _videoSlots[_vHead];
    if (slot.data) {
        uint8_t* oldBuf = slot.data;
        slot.data = _pushStageBuf;
        _pushStageBuf = oldBuf;
        slot.len = len;
        slot.ptsMs = ptsMs;
        slot.ready = true;
        _vHead = (_vHead + 1) % VIDEO_RING_SLOTS;
        _vCount++;
    }
    portEXIT_CRITICAL(&_vMux);
    return true;
}

uint32_t AVPlayer::pushAudioPCM(const uint8_t* data, uint32_t len, uint32_t /*ptsMs*/) {
    if (!_initialized || !_audioRing || !_playing || !data || len == 0) return 0;

    portENTER_CRITICAL(&_aMux);
    uint32_t freeSpace = AUDIO_RING_BYTES - _aCount;
    uint32_t toWrite = (len <= freeSpace) ? len : freeSpace;
    toWrite &= ~1U;

    if (toWrite > 0) {
        uint32_t firstChunk = AUDIO_RING_BYTES - _aHead;
        if (firstChunk > toWrite) firstChunk = toWrite;
        memcpy(_audioRing + _aHead, data, firstChunk);
        if (toWrite > firstChunk) {
            memcpy(_audioRing, data + firstChunk, toWrite - firstChunk);
        }
        _aHead = (_aHead + toWrite) % AUDIO_RING_BYTES;
        _aCount += toWrite;
    }
    portEXIT_CRITICAL(&_aMux);
    return toWrite;
}

uint32_t AVPlayer::popAudioPCM(uint8_t* dst, uint32_t maxBytes) {
    if (!_audioRing) return 0;
    portENTER_CRITICAL(&_aMux);
    uint32_t avail = _aCount;
    uint32_t toRead = (maxBytes <= avail) ? maxBytes : avail;
    toRead &= ~1U;

    if (toRead > 0) {
        uint32_t firstChunk = AUDIO_RING_BYTES - _aTail;
        if (firstChunk > toRead) firstChunk = toRead;
        memcpy(dst, _audioRing + _aTail, firstChunk);
        if (toRead > firstChunk) {
            memcpy(dst + firstChunk, _audioRing, toRead - firstChunk);
        }
        _aTail = (_aTail + toRead) % AUDIO_RING_BYTES;
        _aCount -= toRead;
    }
    portEXIT_CRITICAL(&_aMux);
    return toRead;
}

void AVPlayer::clearTts() {
    if (!_ttsRing) return;
    portENTER_CRITICAL(&_ttsMux);
    _ttsHead = 0;
    _ttsTail = 0;
    _ttsCount = 0;
    _ttsPrimed = false;
    _ttsFirstPushMs = 0;
    portEXIT_CRITICAL(&_ttsMux);
}

bool AVPlayer::isTtsActive() const {
    return _ttsCount > 0;
}

uint32_t AVPlayer::pushTtsPCM(const uint8_t* data, uint32_t len, bool clearFirst) {
    if (!_initialized || !_ttsRing || _ttsRingSize == 0 || !data || len == 0) return 0;
    if (clearFirst) clearTts();

    uint32_t nowMs = millis();
    portENTER_CRITICAL(&_ttsMux);
    uint32_t freeSpace = _ttsRingSize - _ttsCount;
    uint32_t toWrite = (len <= freeSpace) ? len : freeSpace;
    toWrite &= ~1U;

    if (toWrite > 0) {
        bool wasEmpty = (_ttsCount == 0);
        uint32_t firstChunk = _ttsRingSize - _ttsHead;
        if (firstChunk > toWrite) firstChunk = toWrite;
        memcpy(_ttsRing + _ttsHead, data, firstChunk);
        if (toWrite > firstChunk) {
            memcpy(_ttsRing, data + firstChunk, toWrite - firstChunk);
        }
        _ttsHead = (_ttsHead + toWrite) % _ttsRingSize;
        _ttsCount += toWrite;
        if (wasEmpty) {
            _ttsFirstPushMs = nowMs;
        }
    }
    portEXIT_CRITICAL(&_ttsMux);
    return toWrite;
}

uint32_t AVPlayer::popTtsPCM(uint8_t* dst, uint32_t maxBytes) {
    if (!_ttsRing || _ttsRingSize == 0) return 0;
    portENTER_CRITICAL(&_ttsMux);
    uint32_t avail = _ttsCount;
    uint32_t toRead = (maxBytes <= avail) ? maxBytes : avail;
    toRead &= ~1U;

    if (toRead > 0) {
        uint32_t firstChunk = _ttsRingSize - _ttsTail;
        if (firstChunk > toRead) firstChunk = toRead;
        memcpy(dst, _ttsRing + _ttsTail, firstChunk);
        if (toRead > firstChunk) {
            memcpy(dst + firstChunk, _ttsRing, toRead - firstChunk);
        }
        _ttsTail = (_ttsTail + toRead) % _ttsRingSize;
        _ttsCount -= toRead;
    }
    portEXIT_CRITICAL(&_ttsMux);
    return toRead;
}

uint8_t AVPlayer::getAudioBufferPct() const {
    return (uint8_t)((_aCount * 100UL) / AUDIO_RING_BYTES);
}

uint32_t AVPlayer::getAudioClockMs() const {
    uint64_t ms = (_audioSamplesPlayed * 1000ULL) / AUDIO_SAMPLE_RATE;
    return (ms > 70) ? (uint32_t)(ms - 70) : 0;
}

uint32_t AVPlayer::getElapsedSec() const {
    uint32_t el = _meta.startOffsetSec + (getAudioClockMs() / 1000);
    if (_meta.durationSec > 0 && el > _meta.durationSec) {
        el = _meta.durationSec;
    }
    return el;
}

void AVPlayer::setSeekTargetSec(int32_t targetSec) {
    _seekTargetSec = targetSec;
    triggerOSD(OSD_TIMEOUT_MS);
}

void AVPlayer::audioTaskEntry(void* arg) {
    ((AVPlayer*)arg)->audioTaskLoop();
}

void AVPlayer::videoTaskEntry(void* arg) {
    ((AVPlayer*)arg)->videoTaskLoop();
}

void AVPlayer::audioTaskLoop() {
    constexpr uint32_t CHUNK_SAMPLES = 512;
    constexpr uint32_t MONO_BYTES    = CHUNK_SAMPLES * sizeof(int16_t);
    constexpr uint32_t PREBUF_BYTES  = (AUDIO_SAMPLE_RATE * 2 * AUDIO_PREBUFFER_MS) / 1000;
    constexpr uint32_t REBUF_BYTES   = (AUDIO_SAMPLE_RATE * 2 * AUDIO_REBUFFER_MS) / 1000;

    // Static BSS buffers (off the AV_Audio task stack -> eliminates stack overflow risk)
    static int16_t monoBuf[CHUNK_SAMPLES];
    static int16_t ttsBuf[CHUNK_SAMPLES];
    static int16_t stereoBuf[CHUNK_SAMPLES * 2];
    bool needFadeIn = true;
    int32_t curGain = _volQ15;
    int32_t duckQ15 = 32768;
    // 2-pole low-pass filter (~138 Hz @ 22050 Hz) for real-time bass beat detection
    constexpr float BASS_LP_ALPHA = 0.038f;
    float bassLp1 = 0.0f;
    float bassLp2 = 0.0f;
    float bassAvg = 0.03f;
    float apAvgBytes = 28600.0f;
    uint8_t apSlipDiv = 0;
    uint32_t apFirstAudioMs = 0;
    float chimePhase = 0.0f;
    uint32_t alarmCycleSample = 0;
    uint32_t shortBeepRem = 0;
    bool wasAlarmRinging = false;

    while (true) {
        bool musicActive = (_playing && !_paused);
        bool musicReady = false;

        if (!musicActive) {
            needFadeIn = true;
            bassLp1 = 0.0f;
            bassLp2 = 0.0f;
            _bassPulse = 0.0f;
            apAvgBytes = 28600.0f;
            apSlipDiv = 0;
            apFirstAudioMs = 0;
        } else if (!_audioStarted) {
            apAvgBytes = 28600.0f;
            apSlipDiv = 0;
            if (_swipeInProgress) {
                _bassPulse = 0.0f;
            } else if (_isAirPlay) {
                // Wait cleanly for real PCM before timing out so RTSP->RTP startup gap never causes a false underrun
                if (_aCount > 0 && apFirstAudioMs == 0) {
                    apFirstAudioMs = millis();
                } else if (_aCount == 0) {
                    apFirstAudioMs = 0;
                }
                constexpr uint32_t AP_PREBUF_BYTES = 26460U; // 600 ms @ 22050Hz 16-bit mono
                bool timedOut = (apFirstAudioMs != 0 && _aCount >= 4096U && (millis() - apFirstAudioMs) > 1500UL);
                if (_aCount >= AP_PREBUF_BYTES || timedOut) {
                    _audioStarted = true;
                    _audioRebuffering = false;
                    needFadeIn = true;
                    musicReady = (_aCount >= MONO_BYTES);
                } else {
                    _bassPulse = 0.0f;
                }
            } else {
                uint32_t prebufTarget = _isTikTok ? 6144U : PREBUF_BYTES;
                uint32_t prebufTimeoutMs = _isTikTok ? 420UL : 850UL;
                if (_aCount >= prebufTarget || (millis() - _streamBeginMs) > prebufTimeoutMs) {
                    _audioStarted = true;
                    _audioRebuffering = false;
                    needFadeIn = true;
                    musicReady = (_aCount >= MONO_BYTES);
                } else {
                    _bassPulse = 0.0f;
                }
            }
        } else if (_audioRebuffering) {
            uint32_t rebufTarget = _isTikTok ? 4096U : (_isAirPlay ? 24255U : REBUF_BYTES);
            if (_aCount >= rebufTarget) {
                _audioRebuffering = false;
                needFadeIn = true;
                musicReady = (_aCount >= MONO_BYTES);
            } else {
                _bassPulse = 0.0f;
            }
        } else if (_aCount < MONO_BYTES) {
            // Buffer depleted: pause cleanly and rebuffer instead of 43Hz stuttering
            _audioRebuffering = true;
            if (_isAirPlay) _airplayUnderruns++;
            needFadeIn = true;
            _bassPulse = 0.0f;
        } else {
            musicReady = true;
        }

        constexpr uint32_t TTS_PREBUF_BYTES = 12288; // ~278 ms at 22050 Hz 16-bit mono
        bool ttsCanPlay = false;
        if (_ttsRing && _ttsCount > 0) {
            if (!_ttsPrimed) {
                if (_ttsCount >= TTS_PREBUF_BYTES || (millis() - _ttsFirstPushMs >= 220UL)) {
                    _ttsPrimed = true;
                }
            }
            ttsCanPlay = _ttsPrimed;
        } else {
            _ttsPrimed = false;
        }
        uint32_t ttsGot = ttsCanPlay ? popTtsPCM((uint8_t*)ttsBuf, MONO_BYTES) : 0;
        if (ttsGot > 0 && _ttsCount == 0) {
            _ttsPrimed = false;
        }
        uint32_t ttsSamples = ttsGot / 2;

        if (_alarmRinging && (int32_t)(millis() - _alarmStopMs) >= 0) {
            _alarmRinging = false;
        }
        if (_shortBeepReq) {
            _shortBeepReq = false;
            shortBeepRem = (AUDIO_SAMPLE_RATE * 180U) / 1000U;
            chimePhase = 0.0f;
        }
        if (_alarmRinging && !wasAlarmRinging) {
            alarmCycleSample = 0;
            chimePhase = 0.0f;
        }
        wasAlarmRinging = _alarmRinging;

        bool chimeActive = (_alarmRinging || shortBeepRem > 0);
        uint8_t effChimeVol = _volume;
        if (effChimeVol < 55) effChimeVol = 55;
        if (effChimeVol > 80) effChimeVol = 80;
        float chimeNorm = (float)effChimeVol / 100.0f;
        int32_t chimeGainQ15 = (int32_t)(chimeNorm * (0.20f + 0.80f * chimeNorm) * 24000.0f);

        auto nextChimeSample = [&]() -> int32_t {
            constexpr float kTwoPi = 6.2831853f;
            float freq = 0.0f;
            float env = 0.0f;
            if (shortBeepRem > 0) {
                uint32_t tot = (AUDIO_SAMPLE_RATE * 180U) / 1000U;
                uint32_t pos = tot - shortBeepRem;
                freq = 1046.5f;
                if (pos < 180U) env = (float)pos / 180.0f;
                else if (shortBeepRem < 600U) env = (float)shortBeepRem / 600.0f;
                else env = 1.0f;
                shortBeepRem--;
            } else if (_alarmRinging) {
                // Pleasant 1.0s 3-note rising chime (A5 -> C#6 -> E6 -> pause)
                uint32_t pos = alarmCycleSample % AUDIO_SAMPLE_RATE;
                alarmCycleSample++;
                if (pos < 3087U) { // 0..140ms
                    freq = 880.0f;
                    uint32_t rem = 3087U - pos;
                    env = (pos < 180U) ? ((float)pos / 180.0f) : ((rem < 450U) ? ((float)rem / 450.0f) : 1.0f);
                } else if (pos < 6174U) { // 140..280ms
                    uint32_t np = pos - 3087U;
                    uint32_t rem = 3087U - np;
                    freq = 1108.73f;
                    env = (np < 180U) ? ((float)np / 180.0f) : ((rem < 450U) ? ((float)rem / 450.0f) : 1.0f);
                } else if (pos < 11025U) { // 280..500ms
                    uint32_t np = pos - 6174U;
                    uint32_t rem = 4851U - np;
                    freq = 1318.51f;
                    env = (np < 180U) ? ((float)np / 180.0f) : ((rem < 1200U) ? ((float)rem / 1200.0f) : 1.0f);
                } else {
                    chimePhase = 0.0f;
                    return 0;
                }
            } else {
                return 0;
            }
            chimePhase += (kTwoPi * freq) / (float)AUDIO_SAMPLE_RATE;
            if (chimePhase >= kTwoPi) chimePhase -= kTwoPi;
            float s = (sinf(chimePhase) * 0.85f + sinf(chimePhase * 2.0f) * 0.15f) * env * 12500.0f;
            return (int32_t)s;
        };

        if (!musicReady && ttsSamples == 0 && !chimeActive) {
            duckQ15 = 32768;
            memset(stereoBuf, 0, sizeof(stereoBuf));
            size_t written = 0;
            i2s_write(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &written, portMAX_DELAY);
            continue;
        }

        if (!musicReady) {
            // Pure Chinese TTS pronunciation and/or Alarm Chime (music is idle, paused, or rebuffering)
            int32_t targetGain = _volQ15;
            for (uint32_t i = 0; i < CHUNK_SAMPLES; ++i) {
                if (curGain != targetGain) {
                    int32_t gDiff = targetGain - curGain;
                    int32_t gStep = gDiff >> 7;
                    if (gStep == 0) gStep = (gDiff > 0) ? 1 : -1;
                    curGain += gStep;
                }
                int32_t s = 0;
                if (i < ttsSamples) {
                    s = ((int32_t)ttsBuf[i] * curGain) >> 15;
                }
                if (chimeActive) {
                    int32_t cs = (nextChimeSample() * chimeGainQ15) >> 15;
                    s += cs;
                }
                if (s > 32767) s = 32767;
                else if (s < -32768) s = -32768;
                stereoBuf[2 * i]     = (int16_t)s;
                stereoBuf[2 * i + 1] = (int16_t)s;
            }
            if (ttsSamples > 0 || chimeActive) _lastSoundMs = millis();
            size_t written = 0;
            i2s_write(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &written, portMAX_DELAY);
            continue;
        }

        uint32_t got = 0;
        uint32_t samplesRead = 0;
        if (_isAirPlay && ttsSamples == 0) {
            apAvgBytes = apAvgBytes * 0.96f + (float)_aCount * 0.04f;
            apSlipDiv++;
            uint8_t period = 0;
            bool needStretch = false;
            if (apAvgBytes < 23000.0f && _aCount >= MONO_BYTES) {
                needStretch = true;
                period = (apAvgBytes < 16000.0f) ? 1 : 4;
            } else if (apAvgBytes > 44000.0f) {
                needStretch = false;
                period = (apAvgBytes > 75000.0f) ? 1 : 4;
            }

            if (period > 0 && needStretch && (apSlipDiv % period) == 0) {
                // Click-free midpoint interpolation (+0.049% to +0.195%) when buffer dips below 450 ms
                got = popAudioPCM((uint8_t*)monoBuf, MONO_BYTES - 2U);
                samplesRead = got / 2U;
                if (samplesRead == CHUNK_SAMPLES - 1U) {
                    int16_t mid = (int16_t)(((int32_t)monoBuf[255] + (int32_t)monoBuf[256]) >> 1);
                    memmove(&monoBuf[257], &monoBuf[256], (CHUNK_SAMPLES - 257U) * sizeof(int16_t));
                    monoBuf[256] = mid;
                    samplesRead = CHUNK_SAMPLES;
                }
            } else {
                got = popAudioPCM((uint8_t*)monoBuf, MONO_BYTES);
                samplesRead = got / 2U;
                if (period > 0 && !needStretch && (apSlipDiv % period) == 0 && samplesRead == CHUNK_SAMPLES) {
                    // Click-free catch-up (-0.049% to -0.195%) when buffer climbs above 950 ms
                    int16_t extra = 0;
                    if (popAudioPCM((uint8_t*)&extra, sizeof(extra)) == sizeof(extra)) {
                        monoBuf[CHUNK_SAMPLES - 1U] = (int16_t)(((int32_t)monoBuf[CHUNK_SAMPLES - 1U] + (int32_t)extra) >> 1);
                    }
                }
            }
        } else {
            got = popAudioPCM((uint8_t*)monoBuf, MONO_BYTES);
            samplesRead = got / 2U;
        }
        if (_eqDirty) {
            _eqDirty = false;
            _dsp.configure(_eqMode, (float)AUDIO_SAMPLE_RATE);
            if (!_audioStarted || needFadeIn) {
                _dsp.reset();
            }
        }
        if (samplesRead > 0) {
            _dsp.processBlock(monoBuf, samplesRead);
        }
        int32_t targetGain = _volQ15;
        int32_t targetDuck = chimeActive ? 6144 : ((ttsSamples > 0 || _ttsCount > 0) ? 8192 : 32768);
        if (needFadeIn) curGain = targetGain;

        int32_t peakAbs = 0;
        float bassSumSq = 0.0f;
        uint32_t mixSamples = (samplesRead > ttsSamples) ? samplesRead : ttsSamples;
        if (chimeActive && CHUNK_SAMPLES > mixSamples) mixSamples = CHUNK_SAMPLES;
        for (uint32_t i = 0; i < mixSamples; ++i) {
            int32_t m = 0;
            if (i < samplesRead) {
                float rawF = (float)monoBuf[i];
                int32_t rawAbs = monoBuf[i] < 0 ? -(int32_t)monoBuf[i] : (int32_t)monoBuf[i];
                if (rawAbs > peakAbs) peakAbs = rawAbs;

                // Isolate sub-bass / kick (<140 Hz) via cascaded 2-pole LPF
                bassLp1 += BASS_LP_ALPHA * (rawF - bassLp1);
                bassLp2 += BASS_LP_ALPHA * (bassLp1 - bassLp2);
                bassSumSq += bassLp2 * bassLp2;
                m = ((int32_t)monoBuf[i] * duckQ15) >> 15;
            }

            if (duckQ15 != targetDuck) {
                int32_t dDiff = targetDuck - duckQ15;
                int32_t dStep = dDiff >> 7;
                if (dStep == 0) dStep = (dDiff > 0) ? 1 : -1;
                duckQ15 += dStep;
            }

            // Zipper-free exponential gain slewing (~5.8ms tau => 95% settled in ~17ms, zero clicks/pops)
            if (curGain != targetGain) {
                int32_t gDiff = targetGain - curGain;
                int32_t gStep = gDiff >> 7;
                if (gStep == 0) gStep = (gDiff > 0) ? 1 : -1;
                curGain += gStep;
            }

            int32_t t = (i < ttsSamples) ? (int32_t)ttsBuf[i] : 0;
            int32_t mixed = m + t;
            if (mixed > 32767) mixed = 32767;
            else if (mixed < -32768) mixed = -32768;

            int32_t gain = curGain;
            if (needFadeIn && i < 64) {
                gain = (curGain * (int32_t)i) >> 6;
            }
            int32_t s = (mixed * gain) >> 15;
            if (chimeActive) {
                s += (nextChimeSample() * chimeGainQ15) >> 15;
            }
            if (s > 32767) s = 32767;
            else if (s < -32768) s = -32768;
            stereoBuf[2 * i]     = (int16_t)s;
            stereoBuf[2 * i + 1] = (int16_t)s;
        }
        if (peakAbs > 90 || ttsSamples > 0 || chimeActive) {
            _lastSoundMs = millis();
        }
        // Adaptive bass transient / beat detector (only triggers on real bass hits)
        if (samplesRead > 0) {
            float bassRms = sqrtf(bassSumSq / (float)samplesRead) / 32768.0f;
            bassAvg = bassAvg * 0.92f + bassRms * 0.08f;
            if (bassAvg < 0.015f) bassAvg = 0.015f;

            if (bassRms > 0.024f && bassRms > bassAvg * 1.24f) {
                float denom = bassAvg * 0.85f;
                if (denom < 0.040f) denom = 0.040f;
                float pulse = (bassRms - bassAvg * 1.08f) / denom;
                pulse *= (0.70f + 1.80f * bassRms);
                if (pulse > 1.0f) pulse = 1.0f;
                if (pulse > _bassPulse) _bassPulse = pulse;
            } else {
                float decayed = _bassPulse * 0.55f;
                _bassPulse = (decayed < 0.02f) ? 0.0f : decayed;
            }
        }
        // Feed PCM ring buffer for real-time FFT spectrum visualizer
        uint32_t wp = _vizWritePos;
        for (uint32_t i = 0; i < samplesRead; ++i) {
            _vizRing[(wp + i) & (VIZ_RING_SZ - 1)] = monoBuf[i];
        }
        _vizWritePos = wp + samplesRead;
        needFadeIn = false;

        for (uint32_t i = mixSamples; i < CHUNK_SAMPLES; ++i) {
            stereoBuf[2 * i]     = 0;
            stereoBuf[2 * i + 1] = 0;
        }

        size_t written = 0;
        i2s_write(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &written, portMAX_DELAY);
        _audioSamplesPlayed += samplesRead;
    }
}

int AVPlayer::jpegDrawCallback(JPEGDRAW* pDraw) {
    AVPlayer* self = _instance;
    if (!self || !self->_frameBuf || !self->_playing) return 0;

    int16_t dispW = self->_meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
    int16_t dispH = self->_meta.portrait ? TFT_WIDTH  : TFT_HEIGHT;
    int16_t dstX = self->_frameOffsetX + pDraw->x;
    int16_t dstY = self->_frameOffsetY + pDraw->y;
    int16_t w = pDraw->iWidth;
    int16_t h = pDraw->iHeight;
    int16_t srcOffX = 0;
    int16_t srcOffY = 0;
    const uint16_t* src = pDraw->pPixels;

    if (dstX < 0) { srcOffX = -dstX; w -= srcOffX; dstX = 0; }
    if (dstY < 0) { srcOffY = -dstY; h -= srcOffY; dstY = 0; }
    if (dstX >= dispW || dstY >= dispH || w <= 0 || h <= 0) return 1;
    if (dstX + w > dispW) w = dispW - dstX;
    if (dstY + h > dispH) h = dispH - dstY;
    if (w <= 0 || h <= 0) return 1;

    const int16_t srcStride = pDraw->iWidth;
    uint16_t* dstPtr = self->_frameBuf + dstY * dispW + dstX;
    const uint16_t* srcPtr = src + srcOffY * srcStride + srcOffX;
    const size_t rowBytes = (size_t)w * sizeof(uint16_t);
    if (w == dispW && srcStride == dispW && dstX == 0 && srcOffX == 0) {
        memcpy(dstPtr, srcPtr, (size_t)h * rowBytes);
    } else {
        for (int16_t row = 0; row < h; ++row) {
            memcpy(dstPtr, srcPtr, rowBytes);
            dstPtr += dispW;
            srcPtr += srcStride;
        }
    }
    return 1;
}

void AVPlayer::videoTaskLoop() {
    uint8_t* frameCopy = (uint8_t*)heap_caps_malloc(VIDEO_MAX_FRAME_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!frameCopy) frameCopy = (uint8_t*)malloc(VIDEO_MAX_FRAME_SZ);

    while (true) {
        if (!_playing || _meta.audioOnly || !frameCopy || !_frameBuf || _videoSuspended) {
            _videoTaskBusy = false;
            vTaskDelay(pdMS_TO_TICKS(15));
            continue;
        }

        _videoTaskBusy = true;

        if (_needFullClear && _tft) {
            _needFullClear = false;
            TftLockGuard lock;
            _tft->startWrite();
            _tft->fillScreen(TFT_BLACK);
            _tft->endWrite();
            _osdDirty = true;
        }

        if (_osdVisible && (int32_t)(millis() - _osdExpireMs) >= 0) {
            _osdVisible = false;
            _needClearMargins = true;
            if (_paused && _tft) {
                int16_t dispW = _meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
                int16_t dispH = _meta.portrait ? TFT_WIDTH : TFT_HEIGHT;
                TftLockGuard lock;
                if (_tft->width() == dispW && _tft->height() == dispH) {
                    _tft->startWrite();
                    pushRectDma(0, 0, dispW, dispH, _frameBuf, dispW);
                    _tft->endWrite();
                }
            }
        }
        if (_volOsdVisible && (int32_t)(millis() - _volOsdExpireMs) >= 0) {
            _volOsdVisible = false;
            if (_paused && !_osdVisible && _tft) {
                int16_t dispW = _meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
                int16_t dispH = _meta.portrait ? TFT_WIDTH : TFT_HEIGHT;
                TftLockGuard lock;
                if (_tft->width() == dispW && _tft->height() == dispH) {
                    _tft->startWrite();
                    pushRectDma(0, 0, dispW, VOL_OSD_TOP_H, _frameBuf, dispW);
                    _tft->endWrite();
                }
            }
        }

        if (_osdVisible) {
            uint32_t curSec = getElapsedSec();
            if (curSec != _lastOsdSec) {
                _lastOsdSec = curSec;
                _osdDirty = true;
            }
        }

        if (((_osdVisible && _osdDirty) || (_volOsdVisible && _volOsdDirty)) && _osdDrawCb && _tft && _playing) {
            _osdDirty = false;
            _volOsdDirty = false;
            TftLockGuard lock;
            _osdDrawCb(_tft, this);
        }

        if (_paused && !_osdDirty && !_volOsdDirty) {
            _videoTaskBusy = false;
            vTaskDelay(pdMS_TO_TICKS(25));
            continue;
        }
        bool tkPendingSwipe = (_meta.isTikTok && _pendingSlideInDir != 0);
        if (!_audioStarted && !tkPendingSwipe) {
            _videoTaskBusy = false;
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        uint32_t len = 0;
        uint32_t ptsMs = 0;
        bool hasFrame = false;

        // O(1) peek under spinlock (no 36KB memcpy while interrupts are disabled!)
        portENTER_CRITICAL(&_vMux);
        if (_vCount > 0) {
            VideoSlot& slot = _videoSlots[_vTail];
            if (slot.ready && slot.data && slot.len >= 4 && slot.len <= VIDEO_MAX_FRAME_SZ) {
                len = slot.len;
                ptsMs = slot.ptsMs;
                hasFrame = true;
            }
        }
        portEXIT_CRITICAL(&_vMux);

        if (!hasFrame) {
            _videoTaskBusy = false;
            vTaskDelay(pdMS_TO_TICKS(4));
            continue;
        }

        uint32_t audioMs = getAudioClockMs();
        int32_t diff = (int32_t)ptsMs - (int32_t)audioMs;
        _lastSyncOffsetMs = diff;

        // Relieve ring pressure if buffer fills near capacity (prevents 0.2 FPS stalls)
        bool highPressure = (_vCount >= (VIDEO_RING_SLOTS - 4));
        if (!tkPendingSwipe && !highPressure && diff > 14) {
            _videoTaskBusy = false;
            uint32_t waitMs = (diff > 30) ? 20 : (uint32_t)(diff - 4);
            vTaskDelay(pdMS_TO_TICKS(waitMs));
            continue;
        }

        // O(1) zero-copy buffer swap & pop under spinlock (~3 CPU instructions)
        bool popped = false;
        bool skipLate = (!highPressure && diff < -90);
        portENTER_CRITICAL(&_vMux);
        if (_vCount > 0) {
            VideoSlot& slot = _videoSlots[_vTail];
            if (skipLate && _vCount > 1) {
                slot.ready = false;
                _vTail = (_vTail + 1) % VIDEO_RING_SLOTS;
                _vCount--;
            } else if (slot.ready && slot.data && slot.len >= 4 && slot.len <= VIDEO_MAX_FRAME_SZ) {
                len = slot.len;
                uint8_t* tmp = slot.data;
                slot.data = frameCopy;
                frameCopy = tmp;
                slot.ready = false;
                _vTail = (_vTail + 1) % VIDEO_RING_SLOTS;
                _vCount--;
                popped = true;
            } else {
                slot.ready = false;
                _vTail = (_vTail + 1) % VIDEO_RING_SLOTS;
                _vCount--;
            }
        }
        portEXIT_CRITICAL(&_vMux);

        if (!popped) {
            _videoTaskBusy = false;
            continue;
        }

        uint8_t* decodeSrc = frameCopy;
        if (_jpegDecodeBuf && len <= VIDEO_MAX_FRAME_SZ) {
            memcpy(_jpegDecodeBuf, frameCopy, len);
            decodeSrc = _jpegDecodeBuf;
        }

        if (_jpeg.openRAM(decodeSrc, len, jpegDrawCallback)) {
            int16_t dispW = _meta.portrait ? TFT_HEIGHT : TFT_WIDTH;
            int16_t dispH = _meta.portrait ? TFT_WIDTH  : TFT_HEIGHT;
            int imgW = _jpeg.getWidth();
            int imgH = _jpeg.getHeight();
            _frameOffsetX = (dispW - imgW) / 2;
            _frameOffsetY = (dispH - imgH) / 2;

            if (_needClearMargins || imgW != _lastImgW || imgH != _lastImgH) {
                _needClearMargins = false;
                _lastImgW = imgW;
                _lastImgH = imgH;
                memset(_frameBuf, 0, TFT_WIDTH * TFT_HEIGHT * sizeof(uint16_t));
            }

            _jpeg.setPixelType(RGB565_BIG_ENDIAN);
            _jpeg.decode(0, 0, 0);
            _jpeg.close();

            // Single continuous SPI DMA burst for the active video rectangle
            int yStart = 0;
            int yEnd   = dispH;
            if (_osdVisible) {
                yStart = _meta.portrait ? TK_OSD_TOP_H : OSD_TOP_H;
                yEnd   = dispH - (_meta.portrait ? TK_OSD_BOTTOM_H : OSD_BOTTOM_H);
            } else if (_volOsdVisible) {
                yStart = VOL_OSD_TOP_H;
            }
            int yH     = yEnd - yStart;
            if (yH > 0 && _playing && _tft) {
                bool pushedFull = false;
                if (_pendingSlideInDir != 0 && _meta.isTikTok) {
                    int8_t sdir = _pendingSlideInDir;
                    _pendingSlideInDir = 0;
                    _swipeInProgress = true;
                    uint8_t rot = _tft->getRotation() & 3;
                    bool canHwScroll = (_meta.portrait && dispW == 240 && dispH == 320 &&
                                        yStart == 0 && yH == 320 && (rot == 0 || rot == 2));
                    if (canHwScroll) {
                        bool initOk = false;
                        {
                            TftLockGuard lock;
                            initOk = (_playing && _tft->width() == 240 && _tft->height() == 320);
                            if (initOk) {
                                _tft->setVerticalScrollArea(0, 320, 0);
                                _tft->setVerticalScrollStart(0);
                                _hwScrolled = false;
                            }
                        }
                        if (initOk) {
                            constexpr float kDurMs = 135.0f;
                            uint32_t animT0 = millis() - 8;
                            TickType_t lastWake = xTaskGetTickCount();
                            int16_t prevOff = 0;
                            while (_playing) {
                                float t = (float)(millis() - animT0) / kDurMs;
                                if (t > 1.0f) t = 1.0f;
                                float u = 1.0f - t;
                                float e = 1.0f - u * u * u;
                                int16_t off = (int16_t)roundf(320.0f * e);
                                if (off <= prevOff && t < 1.0f) {
                                    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(8));
                                    continue;
                                }
                                bool dimOk = false;
                                {
                                    TftLockGuard lock;
                                    dimOk = (_playing && _tft->width() == 240 && _tft->height() == 320);
                                    if (dimOk) {
                                        int16_t delta = off - prevOff;
                                        _tft->startWrite();
                                        if (delta > 0) {
                                            if (sdir > 0) {
                                                pushRectDma(0, prevOff, 240, delta,
                                                            _frameBuf + prevOff * 240, 240);
                                            } else {
                                                int16_t dstY = 320 - off;
                                                pushRectDma(0, dstY, 240, delta,
                                                            _frameBuf + dstY * 240, 240);
                                            }
                                        }
                                        uint16_t vsp = 0;
                                        if (sdir > 0) {
                                            vsp = (rot == 2) ? (uint16_t)((320 - off) % 320) : (uint16_t)(off % 320);
                                        } else {
                                            vsp = (rot == 2) ? (uint16_t)(off % 320) : (uint16_t)((320 - off) % 320);
                                        }
                                        _tft->setVerticalScrollStart(vsp);
                                        _tft->endWrite();
                                        _hwScrolled = (off < 320);
                                        if (off >= 320) pushedFull = true;
                                    }
                                }
                                if (!dimOk) break;
                                prevOff = off;
                                if (t >= 1.0f || off >= 320) break;
                                vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(8));
                            }
                            if (_hwScrolled) {
                                TftLockGuard lock;
                                _tft->setVerticalScrollStart(0);
                                _hwScrolled = false;
                            }
                        }
                    } else {
                        constexpr float kDurMs = 110.0f;
                        uint32_t animT0 = millis() - 10;
                        int16_t prevOff = 0;
                        while (_playing) {
                            float t = (float)(millis() - animT0) / kDurMs;
                            if (t > 1.0f) t = 1.0f;
                            float u = 1.0f - t;
                            float e = 1.0f - u * u * u;
                            int16_t off = (int16_t)roundf((float)yH * e);
                            if (off <= prevOff && t < 1.0f) {
                                vTaskDelay(pdMS_TO_TICKS(10));
                                continue;
                            }
                            bool dimOk = false;
                            {
                                TftLockGuard lock;
                                dimOk = (_playing && _tft->width() == dispW && _tft->height() == dispH);
                                if (dimOk) {
                                    int16_t delta = off - prevOff;
                                    _tft->startWrite();
                                    if (delta > 0) {
                                        if (sdir > 0) {
                                            int16_t dstY = yStart + yH - off;
                                            pushRectDma(0, dstY, dispW, delta, _frameBuf + dstY * dispW, dispW);
                                        } else {
                                            int16_t dstY = yStart + prevOff;
                                            pushRectDma(0, dstY, dispW, delta, _frameBuf + dstY * dispW, dispW);
                                        }
                                    }
                                    _tft->endWrite();
                                    if (off >= yH) pushedFull = true;
                                }
                            }
                            if (!dimOk) break;
                            prevOff = off;
                            if (t >= 1.0f || off >= yH) break;
                            vTaskDelay(pdMS_TO_TICKS(10));
                        }
                    }
                    _swipeInProgress = false;
                }
                if (!pushedFull && _playing) {
                    TftLockGuard lock;
                    if (_playing && _tft->width() == dispW && _tft->height() == dispH) {
                        _tft->startWrite();
                        pushRectDma(0, yStart, dispW, yH, _frameBuf + yStart * dispW, dispW);
                        _tft->endWrite();
                    }
                }
            }

            _fpsFrameCount++;
        }

        _videoTaskBusy = false;

        uint32_t now = millis();
        uint32_t elapsed = now - _fpsWindowStartMs;
        if (elapsed >= 1000) {
            _actualFps = (_fpsFrameCount * 1000.0f) / (float)elapsed;
            _fpsFrameCount = 0;
            _fpsWindowStartMs = now;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

// ============================================================================
// 512-point Radix-2 FFT for Real-Time 32-Bar Music Spectrum Visualizer
// ============================================================================
bool AVPlayer::computeSpectrum(float* outBars, int numBars) {
    if (!outBars || numBars <= 0) return false;
    if (!_playing || _paused || !_audioStarted || _audioRebuffering || _volume == 0) {
        for (int i = 0; i < numBars; ++i) outBars[i] = 0.0f;
        return false;
    }

    constexpr int N = 512;
    constexpr int MAX_VIZ_BARS = 32;
    static bool s_fftInit = false;
    static float s_win[N];
    static float s_cos[N / 2];
    static float s_sin[N / 2];
    static float s_re[N];
    static float s_im[N];
    static int s_binLo[MAX_VIZ_BARS];
    static int s_binHi[MAX_VIZ_BARS];
    static int s_binInitCount = 0;

    if (!s_fftInit) {
        for (int i = 0; i < N; ++i) {
            s_win[i] = 0.5f - 0.5f * cosf(6.2831853f * (float)i / (float)(N - 1));
        }
        for (int i = 0; i < N / 2; ++i) {
            s_cos[i] = cosf(-6.2831853f * (float)i / (float)N);
            s_sin[i] = sinf(-6.2831853f * (float)i / (float)N);
        }
        s_fftInit = true;
    }

    constexpr float binHz = (float)AUDIO_SAMPLE_RATE / (float)N;
    constexpr float fMin = 65.0f;
    constexpr float fMax = 8000.0f;
    if (numBars <= MAX_VIZ_BARS && s_binInitCount != numBars) {
        for (int b = 0; b < numBars; ++b) {
            int lo = (int)ceilf(fMin * powf(fMax / fMin, (float)b / (float)numBars) / binHz);
            int hi = (int)ceilf(fMin * powf(fMax / fMin, (float)(b + 1) / (float)numBars) / binHz);
            if (lo < 1) lo = 1;
            if (hi <= lo) hi = lo + 1;
            if (hi > N / 2) hi = N / 2;
            s_binLo[b] = lo;
            s_binHi[b] = hi;
        }
        s_binInitCount = numBars;
    }

    uint32_t end = _vizWritePos;
    if (end < (uint32_t)N) {
        for (int i = 0; i < numBars; ++i) outBars[i] = 0.0f;
        return false;
    }

    uint32_t p = end - (uint32_t)N;
    for (int i = 0; i < N; ++i) {
        s_re[i] = ((float)_vizRing[(p + i) & (VIZ_RING_SZ - 1)] / 32768.0f) * s_win[i];
        s_im[i] = 0.0f;
    }

    // Bit-reversal permutation
    for (int i = 1, j = 0; i < N; ++i) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) {
            float t = s_re[i]; s_re[i] = s_re[j]; s_re[j] = t;
        }
    }

    // Cooley-Tukey FFT
    for (int len = 2; len <= N; len <<= 1) {
        int step = N / len;
        int half = len >> 1;
        for (int i = 0; i < N; i += len) {
            for (int k = 0; k < half; ++k) {
                float wr = s_cos[k * step];
                float wi = s_sin[k * step];
                int a = i + k;
                int b = a + half;
                float xr = s_re[b] * wr - s_im[b] * wi;
                float xi = s_re[b] * wi + s_im[b] * wr;
                s_re[b] = s_re[a] - xr;
                s_im[b] = s_im[a] - xi;
                s_re[a] += xr;
                s_im[a] += xi;
            }
        }
    }

    // Map FFT bins logarithmically from 65 Hz to 8000 Hz into numBars (using precomputed bin bounds)
    constexpr float invNorm = 1.0f / (float)(N / 4);
    for (int b = 0; b < numBars; ++b) {
        int lo, hi;
        if (b < MAX_VIZ_BARS && s_binInitCount == numBars) {
            lo = s_binLo[b];
            hi = s_binHi[b];
        } else {
            lo = (int)ceilf(fMin * powf(fMax / fMin, (float)b / (float)numBars) / binHz);
            hi = (int)ceilf(fMin * powf(fMax / fMin, (float)(b + 1) / (float)numBars) / binHz);
            if (lo < 1) lo = 1;
            if (hi <= lo) hi = lo + 1;
            if (hi > N / 2) hi = N / 2;
        }

        float maxE = 0.0f;
        for (int k = lo; k < hi; ++k) {
            float e = s_re[k] * s_re[k] + s_im[k] * s_im[k];
            if (e > maxE) maxE = e;
        }
        float mag = sqrtf(maxE) * invNorm;
        float db = 20.0f * log10f(mag + 1e-6f) + ((float)b * 11.0f / (float)numBars);
        float lvl = (db + 56.0f) / 42.0f;
        if (lvl < 0.0f) lvl = 0.0f;
        if (lvl > 1.0f) lvl = 1.0f;
        outBars[b] = lvl;
    }
    return true;
}
