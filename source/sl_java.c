/* sl_java.c -- the Java side of Salamander, as libgame.so sees it.
 *
 * The game's Java (Cocos2dxActivity, Cocos2dxHelper, Cocos2dxBitmap,
 * JNIDelegateProxy: encrypted in the APK by Bangcle) does not run here. What
 * the engine calls back through JNI is answered below, as a phone with no
 * network, no account and no SDKs would; a purchase is answered as paid
 * (h_proxy_goPurchase). Sound is sl_audio.c, text sl_text.c. The names come from
 * libgame.so's strings; signatures marked "standard" are Cocos2d-x 2.x's
 * and were not checked against the library. Anything unanswered is logged
 * once by jni_core.c (that list is the to-do list). MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_config.h"
#include "dcr_manifest.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "jni.h"
#include "sl.h"
#include "util.h"

#define HELPER "org/cocos2dx/lib/Cocos2dxHelper"
#define PROXY  "com/flamingo/flplatform/util/JNIDelegateProxy"
#define S      "Ljava/lang/String;"

#define H(fn) static jvalue fn(JObj *self, const jvalue *a, const JMethod *m)

JObj *g_activity;
static int g_quit;

int sl_quit_requested(void) { return g_quit; }

static const char *pkg(void) {
  return dcr_manifest_loaded() && dcr_manifest_package()[0] ? dcr_manifest_package() : SL_PACKAGE;
}

/* ---------------------------------------------------- Cocos2dxHelper */
H(h_getPackageName) { return jv_l(jni_str(pkg())); }
H(h_getWritablePath) { return jv_l(jni_str(SL_FILES_DIR)); }
H(h_getCurrentLanguage) { return jv_l(jni_str("en")); } /* TODO: the console's language */
H(h_terminateProcess) {
  debugPrintf("[java] terminateProcess: closing the game\n");
  g_quit = 1;
  return jv_none();
}

/* UserDefault lives in SharedPreferences on the phone: here in
 * <game folder>/userdefault.txt, one "key<TAB>value" a line (\t, \n, \r and \\
 * escaped), read at start-up and written a moment after the last change. */
static struct KV {
  char *key, *val;
} *g_kv;
static unsigned g_nkv, g_kvcap;
static int g_kv_dirty;
static unsigned g_tick, g_kv_changed_at;

static int kv_find(const char *k) {
  for (unsigned i = 0; i < g_nkv; i++)
    if (!strcmp(g_kv[i].key, k))
      return (int)i;
  return -1;
}
static void kv_put(const char *k, const char *v) {
  int i = kv_find(k);
  if (i >= 0 && !strcmp(g_kv[i].val, v))
    return;
  char *nv = strdup(v);
  if (!nv)
    return;
  if (i < 0) {
    if (g_nkv == g_kvcap) {
      unsigned ncap = g_kvcap ? g_kvcap * 2 : 64;
      struct KV *np = realloc(g_kv, ncap * sizeof *np);
      if (!np) {
        free(nv);
        return;
      }
      g_kv = np, g_kvcap = ncap;
    }
    char *nk = strdup(k);
    if (!nk) {
      free(nv);
      return;
    }
    i = (int)g_nkv++;
    g_kv[i].key = nk, g_kv[i].val = NULL;
  }
  free(g_kv[i].val);
  g_kv[i].val = nv;
}
static void kv_set(const char *k, const char *v) {
  kv_put(k, v);
  g_kv_dirty = 1, g_kv_changed_at = g_tick;
}

static void kv_path(char *out, size_t cap, const char *name) { rt_root_path(out, cap, name); }

static void esc_write(FILE *f, const char *s) {
  for (; *s; s++) {
    switch (*s) {
    case '\t': fputs("\\t", f); break;
    case '\n': fputs("\\n", f); break;
    case '\r': fputs("\\r", f); break;
    case '\\': fputs("\\\\", f); break;
    default: fputc(*s, f);
    }
  }
}
/* in place; returns the end of the field (a TAB, or the line's end) */
static char *unesc(char *s) {
  char *d = s;
  while (*s && *s != '\t') {
    if (*s == '\\' && s[1]) {
      s++;
      *d++ = *s == 't' ? '\t' : *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s;
      s++;
    } else
      *d++ = *s++;
  }
  char *end = s;
  *d = 0;
  return end;
}

static void kv_load(void) {
  char path[512];
  kv_path(path, sizeof path, "userdefault.txt");
  FILE *f = fopen(path, "rb");
  if (!f)
    return;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *blob = sz > 0 && sz < (8 << 20) ? malloc((size_t)sz + 1) : NULL;
  if (blob && fread(blob, 1, (size_t)sz, f) == (size_t)sz) {
    blob[sz] = 0;
    for (char *line = blob; *line;) {
      char *nl = strchr(line, '\n');
      char *next = nl ? nl + 1 : line + strlen(line);
      if (nl)
        *nl = 0;
      char *tab = line;
      while (*tab && *tab != '\t')
        tab += (*tab == '\\' && tab[1]) ? 2 : 1;
      if (*tab == '\t') {
        char *val = tab + 1;
        *tab = 0;
        unesc(line);
        unesc(val);
        if (line[0])
          kv_put(line, val);
      }
      line = next;
    }
  }
  free(blob);
  fclose(f);
  debugPrintf("[java] UserDefault: %u values from userdefault.txt\n", g_nkv);
}

static void kv_save(void) {
  if (!g_kv_dirty)
    return;
  g_kv_dirty = 0;
  char path[512], tmp[512];
  kv_path(path, sizeof path, "userdefault.txt");
  kv_path(tmp, sizeof tmp, "userdefault.tmp");
  FILE *f = fopen(tmp, "wb");
  if (!f) {
    debugPrintf("[java] UserDefault: cannot write %s\n", tmp);
    return;
  }
  for (unsigned i = 0; i < g_nkv; i++) {
    esc_write(f, g_kv[i].key);
    fputc('\t', f);
    esc_write(f, g_kv[i].val);
    fputc('\n', f);
  }
  const int bad = ferror(f);
  if (fclose(f) != 0 || bad) {
    debugPrintf("[java] UserDefault: writing %s failed; the old file is kept\n", tmp);
    remove(tmp);
    return;
  }
  remove(path); /* rename does not replace a file on the SD card */
  if (rename(tmp, path) != 0)
    debugPrintf("[java] UserDefault: could not rename %s\n", tmp);
}

H(h_getBool) {
  int i = kv_find(jni_utf(a[0].l));
  return jv_z(i < 0 ? a[1].z : g_kv[i].val[0] == '1');
}
H(h_getInt) {
  int i = kv_find(jni_utf(a[0].l));
  return jv_i(i < 0 ? a[1].i : atoi(g_kv[i].val));
}
H(h_getFloat) {
  int i = kv_find(jni_utf(a[0].l));
  return jv_f(i < 0 ? a[1].f : (float)atof(g_kv[i].val));
}
H(h_getDouble) {
  int i = kv_find(jni_utf(a[0].l));
  return jv_d(i < 0 ? a[1].d : atof(g_kv[i].val));
}
H(h_getString) {
  int i = kv_find(jni_utf(a[0].l));
  return jv_l(jni_str(i < 0 ? jni_utf(a[1].l) : g_kv[i].val));
}
H(h_setBool) { kv_set(jni_utf(a[0].l), a[1].z ? "1" : "0"); return jv_none(); }
H(h_setInt) { char b[16]; snprintf(b, sizeof b, "%d", (int)a[1].i); kv_set(jni_utf(a[0].l), b); return jv_none(); }
H(h_setFloat) { char b[32]; snprintf(b, sizeof b, "%.9g", (double)a[1].f); kv_set(jni_utf(a[0].l), b); return jv_none(); }
H(h_setDouble) { char b[40]; snprintf(b, sizeof b, "%.17g", a[1].d); kv_set(jni_utf(a[0].l), b); return jv_none(); }
H(h_setString) { kv_set(jni_utf(a[0].l), jni_utf(a[1].l)); return jv_none(); }

/* the rest of Cocos2dxHelper */
H(h_getAssetManager) { return jv_l(jni_singleton("android/content/res/AssetManager")); }
H(h_getDPI) { return jv_i(160); }
/* not "GT-I9100": for that phone alone SimpleAudioEngine plays its effects
 * through OpenSL ES (asset players this runtime's opensles.c does not have) */
H(h_getDeviceModel) { return jv_l(jni_str("Nintendo Switch")); }
/* Cocos2dxBitmap.getStringWithEllipsis(String, float width, float size): the text as it is */
H(h_ellipsis) { return jv_l(jni_str(jni_utf(a[0].l))); }

/* ------------------------------------------------- JNIDelegateProxy */
/* Names are the game's own wrapper methods (JNIProxy_*). Specific answers
 * first; every other one gets the zero of its return type. */
H(h_proxy_version) { return jv_l(jni_str(dcr_manifest_loaded() ? dcr_manifest_version_name() : "2.2.0.0")); }
H(h_proxy_extpath) { return jv_l(jni_str("/storage/emulated/0")); }
H(h_proxy_model) { return jv_l(jni_str("Nintendo Switch")); }
H(h_proxy_udid) { return jv_l(jni_str("salamander-nx")); }
H(h_proxy_pid) { return jv_i(1000); }
H(h_proxy_generic) {
  switch (m->ret) {
  case 'L': case '[': return jv_l(jni_str(""));
  case 'Z': return jv_z(0);
  case 'F': return jv_f(0);
  case 'D': return jv_d(0);
  case 'J': return jv_j(0);
  case 'V': return jv_none();
  default: return jv_i(0);
  }
}
H(h_proxy_true) { return jv_z(1); }

/* JNIProxy_goPurchase(String json: {"itemID": ...}). The phone's Java opens
 * the carrier's billing screen and later calls purchaseCallback with the
 * result. There is no store here, and this copy's billing was never switched
 * on, so every purchase is answered as paid, a moment later and from the
 * game's own thread (sl_java_tick), as the phone's answer would arrive. */
static unsigned g_buy_pending, g_buy_due;
H(h_proxy_goPurchase) {
  debugPrintf("[java] purchase %s: answered as paid (there is no store here)\n", jni_utf(a[0].l));
  g_buy_pending++;
  g_buy_due = g_tick + 30;
  return jv_none();
}
H(h_proxy_exitGame) {
  debugPrintf("[java] exitGame: closing the game\n");
  g_quit = 1;
  return jv_none();
}

void sl_java_tick(void) {
  g_tick++;
  if (g_buy_pending && (int)(g_tick - g_buy_due) >= 0) {
    g_buy_pending--;
    g_buy_due = g_tick + 30;
    if (g_n.PurchaseCallback) {
      JObj *json = jni_str("{\"result\":\"1\"}");
      g_n.PurchaseCallback(g_jni_env, NULL, json);
      jni_release(json);
    } else
      debugPrintf("[java] purchaseCallback is not in the library: the purchase stays open\n");
  }
  if (g_kv_dirty && g_tick - g_kv_changed_at >= 90)
    kv_save();
}

void sl_java_shutdown(void) { kv_save(); }

const JMethodDef jni_method_defs[] = {
    {"android/content/Context", "getPackageName", "()" S, h_getPackageName},
    {HELPER, "getCocos2dxPackageName", NULL, h_getPackageName},
    {HELPER, "getCocos2dxWritablePath", NULL, h_getWritablePath},
    {HELPER, "getCurrentLanguage", NULL, h_getCurrentLanguage},
    {HELPER, "terminateProcess", NULL, h_terminateProcess},
    {HELPER, "showDialog", NULL, jni_h_void},
    {HELPER, "showEditTextDialog", NULL, jni_h_void},
    {HELPER, "enableAccelerometer", NULL, jni_h_void},
    {HELPER, "disableAccelerometer", NULL, jni_h_void},
    {HELPER, "setAccelerometerInterval", NULL, jni_h_void},
    {HELPER, "getBoolForKey", NULL, h_getBool},
    {HELPER, "getIntegerForKey", NULL, h_getInt},
    {HELPER, "getFloatForKey", NULL, h_getFloat},
    {HELPER, "getDoubleForKey", NULL, h_getDouble},
    {HELPER, "getStringForKey", NULL, h_getString},
    {HELPER, "setBoolForKey", NULL, h_setBool},
    {HELPER, "setIntegerForKey", NULL, h_setInt},
    {HELPER, "setFloatForKey", NULL, h_setFloat},
    {HELPER, "setDoubleForKey", NULL, h_setDouble},
    {HELPER, "setStringForKey", NULL, h_setString},
    {HELPER, "getAssetManager", NULL, h_getAssetManager},
    {HELPER, "getDPI", NULL, h_getDPI},
    {HELPER, "getDeviceModel", NULL, h_getDeviceModel},
    /* music and sound effects: sl_audio.c */
    {HELPER, "preloadBackgroundMusic", NULL, jni_h_void},
    {HELPER, "playBackgroundMusic", NULL, sl_au_playMusic},
    {HELPER, "stopBackgroundMusic", NULL, sl_au_stopMusic},
    {HELPER, "pauseBackgroundMusic", NULL, sl_au_pauseMusic},
    {HELPER, "resumeBackgroundMusic", NULL, sl_au_resumeMusic},
    {HELPER, "rewindBackgroundMusic", NULL, sl_au_rewindMusic},
    {HELPER, "isBackgroundMusicPlaying", NULL, sl_au_isMusicPlaying},
    {HELPER, "getBackgroundMusicVolume", NULL, sl_au_getMusicVol},
    {HELPER, "setBackgroundMusicVolume", NULL, sl_au_setMusicVol},
    {HELPER, "preloadEffect", NULL, sl_au_preloadEffect},
    {HELPER, "playEffect", NULL, sl_au_playEffect},
    {HELPER, "stopEffect", NULL, sl_au_stopEffect},
    {HELPER, "pauseEffect", NULL, sl_au_pauseEffect},
    {HELPER, "resumeEffect", NULL, sl_au_resumeEffect},
    {HELPER, "unloadEffect", NULL, sl_au_unloadEffect},
    {HELPER, "stopAllEffects", NULL, sl_au_stopAll},
    {HELPER, "pauseAllEffects", NULL, sl_au_pauseAll},
    {HELPER, "resumeAllEffects", NULL, sl_au_resumeAll},
    {HELPER, "getEffectsVolume", NULL, sl_au_getFxVol},
    {HELPER, "setEffectsVolume", NULL, sl_au_setFxVol},
    {HELPER, "end", NULL, sl_au_end},
    {"org/cocos2dx/lib/Cocos2dxGLSurfaceView", "openIMEKeyboard", NULL, jni_h_void},
    {"org/cocos2dx/lib/Cocos2dxGLSurfaceView", "closeIMEKeyboard", NULL, jni_h_void},
    {"org/cocos2dx/lib/Cocos2dxRenderer", "setAnimationInterval", NULL, jni_h_void},
    /* text: sl_text.c */
    {"org/cocos2dx/lib/Cocos2dxBitmap", "createTextBitmapShadowStroke", NULL, sl_tx_createTextBitmap},
    {"org/cocos2dx/lib/Cocos2dxBitmap", "getFontSizeAccordingHeight", NULL, sl_tx_fontSizeForHeight},
    {"org/cocos2dx/lib/Cocos2dxBitmap", "getStringWithEllipsis", NULL, h_ellipsis},
    {"org/cocos2dx/lib/Cocos2dxLocalStorage", NULL, NULL, jni_h_void},
    {"org/cocos2dx/lib/Cocos2dxETCLoader", "loadTexture", NULL, jni_h_false},
    {PROXY, "JNIProxy_getPackageName", NULL, h_getPackageName},
    {PROXY, "JNIProxy_getVersion", NULL, h_proxy_version},
    {PROXY, "JNIProxy_getPid", NULL, h_proxy_pid},
    {PROXY, "JNIProxy_getExternalStoragePath", NULL, h_proxy_extpath},
    {PROXY, "JNIProxy_hasExternalStorage", NULL, h_proxy_true},
    {PROXY, "JNIProxy_getDeviceModel", NULL, h_proxy_model},
    {PROXY, "JNIProxy_getUdid", NULL, h_proxy_udid},
    {PROXY, "JNIProxy_getIsEmulator", NULL, jni_h_false},
    {PROXY, "JNIProxy_goPurchase", NULL, h_proxy_goPurchase},
    {PROXY, "JNIProxy_exitGame", NULL, h_proxy_exitGame},
    /* no network, accounts, store, share or push: a phone that can do none */
    {PROXY, NULL, NULL, h_proxy_generic},
    {NULL, NULL, NULL, NULL},
};

const JFieldDef jni_field_defs[] = {
    {NULL, NULL, NULL, 0, NULL},
};

const char *const jni_class_supers[][2] = {
    {"org/cocos2dx/lib/Cocos2dxActivity", "android/app/Activity"},
    {"android/app/Activity", "android/view/ContextThemeWrapper"},
    {"android/view/ContextThemeWrapper", "android/content/ContextWrapper"},
    {"android/content/ContextWrapper", "android/content/Context"},
    {NULL, NULL},
};

/* classes.txt (sl_main.c) is the list; this is only its fallback. */
const char *const jni_missing_classes[] = {
    NULL,
};

void sl_java_init(void) {
  jni_init();
  g_activity = jni_singleton("org/cocos2dx/lib/Cocos2dxActivity");
  kv_load();
  debugPrintf("[java] activity %p; package %s\n", (void *)g_activity, pkg());
}
