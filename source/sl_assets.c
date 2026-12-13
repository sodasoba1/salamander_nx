/* sl_assets.c -- the game's APK assets through the NDK's AAssetManager (the
 * shims libgame.so's libandroid.so lookups bind to), and libc leftovers.
 *
 * An entry of the player's own APK, inflated whole out of the zip's directory.
 * The AAssetManager is only a tag. The shims are named b_<symbol>
 * (tools/gen_imports.py binds an import to the b_ function of its name). MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <strings.h>
#include <switch.h>

#ifndef MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#endif
#include <miniz/miniz.h>

#include "dcr_path.h"
#include "imports.h"
#include "sl.h"
#include "util.h"

static mz_zip_archive g_zip;
static int g_zip_state; /* 0 not tried, 1 open, -1 failed */
static Mutex g_zip_lock;

/* timing counters for the lag log (reported by sl_assets_report) */
static struct {
  unsigned loads, misses, exists;
  uint64_t bytes, load_ticks, wait_ticks, exists_ticks, max_load_ticks, max_wait_ticks;
} g_st;

static int zip_open(void) {
  if (g_zip_state)
    return g_zip_state > 0;
  memset(&g_zip, 0, sizeof g_zip);
  if (!mz_zip_reader_init_file(&g_zip, dcr_apk_path(), 0)) {
    debugPrintf("[assets] cannot open the APK %s\n", dcr_apk_path());
    g_zip_state = -1;
    return 0;
  }
  g_zip_state = 1;
  return 1;
}

/* "assets/<name>"; a leading "/", "./" or "assets/" on name is dropped. */
static int entry_of(const char *name, char *out, size_t cap) {
  while (name[0] == '/' || (name[0] == '.' && name[1] == '/'))
    name += name[0] == '/' ? 1 : 2;
  if (!strncmp(name, "assets/", 7))
    name += 7;
  return snprintf(out, cap, "assets/%s", name) >= (int)cap ? -1 : 0;
}

/* <game folder>/override/<entry>: a loose file wins over the APK's entry of the
 * same path ("assets/..."), so a translated asset only has to be dropped there. */
static int override_path(const char *entry, char *out, size_t cap) {
  return snprintf(out, cap, "%s/override/%s", dcr_game_root(), entry) >= (int)cap ? -1 : 0;
}

static uint8_t *override_load(const char *entry, size_t *n) {
  char path[640];
  if (override_path(entry, path, sizeof path))
    return NULL;
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  uint8_t *p = NULL;
  long sz = 0;
  if (!fseek(f, 0, SEEK_END) && (sz = ftell(f)) >= 0 && !fseek(f, 0, SEEK_SET)) {
    p = malloc((size_t)sz + 1);
    if (p && fread(p, 1, (size_t)sz, f) != (size_t)sz) {
      free(p);
      p = NULL;
    }
  }
  fclose(f);
  if (p)
    *n = (size_t)sz;
  return p;
}

/* log each distinct asset name asked for, once: shows which files the game
 * reads through this path (SL_LOG_ASSETS 0 turns it off) */
#ifndef SL_LOG_ASSETS
#define SL_LOG_ASSETS 1
#endif
static void log_name_once(const char *entry, const char *how) {
#if SL_LOG_ASSETS
  static uint32_t seen[8192];
  static unsigned cnt;
  uint32_t h = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)entry; *p; p++)
    h = (h ^ *p) * 16777619u;
  if (!h)
    h = 1;
  for (unsigned i = 0; i < cnt; i++)
    if (seen[i] == h)
      return;
  if (cnt >= 8192)
    return;
  seen[cnt++] = h;
  debugPrintf("[asset-name] %s %s\n", how, entry);
#else
  (void)entry, (void)how;
#endif
}

/* An override CSV, the first time: the APK's copy beside it, for sl_text.c to
 * know which Chinese text each English field stands in for. */
static void override_pair(const char *entry, const uint8_t *ov, size_t n) {
  const size_t L = strlen(entry);
  if (L < 4 || strcasecmp(entry + L - 4, ".csv"))
    return;
  static uint32_t seen[256];
  static unsigned cnt;
  uint32_t h = 2166136261u;
  for (const unsigned char *q = (const unsigned char *)entry; *q; q++)
    h = (h ^ *q) * 16777619u;
  for (unsigned i = 0; i < cnt; i++)
    if (seen[i] == h)
      return;
  if (cnt >= 256)
    return;
  seen[cnt++] = h;
  size_t an = 0;
  void *apk = NULL;
  mutexLock(&g_zip_lock);
  if (zip_open())
    apk = mz_zip_reader_extract_file_to_heap(&g_zip, entry, &an, 0);
  mutexUnlock(&g_zip_lock);
  if (apk) {
    sl_text_pair_override(entry, ov, n, apk, an);
    mz_free(apk);
  }
}

void sl_asset_each(const char *suffix, int (*cb)(const char *name, size_t size, void *u), void *u) {
  const size_t sl = strlen(suffix);
  mutexLock(&g_zip_lock);
  const int ok = zip_open();
  const mz_uint num = ok ? mz_zip_reader_get_num_files(&g_zip) : 0;
  mutexUnlock(&g_zip_lock);
  for (mz_uint i = 0; i < num; i++) {
    mz_zip_archive_file_stat st;
    mutexLock(&g_zip_lock);
    const int got = mz_zip_reader_file_stat(&g_zip, i, &st);
    mutexUnlock(&g_zip_lock);
    if (!got || st.m_is_directory)
      continue;
    const size_t L = strlen(st.m_filename);
    if (strncmp(st.m_filename, "assets/", 7) || L < sl || strcasecmp(st.m_filename + L - sl, suffix))
      continue;
    if (!cb(st.m_filename + 7, (size_t)st.m_uncomp_size, u))
      break;
  }
}

uint8_t *sl_asset_load(const char *name, size_t *len) {
  char entry[512];
  if (entry_of(name, entry, sizeof entry))
    return NULL;
  uint8_t *p = NULL;
  size_t n = 0;
  if ((p = override_load(entry, &n))) {
    log_name_once(entry, "override");
    override_pair(entry, p, n);
    if (len)
      *len = n;
    return p;
  }
  log_name_once(entry, "apk");
  const u64 t0 = armGetSystemTick();
  mutexLock(&g_zip_lock);
  const u64 t1 = armGetSystemTick();
  if (zip_open())
    p = mz_zip_reader_extract_file_to_heap(&g_zip, entry, &n, 0);
  mutexUnlock(&g_zip_lock);
  const u64 t2 = armGetSystemTick();
  g_st.loads++;
  if (!p)
    g_st.misses++;
  g_st.bytes += n;
  g_st.wait_ticks += t1 - t0;
  g_st.load_ticks += t2 - t1;
  if (t1 - t0 > g_st.max_wait_ticks)
    g_st.max_wait_ticks = t1 - t0;
  if (t2 - t1 > g_st.max_load_ticks)
    g_st.max_load_ticks = t2 - t1;
  if (armTicksToNs(t2 - t1) > 20000000ull) /* one asset over 20 ms */
    debugPrintf("[assets] slow load %s: %u KB, %llu ms (waited %llu ms)\n", entry, (unsigned)(n >> 10),
                (unsigned long long)(armTicksToNs(t2 - t1) / 1000000ull),
                (unsigned long long)(armTicksToNs(t1 - t0) / 1000000ull));
  if (len)
    *len = n;
  return p;
}

void sl_asset_free(void *p) { mz_free(p); }

int sl_asset_exists(const char *name) {
  char entry[512];
  if (entry_of(name, entry, sizeof entry))
    return 0;
  {
    char op[640];
    struct stat st;
    if (!override_path(entry, op, sizeof op) && !stat(op, &st))
      return 1;
  }
  const u64 t0 = armGetSystemTick();
  mutexLock(&g_zip_lock);
  const int ok = zip_open() && mz_zip_reader_locate_file(&g_zip, entry, NULL, 0) >= 0;
  mutexUnlock(&g_zip_lock);
  g_st.exists++;
  g_st.exists_ticks += armGetSystemTick() - t0;
  return ok;
}

#define MS(t) ((unsigned long long)(armTicksToNs(t) / 1000000ull))
void sl_assets_report(void) {
  if (!g_st.loads && !g_st.exists)
    return;
  debugPrintf("[assets] 10s: %u loads (%u missing, %llu KB), inflate %llu ms (max %llu), lock wait %llu ms (max %llu); "
              "%u exists calls, %llu ms\n",
              g_st.loads, g_st.misses, (unsigned long long)(g_st.bytes >> 10), MS(g_st.load_ticks),
              MS(g_st.max_load_ticks), MS(g_st.wait_ticks), MS(g_st.max_wait_ticks), g_st.exists,
              MS(g_st.exists_ticks));
  memset(&g_st, 0, sizeof g_st);
}

typedef struct {
  uint8_t *data;
  size_t len, pos;
} SlAsset;

static int g_mgr_tag;
static unsigned g_open_logged;

void *b_AAssetManager_fromJava(void *env, void *asset_manager) {
  (void)env, (void)asset_manager;
  return &g_mgr_tag;
}

void *b_AAssetManager_open(void *mgr, const char *filename, int mode) {
  (void)mgr, (void)mode;
  if (!filename)
    return NULL;
  size_t len = 0;
  uint8_t *p = sl_asset_load(filename, &len);
  if (!p) {
    if (g_open_logged++ < 16)
      debugPrintf("[assets] AAssetManager_open(%s): not in the APK\n", filename);
    return NULL;
  }
  SlAsset *a = calloc(1, sizeof *a);
  if (!a) {
    sl_asset_free(p);
    return NULL;
  }
  a->data = p;
  a->len = len;
  return a;
}

void b_AAsset_close(void *asset) {
  SlAsset *a = asset;
  if (!a)
    return;
  sl_asset_free(a->data);
  free(a);
}

/* off_t is 32 bits in bionic's ARM */
int32_t b_AAsset_getLength(void *asset) { return asset ? (int32_t)((SlAsset *)asset)->len : 0; }

int b_AAsset_read(void *asset, void *buf, size_t count) {
  SlAsset *a = asset;
  if (!a || !buf)
    return -1;
  size_t left = a->len - a->pos;
  if (count > left)
    count = left;
  memcpy(buf, a->data + a->pos, count);
  a->pos += count;
  return (int)count;
}

/* libgame.so does not import these: NativeHelper.nativeSetAssetManager looks
 * them up with dlsym(libandroid.so) and calls the results unchecked, so they
 * are not in the generated dcr_imports (built from the import list). The
 * port's overlay table, which dlsym searches first (imports.h). */
const DynLibFunction port_imports[] = {
    {"AAssetManager_fromJava", (uintptr_t)b_AAssetManager_fromJava},
    {"AAssetManager_open", (uintptr_t)b_AAssetManager_open},
    {"AAsset_close", (uintptr_t)b_AAsset_close},
    {"AAsset_getLength", (uintptr_t)b_AAsset_getLength},
    {"AAsset_read", (uintptr_t)b_AAsset_read},
};
const int port_imports_count = (int)(sizeof(port_imports) / sizeof(port_imports[0]));
