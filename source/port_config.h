/* port_config.h -- Salamander's settings for the android32 runtime. MIT. */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#define PORT_TITLE    "Salamander"
#define PORT_NAME     "salamander_nx"
#define PORT_PACKAGE  "com.flamingo.salamander"
#define PORT_BANNER   "salamander_nx: Salamander (Cocos2d-x, armeabi)"
/* libgame.so is 5.3 MB on disk; a larger module is refused by so_load (-3) */
#define PORT_SO_REGION_BYTES (32u * 1024 * 1024)

/* the APK ships lib/armeabi/ (ARMv5TE); Bangcle-packed: its Java is not run */
#define PORT_ABI_DIR  "lib/armeabi/"

#define PORT_APK_DESC "Salamander (com.flamingo.salamander, armeabi)"
#define PORT_APK_ROLES                                                         \
  {.what = "the game",                                                         \
   .need = (const char *const[]){"lib/armeabi/libgame.so", NULL},             \
   .flags = RT_APK_HIGHEST_VERSION}

#define PORT_LAUNCHER_START_NOTE "(the first start unpacks the game's libraries from the APK)"
#define PORT_LAUNCHER_BYLINE     "Switch port; the game by its developers"

#define RT_OPENSLES           1 /* libgame.so references OpenSL ES */
#define RT_BOOST_WATCH_THREAD 1
#define RT_PAD_MAX_PLAYERS    1
/* off: its SVC 0x7E (session limit) is not in the NPDM (run as the exefs.nsp, libnx hints every SVC) and kills the process at startup */
#define RT_SALTYNX            0

#endif
