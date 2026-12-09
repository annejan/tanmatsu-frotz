// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Starts a story the way Frotz's main() does (src/common/main.c), with the
// settings that the dumb front end takes from its command line set here
// instead (src/dumb/dinit.c). The other interface functions: the story
// file, errors, the end of a game.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/device.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"
#include "tm_blorb.h"
#include "tm_sound.h"
#include "tm_v6.h"
#include "sdlog.h"

static const char TAG[] = "frotz";

char tm_story_folder[128];
bool tm_in_story;
int  tm_interpreter_number = INTERP_MSDOS;

// Not in frotz.h: main.c declares them itself.
void init_memory(void);
void init_undo(void);
void interpret(void);
void reset_screen(void);
void reset_memory(void);

void tm_leave(void) {
#ifndef FROTZ_RELEASE
    sdlog_stop();
#endif
    bsp_device_restart_to_launcher();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

// The app restarts into the story list: Frotz keeps state in globals that
// a second story in the same run would inherit.
static void restart_app(void) __attribute__((noreturn));
static void restart_app(void) {
#ifndef FROTZ_RELEASE
    sdlog_stop();
#endif
    esp_restart();
}

static void show_message(const char* message, const char* footer) {
    tm_v6 = false;  // messages go on the grid, over the whole panel
    tm_screen_clear();
    tm_screen_text(1, 2, "Frotz", REVERSE_STYLE, WHITE_COLOUR, BLACK_COLOUR);
    int         row = 3;
    const char* p   = message;
    while (*p != '\0' && row < TM_ROWS - 2) {
        char line[TM_COLS + 1];
        int  n = 0;
        while (*p != '\0' && *p != '\n' && n < TM_COLS - 4) {
            line[n++] = *p++;
        }
        line[n] = '\0';
        if (*p == '\n') {
            p++;
        }
        tm_screen_text(row++, 2, line, 0, WHITE_COLOUR, BLACK_COLOUR);
    }
    tm_screen_text(TM_ROWS - 2, 2, footer, 0, MEDIUMGREY_COLOUR, BLACK_COLOUR);
    tm_screen_flush(false);
}

static void wait_key(void) {
    // A key that is still down from before is not an answer.
    vTaskDelay(pdMS_TO_TICKS(300));
    while (tm_input_key(0) != ZC_TIME_OUT) {
    }
    tm_input_key(-1);
}

void tm_fatal(const char* message) {
    ESP_LOGE(TAG, "%s", message);
    show_message(message, "Press a key to go back to the list of stories.");
    wait_key();
    restart_app();
}

static char* with_extension(const char* stem, const char* ext) {
    size_t len  = strlen(stem) + strlen(ext) + 1;
    char*  name = malloc(len);
    snprintf(name, len, "%s%s", stem, ext);
    return name;
}

void tm_back_to_list(void) {
    ESP_LOGI(TAG, "Back to the list of stories");
    restart_app();
}

void tm_run_story(const char* path) {
    ESP_LOGI(TAG, "Story %s", path);
    tm_in_story = true;

    // The saved games go next to the story file.
    snprintf(tm_story_folder, sizeof(tm_story_folder), "%s", path);
    char* slash = strrchr(tm_story_folder, '/');
    if (slash != NULL) {
        *slash = '\0';
    }
    const char* base = strrchr(path, '/');
    base             = base != NULL ? base + 1 : path;
    char stem[128];
    snprintf(stem, sizeof(stem), "%s/%s", tm_story_folder, base);
    char* dot = strrchr(stem, '.');
    if (dot != NULL && strchr(dot, '/') == NULL) {
        *dot = '\0';
    }

    init_header();
    init_setup();
    os_init_setup();
    f_setup.story_file   = strdup(path);
    f_setup.story_name   = strdup(strrchr(stem, '/') + 1);
    f_setup.save_name    = with_extension(stem, EXT_SAVE);
    f_setup.script_name  = with_extension(stem, EXT_SCRIPT);
    f_setup.command_name = with_extension(stem, EXT_COMMAND);
    f_setup.aux_name     = with_extension(stem, EXT_AUX);

    init_buffer();
    init_err();
    init_memory();
    init_process();
    init_sound();
    os_init_screen();
    init_undo();
    z_restart();
    interpret();
    reset_screen();
    reset_memory();
    os_reset_screen();
    ESP_LOGI(TAG, "The story ended");

    // Leave the last text on the screen, with a line at the bottom (on
    // the grid; a version 6 picture stays under it).
    tm_v6 = false;
    tm_screen_text(TM_ROWS - 1, 0, "[The story has ended. Press a key.]", REVERSE_STYLE, WHITE_COLOUR,
                   BLACK_COLOUR);
    tm_screen_flush(false);
    wait_key();
    restart_app();
}

void os_init_setup(void) {
    // Frotz's defaults (init_setup) are good; no options to read.
}

void os_process_arguments(int argc, char* argv[]) {
    (void)argc, (void)argv;
}

void os_init_screen(void) {
    tm_screen_clear();

    if (z_header.version == V3) {
        z_header.config |= CONFIG_SPLITSCREEN;
    }
    if (z_header.version >= V4) {
        z_header.config |= CONFIG_BOLDFACE | CONFIG_EMPHASIS | CONFIG_FIXED | CONFIG_TIMEDINPUT;
    }
    if (z_header.version >= V5) {
        // No pictures, no mouse, no menus. Sound if the story asked for it
        // and has a Blorb file (init_sound runs before this).
        z_header.flags &= ~(GRAPHICS_FLAG | MOUSE_FLAG | MENU_FLAG);
        if (!f_setup.sound || tm_blorb_map == NULL) {
            z_header.flags &= ~SOUND_FLAG;
        }
        if (f_setup.undo_slots == 0) {
            z_header.flags &= ~UNDO_FLAG;
        }
    }
    // Version 6: a screen of pixels (tm_v6.c), with Infocom's pictures
    // if the .MG1 file is next to the story.
    bool pictures = false;
    if (z_header.version == V6 && tm_v6_start()) {
        pictures = tm_pictures_open(f_setup.story_file);
        if (pictures) {
            z_header.config |= CONFIG_PICTURES;
            z_header.flags &= ~MENU_FLAG;
        }
    }
    if (z_header.version == V6 && !pictures) {
        z_header.flags &= ~GRAPHICS_FLAG;
    }

    if (z_header.version >= V5 && (z_header.flags & COLOUR_FLAG)) {
        z_header.config |= CONFIG_COLOUR;
    }
    z_header.default_foreground = WHITE_COLOUR;
    z_header.default_background = BLACK_COLOUR;
    os_set_colour(WHITE_COLOUR, BLACK_COLOUR);

    z_header.screen_rows   = TM_ROWS;
    z_header.screen_cols   = TM_COLS;
    z_header.screen_width  = tm_v6 ? TM_V6_WIDTH : TM_COLS;
    z_header.screen_height = tm_v6 ? TM_V6_HEIGHT : TM_ROWS;
    z_header.font_width    = tm_screen_unit_w();
    z_header.font_height   = tm_screen_unit_h();

    // The interpreter number (standard 1.1, 11.1.3): the computer the story
    // thinks it runs on, chosen per story in the list (picker.c). Frotz's
    // other front ends say DECSystem-20, and Beyond Zork then asks whether
    // the terminal is a VT220. Frotz sets its own for the version 6 games.
    if (f_setup.interpreter_number == INTERP_DEFAULT) {
        z_header.interpreter_number = tm_interpreter_number;
    } else {
        z_header.interpreter_number = f_setup.interpreter_number;
    }
    z_header.interpreter_version = 'F';
}

void os_restart_game(int stage) {
    (void)stage;
}

int os_random_seed(void) {
    return (int)(esp_random() & 0x7FFF);
}

void os_quit(int status) {
    ESP_LOGI(TAG, "Quit (%d)", status);
    restart_app();
}

static void message_line(const char* prefix, const char* format, va_list args) {
    char text[160];
    int  n = snprintf(text, sizeof(text), "%s", prefix);
    vsnprintf(text + n, sizeof(text) - n, format, args);
    ESP_LOGW(TAG, "%s", text);
}

void os_warn(const char* format, ...) {
    va_list args;
    va_start(args, format);
    message_line("Warning: ", format, args);
    va_end(args);
}

void os_fatal(const char* format, ...) {
    char    text[200];
    va_list args;
    va_start(args, format);
    int n = snprintf(text, sizeof(text), "Fatal error: ");
    vsnprintf(text + n, sizeof(text) - n, format, args);
    va_end(args);
    if (f_setup.ignore_errors) {
        ESP_LOGW(TAG, "%s (continuing)", text);
        return;
    }
    tm_fatal(text);
}

// Called often while a story runs. A long computation must not starve
// the idle task (its watchdog).
void os_tick(void) {
    static uint32_t count;
    // A sample has played to its end: the story's routine for that.
    if (tm_sound_take_ended()) {
        end_of_sound();
    }
    if ((++count & 0xFFFF) == 0) {
        vTaskDelay(1);
    }
}
