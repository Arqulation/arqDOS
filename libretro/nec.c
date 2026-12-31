/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "nec.h"
#include "cds.h"
#include "codes.h"
#include "disks.h"
#include "files.h"
#include "hard.h"
#include "necdisk.h"
#include "inplace.h"
#include "pc98.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

_Static_assert(NEC_WIDTH == (int) PC98_WIDTH && NEC_HEIGHT == (int) PC98_HEIGHT, "the picture is the machine's");

static struct Pc98 pc;
static struct Pc98Roms roms;
static retro_environment_t environ_cb;
static bool running;

// --- The ROMs. A folder has those of one machine, and a BIOS doesn't go with another's self-test

static const char* const folders[] = { "np2kai/", "np2/", "NEC - PC-98/", "pc98/", "" };

static uint8_t* find(const char* folder, const char* const* names, size_t size, bool (*good)(const uint8_t* data, size_t size)) {
	for (; *names; names++) {
		char path[64];
		snprintf(path, sizeof(path), "%s%s", folder, *names);
		size_t is = 0;
		uint8_t* const data = arqSystemFile(environ_cb, path, &is);
		if (data && is == size && (!good || good(data, size))) {
			return data;
		}
		free(data);
	}
	return NULL;
}
// (NEC's own check: each 32 KB add up to 0. A file someone has changed doesn't, and the self-test stops at it)
static bool addsUp(const uint8_t* data, size_t size) {
	uint8_t sum = 0;
	bool some = false;
	for (size_t n = 0; n < size; n++) {
		some |= data[n] != data[0];
		sum = (uint8_t) (sum + data[n]);
		if ((n & 0x7fff) == 0x7fff && sum) {
			return false;
		}
	}
	return some;
}
static bool isDrums(const uint8_t* data, size_t size) { return crc32(0, data, (uInt) size) == 0x23c9e0d8; }

static bool take(uint8_t* to, uint8_t* data, size_t size) {
	if (data) {
		memcpy(to, data, size);
		free(data);
	}
	return data != NULL;
}
static bool findRoms(char* missing, size_t room) {
	static const char* const bios[] = { "BIOS.ROM", "bios.rom", "pc98bios.rom", NULL };
	static const char* const itf[] = { "ITF.ROM", "itf.rom", "pc98itf.rom", NULL };
	static const char* const font[] = { "FONT.ROM", "font.rom", "pc98font.rom", NULL };
	static const char* const disk[] = { "D8000.ROM", "d8000.rom", NULL };
	static const char* const drums[] = { "ym2608_adpcm_rom.bin", "YM2608_ADPCM_ROM.BIN", NULL };
	enum { FOLDERS = sizeof(folders) / sizeof(*folders) };
	bool all = false;
	unsigned most = 0;
	snprintf(missing, room, "%s, %s and %s", bios[0], itf[0], font[0]);
	memset(&roms, 0, sizeof(roms));
	// (The characters are the same in all of them, so any folder's will do)
	bool letters = false;
	for (unsigned n = 0; n < FOLDERS && !letters; n++) {
		letters = take(roms.font, find(folders[n], font, sizeof(roms.font), NULL), sizeof(roms.font));
	}
	for (unsigned n = 0; n < FOLDERS && !all; n++) {
		bool const b = take(roms.bios, find(folders[n], bios, sizeof(roms.bios), addsUp), sizeof(roms.bios));
		bool const i = take(roms.itf, find(folders[n], itf, sizeof(roms.itf), addsUp), sizeof(roms.itf));
		all = b && i;
		if (all) {
			roms.hasDisk = take(roms.disk, find(folders[n], disk, sizeof(roms.disk), addsUp), sizeof(roms.disk));
		}
		unsigned const have = (unsigned) b + i + letters;
		if (have > most) {
			most = have;
			snprintf(missing, room, "%s%s%s%s%s", b ? "" : bios[0], b || i ? "" : letters ? " and " : ", ", i ? "" : itf[0], letters || (b && i) ? "" : " and ", letters ? "" : font[0]);
		}
	}
	for (unsigned n = 0; n < FOLDERS && !roms.hasDrums; n++) {
		roms.hasDrums = take(roms.drums, find(folders[n], drums, sizeof(roms.drums), isDrums), sizeof(roms.drums));
	}
	return all && letters;
}

// --- Which files are its

static bool hasKind(const char* name, const char* kinds) {
	for (char kind[8]; *kinds; kinds += strlen(kind) + (kinds[strlen(kind)] != 0)) {
		snprintf(kind, sizeof(kind), "%.*s", (int) strcspn(kinds, "|"), kinds);
		if (arqHasExtension(name, kind)) {
			return true;
		}
	}
	return false;
}
bool necIs(const char* path, bool always) {
	if (always) {
		return true;
	}
	bool found = path && hasKind(path, NEC_DISKS);
	if (path && packIs(path)) {
		char error[128];
		struct Pack* const pack = packOpen(path, error, sizeof(error));
		for (unsigned n = 0; pack && n < packCount(pack); n++) {
			const char* const name = packName(pack, n);
			if (hasKind(name, "exe|com|bat")) {
				found = false;
				break;
			}
			found |= hasKind(name, NEC_DISKS);
		}
		if (pack) {
			packClose(pack);
		}
	} else if (path && arqHasExtension(path, "m3u")) {
		size_t size = 0;
		char* const text = (char*) arqReadFile(path, &size);
		for (char* line = text ? strtok(text, "\r\n") : NULL; line && !found; line = strtok(NULL, "\r\n")) {
			line[*line == '#' ? 0 : strcspn(line, "|")] = 0;
			char* const inner = strchr(line, '#');
			found = hasKind(inner ? inner + 1 : line, NEC_DISKS);
		}
		free(text);
	}
	return found;
}

// --- The disks, which are in the drives but for the first time it is switched on: its self-test then sets the switches a battery
// keeps, some of which only do something from the next time on

enum { SETTING_UP = 400 };           // frames, for the slowest of the BIOSes known
static uint32_t settingUp;
static bool started;                 // (the battery's memory comes from the save file only after the game is opened)
static struct ArqDisk* given[PC98_DRIVES];

static void giveDisks(void) {
	for (unsigned n = 0; n < PC98_DRIVES; n++) {
		pc98Give(&pc, n, settingUp ? NULL : given[n]);
	}
}
static void insert(struct ArqDisk* disk, unsigned side) {
	(void) side;
	given[0] = disk;
	giveDisks();
}
static void insertMore(unsigned drive, struct ArqDisk* disk) {
	given[drive] = disk;
	giveDisks();
}
static struct ArqDisk* openDisk(const uint8_t* data, size_t size, const char* name) { return (void) name, pc98Disk(data, size); }

static uint8_t blank[NEC_DISK_SIZE], setup[NEC_DISK_SIZE];

// --- The hard disk: the player's image, or the core's own in the save folder, the same for every game

static struct Hard* hard;
static void closeHard(void) {
	ataClose(pc.hard);
	pc.hard = NULL;
	hardClose(hard);
	hard = NULL;
}
// False when an image can't be used; without one the machine does without
static bool openHard(retro_log_printf_t log, const char* image, unsigned megabytes) {
	const char* folder = NULL;
	char path[4096], past[4104];
	bool const saves = environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &folder) && folder && *folder;
	if (saves && image) {
		const char* const slash = strrchr(image, '/');
		int const length = snprintf(path, sizeof(path), "%s/%s.written", folder, slash ? slash + 1 : image);
		hard = length < (int) sizeof(path) ? hardOpenOver(image, path) : NULL;
	} else if (saves && megabytes) {
		int const length = snprintf(path, sizeof(path), "%s/pc98-%u.hdi", folder, megabytes);
		hard = length < (int) sizeof(path) ? hardOpen(path, megabytes * 1000000 / (8 * 17 * HARD_SECTOR) + 1) : NULL;
	}
	if (hard) {
		unsigned cylinders, heads, sectors;
		hardShape(hard, &cylinders, &heads, &sectors);
		struct AtaStore const store = { hardRead, hardWrite, hard };
		snprintf(past, sizeof(past), "%s.history", path);
		hardHistory(hard, past);
		pc.hard = ataOpenStore(&store, cylinders, heads, sectors, PC98_CLOCK_RATE);
	}
	if (pc.hard && roms.hasDisk) {
		return true;
	}
	closeHard();
	if (image || megabytes) {
		const char* const why = roms.hasDisk ? "The hard disk can't be used: its file in the save folder can't be made or written to, or it isn't one of 512 bytes to a sector" :
			"The PC-98's hard disk needs D8000.ROM too, with its other ROMs";
		if (image) {
			arqLoadError(environ_cb, log, "arqDOS", "%s", why);
		} else {
			struct retro_message const said = { why, 6 * 60 };
			environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &said);
		}
	}
	return !image;
}

// --- The CDs, which none of these machines starts from: that takes a DOS with a driver for the drive, on the hard disk

static struct AtapiDrive cd;
static void insertCd(struct Disc* disc) { pc98GiveCd(&pc, disc); }

// --- The machine

double necRate(void) { return (double) PC98_CLOCK_RATE / PC98_FRAME_CLOCKS; }

static const char* option(const char* key) {
	struct retro_variable v = { key, NULL };
	return environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value ? v.value : "";
}

void necOptions(void) {
	const char* const processor = option("arq_dos_pc98_cpu");
	pc.processor = !strcmp(processor, "80486") ? PC98_80486 : !strcmp(processor, "80486dx2") ? PC98_80486DX2 : PC98_80386;
	pc.fast = !strcmp(option("arq_dos_pc98_gdc"), "5");
	static int before = -1;
	const char* const second = option("arq_dos_pc98_drive2");
	int const now = !strcmp(second, "none") ? DISKS_NONE : atoi(second);   // (0 for "auto")
	// (A state brings its own back, until the option is changed)
	if (now != before || !running) {
		disksBeside(1, (unsigned) now);
		before = now;
	}
}

static uint32_t memorySize(void) {
	const char* const size = option("arq_dos_memory");
	return !strcmp(size, "8") ? 8u << 20 : atoi(size) >= 16 ? 14u << 20 : 4u << 20;
}

static void power(bool ready) {
	settingUp = !ready && (settingUp || !pc98IsSet(&pc)) ? SETTING_UP : 0;
	giveDisks();
	pc98Power(&pc);
	if (settingUp) {
		struct retro_message const said = { "The PC-98 is setting itself up, this first time. The game starts after that", 6 * 60 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &said);
	}
}

bool necOpen(retro_environment_t environment, retro_log_printf_t log, const char* path, const struct CdsHow* archives) {
	environ_cb = environment;
	char missing[96];
	if (!findRoms(missing, sizeof(missing))) {
		arqLoadError(environ_cb, log, "arqDOS", "the PC-98 needs %s, unchanged, in the system folder's np2kai", missing);
		return false;
	}
	if (!pc98Create(&pc, memorySize(), &roms)) {
		arqLoadError(environ_cb, log, "arqDOS", "there isn't enough memory for the PC-98's");
		return false;
	}
	settingUp = 0;
	started = false;
	necDiskBlank(blank);
	necDiskSetup(setup);
	static const struct DisksKind kind = { openDisk, arqDiskClose, arqDiskChanged, arqDiskChangesSize, arqDiskChangesMost, arqDiskChangesSave, arqDiskChangesLoad };
	struct DisksGame how = {
		.extensions = NEC_DISKS "|img|dsk|xdf|2hd|dup|tfd", .cylinders = ARQ_DISK_CYLINDERS, .heads = 2, .insert = insert, .blank = blank, .blankSize = sizeof(blank),
		.extra = setup, .extraSize = sizeof(setup), .extraName = "Set-up disk for MS-DOS on the hard disk",
		.kind = &kind, .folders = true, .more = 1, .insertMore = insertMore, .others = "cue|iso|chd|ccd|mds|ecm",
	};
	struct retro_game_info const game = { .path = path };
	bool const isHard = path && hasKind(path, HARD_KINDS);
	if (!openHard(log, isHard ? path : NULL, (unsigned) atoi(option("arq_dos_pc98_hard")))) {
		pc98Destroy(&pc);
		return false;
	}
	// (A playlist can have both, and then it's the CD that is played, with the floppies beside it)
	bool const hasFloppies = !isHard && necIs(path, false);
	bool isCd = path && !isHard && (!hasFloppies || arqHasExtension(path, "m3u"));
	if (isCd) {
		struct Pack* const pack = packIs(path) ? packOpen(path, archives->said, archives->saidSize) : NULL;
		bool const good = (pack || !packIs(path)) && cdsOpen(path, pack, archives);
		if (pack) {
			packClose(pack);
		}
		if (!good && archives->said[0]) {
			arqLoadError(environ_cb, log, "arqDOS", "%s", archives->said);
			cdsClose();
			closeHard();
			pc98Destroy(&pc);
			return false;
		}
		isCd = good && cdsCount();
	}
	memset(&cd, 0, sizeof(cd));
	pc.cd = isCd || pc.hard ? &cd : NULL;
	if (isCd) {
		cdsGiveTo(insertCd, environ_cb);
		if (!pc.hard) {
			struct retro_message const said = { "A PC-98's CD is started from MS-DOS: turn on PC-98 Hard Disk in the core's options, and install NEC's MS-DOS on it from its own disks", 10 * 60 };
			environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &said);
		}
	}
	// The machine starts from its hard disk then, and there's one disk control: the floppies have it, but for a game with CDs to change
	bool const beside = isHard || isCd;
	how.startsOut = beside && (pc.hard || !hasFloppies);
	how.blankAlone = beside && !hasFloppies;
	if (path && !(isCd && cdsCount() > 1) && !disksOpen(environ_cb, log, &game, &how) && !beside) {
		arqLoadError(environ_cb, log, "arqDOS", "there's no disk of a PC-98 in it that can be read");
		cdsClose();
		closeHard();
		pc98Destroy(&pc);
		return false;
	}
	necOptions();
	running = true;
	return true;
}

void necClose(void) {
	disksClose();
	cdsClose();
	pc.cd = NULL;
	closeHard();
	pc98Destroy(&pc);
	memset(given, 0, sizeof(given));
	running = false;
}

void necReset(void) { power(false); }

// The core's codes as this keyboard's: the keys are where they are on it, and what it hasn't got is one near by
static const uint8_t codes[KEY_CODES] = {
	[0x01] = 0x00, [0x02] = 0x01, [0x03] = 0x02, [0x04] = 0x03, [0x05] = 0x04, [0x06] = 0x05, [0x07] = 0x06, [0x08] = 0x07, [0x09] = 0x08, [0x0a] = 0x09,
	[0x0b] = 0x0a, [0x0c] = 0x0b, [0x0d] = 0x0c, [0x0e] = 0x0e, [0x0f] = 0x0f, [0x10] = 0x10, [0x11] = 0x11, [0x12] = 0x12, [0x13] = 0x13, [0x14] = 0x14,
	[0x15] = 0x15, [0x16] = 0x16, [0x17] = 0x17, [0x18] = 0x18, [0x19] = 0x19, [0x1a] = 0x1b, [0x1b] = 0x28, [0x1c] = 0x1c, [0x1d] = 0x74, [0x1e] = 0x1d,
	[0x1f] = 0x1e, [0x20] = 0x1f, [0x21] = 0x20, [0x22] = 0x21, [0x23] = 0x22, [0x24] = 0x23, [0x25] = 0x24, [0x26] = 0x25, [0x27] = 0x26, [0x28] = 0x27,
	[0x29] = 0x1a, [0x2a] = 0x70, [0x2b] = 0x0d, [0x2c] = 0x29, [0x2d] = 0x2a, [0x2e] = 0x2b, [0x2f] = 0x2c, [0x30] = 0x2d, [0x31] = 0x2e, [0x32] = 0x2f,
	[0x33] = 0x30, [0x34] = 0x31, [0x35] = 0x32, [0x36] = 0x70, [0x37] = 0x45, [0x38] = 0x73, [0x39] = 0x34, [0x3a] = 0x71, [0x3b] = 0x62, [0x3c] = 0x63,
	[0x3d] = 0x64, [0x3e] = 0x65, [0x3f] = 0x66, [0x40] = 0x67, [0x41] = 0x68, [0x42] = 0x69, [0x43] = 0x6a, [0x44] = 0x6b,
	[0x45] = 0x72, [0x46] = 0x60,                                                       // KANA and STOP
	[0x47] = 0x3e, [0x48] = 0x3a, [0x49] = 0x36, [0x4a] = 0x40, [0x4b] = 0x3b, [0x4c] = 0x47, [0x4d] = 0x3c, [0x4e] = 0x49,
	[0x4f] = 0x3f, [0x50] = 0x3d, [0x51] = 0x37, [0x52] = 0x38, [0x53] = 0x39,          // (End is HELP)
	[PAD_7] = 0x42, [PAD_8] = 0x43, [PAD_9] = 0x44, [PAD_4] = 0x46, [PAD_6] = 0x48, [PAD_1] = 0x4a, [PAD_2] = 0x4b, [PAD_3] = 0x4c, [PAD_0] = 0x4e, [PAD_POINT] = 0x50,
	[PC98_XFER] = 0x35, [PC98_NFER] = 0x51,
};

static int16_t sound[PC_SAMPLES_MOST * 2];
static size_t sounded;

void necFrame(const struct NecInput* input) {
	if (!started) {
		started = true;
		power(false);
	} else if (settingUp && !--settingUp) {
		power(true);
	}
	bool down[128] = { false };
	for (unsigned n = 1; n < KEY_CODES; n++) {
		down[codes[n]] |= input->keys[n] && n != MOUSE_LEFT && n != MOUSE_RIGHT;
	}
	for (unsigned n = 0; n < 128; n++) {
		if (down[n] != (pc.m.keyboard.down[n >> 3] >> (n & 7) & 1)) {
			pc98Key(&pc, (uint8_t) n, down[n]);
		}
	}
	pc98Mouse(&pc, input->x, input->y, input->buttons);
	pc.pads[0] = input->stick;
	pc98RunFrame(&pc);
	sounded = pc.heard.count;
	for (size_t n = 0; n < sounded * 2; n++) {
		int32_t const s = pc.heard.samples[n];
		sound[n] = (int16_t) (s > 32767 ? 32767 : s < -32768 ? -32768 : s);
	}
	// (The disks here never stop turning: what was written is kept when the head goes up)
	disksFrame(pc.m.floppy.chip.loaded);
	hardFlush(hard);
}
const uint32_t* necPicture(void) { return pc.picture; }
unsigned necHeight(void) { return pc.height ? pc.height : NEC_HEIGHT; }
const int16_t* necSound(size_t* count) {
	*count = sounded;
	return sound;
}

// --- Save states: the machine's, how far the first time is and which CD is in, and the disks'

size_t necStateSize(void) { return pc98StateSize(&pc) + 4 + disksStateSize(); }
bool necSave(uint8_t* out) {
	pc98SaveState(&pc, out);
	out += pc98StateSize(&pc);
	for (unsigned n = 0; n < 4; n++) {
		out[n] = (uint8_t) ((settingUp | cdsIn() << 16) >> 8 * n);
	}
	return disksSave(out + 4);
}
// Where the hard disk is in its history
void necPlace(uint8_t* out) { hardPlace(hard, out); }
void necGo(const uint8_t* in) {
	if (hard && (!in || !hardGo(hard, in))) {
		struct retro_message const said = { "This state doesn't have the hard disk as it was then: that stays as it is now", 5 * 60 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &said);
	}
}
bool necLoad(const uint8_t* in, size_t size) {
	size_t const own = pc98StateSize(&pc);
	if (size < necStateSize() || memcmp(in, "AQ98", 4) || !disksLoad(in + own + 4, disksStateSize())) {
		return false;
	}
	uint32_t const left = in[own] | (uint32_t) in[own + 1] << 8 | (uint32_t) in[own + 2] << 16 | (uint32_t) in[own + 3] << 24;
	settingUp = (left & 0xffff) <= SETTING_UP ? left & 0xffff : 0;
	cdsPut(left >> 16);
	started = true;
	giveDisks();
	return pc98LoadState(&pc, in, own);
}

void* necMemory(unsigned id, size_t* size) {
	*size = id == RETRO_MEMORY_SYSTEM_RAM ? PC98_LOW_RAM : id == RETRO_MEMORY_SAVE_RAM ? PC98_BATTERY : 0;
	return id == RETRO_MEMORY_SYSTEM_RAM ? pc.ram : id == RETRO_MEMORY_SAVE_RAM ? pc98Battery(&pc) : NULL;
}
