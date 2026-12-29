#include "alac_decoder.h"
#include <stdlib.h>
#include <string.h>

#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif

namespace {

struct BitReader {
    const uint8_t* data;
    size_t         len;
    size_t         bitPos;

    explicit BitReader(const uint8_t* d, size_t l) : data(d), len(l), bitPos(0) {}

    size_t bitsRemaining() const {
        size_t total = len * 8;
        return (bitPos < total) ? (total - bitPos) : 0;
    }

    uint32_t readBits(int n) {
        if (n <= 0) return 0;
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            size_t byteIdx = bitPos >> 3;
            if (byteIdx >= len) {
                v <<= (n - i);
                bitPos += (size_t)(n - i);
                break;
            }
            uint8_t bit = (data[byteIdx] >> (7 - (bitPos & 7))) & 1U;
            v = (v << 1) | bit;
            bitPos++;
        }
        return v;
    }

    uint32_t peekBits(int n) const {
        BitReader tmp = *this;
        return tmp.readBits(n);
    }

    void advance(int n) {
        bitPos += (size_t)n;
    }

    int getUnary0_9() {
        int c = 0;
        while (c < 9 && bitsRemaining() > 0 && readBits(1) == 1) {
            c++;
        }
        return c;
    }
};

static inline int avLog2(uint32_t x) {
    if (x == 0) return 0;
#if defined(__GNUC__) || defined(__clang__)
    return 31 - __builtin_clz(x);
#else
    int r = 0;
    while (x >>= 1) ++r;
    return r;
#endif
}

static inline int32_t signExtend(int32_t val, int bits) {
    int shift = 32 - bits;
    return (int32_t)((uint32_t)val << shift) >> shift;
}

static inline int signOnly(int32_t v) {
    return (v > 0) ? 1 : ((v < 0) ? -1 : 0);
}

static uint32_t decodeScalar(BitReader& br, int k, int bps) {
    uint32_t x = (uint32_t)br.getUnary0_9();
    if (x > 8U) {
        x = br.readBits(bps);
    } else if (k != 1) {
        int extrabits = (k > 0) ? (int)br.peekBits(k) : 0;
        if (k > 0) {
            x = (x << k) - x;
            if (extrabits > 1) {
                x += (uint32_t)(extrabits - 1);
                br.advance(k);
            } else {
                if (k > 1) br.advance(k - 1);
            }
        }
    }
    return x;
}

static void riceDecompress(BitReader& br, int32_t* outBuf, int numSamples, int bps,
                           int riceHistMult, int riceInitHist, int riceLimit) {
    unsigned int history = (unsigned int)riceInitHist;
    unsigned int signMod = 0;

    for (int i = 0; i < numSamples; ++i) {
        if (br.bitsRemaining() == 0) {
            for (int j = i; j < numSamples; ++j) outBuf[j] = 0;
            return;
        }
        int k = avLog2((history >> 9) + 3U);
        if (k > riceLimit) k = riceLimit;
        if (k < 0) k = 0;

        uint32_t x = decodeScalar(br, k, bps);
        x += signMod;
        signMod = 0;
        outBuf[i] = (int32_t)((x >> 1) ^ (0U - (x & 1U)));

        if (x > 0xFFFFU) {
            history = 0xFFFFU;
        } else {
            history += x * (unsigned int)riceHistMult -
                       ((history * (unsigned int)riceHistMult) >> 9);
        }

        if ((history < 128U) && (i + 1 < numSamples)) {
            k = 7 - avLog2(history) + (int)((history + 16U) >> 6);
            if (k > riceLimit) k = riceLimit;
            if (k < 1) k = 1;
            uint32_t blockSize = decodeScalar(br, k, 16);
            if (blockSize > 0U) {
                if (blockSize >= (uint32_t)(numSamples - i)) {
                    blockSize = (uint32_t)(numSamples - i - 1);
                }
                memset(&outBuf[i + 1], 0, (size_t)blockSize * sizeof(int32_t));
                i += (int)blockSize;
            }
            if (blockSize <= 0xFFFFU) {
                signMod = 1U;
            }
            history = 0U;
        }
    }
}

static void lpcPrediction(const int32_t* errBuf, int32_t* outBuf, int numSamples, int bps,
                          int16_t* lpcCoefs, int lpcOrder, int lpcQuant) {
    if (numSamples <= 0) return;

    if (lpcOrder <= 0) {
        memcpy(outBuf, errBuf, (size_t)numSamples * sizeof(int32_t));
        return;
    }

    outBuf[0] = errBuf[0];

    if (lpcOrder == 31) {
        for (int i = 1; i < numSamples; ++i) {
            outBuf[i] = signExtend(outBuf[i - 1] + errBuf[i], bps);
        }
        return;
    }

    int warmUp = (lpcOrder < numSamples) ? lpcOrder : (numSamples - 1);
    for (int i = 1; i <= warmUp; ++i) {
        outBuf[i] = signExtend(outBuf[i - 1] + errBuf[i], bps);
    }

    for (int i = lpcOrder + 1; i < numSamples; ++i) {
        int32_t d = errBuf[i];
        int32_t val;
        int32_t errorVal = d;
        int32_t baseSample = outBuf[i - lpcOrder - 1];
        int32_t sum = 1 << (lpcQuant - 1);

        for (int j = 0; j < lpcOrder; ++j) {
            int32_t diff = outBuf[i - 1 - j] - baseSample;
            sum += diff * (int32_t)lpcCoefs[j];
        }

        sum >>= lpcQuant;
        sum += baseSample + d;
        val = signExtend(sum, bps);
        outBuf[i] = val;

        if (errorVal > 0) {
            for (int j = 0; j < lpcOrder && errorVal > 0; ++j) {
                int32_t val = baseSample - outBuf[i - lpcOrder + j];
                int32_t sgn = signOnly(val);
                lpcCoefs[lpcOrder - 1 - j] = (int16_t)(lpcCoefs[lpcOrder - 1 - j] - sgn);
                val *= sgn;
                errorVal -= (val >> lpcQuant) * (j + 1);
            }
        } else if (errorVal < 0) {
            for (int j = 0; j < lpcOrder && errorVal < 0; ++j) {
                int32_t val = baseSample - outBuf[i - lpcOrder + j];
                int32_t sgn = -signOnly(val);
                lpcCoefs[lpcOrder - 1 - j] = (int16_t)(lpcCoefs[lpcOrder - 1 - j] - sgn);
                val *= sgn;
                errorVal -= (val >> lpcQuant) * (j + 1);
            }
        }
    }
}

} // namespace

AlacDecoder::~AlacDecoder() {
    if (_ownedBufs) {
        for (int c = 0; c < 2; ++c) {
            if (_chBuf[c]) free(_chBuf[c]);
            _chBuf[c] = nullptr;
        }
        if (_predBuf) free(_predBuf);
        _predBuf = nullptr;
        _ownedBufs = false;
    }
}

bool AlacDecoder::begin() {
    if (_ownedBufs) return true;
    size_t sz = (size_t)MAX_SAMPLES * sizeof(int32_t);
#ifdef ARDUINO
    _chBuf[0] = (int32_t*)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _chBuf[1] = (int32_t*)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    _predBuf  = (int32_t*)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
    if (!_chBuf[0]) _chBuf[0] = (int32_t*)malloc(sz);
    if (!_chBuf[1]) _chBuf[1] = (int32_t*)malloc(sz);
    if (!_predBuf)  _predBuf  = (int32_t*)malloc(sz);
    _ownedBufs = (_chBuf[0] != nullptr && _chBuf[1] != nullptr && _predBuf != nullptr);
    return _ownedBufs;
}

void AlacDecoder::setConfig(const AlacConfig& cfg) {
    _cfg = cfg;
    if (_cfg.frameLength == 0 || _cfg.frameLength > MAX_SAMPLES) _cfg.frameLength = 352;
    if (_cfg.sampleSize != 16) _cfg.sampleSize = 16;
    if (_cfg.riceKModifier == 0 || _cfg.riceKModifier > 31) _cfg.riceKModifier = 14;
    if (_cfg.numChannels == 0 || _cfg.numChannels > 2) _cfg.numChannels = 2;
}

bool AlacDecoder::configureFromFmtp(const char* fmtpStr) {
    if (!fmtpStr) return false;
    // Expected: "96 352 0 16 40 10 14 2 255 0 0 44100" (or without leading "96")
    uint32_t vals[12] = {0};
    int count = 0;
    const char* p = fmtpStr;
    while (*p && count < 12) {
        while (*p && (*p == ' ' || *p == '\t' || *p == ':' || *p == ';')) ++p;
        if (!*p) break;
        if (*p >= '0' && *p <= '9') {
            char* endp = nullptr;
            vals[count++] = (uint32_t)strtoul(p, &endp, 10);
            p = endp;
        } else {
            while (*p && *p != ' ' && *p != '\t') ++p;
        }
    }
    if (count < 8) return false;
    int off = (count >= 12) ? 1 : 0; // skip payload type 96 when present
    AlacConfig cfg = _cfg;
    cfg.frameLength        = vals[off + 0];
    // vals[off + 1] = compatibleVersion (0)
    cfg.sampleSize         = (uint8_t)vals[off + 2];
    cfg.riceHistoryMult    = (uint8_t)vals[off + 3];
    cfg.riceInitialHistory = (uint8_t)vals[off + 4];
    cfg.riceKModifier      = (uint8_t)vals[off + 5];
    cfg.numChannels        = (uint8_t)vals[off + 6];
    if (off + 10 < count) cfg.sampleRate = vals[off + 10];
    setConfig(cfg);
    return true;
}

int AlacDecoder::decodeFrame(const uint8_t* inBuf, size_t inLen, int16_t* outInterleavedLR, int maxStereoSamples) {
    if (!inBuf || inLen < 4 || !outInterleavedLR || maxStereoSamples <= 0) return -1;
    if (!_ownedBufs && !begin()) return -1;

    BitReader br(inBuf, inLen);
    uint32_t tag = br.readBits(3);
    if (tag > 1U) {
        // Only mono (0) and stereo (1) elements are supported in RAOP
        return 0;
    }
    int channels = (int)tag + 1;
    br.readBits(4);  // element instance tag
    br.readBits(12); // unused
    uint32_t hasSize = br.readBits(1);
    uint32_t extraBytes = br.readBits(2);
    uint32_t isNotCompressed = br.readBits(1);

    int numSamples = hasSize ? (int)br.readBits(32) : (int)_cfg.frameLength;
    if (numSamples <= 0 || numSamples > MAX_SAMPLES || numSamples > maxStereoSamples) {
        return -1;
    }

    int bps = (int)_cfg.sampleSize - (int)extraBytes * 8;
    if (bps <= 0 || bps > 16) bps = 16;

    if (isNotCompressed) {
        for (int i = 0; i < numSamples; ++i) {
            int16_t s0 = (int16_t)signExtend((int32_t)br.readBits(bps), bps);
            int16_t s1 = (channels == 2) ? (int16_t)signExtend((int32_t)br.readBits(bps), bps) : s0;
            outInterleavedLR[2 * i]     = s0;
            outInterleavedLR[2 * i + 1] = s1;
        }
        return numSamples;
    }

    uint8_t mixBits = (uint8_t)br.readBits(8);
    int8_t  mixRes  = (int8_t)br.readBits(8);

    uint8_t predictionType[2]{};
    uint8_t predictionQuant[2]{};
    uint8_t riceMod[2]{};
    uint8_t lpcOrder[2]{};
    int16_t lpcCoefs[2][32]{};

    for (int ch = 0; ch < channels; ++ch) {
        predictionType[ch]  = (uint8_t)br.readBits(4);
        predictionQuant[ch] = (uint8_t)br.readBits(4);
        riceMod[ch]         = (uint8_t)br.readBits(3);
        lpcOrder[ch]        = (uint8_t)br.readBits(5);
        for (int j = 0; j < lpcOrder[ch]; ++j) {
            lpcCoefs[ch][j] = (int16_t)signExtend((int32_t)br.readBits(16), 16);
        }
    }

    if (extraBytes > 0) {
        // Extra LSB bytes aren't used for 16-bit RAOP, skip if ever present
        br.advance((int)(extraBytes * 8U * (uint32_t)numSamples * (uint32_t)channels));
    }

    int chanBits = (channels == 2) ? (bps + 1) : bps;
    for (int ch = 0; ch < channels; ++ch) {
        int histMult = ((int)riceMod[ch] * (int)_cfg.riceHistoryMult) / 4;
        riceDecompress(br, _predBuf, numSamples, chanBits, histMult, _cfg.riceInitialHistory, _cfg.riceKModifier);

        if (predictionType[ch] == 15) {
            // Note: Apple uses mode 15 as special 2-stage diff; FFmpeg runs 1st-order diff into errBuf then LPC
            lpcPrediction(_predBuf, _chBuf[ch], numSamples, chanBits, lpcCoefs[ch], 31, predictionQuant[ch]);
            if (lpcOrder[ch] > 0 && lpcOrder[ch] < 31) {
                memcpy(_predBuf, _chBuf[ch], (size_t)numSamples * sizeof(int32_t));
                lpcPrediction(_predBuf, _chBuf[ch], numSamples, chanBits, lpcCoefs[ch], lpcOrder[ch], predictionQuant[ch]);
            }
        } else {
            lpcPrediction(_predBuf, _chBuf[ch], numSamples, chanBits, lpcCoefs[ch], lpcOrder[ch], predictionQuant[ch]);
        }
    }

    if (channels == 1) {
        for (int i = 0; i < numSamples; ++i) {
            int16_t s = (int16_t)_chBuf[0][i];
            outInterleavedLR[2 * i]     = s;
            outInterleavedLR[2 * i + 1] = s;
        }
    } else if (mixRes != 0) {
        int32_t shift = (int32_t)mixBits;
        int32_t weight = (int32_t)mixRes;
        for (int i = 0; i < numSamples; ++i) {
            int32_t ch0 = _chBuf[0][i];
            int32_t ch1 = _chBuf[1][i];
            int32_t right = ch0 - ((ch1 * weight) >> shift);
            int32_t left  = right + ch1;
            outInterleavedLR[2 * i]     = (int16_t)left;
            outInterleavedLR[2 * i + 1] = (int16_t)right;
        }
    } else {
        for (int i = 0; i < numSamples; ++i) {
            outInterleavedLR[2 * i]     = (int16_t)_chBuf[0][i];
            outInterleavedLR[2 * i + 1] = (int16_t)_chBuf[1][i];
        }
    }

    return numSamples;
}

int AlacDecoder::decodeL16Stereo(const uint8_t* inBuf, size_t inLen, int16_t* outInterleavedLR, int maxStereoSamples) {
    if (!inBuf || inLen < 4 || !outInterleavedLR || maxStereoSamples <= 0) return -1;
    int pairs = (int)(inLen / 4U);
    if (pairs > maxStereoSamples) pairs = maxStereoSamples;
    for (int i = 0; i < pairs; ++i) {
        const uint8_t* p = inBuf + (size_t)i * 4U;
        outInterleavedLR[2 * i]     = (int16_t)((uint16_t)(p[0] << 8) | p[1]);
        outInterleavedLR[2 * i + 1] = (int16_t)((uint16_t)(p[2] << 8) | p[3]);
    }
    return pairs;
}
