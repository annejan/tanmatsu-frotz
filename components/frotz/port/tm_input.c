// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The keyboard: the badge's input events as Z-machine key codes, Frotz's
// input functions (os_read_key, os_read_line, os_more_prompt) and the
// file name prompt for saved games (os_read_file_name).

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "bsp/input.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"

static QueueHandle_t queue;

void tm_input_init(void) {
    bsp_input_get_queue(&queue);
}

static uint16_t utf8_char(const char* text) {
    const unsigned char* p  = (const unsigned char*)text;
    uint32_t             cp = *p++;
    if (cp >= 0xC0) {
        int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
        cp &= 0x3F >> more;
        while (more-- > 0 && (*p & 0xC0) == 0x80) {
            cp = (cp << 6) | (*p++ & 0x3F);
        }
    }
    return cp > 0xFFFF ? 0 : (uint16_t)cp;
}

// One input event as a key, or 0 for an event that is not a key.
static bool asking;
static void power_button(void);

static uint16_t translate(const bsp_input_event_t* event) {
    switch (event->type) {
        case INPUT_EVENT_TYPE_KEYBOARD: {
            // Printable characters only. Space comes from the space bars,
            // Enter, Backspace and Esc from the navigation keys.
            if (event->args_keyboard.modifiers & (BSP_INPUT_MODIFIER_CTRL | BSP_INPUT_MODIFIER_ALT_L)) {
                return 0;
            }
            uint16_t c = utf8_char(event->args_keyboard.utf8);
            if ((c > ' ' && c < 0x7F) || c >= 0xA0) {
                return c;
            }
            return 0;
        }
        case INPUT_EVENT_TYPE_NAVIGATION: {
            if (!event->args_navigation.state) {
                return 0;
            }
            const bool fn = (event->args_navigation.modifiers & BSP_INPUT_MODIFIER_FUNCTION) != 0;
            switch (event->args_navigation.key) {
                case BSP_INPUT_NAVIGATION_KEY_RETURN:
                    return ZC_RETURN;
                case BSP_INPUT_NAVIGATION_KEY_BACKSPACE:
                    return ZC_BACKSPACE;
                case BSP_INPUT_NAVIGATION_KEY_ESC:
                    return ZC_ESCAPE;
                case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
                case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
                case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
                    return ' ';
                case BSP_INPUT_NAVIGATION_KEY_UP:
                    return fn ? TM_KEY_PAGE_UP : ZC_ARROW_UP;
                case BSP_INPUT_NAVIGATION_KEY_DOWN:
                    return fn ? TM_KEY_PAGE_DOWN : ZC_ARROW_DOWN;
                case BSP_INPUT_NAVIGATION_KEY_LEFT:
                    return ZC_ARROW_LEFT;
                case BSP_INPUT_NAVIGATION_KEY_RIGHT:
                    return ZC_ARROW_RIGHT;
                case BSP_INPUT_NAVIGATION_KEY_PGUP:
                    return TM_KEY_PAGE_UP;
                case BSP_INPUT_NAVIGATION_KEY_PGDN:
                    return TM_KEY_PAGE_DOWN;
                default:
                    if (event->args_navigation.key >= BSP_INPUT_NAVIGATION_KEY_F1 &&
                        event->args_navigation.key <= BSP_INPUT_NAVIGATION_KEY_F12) {
                        return ZC_FKEY_F1 + (event->args_navigation.key - BSP_INPUT_NAVIGATION_KEY_F1);
                    }
                    return 0;
            }
        }
        case INPUT_EVENT_TYPE_ACTION:
            if (event->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event->args_action.state) {
                if (asking) {
                    return TM_KEY_POWER;
                }
                power_button();
            }
            return 0;
        default:
            return 0;
    }
}

// The power button: back to the list of stories after a question while a
// story runs, else to the launcher. While the question is up, the power
// button is TM_KEY_POWER: pressed twice, it leaves.

static void power_button(void) {
    if (asking) {
        return;
    }
    if (!tm_in_story) {
        tm_leave();
    }
    asking = true;
    tm_screen_overlay(" Back to the list of stories? Unsaved progress is lost. Y or power: yes. N: no.");
    uint16_t key;
    do {
        key = tm_input_key(-1);
    } while (key != 'y' && key != 'Y' && key != TM_KEY_POWER && key != 'n' && key != 'N' && key != ZC_ESCAPE);
    asking = false;
    if (key == 'y' || key == 'Y' || key == TM_KEY_POWER) {
        tm_back_to_list();
    }
    tm_screen_redraw();
}

uint16_t tm_input_key(int timeout_ms) {
    const TickType_t start = xTaskGetTickCount();
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (timeout_ms >= 0) {
            TickType_t elapsed = xTaskGetTickCount() - start;
            TickType_t total   = pdMS_TO_TICKS(timeout_ms);
            if (elapsed >= total) {
                return ZC_TIME_OUT;
            }
            wait = total - elapsed;
        }
        // Not longer than a quarter second at a time, to turn the picture when the device was turned
        TickType_t        slice = wait < pdMS_TO_TICKS(250) ? wait : pdMS_TO_TICKS(250);
        bsp_input_event_t event;
        if (queue == NULL || xQueueReceive(queue, &event, slice) != pdTRUE) {
            tm_screen_follow_rotation();
            if (timeout_ms >= 0 && slice == wait) {
                return ZC_TIME_OUT;
            }
            continue;
        }
        uint16_t key = translate(&event);
        if (key != 0) {
            return key;
        }
    }
}

// The time-out of the Z-machine is in tenths of a second; 0 is none.
static int timeout_ms_of(int tenths) {
    return tenths > 0 ? tenths * 100 : -1;
}

zchar os_read_key(int timeout, int show_cursor) {
    tm_screen_flush(show_cursor);
    for (;;) {
        uint16_t key = tm_input_key(timeout_ms_of(timeout));
        if (key == TM_KEY_PAGE_UP || key == TM_KEY_PAGE_DOWN) {
            continue;
        }
        return key;
    }
}

// The commands typed before, for the arrow keys.
#define HISTORY_LINES 20
static zchar history[HISTORY_LINES][INPUT_BUFFER_SIZE];
static int   history_count;

static int zlen(const zchar* s) {
    int n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

static void history_add(const zchar* line) {
    if (line[0] == 0) {
        return;
    }
    if (history_count > 0 && memcmp(history[(history_count - 1) % HISTORY_LINES], line,
                                     (zlen(line) + 1) * sizeof(zchar)) == 0) {
        return;
    }
    zchar* slot = history[history_count % HISTORY_LINES];
    int    n    = zlen(line);
    if (n >= INPUT_BUFFER_SIZE) {
        n = INPUT_BUFFER_SIZE - 1;
    }
    memcpy(slot, line, n * sizeof(zchar));
    slot[n] = 0;
    history_count++;
}

// Erases the last count characters before the cursor and moves the
// cursor back over them.
static void erase_back(int count) {
    const int uw = tm_screen_unit_w();
    int       row, col;
    tm_screen_get_cursor(&row, &col);
    for (int i = 0; i < count && col >= uw; i++) {
        col -= uw;
        tm_screen_set_cursor(row, col);
        os_display_char(' ');
    }
    tm_screen_set_cursor(row, col);
}

// Replaces the text on screen and in the buffer with another line.
static void replace_line(zchar* buf, int* len, const zchar* line, int limit) {
    erase_back(*len);
    *len = 0;
    for (int i = 0; line[i] != 0 && *len < limit; i++) {
        buf[(*len)++] = line[i];
        os_display_char(line[i]);
    }
    buf[*len] = 0;
}

// The line editor of os_read_line and of the file name prompt: typing,
// Backspace, the history on the arrow keys. Returns the key that ended
// the line, or ZC_TIME_OUT.
static zchar edit_line(zchar* buf, int limit, int timeout, bool with_history, bool escape_ends) {
    int len = zlen(buf);
    if (len > limit) {
        len      = limit;
        buf[len] = 0;
    }
    int              browse   = history_count;
    const TickType_t start    = xTaskGetTickCount();
    const int        total_ms = timeout_ms_of(timeout);
    for (;;) {
        tm_screen_flush(true);
        int wait = -1;
        if (total_ms >= 0) {
            int elapsed = (int)pdTICKS_TO_MS(xTaskGetTickCount() - start);
            if (elapsed >= total_ms) {
                return ZC_TIME_OUT;
            }
            wait = total_ms - elapsed;
        }
        uint16_t key = tm_input_key(wait);
        if (key == ZC_TIME_OUT) {
            return ZC_TIME_OUT;
        }
        if (key == ZC_RETURN) {
            return ZC_RETURN;
        }
        if (key == ZC_BACKSPACE) {
            if (len > 0) {
                buf[--len] = 0;
                erase_back(1);
            }
            continue;
        }
        if (key == ZC_ESCAPE && escape_ends) {
            return ZC_ESCAPE;
        }
        if (with_history && (key == ZC_ARROW_UP || key == ZC_ARROW_DOWN) && !is_terminator(key)) {
            int oldest = history_count > HISTORY_LINES ? history_count - HISTORY_LINES : 0;
            if (key == ZC_ARROW_UP && browse > oldest) {
                browse--;
                replace_line(buf, &len, history[browse % HISTORY_LINES], limit);
            } else if (key == ZC_ARROW_DOWN && browse < history_count) {
                browse++;
                static const zchar empty[1] = {0};
                replace_line(buf, &len, browse == history_count ? empty : history[browse % HISTORY_LINES], limit);
            }
            continue;
        }
        if (with_history && (key == ZC_ESCAPE || (key >= ZC_ARROW_MIN && key <= ZC_FKEY_MAX))) {
            if (is_terminator(key)) {
                return key;
            }
            if (key == ZC_ESCAPE) {
                static const zchar empty[1] = {0};
                replace_line(buf, &len, empty, limit);
            }
            continue;
        }
        if (key >= ' ' && !(key >= 0x80 && key < ZC_LATIN1_MIN) && key < TM_KEY_PAGE_UP && len < limit) {
            buf[len++] = key;
            buf[len]   = 0;
            os_display_char(key);
        }
    }
}

zchar os_read_line(int max, zchar* buf, int timeout, int width, int continued) {
    (void)continued;
    // The text already in buf is on the screen; the cursor is after it.
    // In characters; the screen counts in units (tm_screen_unit_w).
    const int uw = tm_screen_unit_w();
    int       row, col;
    tm_screen_get_cursor(&row, &col);
    int limit = max;
    if (width / uw - 1 < limit) {
        limit = width / uw - 1;
    }
    int start = col / uw - zlen(buf);
    if (start < 0) {
        start = 0;
    }
    const int cols = tm_screen_width() / uw;
    if (cols - 1 - start < limit) {
        limit = cols - 1 - start;
    }
    if (limit < 0) {
        limit = 0;
    }
    zchar key = edit_line(buf, limit, timeout, true, false);
    if (key == ZC_RETURN) {
        history_add(buf);
    }
    return key;
}

void os_more_prompt(void) {
    int row, col;
    tm_screen_get_cursor(&row, &col);
    const int style = os_get_text_style();
    os_set_text_style(REVERSE_STYLE);
    static const zchar more[] = {'[', 'M', 'O', 'R', 'E', ']', 0};
    os_display_string(more);
    os_set_text_style(style);
    tm_screen_flush(false);
    uint16_t key;
    do {
        key = tm_input_key(-1);
    } while (key == TM_KEY_PAGE_UP || key == TM_KEY_PAGE_DOWN);
    os_erase_area(row + 1, col + 1, row + tm_screen_unit_h(), col + 6 * tm_screen_unit_w(), -1);
    tm_screen_set_cursor(row, col);
}

// A prompt on the cursor's row, erased again afterwards: Frotz prints its
// answer ("Ok.", "Failed.") at the same place.
static int prompt_row, prompt_col;

static void prompt_show(const char* text) {
    tm_screen_get_cursor(&prompt_row, &prompt_col);
    for (const char* p = text; *p != '\0'; p++) {
        os_display_char((zchar)(unsigned char)*p);
    }
}

static void prompt_erase(void) {
    os_erase_area(prompt_row + 1, prompt_col + 1, prompt_row + tm_screen_unit_h(), tm_screen_width(), -1);
    tm_screen_set_cursor(prompt_row, prompt_col);
}

static bool ask_yes(const char* question) {
    prompt_show(question);
    tm_screen_flush(true);
    uint16_t key = tm_input_key(-1);
    prompt_erase();
    return key == 'y' || key == 'Y';
}

char* os_read_file_name(const char* default_name, int flag) {
    const char* base = strrchr(default_name, '/');
    base             = base != NULL ? base + 1 : default_name;
    const char* ext  = strrchr(base, '.');

    char path[256];
    if (flag == FILE_NO_PROMPT) {
        // Only the auxiliary files a game may write without asking.
        if (ext == NULL || strcmp(ext, EXT_AUX) != 0) {
            return NULL;
        }
        snprintf(path, sizeof(path), "%s/%s", tm_story_folder, base);
        return strdup(path);
    }

    static const char* const prompts[] = {
        [FILE_RESTORE] = "Restore from: ",     [FILE_SAVE] = "Save to: ",
        [FILE_SCRIPT] = "Transcript to: ",     [FILE_PLAYBACK] = "Play commands from: ",
        [FILE_RECORD] = "Record commands to: ", [FILE_LOAD_AUX] = "Load data from: ",
        [FILE_SAVE_AUX] = "Save data to: ",
    };
    prompt_show(flag >= 0 && flag < FILE_NO_PROMPT ? prompts[flag] : "File: ");

    // The default name is typed in already: Enter takes it.
    zchar name[64];
    int   n = 0;
    for (const char* p = base; *p != '\0' && n < 40; p++) {
        name[n] = (zchar)(unsigned char)*p;
        os_display_char(name[n++]);
    }
    name[n] = 0;
    int row, col;
    tm_screen_get_cursor(&row, &col);
    const int uw    = tm_screen_unit_w();
    int       limit = tm_screen_width() / uw - 1 - (col / uw - n);
    if (limit > 40) {
        limit = 40;
    }
    zchar key = edit_line(name, limit, 0, false, true);
    prompt_erase();
    if (key != ZC_RETURN) {
        return NULL;
    }

    // Only plain characters in a file name, and no folders.
    char file[64];
    int  len = 0;
    for (int i = 0; name[i] != 0 && len < (int)sizeof(file) - 8; i++) {
        zchar c = name[i];
        if (c < 0x80 && c > ' ' && c != '/' && c != '\\' && c != ':') {
            file[len++] = (char)c;
        }
    }
    file[len] = '\0';
    if (len == 0) {
        snprintf(file, sizeof(file), "%s", base);
    } else if (strchr(file, '.') == NULL && ext != NULL) {
        snprintf(file + len, sizeof(file) - len, "%s", ext);
    }
    snprintf(path, sizeof(path), "%s/%s", tm_story_folder, file);

    struct stat st;
    if ((flag == FILE_SAVE || flag == FILE_SAVE_AUX || flag == FILE_SCRIPT || flag == FILE_RECORD) &&
        stat(path, &st) == 0) {
        char question[96];
        snprintf(question, sizeof(question), "Overwrite %s? (y/n) ", file);
        if (!ask_yes(question)) {
            return NULL;
        }
    }
    return strdup(path);
}
