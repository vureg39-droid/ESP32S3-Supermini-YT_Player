#pragma once
#include <Arduino.h>
#include <JPEGDEC.h>
#include "config.h"
#include "display_driver.h"
#include "audio_dsp.h"

struct StreamMeta {
    char     id[32];
    char     title[128];
    char     channel[64];
    uint32_t durationSec;
    uint32_t startOffsetSec;
    uint32_t streamGen;
    uint8_t  targetFps;
    char     scaleMode[16]; // "fit", "stretch", "crop"
    bool     audioOnly;
    bool     isLive;
    bool     isFav;
    bool     portrait;
    bool     isTikTok;
    bool     isAirPlay;
    uint16_t tkIdx;
    uint16_t tkTotal;
    int8_t   slideDir;
};

class AVPlayer {
public:
    bool begin(LGFX_ST7789* tft);
    void startTasks();

    // Stream lifecycle
    void beginStream(const StreamMeta& meta);
    void endStream();
    bool isInitialized() const { return _initialized; }
    bool isPlaying() const { return _playing; }
    bool isPaused()  const { return _paused; }
    bool isAudioOnly() const { return _meta.audioOnly; }
    bool isLive() const { return _meta.isLive; }
    bool isPortrait() const { return _meta.portrait; }
    bool isTikTok() const { return _isTikTok; }
    bool isAirPlay() const { return _playing && _isAirPlay; }
    bool isAudioOutputActive() const;
    void setPaused(bool paused);
    void flushAudio();
    void updateStreamMeta(const char* title, const char* channel);
    void setMetaFav(bool fav) { _meta.isFav = fav; }
    bool computeSpectrum(float* outBars, int numBars = 32);

    // Push incoming packets from Core 0 TCP task
    bool pushVideoFrame(const uint8_t* data, uint32_t len, uint32_t ptsMs);
    uint32_t pushAudioPCM(const uint8_t* data, uint32_t len, uint32_t ptsMs);
    uint32_t pushTtsPCM(const uint8_t* data, uint32_t len, bool clearFirst = false);
    void clearTts();
    bool isTtsActive() const;

    // Controls & OSD
    void setVolume(uint8_t vol);
    uint8_t getVolume() const { return _volume; }
    void setEqMode(uint8_t mode);
    uint8_t getEqMode() const { return _eqMode; }
    void startAlarmRing(uint32_t maxDurationMs = 45000UL);
    void stopAlarmRing();
    bool isAlarmRinging() const { return _alarmRinging; }
    void playShortBeep();
    void triggerOSD(uint32_t durationMs = OSD_TIMEOUT_MS);
    void triggerVolumeOSD(uint32_t durationMs = 1600);
    void setVideoSuspended(bool suspended) { _videoSuspended = suspended; }
    bool isVideoSuspended() const { return _videoSuspended; }
    bool isVideoBusy() const { return _videoTaskBusy; }
    void requestFullRedraw() { _needFullClear = true; }
    void prepareTikTokSwipe();
    bool isSwiping() const { return _swipeInProgress; }
    bool isOSDVisible() const { return _osdVisible || _volOsdVisible; }
    bool isFullOSDVisible() const { return _osdVisible; }
    bool isVolumeOSDVisible() const { return _volOsdVisible; }
    void setSeekTargetSec(int32_t targetSec);
    int32_t getSeekTargetSec() const { return _seekTargetSec; }

    // Telemetry
    float    getActualFps() const { return _actualFps; }
    uint8_t  getAudioBufferPct() const;
    int32_t  getLastSyncOffsetMs() const { return _lastSyncOffsetMs; }
    uint32_t getAudioClockMs() const;
    uint32_t getElapsedSec() const;
    uint32_t getStreamGen() const { return _meta.streamGen; }
    uint16_t getAirPlayUnderruns() const { return _airplayUnderruns; }
    const StreamMeta& getMeta() const { return _meta; }
    StreamMeta getMetaCopy() const;
    float    getBassLevel() const { return _bassPulse; }

    void setOSDDrawCallback(void (*cb)(LGFX_ST7789* tft, const AVPlayer* player)) {
        _osdDrawCb = cb;
    }

private:
    struct VideoSlot {
        uint8_t* data;
        uint32_t len;
        uint32_t ptsMs;
        bool     ready;
    };

    LGFX_ST7789* _tft = nullptr;
    JPEGDEC      _jpeg;
    StreamMeta   _meta{};
    mutable portMUX_TYPE _metaMux = portMUX_INITIALIZER_UNLOCKED;
    bool         _initialized = false;

    // Synthesized Alarm / Timer Chime state
    volatile bool     _alarmRinging = false;
    volatile uint32_t _alarmStopMs = 0;
    volatile bool     _shortBeepReq = false;

    // PSRAM Video Ring Buffer
    VideoSlot    _videoSlots[VIDEO_RING_SLOTS]{};
    uint8_t*     _pushStageBuf = nullptr;
    volatile uint8_t _vHead = 0;
    volatile uint8_t _vTail = 0;
    volatile uint8_t _vCount = 0;
    portMUX_TYPE _vMux = portMUX_INITIALIZER_UNLOCKED;

    // PSRAM Audio Ring Buffer
    uint8_t*     _audioRing = nullptr;
    volatile uint32_t _aHead = 0;
    volatile uint32_t _aTail = 0;
    volatile uint32_t _aCount = 0;
    portMUX_TYPE _aMux = portMUX_INITIALIZER_UNLOCKED;

    // PSRAM TTS Ring Buffer (independent Chinese pronunciation voiceover with music ducking)
    uint8_t*     _ttsRing = nullptr;
    uint32_t     _ttsRingSize = 0;
    volatile uint32_t _ttsHead = 0;
    volatile uint32_t _ttsTail = 0;
    volatile uint32_t _ttsCount = 0;
    volatile bool     _ttsPrimed = false;
    volatile uint32_t _ttsFirstPushMs = 0;
    portMUX_TYPE _ttsMux = portMUX_INITIALIZER_UNLOCKED;

    // PSRAM RGB565 Framebuffer + Internal-SRAM ping-pong GDMA & zero-wait JPEG buffer
    uint16_t*     _frameBuf = nullptr;
    uint16_t*     _dmaStripBuf[2] = {nullptr, nullptr};
    uint8_t*      _jpegDecodeBuf = nullptr;
    volatile bool _swipeInProgress = false;
    volatile bool _hwScrolled = false;

    // Playback state
    volatile bool     _playing = false;
    volatile bool     _paused = false;
    volatile bool     _isAirPlay = false;
    volatile bool     _isTikTok = false;
    volatile bool     _audioStarted = false;
    volatile bool     _audioRebuffering = false;
    volatile bool     _streamEnded = false;
    volatile bool     _videoTaskBusy = false;
    volatile bool     _videoSuspended = false;
    volatile bool     _needFullClear = false;
    volatile uint32_t _streamBeginMs = 0;
    volatile uint64_t _audioSamplesPlayed = 0;
    volatile uint8_t  _volume = DEFAULT_VOLUME;
    volatile int32_t  _volQ15 = 18000;
    AudioDsp          _dsp;
    volatile uint8_t  _eqMode = 0;
    volatile bool     _eqDirty = true;

    // OSD overlay state
    volatile bool     _osdVisible = false;
    volatile bool     _osdDirty = false;
    volatile bool     _volOsdVisible = false;
    volatile bool     _volOsdDirty = false;
    volatile bool     _needClearMargins = false;
    volatile uint32_t _osdExpireMs = 0;
    volatile uint32_t _volOsdExpireMs = 0;
    volatile int8_t   _pendingSlideInDir = 0;
    volatile uint32_t _lastSoundMs = 0;
    volatile float    _bassPulse = 0.0f;
    uint32_t          _lastOsdSec = 0xFFFFFFFFUL;
    volatile int32_t  _seekTargetSec = -1;
    void (*_osdDrawCb)(LGFX_ST7789* tft, const AVPlayer* player) = nullptr;

    // Telemetry
    volatile float    _actualFps = 0.0f;
    volatile int32_t  _lastSyncOffsetMs = 0;
    volatile uint16_t _airplayUnderruns = 0;
    uint32_t          _fpsWindowStartMs = 0;
    uint16_t          _fpsFrameCount = 0;

    // Frame offset for centered fit mode
    int16_t _frameOffsetX = 0;
    int16_t _frameOffsetY = 0;
    int16_t _lastImgW = 0;
    int16_t _lastImgH = 0;

    // Real-time PCM ring buffer for 32-bar FFT visualizer (Music/Radio mode)
    static constexpr uint32_t VIZ_RING_SZ = 2048;
    int16_t           _vizRing[VIZ_RING_SZ]{};
    volatile uint32_t _vizWritePos = 0;

    TaskHandle_t _audioTaskHandle = nullptr;
    TaskHandle_t _videoTaskHandle = nullptr;

    static void audioTaskEntry(void* arg);
    static void videoTaskEntry(void* arg);
    void audioTaskLoop();
    void videoTaskLoop();

    void initI2S();
    void pushRectDma(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* src, int16_t srcStride);
    uint32_t popAudioPCM(uint8_t* dst, uint32_t maxBytes);
    uint32_t popTtsPCM(uint8_t* dst, uint32_t maxBytes);

    static int jpegDrawCallback(JPEGDRAW* pDraw);
    static AVPlayer* _instance;
};
