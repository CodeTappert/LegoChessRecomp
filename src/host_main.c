/*
 * Minimal LEGO Chess host driver.
 *
 * The original 32-bit Windows program is provided as generated C (produced by
 * pcrecomp from the user's own 2.06B executable). pcrecomp's win32hle runtime
 * supplies the Windows API surface and the based 4 GB guest address space.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <limits.h>
#include <unistd.h>
#endif

#include "host.h"
#include "win32hle.h"

static void usage(const char *prog) {
    fprintf(stderr,
            "usage: %s --exe <Lego Chess.exe> --data <game-data-dir> [--headless]\n",
            prog);
}

#ifndef _WIN32
static int absolute_path(const char *path, char *out, size_t out_size) {
    char resolved[PATH_MAX];
    if (!realpath(path, resolved)) {
        fprintf(stderr, "[host] cannot resolve %s: %s\n", path, strerror(errno));
        return 1;
    }
    if (strlen(resolved) >= out_size) {
        fprintf(stderr, "[host] path is too long: %s\n", resolved);
        return 1;
    }
    strcpy(out, resolved);
    return 0;
}
#else
static int absolute_path(const char *path, char *out, size_t out_size) {
    if (!_fullpath(out, path, out_size)) {
        fprintf(stderr, "[host] cannot resolve %s\n", path);
        return 1;
    }
    for (char *p = out; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
    return 0;
}
#endif

int main(int argc, char **argv) {
    const char *exe = NULL;
    const char *data = NULL;
    int headless = 0;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--exe") && i + 1 < argc) {
            exe = argv[++i];
        } else if (!strcmp(argv[i], "--data") && i + 1 < argc) {
            data = argv[++i];
        } else if (!strcmp(argv[i], "--headless")) {
            headless = 1;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "[host] unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }
    if (!exe || !data) {
        usage(argv[0]);
        return 2;
    }

    char exe_abs[4096];
    char data_abs[4096];
    if (absolute_path(exe, exe_abs, sizeof exe_abs) ||
        absolute_path(data, data_abs, sizeof data_abs)) {
        return 2;
    }

#ifdef _WIN32
    if (_chdir(data_abs) != 0) {
#else
    if (chdir(data_abs) != 0) {
#endif
        fprintf(stderr, "[host] cannot enter data directory %s: %s\n",
                data_abs, strerror(errno));
        return 2;
    }

    char cmdline[4096 + 3];
    if (strlen(exe_abs) + 3 >= sizeof cmdline) {
        fprintf(stderr, "[host] executable path is too long\n");
        return 2;
    }
    snprintf(cmdline, sizeof cmdline, "\"%s\"", exe_abs);

    hle_set_drive('C', data_abs);
    hle_set_command_line(cmdline);
    recomp_host_init();

    fprintf(stderr, "[host] image: %s\n[host] data:  %s\n", exe_abs, data_abs);
    if (hle_screen_open("LEGO Chess", 0, headless) != 0) {
        fprintf(stderr, "[host] cannot open the host screen\n");
        return 2;
    }

    if (recomp_host_boot_permissive(exe_abs) != 0) {
        fprintf(stderr, "[host] image boot failed\n");
        return 2;
    }
    fprintf(stderr, "[host] entry 0x%08X\n", recomp_host_entry());

    uint32_t result = recomp_host_run();
    fprintf(stderr, "[host] entry returned 0x%08X\n", result);
    return 0;
}
