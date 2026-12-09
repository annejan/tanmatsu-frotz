// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The screen of version 6 stories (tm_v6.c): pixels instead of character
// cells, with Infocom's pictures (tm_pictures.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pax_gfx.h"

#define TM_V6_WIDTH  800
#define TM_V6_HEIGHT 480

// A cell in Infocom's character graphics font (font 3): a style bit that
// the Z-machine does not use.
#define FONT3_STYLE 0x40

// True while a version 6 story runs: the os_* functions of tm_screen.c
// then work in pixels on the canvas.
extern bool tm_v6;

// The canvas: TM_V6_WIDTH x TM_V6_HEIGHT pixels, RGB565.
extern uint16_t* tm_v6_pixels;

bool tm_v6_start(void);
void tm_v6_clear(uint32_t argb);
void tm_v6_set_cursor(int y, int x);
void tm_v6_get_cursor(int* y, int* x);
// Draws a character cell at the cursor and moves the cursor on.
void tm_v6_glyph(uint32_t c, int style, uint32_t fg, uint32_t bg);
void tm_v6_fill(int x, int y, int w, int h, uint32_t argb);
// Moves the pixels of a rectangle up (units > 0) or down and fills the
// rest with argb.
void tm_v6_scroll(int x, int y, int w, int h, int units, uint32_t argb);
uint16_t tm_v6_peek(void);
// Marks a rectangle as changed (after writing tm_v6_pixels).
void tm_v6_touch(int x, int y, int w, int h);
void tm_v6_flush(bool show_cursor);

// The pixels drawn by tm_draw_glyph: shared with the grid (tm_screen.c).
void tm_draw_glyph(pax_buf_t* buf, int x, int y, uint32_t c, int style, uint32_t fg, uint32_t bg);
pax_buf_t* tm_screen_buf(void);
void       tm_screen_begin_draw(void);
void       tm_screen_present(void);

// Infocom's pictures (tm_pictures.c): the .MG1 file next to the story.
bool tm_pictures_open(const char* story_file);
bool tm_pictures_data(int picture, int* height, int* width);
void tm_pictures_draw(int picture, int y, int x);
