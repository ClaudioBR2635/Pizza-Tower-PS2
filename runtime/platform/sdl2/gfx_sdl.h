/* SPDX-License-Identifier: GPL-3.0-or-later
 * Ligação entre os backends gráficos do PC (gfx_gl.c / gfx_sdlren.c) e o main_sdl2.c. */
#ifndef PT_GFX_SDL_H
#define PT_GFX_SDL_H
#include <SDL.h>

SDL_Window* gfx_sdl_window(void);
void sdl_before_present(void);   /* definido no main: capturas (--shot) */

#endif
