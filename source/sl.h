/* sl.h -- the Salamander side of the port: what stands in for the game's
 * Java (Cocos2dxActivity and its GLSurfaceView renderer), and the engine's
 * natives. The signatures are Cocos2d-x 2.x's standard JNI glue; libgame.so
 * exports them as Java_org_cocos2dx_lib_*. NOT yet verified against the
 * library's code: a wrong one shows as a crash in debug.log. MIT. */
#ifndef SL_H
#define SL_H
#include <stddef.h>
#include <stdint.h>
#include "jni.h"

typedef struct {
  void (*Init)(void *env, void *obj, jint w, jint h);               /* Cocos2dxRenderer.nativeInit */
  void (*Render)(void *env, void *obj);                             /* nativeRender: one frame */
  void (*OnPause)(void *env, void *obj);
  void (*OnResume)(void *env, void *obj);
  void (*TouchesBegin)(void *env, void *obj, jint id, jfloat x, jfloat y);
  void (*TouchesEnd)(void *env, void *obj, jint id, jfloat x, jfloat y);
  void (*TouchesMove)(void *env, void *obj, void *ids, void *xs, void *ys);
  void (*TouchesCancel)(void *env, void *obj, void *ids, void *xs, void *ys);
  jint (*KeyDown)(void *env, void *obj, jint code);                 /* boolean */
  void (*SetApkPath)(void *env, void *obj, void *jstr);             /* Cocos2dxHelper.nativeSetApkPath */
  void (*SetActivity)(void *env, void *obj, void *activity);        /* Cocos2dxHelper.setActivityInstance */
  void (*SetAssetManager)(void *env, void *obj, void *mgr);         /* NativeHelper.nativeSetAssetManager */
  jint (*JNI_OnLoad)(void *vm, void *reserved);
  /* Cocos2dxBitmap.nativeInitBitmapDC(width, height, byte[] pixels): the text
   * picture. Disassembled: it copies width*height*4 bytes, then turns every
   * 32-bit word right by 24 bits; CCImage then swaps them back
   * (swapAlphaChannel), so the bytes are the phone's own: R, G, B, A,
   * premultiplied. */
  void (*InitBitmapDC)(void *env, void *obj, jint w, jint h, void *pixels);
  /* JNIDelegateProxy.purchaseCallback(String json): {"result":"1"} is a paid
   * purchase (2 failed, 3 timed out), read by GUILayerDialogActivate::showPayResult. */
  void (*PurchaseCallback)(void *env, void *cls, void *json);
} SlNatives;

extern SlNatives g_n;

/* libgame.so's own C++ entry points, found by mangled name, so that a
 * controller can drive the game's on-screen D-pad control mode the way the
 * widget itself does: CCDirectionControl::timerUpdate calls
 * GameView::onControlUpdate(sender, angle, CCPoint dir, power) every frame
 * while the D-pad is touched, and the game moves the ship from that alone.
 * Disassembled, not run: see NOTES.md. Any field may be NULL. */
typedef struct {
  void *(*sharedGame)(void);                       /* Game::sharedGame() */
  void *(*getStageController)(void *game);         /* Game::getStageController(): game + 0xec */
  void *(*sharedGameView)(void);                   /* GameView::sharedGameView(): only its address is used (it makes the view) */
  /* softfp: angle in r2, a CCPoint (not trivially copyable) by reference in
   * r3, power on the stack. */
  void (*onControlUpdate)(void *gameView, void *sender, float angle, const float *dir, float power);
  /* Sound switches (sl_game.c sound_sync). Account keeps the saved Setting
   * (music byte +0x28e, effect +0x28f); MainSound blocks music / effects with
   * its own bytes (+0x1c, +0x1d), set only by the NotificationChangeAllow*
   * observers (changeAllowBg / changeAllowEffect: CCString "1" allows). */
  void *(*sharedResLoader)(void);                  /* GUILayerResourceLoader::sharedGUILayerResourceLoader() */
  void *(*getAccount)(void *loader);               /* GUILayerResourceLoader::getAccount(): loader + 0x18 */
  int (*getIsMusicOn)(void *account);              /* bool */
  int (*getIsEffectOn)(void *account);             /* bool */
  void *(*shareMainSound)(void);                   /* MainSound::shareMainSound() (creates it) */
  int (*getShouStopBg)(void *ms);                  /* bool */
  int (*getShouStopEffect)(void *ms);              /* bool */
  void (*changeAllowBg)(void *ms, void *ccstring);
  void (*changeAllowEffect)(void *ms, void *ccstring);
  void (*playUIMain)(void *ms, int preloadOnly);   /* the menu music, if allowed and nothing plays */
  void *(*createWithInteger)(int v);               /* cocos2d::CCString::createWithInteger (autoreleased) */

  /* GameView's singleton, read without making it (sl_loader.c checks the
   * bytes first; NULL when it could not): GameView::sharedGameView() creates
   * the view and runs GameView::init, which reads the stage's GameConfig, so
   * calling it while a stage is still loading crashes (NULL CCDictionary,
   * "NearLayerShicha"). */
  void *volatile *gameViewSlot;

  /* The stage's HUD (sl_game.c hud_*): InformationLayer::init adds
   * GUILayerClassicScene (tag 20) or GUILayerSurviveScene (tag 21) to the
   * InformationLayer at Game + 0x104. Their own button handlers are called
   * with their own button as the sender, as a touch on it would. */
  void *(*getInformationLayer)(void *game);        /* Game::getInformationLayer() */
  void *(*getChildByTag)(void *node, int tag);     /* CCNode::getChildByTag(int) */
  void (*cShot)(void *scene, void *sender, int type); /* GUILayerClassicScene::shotBtnClicked: 0 began, 2 ended */
  void (*cBisha)(void *scene, void *sender);       /* ...::bishaBtnClicked (the special attack) */
  void (*cAddPoint)(void *scene, void *sender);    /* ...::addPointBtnClicked (the power-up meter) */
  void *(*cShotBtn)(void *scene);
  void *(*cBishaBtn)(void *scene);
  void *(*cAddBtn)(void *scene);
  void (*sShot)(void *scene, void *sender, int type); /* GUILayerSurviveScene (Challenge mode) */
  void (*sBisha)(void *scene, void *sender);
  void *(*sShotBtn)(void *scene);
  void *(*sBishaBtn)(void *scene);
  int (*wTouchEnabled)(void *widget);              /* UIWidget::isTouchEnabled (bool) */
  int (*wVisible)(void *widget);                   /* UIWidget::isVisible (bool) */
  int (*wEnabled)(void *widget);                   /* UIWidget::isEnabled (bool) */

  /* The controls overlay (sl_game.c help_*): a CCLayerColor with a
   * CCLabelTTF, set as CCDirector's notification node, which drawScene visits
   * after the running scene (libgame.so never sets one itself). softfp:
   * floats in core registers; CCSize / CCPoint / ccColor4B by reference;
   * getWinSize returns its CCSize through r0. */
  void *(*sharedDirector)(void);
  void (*getWinSize)(float out[2], void *director);
  void *(*getNotificationNode)(void *director);
  void (*setNotificationNode)(void *director, void *node);
  void *(*layerColorCreate)(const uint8_t rgba[4], float w, float h);
  void *(*labelCreate)(const char *text, const char *font, float size, const float dims[2], int halign);
  void (*addChild)(void *parent, void *child, int z); /* CCNode::addChild(CCNode*, int) */
  void (*setPosition)(void *node, const float xy[2]);
  void (*setAnchorPoint)(void *node, const float xy[2]);
  void (*retain)(void *obj);
  void (*release)(void *obj);

  /* Fire as CCManuallyShot's touch does it: InformationLayer::setShoting(true),
   * then the scene's shotBtnClicked (the HUD's own shot button is hidden in the
   * D-pad mode, so it is not asked for). */
  void (*setShoting)(void *info, int on);

  /* Node trees: CCNode::getChildren (a CCArray, or NULL), CCArray::count /
   * objectAtIndex, CCNode::getParent, CCNode::isVisible / setVisible. A node's
   * class is told by its first word: its vtable (the _ZTV symbol + 8). */
  void *(*getChildren)(void *node);
  unsigned (*arrCount)(void *arr);
  void *(*arrAt)(void *arr, unsigned i);
  void *(*getParent)(void *node);
  int (*nodeVisible)(void *node);
  void (*setVisible)(void *node, int on);
  void *(*getActionLayer)(void *gameView);         /* GameView::getActionLayer() */
  uintptr_t vtDirection;                           /* CCDirectionControl: the on-screen D-pad */
  uintptr_t vtReborn;                              /* GUILayerReborn: the continue offer after a death */

  /* GUILayerReborn's two offers (neither reads its sender): pressDiamond (the
   * left box, diamonds) and pressRmb (the right box, a purchase: answered as
   * paid here). pressRmb disables both buttons while it waits; the diamond
   * button's state stands for both. */
  void (*rbDiamond)(void *reborn, void *sender);
  void (*rbRmb)(void *reborn, void *sender);
  void *(*rbDiamondBtn)(void *reborn);

  /* GUILayerClassicScene's Super Equipment boxes (the prop panel) */
  void (*cUseProp1)(void *scene, void *sender);
  void (*cUseProp3)(void *scene, void *sender);
  void *(*cPropBtn1)(void *scene);
  void *(*cPropBtn3)(void *scene);
  void *(*cPropPanel)(void *scene);
} SlGameFns;
extern SlGameFns g_f;

int sl_load_engine(void);      /* stage, relocate, resolve, map libgame.so; 0 on success */
void sl_run_constructors(void);
void sl_on_load(void);         /* JNI_OnLoad */

extern JObj *g_activity;       /* stand-in for the Cocos2dxActivity */
void sl_java_init(void);
int sl_quit_requested(void);
void sl_java_tick(void);       /* once a frame, on the game's thread: late answers, saving */
void sl_java_shutdown(void);   /* saves what is not saved yet */

/* sl_audio.c: Cocos2dxHelper's music and sound effects (MP3s out of the APK) */
/* its handlers, for sl_java.c's table */
JNI_H_DECL(sl_au_playMusic);
JNI_H_DECL(sl_au_stopMusic);
JNI_H_DECL(sl_au_pauseMusic);
JNI_H_DECL(sl_au_resumeMusic);
JNI_H_DECL(sl_au_rewindMusic);
JNI_H_DECL(sl_au_isMusicPlaying);
JNI_H_DECL(sl_au_preloadEffect);
JNI_H_DECL(sl_au_playEffect);
JNI_H_DECL(sl_au_stopEffect);
JNI_H_DECL(sl_au_pauseEffect);
JNI_H_DECL(sl_au_resumeEffect);
JNI_H_DECL(sl_au_stopAll);
JNI_H_DECL(sl_au_pauseAll);
JNI_H_DECL(sl_au_resumeAll);
JNI_H_DECL(sl_au_unloadEffect);
JNI_H_DECL(sl_au_end);
JNI_H_DECL(sl_au_getMusicVol);
JNI_H_DECL(sl_au_setMusicVol);
JNI_H_DECL(sl_au_getFxVol);
JNI_H_DECL(sl_au_setFxVol);
void sl_audio_suspend(int on); /* the game lost / regained the screen */
void sl_audio_shutdown(void);
/* sl_text.c: Cocos2dxBitmap (text drawn with the console's own fonts) */
JNI_H_DECL(sl_tx_createTextBitmap);
JNI_H_DECL(sl_tx_fontSizeForHeight);

int sl_game_run(void);

/* assets/<name> out of the APK: malloc'd (sl_asset_free), NULL if absent */
uint8_t *sl_asset_load(const char *name, size_t *len);
void sl_asset_free(void *p);
int sl_asset_exists(const char *name);
void sl_assets_report(void); /* asset timing counters -> debug.log, then reset */
/* each name ending in suffix in the APK's assets/, with its size; cb returns 0 to stop */
void sl_asset_each(const char *suffix, int (*cb)(const char *name, size_t size, void *u), void *u);
/* an override CSV and the APK's copy of it: English fields matched to Chinese (sl_text.c) */
void sl_text_pair_override(const char *entry, const uint8_t *ov, size_t ovn, const uint8_t *apk, size_t apkn);
#endif
