// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Included in front of every Frotz source file (CMakeLists.txt, -include).
// Frotz's own front ends define __UNIX_PORT_FILE and bring bool from
// stdbool.h; without it frotz.h makes bool an int, which no longer compiles
// with C23 and would not match the port's bool.
#pragma once

#define __UNIX_PORT_FILE
#include <stdbool.h>
