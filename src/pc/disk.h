/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_DISK_H
#define ARQ_DOS_DISK_H

// Drive C as the DOS services see it: the files the player gave, which are only read, and over them what programs
// changed. The changes are kept behind the PC's memory in Pc.ram, so save states have them, and are also what the
// frontend saves for the game. They name files by their paths, so they still fit if the player's zip is packed again.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct Pc;

enum {
	PC_PATH = 68,                    // a path from the root, "GAME\DATA.BIN", or on the CD "D:\DATA.BIN": DOS allows 63, and the 0
	PC_DISK_FILES = 256, PC_DISK_BLOCKS = 4000, PC_DISK_BLOCK = 1024,
	PC_DISK_SIZE = 4 << 20,
	PC_DIRECTORY = 0x10,             // the attribute
	PC_DISK_DATE = 10 << 9 | 1 << 5 | 1,   // the player's files': 1 January 1990
};

// The player's files, which the frontend's side reads. Names are as the zip has them, in any case and with either slash.
struct PcContent {
	unsigned count;
	const char* (*name)(void* from, unsigned file);
	int64_t (*size)(void* from, unsigned file);   // under 0: can't be read
	bool (*read)(void* from, unsigned file, uint32_t at, void* to, uint32_t size);
	void* from;
	const char* program;             // what to start, by its name in the zip; NULL picks one
	const char* title;               // the file they came in, whose name tells the likeliest program; NULL for none
};

// (file: its number in PcContent, or on the CD its first sector)
struct PcGiven { char path[PC_PATH]; uint32_t size; uint32_t file; uint16_t date, time; uint8_t attributes; };

struct PcInfo { const char* path; uint32_t size; uint16_t date, time; uint8_t attributes; };

// A file is a number: under PC_DISK_FILES a changed or new one, from there on one of the player's; -1 none
bool pcDiskGive(struct Pc* pc, const struct PcContent* content);
void pcDiskForget(struct Pc* pc);
// One of the CD's, in one of its directories, whose files are those from a number on; nothing on that drive can be changed
bool pcDiskGiveCd(struct Pc* pc, const char* directory, const char* name, unsigned first, struct PcGiven what);
// How likely a path is to be the game's program; 0: it's none
int pcDiskRank(const struct Pc* pc, const char* path);
bool pcDiskSetsUp(const char* path);   // a program that sets a game up, by its name
enum { PC_STORY = 20 };
bool pcDiskStory(struct Pc* pc, const char* path, char out[PC_STORY]);   // what an interpreter is to be given; false for none
bool pcDiskFloppyStory(struct Pc* pc, const char* path, char out[PC_STORY]);   // or a BASIC, from the floppy in A
const char* pcDiskBasic(const char* name, unsigned turn);
// Picks what starts, if nothing has been yet
void pcDiskChoose(struct Pc* pc);
// All that could, the likeliest first: how many, and the path of each
unsigned pcDiskPrograms(struct Pc* pc);
const char* pcDiskProgram(struct Pc* pc, unsigned n);
// The changes, after they came from outside: put in range, or emptied when they aren't any
void pcDiskLoaded(struct Pc* pc);
int pcDiskFind(const struct Pc* pc, const char* path);
int pcDiskCount(const struct Pc* pc);               // of drives C and D
// The numbers that files on a path's drive can have
int pcDiskFirst(const char* path);
int pcDiskEnd(const struct Pc* pc, const char* path);
// Whether a file can be written as it is
static inline bool pcDiskIsOurs(int file) { return file < PC_DISK_FILES || file >= 0x100000; }
// The drive a path is on, from 0: one without a letter is on drive C
static inline unsigned pcDriveOf(const char* path) { return path[0] && path[1] == ':' ? (unsigned) (path[0] - 'A') : 2; }
static inline bool pcIsRoot(const char* path) { return !path[pcDriveOf(path) == 2 ? 0 : 2]; }
bool pcDiskInfo(const struct Pc* pc, int file, struct PcInfo* info);   // false: no file has this number (any more)
uint32_t pcDiskRead(struct Pc* pc, int file, uint32_t at, void* to, uint32_t size);
// These return the file's number from now on, as one of the player's gets another when it's changed; -1 when the disk is full
int pcDiskMake(struct Pc* pc, const char* path, uint8_t attributes, uint16_t date, uint16_t time);
int pcDiskChange(struct Pc* pc, int file);
int pcDiskRename(struct Pc* pc, int file, const char* path);
// Of a file that has been changed
uint32_t pcDiskWrite(struct Pc* pc, int file, uint32_t at, const void* from, uint32_t size);
bool pcDiskResize(struct Pc* pc, int file, uint32_t size);
void pcDiskStamp(struct Pc* pc, int file, uint16_t date, uint16_t time, uint8_t attributes);
bool pcDiskRemove(struct Pc* pc, int file);
uint32_t pcDiskFree(const struct Pc* pc);

#endif
