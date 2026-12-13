# salamander_nx notes

Status: builds (wrapper .nsp and launcher .nro) and runs on hardware; a full
game has been completed on it. Sound: see "Sound switches" below.

- The APK is Bangcle-packed (classes.dex = loader stub; real Java encrypted in
  assets/bangcle_classes.jar). The port does not run any of it: libgame.so is the
  plain Cocos2d-x 2.x engine and the whole game (C++, no Lua scripts in the
  APK); sl_java.c answers its JNI calls.
- Checked against the library: all 266 imports bound (tools/imports_needed.txt);
  every native the port calls is exported; the manifest is landscape; the
  assets are plain PNG / MP3 / CSV / JSON.
- Sound (sl_audio.c): Cocos2dxHelper's music and effects calls, the APK's MP3s
  decoded by minimp3 and mixed on the runtime's audout pump. Tested on a PC
  with a stand-in decoder only.
- Text (sl_text.c): Cocos2dxBitmap.createTextBitmapShadowStroke with the
  console's fonts (pl) and stb_truetype. The bytes handed to
  nativeInitBitmapDC are R, G, B, A premultiplied (disassembled: the engine
  swaps twice, back to the same order). Layout tested on a PC with a stand-in
  font only.
- `sh tools/get_deps.sh` fetches minimp3.h and stb_truetype.h into source/.
  Without them the build works, silent and with empty labels.
- Purchases (JNIProxy_goPurchase): there is no store; each one is answered as
  paid, {"result":"1"} to JNIDelegateProxy.purchaseCallback half a second
  later (1 paid, 2 failed, 3 timed out: GUILayerDialogActivate::showPayResult).
- UserDefault: <game folder>/userdefault.txt, written 1.5 s after a change and
  on exit.
- The save (gold, progress, Setting): <game folder>/data/files/flamingo, written by
  Account::saveData. A plist XXTEA-encrypted by the game itself (cocos2d-x
  xxtea_encrypt, key "flamingoinc"; not Bangcle, which only wraps the Java). The
  APK's assets/Account is the same format and is the new-game template (Setting:
  music 1, effect 1, autoShot 1, autoAdd 1, operateType 1).
- Sound switches: Account loads Setting/music and /effect (bytes +0x28e, +0x28f);
  MainSound blocks music / effects with its own bytes (+0x1c, +0x1d), set only by
  NotificationChangeAllowBg / ...Effect (posted from Account by
  GUILayerClassicScene / GUILayerSurviveScene::updateBtnVisited). Boot ended up
  blocked with the save saying on; sl_game.c sound_sync re-allows them outside a
  stage (from frame 300, twice a second) and logs when it does. Not run on hardware.
- Controller: a pointer (left stick / D-pad; A = finger, Y = finger held, ZL
  slow, ZR fast; Minus / B = Back), drawn with scissored clears. The game has
  several touch control modes of its own (CCJoystick, CCDragControl,
  CCDirectionControl, CCManuallyShot).
- Controller in a stage (disassembled from libgame.so, NOT run on hardware):
  CCControlLayer::setControlLayer(mode % 4): 0 drag, 1 joystick, 2 D-pad (CCDirectionControl),
  3 drag. StageController::loadConfig ends in setMode(setting - 1); sl_loader.c turns the
  `mov r7, r0` (the setting) at libgame.so 0x1bb360 into `movs r7, #3` (byte-checked first);
  patching only the setMode argument crashed loadConfig on a drag (1) setting, whose r7 == 1
  branch calls the drag control that the D-pad layer never builds.
  CCDirectionControl::timerUpdate calls GameView::onControlUpdate(sender, 0, dir, speed 0.4)
  every frame while touched and nothing after release; Player::move (modes 1/2) moves by
  dir * power. sl_game.c calls the same function from the stick / D-pad. "In a stage" =
  Game::getStageController() != NULL and byte game+0x11c == 0 (what Game::processJoypadEvent
  tests): unverified, hence the Plus toggle.
- Not done: the console's language (getCurrentLanguage answers "en"); shadow
  blur; the ancillary SDK libs (libcasdkjni, libcmcc_*, libidentifyapp) are
  not loaded, libgame.so does not link them.
- Needs: docker, libnx32 (../libnx32/prefix), portlibs32 (Mesa:
  tools/get_portlibs.sh).
- Crash at a stage start (fixed, not run on hardware): sl_game.c called
  GameView::sharedGameView() whenever the stick was held "in a stage"; it creates
  the view and runs GameView::init, which reads StageDescription's GameConfig
  ("NearLayerShicha") while the stage is still loading: NULL CCDictionary,
  objectForKey(this = NULL). The pad now reads the singleton (load base +
  0x513d04, byte-checked in sl_loader.c) and does nothing until the game has
  made it; GameView::purgeGameView clears it at the stage's end.
- HUD buttons (disassembled, NOT run on hardware): InformationLayer::init adds
  GUILayerClassicScene (tag 20) or GUILayerSurviveScene (tag 21); Game +0x104 is
  the InformationLayer. Fire = shotBtnClicked(sender, 0 began / 2 ended): it
  schedules goShot (InformationLayer::buttonAClicked -> Player::goManuallyAttack)
  every frame until ended. Special = bishaBtnClicked(bishaBtn). Upgrade =
  addPointBtnClicked(addBtn) -> InformationLayer::buttonCClicked (posts
  ServicePlayerUpgrade; initWidgets gives the addBtn that selector). A button is
  pressed only while UIWidget isVisible / isEnabled / isTouchEnabled, as a touch.
- Controls overlay (L + R): a CCLayerColor + CCLabelTTF set as CCDirector's
  notification node (+0xa8, drawn after the scene by drawScene; libgame.so never
  sets one). Hold Plus and Minus 1.5 s: rt_request_exit(), the same shutdown as
  the game's own Exit.
- Text fitting (sl_text.c fit_text): a boxed label whose lines overflow is drawn
  smaller (to 0.5); a translate.tsv label is kept to the game's own text's
  width (+15%) or one extra line. Each shrunk string is logged once.
- Fire, second try: the HUD's shot button is hidden in the D-pad mode (initWidgets
  sets it invisible, touch off), so gating on it blocked A. The touch fire control
  is CCManuallyShot: ccTouchBegan -> InformationLayer::setShoting(true) (vtable
  +0x200) and goShot each frame -> InformationLayer::buttonAClicked. A now does
  setShoting(true) + the scene's shotBtnClicked(began/ended), which schedules the
  same goShot.
- Continue offer after a death: GUILayerReborn, added (no tag) to the HUD scene
  by showRebornLayer; found among its children by vtable (_ZTV14GUILayerReborn +
  8). ZL = pressDiamond, ZR = pressRmb (sender unused by both), only while
  getDiamondButton takes touches (pressRmb turns both off while it waits).
- On-screen D-pad hidden: CCDirectionControl (vtable match), a child of the
  CCControlLayer that InformationLayer::addControlLayer adds to the
  InformationLayer (addChild z 9); setVisible(false) twice a second in a stage.
  (First try searched under ActionLayer::getPlayer()'s parent: wrong, the node
  passed to CCControlLayer::create is the Player, not a parent.) Touches still
  reach it.
- Super Equipment boxes after a respawn (Classic): the prop panel,
  GUILayerClassicScene::useProp1 / useProp3 (useProp2 is empty; sender unused),
  ZL / ZR while the panel and that button are visible and taking touches.
- Sound off at every start (disassembled, NOT run on hardware): HelloWorldUI::initData
  compares FLUserSystem::getConfig("FLAG_SOUND") with "1"; otherwise it calls
  MainSound::changeAllowBg / changeAllowEffect("0") and turns music and effects off in
  the Account. Nothing sets FLAG_SOUND here (the phone's Java would). sl_loader.c turns
  the `bne` at libgame.so 0x25091e (0xd100) into a nop (byte-checked): the "1" path.
- Plus (stick on the pointer) is cleared whenever "in a stage" changes; left on, it kept
  the stick on the pointer through later stages (hardware log: Challenge mode).
