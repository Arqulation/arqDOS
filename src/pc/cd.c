/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The disc's directories by ISO 9660, or the High Sierra format before it; MSCDEX's calls and the driver's requests as Ralf Brown's
// Interrupt List has them (INT 2F/AX=15xxh and AX=0802h, INT 21/AX=4402h and 4403h).

#include "service.h"

#include <disc.h>
#include <math.h>
#include <string.h>

enum { D = 3, SECTOR = 2048, RAW = 2352, FRAMES = RAW / 4, HEADER_AT = 0x1020 };
enum { E_UNIT = 1, E_NOT_READY, E_COMMAND, E_NO_SECTOR = 8, E_READ = 11 };

static struct Disc* disc(const struct Pc* pc) { return pc->m.cd.disc ? pc->discs[pc->m.cd.disc - 1] : NULL; }

// --- Sectors

static const uint8_t* rawSector(struct Pc* pc, int32_t sector) {
	struct PcCdKept* const k = &pc->cdKept[sector & 3];
	if (k->disc != pc->m.cd.disc || k->sector != sector) {
		k->disc = pc->m.cd.disc;
		k->sector = sector;
		discReadRaw(disc(pc), sector, k->data);
	}
	return k->data;
}

static bool isData(const struct Pc* pc, uint32_t sector) {
	int const track = tocFindTrackByLba(&pc->toc, sector);
	return track && pc->toc.tracks[track].control & SUBQ_CTRLF_DATA;
}

uint32_t pcCdSectors(const struct Pc* pc) { return pc->m.cd.disc ? pc->toc.tracks[100].lba : 0; }

bool pcCdRead(struct Pc* pc, uint32_t sector, uint32_t at, void* to, uint32_t size) {
	bool good = true;
	sector += at / SECTOR;
	at %= SECTOR;
	for (uint32_t done = 0, some; done < size; done += some, at = 0, sector++) {
		some = SECTOR - at < size - done ? SECTOR - at : size - done;
		if (sector < pcCdSectors(pc) && isData(pc, sector)) {
			const uint8_t* const raw = rawSector(pc, (int32_t) sector);
			memcpy((uint8_t*) to + done, raw + (raw[15] == 2 ? 24 : 16) + at, some);
			pc->m.cd.head = (int32_t) sector;
		} else {
			memset((uint8_t*) to + done, 0, some);
			good = false;
		}
	}
	return good;
}

// --- Its files

static uint32_t le32(const uint8_t* b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t) b[3] << 24; }

// The volume's descriptor: its format, 1 ISO 9660, 0 High Sierra, or -1 for neither
static int volume(struct Pc* pc, uint8_t out[SECTOR]) {
	for (uint32_t n = 16; n < 32; n++) {
		if (!pcCdRead(pc, n, 0, out, SECTOR)) {
			break;
		}
		if (!memcmp(out + 1, "CD001", 5) && out[0] == 1) {
			return 1;
		}
		if (!memcmp(out + 9, "CDROM", 5) && out[8] == 1) {
			return 0;
		}
	}
	return -1;
}

// A field of names as a string without the spaces after it
static void field(const uint8_t* from, unsigned length, char* out) {
	memcpy(out, from, length);
	out[length] = 0;
	while (length && (out[length - 1] == ' ' || !out[length - 1])) {
		out[--length] = 0;
	}
}

void pcCdLabel(struct Pc* pc, char name[13]) {
	uint8_t v[SECTOR];
	char label[33] = "";
	int const kind = volume(pc, v);
	if (kind >= 0) {
		field(v + (kind ? 40 : 48), 32, label);
	}
	size_t const length = strlen(label) < 11 ? strlen(label) : 11, first = length < 8 ? length : 8;
	memset(name, 0, 13);
	memcpy(name, label, first);
	if (length > 8) {
		name[8] = '.';
		memcpy(name + 9, label + 8, length - 8);
	}
}

// What one directory has, behind the files already there: from its number among them on
static bool directory(struct Pc* pc, const char* path, uint32_t sector, uint32_t size, int kind) {
	unsigned const first = pc->givenCount;
	uint32_t const bytes = size < 4 << 20 ? size : 4 << 20;
	uint8_t data[SECTOR];
	for (uint32_t at = 0; at < bytes; ) {
		if (at % SECTOR == 0 && !pcCdRead(pc, sector + at / SECTOR, 0, data, SECTOR)) {
			break;
		}
		const uint8_t* const e = data + at % SECTOR;
		uint8_t const length = e[0], most = length > 33 ? (uint8_t) (length - 33) : 0, letters = e[32] < most ? e[32] : most;
		if (!most || at % SECTOR + length > SECTOR) {
			at = (at / SECTOR + 1) * SECTOR;   // (an entry doesn't go over a sector's end)
			continue;
		}
		at += length;
		uint8_t const flags = e[kind ? 25 : 24];
		char name[256];
		field(e + 33, letters, name);
		name[strcspn(name, ";")] = 0;
		if (!letters || e[33] < 2 || flags & 4 || !name[0]) {
			continue;                // (the directory itself, the one it's in, or a part of another file)
		}
		if (!pcDiskGiveCd(pc, path, name, first, (struct PcGiven) {
			.size = le32(e + 10) < INT32_MAX ? le32(e + 10) : INT32_MAX, .file = le32(e + 2) + e[1],
			.date = (uint16_t) ((e[18] > 80 ? e[18] - 80 : 0) << 9 | (e[19] & 15) << 5 | (e[20] & 31)),
			.time = (uint16_t) ((e[21] & 31) << 11 | (e[22] & 63) << 5 | (e[23] & 63) / 2),
			.attributes = (uint8_t) (1 | (flags & 1 ? 2 : 0) | (flags & 2 ? PC_DIRECTORY : 0)),
		})) {
			return false;
		}
	}
	return true;
}

static bool readFiles(struct Pc* pc) {
	uint8_t v[SECTOR];
	int32_t const head = pc->m.cd.head;
	int const kind = disc(pc) ? volume(pc, v) : -1;
	bool good = true;
	pc->givenCount = pc->givenOwn;
	if (kind >= 0) {
		const uint8_t* const root = v + (kind ? 156 : 180);
		good = directory(pc, "D:", le32(root + 2) + root[1], le32(root + 10), kind);
		for (unsigned n = pc->givenOwn; n < pc->givenCount && good; n++) {
			struct PcGiven const g = pc->given[n];
			good = !(g.attributes & PC_DIRECTORY) || directory(pc, g.path, g.file, g.size, kind);
		}
	}
	pc->m.cd.head = head;
	return good;
}

static bool putIn(struct Pc* pc) {
	memset(&pc->toc, 0, sizeof(pc->toc));
	if (disc(pc)) {
		discToc(disc(pc), &pc->toc);
	}
	for (unsigned n = 0; n < 4; n++) {
		pc->cdKept[n].disc = 0;
	}
	pc->cdFiles = pc->m.cd.disc;
	return readFiles(pc);
}

bool pcCdGive(struct Pc* pc, struct Disc* const* discs, unsigned count) {
	pc->discs = discs;
	pc->discCount = count < 255 ? count : 255;
	pc->discNow = count != 0;
	pc->m.cd.disc = pc->discNow;
	if (!putIn(pc)) {
		pcCdForget(pc);
		return false;
	}
	pcDiskChoose(pc);
	return true;
}

void pcCdForget(struct Pc* pc) {
	pc->discs = NULL;
	pc->discCount = 0;
	pc->discNow = pc->m.cd.disc = pc->cdFiles = 0;
	pc->givenCount = pc->givenOwn;
	memset(&pc->toc, 0, sizeof(pc->toc));
}

void pcCdInsert(struct Pc* pc, unsigned n) {
	struct PcCd* const cd = &pc->m.cd;
	n = n <= pc->discCount ? n : 0;
	pc->discNow = (uint8_t) n;
	if (n == cd->disc) {
		return;
	}
	cd->disc = (uint8_t) n;
	cd->changed = 1;
	cd->playing = cd->paused = 0;
	cd->head = 0;
	pcDosNewCd(pc);
	putIn(pc);
}

// --- Music: the disc's 44100 samples a second for the output's 48000

static int16_t const* phases(void) {
	// A low-pass filter of 16 samples for each of the 160 places between two
	static int16_t table[160][16];
	if (!table[0][7]) {
		for (unsigned p = 0; p < 160; p++) {
			double sum = 0, at[16];
			for (int n = 0; n < 16; n++) {
				double const x = n - 7 - p / 160.0, y = 3.14159265358979323846 * x;
				at[n] = (fabs(x) < 1e-9 ? 1 : sin(y * 0.95) / y) * (0.5 + 0.5 * cos(y / 8.5));
				sum += at[n];
			}
			for (int n = 0; n < 16; n++) {
				table[p][n] = (int16_t) lrint(at[n] / sum * 16384);
			}
		}
	}
	return table[0];
}

// The output's samples up to a clock: 48000 to 315000000 / 22 are 44 to 13125
static uint64_t outputBy(uint64_t clock) { return clock / 13125 * 44 + clock % 13125 * 44 / 13125; }

// How many of the disc's samples past the start it is
static uint64_t played(const struct PcCd* cd, uint64_t output) {
	return cd->from + (cd->playing && output > cd->since ? (output - cd->since) * 147 / 160 : 0);
}
static int32_t musicAt(struct Pc* pc) {
	struct PcCd* const cd = &pc->m.cd;
	uint64_t const at = played(cd, outputBy(pc->m.clock)) / FRAMES;
	if (cd->playing && at >= (uint64_t) (cd->end - cd->start)) {
		cd->playing = 0;
		cd->head = cd->end;
	}
	return cd->playing || cd->paused ? cd->start + (int32_t) at : cd->head;
}

void pcCdMix(struct Pc* pc) {
	struct PcCd* const cd = &pc->m.cd;
	if (!cd->playing || !disc(pc)) {
		return;
	}
	int16_t const* const table = phases();
	uint64_t const last = outputBy(pc->m.clock), all = (uint64_t) (cd->end - cd->start) * FRAMES;
	uint64_t const first = last - (pc->soundCount < last ? pc->soundCount : last);
	for (unsigned n = 0; n < pc->soundCount; n++) {
		if (first + n < cd->since) {
			continue;
		}
		uint64_t const steps = (first + n - cd->since) * 147, whole = cd->from + steps / 160;
		int16_t const* const f = table + steps % 160 * 16;
		if (whole >= all) {
			break;
		}
		int64_t sum[2] = { 0 };
		for (unsigned i = 0; i < 16; i++) {
			int64_t const at = (int64_t) whole + i - 7;
			int32_t const sector = cd->start + (int32_t) (at / FRAMES);
			if (at < 0 || at >= (int64_t) all || isData(pc, (uint32_t) sector)) {
				continue;
			}
			const uint8_t* const s = rawSector(pc, sector) + at % FRAMES * 4;
			for (unsigned side = 0; side < 2; side++) {
				unsigned const from = (cd->channels[side] & 1) * 2;
				sum[side] += f[i] * (int16_t) (s[from] | s[from + 1] << 8);
			}
		}
		for (unsigned side = 0; side < 2; side++) {
			// (Three quarters, so that a game's own sound has some room)
			int64_t const out = pc->sound[n * 2 + side] + sum[side] * cd->volumes[side] * 3 / (255 * 4 * 16384LL);
			pc->sound[n * 2 + side] = (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out);
		}
	}
	musicAt(pc);
}

// --- The driver's requests, whose header is at a segment and offset

static uint32_t get32(const struct Pc* pc, uint16_t segment, uint32_t at) {
	return get16(pc, segment, at) | (uint32_t) get16(pc, segment, at + 2) << 16;
}
static void put32(struct Pc* pc, uint16_t segment, uint32_t at, uint32_t data) {
	put16(pc, segment, at, (uint16_t) data);
	put16(pc, segment, at + 2, (uint16_t) (data >> 16));
}

// Addresses are sectors, or with red the time on the disc: the frame in the lowest byte, then the second and the minute
static uint32_t addressOf(int32_t sector, bool red) {
	uint8_t m, s, f;
	LBA_to_AMSF(sector, &m, &s, &f);
	return red ? f | s << 8 | (uint32_t) m << 16 : (uint32_t) sector;
}
static int32_t sectorOf(uint32_t address, bool red) {
	return red ? AMSF_to_LBA((uint8_t) (address >> 16), (uint8_t) (address >> 8), (uint8_t) address) : (int32_t) address;
}

static unsigned ask(struct Pc* pc, uint16_t es, uint16_t at) {
	struct PcCd* const cd = &pc->m.cd;
	struct Toc const* const toc = &pc->toc;
	uint8_t const what = get8(pc, es, at);
	int32_t const now = musicAt(pc);
	if (!disc(pc) && what != 0 && what != 4 && what != 6 && what != 7 && what != 9) {
		return E_NOT_READY;
	}
	switch (what) {
	case 0: put32(pc, es, at + 1u, (uint32_t) (PC_ROM >> 4) << 16 | HEADER_AT); break;
	case 1: put32(pc, es, at + 2u, addressOf(now, get8(pc, es, at + 1u))); break;
	case 4:
		for (unsigned n = 0; n < 4; n++) {
			put8(pc, es, at + 1 + n * 2, cd->channels[n]);
			put8(pc, es, at + 2 + n * 2, cd->volumes[n]);
		}
		break;
	case 6: put32(pc, es, at + 1u, 0x396 | (cd->playing ? 0x400 : 0) | (disc(pc) ? 0 : 0x800)); break;
	case 7: put16(pc, es, at + 2u, get8(pc, es, at + 1u) ? RAW : SECTOR); break;
	case 8: put32(pc, es, at + 1u, pcCdSectors(pc)); break;
	case 9:
		put8(pc, es, at + 1u, cd->changed ? 0xff : 1);
		cd->changed = 0;
		break;
	case 10:
		put8(pc, es, at + 1u, toc->first_track);
		put8(pc, es, at + 2u, toc->last_track);
		put32(pc, es, at + 3u, addressOf((int32_t) toc->tracks[100].lba, true));
		break;
	case 11: {
		uint8_t const track = get8(pc, es, at + 1u);
		if (track < toc->first_track || track > toc->last_track) {
			return E_NO_SECTOR;
		}
		put32(pc, es, at + 2u, addressOf((int32_t) toc->tracks[track].lba, true));
		put8(pc, es, at + 6u, (uint8_t) (toc->tracks[track].control << 4));
		break;
	}
	case 12: {
		int const track = tocFindTrackByLba(toc, (uint32_t) now);
		uint32_t const into = addressOf(now - (int32_t) toc->tracks[track].lba - 150, true), on = addressOf(now, true);
		put8(pc, es, at + 1u, (uint8_t) (toc->tracks[track].control << 4 | 1));
		put8(pc, es, at + 2u, (uint8_t) track);
		put8(pc, es, at + 3u, 1);
		put8(pc, es, at + 7u, 0);
		for (unsigned n = 0; n < 3; n++) {
			put8(pc, es, at + 4 + n, (uint8_t) (into >> (16 - n * 8)));
			put8(pc, es, at + 8 + n, (uint8_t) (on >> (16 - n * 8)));
		}
		break;
	}
	case 15:
		put16(pc, es, at + 1u, cd->paused);
		put32(pc, es, at + 3u, addressOf(cd->paused ? now : cd->start, true));
		put32(pc, es, at + 7u, addressOf(cd->end, true));
		break;
	default: return E_COMMAND;
	}
	return 0;
}

static unsigned tell(struct Pc* pc, uint16_t es, uint16_t at) {
	struct PcCd* const cd = &pc->m.cd;
	switch (get8(pc, es, at)) {
	case 0: case 2:
		cd->head = musicAt(pc);
		cd->playing = cd->paused = 0;
		break;
	case 1: case 5: break;
	case 3:
		for (unsigned n = 0; n < 4; n++) {
			cd->channels[n] = get8(pc, es, at + 1 + n * 2) & 3;
			cd->volumes[n] = get8(pc, es, at + 2 + n * 2);
		}
		break;
	default: return E_COMMAND;
	}
	return 0;
}

static unsigned readLong(struct Pc* pc, uint16_t es, uint16_t at) {
	uint8_t data[SECTOR];
	int32_t const sector = sectorOf(get32(pc, es, at + 0x14u), get8(pc, es, at + 0x0du) == 1);
	bool const raw = get8(pc, es, at + 0x18u) == 1;
	uint16_t const count = get16(pc, es, at + 0x12u), segment = get16(pc, es, at + 0x10u), size = raw ? RAW : SECTOR;
	uint32_t to = get16(pc, es, at + 0x0eu);
	for (unsigned n = 0; n < count; n++) {
		if (sector < 0 || (uint32_t) sector + n >= pcCdSectors(pc)) {
			return E_NO_SECTOR;
		}
		if (!raw && !pcCdRead(pc, (uint32_t) sector + n, 0, data, SECTOR)) {
			return E_READ;
		}
		const uint8_t* const from = raw ? rawSector(pc, sector + (int32_t) n) : data;
		pc->m.cd.head = sector + (int32_t) n;
		for (unsigned i = 0; i < size; i++, to++) {
			// (The address goes on into the next 64 KB)
			put8(pc, (uint16_t) (segment + (to >> 16 << 12)), to, from[i]);
		}
	}
	return 0;
}

static void request(struct Pc* pc, uint16_t es, uint16_t at) {
	struct PcCd* const cd = &pc->m.cd;
	unsigned error = 0;
	bool const red = get8(pc, es, at + 0x0du) == 1;
	uint8_t const command = get8(pc, es, at + 2u);
	musicAt(pc);
	if (command >= 0x80 && !disc(pc)) {
		error = E_NOT_READY;
	} else {
		switch (command) {
		case 0x03: error = ask(pc, get16(pc, es, at + 0x10u), get16(pc, es, at + 0x0eu)); break;
		case 0x0c: error = tell(pc, get16(pc, es, at + 0x10u), get16(pc, es, at + 0x0eu)); break;
		case 0x07: case 0x0b: case 0x0d: case 0x0e: case 0x82: break;
		case 0x80: error = readLong(pc, es, at); break;
		case 0x83:
			cd->head = sectorOf(get32(pc, es, at + 0x14u), red);
			cd->head = cd->head >= 0 && cd->head < (int32_t) pcCdSectors(pc) ? cd->head : 0;
			cd->playing = cd->paused = 0;
			break;
		case 0x84: {
			// (Reading data stops a real drive's music. This one goes on, as MSCDEX had much of what games read in its memory)
			int32_t const start = sectorOf(get32(pc, es, at + 0x0eu), red), most = (int32_t) pcCdSectors(pc);
			uint32_t const count = get32(pc, es, at + 0x12u);
			if (start < 0 || start >= most) {
				error = E_NO_SECTOR;
				break;
			}
			cd->start = start;
			cd->end = count < (uint32_t) (most - start) ? start + (int32_t) count : most;
			cd->from = 0;
			cd->since = outputBy(pc->m.clock);
			cd->playing = count != 0;
			cd->paused = 0;
			break;
		}
		case 0x85:
			if (cd->playing) {
				cd->from = (uint32_t) played(cd, outputBy(pc->m.clock));
				cd->playing = 0;
				cd->paused = 1;
			} else {
				cd->head = musicAt(pc);
				cd->paused = 0;
			}
			break;
		case 0x88:
			if (cd->paused) {
				cd->since = outputBy(pc->m.clock);
				cd->playing = 1;
				cd->paused = 0;
			}
			break;
		default: error = E_COMMAND; break;
		}
	}
	put16(pc, es, at + 3u, (uint16_t) (0x100 | (cd->playing ? 0x200 : 0) | (error ? 0x8000 | error : 0)));
}

void pcCdDriver(struct Pc* pc, bool strategy) {
	uint32_t* const at = &pc->m.cd.request;
	if (strategy) {
		*at = (uint32_t) SEG(X86_ES) << 16 | BX;
	} else {
		request(pc, (uint16_t) (*at >> 16), (uint16_t) *at);
	}
}

// INT 21h's functions 4402h and 4403h for the driver's device: false for what it doesn't know
bool pcCdControl(struct Pc* pc, bool out) { return !(out ? tell : ask)(pc, SEG(X86_DS), DX); }

void pcCdRom(uint8_t* rom) {
	static uint8_t const header[] = {
		0xff, 0xff, 0xff, 0xff, 0x00, 0xc8,
		(PC_SERVICES + PC_CD_STRATEGY * PC_SERVICE_SIZE) & 0xff, (PC_SERVICES + PC_CD_STRATEGY * PC_SERVICE_SIZE) >> 8,
		(PC_SERVICES + PC_CD_INTERRUPT * PC_SERVICE_SIZE) & 0xff, (PC_SERVICES + PC_CD_INTERRUPT * PC_SERVICE_SIZE) >> 8,
		'M', 'S', 'C', 'D', '0', '0', '1', ' ', 0, 0, D + 1, 1,
	};
	memcpy(rom + HEADER_AT, header, sizeof(header));
}

// --- INT 2Fh, function 15h

static uint16_t entry(struct Pc* pc) {
	char name[128] = "", path[PC_PATH], letters[132] = "D:";
	uint8_t v[SECTOR], e[256] = { 0 };
	struct PcInfo info;
	for (unsigned n = 0; n < sizeof(name) - 1 && (name[n] = (char) get8(pc, SEG(X86_ES), BX + n)); n++) {}
	strcpy(letters + 2, name[0] && name[1] == ':' ? name + 2 : name);
	int const file = pcWhole(pc, letters, path) ? -1 : pcDiskFind(pc, path), kind = volume(pc, v);
	if (kind < 0 || !pcDiskInfo(pc, file, &info)) {
		return 2;
	}
	// (Made anew from what is known of the file)
	uint32_t const sector = pc->given[file - PC_DISK_FILES].file, size = info.size;
	const char* const last = strrchr(path, '\\') + 1;
	uint8_t const letterCount = (uint8_t) strlen(last), folder = info.attributes & PC_DIRECTORY ? 2 : 0;
	uint8_t const when[7] = { (uint8_t) ((info.date >> 9) + 80), info.date >> 5 & 15, info.date & 31, (uint8_t) (info.time >> 11),
		info.time >> 5 & 63, (uint8_t) ((info.time & 31) * 2), 0 };
	unsigned length;
	if (CH & 1) {
		for (unsigned n = 0; n < 4; n++) {
			e[1 + n] = (uint8_t) (sector >> n * 8);
			e[7 + n] = (uint8_t) (size >> n * 8);
		}
		e[5] = SECTOR & 0xff;
		e[6] = SECTOR >> 8;
		memcpy(e + 0x0b, when, 7);
		e[0x12] = folder;
		e[0x15] = 1;
		e[0x17] = letterCount;
		memcpy(e + 0x18, last, letterCount);
		e[0x3e] = 1;
		length = 0x41;
	} else {
		length = (0x21u + letterCount + 1) & ~1u;
		e[0] = (uint8_t) length;
		for (unsigned n = 0; n < 4; n++) {
			e[2 + n] = e[9 - n] = (uint8_t) (sector >> n * 8);
			e[10 + n] = e[17 - n] = (uint8_t) (size >> n * 8);
		}
		memcpy(e + 0x12, when, 7);
		e[kind ? 0x19 : 0x18] = folder;
		e[0x1c] = e[0x1f] = 1;
		e[0x20] = letterCount;
		memcpy(e + 0x21, last, letterCount);
	}
	for (unsigned n = 0; n < length; n++) {
		put8(pc, SI, DI + n, e[n]);
	}
	AX = (uint16_t) kind;
	return 0;
}

bool pcCdMultiplex(struct Pc* pc) {
	uint8_t data[SECTOR];
	uint16_t error = 0;
	int kind;
	if (AH != 0x15 || !pc->discCount) {
		return false;
	}
	bool const other = CX != D;
	switch (AL) {
	case 0x00:
		if (!BX) {
			BX = 1;
			CX = D;
		}
		return true;
	case 0x01:
		put8(pc, SEG(X86_ES), BX, 0);
		put16(pc, SEG(X86_ES), BX + 1u, HEADER_AT);
		put16(pc, SEG(X86_ES), BX + 3u, PC_ROM >> 4);
		return true;
	case 0x0b:
		BX = 0xadad;
		AX = other ? 0 : 0x5ad8;
		return true;
	case 0x0c: BX = 0x0217; return true;   // 2.23
	case 0x0d: put8(pc, SEG(X86_ES), BX, D); return true;
	case 0x02: case 0x03: case 0x04: {
		static uint16_t const places[2][3] = { { 726, 758, 758 }, { 702, 739, 776 } };
		char name[38];
		kind = other ? -1 : volume(pc, data);
		error = other ? 15 : kind < 0 ? 21 : 0;
		if (!error) {
			field(data + places[kind][AL - 2], kind ? 37 : 32, name);
			for (unsigned n = 0; n < sizeof(name) && (!n || name[n - 1]); n++) {
				put8(pc, SEG(X86_ES), BX + n, (uint8_t) name[n]);
			}
		}
		break;
	}
	case 0x05:
		error = other ? 15 : !pcCdRead(pc, 16u + DX, 0, data, SECTOR) ? 21 : 0;
		for (unsigned n = 0; n < SECTOR && !error; n++) {
			put8(pc, SEG(X86_ES), BX + n, data[n]);
		}
		if (!error) {
			uint8_t const type = data[!memcmp(data + 9, "CDROM", 5) ? 8 : 0];
			AX = type == 1 || type == 0xff ? type : 0;
		}
		break;
	case 0x08:
		error = other ? 15 : 0;
		for (unsigned n = 0; n < DX && !error; n++) {
			error = pcCdRead(pc, ((uint32_t) SI << 16 | DI) + n, 0, data, SECTOR) ? 0 : 21;
			for (unsigned i = 0; i < SECTOR && !error; i++) {
				uint32_t const to = BX + n * SECTOR + i;
				put8(pc, (uint16_t) (SEG(X86_ES) + (to >> 16 << 12)), to, data[i]);
			}
		}
		break;
	case 0x0e:
		error = other ? 15 : BX > 1 ? 1 : 0;
		DX = !error && !BX ? 0x0100 : DX;
		break;
	case 0x0f: error = CL != D ? 15 : entry(pc); break;
	case 0x10:
		error = other ? 15 : 0;
		if (!error) {
			put8(pc, SEG(X86_ES), BX + 1u, 0);
			request(pc, SEG(X86_ES), BX);
		}
		break;
	default: error = 1; break;
	}
	AX = error ? error : AX;
	setFlag(pc, X86_CF, error != 0);
	return true;
}

// --- Its state

void pcCdPower(struct Pc* pc) {
	struct PcCd* const cd = &pc->m.cd;
	memset(cd, 0, sizeof(*cd));
	cd->disc = pc->discNow;
	for (uint8_t n = 0; n < 4; n++) {
		cd->channels[n] = n;
		cd->volumes[n] = 0xff;
	}
	if (cd->disc != pc->cdFiles) {
		putIn(pc);
	}
}

// (The frontend's list has the disc of a state too)
void pcCdLoaded(struct Pc* pc) {
	struct PcCd* const cd = &pc->m.cd;
	cd->disc = cd->disc <= pc->discCount ? cd->disc : 0;
	pc->discNow = cd->disc;
	if (cd->disc != pc->cdFiles) {
		putIn(pc);
	}
	int32_t const all = (int32_t) pcCdSectors(pc);
	uint64_t const now = outputBy(pc->m.clock);
	cd->start = cd->start >= 0 && cd->start < all ? cd->start : 0;
	cd->end = cd->end >= cd->start && cd->end <= all ? cd->end : cd->start;
	cd->head = cd->head >= 0 && cd->head <= all ? cd->head : 0;
	cd->playing = cd->playing && cd->disc;
	cd->paused = cd->paused && cd->disc && !cd->playing;
	cd->changed = cd->changed != 0;
	cd->since = cd->since <= now ? cd->since : now;
	for (unsigned n = 0; n < 4; n++) {
		cd->channels[n] &= 3;
	}
}
