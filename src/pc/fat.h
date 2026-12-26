/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_FAT_H
#define ARQ_DOS_FAT_H

// The files on the disk images in drives A and B, read from and written to the images themselves (FAT12), so that programs find the
// same by DOS and by the BIOS. disk.c hands on what is for them.
//
// A file's number is its place among the image's directory entries, counted from the first sector, over PC_FAT_FILES for its drive.
// What is kept here is only known again from the image, so it isn't in the save states.

#include "disk.h"

enum {
	PC_FAT_FILES = 0x100000, PC_FAT_DRIVE = 0x10000, PC_FAT_PLACES = 0xfff0,   // (as DOS's searches have 16 bits for them)
	 PC_FAT_MOST = 1024,
};

struct PcFat {
	uint8_t known, good;             // read since the image last changed; it's a disk DOS can read
	uint8_t perCluster, copies, perFat, media;
	uint16_t firstFat, root, rootSectors, data, clusters;
	uint16_t count;
	uint8_t table[12 * 512];
	struct PcFatFile { char path[PC_PATH]; uint32_t size, place; uint16_t cluster, date, time; uint8_t attributes; } files[PC_FAT_MOST];
	uint16_t at[PC_FAT_PLACES];      // which file each entry is, from 1
	char label[13];
};

static inline bool pcIsFat(int file) { return file >= PC_FAT_FILES; }

// The disk in a drive, NULL when there is none or it isn't one of DOS's
struct PcFat* pcFat(struct Pc* pc, unsigned drive);
int pcFatFind(struct Pc* pc, const char* path);
bool pcFatInfo(struct Pc* pc, int file, struct PcInfo* info);
uint32_t pcFatRead(struct Pc* pc, int file, uint32_t at, void* to, uint32_t size);
int pcFatMake(struct Pc* pc, const char* path, uint8_t attributes, uint16_t date, uint16_t time);
int pcFatRename(struct Pc* pc, int file, const char* path);
uint32_t pcFatWrite(struct Pc* pc, int file, uint32_t at, const void* from, uint32_t size);
bool pcFatResize(struct Pc* pc, int file, uint32_t size);
void pcFatStamp(struct Pc* pc, int file, uint16_t date, uint16_t time, uint8_t attributes);
bool pcFatRemove(struct Pc* pc, int file);
uint16_t pcFatFree(const struct PcFat* f);   // in clusters

#endif
