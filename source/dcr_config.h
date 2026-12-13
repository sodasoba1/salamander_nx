/* dcr_config.h -- the user's settings, from <game folder>/config.ini (dcr_config.c). */
#ifndef DCR_USER_CONFIG_H
#define DCR_USER_CONFIG_H
typedef struct {
  int touch;       /* [controls] touch_screen */
  int pointer;     /* [controls] controller_pointer */
  int dpad;        /* [controls] controller_dpad */
  int btn_fire;    /* [controls] button_fire: index into SL_BUTTON_NAMES */
  int btn_special; /* [controls] button_special */
  int btn_upgrade; /* [controls] button_upgrade */
  int hide_dpad;   /* [controls] hide_onscreen_dpad */
  int log_input;   /* [debug] log_input */
  int res_w, res_h;/* [display] resolution */
  int boost;       /* [performance] boost_cpu_when_loading */
  int gl_selftest; /* [debug] gl_selftest */
  int boot_log;    /* [debug] boot_log_on_screen */
  int log_jni;     /* [debug] log_java_calls */
} DcrConfig;

/* The choices of the button_* options, in index order (sl_game.c maps them). */
#define SL_BUTTON_NAMES "A,B,X,Y,L,R,ZL,ZR,none"

void dcr_config_load(void);
const DcrConfig *dcr_config(void);
#endif
