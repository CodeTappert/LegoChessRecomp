/*
 * Minimal LEGO Chess host driver.
 *
 * The original 32-bit Windows program is provided as generated C (produced by
 * pcrecomp from the user's own 2.06B executable). pcrecomp's win32hle runtime
 * supplies the Windows API surface and the based 4 GB guest address space.
 */

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "host.h"
#include "host_config.h"
#include "host_ui.h"
#include "midi_host.h"
#include "pe_loader.h"
#include "renderer_gl.h"
#include "win32hle.h"
#include <SDL.h>

extern const win32hle_shim win32hle_extra[];
void hle_extra_set_system_language(uint16_t langid);
void hle_extra_set_click_assist(int enabled);
void hle_extra_set_engine_entry(uint32_t entry);

#define MAX_PRELOADS 8

static int language_langid(const char *name, uint16_t *out) {
    /* Accept the primary subtag of common Windows locale names as well as the
     * English language names used by the setup manifest. */
    char tag[16];
    size_t n = 0;
    while (name[n] && name[n] != '-' && name[n] != '_' &&
           n + 1 < sizeof tag) {
        tag[n] = (char)tolower((unsigned char)name[n]);
        ++n;
    }
    tag[n] = '\0';
    if (!strcmp(tag, "en") || !strcmp(tag, "eng") || !strcmp(tag, "english")) {
        *out = 0x0409u;
        return 0;
    }
    if (!strcmp(tag, "de") || !strcmp(tag, "ger") || !strcmp(tag, "deu") ||
        !strcmp(tag, "german") || !strcmp(tag, "deutsch")) {
        *out = 0x0407u;
        return 0;
    }
    if (!strcmp(tag, "it") || !strcmp(tag, "ita") ||
        !strcmp(tag, "italian") || !strcmp(tag, "italiano")) {
        *out = 0x0410u;
        return 0;
    }
    return -1;
}

/* setup writes extracted.json into the game data directory. Read game_build.code
 * from it when the user did not force a language on the command line. */
static int detect_manifest_language(const char *data_dir, uint16_t *out) {
    char path[4096];
    if (snprintf(path, sizeof path, "%s/extracted.json", data_dir) >= (int)sizeof path)
        return 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    long size;
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) <= 0 ||
        size > 16 * 1024 * 1024 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return 0;
    }
    char *text = (char *)malloc((size_t)size + 1);
    if (!text) {
        fclose(fp);
        return 0;
    }
    size_t got = fread(text, 1, (size_t)size, fp);
    fclose(fp);
    text[got] = '\0';
    int found = 0;
    char *build = strstr(text, "\"game_build\"");
    char *code = build ? strstr(build, "\"code\"") : NULL;
    if (code) {
        char *p = strchr(code + 6, ':');
        if (p) {
            ++p;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
            if (*p == '"') {
                ++p;
                char tag[16];
                size_t n = 0;
                while (*p && *p != '"' && n + 1 < sizeof tag) tag[n++] = *p++;
                tag[n] = '\0';
                uint16_t detected = 0;
                if (language_langid(tag, &detected) == 0) {
                    *out = detected;
                    found = 1;
                }
            }
        }
    }
    free(text);
    return found;
}

static int parse_int_arg(const char *text, int minimum, int maximum, int *out) {
    char *end = NULL;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (!text[0] || *end || errno || value < minimum || value > maximum)
        return 1;
    *out = (int)value;
    return 0;
}

static void usage(const char *prog) {
    fprintf(stderr,
            "usage: %s --exe <Lego Chess.exe> --data <game-data-dir> [--headless]\n"
            "       [--preload <lifted-module.dll>]...\n"
            "       [--config <file>] [--launcher]  open the GUI settings launcher\n"
            "       [--check]  validate config and game paths, then exit\n"
            "       [--opengl] [--language en|de|it | --langid <LANGID>]\n"
            "       [--width <pixels>] [--height <pixels>] [--fullscreen|--windowed]\n"
            "       [--render-width <pixels>] [--render-height <pixels>] (0 = match window)\n"
            "       [--volume <0..100>] [--music-volume <0..100>] [--fmv-volume <0..100>] [--sfx-volume <0..100>]\n"
            "       [--mute|--unmute]\n"
            "       [--click-assist|--no-click-assist]  piece-body selection assist (default off)\n"
            "       [--native-midi|--no-native-midi]  use a native WinMM MIDI device for music\n"
            "       [--clicklog <file>]  log mouse events and F9/F10 markers\n"
            "       If neither language option is given, extracted.json in --data selects it.\n",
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

static int host_file_exists(const char *path) {
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           !(attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
#endif
}

static int host_directory_exists(const char *path) {
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
#endif
}

static int host_self_path(char *out, size_t out_size) {
#ifdef _WIN32
    DWORD length = GetModuleFileNameA(NULL, out, (DWORD)out_size);
    if (!length || length >= out_size) return 1;
    out[length] = '\0';
    return 0;
#else
    ssize_t length = readlink("/proc/self/exe", out, out_size - 1);
    if (length <= 0 || (size_t)length >= out_size) return 1;
    out[length] = '\0';
    return 0;
#endif
}

int main(int argc, char **argv) {
    const char *exe = NULL;
    const char *data = NULL;
    const char *language = NULL;
    const char *clicklog = NULL;
    const char *config_path = NULL;
    const char *preloads[MAX_PRELOADS];
    int npreloads = 0;
    int have_langid = 0;
    uint16_t langid = 0x0409u;
    int headless = -1;
    int opengl = -1;
    int launcher = 0;
    int check_mode = 0;
    int click_assist = -1;
    int native_midi = -1;
    int window_width = -1;
    int window_height = -1;
    int render_width = -1;
    int render_height = -1;
    int fullscreen = -1;
    int master_volume = -1;
    int music_volume = -1;
    int fmv_volume = -1;
    int sfx_volume = -1;
    int mute = -1;
    HostConfig config;
    host_config_init(&config);
    char config_abs[4096] = "";
    int config_loaded = 0;
    FILE *clicklog_file = NULL;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--exe") && i + 1 < argc) {
            exe = argv[++i];
        } else if (!strcmp(argv[i], "--data") && i + 1 < argc) {
            data = argv[++i];
        } else if (!strcmp(argv[i], "--language") && i + 1 < argc) {
            language = argv[++i];
        } else if (!strcmp(argv[i], "--langid") && i + 1 < argc) {
            const char *text = argv[++i];
            char *end = NULL;
            unsigned long value = strtoul(text, &end, 0);
            if (!text[0] || *end || value > 0xFFFFul) {
                fprintf(stderr, "[host] invalid LANGID: %s\n", text);
                return 2;
            }
            langid = (uint16_t)value;
            have_langid = 1;
        } else if (!strcmp(argv[i], "--clicklog") && i + 1 < argc) {
            clicklog = argv[++i];
        } else if (!strcmp(argv[i], "--config") && i + 1 < argc) {
            config_path = argv[++i];
        } else if (!strcmp(argv[i], "--preload") && i + 1 < argc) {
            if (npreloads >= MAX_PRELOADS) {
                fprintf(stderr, "[host] too many --preload modules\n");
                return 2;
            }
            preloads[npreloads++] = argv[++i];
        } else if (!strcmp(argv[i], "--headless")) {
            headless = 1;
        } else if (!strcmp(argv[i], "--launcher")) {
            launcher = 1;
        } else if (!strcmp(argv[i], "--check")) {
            check_mode = 1;
        } else if (!strcmp(argv[i], "--opengl")) {
            opengl = 1;
        } else if (!strcmp(argv[i], "--click-assist")) {
            click_assist = 1;
        } else if (!strcmp(argv[i], "--no-click-assist")) {
            click_assist = 0;
        } else if (!strcmp(argv[i], "--native-midi")) {
            native_midi = 1;
        } else if (!strcmp(argv[i], "--no-native-midi")) {
            native_midi = 0;
        } else if (!strcmp(argv[i], "--width") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 320, 7680, &window_width)) {
                fprintf(stderr, "[host] invalid --width: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--height") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 240, 4320, &window_height)) {
                fprintf(stderr, "[host] invalid --height: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--render-width") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 7680, &render_width) ||
                (render_width > 0 && render_width < 320)) {
                fprintf(stderr, "[host] invalid --render-width: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--render-height") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 4320, &render_height) ||
                (render_height > 0 && render_height < 240)) {
                fprintf(stderr, "[host] invalid --render-height: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--fullscreen")) {
            fullscreen = 1;
        } else if (!strcmp(argv[i], "--windowed")) {
            fullscreen = 0;
        } else if (!strcmp(argv[i], "--volume") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 100, &master_volume)) {
                fprintf(stderr, "[host] invalid --volume: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--music-volume") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 100, &music_volume)) {
                fprintf(stderr, "[host] invalid --music-volume: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--fmv-volume") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 100, &fmv_volume)) {
                fprintf(stderr, "[host] invalid --fmv-volume: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--sfx-volume") && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 100, &sfx_volume)) {
                fprintf(stderr, "[host] invalid --sfx-volume: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--mute")) {
            mute = 1;
        } else if (!strcmp(argv[i], "--unmute")) {
            mute = 0;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "[host] unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }
    if (launcher && !config_path) config_path = "legochess.ini";
    if (config_path) {
        char config_error[512];
        if (absolute_path(config_path, config_abs, sizeof config_abs))
            return 2;
        if (host_config_load(config_abs, &config, config_error,
                             sizeof config_error)) {
            fprintf(stderr, "[host] config: %s\n", config_error);
            return 2;
        }
        config_loaded = 1;
        fprintf(stderr, "[host] config: %s\n", config_abs);
        if (!exe && config.have_exe) exe = config.exe;
        if (!data && config.have_data) data = config.data;
        if (!language && !have_langid && config.have_language)
            language = config.language;
        if (!clicklog && config.have_click_log) clicklog = config.click_log;
        if (click_assist < 0 && config.click_assist >= 0)
            click_assist = config.click_assist;
        if (native_midi < 0 && config.native_midi >= 0)
            native_midi = config.native_midi;
        if (opengl < 0 && config.opengl >= 0) opengl = config.opengl;
        if (headless < 0 && config.headless >= 0)
            headless = config.headless;
    }
    if (window_width < 0) window_width = config.window_width;
    if (window_height < 0) window_height = config.window_height;
    if (render_width < 0) render_width = config.render_width;
    if (render_height < 0) render_height = config.render_height;
    if ((render_width == 0) != (render_height == 0)) {
        fprintf(stderr,
                "[host] render resolution must be both 0 (match window) or both set\n");
        return 2;
    }
    if (fullscreen < 0) fullscreen = config.fullscreen;
    if (master_volume < 0) master_volume = config.master_volume;
    if (music_volume < 0) music_volume = config.music_volume;
    if (fmv_volume < 0) fmv_volume = config.fmv_volume;
    if (sfx_volume < 0) sfx_volume = config.sfx_volume;
    if (mute < 0) mute = config.mute;
    HostConfig runtime = config;
    runtime.window_width = window_width;
    runtime.window_height = window_height;
    runtime.render_width = render_width;
    runtime.render_height = render_height;
    runtime.fullscreen = fullscreen;
    runtime.master_volume = master_volume;
    runtime.music_volume = music_volume;
    runtime.fmv_volume = fmv_volume;
    runtime.sfx_volume = sfx_volume;
    runtime.mute = mute;
    runtime.click_assist = click_assist >= 0 ? click_assist : 0;
    runtime.native_midi = native_midi >= 0 ? native_midi : 0;
    if (launcher) {
        if (!config_loaded) {
            fprintf(stderr, "[host] --launcher requires a readable --config\n");
            return 2;
        }
        char self_path[4096];
        if (host_self_path(self_path, sizeof self_path)) {
            fprintf(stderr, "[host] cannot determine the host executable path\n");
            return 2;
        }
        return host_ui_launcher(&runtime, config_abs, self_path);
    }
    if (click_assist >= 0) {
        hle_extra_set_click_assist(click_assist);
        fprintf(stderr, "[host] click assist: %s\n",
                click_assist ? "enabled" : "disabled");
    }
    if (native_midi >= 0) {
        midi_host_set_native_enabled(native_midi);
        fprintf(stderr, "[host] native MIDI: %s\n",
                native_midi ? "enabled" : "software synth");
    }
    if (opengl < 0) opengl = 0;
    if (headless < 0) headless = 0;
    if (!clicklog) {
        const char *env = getenv("LEGOCHESS_CLICKLOG");
        if (env && *env) clicklog = env;
    }
    if (!exe || !data) {
        usage(argv[0]);
        return 2;
    }
    if (language) {
        uint16_t parsed_langid = 0;
        if (language_langid(language, &parsed_langid) != 0) {
            fprintf(stderr, "[host] unsupported --language value: %s\n", language);
            return 2;
        }
        if (have_langid && langid != parsed_langid) {
            fprintf(stderr,
                    "[host] --language %s conflicts with --langid 0x%04X\n",
                    language, (unsigned)langid);
            return 2;
        }
        langid = parsed_langid;
    }

    char exe_abs[4096];
    char data_abs[4096];
    char preload_abs[MAX_PRELOADS][4096];
    if (absolute_path(exe, exe_abs, sizeof exe_abs) ||
        absolute_path(data, data_abs, sizeof data_abs)) {
        return 2;
    }
    for (int i = 0; i < npreloads; ++i) {
        if (absolute_path(preloads[i], preload_abs[i], sizeof preload_abs[i])) {
            return 2;
        }
    }

    if (check_mode) {
        int executable_ok = host_file_exists(exe_abs);
        int data_ok = host_directory_exists(data_abs);
        fprintf(stderr, "[check] config: %s\n",
                config_loaded ? config_abs : "(command line)");
        fprintf(stderr, "[check] executable: %s (%s)\n", exe_abs,
                executable_ok ? "ok" : "missing");
        fprintf(stderr, "[check] data: %s (%s)\n", data_abs,
                data_ok ? "ok" : "missing");
        fprintf(stderr, "[check] window: %dx%d%s\n", window_width, window_height,
                fullscreen ? " fullscreen" : " windowed");
        if (render_width > 0)
            fprintf(stderr, "[check] render: %dx%d (offscreen target)\n",
                    render_width, render_height);
        else
            fprintf(stderr, "[check] render: match window\n");
        fprintf(stderr,
                "[check] volume: master %d%%%s, music %d%%, fmv %d%%, sfx %d%%\n",
                master_volume, mute ? " (muted)" : "", music_volume,
                fmv_volume, sfx_volume);
        fprintf(stderr, "[check] click assist: %s\n",
                runtime.click_assist ? "on" : "off");
        fprintf(stderr, "[check] native MIDI: %s\n",
                runtime.native_midi ? "WinMM" : "software synth");
        fprintf(stderr, "[check] language: %s\n",
                language ? language : (config.have_language ? config.language : "auto"));
        fprintf(stderr, "[check] OpenGL renderer: %s\n", opengl ? "on" : "off");
#ifdef LEGOCHESS_HAVE_FFMPEG
        fprintf(stderr, "[check] FFmpeg movies: compiled in\n");
#else
        fprintf(stderr, "[check] FFmpeg movies: not compiled in\n");
#endif
        fprintf(stderr, "[check] result: %s\n",
                executable_ok && data_ok ? "OK" : "FAILED");
        return executable_ok && data_ok ? 0 : 1;
    }

    if (clicklog) {
        clicklog_file = fopen(clicklog, "w");
        if (!clicklog_file) {
            fprintf(stderr, "[host] cannot open click log %s: %s\n",
                    clicklog, strerror(errno));
            return 2;
        }
        fprintf(clicklog_file,
                "# LEGO Chess input log\n"
                "# F9 = click did not select, F10 = click did select\n"
                "# data: %s\n# exe: %s\n",
                data_abs, exe_abs);
        fflush(clicklog_file);
        hle_input_set_log(clicklog_file);
        fprintf(stderr, "[host] click log: %s\n", clicklog);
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

    int auto_language = 0;
    if (!language && !have_langid) {
        uint16_t detected = 0;
        if (detect_manifest_language(data_abs, &detected)) {
            langid = detected;
            auto_language = 1;
        }
    }
    if (auto_language)
        fprintf(stderr, "[host] language from extracted.json: 0x%04X\n",
                (unsigned)langid);

    char cmdline[4096 + 3];
    if (strlen(exe_abs) + 3 >= sizeof cmdline) {
        fprintf(stderr, "[host] executable path is too long\n");
        return 2;
    }
    snprintf(cmdline, sizeof cmdline, "\"%s\"", exe_abs);

    hle_set_drive('C', data_abs);
    hle_set_drive('D', data_abs);   /* the CD the original expects */
    hle_set_command_line(cmdline);
    /* Register before the built-in modules so these overrides win. */
    win32hle_register(win32hle_extra);
    if (opengl) renderer_gl_register();
    hle_extra_set_system_language(langid);
    fprintf(stderr, "[host] system language id: 0x%04X\n", (unsigned)langid);
    recomp_host_init();

    fprintf(stderr, "[host] image: %s\n[host] data:  %s\n", exe_abs, data_abs);
    if (opengl && !headless) {
        hle_screen_gl = 1;
        if (renderer_gl_prepare_screen() != 0) {
            fprintf(stderr, "[host] cannot prepare the OpenGL screen\n");
            return 2;
        }
    } else if (opengl) {
        fprintf(stderr, "[host] headless: OpenGL presentation is disabled\n");
    }
    if (hle_screen_open("LEGO Chess", fullscreen, headless) != 0) {
        fprintf(stderr, "[host] cannot open the host screen\n");
        return 2;
    }
    if (!headless) {
        SDL_Window *window = hle_screen_sdl_window();
        if (window && !fullscreen) {
            SDL_SetWindowSize(window, window_width, window_height);
            SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED,
                                  SDL_WINDOWPOS_CENTERED);
        }
        if (window) {
            int actual_w = 0, actual_h = 0;
            SDL_GetWindowSize(window, &actual_w, &actual_h);
            fprintf(stderr, "[host] window size: %dx%d\n", actual_w, actual_h);
        }
    }
    {
        float host_gain = mute ? 0.0f : (float)master_volume / 100.0f;
        float music_gain = (float)music_volume / 100.0f;
        hle_dsound_set_master(host_gain);
        hle_dsound_set_bus_gain(HLE_AUDIO_BUS_MUSIC, music_gain);
        hle_dsound_set_bus_gain(HLE_AUDIO_BUS_FMV, (float)fmv_volume / 100.0f);
        hle_dsound_set_bus_gain(HLE_AUDIO_BUS_SFX, (float)sfx_volume / 100.0f);
        midi_host_set_master(host_gain * music_gain);
    }
    fprintf(stderr,
            "[host] display: %dx%d%s | master volume: %d%%%s | music %d%% fmv %d%% sfx %d%%\n",
            window_width, window_height, fullscreen ? " (fullscreen)" : "",
            master_volume, mute ? " (muted)" : "", music_volume, fmv_volume,
            sfx_volume);
    if (render_width > 0 && render_height > 0)
        fprintf(stderr, "[host] render resolution: %dx%d\n",
                render_width, render_height);
    else
        fprintf(stderr, "[host] render resolution: match window\n");
    if (opengl && !headless) {
        renderer_gl_set_render_resolution(render_width, render_height);
        if (renderer_gl_init_display() != 0) {
            fprintf(stderr, "[host] cannot create the OpenGL display\n");
            return 2;
        }
        host_ui_setup_overlay(&runtime, config_loaded ? config_abs : NULL);
    }

    if (recomp_host_boot_permissive(exe_abs) != 0) {
        fprintf(stderr, "[host] image boot failed\n");
        return 2;
    }
    fprintf(stderr, "[host] entry 0x%08X\n", recomp_host_entry());
    hle_extra_set_engine_entry(recomp_host_entry());
    if (opengl) renderer_gl_set_engine_entry(recomp_host_entry());

    /* The game loads its renderer DLLs at fixed guest bases (0x10000000 for
     * the KLIB plugins). win32hle's first guest thread would otherwise take
     * that address for its stack, so map lifted modules before the entry
     * point starts. */
    for (int i = 0; i < npreloads; ++i) {
        pe_image img;
        char guest[600];
        if (recomp_pe_map(preload_abs[i], &img) != 0) {
            fprintf(stderr, "[host] cannot map preload module %s\n", preload_abs[i]);
            return 2;
        }
        hle_guest_path(preload_abs[i], guest, sizeof guest);
        hle_module_add(guest, img.base, img.resource_rva, img.resource_size, 0);
        int unresolved = recomp_pe_bind(&img, hle_resolve_or_stub);
        fprintf(stderr, "[host] preloaded %s at 0x%08X, %d imports unbound\n",
                preload_abs[i], img.base, unresolved);
        if (recomp_lookup(img.entry)) {
            uint32_t args[3] = { img.base, 1u, 0u };
            uint32_t attach = hle_call_guest(img.entry, 3, args);
            fprintf(stderr, "[host] DllMain(%s, PROCESS_ATTACH) -> %u\n",
                    preload_abs[i], attach);
        } else {
            fprintf(stderr, "[host] preload entry 0x%08X has no lifted body\n", img.entry);
        }
    }

    if (opengl) {
        uint32_t module = hle_module_add_virtual("KLIB_OpenGL_PlugIn.dll", 0x7A000000u);
        if (!module) {
            fprintf(stderr, "[host] cannot register the virtual OpenGL module\n");
            return 2;
        }
        fprintf(stderr, "[host] virtual OpenGL module at 0x%08X\n", module);
    }

    uint32_t result = recomp_host_run();
    fprintf(stderr, "[host] entry returned 0x%08X\n", result);
    if (clicklog_file) {
        fprintf(clicklog_file, "# entry returned 0x%08X\n", result);
        fclose(clicklog_file);
    }
    return 0;
}
