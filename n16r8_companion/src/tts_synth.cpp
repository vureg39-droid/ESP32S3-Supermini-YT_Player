#include "tts_synth.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <MP3DecoderHelix.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>

namespace {

struct TtsDecodeCtx {
    int16_t* dst = nullptr;
    size_t   capSamples = 0;
    size_t   countSamples = 0;
    int      sampleRate = 0;
};

struct TtsRamSlot {
    String   key;
    int16_t* pcm = nullptr;
    size_t   bytes = 0;
    uint32_t seq = 0;
    bool     valid = false;
};

struct TtsPrefetchJob {
    char lang[12];
    char text[164];
};

constexpr int TTS_RAM_SLOTS = 8;

SemaphoreHandle_t s_ttsDecodeMtx = nullptr;
SemaphoreHandle_t s_ttsRamMtx    = nullptr;
SemaphoreHandle_t s_prioMtx      = nullptr;
SemaphoreHandle_t s_ttsWakeSem   = nullptr;
QueueHandle_t     s_prefetchQ    = nullptr;
TtsDecodeCtx*     s_decCtx       = nullptr;
TtsRamSlot        s_slots[TTS_RAM_SLOTS]{};
uint32_t          s_slotSeq      = 0;
TtsPrefetchJob    s_prioJob{};
volatile bool     s_prioPending  = false;
volatile bool     s_prefetchPaused = false;

void onMp3PcmData(MP3FrameInfo& info, short* pcm_buffer, size_t len, void*) {
    if (!s_decCtx || !pcm_buffer || len == 0) return;
    if (info.samprate > 0) s_decCtx->sampleRate = info.samprate;
    int chans = (info.nChans == 2) ? 2 : 1;
    size_t frames = len / (size_t)chans;
    for (size_t i = 0; i < frames && s_decCtx->countSamples < s_decCtx->capSamples; ++i) {
        int32_t sample = (chans == 2)
            ? (((int32_t)pcm_buffer[i * 2] + (int32_t)pcm_buffer[i * 2 + 1]) >> 1)
            : (int32_t)pcm_buffer[i];
        s_decCtx->dst[s_decCtx->countSamples++] = (int16_t)sample;
    }
}

String urlEncodeTts(const String& s) {
    static const char* hex = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3);
    for (size_t i = 0; i < s.length(); ++i) {
        uint8_t c = (uint8_t)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[(c >> 4) & 0x0F];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

String makeSlotKey(const String& lang, const String& cleanText) {
    return lang + "|" + cleanText;
}

bool hasSlot(const String& key) {
    if (!s_ttsRamMtx) return false;
    bool hit = false;
    xSemaphoreTake(s_ttsRamMtx, portMAX_DELAY);
    for (int i = 0; i < TTS_RAM_SLOTS; ++i) {
        if (s_slots[i].valid && s_slots[i].key == key && s_slots[i].pcm && s_slots[i].bytes > 0) {
            hit = true;
            break;
        }
    }
    xSemaphoreGive(s_ttsRamMtx);
    return hit;
}

bool copySlotPcm(const String& key, uint8_t*& outBuf, size_t& outBytes) {
    if (!s_ttsRamMtx) return false;
    bool hit = false;
    outBuf = nullptr;
    outBytes = 0;
    xSemaphoreTake(s_ttsRamMtx, portMAX_DELAY);
    for (int i = 0; i < TTS_RAM_SLOTS; ++i) {
        if (s_slots[i].valid && s_slots[i].key == key && s_slots[i].pcm && s_slots[i].bytes > 0) {
            size_t b = s_slots[i].bytes;
            uint8_t* cp = (uint8_t*)ps_malloc(b);
            if (!cp) cp = (uint8_t*)malloc(b);
            if (cp) {
                memcpy(cp, s_slots[i].pcm, b);
                s_slots[i].seq = ++s_slotSeq;
                outBuf = cp;
                outBytes = b;
                hit = true;
            }
            break;
        }
    }
    xSemaphoreGive(s_ttsRamMtx);
    return hit;
}

void storeSlotPcm(const String& key, int16_t* pcmOwned, size_t bytes) {
    if (!s_ttsRamMtx || !pcmOwned || bytes == 0) {
        if (pcmOwned) free(pcmOwned);
        return;
    }
    xSemaphoreTake(s_ttsRamMtx, portMAX_DELAY);
    int victim = -1;
    uint32_t oldestSeq = 0xFFFFFFFFUL;
    for (int i = 0; i < TTS_RAM_SLOTS; ++i) {
        if (s_slots[i].valid && s_slots[i].key == key) {
            victim = i;
            break;
        }
        if (!s_slots[i].valid) {
            victim = i;
            break;
        }
        if (s_slots[i].seq < oldestSeq) {
            oldestSeq = s_slots[i].seq;
            victim = i;
        }
    }
    if (victim >= 0) {
        if (s_slots[victim].pcm) free(s_slots[victim].pcm);
        s_slots[victim].key   = key;
        s_slots[victim].pcm   = pcmOwned;
        s_slots[victim].bytes = bytes;
        s_slots[victim].seq   = ++s_slotSeq;
        s_slots[victim].valid = true;
    } else {
        free(pcmOwned);
    }
    xSemaphoreGive(s_ttsRamMtx);
}

// Fast HTTP/1.0 download (no 4.5s keep-alive stall!) + mutex-guarded Helix decode ONLY
bool fetchAndDecodeToPsram(const String& lang, const String& cleanText, int16_t*& outPcm, size_t& outBytes) {
    outPcm = nullptr;
    outBytes = 0;
    if (WiFi.status() != WL_CONNECTED || cleanText.length() == 0) return false;

    String tl = lang.length() ? lang : String("zh-CN");
    String url = "https://translate.google.com/translate_tts?ie=UTF-8&tl=" +
                 urlEncodeTts(tl) + "&client=tw-ob&q=" + urlEncodeTts(cleanText);

    constexpr size_t MP3_CAP = 131072;
    uint8_t* mp3Buf = (uint8_t*)ps_malloc(MP3_CAP);
    if (!mp3Buf) mp3Buf = (uint8_t*)malloc(MP3_CAP);
    if (!mp3Buf) return false;

    size_t mp3Len = 0;
    {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;
        http.useHTTP10(true);
        http.setTimeout(5000);
        if (http.begin(client, url)) {
            http.addHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36");
            http.addHeader("Referer", "https://translate.google.com/");
            http.addHeader("Connection", "close");
            int code = http.GET();
            if (code == 200) {
                WiFiClient* st = http.getStreamPtr();
                int rem = http.getSize();
                uint32_t tStart = millis();
                uint32_t lastByteMs = tStart;
                while (mp3Len < MP3_CAP) {
                    size_t avail = st->available();
                    if (avail > 0) {
                        size_t take = min(avail, MP3_CAP - mp3Len);
                        int n = st->readBytes(mp3Buf + mp3Len, take);
                        if (n > 0) {
                            mp3Len += (size_t)n;
                            if (rem > 0) rem -= n;
                            lastByteMs = millis();
                            if (rem == 0) break;
                        }
                    } else {
                        uint32_t now = millis();
                        if (rem == 0 || !st->connected()) break;
                        if (mp3Len > 0 && (now - lastByteMs > 150UL)) break;
                        if (now - tStart > 5000UL) break;
                        delay(2);
                    }
                }
            } else {
                Serial.printf("[TTS] Google HTTP %d for '%s'\n", code, cleanText.c_str());
            }
            http.end();
        }
    }

    if (mp3Len < 64) {
        free(mp3Buf);
        return false;
    }

    constexpr size_t PCM_CAP_SAMPLES = 262144;
    int16_t* srcPcm = (int16_t*)ps_malloc(PCM_CAP_SAMPLES * sizeof(int16_t));
    if (!srcPcm) srcPcm = (int16_t*)malloc(PCM_CAP_SAMPLES * sizeof(int16_t));
    if (!srcPcm) {
        free(mp3Buf);
        return false;
    }

    xSemaphoreTake(s_ttsDecodeMtx, portMAX_DELAY);
    TtsDecodeCtx ctx{};
    ctx.dst = srcPcm;
    ctx.capSamples = PCM_CAP_SAMPLES;
    s_decCtx = &ctx;

    libhelix::MP3DecoderHelix mp3(onMp3PcmData);
    mp3.begin();
    for (size_t off = 0; off < mp3Len; off += 1024) {
        size_t chunk = min((size_t)1024, mp3Len - off);
        mp3.write(mp3Buf + off, chunk);
        yield();
    }
    mp3.flush();
    mp3.end();
    s_decCtx = nullptr;
    xSemaphoreGive(s_ttsDecodeMtx);
    free(mp3Buf);

    if (ctx.countSamples == 0 || ctx.sampleRate <= 0) {
        free(srcPcm);
        return false;
    }

    if (ctx.sampleRate == 22050) {
        outPcm = srcPcm;
        outBytes = ctx.countSamples * sizeof(int16_t);
        return true;
    }

    size_t outSamples = (size_t)(((uint64_t)ctx.countSamples * 22050ULL) / (uint64_t)ctx.sampleRate);
    int16_t* resPcm = (outSamples > 0) ? (int16_t*)ps_malloc(outSamples * sizeof(int16_t)) : nullptr;
    if (!resPcm && outSamples > 0) resPcm = (int16_t*)malloc(outSamples * sizeof(int16_t));
    if (resPcm) {
        for (size_t i = 0; i < outSamples; ++i) {
            uint64_t posQ16 = (((uint64_t)i * (uint64_t)ctx.sampleRate) << 16) / 22050ULL;
            size_t idx0 = (size_t)(posQ16 >> 16);
            if (idx0 >= ctx.countSamples - 1) {
                resPcm[i] = srcPcm[ctx.countSamples - 1];
            } else {
                int32_t frac = (int32_t)(posQ16 & 0xFFFFU);
                int32_t a = srcPcm[idx0];
                int32_t b = srcPcm[idx0 + 1];
                resPcm[i] = (int16_t)(a + (((b - a) * frac) >> 16));
            }
        }
        outPcm = resPcm;
        outBytes = outSamples * sizeof(int16_t);
    }
    free(srcPcm);
    return (outPcm != nullptr && outBytes > 0);
}

void processTtsJob(const TtsPrefetchJob& job) {
    String lang(job.lang);
    String text(job.text);
    text.trim();
    if (text.length() == 0) return;
    if (text.length() > 160) text = text.substring(0, 160);
    String key = makeSlotKey(lang, text);
    if (hasSlot(key)) return;

    int16_t* pcm = nullptr;
    size_t bytes = 0;
    if (fetchAndDecodeToPsram(lang, text, pcm, bytes)) {
        storeSlotPcm(key, pcm, bytes);
    }
}

bool popPriorityJob(TtsPrefetchJob& out) {
    if (!s_prioMtx) return false;
    bool got = false;
    xSemaphoreTake(s_prioMtx, portMAX_DELAY);
    if (s_prioPending) {
        out = s_prioJob;
        s_prioPending = false;
        got = true;
    }
    xSemaphoreGive(s_prioMtx);
    return got;
}

void ttsPrefetchTask(void*) {
    TtsPrefetchJob job{};
    while (true) {
        if (popPriorityJob(job)) {
            processTtsJob(job);
            continue;
        }
        if (!s_prefetchPaused && xQueueReceive(s_prefetchQ, &job, 0) == pdTRUE) {
            processTtsJob(job);
            continue;
        }
        if (s_ttsWakeSem) {
            xSemaphoreTake(s_ttsWakeSem, pdMS_TO_TICKS(50));
        } else {
            delay(10);
        }
    }
}

void sendPcmToHttpClient(WebServer& srv, const uint8_t* data, size_t totalBytes) {
    srv.setContentLength(totalBytes);
    srv.send(200, "application/octet-stream", "");
    WiFiClient cli = srv.client();
    cli.setNoDelay(true);
    cli.setTimeout(2);
    size_t off = 0;
    uint32_t lastWriteMs = millis();
    while (off < totalBytes && cli.connected()) {
        size_t chunk = min((size_t)2048, totalBytes - off);
        size_t w = cli.write(data + off, chunk);
        if (w > 0) {
            off += w;
            lastWriteMs = millis();
        } else {
            if (millis() - lastWriteMs > 3000UL) break;
            delay(1);
        }
        yield();
    }
}

void enqueueJob(const String& lang, const String& text, bool toFront) {
    if (!s_prefetchQ || text.length() == 0 || WiFi.status() != WL_CONNECTED) return;
    String tl = lang.length() ? lang : String("zh-CN");
    String clean = text;
    clean.trim();
    if (clean.length() == 0) return;
    if (clean.length() > 160) clean = clean.substring(0, 160);
    if (hasSlot(makeSlotKey(tl, clean))) return;

    TtsPrefetchJob job{};
    strlcpy(job.lang, tl.c_str(), sizeof(job.lang));
    strlcpy(job.text, clean.c_str(), sizeof(job.text));
    if (toFront && s_prioMtx) {
        xSemaphoreTake(s_prioMtx, portMAX_DELAY);
        s_prioJob = job;
        s_prioPending = true;
        xSemaphoreGive(s_prioMtx);
        if (s_ttsWakeSem) xSemaphoreGive(s_ttsWakeSem);
    } else {
        if (xQueueSend(s_prefetchQ, &job, 0) != pdTRUE) {
            TtsPrefetchJob drop{};
            xQueueReceive(s_prefetchQ, &drop, 0);
            xQueueSend(s_prefetchQ, &job, 0);
        }
        if (s_ttsWakeSem) xSemaphoreGive(s_ttsWakeSem);
    }
}

} // namespace

void initTtsSynth() {
    if (!s_ttsDecodeMtx) s_ttsDecodeMtx = xSemaphoreCreateMutex();
    if (!s_ttsRamMtx)    s_ttsRamMtx    = xSemaphoreCreateMutex();
    if (!s_prioMtx)      s_prioMtx      = xSemaphoreCreateMutex();
    if (!s_ttsWakeSem)   s_ttsWakeSem   = xSemaphoreCreateBinary();
    if (!s_prefetchQ) {
        s_prefetchQ = xQueueCreate(6, sizeof(TtsPrefetchJob));
        xTaskCreatePinnedToCore(ttsPrefetchTask, "TtsPrefetch", 10240, nullptr, 1, nullptr, 0);
    }
}

void setTtsPrefetchPaused(bool paused) {
    bool wasPaused = s_prefetchPaused;
    s_prefetchPaused = paused;
    if (wasPaused && !paused && s_ttsWakeSem) {
        xSemaphoreGive(s_ttsWakeSem);
    }
}

void clearTtsPrefetchQueue() {
    if (s_prefetchQ) {
        xQueueReset(s_prefetchQ);
    }
}

void prefetchTtsAsync(const String& lang, const String& text) {
    enqueueJob(lang, text, false);
}

void requestTtsPriority(const String& lang, const String& text) {
    enqueueJob(lang, text, true);
}

bool getTtsPcmFromRam(const String& lang, const String& text, uint8_t*& outBuf, size_t& outBytes) {
    outBuf = nullptr;
    outBytes = 0;
    if (!s_ttsRamMtx || text.length() == 0) return false;
    String tl = lang.length() ? lang : String("zh-CN");
    String clean = text;
    clean.trim();
    if (clean.length() == 0) return false;
    if (clean.length() > 160) clean = clean.substring(0, 160);
    return copySlotPcm(makeSlotKey(tl, clean), outBuf, outBytes);
}

bool streamGoogleTts(WebServer& srv, const String& lang, const String& text) {
    if (!s_ttsDecodeMtx) initTtsSynth();
    String tl = lang.length() ? lang : String("zh-CN");
    String clean = text;
    clean.trim();
    if (clean.length() == 0) {
        srv.send(400, "text/plain", "Empty text");
        return false;
    }
    if (clean.length() > 160) clean = clean.substring(0, 160);
    String key = makeSlotKey(tl, clean);

    uint8_t* pcmCopy = nullptr;
    size_t pcmBytes = 0;
    if (copySlotPcm(key, pcmCopy, pcmBytes) && pcmCopy) {
        sendPcmToHttpClient(srv, pcmCopy, pcmBytes);
        free(pcmCopy);
        return true;
    }

    int16_t* pcm = nullptr;
    size_t bytes = 0;
    if (fetchAndDecodeToPsram(tl, clean, pcm, bytes) && pcm && bytes > 0) {
        pcmCopy = (uint8_t*)ps_malloc(bytes);
        if (!pcmCopy) pcmCopy = (uint8_t*)malloc(bytes);
        if (pcmCopy) memcpy(pcmCopy, pcm, bytes);
        storeSlotPcm(key, pcm, bytes);

        if (pcmCopy) {
            sendPcmToHttpClient(srv, pcmCopy, bytes);
            free(pcmCopy);
            return true;
        }
    }

    srv.send(502, "text/plain", "TTS fetch failed");
    return false;
}
