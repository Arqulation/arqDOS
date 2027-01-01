/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_DOS_H
#define ARQ_DOS_DOS_H

#include "cd.h"
#include "disk.h"

// What our DOS and its command line remember that isn't in the PC's own memory: flat, as save states have it

enum { PC_OPEN_FILES = 64, PC_BATCHES = 4, PC_LINE = 128 };

struct PcOpen {
	int32_t file;                    // the disk's number for it
	uint32_t at;
	uint16_t uses;                   // the handles that share it, 0 free
	uint8_t mode;                    // 0 read, 1 write, 2 both
	uint8_t device;                  // enum in dos.c, 0 a file
	uint8_t written;
	uint8_t reserved[3];
};

struct PcBatch {
	int32_t file;
	uint32_t at;
	char arguments[PC_LINE];         // each with a 0 after it, the batch file's own name first
};

struct PcDos {
	struct PcOpen open[PC_OPEN_FILES];
	struct PcBatch batches[PC_BATCHES];
	char directory[PC_PATH];         // the current one, "" the root
	char onCd[PC_PATH];              // and drive D's, "D:" the root
	char onFloppy[2][PC_PATH];       // drives A's and B's, "A:" the root
	char line[PC_LINE];              // being typed at the prompt
	uint32_t dta;                    // segment and offset
	uint16_t psp;
	uint16_t days;                   // since 1 January 1980
	uint16_t error;                  // the last one, for AH=59h
	uint16_t exit;                   // the last program's code, and how it ended
	uint16_t typed;                  // so far, in the line being read
	uint8_t reading;                 // a line is being read
	uint8_t second;                  // an extended key's second code, for the next read; 0 none
	uint8_t strategy, verify, breaks, batch;   // (batch: how many are running)
	uint8_t echo, prompted, pausing, started;
	uint8_t drive;                   // the current one, from 0
	// The screen's control codes, as ANSI.SYS has them: what has been read of one, its numbers, and the colors they chose
	uint8_t code, codeCount, codes[8];   // (code: 0 none, 1 ESC came, 2 its numbers)
	uint8_t color, colored;          // (colored: one was chosen; until then what is written keeps the colors there are)
	uint16_t place;                  // the cursor's, kept by ESC [s
	uint8_t menu;                    // enum PcMenu, as it was at power-on: none once the player has gone on to the prompt
};

#endif
