/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_CD_H
#define ARQ_DOS_CD_H

// Drive D: a CD-ROM drive with one of the game's discs in it, or none; without discs there is no drive. Its files are among the
// player's (disk.h), under paths that begin with "D:". This is what DOS had MSCDEX and the drive's own driver for: programs ask
// for sectors, the table of contents and music by INT 2Fh, function 15h, or call the driver as DOS does.

#include <stdbool.h>
#include <stdint.h>

struct Pc;
struct Disc;

struct PcCd {
	uint64_t since;                  // the output's sample at which it began to play
	uint32_t from;                   // how many of the disc's samples past the start that was
	int32_t start, end;              // the sectors to play
	int32_t head;                    // the last sector read
	uint32_t request;                // the driver's: segment and offset
	uint8_t disc;                    // from 1, 0 none
	uint8_t changed;                 // and no program knows yet
	uint8_t playing, paused;
	uint8_t channels[4], volumes[4]; // for each of the outputs
};

// The discs, which stay the caller's and have to outlive this; the first is put in
bool pcCdGive(struct Pc* pc, struct Disc* const* discs, unsigned count);
// Another disc from 1 on, or 0 for none
void pcCdInsert(struct Pc* pc, unsigned disc);
void pcCdForget(struct Pc* pc);
void pcCdPower(struct Pc* pc);
void pcCdLoaded(struct Pc* pc);
// The frame's music, into its sound
void pcCdMix(struct Pc* pc);
// Of the disc's data from a sector on; what isn't there reads as zeros
bool pcCdRead(struct Pc* pc, uint32_t sector, uint32_t at, void* to, uint32_t size);
void pcCdLabel(struct Pc* pc, char name[13]);
uint32_t pcCdSectors(const struct Pc* pc);
static inline bool pcOnCd(const char* path) { return path[0] == 'D' && path[1] == ':'; }
static inline bool pcIsRoot(const char* path) { return !path[pcOnCd(path) ? 2 : 0]; }

#endif
