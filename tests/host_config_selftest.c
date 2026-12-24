#include "host_config.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define getcwd _getcwd
#else
#include <unistd.h>
#endif

static int check(int condition, const char *message) {
    if (!condition) fprintf(stderr, "host_config_selftest: FAIL: %s\n", message);
    return condition ? 0 : 1;
}

int main(void) {
    char cwd[HOST_CONFIG_PATH_MAX];
    char path[HOST_CONFIG_PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
        fprintf(stderr, "host_config_selftest: cannot get cwd\n");
        return 1;
    }
    if (snprintf(path, sizeof path, "%s/host_config_selftest.ini", cwd) >=
        (int)sizeof path) {
        fprintf(stderr, "host_config_selftest: path too long\n");
        return 1;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "host_config_selftest: cannot write config\n");
        return 1;
    }
    fputs(
        "# comment\r\n"
        "[LEGO Chess]\r\n"
        "exe=game/Lego Chess.exe\r\n"
        "data=game\r\n"
        "language=EN\r\n"
        "click_assist=1\r\n"
        "opengl=on\r\n"
        "headless=no\r\n"
        "native_midi=1\r\n"
        "click_log=logs/click.log\r\n"
        "window_width=1600\r\n"
        "window_height=1200\r\n"
        "render_width=1920\r\n"
        "render_height=1440\r\n"
        "fullscreen=yes\r\n"
        "master_volume=35\r\n"
        "music_volume=70\r\n"
        "fmv_volume=60\r\n"
        "sfx_volume=80\r\n"
        "mute=on\r\n"
        "host_windows=build/host-x64-base/legochess_recomp.exe\r\n"
        "unknown_future_toggle=9\r\n",
        fp);
    fclose(fp);

    HostConfig cfg;
    host_config_init(&cfg);
    char err[512];
    int failed = check(cfg.click_assist == -1 && cfg.opengl == -1 &&
                           cfg.headless == -1 && cfg.native_midi == -1,
                       "init defaults");
    failed |= check(cfg.window_width == 1280 && cfg.window_height == 960 &&
                        cfg.render_width == 0 && cfg.render_height == 0 &&
                        cfg.fullscreen == 0 && cfg.master_volume == 100 &&
                        cfg.music_volume == 100 && cfg.fmv_volume == 100 &&
                        cfg.sfx_volume == 100 && cfg.mute == 0,
                    "display/audio defaults");
    int rc = host_config_load(path, &cfg, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "host_config_selftest: load failed: %s\n", err);
        remove(path);
        return 1;
    }

    failed |= check(cfg.have_exe && strstr(cfg.exe, "Lego Chess.exe") != NULL &&
                        strstr(cfg.exe, "game/") != NULL,
                    "exe path resolved");
    failed |= check(cfg.have_data && strstr(cfg.data, "game") != NULL,
                    "data path resolved");
    failed |= check(cfg.have_language && !strcmp(cfg.language, "en"),
                    "language normalized");
    failed |= check(cfg.click_assist == 1, "click_assist");
    failed |= check(cfg.opengl == 1 && cfg.headless == 0, "booleans");
    failed |= check(cfg.native_midi == 1, "native_midi");
    failed |= check(cfg.have_click_log &&
                        strstr(cfg.click_log, "logs") != NULL,
                    "click_log path resolved");
    failed |= check(cfg.window_width == 1600 && cfg.window_height == 1200 &&
                        cfg.render_width == 1920 && cfg.render_height == 1440 &&
                        cfg.fullscreen == 1 && cfg.master_volume == 35 &&
                        cfg.music_volume == 70 && cfg.fmv_volume == 60 &&
                        cfg.sfx_volume == 80 && cfg.mute == 1,
                    "display/audio/render settings loaded");

    HostConfig saved = cfg;
    saved.window_width = 1024;
    saved.window_height = 768;
    saved.render_width = 1280;
    saved.render_height = 960;
    saved.fullscreen = 0;
    saved.master_volume = 55;
    saved.music_volume = 85;
    saved.fmv_volume = 75;
    saved.sfx_volume = 65;
    saved.mute = 0;
    saved.click_assist = 0;
    saved.native_midi = 0;
    failed |= check(host_config_save_settings(path, &saved, err,
                                              sizeof err) == 0,
                    "settings save");
    HostConfig reloaded;
    host_config_init(&reloaded);
    failed |= check(host_config_load(path, &reloaded, err, sizeof err) == 0,
                    "settings reload");
    failed |= check(reloaded.window_width == 1024 &&
                        reloaded.window_height == 768 &&
                        reloaded.render_width == 1280 &&
                        reloaded.render_height == 960 &&
                        reloaded.fullscreen == 0 &&
                        reloaded.master_volume == 55 &&
                        reloaded.music_volume == 85 &&
                        reloaded.fmv_volume == 75 &&
                        reloaded.sfx_volume == 65 &&
                        reloaded.mute == 0 &&
                        reloaded.click_assist == 0 &&
                        reloaded.native_midi == 0,
                    "saved settings round-trip");
    failed |= check(reloaded.have_exe && reloaded.have_data &&
                        strstr(reloaded.exe, "Lego Chess.exe") != NULL &&
                        !strcmp(reloaded.language, "en"),
                    "save preserved game paths/language");
    FILE *check_file = fopen(path, "rb");
    if (check_file) {
        char text[8192];
        size_t n = fread(text, 1, sizeof text - 1, check_file);
        text[n] = '\0';
        fclose(check_file);
        failed |= check(strstr(text, "host_windows=") != NULL &&
                            strstr(text, "unknown_future_toggle=9") != NULL,
                        "save preserved launcher keys");
    } else {
        failed |= check(0, "reopen saved config");
    }

    fp = fopen(path, "wb");
    if (fp) {
        fputs("render_width=1280\n", fp);
        fclose(fp);
        HostConfig bad;
        host_config_init(&bad);
        failed |= check(host_config_load(path, &bad, err, sizeof err) != 0,
                        "unpaired render resolution rejected");
    }
    fp = fopen(path, "wb");
    if (fp) {
        fputs("music_volume=101\n", fp);
        fclose(fp);
        HostConfig bad;
        host_config_init(&bad);
        failed |= check(host_config_load(path, &bad, err, sizeof err) != 0,
                        "out-of-range music volume rejected");
    }
    fp = fopen(path, "wb");
    if (fp) {
        fputs("this line has no equals sign\n", fp);
        fclose(fp);
        HostConfig bad;
        host_config_init(&bad);
        failed |= check(host_config_load(path, &bad, err, sizeof err) != 0,
                        "malformed line rejected");
    }
    remove(path);
    return failed ? 1 : 0;
}
