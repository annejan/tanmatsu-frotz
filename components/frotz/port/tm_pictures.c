// SPDX-FileCopyrightText: 1998-2000 Daniel Schepler
// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Infocom's pictures for the version 6 stories: the .MG1 file (MCGA, 320 x
// 200 with 16 colours per picture) that comes with the story. The file
// format and the decoder (LZW, 9 to 12 bits a code) are from Frotz's X11
// front end (frotz/src/x11/x_oldpic.c, Frotz 2.55). A picture is scaled
// to the canvas: 320 x 200 becomes 800 x 480, 5/2 across and 12/5 down.

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "frotz.h"
#include "tm_v6.h"

static const char TAG[] = "pictures";

#define SCALE_X(v) ((v) * 5 / 2)
#define SCALE_Y(v) ((v) * 12 / 5)

typedef struct {
    int number, width, height, flags;
    long data, colours;
} picture_t;

static FILE*      file;
static picture_t* table;
static int        count, version;

static int read_word(void) {
    int low = fgetc(file);
    return low | fgetc(file) << 8;
}

static long read_24(void) {
    long v = (long)fgetc(file) << 16;
    v |= (long)fgetc(file) << 8;
    return v | fgetc(file);
}

// Opens the picture file of a story: the same name with .MG1.
bool tm_pictures_open(const char* story_file) {
    if (file != NULL) {
        return true;
    }
    size_t len  = strlen(story_file);
    char*  path = malloc(len + 5);
    if (path == NULL) {
        return false;
    }
    strcpy(path, story_file);
    char* dot   = strrchr(path, '.');
    char* slash = strrchr(path, '/');
    if (dot == NULL || (slash != NULL && dot < slash)) {
        dot = path + len;
    }
    strcpy(dot, ".MG1");
    file = fopen(path, "rb");
    if (file == NULL) {
        strcpy(dot, ".mg1");
        file = fopen(path, "rb");
    }
    if (file == NULL) {
        ESP_LOGI(TAG, "No picture file %s", path);
        free(path);
        return false;
    }
    setvbuf(file, NULL, _IOFBF, 4096);

    // The header (16 bytes), then a table of pictures.
    fgetc(file);  // file number
    fgetc(file);  // flags
    read_word();
    count            = read_word();
    read_word();  // link
    int entry_size   = fgetc(file);
    fgetc(file);  // padding
    read_word();  // checksum
    read_word();
    version = read_word();
    table   = calloc(count > 0 ? count : 1, sizeof(picture_t));
    if (table == NULL || entry_size < 11) {
        ESP_LOGW(TAG, "%s: not a picture file that shows here", path);
        fclose(file);
        file = NULL;
        free(path);
        return false;
    }
    for (int i = 0; i < count; i++) {
        picture_t* p = &table[i];
        p->number    = read_word();
        p->width     = read_word();
        p->height    = read_word();
        p->flags     = read_word();
        p->data      = read_24();
        p->colours   = entry_size >= 14 ? read_24() : 0;
        fseek(file, entry_size - (entry_size >= 14 ? 14 : 11), SEEK_CUR);
    }
    ESP_LOGI(TAG, "%s: %d pictures (version %d)", path, count, version);
    // The core draws pictures only with a resource file, as X11 Frotz
    // does with this one (screen.c, z_draw_picture).
    if (f_setup.blorb_file == NULL) {
        f_setup.blorb_file = path;
    } else {
        free(path);
    }
    return true;
}

static picture_t* find(int number) {
    for (int i = 0; i < count; i++) {
        if (table[i].number == number) {
            return &table[i];
        }
    }
    return NULL;
}

bool tm_pictures_data(int picture, int* height, int* width) {
    if (file == NULL) {
        return false;
    }
    if (picture == 0) {
        // Picture 0: the number of pictures and the release of the file.
        *height = count;
        *width  = version;
        return true;
    }
    const picture_t* p = find(picture);
    if (p == NULL) {
        ESP_LOGW(TAG, "No picture %d", picture);
        return false;
    }
    *height = SCALE_Y(p->height);
    *width  = SCALE_X(p->width);
    return true;
}

// The colours: the 16 of the EGA, then up to 14 of each picture from 2 on.
// A picture without colours of its own keeps those of the last one.
static uint16_t colourmap[16];
static long     colourmap_pos = -1;

static uint16_t rgb565(int r, int g, int b) {
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

static void load_colourmap(long pos) {
    if (pos == colourmap_pos || (pos == 0 && colourmap_pos != -1)) {
        return;
    }
    colourmap_pos = pos;
    for (int i = 0; i < 16; i++) {
        int b = i & 1 ? 0xAA : 0, g = i & 2 ? 0xAA : 0, r = i & 4 ? 0xAA : 0;
        if (i & 8) {
            r += 0x55, g += 0x55, b += 0x55;
        }
        colourmap[i] = rgb565(r, g, b);
    }
    if (pos == 0) {
        return;
    }
    fseek(file, pos, SEEK_SET);
    int n = fgetc(file);
    if (n > 14) {
        n = 14;
    }
    for (int i = 0; i < n; i++) {
        int r = fgetc(file), g = fgetc(file), b = fgetc(file);
        colourmap[i + 2] = rgb565(r, g, b);
    }
}

// The decoder.
static uint8_t last[3840];
static int     prev_seq[3840];
static int     current_code, prev_code;
static int     bits_left, byte_read, bits_per_code;
static uint8_t buf[512];
static int     bufpos;

static void init_decompress(void) {
    bufpos        = 0;
    bits_per_code = 9;
    bits_left     = 0;
}

static int read_code(void) {
    int code = 0;
    int i    = bits_per_code;
    do {
        if (bits_left <= 0) {
            byte_read = fgetc(file);
            bits_left = 8;
        }
        code |= (byte_read >> (8 - bits_left)) << (bits_per_code - i);
        i -= bits_left;
        bits_left = -i;
    } while (i > 0);
    return code & (0xFFF >> (12 - bits_per_code));
}

static int decompress(void) {
    if (bufpos == 0) {
        int code;
        while ((code = read_code()) == 256) {
            bits_per_code = 9;
            current_code  = 257;
        }
        if (code == 257) {
            return -1;
        }
        if (current_code < 4096) {
            prev_seq[current_code - 256] = prev_code;
        }
        int val;
        for (val = code; val > 256 && bufpos < (int)sizeof(buf) - 1; val = prev_seq[val - 256]) {
            buf[bufpos++] = last[val - 256];
        }
        buf[bufpos++] = (uint8_t)val;
        if (code == current_code) {
            buf[0] = (uint8_t)val;
        }
        if (current_code < 4096) {
            last[current_code - 256] = (uint8_t)val;
        }
        prev_code = code;
        if (++current_code == 1 << bits_per_code && bits_per_code < 12) {
            bits_per_code++;
        }
    }
    return buf[--bufpos];
}

// Draws a picture with its top left corner at (x, y), counted from 1.
void tm_pictures_draw(int picture, int y, int x) {
    if (file == NULL || tm_v6_pixels == NULL) {
        return;
    }
    const picture_t* p = find(picture);
    if (p == NULL) {
        return;
    }
    load_colourmap(p->colours);
    const int transparent = p->flags & 1 ? p->flags >> 12 : -1;
    x--;
    y--;
    fseek(file, p->data, SEEK_SET);
    init_decompress();
    for (int py = 0; py < p->height; py++) {
        const int y0 = y + SCALE_Y(py), y1 = y + SCALE_Y(py + 1);
        for (int px = 0; px < p->width; px++) {
            const int value = decompress();
            if (value < 0) {
                goto done;
            }
            if (value == transparent) {
                continue;
            }
            const uint16_t c  = colourmap[value & 15];
            const int      x0 = x + SCALE_X(px), x1 = x + SCALE_X(px + 1);
            for (int ty = y0 < 0 ? 0 : y0; ty < y1 && ty < TM_V6_HEIGHT; ty++) {
                uint16_t* row = tm_v6_pixels + (size_t)ty * TM_V6_WIDTH;
                for (int tx = x0 < 0 ? 0 : x0; tx < x1 && tx < TM_V6_WIDTH; tx++) {
                    row[tx] = c;
                }
            }
        }
    }
done:
    tm_v6_touch(x, y, SCALE_X(p->width), SCALE_Y(p->height));
}
