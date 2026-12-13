/* sl_text.c -- Cocos2dxBitmap: text drawn into a picture for CCLabelTTF and
 * CocoStudio's Label / TextArea widgets.
 *
 * On the phone, CCImage::initWithStringShadowStroke calls
 *   Cocos2dxBitmap.createTextBitmapShadowStroke(String text, String font,
 *       int size, float r, g, b, int align, int width, int height,
 *       boolean shadow, float dx, dy, blur,
 *       boolean stroke, float r, g, b, size)
 * and the Java draws the text with Android's Paint, then hands the pixels to
 * the engine through nativeInitBitmapDC(width, height, byte[]).
 *
 * Here the text is drawn with the console's own fonts (the pl service: the
 * standard one, then the Chinese ones, as the game's UI is in Chinese) by
 * stb_truetype (public domain, one header): tools/get_deps.sh puts
 * stb_truetype.h into source/. Without it this file still builds and the
 * labels stay empty (one line in debug.log).
 *
 * The font name the game asks for is not used: the console has its own.
 * Shadows have no blur; a stroke is the text grown by half its width. MIT.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "dcr_path.h"
#include "jni.h"
#include "sl.h"
#include "util.h"

#if defined(__has_include) && __has_include("stb_truetype.h")
#define SL_HAVE_TTF 1
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_truetype.h"
#pragma GCC diagnostic pop
#else
#define SL_HAVE_TTF 0
#endif

#define H(fn) JNI_H_DECL(fn)

#if SL_HAVE_TTF
#define NFONT   4
#define DIM_MAX 4096

static stbtt_fontinfo g_font[NFONT];
static int g_nfont = -1; /* -1 not tried */

static int fonts_up(void) {
  if (g_nfont >= 0)
    return g_nfont;
  g_nfont = 0;
  Result rc = plInitialize(PlServiceType_User);
  if (R_FAILED(rc)) {
    debugPrintf("[text] the console's fonts are not available (pl 0x%x): labels stay empty\n", (unsigned)rc);
    return 0;
  }
  static const PlSharedFontType order[NFONT] = {PlSharedFontType_Standard, PlSharedFontType_ChineseSimplified,
                                                PlSharedFontType_ExtChineseSimplified, PlSharedFontType_NintendoExt};
  for (int i = 0; i < NFONT; i++) {
    PlFontData fd;
    memset(&fd, 0, sizeof fd);
    rc = plGetSharedFontByType(&fd, order[i]);
    if (R_FAILED(rc) || !fd.address || !fd.size)
      continue;
    const unsigned char *p = fd.address;
    if (stbtt_InitFont(&g_font[g_nfont], p, stbtt_GetFontOffsetForIndex(p, 0)))
      g_nfont++;
  }
  debugPrintf("[text] %d of the console's fonts loaded\n", g_nfont);
  return g_nfont;
}

typedef struct {
  uint8_t font;
  uint8_t brk; /* a space: a line may end here */
  int glyph;
  float adv;
} Glyph;

typedef struct {
  int start, len;
  float width;
} Line;

/* UTF-8 (the JVM's modified kind included) -> one code point; 0 at the end. */
static uint32_t utf8_next(const unsigned char **pp) {
  const unsigned char *p = *pp;
  uint32_t c = *p;
  if (!c)
    return 0;
  int n = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
  p++;
  if (n < 0) {
    *pp = p;
    return 0xfffd;
  }
  if (n)
    c &= 0xffu >> (n + 2);
  for (int i = 0; i < n; i++) {
    if ((*p & 0xc0) != 0x80) {
      *pp = p;
      return 0xfffd;
    }
    c = (c << 6) | (*p++ & 0x3f);
  }
  *pp = p;
  return c;
}

static void glyph_of(uint32_t cp, float px, Glyph *g) {
  g->font = 0, g->glyph = 0, g->brk = cp == ' ';
  for (int f = 0; f < g_nfont; f++) {
    int gi = stbtt_FindGlyphIndex(&g_font[f], (int)cp);
    if (gi) {
      g->font = (uint8_t)f, g->glyph = gi;
      break;
    }
  }
  int adv = 0, lsb = 0;
  stbtt_GetGlyphHMetrics(&g_font[g->font], g->glyph, &adv, &lsb);
  g->adv = (float)adv * stbtt_ScaleForMappingEmToPixels(&g_font[g->font], px);
}

static uint8_t *g_tmp;
static size_t g_tmp_cap;

/* One glyph into the coverage plane (the larger of what is there and it). */
static void draw_glyph(uint8_t *cov, int W, int Hh, const Glyph *g, float px, float x, int baseline) {
  const stbtt_fontinfo *f = &g_font[g->font];
  const float sc = stbtt_ScaleForMappingEmToPixels(f, px);
  int x0, y0, x1, y1;
  stbtt_GetGlyphBitmapBox(f, g->glyph, sc, sc, &x0, &y0, &x1, &y1);
  const int gw = x1 - x0, gh = y1 - y0;
  if (gw <= 0 || gh <= 0 || gw > DIM_MAX || gh > DIM_MAX)
    return;
  const size_t need = (size_t)gw * (size_t)gh;
  if (need > g_tmp_cap) {
    uint8_t *np = realloc(g_tmp, need);
    if (!np)
      return;
    g_tmp = np, g_tmp_cap = need;
  }
  memset(g_tmp, 0, need);
  stbtt_MakeGlyphBitmap(f, g_tmp, gw, gh, gw, sc, sc, g->glyph);
  const int ox = (int)floorf(x + 0.5f) + x0, oy = baseline + y0;
  for (int yy = 0; yy < gh; yy++) {
    const int dy = oy + yy;
    if (dy < 0 || dy >= Hh)
      continue;
    for (int xx = 0; xx < gw; xx++) {
      const int dx = ox + xx;
      if (dx < 0 || dx >= W)
        continue;
      const uint8_t v = g_tmp[yy * gw + xx];
      uint8_t *d = &cov[(size_t)dy * (size_t)W + (size_t)dx];
      if (v > *d)
        *d = v;
    }
  }
}

static inline int c255(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (int)(v * 255.0f + 0.5f); }

/* premultiplied src (r, g, b at alpha a) over the pixel */
static inline void over(uint8_t *d, int r, int g, int b, int a) {
  if (!a)
    return;
  const int ia = 255 - a;
  d[0] = (uint8_t)((r * a + d[0] * ia + 127) / 255);
  d[1] = (uint8_t)((g * a + d[1] * ia + 127) / 255);
  d[2] = (uint8_t)((b * a + d[2] * ia + 127) / 255);
  d[3] = (uint8_t)(a + (d[3] * ia + 127) / 255);
}

/* Lag/translation log: every distinct string the game draws, once (SL_LOG_TEXT 0 turns it off). */
#ifndef SL_LOG_TEXT
#define SL_LOG_TEXT 1
#endif
#if SL_LOG_TEXT
static void log_text_once(const char *t) {
  static uint32_t seen[4096];
  static unsigned n;
  uint32_t h = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)t; *p; p++)
    h = (h ^ *p) * 16777619u;
  if (!h)
    h = 1;
  for (unsigned i = 0; i < n; i++)
    if (seen[i] == h)
      return;
  if (n >= 4096)
    return;
  seen[n++] = h;
  debugPrintf("[text-str] %s\n", t);
}
#endif

/* Each string drawn smaller to fit, once, with its size (debug.log). */
static void log_fit_once(const char *t, float pct) {
  static uint32_t seen[1024];
  static unsigned n;
  uint32_t h = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)t; *p; p++)
    h = (h ^ *p) * 16777619u;
  for (unsigned i = 0; i < n; i++)
    if (seen[i] == h)
      return;
  if (n >= 1024)
    return;
  seen[n++] = h;
  debugPrintf("[text] drawn at %.0f%% to fit: %s\n", (double)pct, t);
}

/* <game folder>/translate.tsv: lines "zh<TAB>en[<TAB>anything]", \n \t \\ escaped.
 * Every occurrence of a zh text inside a label is replaced (longest first), so
 * labels built from pieces are covered; empty en and '#' lines are skipped. Read
 * once, at the first label: restart the game to pick up edits. */
typedef struct {
  char *zh, *en;
  size_t zl, el;
} TrEnt;
static TrEnt *g_tr;
static int g_ntr = -1;

static void tr_unesc(char *s) {
  char *w = s;
  for (; *s; s++) {
    if (*s == '\\' && s[1] == 'n')
      *w++ = '\n', s++;
    else if (*s == '\\' && s[1] == 't')
      *w++ = '\t', s++;
    else if (*s == '\\' && s[1] == '\\')
      *w++ = '\\', s++;
    else
      *w++ = *s;
  }
  *w = 0;
}

static int tr_cmp(const void *a, const void *b) {
  const TrEnt *x = a, *y = b;
  return x->zl < y->zl ? 1 : x->zl > y->zl ? -1 : 0;
}

static void tr_load(void) {
  g_ntr = 0;
  char path[512];
  snprintf(path, sizeof path, "%s/translate.tsv", dcr_game_root());
  FILE *f = fopen(path, "rb");
  if (!f) {
    debugPrintf("[text] no translate.tsv in the game folder: labels stay as the game has them\n");
    return;
  }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *buf = sz > 0 ? malloc((size_t)sz + 1) : NULL;
  if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
    fclose(f);
    free(buf);
    return;
  }
  fclose(f);
  buf[sz] = 0;
  int cap = 0;
  for (char *line = buf, *next; line && *line; line = next) {
    next = strchr(line, '\n');
    if (next)
      *next++ = 0;
    size_t L = strlen(line);
    if (L && line[L - 1] == '\r')
      line[--L] = 0;
    if (!L || line[0] == '#')
      continue;
    char *t1 = strchr(line, '\t');
    if (!t1)
      continue;
    *t1++ = 0;
    char *t2 = strchr(t1, '\t');
    if (t2)
      *t2 = 0;
    if (!*line || !*t1)
      continue;
    if (g_ntr == cap) {
      cap = cap ? cap * 2 : 256;
      TrEnt *n = realloc(g_tr, (size_t)cap * sizeof *n);
      if (!n)
        break;
      g_tr = n;
    }
    tr_unesc(line);
    tr_unesc(t1);
    g_tr[g_ntr].zh = strdup(line);
    g_tr[g_ntr].en = strdup(t1);
    g_tr[g_ntr].zl = strlen(g_tr[g_ntr].zh);
    g_tr[g_ntr].el = strlen(g_tr[g_ntr].en);
    g_ntr++;
  }
  free(buf);
  if (g_ntr)
    qsort(g_tr, (size_t)g_ntr, sizeof *g_tr, tr_cmp);
  debugPrintf("[text] translate.tsv: %d entries\n", g_ntr);
}

static const char *sl_translate(const char *t) {
  if (g_ntr < 0)
    tr_load();
  if (!g_ntr || !t)
    return t;
  static char out[4096];
  size_t o = 0;
  int changed = 0;
  for (const char *p = t; *p;) {
    int hit = 0;
    for (int i = 0; i < g_ntr; i++)
      if ((unsigned char)*p == (unsigned char)g_tr[i].zh[0] && !strncmp(p, g_tr[i].zh, g_tr[i].zl)) {
        if (o + g_tr[i].el + 1 >= sizeof out)
          return t;
        memcpy(out + o, g_tr[i].en, g_tr[i].el);
        o += g_tr[i].el;
        p += g_tr[i].zl;
        hit = changed = 1;
        break;
      }
    if (!hit) {
      if (o + 2 >= sizeof out)
        return t;
      out[o++] = *p++;
    }
  }
  out[o] = 0;
  return changed ? out : t;
}

/* An override CSV against the APK's own copy: field by field, each English field
 * that replaced a Chinese one is remembered, so a label drawn from an override
 * is fitted like a translate.tsv one (against the size the Chinese text took).
 * Labels built from pieces are covered too (longest piece first). */
static TrEnt *g_ov;
static int g_nov, g_capov;

static int has_cjk(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (((unsigned char)s[i] >= 0xe3 && (unsigned char)s[i] <= 0xef) ||
        ((unsigned char)s[i] == 0xe2 && i + 1 < n && (unsigned char)s[i + 1] >= 0xba))
      return 1; /* U+2E80 and up: CJK */
  return 0;
}

/* the fields of a ';' CSV: start/length pairs; a UTF-8 BOM and '\r' left out */
static int csv_fields(const char *p, size_t n, const char **fs, size_t *fl, int max) {
  int k = 0;
  if (n >= 3 && !memcmp(p, "\xef\xbb\xbf", 3))
    p += 3, n -= 3;
  size_t st = 0;
  for (size_t i = 0; i <= n; i++) {
    if (i < n && p[i] != ';' && p[i] != '\n')
      continue;
    size_t e = i;
    if (e > st && p[e - 1] == '\r')
      e--;
    if (k >= max)
      return -1;
    fs[k] = p + st, fl[k] = e - st, k++;
    st = i + 1;
  }
  return k;
}

static int ov_cmp(const void *a, const void *b) {
  const TrEnt *x = a, *y = b;
  return x->el < y->el ? 1 : x->el > y->el ? -1 : 0;
}

void sl_text_pair_override(const char *entry, const uint8_t *ov, size_t ovn, const uint8_t *apk, size_t apkn) {
  enum { MAXF = 16384 };
  const char **fa = malloc(MAXF * sizeof *fa), **fb = malloc(MAXF * sizeof *fb);
  size_t *la = malloc(MAXF * sizeof *la), *lb = malloc(MAXF * sizeof *lb);
  int na = -1, nb = -1, added = 0;
  if (fa && fb && la && lb) {
    na = csv_fields((const char *)ov, ovn, fa, la, MAXF);
    nb = csv_fields((const char *)apk, apkn, fb, lb, MAXF);
  }
  if (na < 0 || na != nb) {
    debugPrintf("[text] override %s: %d fields, the APK's %d: not paired (labels from it are not fitted)\n", entry,
                na, nb);
  } else {
    for (int i = 0; i < na; i++) {
      if (la[i] < 2 || !lb[i] || !has_cjk(fb[i], lb[i]) || has_cjk(fa[i], la[i]))
        continue;
      int dup = 0;
      for (int j = 0; j < g_nov && !dup; j++)
        dup = g_ov[j].el == la[i] && !memcmp(g_ov[j].en, fa[i], la[i]);
      if (dup)
        continue;
      if (g_nov == g_capov) {
        int nc = g_capov ? g_capov * 2 : 256;
        TrEnt *nt = realloc(g_ov, (size_t)nc * sizeof *nt);
        if (!nt)
          break;
        g_ov = nt, g_capov = nc;
      }
      TrEnt *t = &g_ov[g_nov];
      t->en = strndup(fa[i], la[i]), t->el = la[i];
      t->zh = strndup(fb[i], lb[i]), t->zl = lb[i];
      if (!t->en || !t->zh) {
        free(t->en), free(t->zh);
        break;
      }
      g_nov++, added++;
    }
    if (g_nov)
      qsort(g_ov, (size_t)g_nov, sizeof *g_ov, ov_cmp);
    debugPrintf("[text] override %s: %d English fields paired with the APK's Chinese\n", entry, added);
  }
  free(fa), free(fb), free(la), free(lb);
}

/* t with every override English piece put back as the APK's Chinese; t itself if
 * none is in it. */
static const char *sl_untranslate(const char *t) {
  if (!g_nov || !t)
    return t;
  static char out[4096];
  size_t o = 0;
  int changed = 0;
  for (const char *p = t; *p;) {
    int hit = 0;
    for (int i = 0; i < g_nov; i++)
      if (*p == g_ov[i].en[0] && !strncmp(p, g_ov[i].en, g_ov[i].el)) {
        if (o + g_ov[i].zl + 1 >= sizeof out)
          return t;
        memcpy(out + o, g_ov[i].zh, g_ov[i].zl);
        o += g_ov[i].zl, p += g_ov[i].el;
        hit = changed = 1;
        break;
      }
    if (!hit) {
      if (o + 2 >= sizeof out)
        return t;
      out[o++] = *p++;
    }
  }
  out[o] = 0;
  return changed ? out : t;
}

/* a literal backslash-n (as typed into an override file) as a line break */
static const char *unescape_nl(const char *t) {
  if (!t || !strstr(t, "\\n"))
    return t;
  static char out[4096];
  size_t o = 0;
  for (const char *p = t; *p && o + 1 < sizeof out; p++) {
    if (p[0] == '\\' && p[1] == 'n') {
      while (o && out[o - 1] == ' ')
        o--; /* "+4 \nCruise": no trailing space on the line */
      out[o++] = '\n', p++;
      while (p[1] == ' ')
        p++;
    } else
      out[o++] = *p;
  }
  out[o] = 0;
  return out;
}

/* The text as glyphs at px, broken into lines: at '\n', and at wrap_w pixels
 * when wrap_w > 0 (after a space for words of letters, anywhere for CJK).
 * gl and ln hold strlen(text) + 1 entries. */
typedef struct {
  int ng, nl;
  float max_w;
  int ascent, line_h;
  int split; /* a word of letters was broken inside (no space to break at) */
} Layout;

static void lay_out(const char *text, float px, int wrap_w, Glyph *gl, Line *ln, Layout *L) {
  int ng = 0, nl = 0;
  Line cur = {0, 0, 0};
  int last_brk = -1; /* glyph index after the line's last space */
  int split = 0;
  uint32_t prev = 0;
  const unsigned char *p = (const unsigned char *)text;
  for (;;) {
    const uint32_t cp = utf8_next(&p);
    if (!cp || cp == '\n') {
      ln[nl++] = cur;
      cur.start = ng, cur.len = 0, cur.width = 0, last_brk = -1;
      if (!cp)
        break;
      continue;
    }
    if (cp == '\r')
      continue;
    Glyph g;
    glyph_of(cp == '\t' ? ' ' : cp, px, &g);
    if (wrap_w > 0 && cur.len > 0 && cur.width + g.adv > (float)wrap_w && !g.brk) {
      if (cp < 0x2e80 && last_brk > cur.start) { /* a word of letters: back to its start */
        Line done = {cur.start, last_brk - cur.start, 0};
        for (int i = done.start; i < done.start + done.len; i++)
          done.width += gl[i].adv;
        ln[nl++] = done;
        cur.start = last_brk, cur.len = ng - last_brk, cur.width = 0;
        for (int i = cur.start; i < ng; i++)
          cur.width += gl[i].adv;
      } else {
        if (cp < 0x2e80 && prev && prev < 0x2e80 && prev != ' ')
          split = 1;
        ln[nl++] = cur;
        cur.start = ng, cur.len = 0, cur.width = 0;
      }
      last_brk = -1;
    }
    prev = cp;
    gl[ng++] = g;
    cur.len++, cur.width += g.adv;
    if (g.brk)
      last_brk = ng;
  }
  /* metrics: the standard font's, at this size */
  int asc = 0, desc = 0, gap = 0;
  stbtt_GetFontVMetrics(&g_font[0], &asc, &desc, &gap);
  const float sc0 = stbtt_ScaleForMappingEmToPixels(&g_font[0], px);
  const int ascent = (int)ceilf((float)asc * sc0), descent = (int)ceilf((float)-desc * sc0);
  L->ng = ng, L->nl = nl, L->split = split;
  L->ascent = ascent;
  L->line_h = ascent + descent > 0 ? ascent + descent : (int)px;
  L->max_w = 0;
  for (int i = 0; i < nl; i++)
    if (ln[i].width > L->max_w)
      L->max_w = ln[i].width;
}

/* Text that does not fit is drawn smaller (Android would cut it off):
 *  - a label with a box (width and height) whose lines run past it: down to half
 *    size, as large as fits;
 *  - a label translate.tsv or an override file changed: kept within the room the
 *    game's own text took. With a width: no taller than the game's text (down to
 *    half size). Without one: first on one line no wider than the game's text
 *    (+15%, down to 0.62), else wrapped at that width, no taller than the
 *    game's (down to half size).
 *  - in all of these, a word is not broken mid-word while a smaller size helps.
 * px comes back as the size to draw at; the layout is in gl / ln / L. */
static float fit_text(const char *text, const char *orig, float px, int want_w, int want_h, Glyph *gl, Line *ln,
                      Layout *L) {
  const int translated = orig && orig != text;
  float limit_w[2] = {0, 0}, limit_h[2] = {0, 0}, floor_k[2] = {1, 1};
  int wrap[2] = {want_w, want_w}, passes = 0;
  if (want_w > 0 && want_h > 0) {
    limit_w[0] = (float)want_w, limit_h[0] = (float)want_h, floor_k[0] = 0.5f, passes = 1;
  } else if (translated) {
    Layout O;
    lay_out(orig, px, want_w, gl, ln, &O);
    /* no taller than the game's text: a line more ran into the label below */
    const float lines_h = (float)(O.nl > 0 ? O.nl : 1) * (float)O.line_h;
    if (want_w > 0) {
      limit_w[0] = (float)want_w, limit_h[0] = lines_h, floor_k[0] = 0.5f, passes = 1;
    } else {
      float w = O.max_w * 1.15f;
      if (w < px * 2)
        w = px * 2;
      limit_w[0] = w, floor_k[0] = 0.62f, wrap[0] = 0;
      limit_w[1] = w, limit_h[1] = lines_h, floor_k[1] = 0.5f, wrap[1] = (int)ceilf(w);
      passes = 2;
    }
  }
  lay_out(text, px, want_w, gl, ln, L);
  for (int pass = 0; pass < passes; pass++) {
    for (float p = px;; p *= 0.93f) {
      if (p < px * floor_k[pass])
        p = px * floor_k[pass];
      lay_out(text, p, wrap[pass], gl, ln, L);
      /* lines, not pixels: a box a little shorter than one line still takes one */
      int lines = limit_h[pass] > 0 ? (int)floorf(limit_h[pass] / (float)L->line_h + 0.25f) : 0;
      if (limit_h[pass] > 0 && lines < 1)
        lines = 1;
      const int ok =
          (!limit_w[pass] || L->max_w <= limit_w[pass] + 0.5f) && (!lines || L->nl <= lines) && !L->split;
      if (ok || p <= px * floor_k[pass]) {
        if (ok || pass == passes - 1)
          return p;
        break; /* the next way */
      }
    }
  }
  return px;
}

H(sl_tx_createTextBitmap) {
  (void)self, (void)m;
  if (!g_n.InitBitmapDC || !fonts_up())
    return jv_none();
  const char *text = jni_utf(a[0].l);
#if SL_LOG_TEXT
  if (text)
    log_text_once(text);
#endif
  const char *orig = text;
  text = sl_translate(text); /* the log above has the game's own string */
  if (!text)
    return jv_none();
  int ref_is_game = 0;
  if (text == orig) { /* from an override file: fit against the APK's Chinese */
    const char *zh = sl_untranslate(text);
    if (zh != text)
      orig = zh;
    else
      ref_is_game = 1;
  }
  text = unescape_nl(text);
  if (ref_is_game)
    orig = text; /* the game's own text: drawn as it asks */
  float px = (float)a[2].i;
  if (px < 1)
    px = 1;
  if (px > 512)
    px = 512;
  const int fr = c255(a[3].f), fg = c255(a[4].f), fb = c255(a[5].f);
  const int halign = a[6].i & 0x0f, valign = (a[6].i >> 4) & 0x0f;
  int want_w = a[7].i, want_h = a[8].i;
  if (want_w < 0)
    want_w = 0;
  if (want_h < 0)
    want_h = 0;
  if (want_w > DIM_MAX)
    want_w = DIM_MAX;
  if (want_h > DIM_MAX)
    want_h = DIM_MAX;
  const int shadow = a[9].z;
  int sdx = shadow ? (int)lroundf(a[10].f) : 0, sdy = shadow ? (int)lroundf(a[11].f) : 0;
  if (sdx > 64) sdx = 64;
  if (sdx < -64) sdx = -64;
  if (sdy > 64) sdy = 64;
  if (sdy < -64) sdy = -64;
  const int stroke = a[13].z;
  const int kr = c255(a[14].f), kg = c255(a[15].f), kb = c255(a[16].f);
  int srad = stroke ? (int)lroundf(a[17].f * 0.5f) : 0;
  if (stroke && srad < 1)
    srad = 1;
  if (srad > 3)
    srad = 3;

  /* the text as glyphs, broken into lines, at the size it fits at */
  size_t nmax = strlen(text) + 1;
  if (orig && orig != text && strlen(orig) + 1 > nmax)
    nmax = strlen(orig) + 1;
  Glyph *gl = malloc(nmax * sizeof *gl);
  Line *ln = malloc(nmax * sizeof *ln);
  if (!gl || !ln) {
    free(gl), free(ln);
    return jv_none();
  }
  Layout L;
  const float px_game = px;
  px = fit_text(text, orig, px, want_w, want_h, gl, ln, &L);
  if (px < px_game - 0.01f)
    log_fit_once(text, px * 100.0f / px_game);
  const int nl = L.nl, ascent = L.ascent, line_h = L.line_h;
  const float max_w = L.max_w;
  const int text_w = want_w > 0 ? want_w : (int)ceilf(max_w), total_h = nl * line_h;
  const int text_h = want_h > 0 ? want_h : total_h;
  const int pad_x = (sdx < 0 ? -sdx : sdx) + 2 * srad, pad_y = (sdy < 0 ? -sdy : sdy) + 2 * srad;
  int W = text_w + pad_x, Hh = text_h + pad_y;
  if (W < 1)
    W = 1;
  if (Hh < 1)
    Hh = 1;
  if (W > DIM_MAX)
    W = DIM_MAX;
  if (Hh > DIM_MAX)
    Hh = DIM_MAX;
  const int org_x = (sdx < 0 ? -sdx : 0) + srad, org_y = (sdy < 0 ? -sdy : 0) + srad;

  const size_t npx = (size_t)W * (size_t)Hh;
  uint8_t *cov = calloc(npx, 1);
  JObj *arr = cov ? jni_array('B', (jsize)(npx * 4)) : NULL;
  if (!cov || !arr || !arr->a.data) {
    free(cov), free(gl), free(ln);
    if (arr)
      jni_release(arr);
    return jv_none();
  }

  /* vertical: 1 top, 2 bottom, 3 centre; horizontal: 1 left, 2 right, 3 centre */
  int y = org_y;
  if (valign == 2)
    y += text_h - total_h;
  else if (valign == 3)
    y += (text_h - total_h) / 2;
  for (int i = 0; i < nl; i++, y += line_h) {
    float x = (float)org_x;
    if (halign == 2)
      x += (float)text_w - ln[i].width;
    else if (halign == 3)
      x += ((float)text_w - ln[i].width) * 0.5f;
    for (int k = ln[i].start; k < ln[i].start + ln[i].len; k++) {
      draw_glyph(cov, W, Hh, &gl[k], px, x, y + ascent);
      x += gl[k].adv;
    }
  }

  uint8_t *out = arr->a.data;
  memset(out, 0, npx * 4);
  if (shadow) /* Android's setShadowLayer(blur, dx, dy, 0xff7f7f7f) */
    for (int yy = 0; yy < Hh; yy++) {
      const int sy = yy - sdy;
      if (sy < 0 || sy >= Hh)
        continue;
      for (int xx = 0; xx < W; xx++) {
        const int sx = xx - sdx;
        if (sx >= 0 && sx < W)
          over(&out[((size_t)yy * (size_t)W + (size_t)xx) * 4], 0x7f, 0x7f, 0x7f, cov[(size_t)sy * (size_t)W + (size_t)sx]);
      }
    }
  if (srad > 0)
    for (int yy = 0; yy < Hh; yy++)
      for (int xx = 0; xx < W; xx++) {
        int best = 0;
        for (int j = -srad; j <= srad && best < 255; j++) {
          const int sy = yy + j;
          if (sy < 0 || sy >= Hh)
            continue;
          for (int i = -srad; i <= srad; i++) {
            const int sx = xx + i;
            if (sx < 0 || sx >= W)
              continue;
            const int v = cov[(size_t)sy * (size_t)W + (size_t)sx];
            if (v > best)
              best = v;
          }
        }
        over(&out[((size_t)yy * (size_t)W + (size_t)xx) * 4], kr, kg, kb, best);
      }
  for (size_t i = 0; i < npx; i++)
    over(&out[i * 4], fr, fg, fb, cov[i]);

  g_n.InitBitmapDC(g_jni_env, self, W, Hh, arr);
  jni_release(arr);
  free(cov), free(gl), free(ln);
  return jv_none();
}

/* Cocos2dxBitmap.getFontSizeAccordingHeight(int height): the text size whose
 * lines are that tall. */
H(sl_tx_fontSizeForHeight) {
  (void)self, (void)m;
  const int h = a[0].i;
  if (h <= 0 || !fonts_up())
    return jv_i(h > 0 ? h * 3 / 4 : 1);
  int asc = 0, desc = 0, gap = 0;
  stbtt_GetFontVMetrics(&g_font[0], &asc, &desc, &gap);
  const float em_per_line = (float)(asc - desc) * stbtt_ScaleForMappingEmToPixels(&g_font[0], 1.0f);
  const int px = em_per_line > 0 ? (int)((float)h / em_per_line) : h * 3 / 4;
  return jv_i(px < 1 ? 1 : px);
}

#else /* no stb_truetype.h */

void sl_text_pair_override(const char *entry, const uint8_t *ov, size_t ovn, const uint8_t *apk, size_t apkn) {
  (void)entry, (void)ov, (void)ovn, (void)apk, (void)apkn;
}

H(sl_tx_createTextBitmap) {
  (void)self, (void)a, (void)m;
  static int said;
  if (!said++)
    debugPrintf("[text] built without source/stb_truetype.h (tools/get_deps.sh): labels stay empty\n");
  return jv_none();
}
H(sl_tx_fontSizeForHeight) {
  (void)self, (void)m;
  return jv_i(a[0].i > 0 ? a[0].i * 3 / 4 : 1);
}
#endif
