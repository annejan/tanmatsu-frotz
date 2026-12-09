// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Blorb files (tm_blorb.c): the open Blorb file and its map, for the
// story, its pictures and its sounds.
#pragma once

#include <stdbool.h>
#include <stdio.h>

#include "blorb.h"
#include "blorblow.h"

extern FILE*       tm_blorb_fp;
extern bb_map_t*   tm_blorb_map;
extern bb_result_t tm_blorb_exec;

bool tm_is_blorb(FILE* fp);
void tm_blorb_init(void);
long tm_blorb_zcode_offset(FILE* fp);
