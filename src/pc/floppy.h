/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_FLOPPY_H
#define ARQ_DOS_FLOPPY_H

// Drives A and B: a disk in one is an image of its sectors among the files on drive C, so what is written on it is kept as every other
// change there is. Programs reach them by the BIOS (INT 13h), and a disk can start the PC in DOS's place. So it is with one hard disk,
// which is there for the DOS that is on it: our own has the player's files as drive C.

#include "disk.h"

struct PcFloppies {
	char disks[2][PC_PATH];          // the images' paths, "" none
	uint8_t changed[2];              // since the BIOS last said so
	uint8_t folder[2];               // it's a folder of drive C's that stands for a disk, for DOS alone
	uint8_t boots;                   // the PC starts from the one in A, or 2: from the hard disk
	uint8_t reserved[3];
	char hard[PC_PATH];              // the hard disk's image, "" none
	uint16_t cylinders;
	uint8_t heads, sectors;
};

// Whether a file on drive C is such an image
bool pcIsFloppy(const struct Pc* pc, int file);
// Another disk in a drive, NULL for none
void pcFloppyInsert(struct Pc* pc, unsigned drive, const char* path);
// The game's image after a name, in the names' order; false when there are no more
bool pcFloppyAfter(struct Pc* pc, const char* last, char next[PC_PATH]);
// Whether a file on drive C is a hard disk's image: one with a table of partitions, larger than any floppy
bool pcIsHardDisk(struct Pc* pc, int file);
// It becomes the PC's hard disk, NULL for none; whether there's a DOS on it that can start
void pcHardInsert(struct Pc* pc, const char* path);
bool pcHardStarts(struct Pc* pc);
// A folder in a drive
void pcFloppyFolder(struct Pc* pc, unsigned drive, const char* path);
// At power-on: an image that is the player's program itself, or without one the first there is, starts
void pcFloppyPower(struct Pc* pc);
void pcFloppyLoaded(struct Pc* pc);

#endif
