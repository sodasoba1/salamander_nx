/* sl_loader.c -- loading libgame.so (Cocos2d-x 2.x, the whole game).
 *
 * Its DT_NEEDED are system libraries only (libGLESv2, liblog, libz, libc,
 * libm, libstdc++, libdl), served by the shims. The natives are exported by
 * name (Java_org_cocos2dx_lib_*); it also has a JNI_OnLoad, which JniHelper
 * needs (it keeps the JavaVM). MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "codespace.h"
#include "config.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "error.h"
#include "imports.h"
#include "sl.h"
#include "so_util.h"
#include "util.h"

static so_module g_mod;
SlNatives g_n;
SlGameFns g_f;

static const struct {
  const char *sym;
  size_t off;
  int required;
} k_natives[] = {
#define NAT(sym, field, req) {sym, offsetof(SlNatives, field), req}
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeInit", Init, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeRender", Render, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeOnPause", OnPause, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeOnResume", OnResume, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeTouchesBegin", TouchesBegin, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeTouchesEnd", TouchesEnd, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeTouchesMove", TouchesMove, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeTouchesCancel", TouchesCancel, 0),
    NAT("Java_org_cocos2dx_lib_Cocos2dxRenderer_nativeKeyDown", KeyDown, 0),
    NAT("Java_org_cocos2dx_lib_Cocos2dxHelper_nativeSetApkPath", SetApkPath, 0),
    NAT("Java_org_cocos2dx_lib_Cocos2dxHelper_setActivityInstance", SetActivity, 1),
    NAT("Java_com_mustime_lib_NativeHelper_nativeSetAssetManager", SetAssetManager, 0),
    NAT("JNI_OnLoad", JNI_OnLoad, 1),
    NAT("Java_org_cocos2dx_lib_Cocos2dxBitmap_nativeInitBitmapDC", InitBitmapDC, 0),
    NAT("Java_com_flamingo_flplatform_util_JNIDelegateProxy_purchaseCallback", PurchaseCallback, 0),
#undef NAT
};

/* StageController::loadConfig reads the control setting into r7 (1 drag,
 * 2 joystick, 3 D-pad, 4 drag again), calls CCControlLayer::setMode(r7 - 1)
 * (0 drag, 1 joystick, 2 D-pad: CCControlLayer::setControlLayer) and then, only
 * when r7 == 1, calls into the drag control. Patching only the setMode argument
 * left r7 == 1 on a save set to drag: the D-pad layer was built, the drag control
 * was NULL and loadConfig faulted at +0xba (closing the settings panel posts
 * NotificationChangeSetting, which reruns loadConfig). So the setting itself is
 * forced: "mov r7, r0" (0x4607) at this offset of this exact libgame.so becomes
 * "movs r7, #3" (0x2703): setMode(2) and the drag-only branch skipped. Nothing
 * else is touched, and nothing is patched if the bytes are not the ones read
 * from the disassembly. */
#define LG_LOADCONFIG_SETTING 0x1bb360u

static void patch_dpad_mode(const char *path) {
  if (!dcr_config()->dpad)
    return;
  const uint8_t was[2] = {0x07, 0x46}, now[2] = {0x03, 0x27};
  uint8_t cur[2] = {0, 0};
  FILE *f = fopen(path, "rb");
  const int ok = f && !fseek(f, LG_LOADCONFIG_SETTING, SEEK_SET) && fread(cur, 1, 2, f) == 2;
  if (f)
    fclose(f);
  if (!ok || memcmp(cur, was, 2)) {
    debugPrintf("[input] D-pad mode not forced: %s is not the libgame.so this was written for\n", SL_LIB_GAME);
    return;
  }
  if (so_patch_code((void *)((uintptr_t)g_mod.load_virtbase + LG_LOADCONFIG_SETTING), now, 2) < 0) {
    debugPrintf("[input] D-pad mode not forced: the code could not be patched\n");
    return;
  }
  debugPrintf("[input] the game's D-pad control mode is forced at every stage start\n");
}

/* HelloWorldUI::initData (the logo screen) asks FLUserSystem::getConfig("FLAG_SOUND")
 * and, unless it is "1", blocks music and effects in MainSound and turns them
 * off in the Account (the save): the carrier SDK's "play with sound?" answer,
 * which the phone's Java sets and nothing sets here (FLUserSystem::init gives
 * FLAG_GIFT / FLAG_MORE_GAME defaults, not FLAG_SOUND). So the sound was off
 * at every start until the settings switch was turned on again. Its
 * "cmp r4, #0; bne <block>" (0xd100) at this offset becomes a nop (0xbf00): the
 * game's own "FLAG_SOUND is 1" path, which blocks a sound only where the
 * Account says it is off. Byte-checked like the D-pad patch. */
#define LG_INITDATA_SOUNDFLAG 0x25091eu

static void patch_sound_flag(const char *path) {
  const uint8_t was[2] = {0x00, 0xd1}, now[2] = {0x00, 0xbf};
  uint8_t cur[2] = {0, 0};
  FILE *f = fopen(path, "rb");
  const int ok = f && !fseek(f, LG_INITDATA_SOUNDFLAG, SEEK_SET) && fread(cur, 1, 2, f) == 2;
  if (f)
    fclose(f);
  if (!ok || memcmp(cur, was, 2)) {
    debugPrintf("[audio] sound flag not patched: %s is not the libgame.so this was written for\n", SL_LIB_GAME);
    return;
  }
  if (so_patch_code((void *)((uintptr_t)g_mod.load_virtbase + LG_INITDATA_SOUNDFLAG), now, 2) < 0) {
    debugPrintf("[audio] sound flag not patched: the code could not be patched\n");
    return;
  }
  debugPrintf("[audio] FLAG_SOUND check patched: sound follows the save's settings from the start\n");
}

static void find_game_fns(void) {
#define FN(field, sym) *(uintptr_t *)&g_f.field = so_try_find_addr_rx(&g_mod, sym)
  FN(sharedGame, "_ZN4Game10sharedGameEv");
  FN(getStageController, "_ZN4Game18getStageControllerEv");
  FN(sharedGameView, "_ZN8GameView14sharedGameViewEv");
  FN(onControlUpdate, "_ZN8GameView15onControlUpdateEPN7cocos2d6CCNodeEfNS0_7CCPointEf");
  FN(sharedResLoader, "_ZN22GUILayerResourceLoader28sharedGUILayerResourceLoaderEv");
  FN(getAccount, "_ZN22GUILayerResourceLoader10getAccountEv");
  FN(getIsMusicOn, "_ZN7Account12getIsMusicOnEv");
  FN(getIsEffectOn, "_ZN7Account13getIsEffectOnEv");
  FN(shareMainSound, "_ZN9MainSound14shareMainSoundEv");
  FN(getShouStopBg, "_ZNK9MainSound13getShouStopBgEv");
  FN(getShouStopEffect, "_ZNK9MainSound17getShouStopEffectEv");
  FN(changeAllowBg, "_ZN9MainSound13changeAllowBgEPN7cocos2d8CCStringE");
  FN(changeAllowEffect, "_ZN9MainSound17changeAllowEffectEPN7cocos2d8CCStringE");
  FN(playUIMain, "_ZN9MainSound10playUIMainEb");
  FN(createWithInteger, "_ZN7cocos2d8CCString17createWithIntegerEi");
  FN(getInformationLayer, "_ZN4Game19getInformationLayerEv");
  FN(getChildByTag, "_ZN7cocos2d6CCNode13getChildByTagEi");
  FN(cShot, "_ZN20GUILayerClassicScene14shotBtnClickedEPN7cocos2d8CCObjectENS0_9extension14TouchEventTypeE");
  FN(cBisha, "_ZN20GUILayerClassicScene15bishaBtnClickedEPN7cocos2d8CCObjectE");
  FN(cAddPoint, "_ZN20GUILayerClassicScene18addPointBtnClickedEPN7cocos2d8CCObjectE");
  FN(cShotBtn, "_ZNK20GUILayerClassicScene10getShotBtnEv");
  FN(cBishaBtn, "_ZNK20GUILayerClassicScene11getBishaBtnEv");
  FN(cAddBtn, "_ZNK20GUILayerClassicScene9getAddBtnEv");
  FN(sShot, "_ZN20GUILayerSurviveScene14shotBtnClickedEPN7cocos2d8CCObjectENS0_9extension14TouchEventTypeE");
  FN(sBisha, "_ZN20GUILayerSurviveScene15bishaBtnClickedEPN7cocos2d8CCObjectE");
  FN(sShotBtn, "_ZNK20GUILayerSurviveScene10getShotBtnEv");
  FN(sBishaBtn, "_ZNK20GUILayerSurviveScene11getBishaBtnEv");
  FN(wTouchEnabled, "_ZNK7cocos2d9extension8UIWidget14isTouchEnabledEv");
  FN(wVisible, "_ZNK7cocos2d9extension8UIWidget9isVisibleEv");
  FN(wEnabled, "_ZNK7cocos2d9extension8UIWidget9isEnabledEv");
  FN(sharedDirector, "_ZN7cocos2d10CCDirector14sharedDirectorEv");
  FN(getWinSize, "_ZN7cocos2d10CCDirector10getWinSizeEv");
  FN(getNotificationNode, "_ZN7cocos2d10CCDirector19getNotificationNodeEv");
  FN(setNotificationNode, "_ZN7cocos2d10CCDirector19setNotificationNodeEPNS_6CCNodeE");
  FN(layerColorCreate, "_ZN7cocos2d12CCLayerColor6createERKNS_10_ccColor4BEff");
  FN(labelCreate, "_ZN7cocos2d10CCLabelTTF6createEPKcS2_fRKNS_6CCSizeENS_15CCTextAlignmentE");
  FN(addChild, "_ZN7cocos2d6CCNode8addChildEPS0_i");
  FN(setPosition, "_ZN7cocos2d6CCNode11setPositionERKNS_7CCPointE");
  FN(setAnchorPoint, "_ZN7cocos2d6CCNode14setAnchorPointERKNS_7CCPointE");
  FN(retain, "_ZN7cocos2d8CCObject6retainEv");
  FN(release, "_ZN7cocos2d8CCObject7releaseEv");
  FN(setShoting, "_ZN16InformationLayer10setShotingEb");
  FN(getChildren, "_ZN7cocos2d6CCNode11getChildrenEv");
  FN(arrCount, "_ZNK7cocos2d7CCArray5countEv");
  FN(arrAt, "_ZN7cocos2d7CCArray13objectAtIndexEj");
  FN(getParent, "_ZN7cocos2d6CCNode9getParentEv");
  FN(nodeVisible, "_ZN7cocos2d6CCNode9isVisibleEv");
  FN(setVisible, "_ZN7cocos2d6CCNode10setVisibleEb");
  FN(getActionLayer, "_ZN8GameView14getActionLayerEv");
  FN(rbDiamond, "_ZN14GUILayerReborn12pressDiamondEPN7cocos2d8CCObjectE");
  FN(rbRmb, "_ZN14GUILayerReborn8pressRmbEPN7cocos2d8CCObjectE");
  FN(rbDiamondBtn, "_ZNK14GUILayerReborn16getDiamondButtonEv");
  FN(cUseProp1, "_ZN20GUILayerClassicScene8useProp1EPN7cocos2d8CCObjectE");
  FN(cUseProp3, "_ZN20GUILayerClassicScene8useProp3EPN7cocos2d8CCObjectE");
  FN(cPropBtn1, "_ZNK20GUILayerClassicScene11getPropBtn1Ev");
  FN(cPropBtn3, "_ZNK20GUILayerClassicScene11getPropBtn3Ev");
  FN(cPropPanel, "_ZNK20GUILayerClassicScene12getPropPanelEv");
#undef FN
  /* vtables (data): what an object of the class holds in its first word */
  uintptr_t vt = so_try_find_addr_rx(&g_mod, "_ZTV18CCDirectionControl");
  g_f.vtDirection = vt ? vt + 8 : 0;
  vt = so_try_find_addr_rx(&g_mod, "_ZTV14GUILayerReborn");
  g_f.vtReborn = vt ? vt + 8 : 0;
}

/* GameView::sharedGameView() (this libgame.so, disassembled):
 *   1f3f34 push {r4,r5,r7,lr}; ldr r0,=lit; add r0,pc; ldr r5,=0x310c;
 *   adds r0,r5,r0; ldr r0,[r0,#4]; cmp r0,#0; bne <return it>; ...new...
 * The instance is at load base + 0x513d04 (.bss: GOT 0x510bf4 + 0x310c + 4), written
 * there before GameView::init runs and cleared by GameView::purgeGameView. The
 * controller reads it instead of calling sharedGameView (sl.h). Only taken when
 * the function is where, and holds what, this was read from. */
#define LG_SHAREDGAMEVIEW 0x1f3f34u
#define LG_GAMEVIEW_SLOT  0x513d04u

static void find_gameview_slot(void) {
  static const uint8_t want[12] = {0xb0, 0xb5, 0x24, 0x48, 0x78, 0x44, 0x24, 0x4d, 0x28, 0x18, 0x40, 0x68};
  const uintptr_t base = (uintptr_t)g_mod.load_virtbase;
  const uintptr_t fn = (uintptr_t)g_f.sharedGameView & ~(uintptr_t)1;
  if (fn && fn - base == LG_SHAREDGAMEVIEW && !memcmp((const void *)fn, want, sizeof want) &&
      LG_GAMEVIEW_SLOT + 4 <= (uintptr_t)g_mod.load_size) {
    g_f.gameViewSlot = (void *volatile *)(base + LG_GAMEVIEW_SLOT);
    return;
  }
  g_f.gameViewSlot = NULL;
  debugPrintf("[input] GameView not found where expected: the stick and the HUD buttons stay off in a stage\n");
}

int sl_load_engine(void) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), SL_LIB_GAME);
  int rc = so_load(&g_mod, path, NULL, PORT_SO_REGION_BYTES);
  if (rc < 0) {
    debugPrintf("[boot] so_load(%s) failed rc=%d (%s)\n", path, rc,
                rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                : rc == -2 ? "out of memory"
                : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                : rc == -4 ? "too many program headers" : "?");
    return -1;
  }
  so_relocate(&g_mod);
  int missing = so_resolve(&g_mod, dcr_imports, dcr_imports_count, 1);
  debugPrintf("[boot] %s %u KB  staged %p -> %p  (%d unresolved imports)\n", g_mod.base_name,
              (unsigned)(g_mod.load_size >> 10), g_mod.load_base, g_mod.load_virtbase, missing);
  so_fix_kuser_helpers(&g_mod);
  so_finalize(&g_mod);
  so_flush_caches(&g_mod);

  int bad = 0;
  for (unsigned i = 0; i < sizeof k_natives / sizeof k_natives[0]; i++) {
    uintptr_t a = so_try_find_addr_rx(&g_mod, k_natives[i].sym);
    memcpy((uint8_t *)&g_n + k_natives[i].off, &a, sizeof a);
    if (!a) {
      debugPrintf("[boot] %s %s\n", k_natives[i].required ? "MISSING" : "no", k_natives[i].sym);
      bad += k_natives[i].required;
    }
  }
  if (bad) {
    debugPrintf("[boot] %s is not the Salamander engine this port knows\n", SL_LIB_GAME);
    return -2;
  }
  find_game_fns();
  find_gameview_slot();
  patch_dpad_mode(path);
  patch_sound_flag(path);
  debugPrintf("[boot] engine: Salamander, mapped at %p\n", g_mod.load_virtbase);
  return 0;
}

/* Android runs a library's constructors inside System.loadLibrary. */
void sl_run_constructors(void) {
  so_execute_init_array(&g_mod);
  debugPrintf("[boot] %s constructors done\n", SL_LIB_GAME);
}

/* ...and then calls JNI_OnLoad (JniHelper keeps the JavaVM there). */
void sl_on_load(void) {
  jint v = g_n.JNI_OnLoad(g_jni_vm, NULL);
  debugPrintf("[boot] JNI_OnLoad -> 0x%x\n", (unsigned)v);
}
