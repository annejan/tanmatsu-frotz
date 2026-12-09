// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Blorb files: a story with its pictures and sounds in one file (.zblorb),
// or a plain story file with a Blorb file of the same name next to it
// (.blb or .blorb). After Frotz's dumb front end (src/dumb/dblorb.c).

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "frotz.h"
#include "frotz_tanmatsu.h"
#include "tm_blorb.h"

static const char TAG[] = "blorb";

FILE*       tm_blorb_fp;
bb_map_t*   tm_blorb_map;
bb_result_t tm_blorb_exec;

bool tm_is_blorb(FILE* fp) {
    char id[12];
    if (fseek(fp, 0, SEEK_SET) != 0 || fread(id, 1, sizeof(id), fp) != sizeof(id)) {
        return false;
    }
    return memcmp(id, "FORM", 4) == 0 && memcmp(id + 8, "IFRS", 4) == 0;
}

// The Blorb file that goes with a plain story file: the same name with
// .blb or .blorb.
static FILE* open_companion(const char* story, char** name) {
    static const char* const exts[] = {EXT_BLORB, EXT_BLORB3};
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        size_t len  = strlen(story) + strlen(exts[i]) + 1;
        char*  path = malloc(len);
        snprintf(path, len, "%s", story);
        char* dot   = strrchr(path, '.');
        char* slash = strrchr(path, '/');
        if (dot != NULL && (slash == NULL || dot > slash)) {
            *dot = '\0';
        }
        strncat(path, exts[i], len - strlen(path) - 1);
        FILE* fp = fopen(path, "rb");
        if (fp != NULL) {
            if (tm_is_blorb(fp)) {
                *name = path;
                return fp;
            }
            fclose(fp);
        }
        free(path);
    }
    return NULL;
}

void tm_blorb_init(void) {
    tm_blorb_fp  = NULL;
    tm_blorb_map = NULL;

    FILE* fp = fopen(f_setup.story_file, "rb");
    if (fp == NULL) {
        return;
    }
    if (tm_is_blorb(fp)) {
        f_setup.exec_in_blorb = 1;
        f_setup.blorb_file    = strdup(f_setup.story_file);
    } else {
        fclose(fp);
        char* name = NULL;
        fp         = open_companion(f_setup.story_file, &name);
        if (fp == NULL) {
            return;
        }
        f_setup.use_blorb  = 1;
        f_setup.blorb_file = name;
        ESP_LOGI(TAG, "Resources in %s", name);
    }
    if (bb_create_map(fp, &tm_blorb_map) != bb_err_None) {
        ESP_LOGW(TAG, "%s: not a valid Blorb file", f_setup.blorb_file);
        fclose(fp);
        tm_blorb_map          = NULL;
        f_setup.exec_in_blorb = 0;
        f_setup.use_blorb     = 0;
        free(f_setup.blorb_file);
        f_setup.blorb_file = NULL;
        return;
    }
    tm_blorb_fp = fp;
    if (f_setup.exec_in_blorb) {
        if (bb_load_chunk_by_type(tm_blorb_map, bb_method_FilePos, &tm_blorb_exec, bb_ID_ZCOD, 0) != bb_err_None) {
            ESP_LOGW(TAG, "%s has no Z-code", f_setup.story_file);
            f_setup.exec_in_blorb = 0;
        }
    }
}

FILE* os_load_story(void) {
    tm_blorb_init();
    FILE* fp = fopen(f_setup.story_file, "rb");
    if (fp == NULL) {
        return NULL;
    }
    // The story is read once into memory; a big buffer reads it in a few
    // large blocks from the card.
    setvbuf(fp, NULL, _IOFBF, 16384);
    if (f_setup.exec_in_blorb) {
        fseek(fp, tm_blorb_exec.data.startpos, SEEK_SET);
    }
    return fp;
}

// Seeks in the story: the plain file, or the Z-code chunk of a Blorb file.
int os_storyfile_seek(FILE* fp, long offset, int whence) {
    if (!f_setup.exec_in_blorb) {
        return fseek(fp, offset, whence);
    }
    switch (whence) {
        case SEEK_END:
            return fseek(fp, tm_blorb_exec.data.startpos + tm_blorb_exec.length + offset, SEEK_SET);
        case SEEK_CUR:
            return fseek(fp, offset, SEEK_CUR);
        default:
            return fseek(fp, tm_blorb_exec.data.startpos + offset, SEEK_SET);
    }
}

int os_storyfile_tell(FILE* fp) {
    long pos = ftell(fp);
    return (int)(f_setup.exec_in_blorb ? pos - (long)tm_blorb_exec.data.startpos : pos);
}

// For the list of stories: where the Z-code starts in a Blorb file, or -1.
long tm_blorb_zcode_offset(FILE* fp) {
    if (!tm_is_blorb(fp)) {
        return -1;
    }
    fseek(fp, 0, SEEK_SET);
    bb_map_t* map = NULL;
    if (bb_create_map(fp, &map) != bb_err_None) {
        return -1;
    }
    bb_result_t result;
    long        offset = -1;
    if (bb_load_chunk_by_type(map, bb_method_FilePos, &result, bb_ID_ZCOD, 0) == bb_err_None) {
        offset = (long)result.data.startpos;
    }
    bb_destroy_map(map);
    return offset;
}
