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
        "unknown_future_toggle=9\r\n",
        fp);
    fclose(fp);

    HostConfig cfg;
    host_config_init(&cfg);
    char err[512];
    int failed = check(cfg.click_assist == -1 && cfg.opengl == -1 &&
                           cfg.headless == -1 && cfg.native_midi == -1,
                       "init defaults");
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
