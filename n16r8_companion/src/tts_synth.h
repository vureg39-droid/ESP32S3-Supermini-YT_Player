#pragma once
#include <Arduino.h>
#include <WebServer.h>

void initTtsSynth();
void setTtsPrefetchPaused(bool paused);
void clearTtsPrefetchQueue();
void prefetchTtsAsync(const String& lang, const String& text);
void requestTtsPriority(const String& lang, const String& text);
bool getTtsPcmFromRam(const String& lang, const String& text, uint8_t*& outBuf, size_t& outBytes);
bool streamGoogleTts(WebServer& srv, const String& lang, const String& text);
