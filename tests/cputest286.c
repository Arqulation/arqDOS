/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// cputest286 [-t] <file.MOO.gz>...: the 80286 in real mode against SingleStepTests' measured chip: registers, flags and memory after
// each instruction and the HLT after it. A test fails when anything differs; those that differ only in flags the set
// says are undefined are counted apart. -t: how our clocks compare too, by instruction.
// The set is github.com/SingleStepTests/80286 (v1_real_mode); the files' format is github.com/dbalsom/moo.

#include "x86.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static struct X86 cpu;
static uint8_t memory[1 << 24];
static uint32_t written[1 << 16];
static unsigned writes, clocks, left;

static void put(uint32_t at, uint8_t data) {
	memory[at & 0xffffff] = data;
	if (writes < sizeof(written) / sizeof(*written)) {
		written[writes++] = at & 0xffffff;
	}
}

#define x86 cpu
#define X86P_READ8(at) memory[(at) & 0xffffff]
#define X86P_READ16(at) (memory[(at) & 0xffffff] | memory[((at) + 1) & 0xffffff] << 8)
#define X86P_WRITE8(at, data) put(at, data)
#define X86P_WRITE16(at, data) (put(at, (uint8_t) (data)), put((at) + 1, (uint8_t) ((data) >> 8)))
#define X86P_IN8(port) ((void) (port), 0xff)
#define X86P_IN16(port) ((void) (port), 0xffff)
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) (clocks += (n))
#define X86P_MORE (!cpu.halted && left && left--)
#define X86P_DOZE() (left = 0)
#define X86P_ACKNOWLEDGE() 0xff
#include "x86p.inc"

enum { REGS = 14 };
static const char* const names[REGS] = { "ax", "bx", "cx", "dx", "cs", "ss", "ds", "es", "sp", "bp", "si", "di", "ip", "flags" };
static const uint8_t general[4] = { X86_AX, X86_BX, X86_CX, X86_DX }, segments[4] = { X86_CS, X86_SS, X86_DS, X86_ES };

static uint32_t get(int n) {
	return n < 4 ? cpu.r[general[n]] : n < 8 ? cpu.s[segments[n - 4]] : n < 12 ? cpu.r[X86_SP + n - 8] : n == 12 ? cpu.ip : cpu.flags;
}
static void set(int n, uint16_t v) {
	if (n < 4) {
		cpu.r[general[n]] = v;
	} else if (n < 8) {
		x86pSegment_(segments[n - 4], v);
	} else if (n < 12) {
		cpu.r[X86_SP + n - 8] = v;
	} else {
		*(n == 12 ? &cpu.ip : &cpu.flags) = v;
	}
}

static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }

static const uint8_t* chunk(const uint8_t* p, const uint8_t* end, const char* kind, uint32_t* size) {
	while (end - p >= 8) {
		uint32_t const length = u32(p + 4);
		if (length > (size_t) (end - p) - 8) {
			break;
		}
		if (!memcmp(p, kind, 4)) {
			*size = length;
			return p + 8;
		}
		p += 8 + length;
	}
	return NULL;
}

static void registers(const uint8_t* p, uint16_t* out) {
	unsigned const mask = p[0] | p[1] << 8;
	p += 2;
	for (int n = 0; n < REGS; n++) {
		if (mask >> n & 1) {
			out[n] = (uint16_t) (p[0] | p[1] << 8);
			p += 2;
		}
	}
}

// The flags the set's metadata.json says are defined after an instruction
static uint16_t defined(const char* name) {
	unsigned const op = (unsigned) strtoul(name, NULL, 16), sub = name[2] == '.' ? (unsigned) (name[3] - '0') : 0;
	if ((op < 0x40 && (op & 7) < 6 && (op >> 3 == 1 || op >> 3 == 4 || op >> 3 == 6)) || (op >= 0x80 && op < 0x84 && (sub == 1 || sub == 4 || sub == 6)) ||
			op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9 || ((op == 0xf6 || op == 0xf7) && sub < 2)) {
		return 65519;
	}
	switch (op) {
	case 0x27: case 0x2f: return 63487;
	case 0x37: case 0x3f: return 63291;
	case 0x69: case 0x6b: return 65323;
	case 0xc0: case 0xd0: case 0xd1: return sub > 3 ? op == 0xc0 ? 63471 : 65519 : op == 0xc0 ? 63487 : 65535;
	case 0xc1: case 0xd2: case 0xd3: return sub > 3 ? op == 0xc1 ? 63471 : 63470 : 63487;
	case 0xd4: case 0xd5: return 63470;
	case 0xf6: case 0xf7: return sub > 5 ? 63274 : sub > 3 ? 65323 : 65535;
	default: return 65535;
	}
}

static unsigned long tests, failed, undefined;
static bool timing;

static void run(const char* path) {
	gzFile const f = gzopen(path, "rb");
	size_t room = 1 << 24, size = 0;
	uint8_t* data = malloc(room);
	int got;
	while (f && data && (got = gzread(f, data + size, 1 << 20)) > 0) {
		size += (size_t) got;
		if (room - size < 1 << 20) {
			data = realloc(data, room *= 2);
		}
	}
	if (f) {
		gzclose(f);
	}
	const char* const name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	uint16_t const flagMask = defined(name);
	unsigned long count = 0, bad = 0, soft = 0;
	long sum = 0, most = -1000, least = 1000;
	const uint8_t* const end = data + size;
	uint32_t n = 0;
	for (const uint8_t* p = data; data && end - p >= 8; p += 8 + n) {
		n = u32(p + 4);
		if (n > (size_t) (end - p) - 8) {
			break;
		}
		if (memcmp(p, "TEST", 4)) {
			continue;
		}
		const uint8_t* const t = p + 12, * const e = p + 8 + n;
		uint32_t initSize = 0, finaSize = 0, z = 0, textSize = 0;
		const uint8_t* const init = chunk(t, e, "INIT", &initSize), * const fina = chunk(t, e, "FINA", &finaSize), * const text = chunk(t, e, "NAME", &textSize);
		const uint8_t* const ram = init ? chunk(init, init + initSize, "RAM ", &z) : NULL, * const now = fina ? chunk(fina, fina + finaSize, "RAM ", &z) : NULL;
		const uint8_t* const regs = init ? chunk(init, init + initSize, "REGS", &z) : NULL, * const after = fina ? chunk(fina, fina + finaSize, "REGS", &z) : NULL;
		const uint8_t* const trouble = chunk(t, e, "EXCP", &z), * const cycles = chunk(t, e, "CYCL", &z);
		if (!ram || !regs || !after) {
			printf("%s: a test without its parts\n", name);
			failed++;
			break;
		}
		uint16_t want[REGS] = { 0 };
		registers(regs, want);
		cpu = (struct X86) { .idtLimit = 0x3ff };
		for (int i = 0; i < REGS; i++) {
			set(i, want[i]);
		}
		registers(after, want);
		for (uint32_t i = 0; i < u32(ram); i++) {
			memory[u32(ram + 4 + i * 5) & 0xffffff] = ram[8 + i * 5];
		}
		writes = clocks = 0;
		left = 200;
		x86pRun();
		char why[512] = "";
		size_t w = 0;
		bool hard = false, any = false;
		#define WHY(...) (w += w < sizeof(why) ? (size_t) snprintf(why + w, sizeof(why) - w, __VA_ARGS__) : 0)
		for (int i = 0; i < REGS; i++) {
			if (get(i) != want[i]) {
				any = true;
				hard = hard || ((get(i) ^ want[i]) & (i == REGS - 1 ? flagMask : 0xffff));
				WHY(" %s %04x not %04x", names[i], get(i), want[i]);
			}
		}
		// (The flags a fault pushed are masked too)
		uint32_t const flagsAt = trouble ? u32(trouble + 1) : 0xffffffff;
		for (uint32_t i = 0; now && i < u32(now); i++) {
			uint32_t const at = u32(now + 4 + i * 5) & 0xffffff;
			uint8_t const mask = at == flagsAt ? (uint8_t) flagMask : at == flagsAt + 1 ? (uint8_t) (flagMask >> 8) : 0xff;
			if (memory[at] != now[8 + i * 5]) {
				any = true;
				hard = hard || ((memory[at] ^ now[8 + i * 5]) & mask);
				WHY(" [%06x] %02x not %02x", at, memory[at], now[8 + i * 5]);
			}
		}
		for (unsigned i = 0; i < writes; i++) {
			bool known = false;
			for (uint32_t k = 0; now && k < u32(now) && !known; k++) {
				known = (u32(now + 4 + k * 5) & 0xffffff) == written[i];
			}
			for (uint32_t k = 0; k < u32(ram) && !known; k++) {
				known = (u32(ram + 4 + k * 5) & 0xffffff) == written[i] && ram[8 + k * 5] == memory[written[i]];
			}
			if (!known) {
				any = hard = true;
				WHY(" wrote [%06x]", written[i]);
			}
		}
		if (!cpu.halted) {
			any = hard = true;
			WHY(" not halted");
		}
		count++;
		if (cycles) {
			long const off = (long) clocks - (long) u32(cycles);
			sum += off;
			most = off > most ? off : most;
			least = off < least ? off : least;
		}
		if (any) {
			if ((hard ? bad : soft) < 2) {
				printf("%s #%u %.*s%s:%s%s\n", name, u32(p + 8), text ? (int) textSize - 4 : 0, text ? (const char*) text + 4 : "",
					trouble ? " (faults)" : "", hard ? "" : " (undefined)", why);
			}
			hard ? bad++ : soft++;
		}
		for (uint32_t i = 0; i < u32(ram); i++) {
			memory[u32(ram + 4 + i * 5) & 0xffffff] = 0;
		}
		for (unsigned i = 0; i < writes; i++) {
			memory[written[i]] = 0;
		}
	}
	if (bad || soft || !count) {
		printf("%s: %lu of %lu failed, %lu more differ where undefined\n", name, bad, count, soft);
	}
	if (timing && count) {
		printf("%s: our clocks less the recording's: %.1f, %ld to %ld\n", name, (double) sum / (double) count, least, most);
	}
	tests += count;
	failed += bad + !count;
	undefined += soft;
	free(data);
}

int main(int argc, char** argv) {
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t")) {
			timing = true;
			continue;
		}
		run(argv[i]);
	}
	printf("%lu tests, %lu failed, %lu more differ where undefined\n", tests, failed, undefined);
	return failed || !tests;
}
