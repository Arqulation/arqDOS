/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// cputest386 [-t] <file.MOO.gz>...: the 80386 in real mode against SingleStepTests' measured chip: registers, flags and memory after
// each instruction and the HLT after it. A test fails when anything differs; those that differ only in flags the set
// says are undefined are counted apart. -t: how our clocks compare too, by instruction.
// The set is github.com/SingleStepTests/80386 (v1_ex_real_mode); the files' format is github.com/dbalsom/moo.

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
#define X86P_READ16(at) ((uint32_t) (memory[(at) & 0xffffff] | memory[((at) + 1) & 0xffffff] << 8))
#define X86P_WRITE8(at, data) put(at, data)
#define X86P_WRITE16(at, data) (put(at, (uint8_t) (data)), put((at) + 1, (uint8_t) ((data) >> 8)))
#define X86P_READ32(at) (X86P_READ16(at) | (uint32_t) X86P_READ16((at) + 2) << 16)
#define X86P_WRITE32(at, data) (X86P_WRITE16(at, data), X86P_WRITE16((at) + 2, (data) >> 16))
#define X86P_IN8(port) ((void) (port), 0xff)
#define X86P_IN16(port) ((void) (port), 0xffff)
#define X86P_IN32(port) ((void) (port), 0xffffffff)
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) (clocks += (n))
#define X86P_MORE (!cpu.halted && left && left--)
#define X86P_DOZE() (left = 0)
#define X86P_ERROR() 0x75
#define X86P_ACKNOWLEDGE() 0xff
#include "x86p.inc"
#include "x86e.inc"

enum { REGS = 20, EFLAGS = 17 };
static const char* const names[REGS] = { "cr0", "cr3", "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp", "cs", "ds", "es", "fs", "gs", "ss",
	"eip", "eflags", "dr6", "dr7" };
static const uint8_t order[8] = { X86_AX, X86_BX, X86_CX, X86_DX, X86_SI, X86_DI, X86_BP, X86_SP };
static const uint8_t segments[6] = { X86_CS, X86_DS, X86_ES, X86_FS, X86_GS, X86_SS };

static uint32_t get(int n) {
	return n == 0 ? cpu.cr0 : n == 1 ? cpu.cr3 : n < 10 ? cpu.r[order[n - 2]] : n < 16 ? cpu.s[segments[n - 10]] : n == 16 ? cpu.ip : n == 17 ? cpu.flags : cpu.dr[n - 12];
}
static void set(int n, uint32_t v) {
	if (n < 2) {
		*(n ? &cpu.cr3 : &cpu.cr0) = v;
	} else if (n < 10) {
		cpu.r[order[n - 2]] = v;
	} else if (n < 16) {
		x86eRealSegment_(segments[n - 10], v);
	} else if (n < 18) {
		*(n == 16 ? &cpu.ip : &cpu.flags) = n == 16 ? v : v & 0x3ffff;
	} else {
		cpu.dr[n - 12] = v;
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

static void registers(const uint8_t* p, uint32_t* out) {
	uint32_t const mask = u32(p);
	p += 4;
	for (int n = 0; n < REGS; n++) {
		if (mask >> n & 1) {
			out[n] = u32(p);
			p += 4;
		}
	}
}

// The flags the set's 80386.csv says are defined after an instruction
static uint16_t defined(const char* name) {
	bool two = false;
	while (!strncmp(name, "66", 2) || !strncmp(name, "67", 2)) {
		name += 2;
	}
	if (!strncmp(name, "0F", 2)) {
		two = true;
		name += 2;
	}
	unsigned const op = (unsigned) strtoul(name, NULL, 16), sub = name[2] == '.' && name[3] < '8' ? (unsigned) (name[3] - '0') : 0;
	if (two) {
		return op == 0xa3 || op == 0xab || op == 0xb3 || op == 0xba || op == 0xbb ? 0xf72b : op == 0xa4 || op == 0xa5 || op == 0xac || op == 0xad ? 0xf7ef :
			op == 0xaf ? 0xff2b : op == 0xbc || op == 0xbd ? 0xf76a : 0xffff;
	}
	if ((op < 0x40 && (op & 7) < 6 && (op >> 3 == 1 || op >> 3 == 4 || op >> 3 == 6)) || (op >= 0x80 && op < 0x84 && (sub == 1 || sub == 4 || sub == 6)) ||
			op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9 || ((op == 0xf6 || op == 0xf7) && sub < 2)) {
		return 0xffef;
	}
	switch (op) {
	case 0x27: case 0x2f: return 0xf7ff;
	case 0x37: case 0x3f: return 0xf73b;
	case 0x69: case 0x6b: return 0xff2b;
	case 0xc0: case 0xc1: case 0xd2: case 0xd3: return sub == 7 ? 0xf7ef : sub > 3 ? 0xf7ee : 0xf7ff;
	case 0xd0: case 0xd1: return sub > 3 ? 0xffef : 0xffff;
	case 0xd4: case 0xd5: return 0xf7ee;
	case 0xf6: case 0xf7: return sub > 5 ? 0xf72a : sub > 3 ? 0xff2b : 0xffff;
	default: return 0xffff;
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
		const uint8_t* const regs = init ? chunk(init, init + initSize, "RG32", &z) : NULL, * const after = fina ? chunk(fina, fina + finaSize, "RG32", &z) : NULL;
		const uint8_t* const trouble = chunk(t, e, "EXCP", &z), * const cycles = chunk(t, e, "CYCL", &z);
		if (!ram || !regs || !after) {
			printf("%s: a test without its parts\n", name);
			failed++;
			break;
		}
		uint32_t want[REGS] = { 0 };
		registers(regs, want);
		x86ePower(X86_386);
		for (int i = 0; i < REGS; i++) {
			set(i, want[i]);
		}
		registers(after, want);
		for (uint32_t i = 0; i < u32(ram); i++) {
			memory[u32(ram + 4 + i * 5) & 0xffffff] = ram[8 + i * 5];
		}
		writes = clocks = 0;
		left = 200;
		x86eRun();
		char why[512] = "";
		size_t w = 0;
		bool hard = false, any = false;
		#define WHY(...) (w += w < sizeof(why) ? (size_t) snprintf(why + w, sizeof(why) - w, __VA_ARGS__) : 0)
		for (int i = 0; i < REGS; i++) {
			want[i] = i == EFLAGS ? want[i] & 0x3ffff : want[i];
			if (get(i) != want[i]) {
				any = true;
				hard = hard || ((get(i) ^ want[i]) & (i == EFLAGS ? 0x30000u | flagMask : 0xffffffff));
				WHY(" %s %x not %x", names[i], get(i), want[i]);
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
