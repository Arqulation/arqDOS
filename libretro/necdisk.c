/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "necdisk.h"
#include <string.h>

enum { SECTOR = 1024, FAT = SECTOR, FAT_SIZE = 2 * SECTOR, ROOT = 5 * SECTOR, FILES = 11 * SECTOR };

void necDiskBlank(uint8_t* disk) {
	static const uint8_t start[30] = { 0xeb, 0x1c, 0x90, 'A', 'R', 'Q', ' ', ' ', ' ', ' ', ' ', 0, 4, 1, 1, 0, 2, 192, 0, 0xd0, 4, 0xfe, 2, 0, 8, 0, 2, 0 };
	// What the machine starts when the disk was left in: writes the text on the second line, waits for a key and resets
	static const uint8_t says[] = {
		0x0e, 0x1f, 0xb8, 0x00, 0xa0, 0x8e, 0xc0, 0xfc, 0xbe, 0x50, 0x00, 0xbf, 0xa0, 0x00, 0xbb, 0xe1,
		0x00, 0x31, 0xc0, 0xac, 0x08, 0xc0, 0x74, 0x08, 0x26, 0x89, 0x9d, 0x00, 0x20, 0xab, 0xeb, 0xf1,
		0x31, 0xc0, 0xcd, 0x18, 0xb0, 0x0f, 0xe6, 0x37, 0xb0, 0x0b, 0xe6, 0x37, 0x30, 0xc0, 0xe6, 0xf0,
		0xeb, 0xfe,
	};
	static const char text[] = "There is nothing to start on this disk. Take it out, and press a key";
	memset(disk, 0, NEC_DISK_SIZE);
	memcpy(disk, start, sizeof(start));
	memcpy(disk + sizeof(start), says, sizeof(says));
	memcpy(disk + sizeof(start) + sizeof(says), text, sizeof(text));
	for (unsigned n = 0; n < 2; n++) {
		memcpy(disk + FAT + n * FAT_SIZE, (uint8_t[]) { 0xfe, 0xff, 0xff }, 3);
	}
}

// --- The one with ARQSETUP (NEC's DOS has a SETUP of its own)

static const char setup[] =
	"@ECHO OFF\r\n"
	"IF \"%1\"==\"GO\" GOTO GO\r\n"
	"IF NOT EXIST EMSON.SYS GOTO HERE\r\n"
	"IF NOT EXIST A:\\DOS\\EMM386.EXE GOTO NODOS\r\n"
	"COPY EMS*.* A:\\DOS > NUL\r\n"
	"COPY CDOFF.* A:\\DOS > NUL\r\n"
	"COPY AVSON.BAT A:\\DOS > NUL\r\n"
	"COPY GAMES.BAT A:\\DOS > NUL\r\n"
	"COPY ARQSETUP.BAT A:\\DOS > NUL\r\n"
	"A:\r\n"
	"CD \\\r\n"
	"A:\\DOS\\ARQSETUP GO\r\n"
	":HERE\r\n"
	"ECHO Go to this disk's drive first: type B: and then ARQSETUP\r\n"
	"GOTO END\r\n"
	":NODOS\r\n"
	"ECHO Install NEC's MS-DOS on the hard disk first, from its own disks. This is made for 6.2.\r\n"
	"GOTO END\r\n"
	":GO\r\n"
	"IF EXIST A:\\DOS\\NECCDD.SYS GOTO WRITE\r\n"
	"ECHO.\r\n"
	"ECHO For CDs, put the disk with NEC's CD-ROM driver (NECCDD.SYS) in drive B: now.\r\n"
	"ECHO Without one leave this disk in: ARQSETUP can be run again later.\r\n"
	"PAUSE\r\n"
	"IF EXIST B:\\NECCDD.SYS COPY B:\\NECCDD.SYS A:\\DOS > NUL\r\n"
	":WRITE\r\n"
	"IF NOT EXIST A:\\CONFIG.OLD COPY A:\\CONFIG.SYS A:\\CONFIG.OLD > NUL\r\n"
	"IF NOT EXIST A:\\AUTOEXEC.OLD COPY A:\\AUTOEXEC.BAT A:\\AUTOEXEC.OLD > NUL\r\n"
	"COPY A:\\DOS\\EMSON.SYS A:\\CONFIG.SYS > NUL\r\n"
	"COPY A:\\DOS\\GAMES.BAT A:\\AUTOEXEC.BAT > NUL\r\n"
	"ECHO.\r\n"
	"IF EXIST A:\\DOS\\NECCDD.SYS ECHO CDs are drive Q:\r\n"
	"IF NOT EXIST A:\\DOS\\NECCDD.SYS ECHO There is no CD-ROM driver yet, so CDs can't be read.\r\n"
	"ECHO There is expanded memory. For a game that can't run with it type EMSOFF and\r\n"
	"ECHO restart. For one without a CD that needs more memory, type CDOFF and restart.\r\n"
	"ECHO EMSON and a restart bring both back.\r\n"
	"ECHO For a game that needs NEC's sound driver, type AVSON after that and restart.\r\n"
	"ECHO The files from before are CONFIG.OLD and AUTOEXEC.OLD.\r\n"
	"ECHO It is done. Take the disk out and restart.\r\n"
	":END\r\n";

// (NEC's DOS has no menu at the start, so there are three of CONFIG.SYS, and a command to change to each. The mouse and the CD-ROM drive go
// above 640 KB where they can: some games need nearly all that's below)
static const char configOn[] =
	"FILES=40\r\n"
	"BUFFERS=10\r\n"
	"LASTDRIVE=Z\r\n"
	"SHELL=\\COMMAND.COM /P\r\n"
	"DEVICE=A:\\DOS\\HIMEM.SYS\r\n"
	"DEVICE=A:\\DOS\\EMM386.EXE /UMB\r\n"
	"DOS=HIGH,UMB\r\n"
	"DEVICEHIGH=A:\\DOS\\NECCDD.SYS /D:CD_101\r\n"
	"DEVICEHIGH=A:\\DOS\\MOUSE.SYS\r\n";
static const char configNoCd[] =
	"FILES=40\r\n"
	"BUFFERS=10\r\n"
	"LASTDRIVE=Z\r\n"
	"SHELL=\\COMMAND.COM /P\r\n"
	"DEVICE=A:\\DOS\\HIMEM.SYS\r\n"
	"DEVICE=A:\\DOS\\EMM386.EXE /UMB\r\n"
	"DOS=HIGH,UMB\r\n"
	"DEVICEHIGH=A:\\DOS\\MOUSE.SYS\r\n";
static const char configOff[] =
	"FILES=40\r\n"
	"BUFFERS=10\r\n"
	"LASTDRIVE=Z\r\n"
	"SHELL=\\COMMAND.COM /P\r\n"
	"DEVICE=A:\\DOS\\HIMEM.SYS\r\n"
	"DOS=HIGH\r\n"
	"DEVICE=A:\\DOS\\NECCDD.SYS /D:CD_101\r\n"
	"DEVICE=A:\\DOS\\MOUSE.SYS\r\n";
static const char emsOn[] =
	"@ECHO OFF\r\n"
	"COPY A:\\DOS\\EMSON.SYS A:\\CONFIG.SYS > NUL\r\n"
	"ECHO There is expanded memory from the next start on, and the CD-ROM drive.\r\n";
static const char emsOff[] =
	"@ECHO OFF\r\n"
	"COPY A:\\DOS\\EMSOFF.SYS A:\\CONFIG.SYS > NUL\r\n"
	"ECHO There is no expanded memory from the next start on.\r\n";
static const char cdOff[] =
	"@ECHO OFF\r\n"
	"COPY A:\\DOS\\CDOFF.SYS A:\\CONFIG.SYS > NUL\r\n"
	"ECHO There is no CD-ROM drive from the next start on, and more memory.\r\n";
// (Added to the one of the three in use, once: a change to another leaves it out again)
static const char avsOn[] =
	"@ECHO OFF\r\n"
	"IF NOT EXIST A:\\DOS\\AVSDRV.SYS GOTO NONE\r\n"
	"FIND \"AVSDRV\" A:\\CONFIG.SYS > NUL\r\n"
	"IF ERRORLEVEL 1 ECHO DEVICEHIGH=A:\\DOS\\AVSDRV.SYS>>A:\\CONFIG.SYS\r\n"
	"ECHO NEC's sound driver is there from the next start on.\r\n"
	"ECHO EMSON, EMSOFF and CDOFF take it out again.\r\n"
	"GOTO END\r\n"
	":NONE\r\n"
	"ECHO This MS-DOS has no AVSDRV.SYS in A:\\DOS.\r\n"
	":END\r\n";
// (A driver that's there is found as a file of its name)
static const char autoexec[] =
	"@ECHO OFF\r\n"
	"PATH A:\\DOS;A:\\\r\n"
	"SET TEMP=A:\\DOS\r\n"
	"IF EXIST CD_101 LH A:\\DOS\\MSCDEX.EXE /D:CD_101 /L:Q\r\n";

static unsigned add(uint8_t* disk, unsigned entry, unsigned cluster, const char* name, const char* text, unsigned size) {
	uint8_t* const e = disk + ROOT + entry * 32;
	memcpy(e, name, 11);
	e[24] = 0x21;                    // (1 January 1980)
	e[26] = (uint8_t) cluster;
	e[28] = (uint8_t) size, e[29] = (uint8_t) (size >> 8);
	memcpy(disk + FILES + (cluster - 2) * SECTOR, text, size);
	unsigned const end = cluster + (size + SECTOR - 1) / SECTOR;
	for (; cluster < end; cluster++) {
		unsigned const next = cluster + 1 < end ? cluster + 1 : 0xfff;
		for (unsigned n = 0; n < 2; n++) {
			uint8_t* const f = disk + FAT + n * FAT_SIZE + cluster * 3 / 2;
			f[0] = (uint8_t) (cluster & 1 ? f[0] | next << 4 : next);
			f[1] = (uint8_t) (cluster & 1 ? next >> 4 : (f[1] & 0xf0) | next >> 8);
		}
	}
	return end;
}

void necDiskSetup(uint8_t* disk) {
	necDiskBlank(disk);
	static struct { const char* name; const char* text; unsigned size; } const files[] = {
		{ "ARQSETUPBAT", setup, sizeof(setup) - 1 }, { "GAMES   BAT", autoexec, sizeof(autoexec) - 1 },
		{ "EMSON   SYS", configOn, sizeof(configOn) - 1 }, { "EMSOFF  SYS", configOff, sizeof(configOff) - 1 },
		{ "EMSON   BAT", emsOn, sizeof(emsOn) - 1 }, { "EMSOFF  BAT", emsOff, sizeof(emsOff) - 1 },
		{ "CDOFF   SYS", configNoCd, sizeof(configNoCd) - 1 }, { "CDOFF   BAT", cdOff, sizeof(cdOff) - 1 },
		{ "AVSON   BAT", avsOn, sizeof(avsOn) - 1 },
	};
	unsigned next = 2;
	for (unsigned n = 0; n < sizeof(files) / sizeof(*files); n++) {
		next = add(disk, n, next, files[n].name, files[n].text, files[n].size);
	}
}
