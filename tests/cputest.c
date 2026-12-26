/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// cputest <file.MOO.gz>...: the 8086 against SingleStepTests' measured chips: registers, flags and memory after
// each instruction. A test fails when anything differs, undefined flags included; those that differ only where the
// set's masks say undefined are counted apart.
// The sets are github.com/SingleStepTests/8086 (v2) and 8088 (v3); the files' format is github.com/dbalsom/moo.

#include "x86.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static struct X86 cpu;
static uint8_t memory[1 << 20];
static uint32_t written[1 << 18];
static unsigned writes;

static void put(uint32_t at, uint8_t data) {
	memory[at] = data;
	if (writes < sizeof(written) / sizeof(*written)) {
		written[writes++] = at;
	}
}

// What the bus and the queue do in each clock, as the sets record it
static struct Clock { uint8_t cycle, t, queue; } trace[4096];
static unsigned clocks;
static bool wide = true;

static const uint8_t* recorded;   // the test's clocks, 15 bytes each: the first has INTR, NMI and TEST in bits 4 to 6
static unsigned recordings;

// The lines as they are in a clock
static void pins(unsigned clock) {
	static bool last;
	if (recorded && clock < recordings) {
		uint8_t const now = recorded[clock * 15];
		cpu.irq = now >> 4 & 1;
		cpu.test = now >> 6 & 1;
		if (now >> 5 & 1 && (!last || !clock)) {
			cpu.nmi = 1;
		}
		last = now >> 5 & 1;
	} else {
		cpu.test = 0;   // (so that a WAIT ends with its recording)
	}
}

// What the interrupt controller put on the bus for the acknowledge that just ended
static uint8_t acknowledged(void) {
	unsigned const at = clocks ? clocks - 1 : 0;
	return recorded && at < recordings ? recorded[at * 15 + 9] : 0xff;
}

static void tick(unsigned cycle, unsigned t, unsigned queue) {
	if (clocks < sizeof(trace) / sizeof(*trace)) {
		// (The status pins are passive again from T3)
		trace[clocks] = (struct Clock) { t == 1 || t == 2 ? (uint8_t) cycle : 0, (uint8_t) t, (uint8_t) queue };
	}
	clocks++;
	pins(clocks);
}

#define x86 cpu
#define X86_WIDE wide
#define X86_CLOCK(cycle, t, queue) tick(cycle, t, queue)
#define X86_WAITS(cycle) 0
#define X86_READ8(at) memory[at]
#define X86_READ16(at) (memory[at] | memory[(at) + 1] << 8)
#define X86_WRITE8(at, data) put(at, data)
#define X86_WRITE16(at, data) (put(at, (uint8_t) (data)), put((at) + 1, (uint8_t) ((data) >> 8)))
#define X86_IN8(port) ((void) (port), 0xff)
#define X86_IN16(port) ((void) (port), 0xffff)
#define X86_OUT8(port, data) ((void) (port), (void) (data))
#define X86_OUT16(port, data) ((void) (port), (void) (data))
#define X86_ACKNOWLEDGE() acknowledged()
#include "x86.inc"

enum { REGS = 14 };
static const char* const names[REGS] = { "ax", "bx", "cx", "dx", "cs", "ss", "ds", "es", "sp", "bp", "si", "di", "ip", "flags" };

static uint32_t get(int n) {
	static const uint8_t general[4] = { X86_AX, X86_BX, X86_CX, X86_DX };
	static const uint8_t segments[4] = { X86_CS, X86_SS, X86_DS, X86_ES };
	return n < 4 ? cpu.r[general[n]] : n < 8 ? cpu.s[segments[n - 4]] : n < 12 ? cpu.r[X86_SP + n - 8] : n == 12 ? cpu.ip : cpu.flags;
}

static void set(int n, uint16_t v) {
	static const uint8_t general[4] = { X86_AX, X86_BX, X86_CX, X86_DX };
	static const uint8_t segments[4] = { X86_CS, X86_SS, X86_DS, X86_ES };
	if (n < 4) {
		cpu.r[general[n]] = v;
	} else if (n < 8) {
		x86Segment_(segments[n - 4], v);
	} else if (n < 12) {
		cpu.r[X86_SP + n - 8] = v;
	} else if (n == 12) {
		cpu.ip = v;
	} else {
		cpu.flags = v;
	}
}

static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }

// The chunk of a kind in a range, its data and size; NULL if it hasn't got one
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

static unsigned long tests, failed, undefined, mistimed;
static bool timing;
static unsigned shown = 1;

static uint8_t* unpack(const char* path, size_t* size) {
	gzFile const f = gzopen(path, "rb");
	size_t room = 1 << 24;
	uint8_t* data = malloc(room);
	int n;
	*size = 0;
	while (f && data && (n = gzread(f, data + *size, 1 << 20)) > 0) {
		*size += (size_t) n;
		if (room - *size < 1 << 20) {
			data = realloc(data, room *= 2);
		}
	}
	if (f) {
		gzclose(f);
	}
	return data;
}

static void run(const char* path) {
	size_t size;
	uint8_t* const data = unpack(path, &size);
	const char* const name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	unsigned long count = 0, bad = 0, soft = 0, off = 0, late = 0;
	const uint8_t* const end = data + size;
	uint32_t n = 0;
	for (const uint8_t* p = data; data && end - p >= 8; p += 8 + n) {
		n = u32(p + 4);
		if (n > (size_t) (end - p) - 8) {
			printf("%s: cut short\n", name);
			failed++;
			break;
		}
		if (memcmp(p, "TEST", 4)) {
			continue;
		}
		const uint8_t* const t = p + 12;
		const uint8_t* const e = p + 8 + n;
		uint32_t initSize = 0, finaSize = 0, z = 0, ramSize = 0, nowSize = 0, textSize = 0;
		const uint8_t* const init = chunk(t, e, "INIT", &initSize);
		const uint8_t* const fina = chunk(t, e, "FINA", &finaSize);
		const uint8_t* const text = chunk(t, e, "NAME", &textSize);
		const uint8_t* const ram = init ? chunk(init, init + initSize, "RAM ", &ramSize) : NULL;
		const uint8_t* const now = fina ? chunk(fina, fina + finaSize, "RAM ", &nowSize) : NULL;
		const uint8_t* const regs = init ? chunk(init, init + initSize, "REGS", &z) : NULL;
		const uint8_t* const after = fina ? chunk(fina, fina + finaSize, "REGS", &z) : NULL;
		const uint8_t* const masks = fina ? chunk(fina, fina + finaSize, "RMSK", &z) : NULL;
		if (!ram || !regs || !after) {
			printf("%s: a test without its parts\n", name);
			failed++;
			break;
		}
		uint16_t want[REGS] = { 0 }, mask[REGS];
		memset(mask, 0xff, sizeof(mask));
		registers(regs, want);
		cpu = (struct X86) { 0 };
		for (int i = 0; i < REGS; i++) {
			set(i, want[i]);
		}
		registers(after, want);
		if (masks) {
			registers(masks, mask);
		}
		for (uint32_t i = 0; i < u32(ram); i++) {
			memory[u32(ram + 4 + i * 5) & 0xfffff] = ram[8 + i * 5];
		}
		writes = 0;
		clocks = 0;
		uint32_t queueSize = 0, cycleSize = 0;
		const uint8_t* const queue = chunk(init, init + initSize, "QUEU", &queueSize);
		const uint8_t* const cycles = chunk(t, e, "CYCL", &cycleSize);
		if (queue) {
			cpu.queued = (uint8_t) u32(queue);
			memcpy(cpu.queue, queue + 4, cpu.queued <= 6 ? cpu.queued : 6);
		}
		cpu.rested = 1;
		if (cycles && u32(cycles) && cycles[16] == 1 && (cycles[15] & 7) == 4) {   // (it starts in a fetch's T1)
			cpu.t = 1;
			cpu.cycle = X86_FETCH;
		}
		recorded = cycles ? cycles + 4 : NULL;
		recordings = cycles ? u32(cycles) : 0;
		pins(0);
		cpu.seen = (uint8_t) ((cpu.nmi << 1 | cpu.irq) * (strstr(path, "tin_cycle") ? 1 : 5));   // (the others set them a clock ahead)
		cpu.tracing = cpu.flags >> 8 & 1;
		// (A recording is of an instruction, or of several, and of the interrupts after it)
		x86Instruction();
		x86Ready_();
		while (clocks < recordings) {
			x86Instruction();
			x86Ready_();
		}
		char why[512] = "";
		size_t w = 0;
		bool hard = false, any = false;
		for (int i = 0; i < REGS; i++) {
			if (get(i) != want[i]) {
				any = true;
				hard = hard || ((get(i) ^ want[i]) & mask[i]);
				w += w < sizeof(why) ? (size_t) snprintf(why + w, sizeof(why) - w, " %s %04x not %04x", names[i], get(i), want[i]) : 0;
			}
		}
		for (uint32_t i = 0; now && i < u32(now); i++) {
			uint32_t const at = u32(now + 4 + i * 5) & 0xfffff;
			if (memory[at] != now[8 + i * 5]) {
				any = hard = true;
				w += w < sizeof(why) ? (size_t) snprintf(why + w, sizeof(why) - w, " [%05x] %02x not %02x", at, memory[at], now[8 + i * 5]) : 0;
			}
		}
		// A write the chip didn't make: to where the test says nothing of
		for (unsigned i = 0; i < writes; i++) {
			bool known = false;
			for (uint32_t k = 0; now && k < u32(now) && !known; k++) {
				known = (u32(now + 4 + k * 5) & 0xfffff) == written[i];
			}
			for (uint32_t k = 0; k < u32(ram) && !known; k++) {
				known = (u32(ram + 4 + k * 5) & 0xfffff) == written[i] && ram[8 + k * 5] == memory[written[i]];
			}
			if (!known) {
				any = hard = true;
				w += w < sizeof(why) ? (size_t) snprintf(why + w, sizeof(why) - w, " wrote [%05x]", written[i]) : 0;
			}
		}
		count++;
		if (timing && cycles) {
			unsigned const all = u32(cycles);
			bool same = all == clocks;
			for (unsigned i = 0; i < all && i < clocks && same; i++) {
				const uint8_t* const c = cycles + 4 + i * 15;
				static const uint8_t kinds[8] = { X86_ACK, X86_IN, X86_OUT, X86_HALT, X86_FETCH, X86_READ, X86_WRITE, X86_IDLE };
				same = trace[i].cycle == kinds[c[11] & 7] && trace[i].t == c[12] && trace[i].queue == (c[13] & 3);
			}
			if (!same && (!any || shown > 1)) {
				if (late++ < shown) {
					printf("%s #%u %.*s: %u clocks, not %u\n", name, u32(p + 8), text ? (int) textSize - 4 : 0, text ? (const char*) text + 4 : "", clocks, all);
					for (int k = 0; k < 2; k++) {
						printf(k ? "  is  " : "  want");
						for (unsigned i = 0; i < (k ? clocks : all) && i < 90; i++) {
							const uint8_t* const c = cycles + 4 + i * 15;
							struct Clock const w = k ? trace[i] : (struct Clock) { (uint8_t) "\6\4\5\7\1\2\3\0"[c[11] & 7], c[12], c[13] & 3 };
							printf(" %c%c%c", ".CRWIOAH"[w.cycle & 7], "i1234w"[w.t % 6], " FES"[w.queue]);
						}
						printf("\n");
					}
				}
			}
			off += !same;
		}
		if (any) {
			if ((hard ? bad : soft) < 2) {
				printf("%s #%u %.*s:%s%s\n", name, u32(p + 8), text ? (int) textSize - 4 : 0, text ? (const char*) text + 4 : "", hard ? "" : " (undefined)", why);
			}
			hard ? bad++ : soft++;
		}
		for (uint32_t i = 0; i < u32(ram); i++) {
			memory[u32(ram + 4 + i * 5) & 0xfffff] = 0;
		}
		for (unsigned i = 0; i < writes; i++) {
			memory[written[i]] = 0;
		}
	}
	if (bad || soft || !count) {
		printf("%s: %lu of %lu failed, %lu more differ where undefined\n", name, bad, count, soft);
	}
	if (off) {
		printf("%s: %lu of %lu mistimed\n", name, off, count);
	}
	mistimed += off;
	failed += !count;
	tests += count;
	failed += bad;
	undefined += soft;
	free(data);
}

int main(int argc, char** argv) {
	for (int i = 1; i < argc; i++) {
		if (argv[i][0] == '-') {   // -t: the timing too; -8: an 8088; -n4: how many mistimed ones to show a file
			timing = timing || argv[i][1] == 't';
			wide = wide && argv[i][1] != '8';
			shown = argv[i][1] == 'n' ? (unsigned) atoi(argv[i] + 2) : shown;
			continue;
		}
		run(argv[i]);
	}
	printf("%lu tests, %lu failed, %lu more differ where undefined", tests, failed, undefined);
	printf(timing ? ", %lu mistimed\n" : "\n", mistimed);
	return failed || mistimed || !tests;
}
