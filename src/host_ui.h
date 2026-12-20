#ifndef LEGOCHESS_HOST_UI_H
#define LEGOCHESS_HOST_UI_H

#include "host_config.h"

/* Install the in-game F1 settings overlay.  Must be called after SDL video is
 * open and the OpenGL display is ready. */
void host_ui_setup_overlay(const HostConfig *cfg, const char *config_path);

/* Draw the overlay into the current (window) OpenGL target. */
void host_ui_overlay_draw_gl(void);

/* Run the settings launcher and spawn the game host on Play.  cfg contains the
 * effective settings; config_path and self_path are absolute paths. Returns 0
 * after a successful spawn or shutdown, nonzero on an error. */
int host_ui_launcher(const HostConfig *cfg, const char *config_path,
                     const char *self_path);

#endif
