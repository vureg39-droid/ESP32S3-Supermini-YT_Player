#pragma once
#include <stddef.h>
#include <stdint.h>

struct AlacConfig {
    uint32_t frameLength        = 352;
    uint8_t  sampleSize         = 16;
    uint8_t  riceHistoryMult    = 40;
    uint8_t  riceInitialHistory = 10;
    uint8_t  riceKModifier      = 14;
    uint8_t  numChannels        = 2;
    uint32_t sampleRate         = 44100;
};

class AlacDecoder {
public:
    static constexpr int MAX_SAMPLES = 4096;

    AlacDecoder() = default;
    ~AlacDecoder();

    bool begin();
    void setConfig(const AlacConfig& cfg);
    bool configureFromFmtp(const char* fmtpStr);
    const AlacConfig& config() const { return _cfg; }

    // Decodes one Apple Lossless packet into interleaved 16-bit stereo PCM (L, R, L, R...).
    // Returns number of decoded stereo sample frames (>0), or <0 on malformed packet.
    int decodeFrame(const uint8_t* inBuf, size_t inLen, int16_t* outInterleavedLR, int maxStereoSamples);

    // Decodes raw big-endian L16/44100/2 RTP payload into interleaved 16-bit stereo PCM.
    static int decodeL16Stereo(const uint8_t* inBuf, size_t inLen, int16_t* outInterleavedLR, int maxStereoSamples);

private:
    AlacConfig _cfg{};
    int32_t*   _chBuf[2]  = {nullptr, nullptr};
    int32_t*   _predBuf   = nullptr;
    bool       _ownedBufs = false;
};
