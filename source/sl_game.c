/* sl_game.c -- plays the part of the game's Java: Cocos2dxActivity and its
 * GLSurfaceView renderer (org.cocos2dx.lib.Cocos2dxRenderer).
 *
 * What the Java does, in order (Cocos2d-x 2.x's template):
 *   onCreate         Cocos2dxHelper.setActivityInstance(activity), nativeSetApkPath,
 *                    NativeHelper.nativeSetAssetManager
 *   onSurfaceCreated/Changed   Cocos2dxRenderer.nativeInit(width, height)
 *   onDrawFrame      nativeRender() once a frame
 *   touch            nativeTouchesBegin/Move/End(id, x, y), per finger
 *   Back             nativeKeyDown(KEYCODE_BACK)
 *   onPause/onResume nativeOnPause(); nativeOnResume()
 * One thread does input and frames, in the order a frame sees them. The
 * engine renders with OpenGL ES 2 (libgame.so needs libGLESv2 only).
 *
 * A controller has two jobs. In a stage the game is in its on-screen D-pad
 * control mode (sl_loader.c forces it) and the left stick or the D-pad flies
 * the ship: the same GameView::onControlUpdate call the touch D-pad makes each
 * frame. In a stage the HUD's Fire, special attack and upgrade buttons are on
 * buttons too (config.ini button_fire / _special / _upgrade; A, X, Y): the
 * scene's own handlers, called as a touch on those buttons would call them.
 * Everywhere else, and always with the right stick, it moves a pointer (the
 * game is a touch game): A is a finger on the screen for as long as it is held
 * (move while holding to drag; in a stage ZR is that finger), Y puts the finger
 * down and leaves it there until Y again, ZL slows the pointer, ZR speeds it
 * up. Plus switches the left stick and D-pad between ship and pointer. B and
 * Minus are Android's Back key (Minus on release). L + R shows the controls;
 * holding Plus and Minus closes the game. MIT.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_boost.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "error.h"
#include "gl_layer.h"
#include "jni.h"
#include "rt_applet.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "sl.h"
#include "util.h"
#include "watchdog.h"

#define ENV g_jni_env
#define ACT ((void *)g_activity)

typedef int32_t fEGLint;
void *b_eglGetDisplay(void *native);
unsigned b_eglInitialize(void *d, fEGLint *maj, fEGLint *min);
unsigned b_eglChooseConfig(void *d, const fEGLint *attrs, void **cfgs, fEGLint cap, fEGLint *num);
void *b_eglCreateWindowSurface(void *d, void *cfg, void *win, const fEGLint *attrs);
void *b_eglCreateContext(void *d, void *cfg, void *share, const fEGLint *attrs);
unsigned b_eglMakeCurrent(void *d, void *draw, void *read, void *ctx);
unsigned b_eglSwapInterval(void *d, fEGLint interval);
unsigned b_eglSwapBuffers(void *d, void *s);
unsigned b_eglDestroySurface(void *d, void *s);
unsigned b_eglDestroyContext(void *d, void *c);
unsigned b_eglTerminate(void *d);
fEGLint b_eglGetError(void);

#define EGL_NONE 0x3038
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_DEPTH_SIZE 0x3025
#define EGL_STENCIL_SIZE 0x3026
#define EGL_SURFACE_TYPE 0x3033
#define EGL_WINDOW_BIT 0x0004
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0

#define AK_BACK 4

static int g_w, g_h;
static void *g_dpy, *g_surf, *g_ctx;
static int g_engine_up;

uint64_t dcr_boot_frames(void) { return dcr_gl_frames(); }

static JObj *jstr(const char *s) {
  JObj *o = jni_str(s);
  if (o)
    o->immortal = 1;
  return o;
}

/* ---------------------------------------------------------------- input */
#define MAX_FINGERS 10
#define REAL_FINGERS (MAX_FINGERS - 1) /* the touch screen's; the last slot is the pointer's */
#define PTR_FINGER   (MAX_FINGERS - 1)
static struct {
  int on;
  u32 id;
  float x, y;
} g_finger[MAX_FINGERS];
static PadState g_pad, g_pad_hh;
static int g_input_ready;
static u64 g_prev_buttons;

static void input_init(void) {
  hidInitializeTouchScreen();
  rt_pad_setup(1, 1);
  rt_pad_slot(&g_pad, 0);
  rt_pad_slot(&g_pad_hh, RT_PAD_HANDHELD);
  g_input_ready = 1;
}

/* HidTouchScreenState -> the natives, per finger: the 1280x720 touch screen
 * mapped onto the rendering size. Moves go as arrays of the fingers that moved. */
/* The controller's pointer (window pixels). */
static struct {
  float x, y;
  int shown, down, locked;
  u64 last_tick, idle_since;
} g_ptr;

static void touch_poll(void) {
  if (!g_input_ready || !dcr_config()->touch)
    return;
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  if (!hidGetTouchScreenStates(&st, 1))
    return;
  int seen[REAL_FINGERS] = {0}, moved[REAL_FINGERS] = {0}, nmoved = 0;
  if (st.count > 0 && !g_ptr.down)
    g_ptr.shown = 0; /* fingers on the screen: the pointer steps aside */
  for (s32 i = 0; i < st.count; i++) {
    const float x = (float)st.touches[i].x * (float)g_w / 1280.0f, y = (float)st.touches[i].y * (float)g_h / 720.0f;
    int slot = -1, free_slot = -1;
    for (int k = 0; k < REAL_FINGERS; k++) {
      if (g_finger[k].on && g_finger[k].id == st.touches[i].finger_id)
        slot = k;
      else if (!g_finger[k].on && free_slot < 0)
        free_slot = k;
    }
    if (slot < 0) {
      if (free_slot < 0)
        continue;
      slot = free_slot;
      g_finger[slot].on = 1, g_finger[slot].id = st.touches[i].finger_id;
      g_finger[slot].x = x, g_finger[slot].y = y;
      if (dcr_config()->log_input)
        debugPrintf("[input] touch start %.0f,%.0f\n", x, y);
      g_n.TouchesBegin(ENV, ACT, slot, x, y);
    } else if (g_finger[slot].x != x || g_finger[slot].y != y) {
      g_finger[slot].x = x, g_finger[slot].y = y;
      moved[slot] = 1, nmoved++;
    }
    seen[slot] = 1;
  }
  if (nmoved) {
    JObj *ids = jni_array('I', nmoved), *xs = jni_array('F', nmoved), *ys = jni_array('F', nmoved);
    int n = 0;
    for (int k = 0; k < REAL_FINGERS; k++)
      if (moved[k]) {
        ((jint *)ids->a.data)[n] = k;
        ((jfloat *)xs->a.data)[n] = g_finger[k].x;
        ((jfloat *)ys->a.data)[n] = g_finger[k].y;
        n++;
      }
    g_n.TouchesMove(ENV, ACT, ids, xs, ys);
    jni_release(ids), jni_release(xs), jni_release(ys);
  }
  for (int k = 0; k < REAL_FINGERS; k++)
    if (g_finger[k].on && !seen[k]) {
      if (dcr_config()->log_input)
        debugPrintf("[input] touch end %.0f,%.0f\n", g_finger[k].x, g_finger[k].y);
      g_n.TouchesEnd(ENV, ACT, k, g_finger[k].x, g_finger[k].y);
      g_finger[k].on = 0;
    }
}

static void ptr_touch(int down) {
  if (down == g_ptr.down)
    return;
  g_ptr.down = down;
  if (dcr_config()->log_input)
    debugPrintf("[input] pointer %s %.0f,%.0f\n", down ? "down" : "up", g_ptr.x, g_ptr.y);
  if (down)
    g_n.TouchesBegin(ENV, ACT, PTR_FINGER, g_ptr.x, g_ptr.y);
  else
    g_n.TouchesEnd(ENV, ACT, PTR_FINGER, g_ptr.x, g_ptr.y);
}

/* Plus: the left stick and D-pad move the pointer even in a stage (the pause
 * menu, or a screen this does not recognise as outside a stage). */
static int g_force_ptr, g_ship_was = -1, g_stage_was = -1, g_plus_combo, g_minus_combo;

/* GameView, if the game has made it: never GameView::sharedGameView(), which
 * makes it, and runs GameView::init on a stage that may still be loading (the
 * crash at a stage start with the stick held: NULL GameConfig). */
static void *game_view(void) { return g_f.gameViewSlot ? *g_f.gameViewSlot : NULL; }

/* In a stage: Game has a StageController (game + 0xec), the byte at game +
 * 0x11c that Game::processJoypadEvent itself tests is clear (Game::getIsPaused)
 * and the stage's GameView exists (the game makes it once the stage is loaded).
 * Read from the disassembly: see NOTES.md. */
static int in_stage(void) {
  if (!dcr_config()->dpad || !g_f.sharedGame || !g_f.getStageController || !g_f.gameViewSlot ||
      !g_f.onControlUpdate || !g_engine_up)
    return 0;
  void *game = g_f.sharedGame();
  return game && g_f.getStageController(game) && !*((volatile uint8_t *)game + 0x11c) && game_view();
}

/* The game starts with music and effects blocked although the save says on:
 * MainSound's block bytes are set by NotificationChangeAllowBg / ...Effect,
 * which GUILayerClassicScene / GUILayerSurviveScene::updateBtnVisited post from
 * Account::getIsMusicOn / getIsEffectOn, and nothing else changes them back
 * until the settings switch is toggled. (Read from the disassembly; which post
 * blocks them at boot is not traced.) Outside a stage, twice a second: where the
 * save says on and MainSound blocks it, allow it the game's own way and start
 * the menu music. A switch turned off stays off: that case is never touched. */
static void sound_sync(void) {
  if (!g_engine_up || !g_f.sharedResLoader || !g_f.getAccount || !g_f.getIsMusicOn || !g_f.getIsEffectOn ||
      !g_f.shareMainSound || !g_f.getShouStopBg || !g_f.getShouStopEffect || !g_f.changeAllowBg ||
      !g_f.changeAllowEffect || !g_f.playUIMain || !g_f.createWithInteger || !g_f.sharedGame ||
      !g_f.getStageController)
    return;
  /* not before the menu is up: the singletons below are made on first use, and
   * the game must make them itself, in its own order */
  if (dcr_gl_frames() < 300)
    return;
  static unsigned tick;
  if (++tick % 30)
    return;
  void *game = g_f.sharedGame();
  if (!game || g_f.getStageController(game))
    return;
  void *loader = g_f.sharedResLoader();
  void *acc = loader ? g_f.getAccount(loader) : NULL;
  if (!acc)
    return;
  void *ms = g_f.shareMainSound();
  if (!ms)
    return;
  if ((g_f.getIsEffectOn(acc) & 0xff) && (g_f.getShouStopEffect(ms) & 0xff)) {
    void *one = g_f.createWithInteger(1);
    if (one) {
      g_f.changeAllowEffect(ms, one);
      debugPrintf("[audio] effects were blocked with the setting on: allowed again\n");
    }
  }
  if ((g_f.getIsMusicOn(acc) & 0xff) && (g_f.getShouStopBg(ms) & 0xff)) {
    void *one = g_f.createWithInteger(1);
    if (one) {
      g_f.changeAllowBg(ms, one);
      g_f.playUIMain(ms, 0);
      debugPrintf("[audio] music was blocked with the setting on: allowed again, menu music started\n");
    }
  }
}

/* The left stick (any direction, past a dead zone) or the D-pad (eight ways)
 * as a unit vector, y up as the game's own; power 0.4 is CCDirectionControl's
 * speed, the constructor's value. Nothing is sent when nothing is held: the
 * touch D-pad sends nothing after a release either. */
static void ship_drive(u64 b, const float sticks[4]) {
  float x = sticks[0], y = sticks[1];
  const float mag = sqrtf(x * x + y * y);
  if (mag < 0.3f)
    x = y = 0;
  else
    x /= mag, y /= mag;
  const int dx = ((b & HidNpadButton_Right) ? 1 : 0) - ((b & HidNpadButton_Left) ? 1 : 0);
  const int dy = ((b & HidNpadButton_Up) ? 1 : 0) - ((b & HidNpadButton_Down) ? 1 : 0);
  if (dx || dy) {
    x = (float)dx, y = (float)dy;
    if (dx && dy)
      x *= 0.70710678f, y *= 0.70710678f;
  }
  if (x == 0 && y == 0)
    return;
  const float dir[2] = {x, y};
  void *gv = game_view();
  if (gv)
    g_f.onControlUpdate(gv, gv, 0.0f, dir, 0.4f);
}

/* ------------------------------------------------- the stage's HUD buttons */
static u64 btn_mask(int idx) {
  static const u64 k[] = {HidNpadButton_A, HidNpadButton_B, HidNpadButton_X, HidNpadButton_Y, HidNpadButton_L,
                          HidNpadButton_R, HidNpadButton_ZL, HidNpadButton_ZR, 0};
  return idx >= 0 && idx < (int)(sizeof k / sizeof k[0]) ? k[idx] : 0;
}
static const char *btn_name(int idx) {
  static const char *const n[] = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "(none)"};
  return idx >= 0 && idx < (int)(sizeof n / sizeof n[0]) ? n[idx] : "(none)";
}

/* The HUD scene InformationLayer::init added: GUILayerClassicScene (tag 20) or
 * GUILayerSurviveScene (tag 21, Challenge mode). NULL when there is none. */
static void *hud_scene(int *classic) {
  if (!g_f.sharedGame || !g_f.getInformationLayer || !g_f.getChildByTag)
    return NULL;
  void *game = g_f.sharedGame();
  void *info = game ? g_f.getInformationLayer(game) : NULL;
  if (!info)
    return NULL;
  void *s = g_f.getChildByTag(info, 20);
  if (s) {
    *classic = 1;
    return s;
  }
  s = g_f.getChildByTag(info, 21);
  *classic = 0;
  return s;
}

/* The way a touch would find the button: there, shown, enabled, taking touches. */
static int widget_live(void *w) {
  if (!w)
    return 0;
  if (g_f.wVisible && !(g_f.wVisible(w) & 0xff))
    return 0;
  if (g_f.wEnabled && !(g_f.wEnabled(w) & 0xff))
    return 0;
  if (g_f.wTouchEnabled && !(g_f.wTouchEnabled(w) & 0xff))
    return 0;
  return 1;
}

/* Fire, as the game's own fire control (CCManuallyShot, the screen area that
 * fires while touched) does it: InformationLayer::setShoting(true), then a
 * goShot every frame (InformationLayer::buttonAClicked ->
 * Player::goManuallyAttack) until released. The scene's shotBtnClicked(began /
 * ended) schedules / unschedules exactly that goShot; the HUD's shot button
 * itself is hidden in the D-pad mode, so its state is not asked. shotBtnClicked
 * does nothing while the game is paused, so a release is sent again from the
 * next frame in a stage until one is (g_firing). */
static int g_firing;
static void hud_fire(int down) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  void (*shot)(void *, void *, int) = classic ? g_f.cShot : g_f.sShot;
  void *(*get)(void *) = classic ? g_f.cShotBtn : g_f.sShotBtn;
  if (!sc || !shot)
    return;
  void *btn = get ? get(sc) : NULL;
  if (down) {
    void *game = g_f.sharedGame ? g_f.sharedGame() : NULL;
    void *info = game && g_f.getInformationLayer ? g_f.getInformationLayer(game) : NULL;
    if (info && g_f.setShoting)
      g_f.setShoting(info, 1);
    shot(sc, btn, 0);
    g_firing = 1;
  } else {
    shot(sc, btn, 2);
    g_firing = 0;
  }
}

static void hud_special(void) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  void (*fn)(void *, void *) = classic ? g_f.cBisha : g_f.sBisha;
  void *(*get)(void *) = classic ? g_f.cBishaBtn : g_f.sBishaBtn;
  if (!sc || !fn || !get)
    return;
  void *btn = get(sc);
  if (widget_live(btn))
    fn(sc, btn);
}

/* Classic mode's power-up meter (Challenge mode has none). */
static void hud_upgrade(void) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  if (!sc || !classic || !g_f.cAddPoint || !g_f.cAddBtn)
    return;
  void *btn = g_f.cAddBtn(sc);
  if (widget_live(btn))
    g_f.cAddPoint(sc, btn);
}

/* The continue offer after a death: GUILayerReborn, which showRebornLayer
 * adds to the HUD scene. NULL when it is not up. */
static void *reborn_layer(void) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  if (!sc || !g_f.vtReborn || !g_f.getChildren || !g_f.arrCount || !g_f.arrAt)
    return NULL;
  void *arr = g_f.getChildren(sc);
  const unsigned n = arr ? g_f.arrCount(arr) : 0;
  for (unsigned i = 0; i < n && i < 256; i++) {
    void *c = g_f.arrAt(arr, i);
    if (c && *(volatile uintptr_t *)c == g_f.vtReborn)
      return c;
  }
  return NULL;
}

/* ZL: the left box (diamonds); ZR: the right one (the bonus offer, a purchase:
 * answered as paid). Only while its buttons take touches (pressRmb turns them
 * off while it waits; the closing animation is skipped by the same test). */
static void reborn_press(void *rb, int right) {
  if (!rb || !g_f.rbDiamondBtn || !(right ? g_f.rbRmb : g_f.rbDiamond))
    return;
  if (!widget_live(g_f.rbDiamondBtn(rb)))
    return;
  debugPrintf("[input] continue offer: %s\n", right ? "right box (ZR)" : "left box (ZL)");
  if (right)
    g_f.rbRmb(rb, NULL);
  else
    g_f.rbDiamond(rb, NULL);
}

/* The on-screen D-pad (CCDirectionControl), hidden: a child of the
 * CCControlLayer (itself a CCLayer, with the CCManuallyShot fire area) that
 * InformationLayer::addControlLayer adds to the InformationLayer. Hidden only:
 * it still takes touches where it was, and the stick drives the ship through
 * GameView as before. Looked for twice a second in a stage, two levels under
 * the InformationLayer. */
static void *find_vt(void *node, uintptr_t vt, void *skip, int depth) {
  void *arr = g_f.getChildren(node);
  const unsigned n = arr ? g_f.arrCount(arr) : 0;
  for (unsigned i = 0; i < n && i < 512; i++) {
    void *c = g_f.arrAt(arr, i);
    if (!c || c == skip)
      continue;
    if (*(volatile uintptr_t *)c == vt)
      return c;
    if (depth > 0) {
      void *r = find_vt(c, vt, skip, depth - 1);
      if (r)
        return r;
    }
  }
  return NULL;
}

static void dpad_hide(void) {
  static unsigned tick;
  static int said;
  if (!dcr_config()->hide_dpad || !g_f.vtDirection || !g_f.getInformationLayer || !g_f.sharedGame ||
      !g_f.getChildren || !g_f.arrCount || !g_f.arrAt || !g_f.nodeVisible || !g_f.setVisible)
    return;
  if (++tick % 30)
    return;
  void *game = g_f.sharedGame();
  void *info = game ? g_f.getInformationLayer(game) : NULL;
  void *dp = info ? find_vt(info, g_f.vtDirection, NULL, 1) : NULL;
  if (dp && (g_f.nodeVisible(dp) & 0xff)) {
    g_f.setVisible(dp, 0);
    if (!said++)
      debugPrintf("[input] the on-screen D-pad is hidden (config.ini hide_onscreen_dpad)\n");
  }
}

/* Classic mode's Super Equipment boxes (the prop panel, shown after a respawn):
 * useProp1 (left box) and useProp3 (right; there is no prop 2: useProp2 is
 * empty). Neither reads its sender. Up = the panel and the box shown and taking
 * touches. */
static void *prop_btn(void *sc, int right) {
  void *panel = g_f.cPropPanel ? g_f.cPropPanel(sc) : NULL;
  if (panel && g_f.wVisible && !(g_f.wVisible(panel) & 0xff))
    return NULL;
  void *(*get)(void *) = right ? g_f.cPropBtn3 : g_f.cPropBtn1;
  void *btn = get ? get(sc) : NULL;
  return widget_live(btn) ? btn : NULL;
}
static int props_up(void) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  return sc && classic && (prop_btn(sc, 0) || prop_btn(sc, 1));
}
static void prop_use(int right) {
  int classic = 0;
  void *sc = hud_scene(&classic);
  void (*use)(void *, void *) = right ? g_f.cUseProp3 : g_f.cUseProp1;
  if (!sc || !classic || !use)
    return;
  void *btn = prop_btn(sc, right);
  if (!btn)
    return;
  debugPrintf("[input] Super Equipment: %s box\n", right ? "right (ZR)" : "left (ZL)");
  use(sc, btn);
}

/* ------------------------------------------------- the controls overlay */
/* L + R: a dark layer with the controls, drawn by the engine as CCDirector's
 * notification node (after the running scene, in every scene; libgame.so sets
 * none of its own). Kept alive by our retain; the director holds one more while
 * it is shown. Nothing on it takes touches (it is never entered). */
static void *g_help;

static int help_api(void) {
  return g_f.sharedDirector && g_f.getWinSize && g_f.getNotificationNode && g_f.setNotificationNode &&
         g_f.layerColorCreate && g_f.labelCreate && g_f.addChild && g_f.setPosition && g_f.setAnchorPoint &&
         g_f.retain && g_f.release;
}

static void help_hide(void) {
  if (!g_help)
    return;
  void *dir = g_f.sharedDirector();
  if (dir && g_f.getNotificationNode(dir) == g_help)
    g_f.setNotificationNode(dir, NULL);
  g_f.release(g_help);
  g_help = NULL;
}

static void help_show(void) {
  if (g_help || !g_engine_up || !help_api())
    return;
  void *dir = g_f.sharedDirector();
  if (!dir || g_f.getNotificationNode(dir))
    return;
  float ws[2] = {0, 0};
  g_f.getWinSize(ws, dir);
  if (!(ws[0] >= 64 && ws[1] >= 64))
    return;
  const DcrConfig *c = dcr_config();
  const u64 act = btn_mask(c->btn_fire) | btn_mask(c->btn_special) | btn_mask(c->btn_upgrade);
  char tap[48], back[48];
  snprintf(tap, sizeof tap, "%s", (act & HidNpadButton_ZR) ? "" : ";   ZR   tap");
  snprintf(back, sizeof back, "%s", (act & HidNpadButton_B) ? "-   pause" : "B / -   pause");
  char text[1400];
  snprintf(text, sizeof text,
           "CONTROLS                                    L + R   close\n"
           "\n"
           "In a stage\n"
           "   Left stick / D-pad   fly the ship\n"
           "   %s (hold)   fire\n"
           "   %s   special attack\n"
           "   %s   upgrade   (power-up meter, Classic mode)\n"
           "   Right stick   pointer%s\n"
           "   %s\n"
           "   After a death:   ZL / ZR   left / right offer or Super Equipment box\n"
           "\n"
           "Menus\n"
           "   Left stick / D-pad   pointer;   A   tap (hold to drag)\n"
           "   Y   finger stays down until Y again\n"
           "   ZL / ZR   pointer slower / faster\n"
           "   B / -   back\n"
           "\n"
           "+   left stick and D-pad: ship or pointer in a stage\n"
           "Hold + and -   quit the game",
           btn_name(c->btn_fire), btn_name(c->btn_special), btn_name(c->btn_upgrade), tap, back);
  const uint8_t shade[4] = {0, 0, 0, 200};
  void *layer = g_f.layerColorCreate(shade, ws[0], ws[1]);
  if (!layer)
    return;
  g_f.retain(layer); /* create() autoreleased it: ours from here */
  const float dims[2] = {ws[0] * 0.82f, 0.0f};
  void *label = g_f.labelCreate(text, "Helvetica", ws[1] / 30.0f, dims, 0 /* left */);
  if (label) {
    const float mid[2] = {0.5f, 0.5f}, at[2] = {ws[0] * 0.5f, ws[1] * 0.5f};
    g_f.setAnchorPoint(label, mid);
    g_f.setPosition(label, at);
    g_f.addChild(layer, label, 1);
  }
  g_help = layer;
  g_f.setNotificationNode(dir, layer);
}

/* ------------------------------------------------------------- the pad */
/* B and Minus are the Back key (Minus on its release, unless Plus was held
 * with it); the rest drives the ship, the HUD or the pointer (see the top). */
static u64 g_quit_since;

static void pad_poll(void) {
  if (!g_input_ready)
    return;
  padUpdate(&g_pad);
  padUpdate(&g_pad_hh);
  PadState *src = padIsConnected(&g_pad) ? &g_pad : &g_pad_hh;
  float sticks[4] = {0, 0, 0, 0};
  u64 b = (padIsConnected(&g_pad) || padIsConnected(&g_pad_hh)) ? rt_pad_read(src, sticks) : 0;
  const u64 pressed = b & ~g_prev_buttons, released = ~b & g_prev_buttons;
  g_prev_buttons = b;
  const u64 now = armGetSystemTick();
  const DcrConfig *cfg = dcr_config();

  /* Plus and Minus held: close the game (the loop ends, the game is paused and
   * its settings written as for its own Exit) */
  const u64 both = HidNpadButton_Plus | HidNpadButton_Minus;
  if ((b & both) == both) {
    g_plus_combo = g_minus_combo = 1;
    if (!g_quit_since)
      g_quit_since = now;
    else if (armTicksToNs(now - g_quit_since) >= 1500000000ull && !rt_exit_requested()) {
      debugPrintf("[input] + and - held: closing the game\n");
      help_hide();
      rt_request_exit();
    }
  } else
    g_quit_since = 0;

  /* L + R: the controls overlay */
  const u64 lr = HidNpadButton_L | HidNpadButton_R;
  if ((b & lr) == lr && (pressed & lr)) {
    if (g_help)
      help_hide();
    else
      help_show();
  }

  /* on release, and not when Minus was held with it */
  if ((released & HidNpadButton_Plus) && !g_plus_combo) {
    g_force_ptr = !g_force_ptr;
    debugPrintf("[input] left stick and D-pad: %s\n", g_force_ptr ? "pointer" : "ship in a stage");
  }
  if (!(b & HidNpadButton_Plus))
    g_plus_combo = 0;
  /* Plus overrides the current screen only: entering or leaving a stage (or
   * its pause) puts the stick back on the ship. A Plus left on (for the pause
   * menu) kept the stick on the pointer through every later stage. */
  const int stage = in_stage();
  if (stage != g_stage_was) {
    if (g_stage_was >= 0 && g_force_ptr) {
      g_force_ptr = 0;
      debugPrintf("[input] Plus override cleared (%s a stage)\n", stage ? "entered" : "left");
    }
    g_stage_was = stage;
  }
  const int ship = !g_force_ptr && stage;
  if (ship != g_ship_was) {
    g_ship_was = ship;
    debugPrintf("[input] %s\n", ship ? "in a stage: left stick and D-pad fly the ship" : "not in a stage: left stick and D-pad move the pointer");
  }

  /* the continue offer after a death (the game is paused under it) */
  void *rb = g_engine_up && g_f.sharedGame && g_f.getStageController &&
                     g_f.sharedGame() && g_f.getStageController(g_f.sharedGame())
                 ? reborn_layer()
                 : NULL;
  const int props = !rb && g_engine_up && props_up();
  if (rb) {
    if (pressed & HidNpadButton_ZL)
      reborn_press(rb, 0);
    else if (pressed & HidNpadButton_ZR)
      reborn_press(rb, 1);
  } else if (props) {
    if (pressed & HidNpadButton_ZL)
      prop_use(0);
    else if (pressed & HidNpadButton_ZR)
      prop_use(1);
  }

  /* the HUD buttons, in a stage */
  const u64 b_fire = btn_mask(cfg->btn_fire), b_special = btn_mask(cfg->btn_special),
            b_upgrade = btn_mask(cfg->btn_upgrade);
  const u64 act = (ship ? (b_fire | b_special | b_upgrade) : 0) | (rb || props ? HidNpadButton_ZL | HidNpadButton_ZR : 0);
  if (ship)
    dpad_hide();
  if (ship) {
    ship_drive(b, sticks);
    if (b_fire && (b & b_fire) && !g_firing)
      hud_fire(1);
    else if (g_firing && !(b_fire && (b & b_fire)))
      hud_fire(0);
    if (b_special && (pressed & b_special))
      hud_special();
    if (b_upgrade && (pressed & b_upgrade))
      hud_upgrade();
  }

  if (g_n.KeyDown) {
    if ((pressed & HidNpadButton_B) && !(act & HidNpadButton_B))
      g_n.KeyDown(ENV, ACT, AK_BACK);
    if ((released & HidNpadButton_Minus) && !g_minus_combo)
      g_n.KeyDown(ENV, ACT, AK_BACK);
  }
  if (!(b & HidNpadButton_Minus))
    g_minus_combo = 0;

  if (!cfg->pointer)
    return;

  float dt = g_ptr.last_tick ? (float)armTicksToNs(now - g_ptr.last_tick) * 1e-9f : 0.0f;
  g_ptr.last_tick = now;
  if (dt > 0.1f)
    dt = 0.1f;

  /* the stick's y is up, the screen's down; the right stick while the left one flies the ship */
  float vx = ship ? sticks[2] : sticks[0], vy = ship ? -sticks[3] : -sticks[1];
  float mag = sqrtf(vx * vx + vy * vy);
  if (mag < 0.18f)
    vx = vy = 0;
  else { /* past the dead zone: slow near the centre, fast at the rim */
    const float m = mag > 1 ? 1 : mag, k = (m - 0.18f) / 0.82f;
    vx = vx / mag * k * k, vy = vy / mag * k * k;
  }
  if (!ship) {
    if (b & HidNpadButton_Left) vx = -1;
    if (b & HidNpadButton_Right) vx = 1;
    if (b & HidNpadButton_Up) vy = -1;
    if (b & HidNpadButton_Down) vy = 1;
  }
  /* the pointer's finger: A, and Y to keep it down; in a stage ZR (A is Fire
   * there), unless ZR has a HUD button of its own */
  const u64 tap = ship ? (HidNpadButton_ZR & ~act) : (HidNpadButton_A & ~act);
  const u64 lock = ship ? 0 : (HidNpadButton_Y & ~act);
  float speed = (float)g_h * 1.1f; /* pixels a second at full tilt */
  if ((b & HidNpadButton_ZL) && !(act & HidNpadButton_ZL)) speed *= 0.3f;
  if (!ship && (b & HidNpadButton_ZR) && !(act & HidNpadButton_ZR)) speed *= 2.0f;

  const int moving = vx != 0 || vy != 0;
  if (moving || (pressed & (tap | lock))) {
    if (!g_ptr.shown && !g_ptr.down) {
      g_ptr.shown = 1;
      if (g_ptr.x <= 0 && g_ptr.y <= 0)
        g_ptr.x = (float)g_w * 0.5f, g_ptr.y = (float)g_h * 0.5f;
    }
    g_ptr.idle_since = now;
  }
  if (moving) {
    float x = g_ptr.x + vx * speed * dt, y = g_ptr.y + vy * speed * dt;
    x = x < 0 ? 0 : x > (float)(g_w - 1) ? (float)(g_w - 1) : x;
    y = y < 0 ? 0 : y > (float)(g_h - 1) ? (float)(g_h - 1) : y;
    if (x != g_ptr.x || y != g_ptr.y) {
      g_ptr.x = x, g_ptr.y = y;
      if (g_ptr.down) {
        JObj *ids = jni_array('I', 1), *xs = jni_array('F', 1), *ys = jni_array('F', 1);
        ((jint *)ids->a.data)[0] = PTR_FINGER;
        ((jfloat *)xs->a.data)[0] = x;
        ((jfloat *)ys->a.data)[0] = y;
        g_n.TouchesMove(ENV, ACT, ids, xs, ys);
        jni_release(ids), jni_release(xs), jni_release(ys);
      }
    }
  }
  if (pressed & lock) { /* the finger stays down until Y again */
    g_ptr.locked = !g_ptr.locked;
    ptr_touch(g_ptr.locked);
  } else if (!g_ptr.locked) {
    if (pressed & tap)
      ptr_touch(1);
    else if (g_ptr.down && !(b & tap))
      ptr_touch(0); /* also when the finger button changed with the mode */
  }
  /* out of the way after five quiet seconds */
  if (g_ptr.shown && !g_ptr.down && armTicksToNs(now - g_ptr.idle_since) > 5000000000ull)
    g_ptr.shown = 0;
}

/* The pointer, over the finished frame: a small square, drawn with scissored
 * clears so that none of the engine's cached GL state (program, textures,
 * blending, vertex arrays) is touched; what it does change is put back. */
#define GL_SCISSOR_TEST      0x0C11
#define GL_SCISSOR_BOX       0x0C10
#define GL_COLOR_CLEAR_VALUE 0x0C22
#define GL_COLOR_BUFFER_BIT  0x4000
static struct {
  int state; /* 0 not looked up, 1 ready, -1 missing */
  void (*Scissor)(int, int, int, int);
  void (*Enable)(unsigned);
  void (*Disable)(unsigned);
  unsigned char (*IsEnabled)(unsigned);
  void (*GetIntegerv)(unsigned, int *);
  void (*GetFloatv)(unsigned, float *);
  void (*ClearColor)(float, float, float, float);
  void (*Clear)(unsigned);
} g_gl;

static void ptr_box(int cx, int cy, int half, float r, float g, float b) {
  int x0 = cx - half, y0 = cy - half, x1 = cx + half, y1 = cy + half;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > g_w) x1 = g_w;
  if (y1 > g_h) y1 = g_h;
  if (x1 <= x0 || y1 <= y0)
    return;
  g_gl.Scissor(x0, g_h - y1, x1 - x0, y1 - y0); /* GL's origin is the bottom left */
  g_gl.ClearColor(r, g, b, 1.0f);
  g_gl.Clear(GL_COLOR_BUFFER_BIT);
}

static void ptr_draw(void) {
  if (!g_ptr.shown && !g_ptr.down)
    return;
  if (!g_gl.state) {
    g_gl.Scissor = (void *)dcr_gl_lookup("glScissor");
    g_gl.Enable = (void *)dcr_gl_lookup("glEnable");
    g_gl.Disable = (void *)dcr_gl_lookup("glDisable");
    g_gl.IsEnabled = (void *)dcr_gl_lookup("glIsEnabled");
    g_gl.GetIntegerv = (void *)dcr_gl_lookup("glGetIntegerv");
    g_gl.GetFloatv = (void *)dcr_gl_lookup("glGetFloatv");
    g_gl.ClearColor = (void *)dcr_gl_lookup("glClearColor");
    g_gl.Clear = (void *)dcr_gl_lookup("glClear");
    g_gl.state = g_gl.Scissor && g_gl.Enable && g_gl.Disable && g_gl.IsEnabled && g_gl.GetIntegerv &&
                         g_gl.GetFloatv && g_gl.ClearColor && g_gl.Clear
                     ? 1 : -1;
    if (g_gl.state < 0)
      debugPrintf("[input] the pointer cannot be drawn with this renderer (it still works)\n");
  }
  if (g_gl.state < 0)
    return;
  const int was_on = g_gl.IsEnabled(GL_SCISSOR_TEST);
  int box[4] = {0, 0, g_w, g_h};
  float col[4] = {0, 0, 0, 1};
  g_gl.GetIntegerv(GL_SCISSOR_BOX, box);
  g_gl.GetFloatv(GL_COLOR_CLEAR_VALUE, col);
  g_gl.Enable(GL_SCISSOR_TEST);
  const int cx = (int)g_ptr.x, cy = (int)g_ptr.y, u = g_h >= 1080 ? 3 : 2;
  ptr_box(cx, cy, 5 * u, 0, 0, 0);
  if (g_ptr.down)
    ptr_box(cx, cy, 4 * u, 1.0f, 0.8f, 0.1f); /* a finger is down */
  else
    ptr_box(cx, cy, 4 * u, 1, 1, 1);
  ptr_box(cx, cy, u, 0, 0, 0);
  g_gl.Scissor(box[0], box[1], box[2], box[3]);
  g_gl.ClearColor(col[0], col[1], col[2], col[3]);
  if (!was_on)
    g_gl.Disable(GL_SCISSOR_TEST);
}

/* ---------------------------------------------------------------- focus */
void port_focus_lost(void) {
  if (g_engine_up)
    g_n.OnPause(ENV, ACT);
  sl_audio_suspend(1);
}
void port_focus_gained(void) {
  sl_audio_suspend(0);
  if (g_engine_up)
    g_n.OnResume(ENV, ACT);
}
void port_process_frozen(unsigned count) {
  debugPrintf("[game] the process was held (HOME menu or sleep; freeze %u)\n", count);
  port_focus_lost();
  port_focus_gained();
}

/* ------------------------------------------------------------------ EGL */
static int choose_config(void *dpy, void **cfg) {
  static const struct { int depth, stencil; } tries[] = {{24, 8}, {16, 8}, {24, 0}, {16, 0}, {0, 0}};
  for (unsigned t = 0; t < sizeof tries / sizeof tries[0]; t++) {
    const fEGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                             EGL_DEPTH_SIZE, tries[t].depth, EGL_STENCIL_SIZE, tries[t].stencil, EGL_NONE};
    fEGLint n = 0;
    if (b_eglChooseConfig(dpy, attrs, cfg, 1, &n) && n >= 1) {
      debugPrintf("[game] EGL config: RGB8, depth %d, stencil %d\n", tries[t].depth, tries[t].stencil);
      return 0;
    }
  }
  return -1;
}

static void egl_up(void) {
  dcr_window_size(&g_w, &g_h);
  g_dpy = b_eglGetDisplay(NULL);
  fEGLint maj = 0, min = 0;
  if (!g_dpy || !b_eglInitialize(g_dpy, &maj, &min))
    fatal_error("The graphics driver did not start (eglInitialize 0x%x).", (unsigned)b_eglGetError());
  unsigned (*bind_api)(unsigned) = (unsigned (*)(unsigned))dcr_gl_lookup("eglBindAPI");
  if (bind_api)
    bind_api(EGL_OPENGL_ES_API);
  void *cfg = NULL;
  if (choose_config(g_dpy, &cfg))
    fatal_error("No OpenGL ES 2 window configuration (0x%x). See debug.log.", (unsigned)b_eglGetError());
  const fEGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  g_ctx = b_eglCreateContext(g_dpy, cfg, NULL, ctx_attrs);
  g_surf = g_ctx ? b_eglCreateWindowSurface(g_dpy, cfg, nwindowGetDefault(), NULL) : NULL;
  if (!g_ctx || !g_surf || !b_eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx))
    fatal_error("Could not create an OpenGL ES 2 context (0x%x). See debug.log.", (unsigned)b_eglGetError());
  b_eglSwapInterval(g_dpy, 1);
  debugPrintf("[game] EGL %d.%d: OpenGL ES 2 on the window, %dx%d\n", (int)maj, (int)min, g_w, g_h);
}

static void egl_down(void) {
  if (!g_dpy)
    return;
  b_eglMakeCurrent(g_dpy, NULL, NULL, NULL);
  if (g_ctx)
    b_eglDestroyContext(g_dpy, g_ctx);
  if (g_surf)
    b_eglDestroySurface(g_dpy, g_surf);
  b_eglTerminate(g_dpy);
  g_dpy = g_surf = g_ctx = NULL;
}

/* ------------------------------------------------------------------ run */
int sl_game_run(void) {
  egl_up();
  sl_java_init();
  input_init();

  /* System.loadLibrary's second half: JNI_OnLoad (JniHelper keeps the VM) */
  sl_on_load();

  /* Cocos2dxActivity.onCreate */
  if (g_n.SetApkPath)
    g_n.SetApkPath(ENV, ACT, jstr(dcr_apk_path()));
  g_n.SetActivity(ENV, ACT, ACT);
  if (g_n.SetAssetManager)
    g_n.SetAssetManager(ENV, ACT, jni_singleton("android/content/res/AssetManager"));

  /* onSurfaceChanged */
  debugPrintf("[game] nativeInit(%d, %d)\n", g_w, g_h);
  g_n.Init(ENV, ACT, g_w, g_h);
  g_engine_up = 1;
  debugPrintf("[game] the engine is up\n");
  log_flush_ring();

  dcr_watchdog_start();

  u64 last_report = armGetSystemTick();
  /* lag log: per-frame times, reported with the 10 s line */
  u64 prev_frame = 0, r_sum = 0, r_max = 0, f_sum = 0, f_max = 0;
  unsigned f_n = 0, f_over33 = 0, f_over50 = 0;
  int first = 1;
  unsigned long quiet_at = 0;
  while (!sl_quit_requested() && !rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000ll);
      continue;
    }
    pad_poll();
    touch_poll();
    sl_java_tick();
    sound_sync();
    const u64 tr0 = armGetSystemTick();
    g_n.Render(ENV, ACT);
    const u64 tr1 = armGetSystemTick();
    ptr_draw();
    b_eglSwapBuffers(g_dpy, g_surf);
    {
      const u64 tn = armGetSystemTick();
      r_sum += tr1 - tr0;
      if (tr1 - tr0 > r_max)
        r_max = tr1 - tr0;
      if (prev_frame) {
        const u64 ft = tn - prev_frame;
        f_sum += ft;
        f_n++;
        if (ft > f_max)
          f_max = ft;
        if (armTicksToNs(ft) > 33400000ull)
          f_over33++;
        if (armTicksToNs(ft) > 50000000ull)
          f_over50++;
      }
      prev_frame = tn;
    }

    const unsigned long frames = (unsigned long)dcr_gl_frames();
    if (first) {
      first = 0;
      dcr_boost_launch_end();
      debugPrintf("[game] first frame presented\n");
      quiet_at = frames + 180;
    }
    if (quiet_at && frames >= quiet_at) {
      quiet_at = 0;
      log_set_quiet(1);
    }
    const u64 now = armGetSystemTick();
    if (armTicksToNs(now - last_report) >= 10000000000ull) {
      last_report = now;
      debugPrintf("[game] %lu frames, %d Java objects\n", frames, jni_live_objects());
      if (f_n) {
        debugPrintf("[perf] 10s: %u frames, avg frame %.1f ms (max %.1f), nativeRender avg %.1f ms (max %.1f), "
                    "frames >33ms: %u, >50ms: %u\n",
                    f_n, (double)armTicksToNs(f_sum) / f_n / 1e6, (double)armTicksToNs(f_max) / 1e6,
                    (double)armTicksToNs(r_sum) / f_n / 1e6, (double)armTicksToNs(r_max) / 1e6, f_over33, f_over50);
        r_sum = r_max = f_sum = f_max = 0;
        f_n = f_over33 = f_over50 = 0;
      }
      sl_assets_report();
      dcr_boost_report();
      log_flush_ring();
    }
  }

  help_hide();
  debugPrintf("[game] leaving (%s)\n", sl_quit_requested() ? "the game quit" : "closed from the system");
  log_set_quiet(0);
  rt_applet_stop();
  if (rt_focused())
    g_n.OnPause(ENV, ACT);
  sl_java_shutdown();
  sl_audio_shutdown();
  egl_down();
  debugPrintf("[game] closed\n");
  log_flush_ring();
  return 0;
}
