/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQDOS_NEC_H
#define ARQDOS_NEC_H

// The core's other machine, the PC-98: its ROMs from the system folder, its disks, and its side of what the frontend asks for.

#include "cds.h"
#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NEC_DISKS "d88|88d|d98|98d|fdi|hdm|fdd|nfd|hdi|nhd"

enum { NEC_WIDTH = 640, NEC_HEIGHT = 400 };

// Whether a file is for this machine: a disk's image of a kind only it has, or a zip or playlist of those. always: the player says so
bool necIs(const char* path, bool always);
// Switches it on with the disks in, or without any when path is NULL. False, and the player told why, when it can't be
bool necOpen(retro_environment_t environment, retro_log_printf_t log, const char* path, const struct CdsHow* archives);
void necClose(void);
void necReset(void);
void necOptions(void);
double necRate(void);                // frames a second

// The keys that are down, by the core's codes (keys.h's), how far the mouse has moved, its buttons (the left one bit 0), and the joystick's
// up, down, left, right and two buttons, a bit each
struct NecInput { const uint8_t* keys; int x, y; uint8_t buttons, stick; };
void necFrame(const struct NecInput* input);
const uint32_t* necPicture(void);
unsigned necHeight(void);        // NEC_HEIGHT, or 480 lines
const int16_t* necSound(size_t* count);

size_t necStateSize(void);
bool necSave(uint8_t* out);
bool necLoad(const uint8_t* in, size_t size);
// And behind it, apart, as states from before don't have it: the hard disk's place. NULL for one of those
enum { NEC_PLACE = 16 };
void necPlace(uint8_t* out);
void necGo(const uint8_t* in);
void* necMemory(unsigned id, size_t* size);

#endif
