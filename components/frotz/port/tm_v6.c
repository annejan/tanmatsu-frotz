// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The screen of version 6 stories (Zork Zero, Shogun, Journey, Arthur):
// the Z-machine counts in pixels there, and pictures go anywhere. The
// story draws into a canvas of 800 x 480 pixels in PSRAM, upright; a flush
// copies the rectangle that changed into the panel's picture, turned as
// the panel needs. Where the panel's picture puts a pixel is measured once
// at the start (find_layout), so the copy follows pax's own rotation.

#include "tm_v6.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"

static const char TAG[] = "v6";

bool      tm_v6;
uint16_t* tm_v6_pixels;

static pax_buf_t canvas;
static int       cursor_x, cursor_y;
// The rectangle that changed since the last flush: [x0, x1) x [y0, y1).
static int dirty_x0 = TM_V6_WIDTH, dirty_y0 = TM_V6_HEIGHT, dirty_x1, dirty_y1;
// The cursor as last shown on the panel, or -1.
static int shown_x = -1, shown_y;

// The panel's picture: index of the canvas pixel (x, y) is
// origin + x * step_x + y * step_y; swap: the bytes of each pixel are
// swapped.
static long origin, step_x, step_y;
static bool swap;

static uint16_t rgb565(uint32_t argb) {
    return (uint16_t)(((argb >> 8) & 0xF800) | ((argb >> 5) & 0x07E0) | ((argb >> 3) & 0x001F));
}

// Finds where pax puts pixel (x, y) in the panel's picture: sets it white
// in a black picture and looks for it.
static long find_pixel(pax_buf_t* fb, int x, int y) {
    uint16_t*    raw = pax_buf_get_pixels_rw(fb);
    const size_t n   = (size_t)pax_buf_get_width(fb) * pax_buf_get_height(fb);
    pax_set_pixel(fb, 0xFFFFFFFF, x, y);
    long found = -1;
    for (size_t i = 0; i < n; i++) {
        if (raw[i] != 0) {
            found  = (long)i;
            raw[i] = 0;
            break;
        }
    }
    return found;
}

static bool find_layout(void) {
    pax_buf_t* fb = tm_screen_buf();
    tm_screen_begin_draw();
    pax_background(fb, 0xFF000000);
    origin   = find_pixel(fb, 0, 0);
    long px  = find_pixel(fb, 1, 0);
    long py  = find_pixel(fb, 0, 1);
    step_x   = px - origin;
    step_y   = py - origin;
    // Red: 0xF800 if the picture keeps the CPU's byte order.
    pax_set_pixel(fb, 0xFFFF0000, 0, 0);
    uint16_t* raw = pax_buf_get_pixels_rw(fb);
    swap          = raw[origin] != 0xF800;
    raw[origin]   = 0;
    ESP_LOGI(TAG, "panel layout: origin %ld, x step %ld, y step %ld%s", origin, step_x, step_y,
             swap ? ", bytes swapped" : "");
    return origin >= 0 && px >= 0 && py >= 0;
}

bool tm_v6_start(void) {
    if (tm_v6_pixels == NULL) {
        tm_v6_pixels = malloc((size_t)TM_V6_WIDTH * TM_V6_HEIGHT * sizeof(uint16_t));
        if (tm_v6_pixels == NULL) {
            ESP_LOGE(TAG, "No memory for the canvas");
            return false;
        }
        pax_buf_init(&canvas, tm_v6_pixels, TM_V6_WIDTH, TM_V6_HEIGHT, PAX_BUF_16_565RGB);
        if (!find_layout()) {
            ESP_LOGE(TAG, "Cannot find the panel's pixel layout");
            return false;
        }
    }
    tm_v6 = true;
    tm_v6_clear(0xFF000000);
    return true;
}

void tm_v6_touch(int x, int y, int w, int h) {
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > TM_V6_WIDTH) {
        w = TM_V6_WIDTH - x;
    }
    if (y + h > TM_V6_HEIGHT) {
        h = TM_V6_HEIGHT - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    dirty_x0 = x < dirty_x0 ? x : dirty_x0;
    dirty_y0 = y < dirty_y0 ? y : dirty_y0;
    dirty_x1 = x + w > dirty_x1 ? x + w : dirty_x1;
    dirty_y1 = y + h > dirty_y1 ? y + h : dirty_y1;
}

void tm_v6_clear(uint32_t argb) {
    tm_v6_fill(0, 0, TM_V6_WIDTH, TM_V6_HEIGHT, argb);
    cursor_x = cursor_y = 0;
}

void tm_v6_set_cursor(int y, int x) {
    cursor_y = y < 0 ? 0 : y >= TM_V6_HEIGHT ? TM_V6_HEIGHT - 1 : y;
    cursor_x = x < 0 ? 0 : x >= TM_V6_WIDTH ? TM_V6_WIDTH - 1 : x;
}

void tm_v6_get_cursor(int* y, int* x) {
    *y = cursor_y;
    *x = cursor_x;
}

void tm_v6_glyph(uint32_t c, int style, uint32_t fg, uint32_t bg) {
    if (style & REVERSE_STYLE) {
        uint32_t t = fg;
        fg         = bg;
        bg         = t;
    }
    tm_draw_glyph(&canvas, cursor_x, cursor_y, c, style, fg, bg);
    tm_v6_touch(cursor_x, cursor_y, TM_CELL_W, TM_CELL_H);
    cursor_x += TM_CELL_W;
    if (cursor_x > TM_V6_WIDTH - TM_CELL_W) {
        cursor_x = TM_V6_WIDTH - TM_CELL_W;
    }
}

void tm_v6_fill(int x, int y, int w, int h, uint32_t argb) {
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > TM_V6_WIDTH) {
        w = TM_V6_WIDTH - x;
    }
    if (y + h > TM_V6_HEIGHT) {
        h = TM_V6_HEIGHT - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    const uint16_t c = rgb565(argb);
    for (int r = y; r < y + h; r++) {
        uint16_t* p = tm_v6_pixels + (size_t)r * TM_V6_WIDTH + x;
        for (int i = 0; i < w; i++) {
            p[i] = c;
        }
    }
    tm_v6_touch(x, y, w, h);
}

void tm_v6_scroll(int x, int y, int w, int h, int units, uint32_t argb) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > TM_V6_WIDTH || y + h > TM_V6_HEIGHT) {
        return;
    }
    if (units >= h || -units >= h) {
        tm_v6_fill(x, y, w, h, argb);
        return;
    }
    const size_t bytes = (size_t)w * sizeof(uint16_t);
    if (units > 0) {
        for (int r = y; r < y + h - units; r++) {
            memcpy(tm_v6_pixels + (size_t)r * TM_V6_WIDTH + x, tm_v6_pixels + (size_t)(r + units) * TM_V6_WIDTH + x,
                   bytes);
        }
        tm_v6_fill(x, y + h - units, w, units, argb);
    } else if (units < 0) {
        for (int r = y + h - 1; r >= y - units; r--) {
            memcpy(tm_v6_pixels + (size_t)r * TM_V6_WIDTH + x, tm_v6_pixels + (size_t)(r + units) * TM_V6_WIDTH + x,
                   bytes);
        }
        tm_v6_fill(x, y, w, -units, argb);
    }
    tm_v6_touch(x, y, w, h);
}

uint16_t tm_v6_peek(void) {
    return tm_v6_pixels[(size_t)cursor_y * TM_V6_WIDTH + cursor_x];
}

static void copy_out(uint16_t* raw, int x0, int y0, int x1, int y1) {
    for (int y = y0; y < y1; y++) {
        const uint16_t* src = tm_v6_pixels + (size_t)y * TM_V6_WIDTH;
        long            dst = origin + y * step_y + x0 * step_x;
        if (swap) {
            for (int x = x0; x < x1; x++, dst += step_x) {
                raw[dst] = (uint16_t)(src[x] << 8 | src[x] >> 8);
            }
        } else {
            for (int x = x0; x < x1; x++, dst += step_x) {
                raw[dst] = src[x];
            }
        }
    }
}

void tm_v6_flush(bool show_cursor) {
    // The cursor shown last time goes away (it is only in the panel's
    // picture, not on the canvas).
    if (shown_x >= 0) {
        tm_v6_touch(shown_x, shown_y, TM_CELL_W, TM_CELL_H);
        shown_x = -1;
    }
    if (dirty_x1 <= dirty_x0 && !show_cursor) {
        return;
    }
    tm_screen_begin_draw();
    uint16_t* raw = pax_buf_get_pixels_rw(tm_screen_buf());
    if (dirty_x1 > dirty_x0) {
        copy_out(raw, dirty_x0, dirty_y0, dirty_x1, dirty_y1);
    }
    dirty_x0 = TM_V6_WIDTH;
    dirty_y0 = TM_V6_HEIGHT;
    dirty_x1 = dirty_y1 = 0;
    if (show_cursor) {
        // A bar at the foot of the cell, in the colours turned round.
        const int x = cursor_x, y = cursor_y + TM_CELL_H - 3;
        for (int r = y; r < y + 2 && r < TM_V6_HEIGHT; r++) {
            for (int c = x; c < x + TM_CELL_W && c < TM_V6_WIDTH; c++) {
                const uint16_t v                = (uint16_t)~tm_v6_pixels[(size_t)r * TM_V6_WIDTH + c];
                raw[origin + r * step_y + c * step_x] = swap ? (uint16_t)(v << 8 | v >> 8) : v;
            }
        }
        shown_x = cursor_x;
        shown_y = cursor_y;
    }
    tm_screen_present();
}
