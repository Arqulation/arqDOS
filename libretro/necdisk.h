/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98 core's own two disks, of 1232 KB as NEC's DOS formats them: one with nothing on it for a game to save on, and one whose ARQSETUP
// makes NEC's MS-DOS 6.2, once it's on the hard disk, ready for games
#ifndef ARQDOS_NECDISK_H
#define ARQDOS_NECDISK_H
#include <stdint.h>

enum { NEC_DISK_SIZE = 1232 * 1024 };
void necDiskBlank(uint8_t* disk);
void necDiskSetup(uint8_t* disk);

#endif
