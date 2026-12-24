/*
 * Host-side settings UI shared by the in-game F1 overlay and the GUI launcher.
 * The overlay draws through the host's OpenGL context; the launcher uses a
 * plain SDL software window and is implemented separately in this file.
 */

#include "host_ui.h"
#include "midi_host.h"
#include "renderer_gl.h"
#include "win32hle.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_opengl.h>

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

extern void hle_extra_set_click_assist(int enabled);

typedef struct UiSize {
    int width;
    int height;
} UiSize;

enum {
    ROW_WINDOW = 0,
    ROW_RENDER,
    ROW_FULLSCREEN,
    ROW_MASTER_VOLUME,
    ROW_MUSIC_VOLUME,
    ROW_FMV_VOLUME,
    ROW_SFX_VOLUME,
    ROW_MUTE,
    ROW_CLICK_ASSIST,
    ROW_NATIVE_MIDI,
    ROW_COUNT
};

enum {
    CONTROL_DROPDOWN = 0,
    CONTROL_SLIDER,
    CONTROL_TOGGLE
};

static int row_control(int row) {
    switch (row) {
    case ROW_WINDOW:
    case ROW_RENDER: return CONTROL_DROPDOWN;
    case ROW_MASTER_VOLUME:
    case ROW_MUSIC_VOLUME:
    case ROW_FMV_VOLUME:
    case ROW_SFX_VOLUME: return CONTROL_SLIDER;
    default: return CONTROL_TOGGLE;
    }
}

static const UiSize kWindowSizes[] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 },
    { 1600, 1200 }, { 1920, 1440 }, { 2560, 1920 }
};
static const UiSize kRenderSizes[] = {
    { 0, 0 }, { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 },
    { 1600, 1200 }, { 1920, 1440 }, { 2560, 1920 }
};
#define ARRAY_COUNT(a) ((int)(sizeof (a) / sizeof (a)[0]))

static TTF_Font *g_ttf_title;
static TTF_Font *g_ttf_body;
static int g_ttf_checked;
static char g_overlay_status[160];
static int g_overlay_status_error;

/* ------------------------------------------------------------------------- */
/* Shared text/drawing helpers. */

static void ui_log_font_failure(void) {
    static int logged;
    if (!logged) {
        fprintf(stderr, "[ui] no usable TrueType font found for the settings UI\n");
        logged = 1;
    }
}

static int ui_ttf_ready(void) {
    if (!g_ttf_checked) {
        g_ttf_checked = 1;
        if (!TTF_WasInit() && TTF_Init() != 0) {
            fprintf(stderr, "[ui] TTF_Init failed: %s\n", TTF_GetError());
            ui_log_font_failure();
            return 0;
        }
    }
    return TTF_WasInit() != 0;
}

static TTF_Font *ui_open_font(int size) {
    if (!ui_ttf_ready()) return NULL;
    static const char *faces[] = {
        "Arial", "MS Sans Serif", "DejaVu Sans", "Liberation Sans", "Sans"
    };
    static const char *fallback[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/tahoma.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
#endif
    };
    for (int i = 0; i < ARRAY_COUNT(fallback); ++i) {
        TTF_Font *font = TTF_OpenFont(fallback[i], size);
        if (font) return font;
    }
#ifndef _WIN32
    /* gdidc's font lookup is built around fontconfig; on Windows it would run
     * a missing fc-match through popen and emit shell errors, so the known
     * Windows font paths above are used there instead. */
    for (int i = 0; i < ARRAY_COUNT(faces); ++i) {
        const char *path = hle_font_file(faces[i], 0, 0);
        if (path && *path) {
            TTF_Font *font = TTF_OpenFont(path, size);
            if (font) return font;
        }
    }
#endif
    ui_log_font_failure();
    return NULL;
}

static void ui_ensure_fonts(void) {
    if (!g_ttf_body)
        g_ttf_body = ui_open_font(15);
    if (!g_ttf_title)
        g_ttf_title = ui_open_font(22);
}

static void ui_fill(SDL_Surface *surface, int x, int y, int width, int height,
                    Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha) {
    SDL_Rect rect = { x, y, width, height };
    Uint32 pixel = SDL_MapRGBA(surface->format, red, green, blue, alpha);
    SDL_FillRect(surface, &rect, pixel);
}

static void ui_text(SDL_Surface *surface, TTF_Font *font, int x, int y,
                    const char *text, Uint8 red, Uint8 green, Uint8 blue,
                    int align) {
    if (!font || !text || !surface) return;
    SDL_Color color = { red, green, blue, 255 };
    SDL_Surface *text_surface = TTF_RenderUTF8_Blended(font, text, color);
    if (!text_surface) return;
    SDL_Rect target = { x, y, 0, 0 };
    if (align == 1) target.x -= text_surface->w / 2;
    else if (align == 2) target.x -= text_surface->w;
    SDL_SetSurfaceBlendMode(text_surface, SDL_BLENDMODE_BLEND);
    SDL_BlitSurface(text_surface, NULL, surface, &target);
    SDL_FreeSurface(text_surface);
}

static const char *row_label(int row) {
    switch (row) {
    case ROW_WINDOW: return "Window resolution";
    case ROW_RENDER: return "Render resolution";
    case ROW_FULLSCREEN: return "Display mode";
    case ROW_MASTER_VOLUME: return "Master volume";
    case ROW_MUSIC_VOLUME: return "Music volume";
    case ROW_FMV_VOLUME: return "FMV volume";
    case ROW_SFX_VOLUME: return "Sounds volume";
    case ROW_MUTE: return "Mute";
    case ROW_CLICK_ASSIST: return "Click assist";
    case ROW_NATIVE_MIDI: return "Native MIDI";
    default: return "";
    }
}

static int *volume_field(HostConfig *cfg, int row) {
    switch (row) {
    case ROW_MASTER_VOLUME: return &cfg->master_volume;
    case ROW_MUSIC_VOLUME: return &cfg->music_volume;
    case ROW_FMV_VOLUME: return &cfg->fmv_volume;
    case ROW_SFX_VOLUME: return &cfg->sfx_volume;
    default: return NULL;
    }
}

static int volume_value(const HostConfig *cfg, int row) {
    switch (row) {
    case ROW_MASTER_VOLUME: return cfg->master_volume;
    case ROW_MUSIC_VOLUME: return cfg->music_volume;
    case ROW_FMV_VOLUME: return cfg->fmv_volume;
    case ROW_SFX_VOLUME: return cfg->sfx_volume;
    default: return 0;
    }
}

static void row_value(const HostConfig *cfg, int row, char *out, size_t out_size) {
    switch (row) {
    case ROW_WINDOW:
        snprintf(out, out_size, "%d x %d", cfg->window_width, cfg->window_height);
        break;
    case ROW_RENDER:
        if (cfg->render_width > 0 && cfg->render_height > 0)
            snprintf(out, out_size, "%d x %d", cfg->render_width,
                     cfg->render_height);
        else
            snprintf(out, out_size, "Match window");
        break;
    case ROW_FULLSCREEN:
        snprintf(out, out_size, "%s", cfg->fullscreen ? "Fullscreen" : "Windowed");
        break;
    case ROW_MASTER_VOLUME:
    case ROW_MUSIC_VOLUME:
    case ROW_FMV_VOLUME:
    case ROW_SFX_VOLUME:
        snprintf(out, out_size, "%d%%", volume_value(cfg, row));
        break;
    case ROW_MUTE:
        snprintf(out, out_size, "%s", cfg->mute ? "On" : "Off");
        break;
    case ROW_CLICK_ASSIST:
        snprintf(out, out_size, "%s", cfg->click_assist ? "On" : "Off");
        break;
    case ROW_NATIVE_MIDI:
        snprintf(out, out_size, "%s",
                 cfg->native_midi ? "WinMM (next start)" : "Software synth");
        break;
    default:
        out[0] = '\0';
        break;
    }
}

static int ui_dropdown_options(const HostConfig *cfg, int row, UiSize *out,
                               int max) {
    const UiSize *presets;
    int preset_count;
    int width, height;
    if (row == ROW_WINDOW) {
        presets = kWindowSizes;
        preset_count = ARRAY_COUNT(kWindowSizes);
        width = cfg->window_width;
        height = cfg->window_height;
    } else if (row == ROW_RENDER) {
        presets = kRenderSizes;
        preset_count = ARRAY_COUNT(kRenderSizes);
        width = cfg->render_width;
        height = cfg->render_height;
    } else {
        return 0;
    }
    int count = preset_count < max ? preset_count : max;
    memcpy(out, presets, (size_t)count * sizeof *out);
    int found = 0;
    for (int i = 0; i < count; ++i) {
        if (out[i].width == width && out[i].height == height) {
            found = 1;
            break;
        }
    }
    if (!found && count < max) {
        out[count].width = width;
        out[count].height = height;
        ++count;
    }
    return count;
}

static int ui_dropdown_index(const UiSize *options, int count, int width,
                             int height) {
    for (int i = 0; i < count; ++i) {
        if (options[i].width == width && options[i].height == height) return i;
    }
    return count > 0 ? 0 : -1;
}

static int ui_dropdown_set(HostConfig *cfg, int row, const UiSize *option) {
    if (row == ROW_WINDOW) {
        if (cfg->window_width == option->width &&
            cfg->window_height == option->height)
            return 0;
        cfg->window_width = option->width;
        cfg->window_height = option->height;
        return 1;
    }
    if (row == ROW_RENDER) {
        if (cfg->render_width == option->width &&
            cfg->render_height == option->height)
            return 0;
        cfg->render_width = option->width;
        cfg->render_height = option->height;
        return 1;
    }
    return 0;
}

static void ui_size_label(const UiSize *size, char *out, size_t out_size) {
    if (size->width == 0 && size->height == 0)
        snprintf(out, out_size, "Match window");
    else
        snprintf(out, out_size, "%d x %d", size->width, size->height);
}

static int ui_step_volume(int *value, int direction) {
    int old = *value;
    int volume = old;
    if (direction == 0) direction = 1;
    if (direction < 0)
        volume = ((volume - 1) / 5) * 5;
    else
        volume = ((volume / 5) + 1) * 5;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    *value = volume;
    return volume != old;
}

static int ui_set_volume_percent(HostConfig *cfg, int row, int percent) {
    int *field = volume_field(cfg, row);
    if (!field) return 0;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    int value = ((percent + 2) / 5) * 5;
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    int old = *field;
    *field = value;
    return value != old;
}

static long long size_area(const UiSize *size) {
    return (long long)size->width * (long long)size->height;
}

static int ui_step_size(const UiSize *sizes, int count, int *width, int *height,
                        int direction) {
    int index = -1;
    for (int i = 0; i < count; ++i) {
        if (sizes[i].width == *width && sizes[i].height == *height) {
            index = i;
            break;
        }
    }
    if (index >= 0) {
        index = (index + direction + count) % count;
    } else {
        long long area = (long long)*width * (long long)*height;
        if (direction >= 0) {
            index = 0;
            while (index < count && size_area(&sizes[index]) <= area) ++index;
            if (index >= count) index = 0;
        } else {
            index = count - 1;
            while (index >= 0 && size_area(&sizes[index]) >= area) --index;
            if (index < 0) index = count - 1;
        }
    }
    if (sizes[index].width == *width && sizes[index].height == *height)
        return 0;
    *width = sizes[index].width;
    *height = sizes[index].height;
    return 1;
}

static int ui_step_bool(int *value, int direction) {
    int old = *value ? 1 : 0;
    int next = direction < 0 ? 0 : direction > 0 ? 1 : !old;
    *value = next;
    return next != old;
}

static int ui_adjust_setting(HostConfig *cfg, int row, int direction) {
    switch (row) {
    case ROW_WINDOW:
        return ui_step_size(kWindowSizes, ARRAY_COUNT(kWindowSizes),
                            &cfg->window_width, &cfg->window_height,
                            direction == 0 ? 1 : direction);
    case ROW_RENDER:
        return ui_step_size(kRenderSizes, ARRAY_COUNT(kRenderSizes),
                            &cfg->render_width, &cfg->render_height,
                            direction == 0 ? 1 : direction);
    case ROW_FULLSCREEN:
        return ui_step_bool(&cfg->fullscreen, direction);
    case ROW_MASTER_VOLUME:
    case ROW_MUSIC_VOLUME:
    case ROW_FMV_VOLUME:
    case ROW_SFX_VOLUME: {
        int *field = volume_field(cfg, row);
        return field ? ui_step_volume(field, direction) : 0;
    }
    case ROW_MUTE:
        return ui_step_bool(&cfg->mute, direction);
    case ROW_CLICK_ASSIST:
        return ui_step_bool(&cfg->click_assist, direction);
    case ROW_NATIVE_MIDI:
        return ui_step_bool(&cfg->native_midi, direction);
    default:
        return 0;
    }
}

static void ui_apply_audio(const HostConfig *cfg) {
    float master_gain = cfg->mute ? 0.0f : (float)cfg->master_volume / 100.0f;
    float music_gain = (float)cfg->music_volume / 100.0f;
    hle_dsound_set_master(master_gain);
    hle_dsound_set_bus_gain(HLE_AUDIO_BUS_SFX, (float)cfg->sfx_volume / 100.0f);
    hle_dsound_set_bus_gain(HLE_AUDIO_BUS_MUSIC, music_gain);
    hle_dsound_set_bus_gain(HLE_AUDIO_BUS_FMV, (float)cfg->fmv_volume / 100.0f);
    midi_host_set_master(master_gain * music_gain);
}

static void ui_apply_window_size(const HostConfig *cfg) {
    if (cfg->fullscreen) return;
    SDL_Window *window = hle_screen_sdl_window();
    if (window)
        SDL_SetWindowSize(window, cfg->window_width, cfg->window_height);
}

static void ui_apply_setting(HostConfig *cfg, int row) {
    switch (row) {
    case ROW_WINDOW:
        ui_apply_window_size(cfg);
        fprintf(stderr, "[ui] window size: %dx%d\n", cfg->window_width,
                cfg->window_height);
        break;
    case ROW_RENDER:
        renderer_gl_set_render_resolution(cfg->render_width, cfg->render_height);
        if (cfg->render_width > 0 && cfg->render_height > 0)
            fprintf(stderr, "[ui] render resolution: %dx%d\n",
                    cfg->render_width, cfg->render_height);
        else
            fprintf(stderr, "[ui] render resolution: match window\n");
        break;
    case ROW_FULLSCREEN:
        hle_screen_fullscreen(cfg->fullscreen);
        if (!cfg->fullscreen) ui_apply_window_size(cfg);
        fprintf(stderr, "[ui] fullscreen: %s\n",
                cfg->fullscreen ? "on" : "off");
        break;
    case ROW_MASTER_VOLUME:
    case ROW_MUSIC_VOLUME:
    case ROW_FMV_VOLUME:
    case ROW_SFX_VOLUME:
    case ROW_MUTE:
        ui_apply_audio(cfg);
        fprintf(stderr,
                "[ui] audio: master %d%%%s music %d%% fmv %d%% sfx %d%%\n",
                cfg->master_volume, cfg->mute ? " (muted)" : "",
                cfg->music_volume, cfg->fmv_volume, cfg->sfx_volume);
        break;
    case ROW_CLICK_ASSIST:
        hle_extra_set_click_assist(cfg->click_assist);
        fprintf(stderr, "[ui] click assist: %s\n",
                cfg->click_assist ? "enabled" : "disabled");
        break;
    case ROW_NATIVE_MIDI:
        /* Switching the MIDI implementation while the game owns an open device
         * is unsafe; the applier takes effect on the next launch. */
        fprintf(stderr, "[ui] native MIDI: %s (next start)\n",
                cfg->native_midi ? "WinMM" : "software synth");
        break;
    default:
        break;
    }
}

static void ui_draw_dropdown(SDL_Surface *surface, TTF_Font *font,
                             int x, int y, int width, int height,
                             const char *value) {
    ui_fill(surface, x - 1, y - 1, width + 2, height + 2, 88, 98, 116, 255);
    ui_fill(surface, x, y, width, height, 30, 36, 50, 255);
    int font_height = font ? TTF_FontHeight(font) : 0;
    int ty = y + (height - font_height) / 2;
    if (ty < y) ty = y;
    int arrow_y = y + (height - 10) / 2;
    for (int i = 0; i < 5; ++i)
        ui_fill(surface, x + 7 + i, arrow_y + i * 2, 10 - 2 * i, 2,
                190, 200, 215, 255);
    ui_text(surface, font, x + width - 8, ty, value, 255, 225, 145, 2);
}

static int ui_toggle_state(const HostConfig *cfg, int row) {
    switch (row) {
    case ROW_FULLSCREEN: return cfg->fullscreen != 0;
    case ROW_MUTE: return cfg->mute != 0;
    case ROW_CLICK_ASSIST: return cfg->click_assist != 0;
    case ROW_NATIVE_MIDI: return cfg->native_midi != 0;
    default: return 0;
    }
}

static void ui_draw_toggle(SDL_Surface *surface, int x, int y, int width,
                           int height, int on) {
    ui_fill(surface, x - 1, y - 1, width + 2, height + 2, 18, 22, 32, 255);
    ui_fill(surface, x, y, width, height,
            on ? 58 : 62, on ? 112 : 70, on ? 172 : 88, 255);
    int knob = height - 4;
    int knob_x = on ? x + width - knob - 2 : x + 2;
    ui_fill(surface, knob_x, y + 2, knob, knob, 242, 244, 250, 255);
}

static void ui_draw_slider(SDL_Surface *surface, int x, int y, int width,
                           int height, int value) {
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    ui_fill(surface, x, y, width, height, 61, 69, 86, 255);
    int filled = width * value / 100;
    if (filled > 0)
        ui_fill(surface, x, y, filled, height, 232, 180, 65, 255);
    int knob_width = 12;
    int knob_x = x + filled - knob_width / 2;
    if (knob_x < x - knob_width / 2) knob_x = x - knob_width / 2;
    if (knob_x > x + width - knob_width / 2)
        knob_x = x + width - knob_width / 2;
    ui_fill(surface, knob_x - 1, y - 5, knob_width + 2, height + 10,
            20, 24, 34, 255);
    ui_fill(surface, knob_x, y - 4, knob_width, height + 8,
            250, 220, 105, 255);
}

static void ui_draw_popup(SDL_Surface *surface, TTF_Font *font,
                          int x, int y, int width, const UiSize *options,
                          int count, int selected, int item_height) {
    int height = count * item_height + 4;
    ui_fill(surface, x - 2, y - 2, width + 4, height + 4, 150, 160, 175, 255);
    ui_fill(surface, x, y, width, height, 26, 32, 46, 255);
    int font_height = font ? TTF_FontHeight(font) : 0;
    for (int i = 0; i < count; ++i) {
        int top = y + 2 + i * item_height;
        if (i == selected)
            ui_fill(surface, x + 2, top, width - 4, item_height,
                    52, 92, 156, 255);
        char label[64];
        ui_size_label(&options[i], label, sizeof label);
        int ty = top + (item_height - font_height) / 2;
        if (ty < top) ty = top;
        ui_text(surface, font, x + 10, ty, label, 235, 238, 245, 0);
    }
}

/* ------------------------------------------------------------------------- */
/* In-game overlay. */

#define OVERLAY_WIDTH 640
#define OVERLAY_HEIGHT 480
#define OVERLAY_PANEL_X 88
#define OVERLAY_PANEL_Y 14
#define OVERLAY_PANEL_WIDTH 464
#define OVERLAY_PANEL_HEIGHT 452
#define OVERLAY_ROW_X 104
#define OVERLAY_ROW_WIDTH 432
#define OVERLAY_ROW_HEIGHT 26
#define OVERLAY_ROW_FIRST_Y 74
#define OVERLAY_ROW_STEP 31
#define OVERLAY_CONTROL_X 330
#define OVERLAY_CONTROL_WIDTH 192
#define OVERLAY_SLIDER_WIDTH 140
#define OVERLAY_VALUE_X 522
#define OVERLAY_POPUP_ITEM_HEIGHT 22

static HostConfig g_overlay_cfg;
static char g_overlay_config_path[HOST_CONFIG_PATH_MAX];
static int g_overlay_has_config_path;
static int g_overlay_open;
static int g_overlay_selected;
static int g_overlay_f1_held;
static int g_overlay_installed;
static SDL_Surface *g_overlay_surface;
static unsigned g_overlay_generation;
static int g_overlay_dirty = 1;
static GLuint g_overlay_texture;
static unsigned g_overlay_texture_generation;
static int g_overlay_texture_error;
static UiSize g_overlay_dropdown_options[16];
static int g_overlay_dropdown_count;
static int g_overlay_dropdown_row = -1;
static int g_overlay_dropdown_index;
static int g_overlay_drag_row = -1;
static int g_overlay_in_mouse_filter;
static unsigned g_overlay_pending_window_rows;
static int g_overlay_mouse_x = OVERLAY_WIDTH / 2;
static int g_overlay_mouse_y = OVERLAY_HEIGHT / 2;
static int g_overlay_mouse_visible;
static SDL_Window *g_overlay_window;

static void overlay_set_status(const char *text, int error) {
    snprintf(g_overlay_status, sizeof g_overlay_status, "%s",
             text ? text : "");
    g_overlay_status_error = error;
    g_overlay_dirty = 1;
}

static void overlay_save_settings(void) {
    if (!g_overlay_has_config_path) {
        overlay_set_status("Runtime only (no config file)", 0);
        return;
    }
    char error[256];
    if (host_config_save_settings(g_overlay_config_path, &g_overlay_cfg,
                                  error, sizeof error) == 0) {
        overlay_set_status("Settings saved", 0);
        fprintf(stderr, "[ui] settings saved: %s\n", g_overlay_config_path);
    } else {
        char message[160];
        snprintf(message, sizeof message, "Save failed: %s", error);
        overlay_set_status(message, 1);
        fprintf(stderr, "[ui] settings save failed: %s\n", error);
    }
}

static void overlay_reset_popup(void) {
    g_overlay_dropdown_row = -1;
    g_overlay_dropdown_count = 0;
    g_overlay_dropdown_index = 0;
}

static int overlay_popup_y(int row) {
    return OVERLAY_ROW_FIRST_Y + row * OVERLAY_ROW_STEP +
           OVERLAY_ROW_HEIGHT + 2;
}

static void overlay_commit_row(int row) {
    if (g_overlay_in_mouse_filter &&
        (row == ROW_WINDOW || row == ROW_FULLSCREEN)) {
        /* SDL_SetWindowSize/SDL_SetWindowFullscreen must not run inside SDL's
         * event filter; apply these on the next frame instead. */
        g_overlay_pending_window_rows |= 1u << row;
    } else {
        ui_apply_setting(&g_overlay_cfg, row);
    }
    if (row == ROW_NATIVE_MIDI) {
        if (g_overlay_has_config_path) {
            overlay_save_settings();
            if (!g_overlay_status_error)
                overlay_set_status("Native MIDI saved for next start", 0);
        } else {
            overlay_set_status("Runtime only (no config file)", 0);
        }
    } else if (g_overlay_has_config_path) {
        overlay_save_settings();
    }
    g_overlay_dirty = 1;
}

static void overlay_open(void) {
    if (g_overlay_open) return;
    g_overlay_open = 1;
    g_overlay_selected = 0;
    overlay_reset_popup();
    g_overlay_drag_row = -1;
    g_overlay_mouse_visible = 1;
    int mx = OVERLAY_WIDTH / 2, my = OVERLAY_HEIGHT / 2;
    hle_input_position(&mx, &my);
    if (mx < 0) mx = 0;
    if (mx >= OVERLAY_WIDTH) mx = OVERLAY_WIDTH - 1;
    if (my < 0) my = 0;
    if (my >= OVERLAY_HEIGHT) my = OVERLAY_HEIGHT - 1;
    g_overlay_mouse_x = mx;
    g_overlay_mouse_y = my;
    int bars = 0, fullscreen = 0;
    (void)hle_screen_settings(&bars, &fullscreen);
    g_overlay_cfg.fullscreen = fullscreen ? 1 : 0;
    if (g_overlay_has_config_path)
        overlay_set_status("Settings save automatically", 0);
    else
        overlay_set_status("Runtime only (no config file)", 0);
    g_overlay_dirty = 1;
    fprintf(stderr, "[ui] F1 overlay opened\n");
}

static void overlay_close(void) {
    if (!g_overlay_open) return;
    g_overlay_open = 0;
    overlay_reset_popup();
    g_overlay_drag_row = -1;
    g_overlay_mouse_visible = 0;
    fprintf(stderr, "[ui] F1 overlay closed\n");
}

static void overlay_change_setting(int row, int direction) {
    if (ui_adjust_setting(&g_overlay_cfg, row, direction))
        overlay_commit_row(row);
    g_overlay_dirty = 1;
}

static void overlay_dropdown_open(int row) {
    int count = ui_dropdown_options(&g_overlay_cfg, row,
                                    g_overlay_dropdown_options, 16);
    if (count <= 0) return;
    int width = row == ROW_WINDOW ? g_overlay_cfg.window_width
                                  : g_overlay_cfg.render_width;
    int height = row == ROW_WINDOW ? g_overlay_cfg.window_height
                                   : g_overlay_cfg.render_height;
    g_overlay_dropdown_row = row;
    g_overlay_dropdown_count = count;
    g_overlay_dropdown_index = ui_dropdown_index(
        g_overlay_dropdown_options, count, width, height);
    if (g_overlay_dropdown_index < 0) g_overlay_dropdown_index = 0;
    g_overlay_dirty = 1;
}

static void overlay_dropdown_close(void) {
    overlay_reset_popup();
    g_overlay_dirty = 1;
}

static void overlay_dropdown_select(void) {
    int row = g_overlay_dropdown_row;
    if (row < 0) return;
    int changed = 0;
    if (g_overlay_dropdown_index >= 0 &&
        g_overlay_dropdown_index < g_overlay_dropdown_count)
        changed = ui_dropdown_set(&g_overlay_cfg, row,
                                  &g_overlay_dropdown_options[g_overlay_dropdown_index]);
    overlay_reset_popup();
    if (changed) overlay_commit_row(row);
    else g_overlay_dirty = 1;
}

static void overlay_dropdown_move(int direction) {
    if (g_overlay_dropdown_row < 0 || g_overlay_dropdown_count <= 0) return;
    g_overlay_dropdown_index =
        (g_overlay_dropdown_index + direction + g_overlay_dropdown_count) %
        g_overlay_dropdown_count;
    g_overlay_dirty = 1;
}

static void overlay_key_event(int scancode, int down) {
    if (scancode == SDL_SCANCODE_F1) {
        if (!down) {
            g_overlay_f1_held = 0;
            return;
        }
        if (g_overlay_f1_held) return;
        g_overlay_f1_held = 1;
        if (g_overlay_open) overlay_close();
        else overlay_open();
        return;
    }
    if (!g_overlay_open) return;
    if (!down) return;

    if (g_overlay_dropdown_row >= 0) {
        switch (scancode) {
        case SDL_SCANCODE_ESCAPE: overlay_dropdown_close(); break;
        case SDL_SCANCODE_UP: overlay_dropdown_move(-1); break;
        case SDL_SCANCODE_DOWN: overlay_dropdown_move(1); break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
        case SDL_SCANCODE_SPACE:
            overlay_dropdown_select();
            break;
        default:
            break;
        }
        return;
    }

    switch (scancode) {
    case SDL_SCANCODE_ESCAPE:
        overlay_close();
        break;
    case SDL_SCANCODE_UP:
        g_overlay_selected = (g_overlay_selected + ROW_COUNT - 1) % ROW_COUNT;
        g_overlay_dirty = 1;
        break;
    case SDL_SCANCODE_DOWN:
        g_overlay_selected = (g_overlay_selected + 1) % ROW_COUNT;
        g_overlay_dirty = 1;
        break;
    case SDL_SCANCODE_LEFT:
        overlay_change_setting(g_overlay_selected, -1);
        break;
    case SDL_SCANCODE_RIGHT:
        overlay_change_setting(g_overlay_selected, 1);
        break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_SPACE:
        if (row_control(g_overlay_selected) == CONTROL_DROPDOWN)
            overlay_dropdown_open(g_overlay_selected);
        else
            overlay_change_setting(g_overlay_selected, 0);
        break;
    case SDL_SCANCODE_F11:
        overlay_change_setting(ROW_FULLSCREEN, 0);
        break;
    case SDL_SCANCODE_F12:
        break;
    default:
        break;
    }
}

static int host_ui_key_hook(int scancode, int down) {
    if (g_overlay_open) {
        overlay_key_event(scancode, down);
        return 1;
    }
    if (scancode == SDL_SCANCODE_F1) {
        overlay_key_event(scancode, down);
        return 1;
    }
    return 0;
}

static int overlay_row_at_y(int y) {
    for (int row = 0; row < ROW_COUNT; ++row) {
        int top = OVERLAY_ROW_FIRST_Y + row * OVERLAY_ROW_STEP;
        if (y >= top - 2 && y < top + OVERLAY_ROW_HEIGHT) return row;
    }
    return -1;
}

static int overlay_popup_option_at(int x, int y) {
    if (g_overlay_dropdown_row < 0) return -1;
    int top = overlay_popup_y(g_overlay_dropdown_row) + 2;
    if (x < OVERLAY_CONTROL_X || x >= OVERLAY_CONTROL_X + OVERLAY_CONTROL_WIDTH)
        return -1;
    if (y < top || y >= top + g_overlay_dropdown_count * OVERLAY_POPUP_ITEM_HEIGHT)
        return -1;
    int option = (y - top) / OVERLAY_POPUP_ITEM_HEIGHT;
    return option >= 0 && option < g_overlay_dropdown_count ? option : -1;
}

static void overlay_map_mouse(int wx, int wy, int *gx, int *gy) {
    int window_width = OVERLAY_WIDTH, window_height = OVERLAY_HEIGHT;
    if (g_overlay_window)
        SDL_GetWindowSize(g_overlay_window, &window_width, &window_height);
    if (window_width <= 0) window_width = OVERLAY_WIDTH;
    if (window_height <= 0) window_height = OVERLAY_HEIGHT;
    long long x = (long long)wx * OVERLAY_WIDTH / window_width;
    long long y = (long long)wy * OVERLAY_HEIGHT / window_height;
    if (x < 0) x = 0;
    if (x >= OVERLAY_WIDTH) x = OVERLAY_WIDTH - 1;
    if (y < 0) y = 0;
    if (y >= OVERLAY_HEIGHT) y = OVERLAY_HEIGHT - 1;
    *gx = (int)x;
    *gy = (int)y;
}

static int overlay_apply_slider_mouse(int row, int x) {
    if (row < 0 || row_control(row) != CONTROL_SLIDER) return 0;
    int percent = (x - OVERLAY_CONTROL_X) * 100 / OVERLAY_SLIDER_WIDTH;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (!ui_set_volume_percent(&g_overlay_cfg, row, percent)) return 0;
    ui_apply_setting(&g_overlay_cfg, row);
    g_overlay_dirty = 1;
    return 1;
}

static void overlay_mouse_down(int x, int y) {
    g_overlay_mouse_x = x;
    g_overlay_mouse_y = y;
    if (g_overlay_dropdown_row >= 0) {
        int option = overlay_popup_option_at(x, y);
        if (option >= 0) {
            g_overlay_dropdown_index = option;
            overlay_dropdown_select();
        } else {
            overlay_dropdown_close();
        }
        return;
    }
    int row = overlay_row_at_y(y);
    if (row < 0) return;
    g_overlay_selected = row;
    g_overlay_dirty = 1;
    switch (row_control(row)) {
    case CONTROL_DROPDOWN:
        if (x >= OVERLAY_CONTROL_X - 8 && x <= OVERLAY_VALUE_X + 4)
            overlay_dropdown_open(row);
        break;
    case CONTROL_SLIDER:
        if (x >= OVERLAY_CONTROL_X - 8 &&
            x <= OVERLAY_CONTROL_X + OVERLAY_SLIDER_WIDTH + 8) {
            overlay_apply_slider_mouse(row, x);
            g_overlay_drag_row = row;
        }
        break;
    case CONTROL_TOGGLE:
        overlay_change_setting(row, 0);
        break;
    default:
        break;
    }
}

static void overlay_mouse_up(void) {
    if (g_overlay_drag_row < 0) return;
    g_overlay_drag_row = -1;
    if (g_overlay_has_config_path) overlay_save_settings();
    g_overlay_dirty = 1;
}

static int host_ui_event_filter(void *userdata, SDL_Event *event) {
    (void)userdata;
    if (!g_overlay_open) return 1;
    int x, y;
    switch (event->type) {
    case SDL_MOUSEMOTION:
        overlay_map_mouse(event->motion.x, event->motion.y, &x, &y);
        g_overlay_mouse_x = x;
        g_overlay_mouse_y = y;
        if (g_overlay_drag_row >= 0)
            overlay_apply_slider_mouse(g_overlay_drag_row, x);
        return 0;
    case SDL_MOUSEBUTTONDOWN:
        if (event->button.button == SDL_BUTTON_LEFT) {
            overlay_map_mouse(event->button.x, event->button.y, &x, &y);
            g_overlay_in_mouse_filter = 1;
            overlay_mouse_down(x, y);
            g_overlay_in_mouse_filter = 0;
        }
        return 0;
    case SDL_MOUSEBUTTONUP:
        if (event->button.button == SDL_BUTTON_LEFT) {
            overlay_map_mouse(event->button.x, event->button.y, &x, &y);
            g_overlay_mouse_x = x;
            g_overlay_mouse_y = y;
            overlay_mouse_up();
        }
        return 0;
    case SDL_MOUSEWHEEL:
        return 0;
    default:
        return 1;
    }
}

static void overlay_rebuild_surface(void) {
    if (!g_overlay_surface) {
        g_overlay_surface = SDL_CreateRGBSurfaceWithFormat(
            0, OVERLAY_WIDTH, OVERLAY_HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
        if (!g_overlay_surface) {
            fprintf(stderr, "[ui] cannot create overlay surface: %s\n",
                    SDL_GetError());
            return;
        }
    }
    ui_ensure_fonts();

    SDL_FillRect(g_overlay_surface, NULL,
                 SDL_MapRGBA(g_overlay_surface->format, 0, 0, 0, 0));
    ui_fill(g_overlay_surface, 0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT, 0, 0, 0, 235);
    ui_fill(g_overlay_surface, OVERLAY_PANEL_X - 2, OVERLAY_PANEL_Y - 2,
            OVERLAY_PANEL_WIDTH + 4, OVERLAY_PANEL_HEIGHT + 4,
            150, 160, 175, 255);
    ui_fill(g_overlay_surface, OVERLAY_PANEL_X, OVERLAY_PANEL_Y,
            OVERLAY_PANEL_WIDTH, OVERLAY_PANEL_HEIGHT, 18, 22, 30, 255);

    ui_text(g_overlay_surface, g_ttf_title, OVERLAY_WIDTH / 2, 18,
            "LEGO Chess Settings", 255, 210, 80, 1);
    ui_text(g_overlay_surface, g_ttf_body, OVERLAY_WIDTH / 2, 46,
            "F1 or Esc closes", 170, 180, 195, 1);

    int font_height = g_ttf_body ? TTF_FontHeight(g_ttf_body) : 0;
    for (int row = 0; row < ROW_COUNT; ++row) {
        int top = OVERLAY_ROW_FIRST_Y + row * OVERLAY_ROW_STEP;
        int text_y = top + (OVERLAY_ROW_HEIGHT - font_height) / 2;
        if (text_y < top) text_y = top;
        if (row == g_overlay_selected)
            ui_fill(g_overlay_surface, OVERLAY_ROW_X, top - 2,
                    OVERLAY_ROW_WIDTH, OVERLAY_ROW_HEIGHT, 42, 82, 145, 255);
        ui_text(g_overlay_surface, g_ttf_body, 112, text_y, row_label(row),
                235, 238, 245, 0);
        char value[64];
        row_value(&g_overlay_cfg, row, value, sizeof value);
        switch (row_control(row)) {
        case CONTROL_DROPDOWN:
            ui_draw_dropdown(g_overlay_surface, g_ttf_body,
                             OVERLAY_CONTROL_X, top + 2, OVERLAY_CONTROL_WIDTH,
                             22, value);
            break;
        case CONTROL_SLIDER:
            ui_draw_slider(g_overlay_surface, OVERLAY_CONTROL_X, top + 10,
                           OVERLAY_SLIDER_WIDTH, 5, volume_value(&g_overlay_cfg, row));
            ui_text(g_overlay_surface, g_ttf_body, OVERLAY_VALUE_X, text_y, value,
                    255, 225, 145, 2);
            break;
        default:
            ui_draw_toggle(g_overlay_surface, OVERLAY_CONTROL_X, top + 6,
                           34, 14, ui_toggle_state(&g_overlay_cfg, row));
            ui_text(g_overlay_surface, g_ttf_body, OVERLAY_VALUE_X, text_y, value,
                    255, 225, 145, 2);
            break;
        }
    }

    if (g_overlay_dropdown_row >= 0) {
        ui_text(g_overlay_surface, g_ttf_body, OVERLAY_WIDTH / 2, 392,
                "Up/Down choose  -  Enter select  -  Esc cancel",
                170, 180, 195, 1);
    } else {
        ui_text(g_overlay_surface, g_ttf_body, OVERLAY_WIDTH / 2, 392,
                "Up/Down select  -  Left/Right adjust  -  Enter open/toggle",
                170, 180, 195, 1);
    }
    ui_text(g_overlay_surface, g_ttf_body, OVERLAY_WIDTH / 2, 414,
            "Mouse: click controls or drag sliders", 140, 150, 168, 1);
    ui_text(g_overlay_surface, g_ttf_body, OVERLAY_WIDTH / 2, 438,
            g_overlay_status, g_overlay_status_error ? 255 : 170,
            g_overlay_status_error ? 110 : 180,
            g_overlay_status_error ? 110 : 195, 1);

    if (g_overlay_dropdown_row >= 0)
        ui_draw_popup(g_overlay_surface, g_ttf_body, OVERLAY_CONTROL_X,
                      overlay_popup_y(g_overlay_dropdown_row),
                      OVERLAY_CONTROL_WIDTH, g_overlay_dropdown_options,
                      g_overlay_dropdown_count, g_overlay_dropdown_index,
                      OVERLAY_POPUP_ITEM_HEIGHT);

    ++g_overlay_generation;
    g_overlay_dirty = 0;
}

void host_ui_setup_overlay(const HostConfig *cfg, const char *config_path) {
    if (!cfg) return;
    g_overlay_cfg = *cfg;
    if (g_overlay_cfg.click_assist < 0) g_overlay_cfg.click_assist = 0;
    if (g_overlay_cfg.native_midi < 0) g_overlay_cfg.native_midi = 0;
    g_overlay_window = hle_screen_sdl_window();
    g_overlay_has_config_path = 0;
    if (config_path && *config_path &&
        strlen(config_path) < sizeof g_overlay_config_path) {
        strcpy(g_overlay_config_path, config_path);
        g_overlay_has_config_path = 1;
    }
    if (!g_overlay_installed) {
        hle_screen_key_hook = host_ui_key_hook;
        SDL_SetEventFilter(host_ui_event_filter, NULL);
        g_overlay_installed = 1;
        fprintf(stderr, "[ui] F1 settings overlay ready\n");
    }
    if (getenv("LEGOCHESS_UI_OPEN_OVERLAY")) overlay_open();
}

static void overlay_draw_cursor_gl(void) {
    float x = (float)g_overlay_mouse_x;
    float y = (float)g_overlay_mouse_y;
    glDisable(GL_TEXTURE_2D);
    glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
    glBegin(GL_TRIANGLES);
    glVertex2f(x - 1.0f, y - 1.0f);
    glVertex2f(x - 1.0f, y + 20.0f);
    glVertex2f(x + 17.0f, y + 14.0f);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_TRIANGLES);
    glVertex2f(x, y);
    glVertex2f(x, y + 17.0f);
    glVertex2f(x + 13.0f, y + 13.0f);
    glEnd();
}

void host_ui_overlay_draw_gl(void) {
    if (g_overlay_pending_window_rows) {
        unsigned pending = g_overlay_pending_window_rows;
        g_overlay_pending_window_rows = 0;
        for (int row = 0; row < ROW_COUNT; ++row) {
            if (pending & (1u << row)) ui_apply_setting(&g_overlay_cfg, row);
        }
        g_overlay_dirty = 1;
    }
    if (!g_overlay_open) return;
    if (g_overlay_dirty || !g_overlay_surface) overlay_rebuild_surface();
    if (!g_overlay_surface) return;

    if (!g_overlay_texture && g_overlay_texture_error) return;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT |
                 GL_TEXTURE_BIT | GL_CURRENT_BIT | GL_SCISSOR_BIT |
                 GL_PIXEL_MODE_BIT);
    GLint previous_mode = GL_MODELVIEW;
    glGetIntegerv(GL_MATRIX_MODE, &previous_mode);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, OVERLAY_WIDTH, OVERLAY_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    if (!g_overlay_texture || g_overlay_texture_generation != g_overlay_generation) {
        if (!g_overlay_texture) glGenTextures(1, &g_overlay_texture);
        if (!g_overlay_texture) {
            g_overlay_texture_error = 1;
            goto done;
        }
        glBindTexture(GL_TEXTURE_2D, g_overlay_texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        GLint old_align = 1, old_row_length = 0;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &old_align);
        glGetIntegerv(GL_UNPACK_ROW_LENGTH, &old_row_length);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, g_overlay_surface->pitch / 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g_overlay_surface->w,
                     g_overlay_surface->h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     g_overlay_surface->pixels);
        glPixelStorei(GL_UNPACK_ALIGNMENT, old_align);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, old_row_length);
        g_overlay_texture_generation = g_overlay_generation;
    } else {
        glBindTexture(GL_TEXTURE_2D, g_overlay_texture);
    }

    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f((float)OVERLAY_WIDTH, 0.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f((float)OVERLAY_WIDTH, (float)OVERLAY_HEIGHT);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, (float)OVERLAY_HEIGHT);
    glEnd();

    if (g_overlay_mouse_visible) overlay_draw_cursor_gl();

done:
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(previous_mode);
    glPopAttrib();
}

/* ------------------------------------------------------------------------- */
/* GUI launcher. */

#define LAUNCHER_WIDTH 940
#define LAUNCHER_HEIGHT 760
#define LAUNCHER_PANEL_X 25
#define LAUNCHER_PANEL_Y 18
#define LAUNCHER_PANEL_WIDTH 890
#define LAUNCHER_PANEL_HEIGHT 724
#define LAUNCHER_ROW_X 45
#define LAUNCHER_ROW_WIDTH 850
#define LAUNCHER_ROW_HEIGHT 36
#define LAUNCHER_ROW_FIRST_Y 130
#define LAUNCHER_ROW_STEP 43
#define LAUNCHER_CONTROL_X 620
#define LAUNCHER_CONTROL_WIDTH 230
#define LAUNCHER_SLIDER_WIDTH 160
#define LAUNCHER_VALUE_X 850
#define LAUNCHER_POPUP_ITEM_HEIGHT 26
#define LAUNCHER_PLAY_X 300
#define LAUNCHER_PLAY_Y 584
#define LAUNCHER_PLAY_WIDTH 150
#define LAUNCHER_PLAY_HEIGHT 48
#define LAUNCHER_QUIT_X 490
#define LAUNCHER_QUIT_Y 584
#define LAUNCHER_QUIT_WIDTH 150
#define LAUNCHER_QUIT_HEIGHT 48
#define LAUNCHER_PLAY_ROW ROW_COUNT
#define LAUNCHER_QUIT_ROW (ROW_COUNT + 1)
#define LAUNCHER_SELECT_COUNT (ROW_COUNT + 2)

static HostConfig g_launcher_cfg;
static char g_launcher_config_path[HOST_CONFIG_PATH_MAX];
static char g_launcher_self_path[HOST_CONFIG_PATH_MAX];
static int g_launcher_selected;
static int g_launcher_ready;
static int g_launcher_dirty = 1;
static char g_launcher_status[256];
static int g_launcher_status_error;
static SDL_Surface *g_launcher_surface;
static TTF_Font *g_launcher_title_font;
static TTF_Font *g_launcher_body_font;
static TTF_Font *g_launcher_small_font;
static UiSize g_launcher_dropdown_options[16];
static int g_launcher_dropdown_count;
static int g_launcher_dropdown_row = -1;
static int g_launcher_dropdown_index;
static int g_launcher_drag_row = -1;

static int ui_file_exists(const char *path) {
    if (!path || !*path) return 0;
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           !(attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
#endif
}

static int ui_directory_exists(const char *path) {
    if (!path || !*path) return 0;
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
#endif
}

static const char *ui_basename(const char *path) {
    if (!path) return "";
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base;
}

static void ui_directory_of(const char *path, char *out, size_t out_size) {
    if (!path || !*path) {
        if (out_size) out[0] = '\0';
        return;
    }
    snprintf(out, out_size, "%s", path);
    char *slash = strrchr(out, '/');
    char *backslash = strrchr(out, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    if (!slash) {
        snprintf(out, out_size, ".");
    } else if (slash == out) {
        slash[1] = '\0';
    } else {
        *slash = '\0';
    }
}

static void launcher_set_status(const char *text, int error) {
    snprintf(g_launcher_status, sizeof g_launcher_status, "%s",
             text ? text : "");
    g_launcher_status_error = error;
    g_launcher_dirty = 1;
}

static int launcher_validate_paths(void) {
    g_launcher_ready = 0;
    if (!g_launcher_cfg.have_exe ||
        !ui_file_exists(g_launcher_cfg.exe)) {
        launcher_set_status("Game executable not found - check legochess.ini", 1);
        return 0;
    }
    if (!g_launcher_cfg.have_data ||
        !ui_directory_exists(g_launcher_cfg.data)) {
        launcher_set_status("Game data directory not found - check legochess.ini", 1);
        return 0;
    }
    g_launcher_ready = 1;
    if (g_launcher_status_error)
        launcher_set_status("Ready to launch", 0);
    return 1;
}

static int launcher_save_settings(void) {
    char error[256];
    if (!g_launcher_config_path[0]) {
        launcher_set_status("No config file selected", 1);
        return 0;
    }
    if (host_config_save_settings(g_launcher_config_path, &g_launcher_cfg,
                                  error, sizeof error) != 0) {
        char message[200];
        snprintf(message, sizeof message, "Save failed: %s", error);
        launcher_set_status(message, 1);
        return 0;
    }
    if (g_launcher_ready) launcher_set_status("Settings saved", 0);
    fprintf(stderr, "[launcher] settings saved: %s\n",
            g_launcher_config_path);
    return 1;
}

static int launcher_spawn(void) {
    if (!g_launcher_self_path[0] || !g_launcher_config_path[0]) {
        launcher_set_status("No host executable selected", 1);
        return 0;
    }
    char working_directory[4096];
    ui_directory_of(g_launcher_config_path, working_directory,
                    sizeof working_directory);
#ifdef _WIN32
    char command[8192];
    if (snprintf(command, sizeof command, "\"%s\" --config \"%s\"",
                 g_launcher_self_path, g_launcher_config_path) >=
        (int)sizeof command) {
        launcher_set_status("Launch command is too long", 1);
        return 0;
    }
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    ZeroMemory(&startup, sizeof startup);
    startup.cb = sizeof startup;
    BOOL ok = CreateProcessA(g_launcher_self_path, command, NULL, NULL, FALSE,
                             CREATE_NO_WINDOW, NULL, working_directory,
                             &startup, &process);
    if (!ok) {
        char message[128];
        snprintf(message, sizeof message, "Could not launch host (Windows error %lu)",
                 (unsigned long)GetLastError());
        launcher_set_status(message, 1);
        fprintf(stderr, "[launcher] CreateProcess failed: %lu\n",
                (unsigned long)GetLastError());
        return 0;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    fprintf(stderr, "[launcher] spawned host %s\n", g_launcher_self_path);
    return 1;
#else
    pid_t pid = fork();
    if (pid < 0) {
        perror("[launcher] fork");
        launcher_set_status("Could not launch host", 1);
        return 0;
    }
    if (pid == 0) {
        setsid();
        if (working_directory[0] && chdir(working_directory) != 0)
            _exit(127);
        execl(g_launcher_self_path, g_launcher_self_path, "--config",
              g_launcher_config_path, (char *)NULL);
        _exit(127);
    }
    fprintf(stderr, "[launcher] spawned host %s\n", g_launcher_self_path);
    return 1;
#endif
}

static void launcher_adjust(int row, int direction) {
    if (ui_adjust_setting(&g_launcher_cfg, row, direction)) {
        launcher_save_settings();
        g_launcher_dirty = 1;
    }
}

static int launcher_rect_hit(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void launcher_reset_popup(void) {
    g_launcher_dropdown_row = -1;
    g_launcher_dropdown_count = 0;
    g_launcher_dropdown_index = 0;
}

static int launcher_popup_y(int row) {
    return LAUNCHER_ROW_FIRST_Y + row * LAUNCHER_ROW_STEP +
           LAUNCHER_ROW_HEIGHT + 2;
}

static int launcher_row_at_y(int y) {
    for (int row = 0; row < ROW_COUNT; ++row) {
        int top = LAUNCHER_ROW_FIRST_Y + row * LAUNCHER_ROW_STEP;
        if (y >= top - 4 && y < top + LAUNCHER_ROW_HEIGHT) return row;
    }
    return -1;
}

static int launcher_popup_option_at(int x, int y) {
    if (g_launcher_dropdown_row < 0) return -1;
    int top = launcher_popup_y(g_launcher_dropdown_row) + 2;
    if (x < LAUNCHER_CONTROL_X ||
        x >= LAUNCHER_CONTROL_X + LAUNCHER_CONTROL_WIDTH)
        return -1;
    if (y < top || y >= top + g_launcher_dropdown_count * LAUNCHER_POPUP_ITEM_HEIGHT)
        return -1;
    int option = (y - top) / LAUNCHER_POPUP_ITEM_HEIGHT;
    return option >= 0 && option < g_launcher_dropdown_count ? option : -1;
}

static void launcher_dropdown_open(int row) {
    int count = ui_dropdown_options(&g_launcher_cfg, row,
                                    g_launcher_dropdown_options, 16);
    if (count <= 0) return;
    int width = row == ROW_WINDOW ? g_launcher_cfg.window_width
                                  : g_launcher_cfg.render_width;
    int height = row == ROW_WINDOW ? g_launcher_cfg.window_height
                                   : g_launcher_cfg.render_height;
    g_launcher_dropdown_row = row;
    g_launcher_dropdown_count = count;
    g_launcher_dropdown_index = ui_dropdown_index(
        g_launcher_dropdown_options, count, width, height);
    if (g_launcher_dropdown_index < 0) g_launcher_dropdown_index = 0;
    g_launcher_dirty = 1;
}

static void launcher_dropdown_close(void) {
    launcher_reset_popup();
    g_launcher_dirty = 1;
}

static void launcher_dropdown_select(void) {
    int row = g_launcher_dropdown_row;
    if (row < 0) return;
    int changed = 0;
    if (g_launcher_dropdown_index >= 0 &&
        g_launcher_dropdown_index < g_launcher_dropdown_count)
        changed = ui_dropdown_set(&g_launcher_cfg, row,
                                  &g_launcher_dropdown_options[g_launcher_dropdown_index]);
    launcher_reset_popup();
    if (changed) launcher_save_settings();
    g_launcher_dirty = 1;
}

static void launcher_dropdown_move(int direction) {
    if (g_launcher_dropdown_row < 0 || g_launcher_dropdown_count <= 0) return;
    g_launcher_dropdown_index =
        (g_launcher_dropdown_index + direction + g_launcher_dropdown_count) %
        g_launcher_dropdown_count;
    g_launcher_dirty = 1;
}

static int launcher_apply_slider_mouse(int row, int x) {
    if (row < 0 || row_control(row) != CONTROL_SLIDER) return 0;
    int percent = (x - LAUNCHER_CONTROL_X) * 100 / LAUNCHER_SLIDER_WIDTH;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (!ui_set_volume_percent(&g_launcher_cfg, row, percent)) return 0;
    g_launcher_dirty = 1;
    return 1;
}

static void launcher_render(void) {
    if (!g_launcher_surface) {
        g_launcher_surface = SDL_CreateRGBSurfaceWithFormat(
            0, LAUNCHER_WIDTH, LAUNCHER_HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
        if (!g_launcher_surface) {
            fprintf(stderr, "[launcher] cannot create UI surface: %s\n",
                    SDL_GetError());
            return;
        }
    }
    if (!g_launcher_title_font) g_launcher_title_font = ui_open_font(32);
    if (!g_launcher_body_font) g_launcher_body_font = ui_open_font(18);
    if (!g_launcher_small_font) g_launcher_small_font = ui_open_font(15);

    SDL_FillRect(g_launcher_surface, NULL,
                 SDL_MapRGBA(g_launcher_surface->format, 10, 12, 18, 255));
    ui_fill(g_launcher_surface, LAUNCHER_PANEL_X, LAUNCHER_PANEL_Y,
            LAUNCHER_PANEL_WIDTH, LAUNCHER_PANEL_HEIGHT, 24, 30, 42, 255);
    ui_fill(g_launcher_surface, LAUNCHER_PANEL_X, LAUNCHER_PANEL_Y,
            LAUNCHER_PANEL_WIDTH, 3, 245, 192, 48, 255);

    ui_text(g_launcher_surface, g_launcher_title_font, LAUNCHER_WIDTH / 2, 22,
            "LEGO Chess Port", 255, 210, 80, 1);
    ui_text(g_launcher_surface, g_launcher_body_font, LAUNCHER_WIDTH / 2, 64,
            "Settings launcher", 175, 185, 200, 1);

    char info[1024];
    const char *exe_name = g_launcher_cfg.have_exe
        ? ui_basename(g_launcher_cfg.exe) : "(not configured)";
    const char *data_name = g_launcher_cfg.have_data
        ? ui_basename(g_launcher_cfg.data) : "(not configured)";
    snprintf(info, sizeof info, "Game: %s    Data: %s", exe_name, data_name);
    ui_text(g_launcher_surface, g_launcher_small_font, LAUNCHER_WIDTH / 2, 94,
            info, 145, 160, 180, 1);

    int font_height = g_launcher_body_font ? TTF_FontHeight(g_launcher_body_font) : 0;
    for (int row = 0; row < ROW_COUNT; ++row) {
        int top = LAUNCHER_ROW_FIRST_Y + row * LAUNCHER_ROW_STEP;
        int text_y = top + (LAUNCHER_ROW_HEIGHT - font_height) / 2;
        if (text_y < top) text_y = top;
        if (row == g_launcher_selected)
            ui_fill(g_launcher_surface, LAUNCHER_ROW_X, top - 4,
                    LAUNCHER_ROW_WIDTH, LAUNCHER_ROW_HEIGHT, 38, 76, 135, 255);
        ui_text(g_launcher_surface, g_launcher_body_font, 78, text_y,
                row_label(row), 235, 238, 245, 0);
        char value[64];
        row_value(&g_launcher_cfg, row, value, sizeof value);
        switch (row_control(row)) {
        case CONTROL_DROPDOWN:
            ui_draw_dropdown(g_launcher_surface, g_launcher_body_font,
                             LAUNCHER_CONTROL_X, top + 3,
                             LAUNCHER_CONTROL_WIDTH, 30, value);
            break;
        case CONTROL_SLIDER:
            ui_draw_slider(g_launcher_surface, LAUNCHER_CONTROL_X, top + 16,
                           LAUNCHER_SLIDER_WIDTH, 6,
                           volume_value(&g_launcher_cfg, row));
            ui_text(g_launcher_surface, g_launcher_body_font,
                    LAUNCHER_VALUE_X, text_y, value, 255, 225, 145, 2);
            break;
        default:
            ui_draw_toggle(g_launcher_surface, LAUNCHER_CONTROL_X, top + 10,
                           40, 16, ui_toggle_state(&g_launcher_cfg, row));
            ui_text(g_launcher_surface, g_launcher_body_font,
                    LAUNCHER_VALUE_X, text_y, value, 255, 225, 145, 2);
            break;
        }
    }

    int play_focus = g_launcher_selected == LAUNCHER_PLAY_ROW;
    int quit_focus = g_launcher_selected == LAUNCHER_QUIT_ROW;
    if (play_focus)
        ui_fill(g_launcher_surface, LAUNCHER_PLAY_X - 3, LAUNCHER_PLAY_Y - 3,
                LAUNCHER_PLAY_WIDTH + 6, LAUNCHER_PLAY_HEIGHT + 6,
                255, 210, 80, 255);
    ui_fill(g_launcher_surface, LAUNCHER_PLAY_X, LAUNCHER_PLAY_Y,
            LAUNCHER_PLAY_WIDTH, LAUNCHER_PLAY_HEIGHT,
            g_launcher_ready ? 46 : 80, g_launcher_ready ? 125 : 85,
            g_launcher_ready ? 72 : 90, 255);
    int button_text_y = LAUNCHER_PLAY_Y +
                        (LAUNCHER_PLAY_HEIGHT - font_height) / 2;
    if (button_text_y < LAUNCHER_PLAY_Y) button_text_y = LAUNCHER_PLAY_Y;
    ui_text(g_launcher_surface, g_launcher_body_font,
            LAUNCHER_PLAY_X + LAUNCHER_PLAY_WIDTH / 2, button_text_y,
            "Play", 255, 255, 255, 1);

    if (quit_focus)
        ui_fill(g_launcher_surface, LAUNCHER_QUIT_X - 3, LAUNCHER_QUIT_Y - 3,
                LAUNCHER_QUIT_WIDTH + 6, LAUNCHER_QUIT_HEIGHT + 6,
                255, 210, 80, 255);
    ui_fill(g_launcher_surface, LAUNCHER_QUIT_X, LAUNCHER_QUIT_Y,
            LAUNCHER_QUIT_WIDTH, LAUNCHER_QUIT_HEIGHT, 125, 55, 55, 255);
    ui_text(g_launcher_surface, g_launcher_body_font,
            LAUNCHER_QUIT_X + LAUNCHER_QUIT_WIDTH / 2,
            LAUNCHER_QUIT_Y + (LAUNCHER_QUIT_HEIGHT - font_height) / 2,
            "Quit", 255, 255, 255, 1);

    if (g_launcher_dropdown_row >= 0) {
        ui_text(g_launcher_surface, g_launcher_small_font, LAUNCHER_WIDTH / 2,
                650, "Up/Down choose  -  Enter select  -  Esc cancel",
                165, 175, 190, 1);
    } else {
        ui_text(g_launcher_surface, g_launcher_small_font, LAUNCHER_WIDTH / 2,
                650,
                "Up/Down select  -  Left/Right adjust  -  Enter open/toggle  -  Esc quit",
                165, 175, 190, 1);
    }
    ui_text(g_launcher_surface, g_launcher_small_font, LAUNCHER_WIDTH / 2, 676,
            g_launcher_status, g_launcher_status_error ? 255 : 170,
            g_launcher_status_error ? 110 : 185,
            g_launcher_status_error ? 110 : 200, 1);
    ui_text(g_launcher_surface, g_launcher_small_font, LAUNCHER_WIDTH / 2, 702,
            "Mouse: click controls or drag sliders  -  F1 in game opens quick settings",
            120, 135, 155, 1);

    if (g_launcher_dropdown_row >= 0)
        ui_draw_popup(g_launcher_surface, g_launcher_body_font,
                      LAUNCHER_CONTROL_X,
                      launcher_popup_y(g_launcher_dropdown_row),
                      LAUNCHER_CONTROL_WIDTH, g_launcher_dropdown_options,
                      g_launcher_dropdown_count, g_launcher_dropdown_index,
                      LAUNCHER_POPUP_ITEM_HEIGHT);

    g_launcher_dirty = 0;
}

static int launcher_activate(int selection) {
    if (selection == LAUNCHER_PLAY_ROW) {
        if (!launcher_validate_paths() || !g_launcher_ready) return 0;
        if (!launcher_save_settings()) return 0;
        if (!launcher_spawn()) return 0;
        return 1;
    }
    if (selection == LAUNCHER_QUIT_ROW) {
        return 1;
    }
    if (selection >= 0 && selection < ROW_COUNT) {
        if (row_control(selection) == CONTROL_DROPDOWN)
            launcher_dropdown_open(selection);
        else
            launcher_adjust(selection, 0);
    }
    return 0;
}

static int launcher_mouse_down(int x, int y) {
    if (g_launcher_dropdown_row >= 0) {
        int option = launcher_popup_option_at(x, y);
        if (option >= 0) {
            g_launcher_dropdown_index = option;
            launcher_dropdown_select();
        } else {
            launcher_dropdown_close();
        }
        return 0;
    }
    if (launcher_rect_hit(x, y, LAUNCHER_PLAY_X, LAUNCHER_PLAY_Y,
                          LAUNCHER_PLAY_WIDTH, LAUNCHER_PLAY_HEIGHT)) {
        g_launcher_selected = LAUNCHER_PLAY_ROW;
        g_launcher_dirty = 1;
        return launcher_activate(LAUNCHER_PLAY_ROW);
    }
    if (launcher_rect_hit(x, y, LAUNCHER_QUIT_X, LAUNCHER_QUIT_Y,
                          LAUNCHER_QUIT_WIDTH, LAUNCHER_QUIT_HEIGHT)) {
        g_launcher_selected = LAUNCHER_QUIT_ROW;
        g_launcher_dirty = 1;
        return 1;
    }
    int row = launcher_row_at_y(y);
    if (row < 0) return 0;
    g_launcher_selected = row;
    g_launcher_dirty = 1;
    switch (row_control(row)) {
    case CONTROL_DROPDOWN:
        launcher_dropdown_open(row);
        break;
    case CONTROL_SLIDER:
        if (x >= LAUNCHER_CONTROL_X - 8 &&
            x <= LAUNCHER_CONTROL_X + LAUNCHER_SLIDER_WIDTH + 8) {
            launcher_apply_slider_mouse(row, x);
            g_launcher_drag_row = row;
        }
        break;
    case CONTROL_TOGGLE:
        launcher_adjust(row, 0);
        break;
    default:
        break;
    }
    return 0;
}

static void launcher_handle_event(const SDL_Event *event, int *running) {
    switch (event->type) {
    case SDL_QUIT:
        *running = 0;
        break;
    case SDL_WINDOWEVENT:
        if (event->window.event == SDL_WINDOWEVENT_EXPOSED)
            g_launcher_dirty = 1;
        break;
    case SDL_KEYDOWN: {
        int scancode = event->key.keysym.scancode;
        if (g_launcher_dropdown_row >= 0) {
            switch (scancode) {
            case SDL_SCANCODE_ESCAPE:
                launcher_dropdown_close();
                break;
            case SDL_SCANCODE_UP:
                launcher_dropdown_move(-1);
                break;
            case SDL_SCANCODE_DOWN:
                launcher_dropdown_move(1);
                break;
            case SDL_SCANCODE_RETURN:
            case SDL_SCANCODE_KP_ENTER:
            case SDL_SCANCODE_SPACE:
                launcher_dropdown_select();
                break;
            default:
                break;
            }
            break;
        }
        switch (scancode) {
        case SDL_SCANCODE_ESCAPE:
            *running = 0;
            break;
        case SDL_SCANCODE_UP:
            g_launcher_selected = (g_launcher_selected + LAUNCHER_SELECT_COUNT - 1) %
                                  LAUNCHER_SELECT_COUNT;
            g_launcher_dirty = 1;
            break;
        case SDL_SCANCODE_DOWN:
            g_launcher_selected = (g_launcher_selected + 1) % LAUNCHER_SELECT_COUNT;
            g_launcher_dirty = 1;
            break;
        case SDL_SCANCODE_LEFT:
            if (g_launcher_selected < ROW_COUNT)
                launcher_adjust(g_launcher_selected, -1);
            break;
        case SDL_SCANCODE_RIGHT:
            if (g_launcher_selected < ROW_COUNT)
                launcher_adjust(g_launcher_selected, 1);
            break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
        case SDL_SCANCODE_SPACE:
            if (launcher_activate(g_launcher_selected)) *running = 0;
            break;
        default:
            break;
        }
        break;
    }
    case SDL_MOUSEBUTTONDOWN:
        if (event->button.button != SDL_BUTTON_LEFT) break;
        if (launcher_mouse_down(event->button.x, event->button.y)) *running = 0;
        break;
    case SDL_MOUSEMOTION:
        if (g_launcher_drag_row >= 0) {
            if (!(event->motion.state & SDL_BUTTON_LMASK)) {
                g_launcher_drag_row = -1;
                launcher_save_settings();
                g_launcher_dirty = 1;
            } else {
                launcher_apply_slider_mouse(g_launcher_drag_row, event->motion.x);
            }
        }
        break;
    case SDL_MOUSEBUTTONUP:
        if (event->button.button == SDL_BUTTON_LEFT && g_launcher_drag_row >= 0) {
            g_launcher_drag_row = -1;
            launcher_save_settings();
            g_launcher_dirty = 1;
        }
        break;
    case SDL_MOUSEWHEEL:
        if (g_launcher_dropdown_row >= 0) break;
        if (g_launcher_selected < ROW_COUNT) {
            if (event->wheel.y > 0)
                launcher_adjust(g_launcher_selected, 1);
            else if (event->wheel.y < 0)
                launcher_adjust(g_launcher_selected, -1);
        }
        break;
    default:
        break;
    }
}

int host_ui_launcher(const HostConfig *cfg, const char *config_path,
                     const char *self_path) {
    if (!cfg || !config_path || !*config_path ||
        !self_path || !*self_path) {
        fprintf(stderr, "[launcher] missing config or host path\n");
        return 2;
    }
    g_launcher_cfg = *cfg;
    if (g_launcher_cfg.click_assist < 0) g_launcher_cfg.click_assist = 0;
    if (g_launcher_cfg.native_midi < 0) g_launcher_cfg.native_midi = 0;
    launcher_reset_popup();
    g_launcher_drag_row = -1;
    snprintf(g_launcher_config_path, sizeof g_launcher_config_path, "%s",
             config_path);
    snprintf(g_launcher_self_path, sizeof g_launcher_self_path, "%s",
             self_path);

    if (!SDL_WasInit(SDL_INIT_VIDEO) &&
        SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "[launcher] SDL video init failed: %s\n",
                SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow(
        "LEGO Chess Port - Launcher", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, LAUNCHER_WIDTH, LAUNCHER_HEIGHT,
        SDL_WINDOW_SHOWN);
    if (!window) {
        fprintf(stderr, "[launcher] SDL window failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_ShowCursor(SDL_ENABLE);
    if (getenv("LEGOCHESS_UI_TEST_HIDDEN")) SDL_HideWindow(window);
    g_launcher_selected = 0;
    g_launcher_dirty = 1;
    launcher_validate_paths();
    if (!g_launcher_status[0]) launcher_set_status("Ready to launch", 0);

    const char *dump_path = getenv("LEGOCHESS_LAUNCHER_DUMP");
    launcher_render();
    if (dump_path && *dump_path) {
        SDL_Surface *window_surface = SDL_GetWindowSurface(window);
        if (window_surface && g_launcher_surface) {
            SDL_BlitSurface(g_launcher_surface, NULL, window_surface, NULL);
            SDL_UpdateWindowSurface(window);
        }
        if (g_launcher_surface &&
            SDL_SaveBMP(g_launcher_surface, dump_path) == 0) {
            fprintf(stderr, "[launcher] UI written to %s\n", dump_path);
        } else {
            fprintf(stderr, "[launcher] cannot write UI dump %s: %s\n",
                    dump_path, SDL_GetError());
        }
        SDL_DestroyWindow(window);
        SDL_FreeSurface(g_launcher_surface);
        g_launcher_surface = NULL;
        return 0;
    }
    if (getenv("LEGOCHESS_LAUNCHER_AUTOPLAY")) {
        int ok = launcher_validate_paths() && g_launcher_ready &&
                 launcher_save_settings() && launcher_spawn();
        SDL_DestroyWindow(window);
        SDL_FreeSurface(g_launcher_surface);
        g_launcher_surface = NULL;
        return ok ? 0 : 1;
    }

    int running = 1;
    while (running) {
        if (g_launcher_dirty) {
            launcher_render();
            SDL_Surface *window_surface = SDL_GetWindowSurface(window);
            if (window_surface && g_launcher_surface) {
                SDL_BlitSurface(g_launcher_surface, NULL, window_surface, NULL);
                SDL_UpdateWindowSurface(window);
            }
        }
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, 100)) {
            do {
                launcher_handle_event(&event, &running);
                if (!running) break;
            } while (SDL_PollEvent(&event));
        }
    }

    SDL_DestroyWindow(window);
    SDL_FreeSurface(g_launcher_surface);
    g_launcher_surface = NULL;
    return 0;
}
