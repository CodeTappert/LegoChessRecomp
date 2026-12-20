#ifndef LEGOCHESS_RENDERER_GL_H
#define LEGOCHESS_RENDERER_GL_H

#include <stdint.h>

/* Register the native OpenGL renderer's HLE shims and cache their VAs. */
void renderer_gl_register(void);

/* Select engine-version-specific guest data layout (for example the base 1.0
 * texture-format table address) from the lifted executable's entry point. */
void renderer_gl_set_engine_entry(uint32_t entry);

/* Set SDL's OpenGL attributes and initialise video before the HLE window is
 * created in its OpenGL mode.  Returns 0 on success. */
int renderer_gl_prepare_screen(void);

/* Create and make current the OpenGL context on the HLE window, and install
 * the renderer's initial GL state.  Returns 0 on success. */
int renderer_gl_init_display(void);

/* Internal render resolution.  width and height of 0 mean "match the window"
 * (the original direct-to-window path).  A fixed size renders the game into
 * an offscreen target and scales it to the window. */
void renderer_gl_set_render_resolution(int width, int height);

#endif
