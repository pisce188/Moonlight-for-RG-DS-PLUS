#include "audio.h"

#include <SDL.h>
#include <opus.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace audio {

static SDL_AudioDeviceID g_dev = 0;
static OpusDecoder* g_dec = nullptr;
static std::atomic<int> g_vol{80};
static std::atomic<bool> g_on{false};
static short g_pcm[5760 * 2];  // 120ms @48k stereo

int volume() { return g_vol.load(); }

void setVolume(int v) {
  if (v < 0) v = 0;
  if (v > 100) v = 100;
  g_vol = v;
}

void adjust(int delta) { setVolume(g_vol.load() + delta); }

bool start() {
  if (g_dev) return true;
  int err = OPUS_OK;
  g_dec = opus_decoder_create(48000, 2, &err);
  if (!g_dec || err != OPUS_OK) {
    std::fprintf(stderr, "[audio] opus decoder init failed: %d\n", err);
    return false;
  }
  SDL_AudioSpec want;
  SDL_AudioSpec have;
  std::memset(&want, 0, sizeof want);
  want.freq = 48000;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 1024;
  g_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
  if (!g_dev) {
    std::fprintf(stderr, "[audio] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
    opus_decoder_destroy(g_dec);
    g_dec = nullptr;
    return false;
  }
  SDL_PauseAudioDevice(g_dev, 0);
  g_on = true;
  std::fprintf(stderr, "[audio] started %dHz %dch vol=%d driver=%s\n", have.freq, have.channels,
               g_vol.load(), SDL_GetCurrentAudioDriver());
  return true;
}

void feed(const void* opusData, int len) {
  if (!g_on || !g_dev || !g_dec || len <= 0) return;
  // 队列超过 ~250ms 说明播放端跟不上，丢掉这一包，避免延迟无限累积
  if (SDL_GetQueuedAudioSize(g_dev) > 48000u * 4u / 4u) return;
  int n = opus_decode(g_dec, static_cast<const unsigned char*>(opusData), len, g_pcm, 5760, 0);
  if (n <= 0) return;
  const int v = g_vol.load();
  if (v < 100) {
    const int total = n * 2;
    for (int i = 0; i < total; i++) g_pcm[i] = (short)((int)g_pcm[i] * v / 100);
  }
  SDL_QueueAudio(g_dev, g_pcm, (Uint32)(n * 2 * sizeof(short)));
}

void stop() {
  g_on = false;
  if (g_dev) {
    SDL_CloseAudioDevice(g_dev);
    g_dev = 0;
  }
  if (g_dec) {
    opus_decoder_destroy(g_dec);
    g_dec = nullptr;
  }
}

void shutdown() { stop(); }

}  // namespace audio
