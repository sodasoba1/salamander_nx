<p align="center"><img src="gameiconandro.png" alt="Salamander" width="114"></p>

# salamander_nx

A Nintendo Switch port of **Salamander** (Android package `com.flamingo.salamander`), a Cocos2d-x shoot-'em-up. It runs the game's own 32-bit ARM native library on the Switch, on top of the [android32](https://github.com/aks796/android32) runtime.

This repository ships **no game code, no APK and no original game assets**. You supply your own copy of the APK. The release zip adds an English text table (`translate.tsv`) and a set of edited asset replacements (`override/`), described below.

## Status

Runs on real Switch hardware and is playable start to finish: a full game has been completed on it. It installs as a home-menu icon titled "Salamander" (Salamander HD NX).

The game starts muted. Open its settings menu and switch Music and Sound Effects on.

## The game

Salamander is an Android game built on Cocos2d-x 2.x. The APK (`armeabi`, ARMv5TE) is Bangcle-packed: its Java is encrypted and the real game lives in `lib/armeabi/libgame.so`, which is plain C++ on the Cocos2d-x engine. The game's assets (PNG, MP3, CSV, JSON) are plain files the engine reads directly from the APK.

The game's menus are in Chinese. The port can show English through two optional mechanisms, `translate.tsv` (text) and `override/` (replacement files); see [Translation](#translation-translatetsv-and-override).

## How it runs on the Switch

The Switch has no Android, so the port plays the part of the Java side and runs the game's native code directly:

1. **Setup.** On first launch the runtime finds your APK in the game folder (any file ending in `.apk`), unpacks `libgame.so` from `lib/armeabi/` and builds a class list. This is a one-time step with a progress bar.
2. **Loader.** android32 maps `libgame.so` into a 32-bit Switch process, binds its 266 imports (bionic C library, JNI, OpenGL ES, OpenSL ES, Android NDK calls) and runs its constructors.
3. **No Java.** Because the real Java is encrypted and never runs, `source/sl_java.c` answers the JNI calls the engine makes, and `source/sl_game.c` replaces `Cocos2dxActivity` and its GL renderer: it creates the EGL surface, calls `nativeInit` and `nativeRender` once per frame, and feeds input.
4. **Graphics.** OpenGL ES 2 through EGL on Mesa's nouveau driver (mesa32).
5. **Assets.** `source/sl_assets.c` serves the engine's asset requests straight out of your APK's zip directory.
6. **Sound.** `source/sl_audio.c` answers the music/effect calls, decodes the APK's MP3s with minimp3 and mixes them onto the Switch audio output.
7. **Text.** `source/sl_text.c` renders labels with the console's system fonts and stb_truetype, and hands the bitmap back to the engine.
8. **Purchases.** There is no store on the Switch. Every purchase request is answered as paid.
9. **Saves.** Settings are stored in `userdefault.txt` in the game folder, written shortly after a change and on exit.

### Controls

In a stage the game runs in its on-screen D-pad control mode and the left stick or D-pad flies the ship; the HUD's Fire, special attack and upgrade buttons are on buttons too. Everywhere else the controller moves an on-screen pointer (the game is a touch game). Press L + R at any time to see the controls on screen.

| Input | In a stage | Elsewhere |
| --- | --- | --- |
| Left stick / D-pad | Fly the ship | Move the pointer |
| Right stick | Move the pointer | Move the pointer |
| A (hold) | Fire | Finger down while held (move to drag) |
| X | Special attack | - |
| Y | Upgrade (power-up meter, Classic mode) | Finger down until Y is pressed again |
| ZR | Pointer finger (tap); after a death, the continue screen's right (bonus) offer or the right Super Equipment box | Fast pointer |
| ZL | Slow pointer; after a death, the continue screen's left offer or the left Super Equipment box | Slow pointer |
| B | Back (pauses) | Back |
| Minus | Back, on release | Back, on release |
| Plus | Switch the left stick and D-pad between ship and pointer | same |
| L + R | Show / hide the controls | same |
| Hold Plus and Minus (1.5 s) | Close the game | same |

Fire, special and upgrade can be moved to other buttons in `config.ini` (`[controls]` `button_fire`, `button_special`, `button_upgrade`: one of A, B, X, Y, L, R, ZL, ZR, none). The game's on-screen D-pad is hidden in a stage (`hide_onscreen_dpad`); the stick still drives it.

## Install

1. Download `salamander_nx.zip` from the [Releases](../../releases) page (or from a workflow run's artifacts).
2. Unzip it at the root of the SD card. You get:

```
sd:/switch/salamander_nx/
    salamander_nx.nro      launcher
    translate.tsv          English text table (optional)
    override/              replacement assets (optional)
        assets/...
```

3. Copy your own Salamander APK (`com.flamingo.salamander`, `armeabi`) into `sd:/switch/salamander_nx/`. Any file ending in `.apk` works. The APK is not included.
4. Start it from sphaira (with hbl32 support) or, if you built the ExeFS version, from the launcher NRO, which installs it onto a sphaira forwarder icon.
5. The first start unpacks the game's library from the APK. If that step fails, delete the unpacked library and `.setup` in the game folder to redo it.

Files the port writes to the game folder: `config.ini`, `userdefault.txt`, `debug.log`, `crash.log`.

## Translation: translate.tsv and override

Both live in the game folder, `sd:/switch/salamander_nx/`, next to the APK. Both are optional; without them the game is shown as it ships (Chinese). Delete either to turn it off.

### translate.tsv

`sd:/switch/salamander_nx/translate.tsv` is a tab-separated table of text replacements, applied when the game draws a text label.

- Column 1: the Chinese text. Column 2: the English text. Further columns (source file, tag) are ignored.
- Every occurrence of the Chinese text inside a label is replaced, longest match first, so labels built from several pieces are covered.
- `\n`, `\t` and `\\` are escapes for newline, tab and backslash. Lines starting with `#` and rows with an empty English column are skipped.
- It is read once, at the first label drawn: restart the game after editing it.
- English text that is wider than the Chinese it replaces is drawn smaller to fit (down to half size). Each shrunk string is logged in `debug.log`.

### override/

`sd:/switch/salamander_nx/override/` holds loose files that win over the APK's own entry of the same path, so a translated asset only has to be dropped in. The folder layout mirrors the APK: `override/assets/button_009.png` replaces `assets/button_009.png` inside the APK. This is used for text that is baked into images or stored in CSV tables, which `translate.tsv` cannot reach. Files are read as they are requested; the APK is never modified.

The copies in this repository's `override/` folder are edited versions of files from the APK, supplied for the English patch.

## Download

Every push runs the **Build NRO** workflow (`.github/workflows/build-nro.yml`). It builds the launcher NRO and packs `salamander_nx.zip` (the SD card layout above, without the APK), which is attached to the run as an artifact, and to a release when a `v*` tag is pushed. Run it by hand from the Actions tab (workflow_dispatch).

## Building

Needs Docker, [libnx32](https://github.com/aks796/libnx32) next to this folder (or `DCR_LIBNX32` pointing at it), and `devkitpro/devkita64` for the launcher.

```sh
git submodule update --init      # android32 at runtime/
sh tools/get_deps.sh             # minimp3.h and stb_truetype.h into source/
sh tools/get_portlibs.sh         # AArch32 Mesa into portlibs32/
./build.sh                       # salamander_nx.nsp (32-bit ExeFS)
(cd launcher && ./build.sh)      # launcher NRO
sh tools/package.sh              # salamander_nx.zip (SD card layout)
```

Without `get_deps.sh` the port still builds, but with no sound and empty text labels.

## What was changed for the Switch

The game is unmodified on disk; everything below happens at run time, in the port or in the android32 runtime it sits on.

- **32-bit runtime.** The game's native code is ARMv5TE, so it runs in a 32-bit process on the Switch (android32 and libnx32) instead of being recompiled.
- **No Java.** The game's Java is encrypted and not run. `source/sl_java.c` answers its JNI calls and `source/sl_game.c` stands in for the activity and GL renderer (EGL surface, per-frame render, input).
- **Assets from the APK.** `source/sl_assets.c` reads the engine's asset requests straight from your APK, with `override/` taking priority.
- **Sound.** `source/sl_audio.c` decodes the APK's MP3s with minimp3 and mixes them on the Switch audio output. The game's own boot code turns sound off because the Android side never sets its sound flag; `source/sl_loader.c` patches that branch (byte-checked first) and `sl_game.c` re-allows music and effects outside a stage.
- **Text.** `source/sl_text.c` draws labels with the console's system fonts and stb_truetype, applies `translate.tsv`, and shrinks text that no longer fits.
- **Controller.** The game is a touch game. Outside stages a controller-driven pointer acts as the finger. In a stage the port switches the game to its own on-screen D-pad control mode (patched in `sl_loader.c`), hides that D-pad, and feeds the stick / D-pad into it. Fire, special, upgrade, the continue offers and the Super Equipment boxes are mapped to buttons (see Controls).
- **Purchases.** There is no store, so every purchase request is answered as paid.
- **Launcher.** `launcher/` builds an AArch64 NRO that installs the 32-bit port onto a sphaira forwarder icon (`PORT_NAME salamander_nx`, title "Salamander").
- **English patch.** `translate.tsv` and `override/` (above).
- **Build and CI.** Docker AArch32 toolchain build, `tools/get_deps.sh` / `tools/get_portlibs.sh` for dependencies, `tools/package.sh` and the GitHub Actions workflow for the release zip.

More detail, including what was found by disassembly, is in `NOTES.md`.

## Known gaps

- The console language is not read; the game is always told `en`. Menus are Chinese unless `translate.tsv` and `override/` cover them.
- Text shadow blur is not implemented.
- The SDK libraries bundled in the APK (`libcasdkjni`, `libcmcc_*`, `libidentifyapp`) are not loaded; `libgame.so` does not link them.
- The controller flies the ship through the game's virtual D-pad mode (`controller_dpad` in `config.ini`). Found by disassembly, not yet tested on a Switch. If the left stick moves the pointer in a stage, or the ship in a menu, press Plus.
- The Fire / special / upgrade buttons, the controls overlay (L + R) and the close combo were found by disassembly and are not yet tested on a Switch.
- Text that does not fit its label is drawn smaller (down to half size; see `debug.log`, `[text] drawn at`). With `translate.tsv`, English text is kept near the width the Chinese text had.

## Credits

This port exists because of these projects:

- **[android32](https://github.com/aks796/android32)** (aks796, MIT): the shared 32-bit Android runtime this port is built on: loader, bionic, JNI, NDK shims, EGL/GLES, launcher.
- **[libnx32](https://github.com/aks796/libnx32)** (aks796): libnx for AArch32 with the fixes 32-bit programs need on a real Switch.
- **[mesa32](https://github.com/aks796/mesa32)** (aks796) and **[Mesa](https://www.mesa3d.org/)**: OpenGL ES on the Switch GPU (nouveau, with devkitPro's Switch patches).
- **[vita2hos](https://github.com/xerpi/vita2hos)** (xerpi): the AArch32 port of libnx that libnx32 derives from, and the toolchain container used to build.
- **Andy Nguyen (TheOfficialFloW) and fgsfds**: the `.so` loader that android32's loader derives from.
- **[libnx](https://github.com/switchbrew/libnx)** (switchbrew authors) and **[devkitPro](https://devkitpro.org/)**: the Switch SDK and toolchains.
- **[sphaira](https://github.com/ITotalJustice/sphaira)** and its hbl32 loader: the homebrew menu and 32-bit NRO loader the port is launched from.
- **[minimp3](https://github.com/lieff/minimp3)** (lieff, CC0): MP3 decoding.
- **[stb_truetype](https://github.com/nothings/stb)** (Sean Barrett, public domain / MIT): font rasterizing.
- **[miniz](https://github.com/richgel999/miniz)** (shipped with libnx32): reading the APK's zip.
- **TranslateNX** (SertAy): used to read the Chinese menus while testing, before `translate.tsv` existed.
- **[Cocos2d-x](https://cocos2d-x.org/)**: the engine the game is built on.

Salamander and its assets belong to their developers and publishers. This project is not affiliated with them.

## License

The port's own source is MIT. Third-party code keeps its own license; see the projects above.
