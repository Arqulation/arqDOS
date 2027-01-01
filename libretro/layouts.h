/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Controller layouts for some thousands of games, found by the names and sizes of their files

#ifndef LAYOUTS_H
#define LAYOUTS_H

#include "pc/disk.h"

// What can be bound: libretro's buttons by their numbers, and the sticks' four ways
enum { LAYOUT_LEFT_STICK = 16, LAYOUT_RIGHT_STICK = 20, LAYOUT_CONTROLS = 24, LAYOUT_KEYS = 3 };   // (up, down, left, right)
struct LayoutBind {
	uint8_t control;
	uint8_t keys[LAYOUT_KEYS];       // codes.h, held together; 0 none
	const char* label;               // "Jump", or ""
};
struct Layout { const struct LayoutBind* binds[LAYOUT_CONTROLS]; };   // NULL: it has nothing there

// The layout for a game's files, the one of the program given first if several are known. False, and empty, if there's none
bool layoutFind(struct Layout* layout, const struct PcContent* content, const char* program);

#endif
