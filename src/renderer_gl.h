#ifndef LEGOCHESS_RENDERER_GL_H
#define LEGOCHESS_RENDERER_GL_H

#include <stdint.h>

/* Register the native OpenGL renderer's HLE shims and cache their VAs. */
void renderer_gl_register(void);

/* Set SDL's OpenGL attributes and initialise video before the HLE window is
 * created in its OpenGL mode.  Returns 0 on success. */
int renderer_gl_prepare_screen(void);

/* Create and make current the OpenGL context on the HLE window, and install
 * the renderer's initial GL state.  Returns 0 on success. */
int renderer_gl_init_display(void);

#endif
