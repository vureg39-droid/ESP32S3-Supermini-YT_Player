#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>

enum class AudioEqMode : uint8_t {
    WARM_BASS   = 0, // "Ấm / Bass+" (default)
    DEEP_BASS   = 1, // "Bass mạnh"
    SOFT_SMOOTH = 2, // "Dịu tai"
    FLAT        = 3  // "Nguyên bản"
};

// Zero-allocation real-time 4-stage RBJ Biquad EQ + Psychoacoustic Bass Warmth + Soft-Knee Limiter.
// Designed for 22050 Hz mono PCM feeding small ESP32-S3 + MAX98357A speakers.
struct AudioDsp {
    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() {
            z1 = 0.0f;
            z2 = 0.0f;
        }

        void setIdentity() {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f;
            a1 = 0.0f; a2 = 0.0f;
        }

        void setHighPass(float fs, float fc, float q = 0.70710678f) {
            constexpr float kTwoPi = 6.28318530718f;
            float w0 = kTwoPi * fc / fs;
            float cs = cosf(w0);
            float sn = sinf(w0);
            float alpha = sn / (2.0f * q);
            float a0 = 1.0f + alpha;
            float invA0 = 1.0f / a0;
            b0 = ((1.0f + cs) * 0.5f) * invA0;
            b1 = -(1.0f + cs) * invA0;
            b2 = ((1.0f + cs) * 0.5f) * invA0;
            a1 = (-2.0f * cs) * invA0;
            a2 = (1.0f - alpha) * invA0;
        }

        void setPeaking(float fs, float fc, float dbGain, float q) {
            constexpr float kTwoPi = 6.28318530718f;
            float A = powf(10.0f, dbGain / 40.0f);
            float w0 = kTwoPi * fc / fs;
            float cs = cosf(w0);
            float sn = sinf(w0);
            float alpha = sn / (2.0f * q);
            float a0 = 1.0f + alpha / A;
            float invA0 = 1.0f / a0;
            b0 = (1.0f + alpha * A) * invA0;
            b1 = (-2.0f * cs) * invA0;
            b2 = (1.0f - alpha * A) * invA0;
            a1 = (-2.0f * cs) * invA0;
            a2 = (1.0f - alpha / A) * invA0;
        }

        void setHighShelf(float fs, float fc, float dbGain, float slope = 0.70710678f) {
            constexpr float kTwoPi = 6.28318530718f;
            float A = powf(10.0f, dbGain / 40.0f);
            float w0 = kTwoPi * fc / fs;
            float cs = cosf(w0);
            float sn = sinf(w0);
            float beta = (A + 1.0f / A) * (1.0f / slope - 1.0f) + 2.0f;
            if (beta < 0.0f) beta = 0.0f;
            float alpha = sn * 0.5f * sqrtf(beta);
            float sqA2 = 2.0f * sqrtf(A) * alpha;
            float a0 = (A + 1.0f) - (A - 1.0f) * cs + sqA2;
            float invA0 = 1.0f / a0;
            b0 = (A * ((A + 1.0f) + (A - 1.0f) * cs + sqA2)) * invA0;
            b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cs)) * invA0;
            b2 = (A * ((A + 1.0f) + (A - 1.0f) * cs - sqA2)) * invA0;
            a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cs)) * invA0;
            a2 = ((A + 1.0f) - (A - 1.0f) * cs - sqA2) * invA0;
        }

        inline float step(float x) {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (fabsf(z1) < 1e-18f) z1 = 0.0f;
            if (fabsf(z2) < 1e-18f) z2 = 0.0f;
            return y;
        }
    };

    static const char* eqModeLabel(uint8_t mode) {
        switch (mode & 3U) {
            case 0: return "Ấm / Bass+";
            case 1: return "Bass mạnh";
            case 2: return "Dịu tai";
            default: return "Nguyên bản";
        }
    }

    static inline float softLimit(float x) {
        constexpr float kThresh = 0.78f;
        constexpr float kHead   = 0.19f; // 0.78 + 0.19 = 0.97 max
        float ax = fabsf(x);
        if (ax <= kThresh) return x;
        float excess = (ax - kThresh) / kHead;
        float shaped = kThresh + kHead * tanhf(excess);
        return (x >= 0.0f) ? shaped : -shaped;
    }

    void configure(uint8_t mode, float sampleRate = 22050.0f) {
        if (sampleRate < 8000.0f) sampleRate = 22050.0f;
        _mode = (mode < 4U) ? mode : 0U;

        // 1-pole LPF (~160 Hz) & DC tracker (~8 Hz) coefficients for harmonic bass warmth
        _harmLpAlpha = 1.0f - expf(-6.28318530718f * 160.0f / sampleRate);
        _harmDcAlpha = 1.0f - expf(-6.28318530718f * 8.0f / sampleRate);

        switch (_mode) {
            case 0: // Ấm / Bass+ (default)
                _preGain = 0.841f; // -1.5 dB headroom
                _hpf.setHighPass(sampleRate, 72.0f, 0.7071f);
                _bass.setPeaking(sampleRate, 145.0f, 5.5f, 0.85f);
                _deHarsh.setPeaking(sampleRate, 3300.0f, -3.5f, 1.10f);
                _hiShelf.setHighShelf(sampleRate, 5400.0f, -4.5f, 0.7071f);
                _harmMix = 0.14f;
                break;

            case 1: // Bass mạnh
                _preGain = 0.794f; // -2.0 dB headroom
                _hpf.setHighPass(sampleRate, 75.0f, 0.7071f);
                _bass.setPeaking(sampleRate, 140.0f, 7.0f, 0.80f);
                _deHarsh.setPeaking(sampleRate, 3400.0f, -3.0f, 1.10f);
                _hiShelf.setHighShelf(sampleRate, 5800.0f, -3.5f, 0.7071f);
                _harmMix = 0.20f;
                break;

            case 2: // Dịu tai
                _preGain = 0.891f; // -1.0 dB headroom
                _hpf.setHighPass(sampleRate, 70.0f, 0.7071f);
                _bass.setPeaking(sampleRate, 160.0f, 3.5f, 0.80f);
                _deHarsh.setPeaking(sampleRate, 3000.0f, -4.5f, 1.00f);
                _hiShelf.setHighShelf(sampleRate, 4800.0f, -5.5f, 0.7071f);
                _harmMix = 0.10f;
                break;

            default: // Nguyên bản (DC-block + Soft Limiter only)
                _preGain = 1.0f;
                _hpf.setHighPass(sampleRate, 30.0f, 0.7071f);
                _bass.setIdentity();
                _deHarsh.setIdentity();
                _hiShelf.setIdentity();
                _harmMix = 0.0f;
                break;
        }
    }

    void reset() {
        _hpf.reset();
        _bass.reset();
        _deHarsh.reset();
        _hiShelf.reset();
        _harmLp = 0.0f;
        _harmDc = 0.0f;
    }

    inline int16_t processSample(int16_t in) {
        float x = (float)in * (1.0f / 32768.0f) * _preGain;
        float y = _hpf.step(x);

        if (_mode != 3U) {
            // Psychoacoustic 2nd-harmonic bass warmth (<160 Hz) for tiny speakers
            _harmLp += _harmLpAlpha * (y - _harmLp);
            float h2 = _harmLp * _harmLp;
            _harmDc += _harmDcAlpha * (h2 - _harmDc);
            if (fabsf(_harmLp) < 1e-18f) _harmLp = 0.0f;
            if (fabsf(_harmDc) < 1e-18f) _harmDc = 0.0f;
            float harm = (h2 - _harmDc) * _harmMix;

            y = _bass.step(y);
            y = _deHarsh.step(y);
            y = _hiShelf.step(y);
            y += harm;
        }

        y = softLimit(y);
        int32_t out = (int32_t)lrintf(y * 32767.0f);
        if (out > 32767) out = 32767;
        else if (out < -32768) out = -32768;
        return (int16_t)out;
    }

    void processBlock(int16_t* samples, size_t count) {
        if (!samples || count == 0) return;
        for (size_t i = 0; i < count; ++i) {
            samples[i] = processSample(samples[i]);
        }
    }

private:
    uint8_t _mode        = 0;
    float   _preGain     = 0.841f;
    float   _harmMix     = 0.14f;
    float   _harmLpAlpha = 0.0446f;
    float   _harmDcAlpha = 0.00228f;
    float   _harmLp      = 0.0f;
    float   _harmDc      = 0.0f;
    Biquad  _hpf;
    Biquad  _bass;
    Biquad  _deHarsh;
    Biquad  _hiShelf;
};
