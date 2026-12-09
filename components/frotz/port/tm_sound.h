// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Sound effects and music from the Blorb file (tm_sound.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Starts sample `number` of the Blorb file; false if it does not play.
bool tm_sound_start(int number, int volume, int repeats);
// True once after a sample has played to its end.
bool tm_sound_take_ended(void);
// The audio task's callback: 44100 Hz stereo.
void tm_sound_fill(int16_t* samples, int frames);
