// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Tanmatsu front end for Frotz: a grid of text cells on the panel
// (tm_screen.c), the keyboard (tm_input.c), the story list (picker.c) and
// the start of a story (tm_os.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The grid: 80 x 24 cells of 10 x 20 pixels fill the 800 x 480 panel.
// Each cell shows an 8 x 16 Unifont glyph with space around it.
#define TM_COLS   80
#define TM_ROWS   24
#define TM_CELL_W 10
#define TM_CELL_H 20

// The story files and the saved games are in this folder on the SD card,
// or in a folder inside it.
#define TM_SD_MOUNT  "/sd"
#define TM_STORY_DIR "/sd/frotz"

// Key codes of tm_input_key() above the Z-machine's own (frotz.h ZC_*).
#define TM_KEY_PAGE_UP   0xF001
#define TM_KEY_PAGE_DOWN 0xF002
#define TM_KEY_POWER     0xF003

bool     tm_screen_init(void);
void     tm_screen_clear(void);
void     tm_screen_flush(bool show_cursor);
// Shows the picture again, turned, when the device was turned (on a badge-bsp with automatic rotation).
void     tm_screen_follow_rotation(void);
void     tm_screen_put(int row, int col, uint16_t c, int style, int fg, int bg);
void     tm_screen_text(int row, int col, const char* utf8, int style, int fg, int bg);
void     tm_screen_set_cursor(int row, int col);
void     tm_screen_get_cursor(int* row, int* col);
uint16_t tm_screen_get(int row, int col);
// The size of a character and the width of the screen in the story's
// units: cells (1 x 1, 80 wide), or pixels for version 6 (tm_v6.c).
int      tm_screen_unit_w(void);
int      tm_screen_unit_h(void);
int      tm_screen_width(void);
// One cell, for tests: the character, style bits (0x40: font 3) and colours.
void     tm_screen_get_cell(int row, int col, uint16_t* c, int* style, int* fg, int* bg);

void     tm_input_init(void);
// Waits for a key: a Unicode character or a ZC_* code. timeout_ms < 0
// waits for ever; on a time-out it returns 0 (ZC_TIME_OUT).
uint16_t tm_input_key(int timeout_ms);

// Shows the stories in TM_STORY_DIR and returns the path of the one the
// player chose, or NULL when the player left for the launcher.
const char* tm_pick_story(void);

// Runs a story until it ends. Does not return: the app restarts into the
// story list.
void tm_run_story(const char* path) __attribute__((noreturn));

// The folder of the running story: saved games go there.
extern char tm_story_folder[128];

// True once a story runs (tm_run_story): the power button then asks to go
// back to the list of stories.
extern bool tm_in_story;
void        tm_back_to_list(void) __attribute__((noreturn));
// A question on the bottom row, over the screen; tm_screen_redraw draws
// the screen again.
void tm_screen_overlay(const char* text);
void tm_screen_redraw(void);

// The computer the story is told it runs on: INTERP_MSDOS (the IBM PC,
// the default) or INTERP_AMIGA (frotz.h).
extern int tm_interpreter_number;

// Back to the launcher (the power button).
void tm_leave(void) __attribute__((noreturn));

// Shows a message until a key is pressed, then restarts the app.
void tm_fatal(const char* message) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
