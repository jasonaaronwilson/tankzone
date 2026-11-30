#ifndef VECTOR_FONT_H
#define VECTOR_FONT_H

#include <SDL.h>

/* Draw uppercase/ASCII vector text at (x, y) with given character height in pixels */
void vfont_draw(SDL_Renderer *ren, int x, int y, float size, const char *text,
                Uint8 r, Uint8 g, Uint8 b);

/* Draw centered horizontally around cx */
void vfont_draw_centered(SDL_Renderer *ren, int cx, int y, float size, const char *text,
                         Uint8 r, Uint8 g, Uint8 b);

int vfont_measure_width(float size, const char *text);

#endif
