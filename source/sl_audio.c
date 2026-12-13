/* sl_audio.c -- the game's music and sound effects.
 *
 * On the phone, CocosDenshion's SimpleAudioEngine calls Cocos2dxHelper through
 * JNI (playBackgroundMusic, playEffect, ...), and the Java plays the APK's MP3
 * assets with MediaPlayer and SoundPool. Here the same calls are answered by
 * a small mixer on the runtime's audout pump (rt_audout.h):
 *
 *   music    one stream, decoded a frame at a time on the mixer thread
 *   effects  decoded whole on first use (preloadEffect / playEffect), cached
 *
 * The MP3 decoder is minimp3 (CC0, one header): tools/get_deps.sh puts
 * minimp3.h into source/. Without it this file still builds: the calls are
 * answered, and the game is silent (one line in debug.log). MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "jni.h"
#include "rt_audout.h"
#include "sl.h"
#include "util.h"

#if defined(__has_include) && __has_include("minimp3.h")
#define SL_HAVE_MP3 1
#define MINIMP3_ONLY_MP3
#define MINIMP3_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wtype-limits"
#include "minimp3.h"
#pragma GCC diagnostic pop
#else
#define SL_HAVE_MP3 0
#endif

#define HELPER "org/cocos2dx/lib/Cocos2dxHelper"
#define H(fn) JNI_H_DECL(fn)

static float g_music_vol = 1.0f, g_fx_vol = 1.0f;

#if SL_HAVE_MP3
/* ------------------------------------------------------------ effects */
#define SFX_MAX     128
#define VOICE_MAX   24
#define SFX_SECONDS 90 /* an "effect" longer than this is cut */

typedef struct {
  char name[128];
  int16_t *pcm; /* interleaved, ch channels */
  uint32_t frames, rate;
  int ch;
} Sfx;

typedef struct {
  const Sfx *s;
  uint64_t pos, step; /* 32.32 frames */
  int id, loop, paused;
} Voice;

static Sfx g_sfx[SFX_MAX];
static unsigned g_nsfx;
static Voice g_voice[VOICE_MAX];
static int g_next_id = 1;

/* -------------------------------------------------------------- music */
static struct {
  uint8_t *file;
  size_t len, start, off;
  mp3dec_t dec;
  int16_t buf[MINIMP3_MAX_SAMPLES_PER_FRAME];
  int frames, pos, ch, hz;
  uint32_t phase;
  int loop, playing, paused;
  char name[128];
} g_mus;

static Mutex g_lock;
static int g_up, g_failed;
static unsigned g_out_rate = 48000;

static size_t id3_skip(const uint8_t *p, size_t n) {
  if (n > 10 && !memcmp(p, "ID3", 3)) {
    size_t sz = ((size_t)(p[6] & 0x7f) << 21) | ((size_t)(p[7] & 0x7f) << 14) | ((size_t)(p[8] & 0x7f) << 7) |
                (size_t)(p[9] & 0x7f);
    sz += 10;
    if (sz < n)
      return sz;
  }
  return 0;
}

/* One more frame of the music into g_mus.buf. 0 at its end. Mixer thread, locked. */
static int music_decode(void) {
  for (int tries = 0; tries < 64; tries++) {
    if (g_mus.off >= g_mus.len) {
      if (!g_mus.loop || tries > 1)
        return 0;
      g_mus.off = g_mus.start;
      mp3dec_init(&g_mus.dec);
    }
    mp3dec_frame_info_t info;
    size_t left = g_mus.len - g_mus.off;
    int n = mp3dec_decode_frame(&g_mus.dec, g_mus.file + g_mus.off, left > 0x7fffffff ? 0x7fffffff : (int)left,
                                g_mus.buf, &info);
    if (info.frame_bytes <= 0) { /* nothing more in the file */
      g_mus.off = g_mus.len;
      continue;
    }
    g_mus.off += (size_t)info.frame_bytes;
    if (n > 0 && info.channels > 0 && info.hz > 0) {
      g_mus.frames = n, g_mus.pos = 0, g_mus.ch = info.channels, g_mus.hz = info.hz;
      return 1;
    }
  }
  return 0;
}

static inline int clamp16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* The pump's callback: `frames` stereo frames at the device's rate. */
static void mix(int16_t *out, int frames, void *ud) {
  (void)ud;
  static int32_t acc[RT_AUDOUT_FRAMES * 2];
  if (frames > RT_AUDOUT_FRAMES)
    frames = RT_AUDOUT_FRAMES;
  memset(acc, 0, sizeof(int32_t) * 2 * (size_t)frames);
  mutexLock(&g_lock);

  if (g_mus.playing && !g_mus.paused && g_mus.file) {
    const int vol = (int)(g_music_vol * 256.0f);
    for (int i = 0; i < frames; i++) {
      if (g_mus.pos >= g_mus.frames && !music_decode()) {
        g_mus.playing = 0;
        break;
      }
      const int16_t *s = g_mus.buf + g_mus.pos * g_mus.ch;
      const int l = s[0], r = g_mus.ch > 1 ? s[1] : s[0];
      acc[2 * i] += l * vol >> 8;
      acc[2 * i + 1] += r * vol >> 8;
      g_mus.phase += (uint32_t)g_mus.hz;
      while (g_mus.phase >= g_out_rate)
        g_mus.phase -= g_out_rate, g_mus.pos++;
    }
  }

  const int fxvol = (int)(g_fx_vol * 256.0f);
  for (int v = 0; v < VOICE_MAX; v++) {
    Voice *vo = &g_voice[v];
    if (!vo->s || vo->paused)
      continue;
    const Sfx *s = vo->s;
    const uint64_t end = (uint64_t)s->frames << 32;
    for (int i = 0; i < frames; i++) {
      if (vo->pos >= end) {
        if (!vo->loop) {
          vo->s = NULL;
          break;
        }
        vo->pos -= end;
        if (vo->pos >= end)
          vo->pos = 0;
      }
      const uint32_t idx = (uint32_t)(vo->pos >> 32);
      const int16_t *p = s->pcm + (size_t)idx * (size_t)s->ch;
      const int l = p[0], r = s->ch > 1 ? p[1] : p[0];
      acc[2 * i] += l * fxvol >> 8;
      acc[2 * i + 1] += r * fxvol >> 8;
      vo->pos += vo->step;
    }
  }
  mutexUnlock(&g_lock);
  for (int i = 0; i < frames * 2; i++)
    out[i] = (int16_t)clamp16(acc[i]);
}

/* Every short MP3 in the APK decoded once, on a low-priority thread at start-up,
 * so the first playEffect of each sound does not decode it on the game thread
 * (a hitch). Music is streamed, not cached: the long files are left alone. */
#define SFX_PRELOAD_MAX_BYTES (40 * 1024)
static Sfx *sfx_load(const char *name);
static Thread g_pre_thr;
static int g_pre_n, g_pre_on;
static int pre_one(const char *name, size_t size, void *u) {
  (void)u;
  if (size <= SFX_PRELOAD_MAX_BYTES && strncmp(name, "sound-mission", 13) && sfx_load(name))
    g_pre_n++;
  return g_nsfx < SFX_MAX - 16; /* room left for anything the game asks for */
}
static void pre_main(void *u) {
  (void)u;
  const u64 t0 = armGetSystemTick();
  sl_asset_each(".mp3", pre_one, NULL);
  debugPrintf("[audio] preloaded %d effects in %llu ms\n", g_pre_n,
              (unsigned long long)(armTicksToNs(armGetSystemTick() - t0) / 1000000ull));
}
static void preload_start(void) {
  if (R_SUCCEEDED(threadCreate(&g_pre_thr, pre_main, NULL, NULL, 0x10000, 0x3b, -2))) {
    if (R_SUCCEEDED(threadStart(&g_pre_thr)))
      g_pre_on = 1;
    else
      threadClose(&g_pre_thr);
  }
}

static int audio_up(void) {
  if (g_up)
    return 1;
  if (g_failed)
    return 0;
  /* above the game's threads (the main thread runs at 0x2c), default core */
  if (rt_audout_pump_start(mix, NULL, 0x2b, -2) != 0) {
    g_failed = 1;
    debugPrintf("[audio] no audio output: the game is silent\n");
    return 0;
  }
  if (rt_audout_rate())
    g_out_rate = rt_audout_rate();
  g_up = 1;
  preload_start();
  return 1;
}

/* The whole MP3 as PCM. NULL if it is not one. */
static int16_t *decode_all(const uint8_t *file, size_t len, uint32_t *frames, uint32_t *rate, int *ch) {
  mp3dec_t *dec = malloc(sizeof *dec);
  int16_t *pcm = NULL;
  size_t cap = 0, n = 0; /* samples (frames * channels) */
  int c = 0, hz = 0;
  if (!dec)
    return NULL;
  mp3dec_init(dec);
  size_t off = id3_skip(file, len);
  int16_t tmp[MINIMP3_MAX_SAMPLES_PER_FRAME];
  while (off < len) {
    mp3dec_frame_info_t info;
    size_t left = len - off;
    int got = mp3dec_decode_frame(dec, file + off, left > 0x7fffffff ? 0x7fffffff : (int)left, tmp, &info);
    if (info.frame_bytes <= 0)
      break;
    off += (size_t)info.frame_bytes;
    if (got <= 0)
      continue;
    if (!c)
      c = info.channels, hz = info.hz;
    if (info.channels != c || info.hz != hz)
      continue; /* a stray frame of another format */
    const size_t add = (size_t)got * (size_t)c;
    if (n + add > cap) {
      size_t ncap = cap ? cap * 2 : 1u << 16;
      while (ncap < n + add)
        ncap *= 2;
      int16_t *np = realloc(pcm, ncap * sizeof *pcm);
      if (!np)
        break;
      pcm = np, cap = ncap;
    }
    memcpy(pcm + n, tmp, add * sizeof *pcm);
    n += add;
    if (n / (size_t)c > (size_t)hz * SFX_SECONDS)
      break;
  }
  free(dec);
  if (!pcm || !n || !c || !hz) {
    free(pcm);
    return NULL;
  }
  *frames = (uint32_t)(n / (size_t)c), *rate = (uint32_t)hz, *ch = c;
  return pcm;
}

static Sfx *sfx_find(const char *name) {
  Sfx *s = NULL;
  mutexLock(&g_lock); /* the preload thread adds effects too */
  for (unsigned i = 0; i < g_nsfx && !s; i++)
    if (g_sfx[i].pcm && !strcmp(g_sfx[i].name, name))
      s = &g_sfx[i];
  mutexUnlock(&g_lock);
  return s;
}

static Sfx *sfx_load(const char *name) {
  if (!name)
    return NULL;
  /* one key per file, however the game spells it */
  while (name[0] == '/' || (name[0] == '.' && name[1] == '/'))
    name += name[0] == '/' ? 1 : 2;
  if (!strncmp(name, "assets/", 7))
    name += 7;
  Sfx *s = sfx_find(name);
  if (s)
    return s;
  if (!name[0] || strlen(name) >= sizeof g_sfx[0].name)
    return NULL;
  size_t len = 0;
  uint8_t *file = sl_asset_load(name, &len);
  if (!file) {
    debugPrintf("[audio] effect %s: not in the APK\n", name);
    return NULL;
  }
  uint32_t frames = 0, rate = 0;
  int ch = 0;
  int16_t *pcm = decode_all(file, len, &frames, &rate, &ch);
  sl_asset_free(file);
  if (!pcm) {
    debugPrintf("[audio] effect %s: not an MP3 this decoder reads\n", name);
    return NULL;
  }
  mutexLock(&g_lock);
  unsigned slot = g_nsfx;
  for (unsigned i = 0; i < g_nsfx; i++)
    if (!g_sfx[i].pcm) {
      slot = i;
      break;
    }
  if (slot >= SFX_MAX) {
    mutexUnlock(&g_lock);
    free(pcm);
    debugPrintf("[audio] effect %s: more than %d effects loaded\n", name, SFX_MAX);
    return NULL;
  }
  if (slot == g_nsfx)
    g_nsfx++;
  s = &g_sfx[slot];
  snprintf(s->name, sizeof s->name, "%s", name);
  s->frames = frames, s->rate = rate, s->ch = ch;
  s->pcm = pcm;
  mutexUnlock(&g_lock);
  return s;
}

static void music_drop_locked(void) {
  free(g_mus.file);
  g_mus.file = NULL;
  g_mus.playing = g_mus.paused = 0;
  g_mus.frames = g_mus.pos = 0;
  g_mus.name[0] = 0;
}

/* -------------------------------------------- Cocos2dxHelper: the music */
H(sl_au_playMusic) {
  (void)self, (void)m;
  const char *name = jni_utf(a[0].l);
  if (!audio_up())
    return jv_none();
  size_t len = 0;
  uint8_t *file = sl_asset_load(name, &len);
  if (!file) {
    debugPrintf("[audio] music %s: not in the APK\n", name);
    return jv_none();
  }
  mutexLock(&g_lock);
  music_drop_locked();
  g_mus.file = file, g_mus.len = len;
  g_mus.start = g_mus.off = id3_skip(file, len);
  mp3dec_init(&g_mus.dec);
  g_mus.phase = 0;
  g_mus.loop = a[1].z ? 1 : 0;
  g_mus.playing = 1;
  snprintf(g_mus.name, sizeof g_mus.name, "%s", name);
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_stopMusic) {
  (void)self, (void)a, (void)m;
  mutexLock(&g_lock);
  music_drop_locked();
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_pauseMusic) {
  (void)self, (void)a, (void)m;
  mutexLock(&g_lock);
  if (g_mus.playing)
    g_mus.paused = 1;
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_resumeMusic) {
  (void)self, (void)a, (void)m;
  mutexLock(&g_lock);
  g_mus.paused = 0;
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_rewindMusic) {
  (void)self, (void)a, (void)m;
  mutexLock(&g_lock);
  if (g_mus.file) {
    g_mus.off = g_mus.start;
    g_mus.frames = g_mus.pos = 0;
    mp3dec_init(&g_mus.dec);
    g_mus.playing = 1, g_mus.paused = 0;
  }
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_isMusicPlaying) {
  (void)self, (void)a, (void)m;
  return jv_z(g_mus.playing && !g_mus.paused);
}

/* ------------------------------------------ Cocos2dxHelper: the effects */
H(sl_au_preloadEffect) {
  (void)self, (void)m;
  sfx_load(jni_utf(a[0].l));
  return jv_none();
}
H(sl_au_playEffect) {
  (void)self, (void)m;
  if (!audio_up())
    return jv_i(0);
  const Sfx *s = sfx_load(jni_utf(a[0].l));
  if (!s)
    return jv_i(0);
  int id = 0;
  mutexLock(&g_lock);
  int slot = -1;
  for (int v = 0; v < VOICE_MAX; v++)
    if (!g_voice[v].s) {
      slot = v;
      break;
    }
  if (slot < 0) { /* all busy: the oldest one-shot gives way */
    int best = -1;
    for (int v = 0; v < VOICE_MAX; v++)
      if (!g_voice[v].loop && (best < 0 || g_voice[v].id < g_voice[best].id))
        best = v;
    slot = best;
  }
  if (slot >= 0) {
    Voice *vo = &g_voice[slot];
    vo->s = NULL;
    vo->pos = 0;
    vo->step = ((uint64_t)s->rate << 32) / g_out_rate;
    vo->loop = a[1].z ? 1 : 0;
    vo->paused = 0;
    id = vo->id = g_next_id++;
    if (g_next_id <= 0)
      g_next_id = 1;
    vo->s = s;
  }
  mutexUnlock(&g_lock);
  return jv_i(id);
}
static void voices(int id, int op) { /* op 0 stop, 1 pause, 2 resume; id 0: all */
  mutexLock(&g_lock);
  for (int v = 0; v < VOICE_MAX; v++) {
    if (!g_voice[v].s || (id && g_voice[v].id != id))
      continue;
    if (op == 0)
      g_voice[v].s = NULL;
    else
      g_voice[v].paused = op == 1;
  }
  mutexUnlock(&g_lock);
}
H(sl_au_stopEffect) { (void)self, (void)m; if (a[0].i) voices(a[0].i, 0); return jv_none(); }
H(sl_au_pauseEffect) { (void)self, (void)m; if (a[0].i) voices(a[0].i, 1); return jv_none(); }
H(sl_au_resumeEffect) { (void)self, (void)m; if (a[0].i) voices(a[0].i, 2); return jv_none(); }
H(sl_au_stopAll) { (void)self, (void)a, (void)m; voices(0, 0); return jv_none(); }
H(sl_au_pauseAll) { (void)self, (void)a, (void)m; voices(0, 1); return jv_none(); }
H(sl_au_resumeAll) { (void)self, (void)a, (void)m; voices(0, 2); return jv_none(); }
H(sl_au_unloadEffect) {
  (void)self, (void)m;
  mutexLock(&g_lock);
  Sfx *s = sfx_find(jni_utf(a[0].l));
  if (s) {
    for (int v = 0; v < VOICE_MAX; v++)
      if (g_voice[v].s == s)
        g_voice[v].s = NULL;
    free(s->pcm);
    s->pcm = NULL;
    s->name[0] = 0;
  }
  mutexUnlock(&g_lock);
  return jv_none();
}
H(sl_au_end) {
  (void)self, (void)a, (void)m;
  voices(0, 0);
  mutexLock(&g_lock);
  music_drop_locked();
  mutexUnlock(&g_lock);
  return jv_none();
}

void sl_audio_suspend(int on) {
  if (g_up)
    rt_audout_pause(on);
}
void sl_audio_shutdown(void) {
  if (g_pre_on) {
    threadWaitForExit(&g_pre_thr);
    threadClose(&g_pre_thr);
    g_pre_on = 0;
  }
  if (!g_up)
    return;
  rt_audout_pump_stop();
  g_up = 0;
}

#else /* no minimp3.h: every call answered, nothing played */

static void silent(void) {
  static int said;
  if (!said++)
    debugPrintf("[audio] built without source/minimp3.h (tools/get_deps.sh): the game is silent\n");
}
H(sl_au_playMusic) { (void)self, (void)a, (void)m; silent(); return jv_none(); }
H(sl_au_playEffect) { (void)self, (void)a, (void)m; silent(); return jv_i(0); }
H(sl_au_isMusicPlaying) { (void)self, (void)a, (void)m; return jv_z(0); }
H(sl_au_stopMusic) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_pauseMusic) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_resumeMusic) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_rewindMusic) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_preloadEffect) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_stopEffect) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_pauseEffect) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_resumeEffect) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_stopAll) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_pauseAll) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_resumeAll) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_unloadEffect) { (void)self, (void)a, (void)m; return jv_none(); }
H(sl_au_end) { (void)self, (void)a, (void)m; return jv_none(); }
void sl_audio_suspend(int on) { (void)on; }
void sl_audio_shutdown(void) {}
#endif

/* ----------------------------------------------------------- volumes */
static float unit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
H(sl_au_getMusicVol) { (void)self, (void)a, (void)m; return jv_f(g_music_vol); }
H(sl_au_setMusicVol) { (void)self, (void)m; g_music_vol = unit(a[0].f); return jv_none(); }
H(sl_au_getFxVol) { (void)self, (void)a, (void)m; return jv_f(g_fx_vol); }
H(sl_au_setFxVol) { (void)self, (void)m; g_fx_vol = unit(a[0].f); return jv_none(); }
