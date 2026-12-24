#ifndef LEGOCHESS_HOST_CONFIG_H
#define LEGOCHESS_HOST_CONFIG_H

#include <stddef.h>

#define HOST_CONFIG_PATH_MAX 4096
#define HOST_CONFIG_LANG_MAX 32

/* Values read from the launcher's INI file.  Booleans use -1 for "not set so
 * the command line and environment can decide". */
typedef struct HostConfig {
    char exe[HOST_CONFIG_PATH_MAX];
    char data[HOST_CONFIG_PATH_MAX];
    char language[HOST_CONFIG_LANG_MAX];
    char click_log[HOST_CONFIG_PATH_MAX];
    int have_exe;
    int have_data;
    int have_language;
    int have_click_log;
    int click_assist;
    int opengl;
    int headless;
    int native_midi;
    int window_width;
    int window_height;
    int render_width;                 /* 0x0: render at the window size */
    int render_height;
    int fullscreen;
    int master_volume;               /* 0..100 */
    int music_volume;                /* 0..100 */
    int fmv_volume;                  /* 0..100 */
    int sfx_volume;                  /* 0..100 */
    int mute;
} HostConfig;

void host_config_init(HostConfig *cfg);
/* path must be absolute; relative exe/data/click_log values are resolved
 * against the directory containing it. Returns 0 on success. */
int host_config_load(const char *path, HostConfig *cfg,
                     char *err, size_t err_size);
/* Update the display/audio/feature settings in an existing config file while
 * preserving the paths, host selection, comments and unknown keys.  Missing
 * setting keys are appended.  Pass click_assist or native_midi as -1 to leave
 * their existing lines alone. Returns 0 on success. */
int host_config_save_settings(const char *path, const HostConfig *cfg,
                              char *err, size_t err_size);

#endif
