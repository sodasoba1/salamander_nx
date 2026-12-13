/* config.h -- Salamander's own constants (the runtime's settings are in
 * port_config.h).
 *
 * Salamander (com.flamingo.salamander 2.2.0.0), a Cocos2d-x 2.x game in C++,
 * armeabi: libgame.so is the whole game. The APK is Bangcle-packed: its
 * classes.dex is a loader stub and the real Java is encrypted in
 * assets/bangcle_classes.jar. None of that runs here; sl_java.c answers what
 * libgame.so asks of Cocos2dxHelper, Cocos2dxBitmap and JNIDelegateProxy. MIT.
 */
#ifndef SL_CONFIG_H
#define SL_CONFIG_H
#include "rt_settings.h"

#define SL_LIB_GAME "libgame.so"
#define SL_PACKAGE  PORT_PACKAGE
/* Cocos2dxHelper.getCocos2dxWritablePath on the phone: /data/data/<pkg>/files */
#define SL_FILES_DIR "/data/data/" SL_PACKAGE "/files"

#endif
