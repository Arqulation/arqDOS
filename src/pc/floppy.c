/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "service.h"

#include <string.h>
#include <strings.h>

struct Shape { uint16_t cylinders; uint8_t heads, sectors, type; };

// By the image's size in KB; type is the drive's for INT 13h, function 08h
static bool shapeOf(uint32_t size, struct Shape* shape) {
	static struct { uint16_t size; struct Shape shape; } const shapes[] = {
		{ 160, { 40, 1, 8, 1 } }, { 180, { 40, 1, 9, 1 } }, { 320, { 40, 2, 8, 1 } }, { 360, { 40, 2, 9, 1 } },
		{ 400, { 40, 2, 10, 1 } }, { 640, { 80, 2, 8, 3 } }, { 720, { 80, 2, 9, 3 } }, { 800, { 80, 2, 10, 3 } },
		{ 1200, { 80, 2, 15, 2 } }, { 1440, { 80, 2, 18, 4 } }, { 1680, { 80, 2, 21, 4 } }, { 2880, { 80, 2, 36, 6 } },
	};
	for (unsigned n = 0; n < sizeof(shapes) / sizeof(*shapes) && size % 1024 == 0; n++) {
		if (shapes[n].size == size / 1024) {
			*shape = shapes[n].shape;
			return true;
		}
	}
	return false;
}

bool pcIsFloppy(const struct Pc* pc, int file) {
	static const char* const kinds[] = { "IMG", "IMA", "DSK", "VFD", "FLP", "360", "720", "144" };
	struct PcInfo info;
	struct Shape shape;
	if (!pcDiskInfo(pc, file, &info) || pcOnCd(info.path) || !shapeOf(info.size, &shape)) {
		return false;
	}
	const char* const dot = strrchr(info.path, '.');
	for (unsigned n = 0; dot && n < sizeof(kinds) / sizeof(*kinds); n++) {
		if (!strcmp(dot + 1, kinds[n])) {
			return true;
		}
	}
	return false;
}

// --- The hard disk

enum { TABLE = 446, PARTITION = 16, FLOPPY_MOST = 2880 << 10 };

static uint16_t word(const uint8_t* at) { return (uint16_t) (at[0] | at[1] << 8); }

bool pcIsHardDisk(struct Pc* pc, int file) {
	static const char* const kinds[] = { "IMG", "IMA", "DSK", "VHD", "HDD" };
	struct PcInfo info;
	uint8_t first[512];
	if (!pcDiskInfo(pc, file, &info) || pcDriveOf(info.path) != 2 || info.size <= FLOPPY_MOST) {
		return false;
	}
	const char* const dot = strrchr(info.path, '.');
	for (unsigned n = 0; dot && n < sizeof(kinds) / sizeof(*kinds); n++) {
		if (!strcmp(dot + 1, kinds[n])) {
			if (pcDiskRead(pc, file, 0, first, 512) < 512 || word(first + 510) != 0xaa55) {
				return false;
			}
			bool any = false;
			for (unsigned i = 0; i < 4; i++) {
				const uint8_t* const p = first + TABLE + i * PARTITION;
				if (p[0] & 0x7f) {
					return false;
				}
				any |= p[4] != 0;
			}
			return any;
		}
	}
	return false;
}

// The first sector of the partition that starts, or else of the first there is; 0 none
static uint32_t partitionOf(struct Pc* pc, int file, uint8_t entry[PARTITION]) {
	uint8_t first[512];
	if (pcDiskRead(pc, file, 0, first, 512) < 512) {
		return 0;
	}
	const uint8_t* found = NULL;
	for (unsigned n = 4; n--; ) {
		const uint8_t* const p = first + TABLE + n * PARTITION;
		found = p[4] && (p[0] == 0x80 || !found || found[0] != 0x80) ? p : found;
	}
	if (!found) {
		return 0;
	}
	memcpy(entry, found, PARTITION);
	return word(found + 8) | (uint32_t) word(found + 10) << 16;
}

void pcHardInsert(struct Pc* pc, const char* path) {
	struct PcFloppies* const f = &pc->m.floppies;
	memset(f->hard, 0, PC_PATH);
	f->cylinders = f->heads = f->sectors = 0;
	int const file = path ? pcDiskFind(pc, path) : -1;
	struct PcInfo info;
	if (!pcDiskInfo(pc, file, &info)) {
		return;
	}
	// Its shape is what the DOS that made it wrote down: in the partition's first sector, or as where the partition ends
	uint8_t entry[PARTITION] = { 0 }, start[512];
	uint32_t const at = partitionOf(pc, file, entry);
	unsigned heads = entry[5] + 1u, sectors = entry[6] & 63;
	if (at && at < info.size / 512 && pcDiskRead(pc, file, at * 512, start, 512) == 512 && word(start + 11) == 512) {
		unsigned const s = word(start + 24), h = word(start + 26);
		heads = s && s < 64 && h && h < 256 ? h : heads;
		sectors = s && s < 64 && h && h < 256 ? s : sectors;
	}
	if (!sectors || heads > 255) {
		heads = 16;
		sectors = 63;
	}
	uint32_t const cylinders = info.size / 512 / (heads * sectors);
	strncpy(f->hard, path, PC_PATH - 1);
	f->heads = (uint8_t) heads;
	f->sectors = (uint8_t) sectors;
	f->cylinders = (uint16_t) (cylinders > 1024 ? 1024 : cylinders);
}

// The DOS's first file is where its own first sector looks for it: the root's first entry
bool pcHardStarts(struct Pc* pc) {
	static const char* const systems[] = { "IO      SYS", "IBMBIO  COM", "KERNEL  SYS", "DRBIOS  SYS", "IBMBIO  SYS" };
	int const file = pc->m.floppies.hard[0] ? pcDiskFind(pc, pc->m.floppies.hard) : -1;
	uint8_t entry[PARTITION], data[512];
	uint32_t const at = file < 0 ? 0 : partitionOf(pc, file, entry);
	if (!at || entry[0] != 0x80 || at >= UINT32_MAX / 1024 || pcDiskRead(pc, file, at * 512, data, 512) < 512) {
		return false;
	}
	uint32_t const root = at + word(data + 14) + (uint32_t) data[16] * word(data + 22);
	for (unsigned n = 0; n < 2; n++) {
		if (pcDiskRead(pc, file, (root + n) * 512, data, 512) < 512) {
			return false;
		}
		for (unsigned i = 0; i < 512 && data[i]; i += 32) {
			for (unsigned k = 0; k < sizeof(systems) / sizeof(*systems); k++) {
				if (!memcmp(data + i, systems[k], 11)) {
					return true;
				}
			}
		}
	}
	return false;
}

// --- What is in the drives

void pcFloppyInsert(struct Pc* pc, unsigned drive, const char* path) {
	struct PcFloppies* const f = &pc->m.floppies;
	memset(f->disks[drive], 0, PC_PATH);
	if (path) {
		strncpy(f->disks[drive], path, PC_PATH - 1);
	}
	f->folder[drive] = 0;
	f->changed[drive] = 1;
	pc->fat[drive].known = 0;
	memset(pc->m.dos.onFloppy[drive], 0, PC_PATH);
	pc->m.dos.onFloppy[drive][0] = (char) ('A' + drive);
	pc->m.dos.onFloppy[drive][1] = ':';
}

void pcFloppyFolder(struct Pc* pc, unsigned drive, const char* path) {
	pcFloppyInsert(pc, drive, path);
	pc->m.floppies.folder[drive] = 1;
}

// Whether DOS finds something to start on a disk
static bool hasProgram(struct Pc* pc, unsigned drive) {
	struct PcFat const* const f = pcFat(pc, drive);
	for (unsigned n = 0; f && n < f->count; n++) {
		const char* const dot = strrchr(f->files[n].path, '.');
		if (dot && (!strcmp(dot, ".EXE") || !strcmp(dot, ".COM") || !strcmp(dot, ".BAT"))) {
			return true;
		}
	}
	return false;
}

static bool isForDos(struct Pc* pc);
static void chooseOnFloppy(struct Pc* pc);
// The game's image after a name, in their order; false when there are no more
bool pcFloppyAfter(struct Pc* pc, const char* last, char next[PC_PATH]) {
	const char* best = NULL;
	for (int n = 0; n < pcDiskCount(pc); n++) {
		struct PcInfo info;
		if (pcIsFloppy(pc, n) && pcDiskInfo(pc, n, &info) && strcmp(info.path, last) > 0 && (!best || strcmp(info.path, best) < 0)) {
			best = info.path;
		}
	}
	char name[PC_PATH] = "";
	strncpy(name, best ? best : "", PC_PATH - 1);
	memcpy(next, name, PC_PATH);
	return best != NULL;
}

// The game's first image with a program on it, or its first, goes in A, and the first other one in B
void pcFloppyPower(struct Pc* pc) {
	struct PcFloppies* const f = &pc->m.floppies;
	char first[PC_PATH], one[PC_PATH] = "";
	memset(f, 0, sizeof(*f));
	pc->fat[0].known = pc->fat[1].known = 0;
	if (pcFloppyAfter(pc, "", first)) {
		bool found = false;
		for (unsigned n = 0; n < 16 && !found && pcFloppyAfter(pc, one, one); n++) {
			memcpy(f->disks[0], one, PC_PATH);
			pc->fat[0].known = 0;
			found = hasProgram(pc, 0);
		}
		memcpy(f->disks[0], found ? one : first, PC_PATH);
		pc->fat[0].known = 0;
		if (strcmp(f->disks[0], first)) {
			memcpy(f->disks[1], first, PC_PATH);
		} else {
			pcFloppyAfter(pc, first, f->disks[1]);
		}
	}
	struct PcInfo info;
	if (!f->disks[0][0] && pcDiskInfo(pc, pcDiskFind(pc, "FLOPPY"), &info) && info.attributes & PC_DIRECTORY) {
		memcpy(f->disks[0], "FLOPPY", 7);
		f->folder[0] = 1;
	}
	if (pcIsFloppy(pc, pcDiskFind(pc, pc->program))) {
		pcFloppyInsert(pc, 0, pc->program);
		if (!strcmp(f->disks[1], f->disks[0])) {
			memset(f->disks[1], 0, PC_PATH);
		}
		f->boots = 1;
	}
	if (!pc->program[0] && f->disks[0][0] && !f->folder[0] && isForDos(pc)) {
		chooseOnFloppy(pc);
	}
	f->boots |= !pc->program[0] && f->disks[0][0] && !f->folder[0];
	// A hard disk with its own DOS is the whole game's PC. A zip's own starter knows better, and so does the player
	for (int n = 0; n < pcDiskCount(pc) && !f->hard[0]; n++) {
		if (pcDiskInfo(pc, n, &info) && pcIsHardDisk(pc, n)) {
			pcHardInsert(pc, info.path);
			if (!pcHardStarts(pc)) {
				pcHardInsert(pc, NULL);
			}
		}
	}
	const char* const slash = strrchr(pc->program, '\\');
	bool const starter = !strcmp(slash ? slash + 1 : pc->program, "RUN.BAT");
	if (pcIsHardDisk(pc, pcDiskFind(pc, pc->program))) {
		pcHardInsert(pc, pc->program);
		f->boots = 2;
	} else if (f->hard[0] && !starter && !pc->content.program) {
		f->boots = 2;
	}
	f->changed[0] = f->changed[1] = 0;
}

void pcFloppyLoaded(struct Pc* pc) {
	struct PcFloppies* const f = &pc->m.floppies;
	f->disks[0][PC_PATH - 1] = f->disks[1][PC_PATH - 1] = 0;
	f->changed[0] = f->changed[0] != 0;
	f->changed[1] = f->changed[1] != 0;
	f->boots = f->boots > 2 ? 0 : f->boots;
	f->hard[PC_PATH - 1] = 0;
	if (!f->heads || !f->sectors || f->sectors > 63 || !f->cylinders || f->cylinders > 1024) {
		pcHardInsert(pc, NULL);
		f->boots = f->boots == 2 ? 0 : f->boots;
	}
	f->folder[0] = f->folder[0] != 0;
	f->folder[1] = f->folder[1] != 0;
	pc->fat[0].known = pc->fat[1].known = 0;
	memset(f->reserved, 0, sizeof(f->reserved));
}

// --- INT 13h

enum { E_FUNCTION = 1, E_SECTOR = 4, E_CHANGED = 6, E_READ_ONLY = 3, E_NOT_READY = 0x80 };

enum { HARD = 0x80 };                // its number for INT 13h

static int fileOf(const struct Pc* pc, unsigned drive, struct Shape* shape) {
	struct PcInfo info;
	if (drive == HARD && pc->m.floppies.hard[0]) {
		*shape = (struct Shape) { pc->m.floppies.cylinders, pc->m.floppies.heads, pc->m.floppies.sectors, 0 };
		return pcDiskFind(pc, pc->m.floppies.hard);
	}
	int const file = drive < 2 && pc->m.floppies.disks[drive][0] && !pc->m.floppies.folder[drive] ? pcDiskFind(pc, pc->m.floppies.disks[drive]) : -1;
	return pcDiskInfo(pc, file, &info) && shapeOf(info.size, shape) ? file : -1;
}

// Whether the disk in A only says that it can't start a PC: its first sector looks for DOS's files by their names, and they aren't there
static bool isForDos(struct Pc* pc) {
	static char const names[2][12] = { "IO      SYS", "IBMBIO  COM" };
	static char const* const paths[2] = { "A:\\IO.SYS", "A:\\IBMBIO.COM" };
	struct Shape s;
	uint8_t first[512];
	int const file = fileOf(pc, 0, &s);
	if (file < 0 || pcDiskRead(pc, file, 0, first, sizeof(first)) < sizeof(first) || !pcFat(pc, 0)) {
		return false;
	}
	bool looks = false;
	for (unsigned which = 0; which < 2; which++) {
		for (unsigned n = 0; n + 11 <= sizeof(first); n++) {
			if (!strncasecmp((const char*) first + n, names[which], 11)) {   // (small letters in PC-DOS 2.0's)
				looks = true;
				if (pcFatFind(pc, paths[which]) >= 0) {
					return false;
				}
			}
		}
	}
	return looks;
}
// The likeliest program on it becomes the game's
static void chooseOnFloppy(struct Pc* pc) {
	struct PcFat const* const f = pcFat(pc, 0);
	int most = 0;
	for (unsigned n = 0; f && n < f->count; n++) {
		int const value = f->files[n].attributes & PC_DIRECTORY ? 0 : pcDiskRank(pc, f->files[n].path);
		if (value > most) {
			most = value;
			memcpy(pc->program, f->files[n].path, sizeof(pc->program));
		}
	}
}

uint32_t pcFloppySize(const struct Pc* pc, unsigned drive) {
	struct Shape s;
	return fileOf(pc, drive, &s) < 0 ? 0 : (uint32_t) s.cylinders * s.heads * s.sectors * 512;
}

bool pcFloppySector(struct Pc* pc, unsigned drive, uint32_t sector, uint8_t data[512], bool write) {
	struct Shape s;
	int file = fileOf(pc, drive, &s);
	if (file < 0 || sector >= (uint32_t) s.cylinders * s.heads * s.sectors) {
		return false;
	}
	if (!write) {
		return pcDiskRead(pc, file, sector * 512, data, 512) == 512;
	}
	file = pcDiskChange(pc, file);
	return file >= 0 && pcDiskWrite(pc, file, sector * 512, data, 512) == 512;
}

// Reads, writes or looks at AL sectors, on to the next head when they go past a track's end: how many it did
static uint8_t transfer(struct Pc* pc, uint8_t* did) {
	struct Shape s;
	uint8_t data[512];
	int file = fileOf(pc, DL, &s);
	*did = 0;
	if (file < 0) {
		return E_NOT_READY;
	}
	bool const hard = DL == HARD;
	unsigned const cylinder = CH | (hard ? (CL & 0xc0u) << 2 : 0), sector = CL & 63;
	if (cylinder >= s.cylinders || DH >= s.heads || !sector || sector > s.sectors) {
		return E_SECTOR;
	}
	uint32_t const first = (cylinder * s.heads + DH) * (uint32_t) s.sectors + sector - 1, end = (hard ? s.cylinders : cylinder + 1u) * s.heads * s.sectors;
	for (; *did < AL; (*did)++) {
		uint32_t const n = first + *did, to = BX + *did * 512u;
		uint16_t const segment = (uint16_t) (SEG(X86_ES) + (to >> 16 << 12));
		if (n >= end) {
			return E_SECTOR;
		}
		if (AH == 3) {
			for (unsigned i = 0; i < 512; i++) {
				data[i] = get8(pc, segment, to + i);
			}
			file = pcDiskChange(pc, file);
			if (file < 0 || pcDiskWrite(pc, file, n * 512, data, 512) < 512) {
				return E_READ_ONLY;
			}
		} else if (AH == 2) {
			pcDiskRead(pc, file, n * 512, data, 512);
			for (unsigned i = 0; i < 512; i++) {
				put8(pc, segment, to + i, data[i]);
			}
		}
	}
	return 0;
}

static void hardService(struct Pc* pc) {
	struct Shape s;
	uint8_t status = 0, did = 0;
	int const file = fileOf(pc, DL, &s);
	if (AH == 0x01) {
		AH = bda8(pc, 0x74);
		setFlag(pc, X86_CF, AH != 0);
		return;
	}
	if (AH == 0x15) {
		uint32_t const size = file < 0 ? 0 : (uint32_t) s.cylinders * s.heads * s.sectors;
		AH = file < 0 ? 0 : 3;
		CX = (uint16_t) (size >> 16);
		DX = (uint16_t) size;
		setFlag(pc, X86_CF, false);
		return;
	}
	if (file < 0) {
		status = AH == 8 ? 7 : E_FUNCTION;
		if (AH == 8) {
			CX = DX = 0;
		}
	} else {
		switch (AH) {
		case 0x02: case 0x03: case 0x04:
			status = transfer(pc, &did);
			AL = did;
			break;
		case 0x08:
			CH = (uint8_t) (s.cylinders - 1);
			CL = (uint8_t) (s.sectors | ((s.cylinders - 1) >> 2 & 0xc0));
			DH = (uint8_t) (s.heads - 1);
			DL = 1;
			AL = 0;
			break;
		case 0x0c:
			status = (CH | (CL & 0xc0u) << 2) >= s.cylinders || DH >= s.heads ? 0x40 : 0;
			break;
		// (A track formatted keeps its sectors here)
		case 0x00: case 0x05: case 0x09: case 0x0d: case 0x10: case 0x11: case 0x14: break;
		default: status = E_FUNCTION; break;
		}
	}
	AH = status;
	setBda8(pc, 0x74, status);
	setFlag(pc, X86_CF, status != 0);
}

void pcHardStart(struct Pc* pc) {
	struct PcFloppies const* const f = &pc->m.floppies;
	setBda8(pc, 0x75, f->hard[0] != 0);
	if (f->hard[0]) {
		// What the AT's table of drives says of this one
		uint32_t const at = PC_HARD_TABLE;
		for (unsigned n = 0; n < 16; n++) {
			put8(pc, 0, at + n, 0);
		}
		put16(pc, 0, at, f->cylinders);
		put8(pc, 0, at + 2, f->heads);
		put16(pc, 0, at + 5, 0xffff);    // no cylinder needs its writes compensated
		put8(pc, 0, at + 8, f->heads > 8 ? 8 : 0);
		put16(pc, 0, at + 12, f->cylinders);
		put8(pc, 0, at + 14, f->sectors);
		put16(pc, 0, 0x41 * 4, PC_HARD_TABLE);
		put16(pc, 0, 0x41 * 4 + 2, 0);
	}
}

void pcFloppyService(struct Pc* pc) {
	if (DL >= HARD) {
		hardService(pc);
		return;
	}
	struct PcFloppies* const f = &pc->m.floppies;
	struct Shape s = { 40, 2, 9, 1 };
	if ((AH == 3 || AH == 5) && DL < 2) {
		pc->fat[DL].known = 0;       // (DOS's files can be others after this)
	}
	uint8_t status = 0, did = 0;
	switch (AH) {
	case 0x00: status = 0; break;
	case 0x01:
		AH = bda8(pc, 0x41);
		setFlag(pc, X86_CF, AH != 0);
		return;
	case 0x02: case 0x03: case 0x04:
		// (An AT's drive has a line for the disk having been changed, which the next access finds)
		if (DL < 2 && f->changed[DL] && pc->m.processor != PC_8088) {
			f->changed[DL] = 0;
			AL = 0;
			status = E_CHANGED;
			break;
		}
		status = transfer(pc, &did);
		AL = did;
		break;
	case 0x05: {
		// A track formatted: its sectors are filled
		uint8_t data[512];
		int file = fileOf(pc, DL, &s);
		memset(data, 0xf6, sizeof(data));
		status = file < 0 ? E_NOT_READY : CH >= s.cylinders || DH >= s.heads ? E_SECTOR : 0;
		file = status ? -1 : pcDiskChange(pc, file);
		for (unsigned n = 0; n < s.sectors && !status; n++) {
			status = file < 0 || pcDiskWrite(pc, file, (((uint32_t) CH * s.heads + DH) * s.sectors + n) * 512, data, 512) < 512 ? E_READ_ONLY : 0;
		}
		break;
	}
	case 0x08:
		if (pc->m.processor == PC_8088) {
			status = E_FUNCTION;
			break;
		}
		if (DL < 2) {
			fileOf(pc, DL, &s);
			BL = s.type;
			CH = (uint8_t) (s.cylinders - 1);
			CL = s.sectors;
			DH = (uint8_t) (s.heads - 1);
			BH = AL = 0;
		} else {
			BX = CX = 0;
			DH = 0;
		}
		DL = 2;
		setSegment(pc, X86_ES, get16(pc, 0, 0x1e * 4 + 2));
		DI = get16(pc, 0, 0x1e * 4);
		break;
	case 0x15:
		if (pc->m.processor == PC_8088) {
			status = E_FUNCTION;
			break;
		}
		AH = DL < 2 ? 2 : 0;
		setBda8(pc, 0x41, 0);
		setFlag(pc, X86_CF, false);
		return;
	case 0x16:
		status = pc->m.processor == PC_8088 ? E_FUNCTION : DL >= 2 || fileOf(pc, DL, &s) < 0 ? E_NOT_READY : f->changed[DL] ? E_CHANGED : 0;
		if (DL < 2) {
			f->changed[DL] = 0;
		}
		break;
	case 0x17: case 0x18: status = fileOf(pc, DL, &s) < 0 ? E_NOT_READY : 0; break;
	default: status = E_FUNCTION; break;
	}
	AH = status;
	setBda8(pc, 0x41, status);
	setFlag(pc, X86_CF, status != 0);
}

// The first sector of the disk in A, or of the hard disk, in place of DOS: false if there is none
bool pcFloppyBoot(struct Pc* pc) {
	struct Shape s;
	uint8_t data[512];
	unsigned const drive = pc->m.floppies.boots == 2 ? HARD : 0;
	int const file = fileOf(pc, drive, &s);
	if (file < 0 || pcDiskRead(pc, file, 0, data, sizeof(data)) < sizeof(data)) {
		return false;
	}
	for (unsigned n = 0; n < sizeof(data); n++) {
		put8(pc, 0, 0x7c00 + n, data[n]);
	}
	setBda16(pc, 0x10, bda16(pc, 0x10) | 0x41);   // (a system of the player's has both drives, with a disk in them or not)
	setSegment(pc, X86_ES, 0);
	setSegment(pc, X86_SS, 0);
	setSegment(pc, X86_DS, 0);
	memset(pc->m.cpu.r, 0, sizeof(pc->m.cpu.r));
	DL = (uint8_t) drive;
	SP = 0x7c00;
	push16(pc, X86_IF | 0xf002);        // (the service ends with an IRET)
	push16(pc, 0);
	push16(pc, 0x7c00);
	return true;
}

void pcFloppyRom(uint8_t* rom) {
	// The drive's times, a sector's size, the last one's number and the gaps between
	static uint8_t const table[] = { 0xcf, 0x02, 0x25, 0x02, 0x09, 0x2a, 0xff, 0x50, 0xf6, 0x19, 0x04 };
	memcpy(rom + PC_FLOPPY_TABLE, table, sizeof(table));
}
