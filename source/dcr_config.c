/* dcr_config.c -- Salamander's settings: config.ini's options, on the runtime's
 * INI engine (runtime/source/rt_cfg.c). Read once at start-up. MIT. */
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

static DcrConfig g_cfg = {.touch = 1, .pointer = 1, .dpad = 1, .btn_fire = 0, .btn_special = 2, .btn_upgrade = 3, .hide_dpad = 1,
                           .res_w = 1280, .res_h = 720, .boost = 1};

const DcrConfig *dcr_config(void) { return &g_cfg; }

static const CfgOpt k_opts[] = {
    {"controls", "touch_screen", "true", "The touch screen plays the game (handheld mode).", CFG_BOOL, NULL,
     &g_cfg.touch},
    {"controls", "controller_pointer", "true",
     "A controller moves a pointer: left stick or D-pad to move, A is a finger on the\n"
     "# screen while held, Y holds it down until Y again, ZL slower, ZR faster. In a\n"
     "# stage the right stick moves it and ZR is the finger. L + R shows the controls.",
     CFG_BOOL, NULL, &g_cfg.pointer},
    {"controls", "controller_dpad", "true",
     "The game starts in its on-screen D-pad control mode and the left stick or D-pad\n"
     "# flies the ship (in a stage); the right stick then moves the pointer. Plus\n"
     "# switches the left stick and D-pad between ship and pointer. Off: the game keeps\n"
     "# its own control setting and a controller only moves the pointer.",
     CFG_BOOL, NULL, &g_cfg.dpad},
    {"controls", "button_fire", "A",
     "In a stage (the ship on the left stick): the fire button, held (one of\n"
     "# " SL_BUTTON_NAMES ").",
     CFG_CHOICE, SL_BUTTON_NAMES, &g_cfg.btn_fire},
    {"controls", "button_special", "X", "In a stage: the special attack button (one of " SL_BUTTON_NAMES ").",
     CFG_CHOICE, SL_BUTTON_NAMES, &g_cfg.btn_special},
    {"controls", "button_upgrade", "Y",
     "In a stage: the power-up meter's upgrade button (Classic mode; one of\n# " SL_BUTTON_NAMES ").",
     CFG_CHOICE, SL_BUTTON_NAMES, &g_cfg.btn_upgrade},
    {"controls", "hide_onscreen_dpad", "true",
     "Hide the game's on-screen D-pad in a stage (it still works: the stick drives it,\n"
     "# and touching where it was still moves the ship).",
     CFG_BOOL, NULL, &g_cfg.hide_dpad},
    CFG_ROW_RESOLUTION("auto",
                       "Rendering resolution: 720, 1080 or auto (1080 if docked when the game\n"
                       "# starts). The Switch scales the result to the screen."),
    CFG_ROW_BOOST("CPU at 1785 MHz while the game starts (until its first picture).", &g_cfg.boost),
    CFG_ROW_GL_SELFTEST(&g_cfg.gl_selftest),
    CFG_ROW_BOOT_LOG("Show the start-up log on screen at every launch. Off: the log appears only\n"
                     "# while something is being set up (first launch, a new APK or NRO).",
                     &g_cfg.boot_log),
    CFG_ROW_LOG_JNI("Write every Java method the game calls to debug.log (for bug reports).", &g_cfg.log_jni),
    {"debug", "log_input", "false", "Write every touch the game receives to debug.log (for bug reports).",
     CFG_BOOL, NULL, &g_cfg.log_input},
};

static void apply(void) {
  const RtConfig *rt = rt_config();
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;
  debugPrintf("[config] %dx%d, touch %s, CPU boost %s\n", g_cfg.res_w, g_cfg.res_h, g_cfg.touch ? "on" : "off",
              g_cfg.boost ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
