#include "host_config.h"

#include <ctype.h>
#include <stdio.h>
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
        }
        /* Unknown keys are ignored so newer launcher configs remain readable
         * by older hosts. */
    }
    fclose(fp);
    return 0;
}
