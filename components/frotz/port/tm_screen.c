// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The screen: Frotz's output functions (os_display_char and the others in
// frotz.h) write into a grid of cells, as in Frotz's dumb front end
// (src/dumb/doutput.c). tm_screen_flush() draws the rows that changed into
// a picture of the whole panel and sends it to the panel. Frotz calls it
// through the input functions, before it waits for a key.

#include <string.h>

#include "bsp/display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "terminal_font.h"
#include "tm_font3.h"
#include "tm_v6.h"

static const char TAG[] = "screen";


typedef struct {
    uint16_t c;
    uint8_t  style;
    uint8_t  fg;
    uint8_t  bg;
} cell_t;

static cell_t    cells[TM_ROWS][TM_COLS];
static bool      dirty[TM_ROWS];
static int       cursor_row, cursor_col;
static int       cursor_shown_row = -1;
static int       current_style;
static int       current_font = TEXT_FONT;
static int       current_fg = WHITE_COLOUR;
static int       current_bg = BLACK_COLOUR;
static pax_buf_t fb;
static size_t    h_res, v_res;
static bool      blit_pending;

// The Z-machine colours 2 to 12 (Z-machine standard 1.1, section 8.3.1),
// as the panel shows them. White is a little grey: white text on black is
// hard to read for long.
static const uint32_t palette[13] = {
    0xFF000000, 0xFF000000,
    0xFF000000,  // 2 black
    0xFFE84040,  // 3 red
    0xFF40D040,  // 4 green
    0xFFE8E040,  // 5 yellow
    0xFF4878E0,  // 6 blue
    0xFFE040E0,  // 7 magenta
    0xFF40E0E0,  // 8 cyan
    0xFFE0E0D8,  // 9 white
    0xFFB0B0B0,  // 10 light grey
    0xFF888888,  // 11 medium grey
    0xFF585858,  // 12 dark grey
};

// The same colours as 15-bit values, for @set_true_colour (standard 1.1,
// section 8.3.7).
static const zword true_colours[13] = {
    0, 0, 0x0000, 0x001D, 0x0340, 0x03BD, 0x59A0, 0x7C1F, 0x77A0, 0x7FFF, 0x5AD6, 0x4631, 0x2D6B,
};

static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

bool tm_screen_init(void) {
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    if (bsp_display_get_parameters(&h_res, &v_res, &format, &endian) != ESP_OK) {
        return false;
    }
    pax_buf_init(&fb, NULL, h_res, v_res, PAX_BUF_16_565RGB);
    pax_buf_reversed(&fb, endian == BSP_DISPLAY_ENDIAN_BIG);
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90:
            pax_buf_set_orientation(&fb, PAX_O_ROT_CCW);
            break;
        case BSP_DISPLAY_ROTATION_180:
            pax_buf_set_orientation(&fb, PAX_O_ROT_HALF);
            break;
        case BSP_DISPLAY_ROTATION_270:
            pax_buf_set_orientation(&fb, PAX_O_ROT_CW);
            break;
        default:
            break;
    }
    ESP_LOGI(TAG, "panel %ux%u, picture %dx%d", (unsigned)h_res, (unsigned)v_res, pax_buf_get_width(&fb),
             pax_buf_get_height(&fb));
    pax_background(&fb, palette[BLACK_COLOUR]);
    tm_screen_clear();
    return true;
}

void tm_screen_clear(void) {
    if (tm_v6) {
        tm_v6_clear(palette[BLACK_COLOUR]);
    }
    for (int r = 0; r < TM_ROWS; r++) {
        for (int c = 0; c < TM_COLS; c++) {
            cells[r][c] = (cell_t){' ', 0, WHITE_COLOUR, BLACK_COLOUR};
        }
        dirty[r] = true;
    }
    cursor_row = cursor_col = 0;
}

void tm_screen_put(int row, int col, uint16_t c, int style, int fg, int bg) {
    if (row < 0 || row >= TM_ROWS || col < 0 || col >= TM_COLS) {
        return;
    }
    cell_t cell = {c, (uint8_t)style, (uint8_t)fg, (uint8_t)bg};
    if (memcmp(&cells[row][col], &cell, sizeof(cell)) != 0) {
        cells[row][col] = cell;
        dirty[row]      = true;
    }
}

// Writes UTF-8 text from (row, col) on; text past the end of the row is
// cut off.
void tm_screen_text(int row, int col, const char* utf8, int style, int fg, int bg) {
    const unsigned char* p = (const unsigned char*)utf8;
    while (*p != '\0' && col < TM_COLS) {
        uint32_t cp = *p++;
        if (cp >= 0xC0) {
            int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
            cp &= 0x3F >> more;
            while (more-- > 0 && (*p & 0xC0) == 0x80) {
                cp = (cp << 6) | (*p++ & 0x3F);
            }
        }
        tm_screen_put(row, col++, cp > 0xFFFF ? '?' : (uint16_t)cp, style, fg, bg);
    }
}

void tm_screen_set_cursor(int row, int col) {
    if (tm_v6) {
        tm_v6_set_cursor(row, col);
        return;
    }
    cursor_row = clamp(row, 0, TM_ROWS - 1);
    cursor_col = clamp(col, 0, TM_COLS - 1);
}

void tm_screen_get_cursor(int* row, int* col) {
    if (tm_v6) {
        tm_v6_get_cursor(row, col);
        return;
    }
    *row = cursor_row;
    *col = cursor_col;
}

void tm_screen_get_cell(int row, int col, uint16_t* c, int* style, int* fg, int* bg) {
    const cell_t* cell = &cells[row][col];
    *c                 = cell->c;
    *style             = cell->style;
    *fg                = cell->fg;
    *bg                = cell->bg;
}

uint16_t tm_screen_get(int row, int col) {
    if (row < 0 || row >= TM_ROWS || col < 0 || col >= TM_COLS) {
        return ' ';
    }
    return cells[row][col].c;
}

// Colour 16: the colour os_peek_colour found under the cursor (version 6).
static uint32_t peeked = 0xFF000000;

static uint32_t colour(int index) {
    if (index == 16) {
        return peeked;
    }
    return palette[index >= 2 && index <= 12 ? index : WHITE_COLOUR];
}

// Draws one character cell at (x, y) in pixels: the background, the
// glyph (from the text font, or from font 3 with FONT3_STYLE) and the
// underline of emphasis.
void tm_draw_glyph(pax_buf_t* buf, int x, int y, uint32_t c, int style, uint32_t fg, uint32_t bg) {
    pax_simple_rect(buf, bg, x, y, TM_CELL_W, TM_CELL_H);
    if (style & FONT3_STYLE) {
        // The 8 x 8 glyph stretched over the whole cell, so that lines
        // join the lines of the next cells. Each run of set pixels in a
        // glyph row is one rectangle.
        if (c >= 32 && c <= 126) {
            const uint8_t* glyph = tm_font3[c - 32];
            for (int gy = 0; gy < 8; gy++) {
                const int y0 = y + gy * TM_CELL_H / 8;
                const int y1 = y + (gy + 1) * TM_CELL_H / 8;
                for (int gx = 0; gx < 8;) {
                    if (!(glyph[gy] & (0x80 >> gx))) {
                        gx++;
                        continue;
                    }
                    int end = gx;
                    while (end < 8 && (glyph[gy] & (0x80 >> end))) {
                        end++;
                    }
                    const int x0 = x + gx * TM_CELL_W / 8;
                    const int x1 = x + end * TM_CELL_W / 8;
                    pax_simple_rect(buf, fg, x0, y0, x1 - x0, y1 - y0);
                    gx = end;
                }
            }
        }
    } else if (c != ' ') {
        if (!terminal_font_has_glyph(c)) {
            c = '?';
        }
        char text[4];
        if (c < 0x80) {
            text[0] = (char)c;
            text[1] = '\0';
        } else if (c < 0x800) {
            text[0] = (char)(0xC0 | (c >> 6));
            text[1] = (char)(0x80 | (c & 0x3F));
            text[2] = '\0';
        } else {
            text[0] = (char)(0xE0 | (c >> 12));
            text[1] = (char)(0x80 | ((c >> 6) & 0x3F));
            text[2] = (char)(0x80 | (c & 0x3F));
            text[3] = '\0';
        }
        pax_draw_text(buf, fg, terminal_font, TERMINAL_FONT_HEIGHT, x + 1, y + 2, text);
        // Bold: the glyph once more, one pixel to the right.
        if (style & BOLDFACE_STYLE) {
            pax_draw_text(buf, fg, terminal_font, TERMINAL_FONT_HEIGHT, x + 2, y + 2, text);
        }
    }
    if (style & EMPHASIS_STYLE) {
        pax_simple_rect(buf, fg, x, y + TM_CELL_H - 2, TM_CELL_W, 1);
    }
}

static void draw_cell(int row, int col, bool cursor) {
    const cell_t* cell = &cells[row][col];
    uint32_t      fg   = colour(cell->fg);
    uint32_t      bg   = colour(cell->bg);
    if (cell->bg < 2 || cell->bg > 12) {
        bg = palette[BLACK_COLOUR];
    }
    if (((cell->style & REVERSE_STYLE) != 0) != cursor) {
        uint32_t swap = fg;
        fg            = bg;
        bg            = swap;
    }
    tm_draw_glyph(&fb, col * TM_CELL_W, row * TM_CELL_H, cell->c, cell->style, fg, bg);
}

// A question on the bottom row of the panel, over whatever is there (the
// grid or the version 6 canvas), until tm_screen_redraw.
void tm_screen_overlay(const char* text) {
    tm_screen_begin_draw();
    const int y = (TM_ROWS - 1) * TM_CELL_H;
    const int len = (int)strlen(text);
    for (int c = 0; c < TM_COLS; c++) {
        const uint32_t ch = c < len ? (uint8_t)text[c] : ' ';
        tm_draw_glyph(&fb, c * TM_CELL_W, y, ch, 0, palette[BLACK_COLOUR], palette[WHITE_COLOUR]);
    }
    tm_screen_present();
}

// Draws the whole screen again (after tm_screen_overlay).
void tm_screen_redraw(void) {
    if (tm_v6) {
        tm_v6_touch(0, 0, TM_V6_WIDTH, TM_V6_HEIGHT);
    } else {
        for (int r = 0; r < TM_ROWS; r++) {
            dirty[r] = true;
        }
    }
    tm_screen_flush(false);
}

pax_buf_t* tm_screen_buf(void) {
    return &fb;
}

// Before drawing into the panel's picture: the panel driver may still be
// copying the last one.
void tm_screen_begin_draw(void) {
    if (blit_pending) {
        bsp_display_wait(UINT32_MAX);
        blit_pending = false;
    }
}

// Automatic rotation, on devices whose badge-bsp has it (the WHY2025 badge, with its accelerometer): the finished
// picture is turned with the device before it goes out. The picture is drawn for the default rotation as always, so
// nothing else changes. A quarter turn only fits a square panel; a half turn fits any. The functions are declared
// weak, so with a badge-bsp without them this does nothing.
extern esp_err_t              bsp_display_set_auto_rotation(bool enable) __attribute__((weak));
extern bsp_display_rotation_t bsp_display_get_rotation(void) __attribute__((weak));
static bsp_display_rotation_t shown_rotation;
static uint16_t*              turned = NULL;  // the turned picture

static bsp_display_rotation_t current_rotation(void) {
    static bool asked = false;
    if (!asked) {
        asked = true;
        if (bsp_display_set_auto_rotation != NULL) {
            bsp_display_set_auto_rotation(true);
        }
    }
    return bsp_display_get_rotation != NULL ? bsp_display_get_rotation() : bsp_display_get_default_rotation();
}

// Quarter turns of the panel's memory from the default rotation, in the direction of PAX's PAX_O_ROT_CCW (which is
// how tm_screen_init() lays out the default rotation 90)
static int extra_turns(void) {
    int turns = ((int)current_rotation() - (int)bsp_display_get_default_rotation()) & 3;
    if ((turns & 1) && h_res != v_res) {
        return 0;
    }
    return turns;
}

static const uint16_t* turn_picture(int turns) {
    const uint16_t* src = pax_buf_get_pixels(&fb);
    if (turns == 0) {
        return src;
    }
    if (turned == NULL) {
        turned = heap_caps_malloc(h_res * v_res * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (turned == NULL) {
            return src;
        }
    }
    const size_t w = h_res, h = v_res;
    for (size_t y = 0; y < h; y++) {
        uint16_t* out = turned + y * w;
        for (size_t x = 0; x < w; x++) {
            switch (turns) {
                case 1:  // the pixel at (x, y) goes to (y, h - 1 - x); w == h
                    out[x] = src[x * w + (w - 1 - y)];
                    break;
                case 2:
                    out[x] = src[(h - 1 - y) * w + (w - 1 - x)];
                    break;
                default:  // 3: the pixel at (x, y) goes to (w - 1 - y, x)
                    out[x] = src[(h - 1 - x) * w + y];
                    break;
            }
        }
    }
    return turned;
}

void tm_screen_present(void) {
    shown_rotation = current_rotation();
    const uint16_t* picture = turn_picture(extra_turns());
    bsp_display_blit(0, 0, h_res, v_res, picture);
    blit_pending = true;
}

void tm_screen_follow_rotation(void) {
    if (current_rotation() != shown_rotation) {
        tm_screen_begin_draw();  // the turned picture may still be going out
        tm_screen_present();
    }
}

void tm_screen_flush(bool show_cursor) {
    if (tm_v6) {
        tm_v6_flush(show_cursor);
        return;
    }
    if (cursor_shown_row >= 0) {
        dirty[cursor_shown_row] = true;
        cursor_shown_row        = -1;
    }
    if (show_cursor) {
        dirty[cursor_row] = true;
    }
    bool any = false;
    for (int r = 0; r < TM_ROWS; r++) {
        if (!dirty[r]) {
            continue;
        }
        if (!any) {
            tm_screen_begin_draw();
        }
        any = true;
        for (int c = 0; c < TM_COLS; c++) {
            draw_cell(r, c, show_cursor && r == cursor_row && c == cursor_col);
        }
        dirty[r] = false;
    }
    if (show_cursor) {
        cursor_shown_row = cursor_row;
    }
    if (any) {
        tm_screen_present();
    }
}

// Frotz's output functions. Rows and columns are counted from 1.

// Puts a character at the cursor and moves the cursor on. font3: draw it
// from Infocom's character graphics font.
static void put_glyph(zchar c, bool font3) {
    const int style = current_style | (font3 ? FONT3_STYLE : 0);
    if (tm_v6) {
        tm_v6_glyph(c, style, colour(current_fg), colour(current_bg));
        return;
    }
    tm_screen_put(cursor_row, cursor_col, c, style, current_fg, current_bg);
    if (++cursor_col == TM_COLS) {
        if (cursor_row == TM_ROWS - 1) {
            cursor_col--;
        } else {
            cursor_row++;
            cursor_col = 0;
        }
    }
}

static void put_char(zchar c) {
    put_glyph(c, false);
}

// The IBM PC's box-drawing characters 0xB0 to 0xDF (code page 437).
// Beyond Zork draws its frame with them when the interpreter is an IBM PC.
static const zchar cp437_boxes[48] = {
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
    0x255D, 0x255C, 0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
    0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
};

void os_display_char(zchar c) {
    if (story_id == BEYOND_ZORK && z_header.interpreter_number == INTERP_MSDOS && c >= 0xB0 && c <= 0xDF) {
        // Also in font 3: as an IBM PC, Beyond Zork selects font 3 and
        // still sends these.
        put_char(cp437_boxes[c - 0xB0]);
    } else if (current_font == GRAPHICS_FONT) {
        put_glyph(c >= 32 && c <= 126 ? c : ' ', true);
    } else if (c == ZC_GAP) {
        put_char(' ');
        put_char(' ');
    } else if (c == ZC_INDENT) {
        put_char(' ');
        put_char(' ');
        put_char(' ');
    } else if (c >= 24 && c <= 27) {
        // The IBM PC's arrows (the port reports an IBM PC, tm_os.c): Beyond
        // Zork prints them in "Use the up and down keys".
        static const zchar arrows[4] = {0x2191, 0x2193, 0x2192, 0x2190};
        put_char(arrows[c - 24]);
    } else if (c >= 32 && c != 127 && !(c >= 0x80 && c < ZC_LATIN1_MIN)) {
        put_char(c);
    }
}

void os_display_string(const zchar* s) {
    zchar c;
    while ((c = *s++) != 0) {
        if (c == ZC_NEW_FONT) {
            os_set_font(*s++);
        } else if (c == ZC_NEW_STYLE) {
            os_set_text_style(*s++);
        } else {
            os_display_char(c);
        }
    }
}

void os_erase_area(int top, int left, int bottom, int right, int win) {
    (void)win;
    if (tm_v6) {
        tm_v6_fill(left - 1, top - 1, right - left + 1, bottom - top + 1, colour(current_bg));
        return;
    }
    top    = clamp(top - 1, 0, TM_ROWS - 1);
    bottom = clamp(bottom - 1, 0, TM_ROWS - 1);
    left   = clamp(left - 1, 0, TM_COLS - 1);
    right  = clamp(right - 1, 0, TM_COLS - 1);
    for (int r = top; r <= bottom; r++) {
        for (int c = left; c <= right; c++) {
            tm_screen_put(r, c, ' ', current_style, current_fg, current_bg);
        }
    }
}

void os_scroll_area(int top, int left, int bottom, int right, int units) {
    if (tm_v6) {
        tm_v6_scroll(left - 1, top - 1, right - left + 1, bottom - top + 1, units, colour(current_bg));
        return;
    }
    top    = clamp(top - 1, 0, TM_ROWS - 1);
    bottom = clamp(bottom - 1, 0, TM_ROWS - 1);
    left   = clamp(left - 1, 0, TM_COLS - 1);
    right  = clamp(right - 1, 0, TM_COLS - 1);
    const size_t width = (size_t)(right - left + 1) * sizeof(cell_t);
    if (units > 0) {
        for (int r = top; r <= bottom - units; r++) {
            memcpy(&cells[r][left], &cells[r + units][left], width);
            dirty[r] = true;
        }
        os_erase_area(bottom - units + 2, left + 1, bottom + 1, right + 1, -1);
    } else if (units < 0) {
        for (int r = bottom; r >= top - units; r--) {
            memcpy(&cells[r][left], &cells[r + units][left], width);
            dirty[r] = true;
        }
        os_erase_area(top + 1, left + 1, top - units, right + 1, -1);
    }
}

void os_set_cursor(int row, int col) {
    tm_screen_set_cursor(row - 1, col - 1);
}

int os_font_data(int font, int* height, int* width) {
    if (font == TEXT_FONT || font == FIXED_WIDTH_FONT || font == GRAPHICS_FONT) {
        *height = tm_screen_unit_h();
        *width  = tm_screen_unit_w();
        return 1;
    }
    // No picture font (font 2): no story uses it.
    return 0;
}

void os_set_font(int font) {
    current_font = font;
}

void os_set_text_style(int style) {
    current_style = style;
}

int os_get_text_style(void) {
    return current_style;
}

static bool valid_colour(int c) {
    return (c >= 2 && c <= 12) || (c == 16 && tm_v6);
}

void os_set_colour(int fg, int bg) {
    current_fg = valid_colour(fg) ? fg : z_header.default_foreground;
    current_bg = valid_colour(bg) ? bg : z_header.default_background;
}

int os_peek_colour(void) {
    if (tm_v6) {
        // The pixel under the cursor, as colour 16 (Frotz's extension:
        // colours above 15 are the front end's own).
        const uint16_t p = tm_v6_peek();
        peeked = 0xFF000000 | (uint32_t)(p >> 11 << 3) << 16 | (uint32_t)((p >> 5 & 63) << 2) << 8 | (uint32_t)(p & 31) << 3;
        return 16;
    }
    return cells[cursor_row][cursor_col].bg;
}

zword os_to_true_colour(int index) {
    return index >= 2 && index <= 12 ? true_colours[index] : 0;
}

int os_from_true_colour(zword colour) {
    // The nearest of the eleven colours.
    int best = BLACK_COLOUR, best_distance = 1 << 30;
    for (int i = 2; i <= 12; i++) {
        int distance = 0;
        for (int shift = 0; shift <= 10; shift += 5) {
            int d = (int)((colour >> shift) & 31) - (int)((true_colours[i] >> shift) & 31);
            distance += d * d;
        }
        if (distance < best_distance) {
            best          = i;
            best_distance = distance;
        }
    }
    return best;
}

int os_char_width(zchar c) {
    (void)c;
    return tm_screen_unit_w();
}

int tm_screen_unit_w(void) {
    return tm_v6 ? TM_CELL_W : 1;
}

int tm_screen_unit_h(void) {
    return tm_v6 ? TM_CELL_H : 1;
}

int tm_screen_width(void) {
    return tm_v6 ? TM_V6_WIDTH : TM_COLS;
}

int os_string_width(const zchar* s) {
    int   width = 0;
    zchar c;
    while ((c = *s++) != 0) {
        if (c == ZC_NEW_STYLE || c == ZC_NEW_FONT) {
            s++;
        } else {
            width += os_char_width(c);
        }
    }
    return width;
}

int os_check_unicode(int font, zchar c) {
    (void)font;
    // Bit 0: can show it; bit 1: can read it from the keyboard.
    return terminal_font_has_glyph(c) ? 3 : 0;
}

bool os_repaint_window(int win, int ypos_old, int ypos_new, int xpos, int ysize, int xsize) {
    (void)win, (void)ypos_old, (void)ypos_new, (void)xpos, (void)ysize, (void)xsize;
    return FALSE;
}

void os_reset_screen(void) {
    os_set_text_style(0);
}

// Pictures: Infocom's .MG1 files of the version 6 stories (tm_pictures.c).
int os_picture_data(int picture, int* height, int* width) {
    *height = 0;
    *width  = 0;
    return tm_v6 && tm_pictures_data(picture, height, width);
}

void os_draw_picture(int picture, int y, int x) {
    if (tm_v6) {
        tm_pictures_draw(picture, y, x);
    }
}

