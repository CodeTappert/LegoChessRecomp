#include "host_config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) ++s;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void lower_ascii(char *s) {
    for (; *s; ++s) *s = (char)tolower((unsigned char)*s);
}

static void strip_quotes(char *s) {
    size_t n = strlen(s);
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') ||
                   (s[0] == '\'' && s[n - 1] == '\''))) {
        memmove(s, s + 1, n - 2);
        s[n - 2] = '\0';
    }
}

static int parse_bool(const char *value, int *out) {
    char text[16];
    size_t n = strlen(value);
    if (n >= sizeof text) return 1;
    memcpy(text, value, n + 1);
    lower_ascii(text);
    if (!strcmp(text, "1") || !strcmp(text, "true") ||
        !strcmp(text, "yes") || !strcmp(text, "on")) {
        *out = 1;
    } else if (!strcmp(text, "0") || !strcmp(text, "false") ||
               !strcmp(text, "no") || !strcmp(text, "off")) {
        *out = 0;
    } else {
        return 1;
    }
    return 0;
}

static int parse_int(const char *value, int minimum, int maximum, int *out) {
    char *end = NULL;
    errno = 0;
    long parsed = strtol(value, &end, 10);
    if (!*value || *end || errno || parsed < minimum || parsed > maximum)
        return 1;
    *out = (int)parsed;
    return 0;
}

static int is_disabled_text(const char *value) {
    char text[16];
    size_t n = strlen(value);
    if (!*value) return 1;
    if (n >= sizeof text) return 0;
    memcpy(text, value, n + 1);
    lower_ascii(text);
    return !strcmp(text, "0") || !strcmp(text, "false") ||
           !strcmp(text, "off") || !strcmp(text, "no");
}

static int path_is_absolute(const char *path) {
#ifdef _WIN32
    if (((path[0] >= 'A' && path[0] <= 'Z') ||
         (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':')
        return 1;
#endif
    return path[0] == '/' || path[0] == '\\';
}

static int join_path(const char *base, const char *value,
                     char *out, size_t out_size) {
    if (!*value) return 0;
    if (path_is_absolute(value)) {
        if (strlen(value) >= out_size) return 0;
        strcpy(out, value);
        return 1;
    }
    size_t base_len = strlen(base);
    size_t value_len = strlen(value);
    int need_sep = base_len > 0 && base[base_len - 1] != '/' &&
                   base[base_len - 1] != '\\';
    if (base_len + (size_t)need_sep + value_len >= out_size) return 0;
    memcpy(out, base, base_len);
    if (need_sep) out[base_len++] = '/';
    memcpy(out + base_len, value, value_len + 1);
    return 1;
}

void host_config_init(HostConfig *cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->click_assist = -1;
    cfg->opengl = -1;
    cfg->headless = -1;
    cfg->native_midi = -1;
    cfg->window_width = 1280;
    cfg->window_height = 960;
    cfg->render_width = 0;
    cfg->render_height = 0;
    cfg->fullscreen = 0;
    cfg->master_volume = 100;
    cfg->music_volume = 100;
    cfg->fmv_volume = 100;
    cfg->sfx_volume = 100;
    cfg->mute = 0;
}

int host_config_load(const char *path, HostConfig *cfg,
                     char *err, size_t err_size) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (err && err_size) snprintf(err, err_size, "%s: cannot open config", path);
        return 1;
    }

    char dir[HOST_CONFIG_PATH_MAX];
    if (strlen(path) >= sizeof dir) {
        fclose(fp);
        if (err && err_size) snprintf(err, err_size, "%s: config path too long", path);
        return 1;
    }
    strcpy(dir, path);
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    char *backslash = strrchr(dir, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
#endif
    if (slash) {
        if (slash == dir) slash[1] = '\0';
        else *slash = '\0';
    } else {
        strcpy(dir, ".");
    }

    char line[8192];
    int line_number = 0;
    while (fgets(line, sizeof line, fp)) {
        ++line_number;
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (line_number == 1 && len >= 3 &&
            (unsigned char)line[0] == 0xEF &&
            (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) {
            memmove(line, line + 3, len - 2);
        }
        char *text = trim(line);
        if (!*text || *text == '#' || *text == ';' || *text == '[')
            continue;
        char *equals = strchr(text, '=');
        if (!equals) {
            fclose(fp);
            if (err && err_size)
                snprintf(err, err_size, "%s:%d: expected key=value", path, line_number);
            return 1;
        }
        *equals = '\0';
        char *key = trim(text);
        char *value = trim(equals + 1);
        strip_quotes(value);
        lower_ascii(key);

        if (!strcmp(key, "exe")) {
            if (!join_path(dir, value, cfg->exe, sizeof cfg->exe)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: invalid exe path", path, line_number);
                return 1;
            }
            cfg->have_exe = 1;
        } else if (!strcmp(key, "data")) {
            if (!join_path(dir, value, cfg->data, sizeof cfg->data)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: invalid data path", path, line_number);
                return 1;
            }
            cfg->have_data = 1;
        } else if (!strcmp(key, "language")) {
            lower_ascii(value);
            if (!strcmp(value, "auto")) {
                cfg->have_language = 0;
            } else {
                if (strlen(value) >= sizeof cfg->language) {
                    fclose(fp);
                    if (err && err_size)
                        snprintf(err, err_size, "%s:%d: language value too long",
                                 path, line_number);
                    return 1;
                }
                strcpy(cfg->language, value);
                cfg->have_language = 1;
            }
        } else if (!strcmp(key, "click_log")) {
            if (is_disabled_text(value)) {
                cfg->have_click_log = 0;
            } else {
                if (!join_path(dir, value, cfg->click_log,
                               sizeof cfg->click_log)) {
                    fclose(fp);
                    if (err && err_size)
                        snprintf(err, err_size, "%s:%d: invalid click_log path",
                                 path, line_number);
                    return 1;
                }
                cfg->have_click_log = 1;
            }
        } else if (!strcmp(key, "click_assist")) {
            if (parse_bool(value, &cfg->click_assist)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: click_assist must be 0 or 1",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "opengl")) {
            if (parse_bool(value, &cfg->opengl)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: opengl must be 0 or 1",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "headless")) {
            if (parse_bool(value, &cfg->headless)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: headless must be 0 or 1",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "native_midi")) {
            if (parse_bool(value, &cfg->native_midi)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: native_midi must be 0 or 1",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "window_width")) {
            if (parse_int(value, 320, 7680, &cfg->window_width)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: window_width must be 320..7680",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "window_height")) {
            if (parse_int(value, 240, 4320, &cfg->window_height)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: window_height must be 240..4320",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "render_width")) {
            int parsed = 0;
            if (parse_int(value, 0, 7680, &parsed) ||
                (parsed > 0 && parsed < 320)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size,
                             "%s:%d: render_width must be 0 or 320..7680",
                             path, line_number);
                return 1;
            }
            cfg->render_width = parsed;
        } else if (!strcmp(key, "render_height")) {
            int parsed = 0;
            if (parse_int(value, 0, 4320, &parsed) ||
                (parsed > 0 && parsed < 240)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size,
                             "%s:%d: render_height must be 0 or 240..4320",
                             path, line_number);
                return 1;
            }
            cfg->render_height = parsed;
        } else if (!strcmp(key, "fullscreen")) {
            if (parse_bool(value, &cfg->fullscreen)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: fullscreen must be 0 or 1",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "master_volume")) {
            if (parse_int(value, 0, 100, &cfg->master_volume)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: master_volume must be 0..100",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "music_volume")) {
            if (parse_int(value, 0, 100, &cfg->music_volume)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: music_volume must be 0..100",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "fmv_volume")) {
            if (parse_int(value, 0, 100, &cfg->fmv_volume)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: fmv_volume must be 0..100",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "sfx_volume")) {
            if (parse_int(value, 0, 100, &cfg->sfx_volume)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: sfx_volume must be 0..100",
                             path, line_number);
                return 1;
            }
        } else if (!strcmp(key, "mute")) {
            if (parse_bool(value, &cfg->mute)) {
                fclose(fp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: mute must be 0 or 1",
                             path, line_number);
                return 1;
            }
        }
        /* Unknown keys are ignored so newer launcher configs remain readable
         * by older hosts. */
    }
    fclose(fp);
    if ((cfg->render_width == 0) != (cfg->render_height == 0)) {
        if (err && err_size)
            snprintf(err, err_size,
                     "%s: render_width and render_height must both be 0 or both be set",
                     path);
        return 1;
    }
    return 0;
}

static const char *const setting_keys[] = {
    "window_width", "window_height", "fullscreen", "master_volume",
    "mute", "click_assist", "native_midi", "render_width", "render_height",
    "music_volume", "fmv_volume", "sfx_volume"
};
#define SETTING_COUNT ((int)(sizeof setting_keys / sizeof setting_keys[0]))

static int setting_active(int index, const HostConfig *cfg) {
    if (index == 5) return cfg->click_assist >= 0;
    if (index == 6) return cfg->native_midi >= 0;
    return 1;
}

static void setting_value(int index, const HostConfig *cfg,
                          char *out, size_t out_size) {
    switch (index) {
    case 0: snprintf(out, out_size, "%d", cfg->window_width); break;
    case 1: snprintf(out, out_size, "%d", cfg->window_height); break;
    case 2: snprintf(out, out_size, "%d", cfg->fullscreen ? 1 : 0); break;
    case 3: snprintf(out, out_size, "%d", cfg->master_volume); break;
    case 4: snprintf(out, out_size, "%d", cfg->mute ? 1 : 0); break;
    case 5: snprintf(out, out_size, "%d", cfg->click_assist ? 1 : 0); break;
    case 6: snprintf(out, out_size, "%d", cfg->native_midi ? 1 : 0); break;
    case 7: snprintf(out, out_size, "%d", cfg->render_width); break;
    case 8: snprintf(out, out_size, "%d", cfg->render_height); break;
    case 9: snprintf(out, out_size, "%d", cfg->music_volume); break;
    case 10: snprintf(out, out_size, "%d", cfg->fmv_volume); break;
    case 11: snprintf(out, out_size, "%d", cfg->sfx_volume); break;
    default: out[0] = '\0'; break;
    }
}

int host_config_save_settings(const char *path, const HostConfig *cfg,
                              char *err, size_t err_size) {
    if (!path || !*path || !cfg) {
        if (err && err_size) snprintf(err, err_size, "invalid settings target");
        return 1;
    }
    if (cfg->window_width < 320 || cfg->window_width > 7680 ||
        cfg->window_height < 240 || cfg->window_height > 4320 ||
        (cfg->render_width != 0 &&
         (cfg->render_width < 320 || cfg->render_width > 7680)) ||
        (cfg->render_height != 0 &&
         (cfg->render_height < 240 || cfg->render_height > 4320)) ||
        ((cfg->render_width == 0) != (cfg->render_height == 0)) ||
        cfg->master_volume < 0 || cfg->master_volume > 100 ||
        cfg->music_volume < 0 || cfg->music_volume > 100 ||
        cfg->fmv_volume < 0 || cfg->fmv_volume > 100 ||
        cfg->sfx_volume < 0 || cfg->sfx_volume > 100) {
        if (err && err_size) snprintf(err, err_size, "settings out of range");
        return 1;
    }
    char tmp[HOST_CONFIG_PATH_MAX + 16];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        if (err && err_size) snprintf(err, err_size, "%s: path too long", path);
        return 1;
    }
    FILE *in = fopen(path, "rb");
    if (!in && errno != ENOENT) {
        if (err && err_size)
            snprintf(err, err_size, "%s: cannot open config: %s", path,
                     strerror(errno));
        return 1;
    }
    FILE *out = fopen(tmp, "wb");
    if (!out) {
        if (in) fclose(in);
        if (err && err_size)
            snprintf(err, err_size, "%s: cannot write config: %s", path,
                     strerror(errno));
        return 1;
    }

    int written[SETTING_COUNT] = {0};
    char values[SETTING_COUNT][32];
    for (int i = 0; i < SETTING_COUNT; ++i)
        setting_value(i, cfg, values[i], sizeof values[i]);
    if (!in) fputs("# LEGO Chess host settings\n", out);

    int line_number = 0;
    char line[8192];
    if (in) {
        while (fgets(line, sizeof line, in)) {
            ++line_number;
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                line[--len] = '\0';
            size_t text_offset = 0;
            if (line_number == 1 && len >= 3 &&
                (unsigned char)line[0] == 0xEF &&
                (unsigned char)line[1] == 0xBB &&
                (unsigned char)line[2] == 0xBF)
                text_offset = 3;
            char parse[8192];
            if (len - text_offset >= sizeof parse) {
                fclose(out);
                fclose(in);
                remove(tmp);
                if (err && err_size)
                    snprintf(err, err_size, "%s:%d: config line too long",
                             path, line_number);
                return 1;
            }
            memcpy(parse, line + text_offset, len - text_offset + 1);
            char *text = trim(parse);
            int matched = -1;
            if (*text && *text != '#' && *text != ';' && *text != '[') {
                char *equals = strchr(text, '=');
                if (equals) {
                    *equals = '\0';
                    char *key = trim(text);
                    lower_ascii(key);
                    for (int i = 0; i < SETTING_COUNT; ++i) {
                        if (setting_active(i, cfg) &&
                            !strcmp(key, setting_keys[i])) {
                            matched = i;
                            break;
                        }
                    }
                }
            }
            if (matched >= 0) {
                fprintf(out, "%s=%s\n", setting_keys[matched], values[matched]);
                written[matched] = 1;
            } else {
                fwrite(line, 1, len, out);
                fputc('\n', out);
            }
        }
    }
    for (int i = 0; i < SETTING_COUNT; ++i) {
        if (setting_active(i, cfg) && !written[i])
            fprintf(out, "%s=%s\n", setting_keys[i], values[i]);
    }
    int bad = ferror(out);
    if (fclose(out) != 0) bad = 1;
    if (in) fclose(in);
    if (bad) {
        remove(tmp);
        if (err && err_size)
            snprintf(err, err_size, "%s: cannot write config", path);
        return 1;
    }
    if (remove(path) != 0 && errno != ENOENT) {
        remove(tmp);
        if (err && err_size)
            snprintf(err, err_size, "%s: cannot replace config: %s", path,
                     strerror(errno));
        return 1;
    }
    if (rename(tmp, path) != 0) {
        if (err && err_size)
            snprintf(err, err_size, "%s: cannot replace config: %s", path,
                     strerror(errno));
        return 1;
    }
    return 0;
}
