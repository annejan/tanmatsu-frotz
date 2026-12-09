// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The list of stories: every Z-machine story file in /sd/frotz and in the
// folders inside it, found by its header and not by its name (Infocom's
// files end in .DAT, .ZIP or nothing at all), and Blorb files that hold
// a story. The last story played is
// remembered in NVS and selected first.

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"
#include "nvs.h"
#include "tm_blorb.h"

static const char TAG[] = "picker";

#define MAX_STORIES 64

typedef struct {
    char path[160];
    char title[64];
    int  version;
    int  release;
    char serial[7];
    int  interpreter;  // INTERP_MSDOS or INTERP_AMIGA
} story_t;

static story_t* stories;
static int      story_count;

// Infocom's titles, by release and serial number. Other stories show
// their file name.
static const struct {
    int         release;
    const char* serial;
    const char* title;
} known[] = {
    // The GOG releases (checked against their files).
    {88, "840726", "Zork I: The Great Underground Empire"},
    {48, "840904", "Zork II: The Wizard of Frobozz"},
    {17, "840727", "Zork III: The Dungeon Master"},
    {57, "871221", "Beyond Zork: The Coconut of Quendor"},
    {393, "890714", "Zork Zero: The Revenge of Megaboz (no pictures yet)"},
};

// A story file: version 1 to 8 in the first byte, a serial number of six
// digits at 0x12, and the start of high memory inside the file.
static bool read_header(const char* path, story_t* story) {
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    // A Blorb file holds the story in a chunk of its own.
    long start = tm_blorb_zcode_offset(fp);
    if (start < 0) {
        start = 0;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp) - start;
    fseek(fp, start, SEEK_SET);
    unsigned char header[64];
    size_t        got = fread(header, 1, sizeof(header), fp);
    fclose(fp);
    if (got != sizeof(header) || header[0] < 1 || header[0] > 8) {
        return false;
    }
    for (int i = 0x12; i < 0x18; i++) {
        if (header[i] < '0' || header[i] > '9') {
            return false;
        }
    }
    long high = (header[4] << 8) | header[5];
    if (high < 64 || high > size) {
        return false;
    }
    story->version = header[0];
    story->release = (header[2] << 8) | header[3];
    memcpy(story->serial, &header[0x12], 6);
    story->serial[6] = '\0';
    return true;
}

static void add_story(const char* path, const char* name) {
    if (story_count >= MAX_STORIES) {
        return;
    }
    story_t* story = &stories[story_count];
    if (!read_header(path, story)) {
        return;
    }
    snprintf(story->path, sizeof(story->path), "%s", path);
    snprintf(story->title, sizeof(story->title), "%s", name);
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (known[i].release == story->release && strcmp(known[i].serial, story->serial) == 0) {
            snprintf(story->title, sizeof(story->title), "%s", known[i].title);
            break;
        }
    }
    ESP_LOGI(TAG, "%s: version %d, release %d, serial %s", path, story->version, story->release, story->serial);
    story_count++;
}

static bool skip_name(const char* name) {
    if (name[0] == '.') {
        return true;
    }
    // Saved games, transcripts and the like are not stories.
    const char* ext = strrchr(name, '.');
    if (ext == NULL) {
        return false;
    }
    static const char* const others[] = {".qzl", ".sav", ".scr", ".rec", ".aux", ".txt", ".pdf",
                                         ".mg1", ".cg1", ".eg1", ".exe", ".ico", ".log"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        if (strcasecmp(ext, others[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void scan(const char* folder, int depth) {
    DIR* dir = opendir(folder);
    if (dir == NULL) {
        return;
    }
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL && story_count < MAX_STORIES) {
        if (skip_name(entry->d_name)) {
            continue;
        }
        char path[160];
        snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name);
        if (entry->d_type == DT_DIR) {
            if (depth > 0) {
                scan(path, depth - 1);
            }
        } else {
            add_story(path, entry->d_name);
        }
    }
    closedir(dir);
}

static int by_title(const void* a, const void* b) {
    const story_t* x = a;
    const story_t* y = b;
    int            c = strcasecmp(x->title, y->title);
    return c != 0 ? c : strcmp(x->path, y->path);
}

static void remember(const char* path) {
    nvs_handle_t nvs;
    if (nvs_open("frotz", NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_set_str(nvs, "last", path);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

static int last_index(void) {
    char         last[160] = "";
    size_t       len       = sizeof(last);
    nvs_handle_t nvs;
    if (nvs_open("frotz", NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_str(nvs, "last", last, &len);
        nvs_close(nvs);
    }
    for (int i = 0; i < story_count; i++) {
        if (strcmp(stories[i].path, last) == 0) {
            return i;
        }
    }
    return 0;
}

// The computer a story is told it runs on, per story (release and serial):
// the IBM PC unless the player chose the Amiga.
static void machine_key(const story_t* story, char* key, size_t size) {
    snprintf(key, size, "m%d.%s", story->release, story->serial);
}

static int load_machine(const story_t* story) {
    char         key[16];
    uint8_t      value = 0;
    nvs_handle_t nvs;
    machine_key(story, key, sizeof(key));
    if (nvs_open("frotz", NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u8(nvs, key, &value);
        nvs_close(nvs);
    }
    return value == INTERP_AMIGA ? INTERP_AMIGA : INTERP_MSDOS;
}

static void save_machine(const story_t* story) {
    char         key[16];
    nvs_handle_t nvs;
    machine_key(story, key, sizeof(key));
    if (nvs_open("frotz", NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_set_u8(nvs, key, (uint8_t)story->interpreter);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

#define LIST_TOP  3
#define LIST_ROWS (TM_ROWS - LIST_TOP - 4)

static void draw(int selected, int first) {
    tm_screen_clear();
    char title[TM_COLS + 1];
    snprintf(title, sizeof(title), " Frotz %s - Z-machine stories in /frotz on the SD card", VERSION);
    for (int c = 0; c < TM_COLS; c++) {
        tm_screen_put(0, c, ' ', REVERSE_STYLE, WHITE_COLOUR, BLACK_COLOUR);
    }
    tm_screen_text(0, 0, title, REVERSE_STYLE, WHITE_COLOUR, BLACK_COLOUR);
    for (int i = 0; i < LIST_ROWS && first + i < story_count; i++) {
        const story_t* story = &stories[first + i];
        const bool     sel   = first + i == selected;
        char           line[TM_COLS + 1];
        const char*    name  = strrchr(story->path, '/') + 1;
        snprintf(line, sizeof(line), " %-44.44s %-12.12s %-6s v%d r%d ", story->title,
                 strcmp(story->title, name) == 0 ? "" : name,
                 story->interpreter == INTERP_AMIGA ? "Amiga" : "IBM PC", story->version, story->release);
        int style = sel ? REVERSE_STYLE : 0;
        if (sel) {
            for (int c = 1; c < TM_COLS - 1; c++) {
                tm_screen_put(LIST_TOP + i, c, ' ', style, WHITE_COLOUR, BLACK_COLOUR);
            }
        }
        tm_screen_text(LIST_TOP + i, 1, line, style, WHITE_COLOUR, BLACK_COLOUR);
    }
    tm_screen_text(TM_ROWS - 3, 2, "Up and Down choose, Enter starts, Esc goes back to the launcher.", 0,
                   MEDIUMGREY_COLOUR, BLACK_COLOUR);
    tm_screen_text(TM_ROWS - 2, 2, "Left and Right: the computer the story thinks it runs on (IBM PC or Amiga).", 0,
                   MEDIUMGREY_COLOUR, BLACK_COLOUR);
    tm_screen_flush(false);
}

const char* tm_pick_story(void) {
    if (stories == NULL) {
        stories = calloc(MAX_STORIES, sizeof(story_t));
    }
    story_count = 0;
    scan(TM_STORY_DIR, 1);
    if (story_count == 0) {
        mkdir(TM_STORY_DIR, 0777);
        tm_screen_clear();
        tm_screen_text(1, 2, "Frotz", REVERSE_STYLE, WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(3, 2, "No story files found.", 0, WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(5, 2, "Copy the story files of your games to the folder frotz on the SD card,", 0,
                       WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(6, 2, "for example ZORK1.DAT from Zork I. A folder inside it works too.", 0,
                       WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(8, 2, "Frotz plays Z-machine stories: Infocom's games (.DAT, .z3, .z5)", 0,
                       WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(9, 2, "and new ones made with Inform (.z5, .z8).", 0, WHITE_COLOUR, BLACK_COLOUR);
        tm_screen_text(TM_ROWS - 2, 2, "Press a key to go back to the launcher.", 0, MEDIUMGREY_COLOUR,
                       BLACK_COLOUR);
        tm_screen_flush(false);
        tm_input_key(-1);
        return NULL;
    }
    qsort(stories, story_count, sizeof(story_t), by_title);
    for (int i = 0; i < story_count; i++) {
        stories[i].interpreter = load_machine(&stories[i]);
    }

    int selected = last_index();
    int first    = selected >= LIST_ROWS ? selected - LIST_ROWS + 1 : 0;
    for (;;) {
        draw(selected, first);
        uint16_t key = tm_input_key(-1);
        if (key == ZC_ARROW_UP && selected > 0) {
            selected--;
        } else if (key == ZC_ARROW_DOWN && selected < story_count - 1) {
            selected++;
        } else if (key == TM_KEY_PAGE_UP) {
            selected = selected > LIST_ROWS ? selected - LIST_ROWS : 0;
        } else if (key == TM_KEY_PAGE_DOWN) {
            selected = selected + LIST_ROWS < story_count ? selected + LIST_ROWS : story_count - 1;
        } else if (key == ZC_ARROW_LEFT || key == ZC_ARROW_RIGHT) {
            story_t* story     = &stories[selected];
            story->interpreter = story->interpreter == INTERP_AMIGA ? INTERP_MSDOS : INTERP_AMIGA;
            save_machine(story);
        } else if (key == ZC_RETURN || key == ' ') {
            remember(stories[selected].path);
            tm_interpreter_number = stories[selected].interpreter;
            return stories[selected].path;
        } else if (key == ZC_ESCAPE) {
            return NULL;
        }
        if (selected < first) {
            first = selected;
        } else if (selected >= first + LIST_ROWS) {
            first = selected - LIST_ROWS + 1;
        }
    }
}
