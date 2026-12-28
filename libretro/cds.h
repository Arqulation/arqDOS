/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_CDS_H
#define ARQ_DOS_CDS_H

// The game's CDs: the images in its zip, or the one the frontend was given instead of a zip, and the frontend's disk control to
// change them.

#include "libretro.h"
#include "pc/pc.h"

// The images a path can be, for the frontend's list
#define CDS_KINDS "cue|iso|chd|ccd|mds|m3u"
bool cdsIs(const char* path);
// Opens them: false for a path that is an image and can't be read. A zip without any is fine
bool cdsOpen(const char* path);
// Puts the first in, and offers to change them. False without the memory
bool cdsGive(struct Pc* pc, retro_environment_t environment);
// The same for another machine than the PC, by what puts one in its drive (NULL for none)
void cdsGiveTo(void (*insert)(struct Disc* disc), retro_environment_t environment);
// Which is in, from 1, or 0; and another put in, for a state of that machine
unsigned cdsIn(void);
void cdsPut(unsigned number);
unsigned cdsCount(void);
// After a state came, which may have another disc in
void cdsLoaded(void);
void cdsClose(void);

#endif
