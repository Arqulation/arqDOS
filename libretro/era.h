/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Which processor suits a game when the player leaves it to the core

#ifndef ERA_H
#define ERA_H

#include "pc/disk.h"

// The year in a file's name, as collections write it: "Name (1993).zip", "Name (1993)(Maker).zip". Its folder's if it has none; 0 without one
int eraYear(const char* path);
// Whether a game's programs have a DOS extender for the 80386
bool eraExtended(const struct PcContent* content);
// Whether one of them is a small loader, as made later for games that started from their own floppy, with the 80386's long jumps: an
// 8088 or 80286 stops at the first
bool eraLoader(const struct PcContent* content);
// Whether the BASIC beside a game's listing is the Tandy 1000's own, for its graphics and sound
bool eraTandy(const struct PcContent* content);
// A PC_... processor
uint8_t eraProcessor(const char* path, const struct PcContent* content);

#endif
