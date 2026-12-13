/* sl_main.c -- Salamander's part of the boot: the runtime's main()
 * (runtime/source/main.c) does the rest and calls these.
 *
 * First launch (runtime/source/dcr_setup.c): libgame.so out of lib/armeabi/ and
 * classes.txt. The APK's dex is Bangcle's stub, so classes.txt lacks the
 * game's real Java classes; port_load adds the ones libgame.so looks up
 * (FindClass would refuse them otherwise). MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "rt_boot.h"
#include "sl.h"
#include "util.h"

static const char *const k_libs[] = {SL_LIB_GAME};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .libs_what = "Unpacking the game's library",
    .apk_requirement = "This port needs Salamander (com.flamingo.salamander) for\n"
                       "32-bit ARM (armeabi): use the APK of your own copy.",
    .libs_p0 = 200,
    .libs_p1 = 800,
    .classes_p0 = 800,
    .classes_p1 = 950,
};

/* The classes libgame.so asks for through JNI (strings in its .rodata). */
static const char *const k_extra_classes[] = {
    "com/flamingo/flplatform/util/JNIDelegateProxy", "com/mustime/lib/NativeHelper",
    "org/cocos2dx/lib/Cocos2dxBitmap",               "org/cocos2dx/lib/Cocos2dxETCLoader",
    "org/cocos2dx/lib/Cocos2dxGLSurfaceView",        "org/cocos2dx/lib/Cocos2dxHelper",
    "org/cocos2dx/lib/Cocos2dxLocalStorage",         "org/cocos2dx/lib/Cocos2dxRenderer",
};

/* Append the names classes.txt lacks (once; the file is read sorted). */
static void add_classes(void) {
  char path[512];
  rt_root_path(path, sizeof path, "classes.txt");
  char *blob = NULL;
  long sz = 0;
  FILE *f = fopen(path, "rb");
  if (f) {
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    blob = malloc((size_t)sz + 1);
    if (blob && fread(blob, 1, (size_t)sz, f) == (size_t)sz)
      blob[sz] = 0;
    else
      sz = 0;
    fclose(f);
  }
  f = fopen(path, "ab");
  if (!f) {
    free(blob);
    return;
  }
  for (unsigned i = 0; i < sizeof k_extra_classes / sizeof k_extra_classes[0]; i++) {
    char line[160];
    snprintf(line, sizeof line, "\n%s\n", k_extra_classes[i]);
    if (blob && sz && strstr(blob, line + 1))
      continue;
    fprintf(f, "%s\n", k_extra_classes[i]);
  }
  fclose(f);
  free(blob);
}

int port_load(const char *apk) {
  dcr_setup_from_apk(apk);
  add_classes();
  if (sl_load_engine() != 0)
    fatal_error("Could not load the game engine from %s/" SL_LIB_GAME ".\n\n"
                "It is unpacked from the APK (lib/armeabi/) on launch: delete\n" SL_LIB_GAME
                " and .setup there to unpack it again. See debug.log.",
                dcr_game_root());
  return 0;
}

void port_run(void) {
  sl_run_constructors();
  sl_game_run();
}

const char *port_apk_help(void) {
  return "Copy the APK of your own Salamander (com.flamingo.salamander,\n"
         "armeabi) into /switch/" PORT_NAME ". Any file name ending in .apk works.";
}
