/*
 * Native renderer bridge for the KLib driver interface.
 *
 * The 2.06B engine probes for KLIB_OpenGL_PlugIn.dll as one of its KLib
 * plugins.  Our host registers that module as a virtual HLE module; its
 * KLIB_OpenGL_HookDll export resolves to the shim below.  When no earlier
 * graphics plugin loaded (the shipping configuration), this hook owns driver
 * slot 0, registers a native mode/driver descriptor, and returns success.
 * The engine then selects this driver and routes every frame, texture, input
 * and mode call through the native OpenGL implementation in this file.
 *
 * A legacy bring-up path remains for local comparisons: if the software plugin
 * was loaded first, the hook replaces that driver's function table and returns
 * failure so its existing registration stays alive.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <SDL_opengl.h>

#include "renderer_gl.h"
#include "host_ui.h"
#include "win32hle.h"

extern void hle_extra_dump_board(void);
extern void avi_host_set_media_skip(int enabled);

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif

#ifndef WM_MOUSEMOVE
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#endif
#ifndef WM_CHAR
#define WM_CHAR 0x0102
#endif

#define GL_MAX_RENDER_TEXTURES 1024
#define GL_SCREEN_WIDTH 640.0f
#define GL_SCREEN_HEIGHT 480.0f

#define DRIVER_SLOT_COUNT 44
#define DRIVER_SLOT_STRIDE 0xB4u

#define GL_SLOT_LIST(X)                                                     \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7)                                \
    X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15)                          \
    X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23)                        \
    X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31)                        \
    X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39)                        \
    X(40) X(41) X(42) X(43)

static uint32_t g_slot_va[DRIVER_SLOT_COUNT];
static uint32_t g_original_slot[DRIVER_SLOT_COUNT];
static uint32_t g_slot_calls[DRIVER_SLOT_COUNT];
/* Per-engine address of the KLib texture format table (count word followed by
 * 0x38-byte descriptors).  The 2.06B update and the base 1.0 engine place this
 * BSS table at different addresses. */
static uint32_t g_texture_format_count_va = 0x6F38C0u;
/* 1.0 draws its 2D profile backdrop as polygon primitives in the same depth
 * range as the 3D feather triangles.  A small positive bias keeps that
 * background pass behind the triangles, matching the original profile screen. */
static float g_polygon_depth_bias;
static uint32_t g_current_texture_id;
static uint32_t g_current_state_id;
static SDL_Window *g_window;
static SDL_GLContext g_context;
static int g_gl_ready;
static GLuint g_gl_textures[GL_MAX_RENDER_TEXTURES];
static uint8_t g_gl_texture_has_alpha[GL_MAX_RENDER_TEXTURES];
static int g_drawable_w, g_drawable_h;
/* Internal render resolution.  Zeroes mean "render into the window" and keep
 * the original direct path.  A fixed size draws the game into an FBO, then
 * scales that target into the window. */
static int g_render_width_request;
static int g_render_height_request;
static int g_fbo_supported;
static int g_fbo_loaded;
static int g_fbo_active;
static GLuint g_fbo;
static GLuint g_fbo_texture;
static GLuint g_fbo_depth;
static int g_fbo_width;
static int g_fbo_height;
typedef struct {
    PFNGLGENFRAMEBUFFERSPROC gen_framebuffers;
    PFNGLBINDFRAMEBUFFERPROC bind_framebuffer;
    PFNGLDELETEFRAMEBUFFERSPROC delete_framebuffers;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC check_framebuffer_status;
    PFNGLFRAMEBUFFERTEXTURE2DPROC framebuffer_texture2d;
    PFNGLGENRENDERBUFFERSPROC gen_renderbuffers;
    PFNGLBINDRENDERBUFFERPROC bind_renderbuffer;
    PFNGLRENDERBUFFERSTORAGEPROC renderbuffer_storage;
    PFNGLFRAMEBUFFERRENDERBUFFERPROC framebuffer_renderbuffer;
    PFNGLDELETERENDERBUFFERSPROC delete_renderbuffers;
} GlFboApi;
static GlFboApi g_fbo_api;
static uint32_t g_frame_number;
static volatile uint32_t g_movie_first_ms;
static volatile uint32_t g_movie_last_ms;
static volatile int g_movie_seen;
static GLenum g_depth_func = GL_LEQUAL;
static int g_registered;
static int g_active;
static int g_native_driver;
static int g_verbose = -1;

static int verbose(void) {
    if (g_verbose < 0) {
        g_verbose = getenv("LEGOCHESS_GL_TRACE") ? 1 : 0;
    }
    return g_verbose;
}

static int inputlog_enabled(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_GL_INPUTLOG") ? 1 : 0;
    return value;
}

/* Diagnostic dumps used while establishing the KLib data formats. */
static int g_dump_formats_done;
static int g_tca_dumps;
static int g_vertex_dumps[11];

static int dump_enabled(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_GL_DUMP") ? 1 : 0;
    return value;
}

static int trace_tri(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_GL_TRACE_TRI") ? 1 : 0;
    return value;
}

static void dump_formats(void) {
    uint32_t count;
    if (!dump_enabled() || g_dump_formats_done) return;
    g_dump_formats_done = 1;
    count = MEM32(0x6F38C0u);
    fprintf(stderr, "[gl-dump] format table count=%u\n", (unsigned)count);
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        fprintf(stderr, "[gl-dump] fmt[%u]:", (unsigned)i);
        for (int j = 0; j < 14; ++j) {
            fprintf(stderr, " %08X", (unsigned)MEM32(0x6F38C4u + i * 0x38u +
                                                      (uint32_t)j * 4u));
        }
        fprintf(stderr, "\n");
    }
}

static void dump_tca(uint32_t tca, uint32_t id) {
    const char *dir;
    if (!dump_enabled() || g_tca_dumps >= 128 || !tca) return;

    uint16_t width = MEM16(tca + 0);
    uint16_t height = MEM16(tca + 2);
    uint16_t format = MEM16(tca + 4);
    uint32_t stride = MEM32(tca + 0x40);
    uint32_t data = MEM32(tca + 0x44);
    uint64_t total = (uint64_t)stride * height;

    fprintf(stderr,
            "[gl-dump] TCA[%d] id=%u ptr=%08X %ux%u fmt=%u stride=%u "
            "total=%llu data=%08X\n",
            g_tca_dumps, (unsigned)id, (unsigned)tca, (unsigned)width,
            (unsigned)height, (unsigned)format, (unsigned)stride,
            (unsigned long long)total, (unsigned)data);
    fprintf(stderr, "[gl-dump]   desc:");
    for (int i = 0; i < 14; ++i) {
        fprintf(stderr, " %08X", (unsigned)MEM32(tca + 8u + (uint32_t)i * 4u));
    }
    fprintf(stderr, "\n");

    if (data && total && total <= 16u * 1024u * 1024u) {
        const uint8_t *bytes = (const uint8_t *)hle_ptr(data);
        uint32_t show = (uint32_t)total < 32 ? (uint32_t)total : 32;
        fprintf(stderr, "[gl-dump]   bytes:");
        for (uint32_t i = 0; i < show; ++i) fprintf(stderr, " %02X", bytes[i]);
        fprintf(stderr, "\n");
        dir = getenv("LEGOCHESS_GL_DUMP_DIR");
        if (dir) {
            char path[512];
            snprintf(path, sizeof path,
                     "%s/tca_%02d_id%u_%ux%u_fmt%u.bin", dir, g_tca_dumps,
                     (unsigned)id, (unsigned)width, (unsigned)height,
                     (unsigned)format);
            FILE *f = fopen(path, "wb");
            if (f) {
                fwrite(bytes, 1, (size_t)total, f);
                fclose(f);
                fprintf(stderr, "[gl-dump]   wrote %s\n", path);
            }
        }
    }
    ++g_tca_dumps;
}

static void dump_vertices(uint32_t offset, uint32_t poly) {
    int variant;
    if (!dump_enabled() || !poly || offset < 0x54 || offset > 0x7Cu) return;
    variant = (int)((offset - 0x54u) / 4u);
    if (variant < 0 || variant >= 11 || g_vertex_dumps[variant] >= 3) return;

    uint32_t count = MEM32(poly);
    uint32_t verts = MEM32(poly + 4);
    fprintf(stderr,
            "[gl-dump] DRAW slot=%02X variant=%d tex=%u state=0x%02X "
            "count=%u verts=%08X\n",
            (unsigned)offset, variant, (unsigned)g_current_texture_id,
            (unsigned)g_current_state_id, (unsigned)count, (unsigned)verts);
    if (verts) {
        uint32_t n = count < 3 ? count : 3;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t v = verts + i * 0x1Cu;
            float f[7];
            for (int j = 0; j < 7; ++j) {
                uint32_t bits = MEM32(v + (uint32_t)j * 4u);
                memcpy(&f[j], &bits, sizeof f[j]);
            }
            fprintf(stderr,
                    "[gl-dump]   v%u raw=%08X %08X %08X %08X %08X %08X %08X\n",
                    (unsigned)i, (unsigned)MEM32(v), (unsigned)MEM32(v + 4),
                    (unsigned)MEM32(v + 8), (unsigned)MEM32(v + 12),
                    (unsigned)MEM32(v + 16), (unsigned)MEM32(v + 20),
                    (unsigned)MEM32(v + 24));
            fprintf(stderr,
                    "[gl-dump]      f=%.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
                    (double)f[0], (double)f[1], (double)f[2], (double)f[3],
                    (double)f[4], (double)f[5], (double)f[6]);
        }
    }
    ++g_vertex_dumps[variant];
}

/* -------------------------------------------------------------------------
 * OpenGL display and draw path
 * ------------------------------------------------------------------------ */

int renderer_gl_prepare_screen(void) {
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "[gl] SDL_INIT_VIDEO failed: %s\n", SDL_GetError());
        return -1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    return 0;
}

static void gl_set_view(int width, int height);
static void gl_update_window_picture(void);
static void gl_update_view(void);
static int gl_load_fbo_api(void);
static int gl_apply_render_target(void);
static void gl_present_fbo_to_window(void);

void renderer_gl_set_render_resolution(int width, int height) {
    if (width <= 0 || height <= 0) {
        width = 0;
        height = 0;
    }
    g_render_width_request = width;
    g_render_height_request = height;
    if (verbose()) {
        if (width > 0)
            fprintf(stderr, "[gl] render resolution requested: %dx%d\n",
                    width, height);
        else
            fprintf(stderr, "[gl] render resolution requested: match window\n");
    }
}

int renderer_gl_init_display(void) {
    if (g_gl_ready) return 0;

    g_window = hle_screen_sdl_window();
    if (!g_window) {
        fprintf(stderr, "[gl] the host screen has no OpenGL window\n");
        return -1;
    }

    g_context = SDL_GL_CreateContext(g_window);
    if (!g_context) {
        fprintf(stderr, "[gl] OpenGL 2.1 context failed (%s); trying defaults\n",
                SDL_GetError());
        SDL_GL_ResetAttributes();
        g_context = SDL_GL_CreateContext(g_window);
    }
    if (!g_context) {
        fprintf(stderr, "[gl] cannot create an OpenGL context: %s\n",
                SDL_GetError());
        return -1;
    }
    if (SDL_GL_MakeCurrent(g_window, g_context) != 0) {
        fprintf(stderr, "[gl] SDL_GL_MakeCurrent failed: %s\n", SDL_GetError());
        return -1;
    }
    SDL_GL_SetSwapInterval(1);
    if (getenv("LEGOCHESS_GL_TEST_HIDDEN")) {
        SDL_HideWindow(g_window);
        fprintf(stderr, "[gl] test window hidden\n");
    }

    g_gl_ready = 1;
    {
        GLint depth_bits = 0;
        glGetIntegerv(GL_DEPTH_BITS, &depth_bits);
        fprintf(stderr, "[gl] depth bits: %d\n", (int)depth_bits);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(g_depth_func);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glShadeModel(GL_SMOOTH);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    gl_load_fbo_api();
    gl_apply_render_target();

    fprintf(stderr, "[gl] OpenGL %s | %s\n",
            glGetString(GL_VERSION) ? (const char *)glGetString(GL_VERSION) : "?",
            glGetString(GL_RENDERER) ? (const char *)glGetString(GL_RENDERER) : "?");
    return 0;
}

static void gl_set_view(int width, int height) {
    if (!g_gl_ready || width <= 0 || height <= 0) return;
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (double)GL_SCREEN_WIDTH, (double)GL_SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void gl_update_window_picture(void) {
    int dw = 0, dh = 0;
    if (!g_gl_ready || !g_window) return;
    SDL_GL_GetDrawableSize(g_window, &dw, &dh);
    if (dw <= 0 || dh <= 0) return;
    if (dw != g_drawable_w || dh != g_drawable_h) {
        g_drawable_w = dw;
        g_drawable_h = dh;
        hle_screen_gl_picture((int)GL_SCREEN_WIDTH, (int)GL_SCREEN_HEIGHT, 0, 0, dw, dh);
    }
}

static void gl_update_view(void) {
    if (!g_gl_ready || !g_window) return;
    gl_update_window_picture();
    if (g_fbo_active && g_fbo)
        gl_set_view(g_fbo_width, g_fbo_height);
    else
        gl_set_view(g_drawable_w, g_drawable_h);
}

static void *gl_fbo_symbol(const char *core, const char *extension) {
    void *address = SDL_GL_GetProcAddress(core);
    if (!address && extension) address = SDL_GL_GetProcAddress(extension);
    return address;
}

static int gl_load_fbo_api(void) {
    if (g_fbo_loaded) return g_fbo_supported;
    g_fbo_loaded = 1;
    memset(&g_fbo_api, 0, sizeof g_fbo_api);
    g_fbo_api.gen_framebuffers =
        (PFNGLGENFRAMEBUFFERSPROC)gl_fbo_symbol("glGenFramebuffers", "glGenFramebuffersEXT");
    g_fbo_api.bind_framebuffer =
        (PFNGLBINDFRAMEBUFFERPROC)gl_fbo_symbol("glBindFramebuffer", "glBindFramebufferEXT");
    g_fbo_api.delete_framebuffers =
        (PFNGLDELETEFRAMEBUFFERSPROC)gl_fbo_symbol("glDeleteFramebuffers", "glDeleteFramebuffersEXT");
    g_fbo_api.check_framebuffer_status =
        (PFNGLCHECKFRAMEBUFFERSTATUSPROC)gl_fbo_symbol("glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");
    g_fbo_api.framebuffer_texture2d =
        (PFNGLFRAMEBUFFERTEXTURE2DPROC)gl_fbo_symbol("glFramebufferTexture2D", "glFramebufferTexture2DEXT");
    g_fbo_api.gen_renderbuffers =
        (PFNGLGENRENDERBUFFERSPROC)gl_fbo_symbol("glGenRenderbuffers", "glGenRenderbuffersEXT");
    g_fbo_api.bind_renderbuffer =
        (PFNGLBINDRENDERBUFFERPROC)gl_fbo_symbol("glBindRenderbuffer", "glBindRenderbufferEXT");
    g_fbo_api.renderbuffer_storage =
        (PFNGLRENDERBUFFERSTORAGEPROC)gl_fbo_symbol("glRenderbufferStorage", "glRenderbufferStorageEXT");
    g_fbo_api.framebuffer_renderbuffer =
        (PFNGLFRAMEBUFFERRENDERBUFFERPROC)gl_fbo_symbol("glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT");
    g_fbo_api.delete_renderbuffers =
        (PFNGLDELETERENDERBUFFERSPROC)gl_fbo_symbol("glDeleteRenderbuffers", "glDeleteRenderbuffersEXT");
    g_fbo_supported = g_fbo_api.gen_framebuffers && g_fbo_api.bind_framebuffer &&
                      g_fbo_api.delete_framebuffers &&
                      g_fbo_api.check_framebuffer_status &&
                      g_fbo_api.framebuffer_texture2d &&
                      g_fbo_api.gen_renderbuffers &&
                      g_fbo_api.bind_renderbuffer &&
                      g_fbo_api.renderbuffer_storage &&
                      g_fbo_api.framebuffer_renderbuffer &&
                      g_fbo_api.delete_renderbuffers;
    if (!g_fbo_supported)
        fprintf(stderr,
                "[gl] framebuffer objects unavailable; render resolution will match the window\n");
    return g_fbo_supported;
}

static void gl_fbo_destroy(void) {
    if (g_fbo_api.bind_framebuffer)
        g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, 0);
    if (g_fbo && g_fbo_api.delete_framebuffers)
        g_fbo_api.delete_framebuffers(1, &g_fbo);
    if (g_fbo_depth && g_fbo_api.delete_renderbuffers)
        g_fbo_api.delete_renderbuffers(1, &g_fbo_depth);
    if (g_fbo_texture) glDeleteTextures(1, &g_fbo_texture);
    g_fbo = 0;
    g_fbo_texture = 0;
    g_fbo_depth = 0;
    g_fbo_width = 0;
    g_fbo_height = 0;
    g_fbo_active = 0;
}

static int gl_fbo_create(int width, int height) {
    if (!g_fbo_supported) return 0;
    GLint previous_texture = 0, previous_renderbuffer = 0, previous_framebuffer = 0;
    GLuint texture = 0, depth = 0, framebuffer = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &previous_renderbuffer);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous_framebuffer);

    glGenTextures(1, &texture);
    if (texture) {
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, NULL);
    }
    g_fbo_api.gen_renderbuffers(1, &depth);
    if (depth) {
        g_fbo_api.bind_renderbuffer(GL_RENDERBUFFER, depth);
        g_fbo_api.renderbuffer_storage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16,
                                       width, height);
    }
    g_fbo_api.gen_framebuffers(1, &framebuffer);
    GLenum status = GL_FRAMEBUFFER_UNSUPPORTED;
    if (framebuffer && texture && depth) {
        g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, framebuffer);
        g_fbo_api.framebuffer_texture2d(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                        GL_TEXTURE_2D, texture, 0);
        g_fbo_api.framebuffer_renderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                           GL_RENDERBUFFER, depth);
        status = g_fbo_api.check_framebuffer_status(GL_FRAMEBUFFER);
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_texture);
    g_fbo_api.bind_renderbuffer(GL_RENDERBUFFER, (GLuint)previous_renderbuffer);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "[gl] %dx%d render target incomplete (0x%X)\n",
                width, height, (unsigned)status);
        g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, (GLuint)previous_framebuffer);
        if (framebuffer) g_fbo_api.delete_framebuffers(1, &framebuffer);
        if (depth) g_fbo_api.delete_renderbuffers(1, &depth);
        if (texture) glDeleteTextures(1, &texture);
        return 0;
    }
    g_fbo = framebuffer;
    g_fbo_texture = texture;
    g_fbo_depth = depth;
    g_fbo_width = width;
    g_fbo_height = height;
    g_fbo_active = 1;
    fprintf(stderr, "[gl] FBO render target created: %dx%d\n", width, height);
    return 1;
}

static int gl_apply_render_target(void) {
    if (!g_gl_ready || !g_window) return 0;
    int want_width = g_render_width_request;
    int want_height = g_render_height_request;
    int want_fbo = want_width > 0 && want_height > 0;
    int was_active = g_fbo_active;
    int was_width = g_fbo_width;
    int was_height = g_fbo_height;

    if (want_fbo && g_fbo_supported) {
        if (g_fbo && (g_fbo_width != want_width || g_fbo_height != want_height))
            gl_fbo_destroy();
        if (!g_fbo && !gl_fbo_create(want_width, want_height)) {
            g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, 0);
            g_fbo_supported = 0;
            want_fbo = 0;
            fprintf(stderr,
                    "[gl] fixed render resolution unavailable; falling back to window\n");
        }
        if (g_fbo) {
            g_fbo_active = 1;
            g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, g_fbo);
            gl_update_view();
            if (!was_active || was_width != g_fbo_width ||
                was_height != g_fbo_height)
                fprintf(stderr,
                        "[gl] render target: %dx%d FBO -> window %dx%d\n",
                        g_fbo_width, g_fbo_height, g_drawable_w,
                        g_drawable_h);
            return 1;
        }
    }

    g_fbo_active = 0;
    if (g_fbo) gl_fbo_destroy();
    if (g_fbo_supported) g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, 0);
    gl_update_view();
    if (was_active)
        fprintf(stderr, "[gl] render target: window %dx%d\n",
                g_drawable_w, g_drawable_h);
    return 0;
}

static void gl_present_fbo_to_window(void) {
    if (!g_fbo_active || !g_fbo || !g_fbo_api.bind_framebuffer) return;
    gl_update_window_picture();
    if (g_drawable_w <= 0 || g_drawable_h <= 0) return;
    g_fbo_api.bind_framebuffer(GL_FRAMEBUFFER, 0);
    gl_set_view(g_drawable_w, g_drawable_h);

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT |
                 GL_TEXTURE_BIT | GL_CURRENT_BIT | GL_SCISSOR_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBindTexture(GL_TEXTURE_2D, g_fbo_texture);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(GL_SCREEN_WIDTH, 0.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(GL_SCREEN_WIDTH, GL_SCREEN_HEIGHT);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, GL_SCREEN_HEIGHT);
    glEnd();
    glPopAttrib();
}

static float guest_float(uint32_t va);

static void dump_modes_and_drivers(const char *where, uint32_t callbacks) {
    uint32_t mode_base, driver_base, mode_count, driver_count;
    if (!getenv("LEGOCHESS_GL_MODEDUMP")) return;
    mode_base = MEM32(callbacks + 16);    /* callback[4] */
    driver_base = MEM32(callbacks + 32);  /* callback[8] */
    mode_count = mode_base ? MEM32(mode_base) : 0;
    driver_count = driver_base ? MEM32(driver_base) : 0;
    fprintf(stderr,
            "[mode-dump] %s callbacks=%08X mode_base=%08X modes=%u "
            "driver_base=%08X drivers=%u selected_mode=%u selected_driver=%u "
            "callback48BAAC=%08X plugin_count=%u\n",
            where, (unsigned)callbacks, (unsigned)mode_base, (unsigned)mode_count,
            (unsigned)driver_base, (unsigned)driver_count,
            (unsigned)MEM32(0x6F5524), (unsigned)MEM32(0x6F3FE4),
            (unsigned)MEM32(0x48BAAC), (unsigned)MEM32(callbacks + 12));
    for (uint32_t i = 0; i < mode_count && i < 16; ++i) {
        fprintf(stderr, "[mode-dump] mode[%u]:", (unsigned)i);
        for (int j = 0; j < 18; ++j) {
            fprintf(stderr, " %08X",
                    (unsigned)MEM32(0x6F556Cu + i * 0x48u + (uint32_t)j * 4u));
        }
        fprintf(stderr, "\n");
    }
    for (uint32_t i = 0; i < driver_count && i < 16; ++i) {
        fprintf(stderr, "[mode-dump] driver[%u]:", (unsigned)i);
        for (int j = 0; j < 20; ++j) {
            fprintf(stderr, " %08X",
                    (unsigned)MEM32(0x6F4028u + i * 0x50u + (uint32_t)j * 4u));
        }
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[mode-dump] raw mode area:");
    for (uint32_t i = 0; i < 0x110u / 4u; ++i) {
        fprintf(stderr, " %08X", (unsigned)MEM32(mode_base + i * 4u));
    }
    fprintf(stderr, "\n");
    fprintf(stderr, "[mode-dump] raw driver area:");
    for (uint32_t i = 0; i < 0x110u / 4u; ++i) {
        fprintf(stderr, " %08X", (unsigned)MEM32(driver_base + i * 4u));
    }
    fprintf(stderr, "\n");
}

static void guest_zero(uint32_t va, size_t size) {
    if (va && size) memset(hle_ptr(va), 0, size);
}

static void guest_write_cstr(uint32_t va, const char *text, size_t capacity) {
    char *dst;
    size_t length;

    if (!va || capacity == 0) return;
    dst = (char *)hle_ptr(va);
    length = strlen(text);
    if (length >= capacity) length = capacity - 1;
    memset(dst, 0, capacity);
    memcpy(dst, text, length);
    dst[length] = '\0';
}

/* The engine's TCA lookup expects the same two 16-bit formats that the
 * software driver registered.  Descriptors are [bpp, flags, alpha bits/mask/
 * shift, red bits/mask/shift, green bits/mask/shift, blue bits/mask/shift]. */
static void register_texture_formats(void) {
    static const uint32_t formats[2][14] = {
        {0x00000000u, 0x00000010u, 0x00000000u, 0x00000000u, 0x00000000u,
         0x00000005u, 0x0000F800u, 0x0000000Bu, 0x00000006u, 0x000007E0u,
         0x00000005u, 0x00000005u, 0x0000001Fu, 0x00000000u},
        {0x00000000u, 0x00000010u, 0x00000004u, 0x0000F000u, 0x0000000Cu,
         0x00000004u, 0x00000F00u, 0x00000008u, 0x00000004u, 0x000000F0u,
         0x00000004u, 0x00000004u, 0x0000000Fu, 0x00000000u},
    };

    MEM32(g_texture_format_count_va) = 2;
    for (uint32_t i = 0; i < 2; ++i) {
        for (int j = 0; j < 14; ++j) {
            MEM32(g_texture_format_count_va + 4u + i * 0x38u + (uint32_t)j * 4u) = formats[i][j];
        }
    }
}

void renderer_gl_set_engine_entry(uint32_t entry) {
    g_texture_format_count_va = 0x006F38C0u;
    g_polygon_depth_bias = 0.0f;
    switch (entry) {
    case 0x004678C0u: /* English 1.0 base */
        g_texture_format_count_va = 0x006B9B80u;
        g_polygon_depth_bias = 0.001f;
        break;
    case 0x00467BD0u: /* German and Italian 1.0 base */
        g_texture_format_count_va = 0x006BBB40u;
        g_polygon_depth_bias = 0.001f;
        break;
    case 0x004712D4u: /* 2.06B international update */
    default:
        break;
    }
}

/* Register one 640x480 16-bit mode and one driver entry pointing at slot 0.
 * The descriptor layout mirrors what the KLib software driver's HookDll leaves
 * behind after DirectDraw enumeration; the capability flags match the software
 * driver, while frame, texture, and mode calls now land in this renderer. */
static int register_native_driver(uint32_t callbacks) {
    uint32_t mode_base = MEM32(callbacks + 16);   /* callback[4] */
    uint32_t driver_base = MEM32(callbacks + 32); /* callback[8] */

    if (!mode_base || !driver_base) {
        fprintf(stderr,
                "[gl] cannot register native driver: mode=%08X driver=%08X\n",
                (unsigned)mode_base, (unsigned)driver_base);
        return 0;
    }

    MEM32(mode_base) = 1;      /* mode count */
    MEM32(mode_base + 4) = 0;  /* selected mode */
    guest_write_cstr(mode_base + 8, "Krisalis Native OpenGL Driver (KLIB)",
                     0x40);
    MEM32(mode_base + 0x48) = 1;
    guest_zero(mode_base + 0x4C, 0x48); /* mode 0 descriptor */

    MEM32(driver_base) = 1;      /* driver count */
    MEM32(driver_base + 4) = 0;  /* selected driver */
    guest_write_cstr(driver_base + 8, "Native OpenGL Renderer", 0x40);
    guest_zero(driver_base + 0x48, 0x50); /* driver 0 descriptor */
    MEM32(driver_base + 0x48) = 0x63Fu;   /* capability flags */
    MEM32(driver_base + 0x50) = 0;        /* supported mode index */
    MEM32(driver_base + 0x54) = 0;        /* driver slot index */
    return 1;
}

static int g_framelog_frame = -2;
static uint32_t g_framelog_count;
static int g_depth_logged;

static void log_software_depth_constants(void) {
    if (g_depth_logged || !getenv("LEGOCHESS_GL_DEPTHLOG")) return;
    g_depth_logged = 1;
    fprintf(stderr, "[gl-dbg] software depth D310=%.9g D318=%.9g D31C=%.9g\n",
            (double)guest_float(0x1000D310u), (double)guest_float(0x1000D318u),
            (double)guest_float(0x1000D31Cu));
}

static int framelog_target(void) {
    if (g_framelog_frame == -2) {
        const char *text = getenv("LEGOCHESS_GL_FRAMELOG_FRAME");
        g_framelog_frame = text ? atoi(text) : -1;
    }
    return g_framelog_frame;
}

static float guest_float(uint32_t va) {
    uint32_t bits = MEM32(va);
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static GLenum depth_func_from_glide(uint32_t value) {
    switch (value & 0xFFu) {
    case 0: return GL_NEVER;
    case 1: return GL_LESS;
    case 2: return GL_EQUAL;
    case 3: return GL_LEQUAL;
    case 4: return GL_GREATER;
    case 5: return GL_NOTEQUAL;
    case 6: return GL_GEQUAL;
    case 7: return GL_ALWAYS;
    default: return GL_LEQUAL;
    }
}

static uint8_t scale_channel(uint32_t value, uint32_t bits) {
    if (bits == 0) return 0;
    if (bits >= 8) return (uint8_t)((value >> (bits - 8)) & 0xFFu);
    uint32_t max = (1u << bits) - 1u;
    return (uint8_t)((value * 255u + max / 2u) / max);
}

static void gl_clear_to(float red, float green, float blue) {
    if (!g_gl_ready) return;
    gl_update_view();
    glClearColor(red, green, blue, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(g_depth_func);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glColor4ub(255, 255, 255, 255);
}

static void gl_upload_tca(uint32_t tca, uint32_t id) {
    uint16_t width, height;
    uint32_t bpp, alpha_bits, alpha_mask, alpha_shift;
    uint32_t red_bits, red_mask, red_shift;
    uint32_t green_bits, green_mask, green_shift;
    uint32_t blue_bits, blue_mask, blue_shift;
    uint32_t stride, data;
    const uint8_t *src;
    uint8_t *rgba;
    uint64_t count;
    static int warned_format;

    if (!g_gl_ready || !tca || id >= GL_MAX_RENDER_TEXTURES) return;

    width = MEM16(tca + 0);
    height = MEM16(tca + 2);
    stride = MEM32(tca + 0x40);
    data = MEM32(tca + 0x44);
    bpp = MEM32(tca + 8 + 4);
    alpha_bits = MEM32(tca + 8 + 8);
    alpha_mask = MEM32(tca + 8 + 12);
    alpha_shift = MEM32(tca + 8 + 16);
    red_bits = MEM32(tca + 8 + 20);
    red_mask = MEM32(tca + 8 + 24);
    red_shift = MEM32(tca + 8 + 28);
    green_bits = MEM32(tca + 8 + 32);
    green_mask = MEM32(tca + 8 + 36);
    green_shift = MEM32(tca + 8 + 40);
    blue_bits = MEM32(tca + 8 + 44);
    blue_mask = MEM32(tca + 8 + 48);
    blue_shift = MEM32(tca + 8 + 52);

    if (bpp != 16 || !width || !height || width > 4096 || height > 4096) {
        if (!warned_format++) {
            fprintf(stderr, "[gl] unsupported texture format: id=%u %ux%u bpp=%u\n",
                    (unsigned)id, (unsigned)width, (unsigned)height, (unsigned)bpp);
        }
        return;
    }
    if (stride < (uint32_t)width * 2u || !data) return;
    count = (uint64_t)stride * height;
    if (count > 64u * 1024u * 1024u) return;

    src = (const uint8_t *)hle_ptr(data);
    rgba = (uint8_t *)malloc((size_t)width * height * 4u);
    if (!rgba) return;

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t *row = src + (size_t)y * stride;
        uint8_t *out = rgba + (size_t)y * width * 4u;
        for (uint32_t x = 0; x < width; ++x) {
            uint32_t pixel = (uint32_t)row[x * 2u] | ((uint32_t)row[x * 2u + 1u] << 8);
            uint32_t a = alpha_bits ? ((pixel & alpha_mask) >> alpha_shift) : 0xFFu;
            uint32_t r = (pixel & red_mask) >> red_shift;
            uint32_t g = (pixel & green_mask) >> green_shift;
            uint32_t b = (pixel & blue_mask) >> blue_shift;
            out[x * 4u + 0u] = scale_channel(r, red_bits);
            out[x * 4u + 1u] = scale_channel(g, green_bits);
            out[x * 4u + 2u] = scale_channel(b, blue_bits);
            out[x * 4u + 3u] = alpha_bits ? scale_channel(a, alpha_bits) : 0xFFu;
        }
    }

    if (!g_gl_textures[id]) glGenTextures(1, &g_gl_textures[id]);
    if (!g_gl_textures[id]) {
        free(rgba);
        return;
    }
    glBindTexture(GL_TEXTURE_2D, g_gl_textures[id]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    g_gl_texture_has_alpha[id] = (alpha_bits != 0) ? 1 : 0;
    free(rgba);

    if (verbose()) {
        fprintf(stderr, "[gl] uploaded texture id=%u %ux%u bpp=%u alpha=%u\n",
                (unsigned)id, (unsigned)width, (unsigned)height,
                (unsigned)bpp, (unsigned)alpha_bits);
    }
}

static void gl_draw_polygon(uint32_t offset, uint32_t poly) {
    uint32_t count, verts;
    uint32_t state;
    int untextured, iterated, blended, wrap;
    GLuint texture;

    if (!g_gl_ready || !poly || offset < 0x54u || offset > 0x7Cu) return;
    count = MEM32(poly);
    verts = MEM32(poly + 4);
    if (framelog_target() >= 0 && (int)g_frame_number == framelog_target()) {
        fprintf(stderr,
                "[gl-frame] draw-raw slot=%02X poly=%08X count=%u verts=%08X\n",
                (unsigned)offset, (unsigned)poly, (unsigned)count,
                (unsigned)verts);
    }
    if (count < 3 || !verts || count > 4096) return;

    state = g_current_state_id;
    untextured = (state & 0x04u) != 0;
    iterated = (state & 0x08u) != 0;
    blended = (state & 0x10u) != 0;
    wrap = (state & 0x01u) != 0;

    if (framelog_target() >= 0 && (int)g_frame_number == framelog_target()) {
        if (g_framelog_count == 0) {
            fprintf(stderr, "[gl-frame] begin frame %u\n", (unsigned)g_frame_number);
        }
        if (g_framelog_count < 20000) {
            fprintf(stderr,
                    "[gl-frame] draw slot=%02X tex=%u state=%02X count=%u\n",
                    (unsigned)offset, (unsigned)g_current_texture_id,
                    (unsigned)state, (unsigned)count);
            if (getenv("LEGOCHESS_GL_FRAMELOG_VERTS")) {
                uint32_t show = count < 12 ? count : 12;
                fprintf(stderr, "[gl-frame]   tex=%u state=%02X verts:",
                        (unsigned)g_current_texture_id, (unsigned)state);
                for (uint32_t i = 0; i < show; ++i) {
                    uint32_t v = verts + i * 0x1Cu;
                    uint32_t color = MEM32(v + 0x18);
                    fprintf(stderr,
                            " [%u] x=%.1f y=%.1f oow=%.3f uv=%.3f,%.3f "
                            "rgba=%u,%u,%u,%u",
                            (unsigned)i, (double)guest_float(v + 0),
                            (double)guest_float(v + 4),
                            (double)guest_float(v + 8),
                            (double)guest_float(v + 0x10),
                            (double)guest_float(v + 0x14),
                            (unsigned)(color & 0xFFu),
                            (unsigned)((color >> 8) & 0xFFu),
                            (unsigned)((color >> 16) & 0xFFu),
                            (unsigned)((color >> 24) & 0xFFu));
                }
                fprintf(stderr, "\n");
            }
        }
        ++g_framelog_count;
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(g_depth_func);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    if (blended) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }

    texture = (g_current_texture_id < GL_MAX_RENDER_TEXTURES)
                  ? g_gl_textures[g_current_texture_id]
                  : 0;
    if (!untextured && texture) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                        wrap ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                        wrap ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

    glBegin(GL_TRIANGLE_FAN);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t v = verts + i * 0x1Cu;
        float x = guest_float(v + 0);
        float y = guest_float(v + 4);
        float oow = guest_float(v + 8);
        float s = guest_float(v + 0x10);
        float t = guest_float(v + 0x14);
        uint32_t color = MEM32(v + 0x18);
        uint8_t cr = (uint8_t)(color & 0xFFu);
        uint8_t cg = (uint8_t)((color >> 8) & 0xFFu);
        uint8_t cb = (uint8_t)((color >> 16) & 0xFFu);
        uint8_t ca = (uint8_t)((color >> 24) & 0xFFu);
        float w;

        if (!iterated) {
            cr = cg = cb = ca = 255;
        }
        glColor4ub(cr, cg, cb, ca);
        if (!untextured && texture) glTexCoord2f(s, t);

        if (!(oow > 1.0e-6f) || oow > 1.0e6f) oow = 1.0f;
        w = 1.0f / oow;
        {
            /* Mirror the software plugin's linear 1/w depth mapping. */
            float depth01 = (0.75f - 0.5f * oow) / 0.75f;
            if (depth01 < 0.0f) depth01 = 0.0f;
            if (depth01 > 1.0f) depth01 = 1.0f;
            depth01 += g_polygon_depth_bias;
            if (depth01 > 1.0f) depth01 = 1.0f;
            /* glOrtho(-1, 1) flips Z; undo that so a smaller 1/w (closer)
             * maps to a smaller depth-buffer value. */
            glVertex4f(x * w, y * w, -(depth01 * 2.0f - 1.0f) * w, w);
        }
    }
    glEnd();
}

/* Slot 0x74 is the engine's triangle primitive.  Unlike slots 0x54..0x70,
 * its argument is not a [count, vertices] polygon: it is a small structure
 * holding a UV array, three vertex pointers and three per-vertex colours. */
static void gl_draw_triangle(uint32_t poly) {
    uint32_t state, uv;
    uint32_t vp[3], colors[3];
    float uv_values[6] = {0};
    float pos[3][3];
    int untextured, iterated, blended, wrap;
    GLuint texture;

    if (!g_gl_ready || !poly) return;

    state = g_current_state_id;
    untextured = (state & 0x04u) != 0;
    iterated = (state & 0x08u) != 0;
    blended = (state & 0x10u) != 0;
    wrap = (state & 0x01u) != 0;

    uv = MEM32(poly);
    vp[0] = MEM32(poly + 4);
    colors[0] = MEM32(poly + 8);
    vp[1] = MEM32(poly + 0x0C);
    colors[1] = MEM32(poly + 0x10);
    vp[2] = MEM32(poly + 0x14);
    colors[2] = MEM32(poly + 0x18);
    if (!vp[0] || !vp[1] || !vp[2]) return;
    if (!untextured && !uv) return;

    for (int i = 0; i < 3; ++i) {
        pos[i][0] = guest_float(vp[i] + 0);
        pos[i][1] = guest_float(vp[i] + 4);
        pos[i][2] = guest_float(vp[i] + 8);
        if (!untextured && uv) {
            uv_values[i * 2] = guest_float(uv + (uint32_t)i * 8u);
            uv_values[i * 2 + 1] = guest_float(uv + (uint32_t)i * 8u + 4u);
        }
    }

    if (trace_tri()) {
        static int shown;
        if (shown < 4) {
            ++shown;
            fprintf(stderr,
                    "[gl-tri] poly=%08X tex=%u state=%02X uv=%08X "
                    "v0=%08X c0=%08X v1=%08X c1=%08X v2=%08X c2=%08X\n",
                    (unsigned)poly, (unsigned)g_current_texture_id,
                    (unsigned)state, (unsigned)uv, (unsigned)vp[0],
                    (unsigned)colors[0], (unsigned)vp[1], (unsigned)colors[1],
                    (unsigned)vp[2], (unsigned)colors[2]);
            for (int i = 0; i < 3; ++i) {
                fprintf(stderr,
                        "[gl-tri]   %d pos=%.2f,%.2f,%.4f uv=%.4f,%.4f "
                        "rgba=%u,%u,%u,%u\n",
                        i, (double)pos[i][0], (double)pos[i][1],
                        (double)pos[i][2], (double)uv_values[i * 2],
                        (double)uv_values[i * 2 + 1],
                        (unsigned)(colors[i] & 0xFFu),
                        (unsigned)((colors[i] >> 8) & 0xFFu),
                        (unsigned)((colors[i] >> 16) & 0xFFu),
                        (unsigned)((colors[i] >> 24) & 0xFFu));
            }
        }
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(g_depth_func);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    if (blended) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }

    texture = (g_current_texture_id < GL_MAX_RENDER_TEXTURES)
                  ? g_gl_textures[g_current_texture_id]
                  : 0;
    if (!untextured && texture) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                        wrap ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                        wrap ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

    glBegin(GL_TRIANGLES);
    for (int i = 0; i < 3; ++i) {
        uint32_t color = colors[i];
        uint8_t cr = (uint8_t)(color & 0xFFu);
        uint8_t cg = (uint8_t)((color >> 8) & 0xFFu);
        uint8_t cb = (uint8_t)((color >> 16) & 0xFFu);
        uint8_t ca = (uint8_t)((color >> 24) & 0xFFu);
        float oow = pos[i][2];
        float w, depth01;

        if (!iterated) cr = cg = cb = ca = 255;
        glColor4ub(cr, cg, cb, ca);
        if (!untextured && texture) {
            glTexCoord2f(uv_values[i * 2], uv_values[i * 2 + 1]);
        }
        if (!(oow > 1.0e-6f) || oow > 1.0e6f) oow = 1.0f;
        w = 1.0f / oow;
        depth01 = (0.75f - 0.5f * oow) / 0.75f;
        if (depth01 < 0.0f) depth01 = 0.0f;
        if (depth01 > 1.0f) depth01 = 1.0f;
        glVertex4f(pos[i][0] * w, pos[i][1] * w,
                   -(depth01 * 2.0f - 1.0f) * w, w);
    }
    glEnd();
}

static int capture_requested_path(char *path, size_t n) {
    const char *list = getenv("LEGOCHESS_GL_SHOT_FRAMES");

    if (list) {
        const char *p = list;
        while (*p) {
            while (*p == ',' || *p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            {
                char *end = NULL;
                unsigned long value = strtoul(p, &end, 0);
                if (!end || end == p) break;
                if (value == g_frame_number) {
                    const char *dir = getenv("LEGOCHESS_GL_SHOT_DIR");
                    if (dir) {
                        snprintf(path, n, "%s/frame_%05u.bmp", dir,
                                 (unsigned)g_frame_number);
                    } else {
                        const char *prefix = getenv("LEGOCHESS_GL_SHOT");
                        snprintf(path, n, "%s_%05u.bmp",
                                 prefix ? prefix : "shot",
                                 (unsigned)g_frame_number);
                    }
                    return 1;
                }
                p = end;
            }
        }
        return 0;
    }

    {
        const char *single = getenv("LEGOCHESS_GL_SHOT");
        const char *frame_text = getenv("LEGOCHESS_GL_SHOT_FRAME");
        unsigned long target = frame_text ? strtoul(frame_text, NULL, 0) : 120ul;
        if (!single || g_frame_number != (uint32_t)target) return 0;
        snprintf(path, n, "%s", single);
        return 1;
    }
}

static void gl_capture_frame(void) {
    char path[512];
    int dw = g_drawable_w, dh = g_drawable_h;
    uint8_t *pixels;
    SDL_Surface *surface;

    if (!capture_requested_path(path, sizeof path)) return;
    if (!g_gl_ready || dw <= 0 || dh <= 0) return;

    pixels = (uint8_t *)malloc((size_t)dw * dh * 4u);
    if (!pixels) return;
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, dw, dh, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    for (int y = 0; y < dh / 2; ++y) {
        uint8_t *a = pixels + (size_t)y * dw * 4u;
        uint8_t *b = pixels + (size_t)(dh - 1 - y) * dw * 4u;
        for (int x = 0; x < dw * 4; ++x) {
            uint8_t tmp = a[x];
            a[x] = b[x];
            b[x] = tmp;
        }
    }
    surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels, dw, dh, 32, dw * 4,
                                                 SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "[gl] screenshot surface failed: %s\n", SDL_GetError());
    } else {
        if (SDL_SaveBMP(surface, path) != 0) {
            fprintf(stderr, "[gl] screenshot failed: %s\n", SDL_GetError());
        } else {
            fprintf(stderr, "[gl] screenshot frame %u %dx%d -> %s\n",
                    (unsigned)g_frame_number, dw, dh, path);
        }
        SDL_FreeSurface(surface);
    }
    free(pixels);
}

static int g_auto_thread_started;

static void auto_map_point(int game_x, int game_y, int *wx, int *wy) {
    int ww = 640, wh = 480;
    if (g_window) SDL_GetWindowSize(g_window, &ww, &wh);
    if (ww <= 0) ww = 640;
    if (wh <= 0) wh = 480;
    *wx = (int)((long long)game_x * ww / 640);
    *wy = (int)((long long)game_y * wh / 480);
}

static void auto_push_key(SDL_Keycode sym, SDL_Scancode sc, int down) {
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.timestamp = SDL_GetTicks();
    e.key.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.repeat = 0;
    e.key.keysym.sym = sym;
    e.key.keysym.scancode = sc;
    e.key.keysym.mod = KMOD_NONE;
    SDL_PushEvent(&e);
}

static void auto_push_motion(int x, int y) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_MOUSEMOTION;
    e.motion.timestamp = SDL_GetTicks();
    e.motion.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
    e.motion.x = x;
    e.motion.y = y;
    SDL_PushEvent(&e);
}

static void auto_push_button(int x, int y, int down) {
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.timestamp = SDL_GetTicks();
    e.button.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.clicks = 1;
    e.button.x = x;
    e.button.y = y;
    SDL_PushEvent(&e);
}

static SDL_Scancode auto_named_scancode(const char *name) {
    if (!SDL_strcasecmp(name, "f1")) return SDL_SCANCODE_F1;
    if (!SDL_strcasecmp(name, "f11")) return SDL_SCANCODE_F11;
    if (!SDL_strcasecmp(name, "f12")) return SDL_SCANCODE_F12;
    if (!SDL_strcasecmp(name, "esc") || !SDL_strcasecmp(name, "escape"))
        return SDL_SCANCODE_ESCAPE;
    if (!SDL_strcasecmp(name, "up")) return SDL_SCANCODE_UP;
    if (!SDL_strcasecmp(name, "down")) return SDL_SCANCODE_DOWN;
    if (!SDL_strcasecmp(name, "left")) return SDL_SCANCODE_LEFT;
    if (!SDL_strcasecmp(name, "right")) return SDL_SCANCODE_RIGHT;
    if (!SDL_strcasecmp(name, "enter") || !SDL_strcasecmp(name, "return"))
        return SDL_SCANCODE_RETURN;
    if (!SDL_strcasecmp(name, "space")) return SDL_SCANCODE_SPACE;
    return SDL_SCANCODE_UNKNOWN;
}

/* Developer-only input script runner.  The format matches the old manual
 * click tests: wait <ms>, click <x> <y>, clicknow <x> <y>, move <x> <y>,
 * key <name>, with coordinates in the game's 640x480 space.  It is started
 * after the automatic profile flow has entered the room. */
static void auto_run_click_script(void) {
    const char *path = getenv("LEGOCHESS_GL_CLICK_SCRIPT");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "[auto] cannot open click script %s\n", path);
        return;
    }
    fprintf(stderr, "[auto] click script: %s\n", path);
    char line[256];
    int line_no = 0;
    while (fgets(line, sizeof line, f)) {
        ++line_no;
        char *comment = strchr(line, '#');
        if (comment) *comment = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') ++p;
        char command[24];
        if (sscanf(p, "%23s", command) != 1) continue;
        int a = 0, b = 0;
        if (!strcmp(command, "wait")) {
            if (sscanf(p, "%*23s %d", &a) != 1 || a < 0) {
                fprintf(stderr, "[auto] script line %d: bad wait\n", line_no);
                continue;
            }
            fprintf(stderr, "[auto] script wait %d (frame %u)\n", a,
                    (unsigned)g_frame_number);
            SDL_Delay((Uint32)a);
        } else if (!strcmp(command, "board")) {
            hle_extra_dump_board();
        } else if (!strcmp(command, "media")) {
            if (sscanf(p, "%*23s %d", &a) != 1) {
                fprintf(stderr, "[auto] script line %d: bad media\n", line_no);
                continue;
            }
            avi_host_set_media_skip(a);
            fprintf(stderr, "[auto] script media skip %s (frame %u)\n",
                    a ? "on" : "off", (unsigned)g_frame_number);
        } else if (!strcmp(command, "move")) {
            if (sscanf(p, "%*23s %d %d", &a, &b) != 2) {
                fprintf(stderr, "[auto] script line %d: bad move\n", line_no);
                continue;
            }
            int x, y;
            auto_map_point(a, b, &x, &y);
            fprintf(stderr, "[auto] script move at %d,%d (game %d,%d, frame %u)\n",
                    x, y, a, b, (unsigned)g_frame_number);
            auto_push_motion(x, y);
        } else if (!strcmp(command, "click") || !strcmp(command, "clicknow")) {
            if (sscanf(p, "%*23s %d %d", &a, &b) != 2) {
                fprintf(stderr, "[auto] script line %d: bad click\n", line_no);
                continue;
            }
            int x, y;
            auto_map_point(a, b, &x, &y);
            fprintf(stderr, "[auto] script %s at %d,%d (game %d,%d, frame %u)\n",
                    command, x, y, a, b, (unsigned)g_frame_number);
            auto_push_motion(x, y);
            if (!strcmp(command, "clicknow")) {
                auto_push_button(x, y, 1);
                SDL_Delay(100);
                auto_push_button(x, y, 0);
                SDL_Delay(50);
            } else {
                SDL_Delay(250);
                auto_push_button(x, y, 1);
                SDL_Delay(150);
                auto_push_button(x, y, 0);
                SDL_Delay(250);
            }
        } else if (!strcmp(command, "key")) {
            char name[32];
            if (sscanf(p, "%*23s %31s", name) != 1) {
                fprintf(stderr, "[auto] script line %d: bad key\n", line_no);
                continue;
            }
            SDL_Scancode scancode = auto_named_scancode(name);
            if (scancode == SDL_SCANCODE_UNKNOWN) {
                fprintf(stderr, "[auto] script line %d: unknown key %s\n",
                        line_no, name);
                continue;
            }
            fprintf(stderr, "[auto] script key %s (frame %u)\n", name,
                    (unsigned)g_frame_number);
            SDL_Keycode key = SDL_GetKeyFromScancode(scancode);
            auto_push_key(key, scancode, 1);
            SDL_Delay(80);
            auto_push_key(key, scancode, 0);
            SDL_Delay(120);
        } else {
            fprintf(stderr, "[auto] script line %d: unknown command %s\n",
                    line_no, command);
        }
    }
    fclose(f);
    fprintf(stderr, "[auto] click script done\n");
}

static int SDLCALL auto_profile_thread(void *data) {
    int x, y;
    (void)data;

    fprintf(stderr, "[auto] thread: waiting for the profile screen\n");
    SDL_Delay(3000);
    /* The startup intro movies run for about 55 seconds before the profile
     * screen.  Do not start clicking through them.  The default wait is the
     * tested lmi + krisalis + intro sequence; a dev can shorten or lengthen it
     * with LEGOCHESS_GL_AUTO_MOVIE_WAIT_MS.  With movies skipped (or a build
     * without FFmpeg) g_movie_seen stays 0. */
    if (g_movie_seen) {
        const char *wait_env = getenv("LEGOCHESS_GL_AUTO_MOVIE_WAIT_MS");
        uint32_t wait_ms = wait_env ? (uint32_t)strtoul(wait_env, NULL, 0) : 65000u;
        while (hle_ticks_ms() - g_movie_first_ms < wait_ms) SDL_Delay(100);
        while (hle_ticks_ms() - g_movie_last_ms < 1000) SDL_Delay(100);
        fprintf(stderr, "[auto] thread: startup movies finished (frame %u)\n",
                (unsigned)g_frame_number);
    }

    auto_map_point(320, 225, &x, &y);
    fprintf(stderr, "[auto] thread: click name field at %d,%d\n", x, y);
    auto_push_motion(x, y);
    SDL_Delay(250);
    auto_push_button(x, y, 1);
    SDL_Delay(150);
    auto_push_button(x, y, 0);
    SDL_Delay(250);

    fprintf(stderr, "[auto] thread: type A\n");
    auto_push_key(SDLK_a, SDL_SCANCODE_A, 1);
    SDL_Delay(120);
    auto_push_key(SDLK_a, SDL_SCANCODE_A, 0);
    SDL_Delay(400);

    auto_map_point(563, 401, &x, &y);
    fprintf(stderr, "[auto] thread: click check at %d,%d\n", x, y);
    auto_push_motion(x, y);
    SDL_Delay(400);
    auto_push_button(x, y, 1);
    SDL_Delay(200);
    auto_push_button(x, y, 0);
    SDL_Delay(2000);

    /* Select the newly created profile row, then confirm it. */
    auto_map_point(320, 192, &x, &y);
    fprintf(stderr, "[auto] thread: select profile row at %d,%d\n", x, y);
    auto_push_motion(x, y);
    SDL_Delay(250);
    auto_push_button(x, y, 1);
    SDL_Delay(150);
    auto_push_button(x, y, 0);
    SDL_Delay(1200);

    auto_map_point(563, 401, &x, &y);
    fprintf(stderr, "[auto] thread: confirm profile at %d,%d\n", x, y);
    auto_push_motion(x, y);
    SDL_Delay(250);
    auto_push_button(x, y, 1);
    SDL_Delay(150);
    auto_push_button(x, y, 0);
    SDL_Delay(2500);

    if (getenv("LEGOCHESS_GL_CLICK_SCRIPT")) {
        fprintf(stderr, "[auto] thread: profile entered, running click script\n");
        auto_run_click_script();
    } else if (getenv("LEGOCHESS_GL_AUTO_ROOM") || getenv("LEGOCHESS_GL_AUTO_STORY")) {
        const char *env_x = getenv("LEGOCHESS_GL_AUTO_ROOM_END_X");
        const char *env_y = getenv("LEGOCHESS_GL_AUTO_ROOM_END_Y");
        int start_x = 563, start_y = 401;
        int end_x = env_x ? atoi(env_x) : 30;
        int end_y = env_y ? atoi(env_y) : 240;
        SDL_Delay(3000);
        fprintf(stderr, "[auto] thread: pan camera left (frame %u)\n",
                (unsigned)g_frame_number);
        for (int k = 1; k <= 40; ++k) {
            int gx = start_x + (end_x - start_x) * k / 40;
            int gy = start_y + (end_y - start_y) * k / 40;
            auto_map_point(gx, gy, &x, &y);
            auto_push_motion(x, y);
            SDL_Delay(25);
        }
        SDL_Delay(2000);
        if (getenv("LEGOCHESS_GL_AUTO_STORY")) {
            auto_map_point(end_x, end_y, &x, &y);
            auto_push_motion(x, y);
            SDL_Delay(500);
            fprintf(stderr,
                    "[auto] thread: click story game at %d,%d (frame %u)\n",
                    x, y, (unsigned)g_frame_number);
            auto_push_button(x, y, 1);
            SDL_Delay(150);
            auto_push_button(x, y, 0);
            SDL_Delay(3000);
            if (getenv("LEGOCHESS_GL_AUTO_STORY_SELECT")) {
                auto_map_point(320, 365, &x, &y);
                auto_push_motion(x, y);
                SDL_Delay(500);
                fprintf(stderr,
                        "[auto] thread: click select-story check at %d,%d "
                        "(frame %u)\n",
                        x, y, (unsigned)g_frame_number);
                auto_push_button(x, y, 1);
                SDL_Delay(150);
                auto_push_button(x, y, 0);
                SDL_Delay(3000);
                if (getenv("LEGOCHESS_GL_AUTO_MAP")) {
                    const char *map_x_env = getenv("LEGOCHESS_GL_AUTO_MAP_X");
                    const char *map_y_env = getenv("LEGOCHESS_GL_AUTO_MAP_Y");
                    int map_x = map_x_env ? atoi(map_x_env) : 412;
                    int map_y = map_y_env ? atoi(map_y_env) : 130;
                    auto_map_point(map_x, map_y, &x, &y);
                    fprintf(stderr,
                            "[auto] thread: click story map at %d,%d "
                            "(frame %u)\n",
                            x, y, (unsigned)g_frame_number);
                    auto_push_motion(x, y);
                    SDL_Delay(400);
                    auto_push_button(x, y, 1);
                    SDL_Delay(150);
                    auto_push_button(x, y, 0);
                    SDL_Delay(1000);
                    auto_map_point(575, 410, &x, &y);
                    fprintf(stderr,
                            "[auto] thread: confirm story map at %d,%d "
                            "(frame %u)\n",
                            x, y, (unsigned)g_frame_number);
                    auto_push_motion(x, y);
                    SDL_Delay(400);
                    auto_push_button(x, y, 1);
                    SDL_Delay(150);
                    auto_push_button(x, y, 0);
                    SDL_Delay(4000);
                }
            }
        }
        fprintf(stderr, "[auto] thread: pan done (frame %u)\n",
                (unsigned)g_frame_number);
    }

    fprintf(stderr, "[auto] thread: done\n");
    return 0;
}

static int SDLCALL auto_script_thread(void *data) {
    (void)data;
    const char *delay_env = getenv("LEGOCHESS_GL_CLICK_SCRIPT_START_MS");
    Uint32 delay = delay_env ? (Uint32)strtoul(delay_env, NULL, 0) : 6000u;
    SDL_Delay(delay);
    auto_run_click_script();
    return 0;
}

static void gl_auto_input_start(void) {
    SDL_Thread *thread;
    if (g_auto_thread_started) return;
    if (getenv("LEGOCHESS_GL_AUTO_PROFILE")) {
        g_auto_thread_started = 1;
        thread = SDL_CreateThread(auto_profile_thread, "auto-profile", NULL);
        if (thread) SDL_DetachThread(thread);
    } else if (getenv("LEGOCHESS_GL_CLICK_SCRIPT")) {
        g_auto_thread_started = 1;
        thread = SDL_CreateThread(auto_script_thread, "auto-script", NULL);
        if (thread) SDL_DetachThread(thread);
    }
}

static int movie_trace(void) {
    static int value = -1;
    if (value < 0) value = getenv("LEGOCHESS_MEDIA_TRACE") ? 1 : 0;
    return value;
}

/* KLib driver slot 0x8C: draw a packed DIB movie frame at a destination RECT.
 * The retail software driver passes these to DrawDibDraw (an HDC plus a packed
 * DIB), so the host receives (movie context, packed DIB, destination RECT).
 * We ignore the HDC argument and draw the DIB into the OpenGL back buffer; the
 * movie loop calls slot 0x20 immediately afterwards to present the frame. */
static void gl_draw_movie_frame(uint32_t context, uint32_t dib_va,
                                uint32_t rect_va) {
    uint32_t bi_size;
    int32_t width, height_stored;
    int height, topdown;
    uint16_t bitcount;
    uint32_t compression;
    uint32_t stride;
    int bytes_per_pixel;
    int32_t left, top, right, bottom;
    const uint8_t *pixels;
    const uint8_t *upload_pixels;
    static GLuint movie_texture;
    static uint8_t *rgba_scratch;
    static size_t rgba_scratch_capacity;
    static int movie_trace_count;
    static int warned_format;
    GLboolean depth_was, blend_was, cull_was, texture_was;
    GLint previous_texture = 0, previous_align = 4;

    if (!g_gl_ready || !dib_va || !rect_va) return;
    if (!g_movie_seen) g_movie_first_ms = hle_ticks_ms();
    g_movie_last_ms = hle_ticks_ms();
    g_movie_seen = 1;
    bi_size = MEM32(dib_va + 0);
    width = (int32_t)MEM32(dib_va + 4);
    height_stored = (int32_t)MEM32(dib_va + 8);
    bitcount = MEM16(dib_va + 14);
    compression = MEM32(dib_va + 16);
    left = (int32_t)MEM32(rect_va + 0);
    top = (int32_t)MEM32(rect_va + 4);
    right = (int32_t)MEM32(rect_va + 8);
    bottom = (int32_t)MEM32(rect_va + 12);
    (void)context;

    if (width <= 0 || height_stored == 0 || bi_size < 40 ||
        (bitcount != 32 && bitcount != 24 && bitcount != 16) ||
        compression != 0) {
        if (!warned_format++) {
            fprintf(stderr,
                    "[gl] unsupported movie DIB: %dx%d bitcount=%u compression=%u "
                    "hdr=%u rect=%d,%d,%d,%d\n",
                    (int)width, (int)height_stored, (unsigned)bitcount,
                    (unsigned)compression, (unsigned)bi_size,
                    (int)left, (int)top, (int)right, (int)bottom);
        }
        return;
    }
    height = height_stored < 0 ? -height_stored : height_stored;
    topdown = height_stored < 0;
    pixels = (const uint8_t *)hle_ptr(dib_va + bi_size);
    if (!pixels) return;
    bytes_per_pixel = bitcount == 16 ? 2 : bitcount == 24 ? 3 : 4;
    stride = ((uint32_t)width * (uint32_t)bytes_per_pixel + 3u) & ~3u;
    if (bitcount == 16 || bitcount == 24) {
        size_t need = (size_t)width * (size_t)height * 4u;
        int x, y;
        if (need > rgba_scratch_capacity) {
            uint8_t *grown = (uint8_t *)realloc(rgba_scratch, need);
            if (!grown) return;
            rgba_scratch = grown;
            rgba_scratch_capacity = need;
        }
        if (bitcount == 16) {
            for (y = 0; y < height; ++y) {
                const uint8_t *src = pixels + (size_t)y * stride;
                uint8_t *dst = rgba_scratch + (size_t)y * (size_t)width * 4u;
                for (x = 0; x < width; ++x) {
                    uint16_t v = (uint16_t)(src[x * 2] |
                                            ((uint16_t)src[x * 2 + 1] << 8));
                    uint8_t r = (uint8_t)((v >> 10) & 0x1Fu);
                    uint8_t g = (uint8_t)((v >> 5) & 0x1Fu);
                    uint8_t b = (uint8_t)(v & 0x1Fu);
                    dst[x * 4 + 0] = (uint8_t)((b << 3) | (b >> 2));
                    dst[x * 4 + 1] = (uint8_t)((g << 3) | (g >> 2));
                    dst[x * 4 + 2] = (uint8_t)((r << 3) | (r >> 2));
                    dst[x * 4 + 3] = 255;
                }
            }
        } else {
            for (y = 0; y < height; ++y) {
                const uint8_t *src = pixels + (size_t)y * stride;
                uint8_t *dst = rgba_scratch + (size_t)y * (size_t)width * 4u;
                for (x = 0; x < width; ++x) {
                    dst[x * 4 + 0] = src[x * 3 + 0];
                    dst[x * 4 + 1] = src[x * 3 + 1];
                    dst[x * 4 + 2] = src[x * 3 + 2];
                    dst[x * 4 + 3] = 255;
                }
            }
        }
        upload_pixels = rgba_scratch;
    } else {
        upload_pixels = pixels;
    }

    if (movie_trace() && (movie_trace_count < 3 ||
                          (movie_trace_count % 120) == 0)) {
        fprintf(stderr,
                "[gl] movie draw: %dx%d bits=%u topdown=%d stride=%u "
                "rect=%d,%d-%d,%d frame=%u\n",
                (int)width, height, (unsigned)bitcount, topdown,
                (unsigned)stride, (int)left, (int)top, (int)right,
                (int)bottom, (unsigned)g_frame_number);
    }
    ++movie_trace_count;

    depth_was = glIsEnabled(GL_DEPTH_TEST);
    blend_was = glIsEnabled(GL_BLEND);
    cull_was = glIsEnabled(GL_CULL_FACE);
    texture_was = glIsEnabled(GL_TEXTURE_2D);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &previous_align);

    if (!movie_texture) {
        glGenTextures(1, &movie_texture);
        if (!movie_texture) return;
    }
    glBindTexture(GL_TEXTURE_2D, movie_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_BGRA,
                 GL_UNSIGNED_BYTE, upload_pixels);

    gl_update_view();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBindTexture(GL_TEXTURE_2D, movie_texture);

    glBegin(GL_QUADS);
    if (topdown) {
        glTexCoord2f(0.0f, 0.0f); glVertex2f((float)left, (float)top);
        glTexCoord2f(1.0f, 0.0f); glVertex2f((float)right, (float)top);
        glTexCoord2f(1.0f, 1.0f); glVertex2f((float)right, (float)bottom);
        glTexCoord2f(0.0f, 1.0f); glVertex2f((float)left, (float)bottom);
    } else {
        glTexCoord2f(0.0f, 1.0f); glVertex2f((float)left, (float)top);
        glTexCoord2f(1.0f, 1.0f); glVertex2f((float)right, (float)top);
        glTexCoord2f(1.0f, 0.0f); glVertex2f((float)right, (float)bottom);
        glTexCoord2f(0.0f, 0.0f); glVertex2f((float)left, (float)bottom);
    }
    glEnd();

    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_texture);
    if (texture_was) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
    if (cull_was) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (blend_was) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (depth_was) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, previous_align);
}

static void gl_slot_dispatch(int index) {
    uint32_t args[4];
    uint32_t offset = (uint32_t)index * 4u;
    uint32_t result = 1;
    uint32_t call = g_slot_calls[index]++;

    args[0] = A32(0);
    args[1] = A32(1);
    args[2] = A32(2);
    args[3] = A32(3);

    if (verbose() && call < 64) {
        fprintf(stderr,
                "[gl] slot 0x%02X from 0x%08X args %08X %08X %08X %08X\n",
                offset, (unsigned)g_cur_func, args[0], args[1], args[2], args[3]);
    }
    if (framelog_target() >= 0 && (int)g_frame_number == framelog_target()) {
        fprintf(stderr,
                "[gl-frame] call slot=%02X args %08X %08X %08X %08X\n",
                (unsigned)offset, (unsigned)args[0], (unsigned)args[1],
                (unsigned)args[2], (unsigned)args[3]);
    }

    if (offset == 0x48) g_current_texture_id = args[0];
    if (offset == 0x40) g_current_state_id = args[0];

    /* Bring-up: keep the software driver's mode/table registration alive while
     * the native backend takes over frame and draw calls.  These two calls
     * populate engine-side mode and texture-format tables that the KLib scene
     * code consumes.  They will be replaced by native registration later. */
    if (!g_native_driver && offset == 0x04 && g_original_slot[index]) {
        result = hle_call_guest(g_original_slot[index], 4, args);
        if (verbose()) {
            fprintf(stderr, "[gl] delegated slot 0x04 -> 0x%08X\n",
                    (unsigned)result);
        }
        dump_formats();
        dump_modes_and_drivers("slot04", 0x487A78u);
    } else if (!g_native_driver && offset == 0x84 && g_original_slot[index]) {
        result = hle_call_guest(g_original_slot[index], 1, args);
        if (verbose()) {
            fprintf(stderr, "[gl] delegated slot 0x84 -> 0x%08X\n",
                    (unsigned)result);
        }
    } else if (g_native_driver && offset == 0x04) {
        register_texture_formats();
        dump_formats();
        dump_modes_and_drivers("native-slot04", 0x487A78u);
    }

    if (offset == 0x0C) dump_tca(args[0], args[1]);
    if (offset >= 0x54 && offset <= 0x70) dump_vertices(offset, args[0]);
    if (offset == 0x20) log_software_depth_constants();

    if (g_gl_ready) {
        switch (offset) {
        case 0x0C:
            gl_upload_tca(args[0], args[1]);
            break;
        case 0x18:
            if (framelog_target() >= 0 &&
                (int)g_frame_number == framelog_target()) {
                fprintf(stderr, "[gl-frame] slot 0x18 args %08X %08X\n",
                        (unsigned)args[0], (unsigned)args[1]);
            }
            break;
        case 0x1C: {
            uint32_t color = args[0];
            if (framelog_target() >= 0 &&
                (int)g_frame_number == framelog_target()) {
                fprintf(stderr, "[gl-frame] clear1C color=%u,%u,%u\n",
                        (unsigned)(color ? MEM8(color) : 0),
                        (unsigned)(color ? MEM8(color + 1) : 0),
                        (unsigned)(color ? MEM8(color + 2) : 0));
            }
            if (color) {
                gl_clear_to((float)MEM8(color) / 255.0f,
                            (float)MEM8(color + 1) / 255.0f,
                            (float)MEM8(color + 2) / 255.0f);
            }
            break;
        }
        case 0x2C:
            if (framelog_target() >= 0 &&
                (int)g_frame_number == framelog_target()) {
                fprintf(stderr, "[gl-frame] clear2C black\n");
            }
            gl_clear_to(0.0f, 0.0f, 0.0f);
            break;
        case 0x90:
            g_depth_func = depth_func_from_glide(args[0]);
            glDepthFunc(g_depth_func);
            break;
        case 0x20:
            if (framelog_target() >= 0 &&
                (int)g_frame_number == framelog_target()) {
                fprintf(stderr, "[gl-frame] present frame %u\n",
                        (unsigned)g_frame_number);
            }
            gl_update_view();
            gl_auto_input_start();
            if (g_fbo_active) gl_present_fbo_to_window();
            host_ui_overlay_draw_gl();
            gl_capture_frame();
            if (inputlog_enabled() && g_frame_number % 60u == 0u) {
                int hx, hy;
                hle_input_position(&hx, &hy);
                fprintf(stderr,
                        "[input-log] frame=%u t=%u g48c794=%u lbutton_reads=%d "
                        "cursor=%d,%d game=%u,%u\n",
                        (unsigned)g_frame_number, (unsigned)hle_ticks_ms(),
                        (unsigned)MEM32(0x48C794u), hle_lbutton_reads,
                        hx, hy,
                        (unsigned)(MEM32(0x48BE04u) & 0xFFFFu),
                        (unsigned)(MEM32(0x48BE00u) & 0xFFFFu));
            }
            ++g_frame_number;
            g_framelog_count = 0;
            if (g_window) SDL_GL_SwapWindow(g_window);
            gl_apply_render_target();
            break;
        case 0x74:
            gl_draw_triangle(args[0]);
            break;
        case 0x8C:
            gl_draw_movie_frame(args[0], args[1], args[2]);
            break;
        default:
            if (offset >= 0x54 && offset <= 0x70) {
                gl_draw_polygon(offset, args[0]);
            }
            break;
        }
    }

    (void)g_active;
    RET(result, 0);
}

#define GL_DEFINE_SLOT(n) \
    static void gl_slot_##n(void) { gl_slot_dispatch(n); }
GL_SLOT_LIST(GL_DEFINE_SLOT)

#define GL_STR_(x) #x
#define GL_STR(x) GL_STR_(x)
#define GL_SLOT_NAME(n) "KLibGL_Slot" GL_STR(n)
#define GL_SLOT_SHIM(n) { GL_SLOT_NAME(n), gl_slot_##n },

static void gl_hook(void) {
    uint32_t callbacks = A32(0);
    uint32_t slot_base;
    uint32_t count;
    uint32_t index;

    if (!callbacks) {
        fprintf(stderr, "[gl] HookDll called without a callback table\n");
        RET(0, 0);
    }

    slot_base = MEM32(callbacks + 4);   /* callback[1]: driver table base */
    count = MEM32(callbacks + 12);      /* callback[3]: plugins already hooked */
    dump_modes_and_drivers("hook", callbacks);
    if (!slot_base) {
        fprintf(stderr, "[gl] HookDll called without a driver table\n");
        RET(0, 0);
    }

    if (!count) {
        /* No earlier graphics plugin is loaded: own slot 0 and register our
         * mode and driver descriptors directly. */
        if (!register_native_driver(callbacks)) {
            RET(0, 0);
        }
        memset(g_original_slot, 0, sizeof g_original_slot);
        for (int i = 0; i < DRIVER_SLOT_COUNT; ++i) {
            MEM32(slot_base + (uint32_t)i * 4u) = g_slot_va[i];
        }
        g_native_driver = 1;
        g_active = 1;
        dump_modes_and_drivers("native-hook", callbacks);
        fprintf(stderr,
                "[gl] registered native OpenGL driver in slot 0 at %08X "
                "(table base %08X)\n",
                slot_base, slot_base);
        RET(1, 0);
    }

    /* Legacy bring-up path: if the software driver was registered first,
     * replace its function table but keep its registration alive. */
    index = count - 1u;
    {
        uint32_t slot = slot_base + index * DRIVER_SLOT_STRIDE;
        for (int i = 0; i < DRIVER_SLOT_COUNT; ++i) {
            g_original_slot[i] = MEM32(slot + (uint32_t)i * 4u);
            MEM32(slot + (uint32_t)i * 4u) = g_slot_va[i];
        }
        g_active = 1;
        fprintf(stderr,
                "[gl] hijacking driver slot %u at %08X (table base %08X)\n",
                (unsigned)index, slot, slot_base);
    }

    /* Return failure: the engine discards this virtual module and keeps the
     * software driver registration (whose function table is now ours). */
    RET(0, 0);
}

static win32hle_shim win32hle_renderer[] = {
    {"KLIB_OpenGL_HookDll", gl_hook},
    GL_SLOT_LIST(GL_SLOT_SHIM)
    {NULL, NULL},
};

void renderer_gl_register(void) {
    char name[32];

    if (g_registered) return;
    g_registered = 1;

    if (win32hle_register(win32hle_renderer) != DRIVER_SLOT_COUNT + 1) {
        fprintf(stderr, "[gl] warning: unexpected shim registration count\n");
    }

    for (int i = 0; i < DRIVER_SLOT_COUNT; ++i) {
        snprintf(name, sizeof name, "KLibGL_Slot%d", i);
        g_slot_va[i] = hle_resolve(name);
        if (!g_slot_va[i]) {
            fprintf(stderr, "[gl] cannot resolve shim %s\n", name);
            abort();
        }
    }

    fprintf(stderr, "[gl] registered %d driver shims\n", DRIVER_SLOT_COUNT);
}
