/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// jittest [first seed] [how many]: made-up programs run by the interpreter and by the recompiler, which have to agree on every register, flag,
// byte of memory and clock, wherever they are stopped. A device's reads count, so that one too many shows.

#include "x86.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZE = 2 << 20, CODE = 0x10000, DATA = 0x20000, STACK = 0x38000, DEVICE_WAITS = 7 };

static struct X86 cpu;
static uint8_t memory[SIZE], start[SIZE], first[SIZE];
static uint64_t now, ending;
static uint32_t device, lines;
static bool interrupts;

static inline bool isRam(uint32_t at) { return at < 0xa0000 - 3 || (at >= 1 << 20 && at < SIZE - 3); }
static void wrote(uint32_t at, uint32_t n);
static void spend(unsigned clocks) { now += clocks; }
static uint32_t load(uint32_t at, unsigned n) {
	uint32_t data = 0;
	for (unsigned i = 0; i < n; i++) {
		uint32_t const place = (at + i) & lines;
		if (place < 0xa0000 || (place >= 1 << 20 && place < SIZE)) {
			data |= (uint32_t) memory[place] << 8 * i;
		} else {
			now += DEVICE_WAITS;
			device = device * 1664525 + 1013904223 + (uint32_t) now;
			data |= (device >> 24) << 8 * i;
		}
	}
	return data;
}
static void store(uint32_t at, unsigned n, uint32_t data) {
	for (unsigned i = 0; i < n; i++) {
		uint32_t const place = (at + i) & lines;
		if (place < 0xa0000 || (place >= 1 << 20 && place < SIZE)) {
			memory[place] = (uint8_t) (data >> 8 * i);
			wrote(place, 1);
		} else {
			now += DEVICE_WAITS;
			device = device * 69069 + (uint8_t) (data >> 8 * i) + (uint32_t) now;
		}
	}
}

#define x86 cpu
#define X86P_READ8(at) load(at, 1)
#define X86P_READ16(at) load(at, 2)
#define X86P_READ32(at) load(at, 4)
#define X86P_WRITE8(at, data) store(at, 1, data)
#define X86P_WRITE16(at, data) store(at, 2, data)
#define X86P_WRITE32(at, data) store(at, 4, data)
#define X86P_IN8(port) ((void) (port), 0xff)
#define X86P_IN16(port) ((void) (port), 0xffff)
#define X86P_IN32(port) ((void) (port), 0xffffffff)
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) spend(n)
#define X86P_MORE (now < ending)
#define X86P_DOZE() (now = ending)
#define X86P_ERROR() 0x75
#define X86P_ACKNOWLEDGE() 0x20
#include "x86p.inc"
#include "x86e.inc"
#define X86J_RAM memory
#define X86J_RAM_SIZE SIZE
#define X86J_IS_RAM(at) isRam(at)
#define X86J_LINES lines
#define X86J_LEFT() ((int32_t) (ending > now ? ending - now - 1 : 0))
#define X86J_SLACK (4 * DEVICE_WAITS + 1)
#define X86J_TOUCHED(page) ((void) (page))
#include "x86j.inc"

static void wrote(uint32_t at, uint32_t n) {
	if (x86jHasCode(at >> 12)) {
		x86jWritten(at, n);
	}
}

static uint32_t seed;
static uint32_t any(uint32_t below) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (uint32_t) ((uint64_t) (seed * 0x9e3779b1u) * below >> 32);
}
static uint32_t at;
static void put(uint32_t data, unsigned n) {
	memcpy(start + at, &data, n);
	at += n;
}
static bool wide, later;

static uint32_t number(void) {
	static uint32_t const some[] = { 0, 1, 0xffffffff, 0x7fffffff, 0x80000000, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 2, 0xfffffffe, 0x10000 };
	return any(3) ? some[any(14)] : any(0xffffffff);
}
// A ModRM byte and the rest: a register, or somewhere in the data (or, now and then, anywhere)
static void operand(unsigned reg, bool memoryOnly) {
	if (!memoryOnly && any(2)) {
		put(0xc0 | reg << 3 | any(8), 1);
		return;
	}
	unsigned const how = any(12);
	if (!wide) {
		if (how < 5) {
			put(reg << 3 | 6, 1);
			put(any(0x7000), 2);
		} else {
			put((1 + any(2)) << 6 | reg << 3 | any(8), 1);
			put(any(256), start[at - 1] >> 6);
		}
		return;
	}
	if (how < 5) {
		put(reg << 3 | 5, 1);
		put(DATA + any(0x4000), 4);
	} else if (how < 7) {
		put(reg << 3 | 5, 1);
		put(how == 5 ? 0xa0000 - any(6) + any(64) * (any(2)) : (1 << 20) - 4 + any(8), 4);
	} else if (how < 10) {
		// SI and DI are kept in the data
		put(0x80 | reg << 3 | (6 + any(2)), 1);
		put(any(0x1000), 4);
	} else {
		put(0x84 | reg << 3, 1);
		put(any(4) << 6 | any(8) << 3 | any(8), 1);
		put(DATA + any(0x1000), 4);
	}
}
static void instruction(void) {
	unsigned const big = wide ? any(8) != 0 : any(6) == 0;
	unsigned const size = big ? 4 : 2;
	if ((size == 4) != wide) {
		put(0x66, 1);
	}
	unsigned const w = any(3) != 0, n = w ? size : 1;
	switch (any(34)) {
	case 0 ... 5: put(any(8) << 3 | any(2) << 1 | w, 1); operand(any(8), false); break;
	case 6: case 7: put(any(8) << 3 | 4 | w, 1); put(number(), n); break;
	case 8 ... 10: {
		unsigned const op = any(3);
		put(op == 2 ? 0x83 : 0x80 | w, 1);
		operand(any(8), false);
		put(number(), op == 2 ? 1 : n);
		break;
	}
	case 11: case 12: put(0x40 | any(16), 1); break;
	case 13: put(0x50 | any(8), 1); break;
	case 14: { unsigned const r = any(8); put(0x58 | (r == 4 ? 0 : r), 1); break; }
	case 15: case 16: put(0x88 | any(2) << 1 | w, 1); operand(any(8), false); break;
	case 17: { unsigned const r = any(8); put(0xb8 | (r == 4 ? 0 : r), 1); put(number(), size); break; }
	case 18: put(0xb0 | any(8), 1); put(any(256), 1); break;
	case 19: case 20: put(0xc0 | w, 1); operand(4 + any(4), false); put(any(4) ? any(32) : any(256), 1); break;
	case 21: put(0xd0 | w, 1); operand(any(8), false); break;
	case 22: put(0xf6 | w, 1); { unsigned const r = any(6); operand(r, false); if (r < 2) { put(number(), n); } } break;
	case 23: put(0xfe | w, 1); operand(any(2), false); break;
	case 24: put(0x0f, 1); put(any(2) ? 0xb6 | any(2) | any(2) << 3 : 0xaf, 1); operand(any(8), false); break;
	case 25: put(0x0f, 1); put(any(2) ? 0xa4 : 0xac, 1); operand(any(8), false); put(any(32), 1); break;
	case 26: put(0x0f, 1); put(0x90 | any(16), 1); operand(0, false); break;
	case 27: put(0x8d, 1); operand(any(8), true); break;
	case 28: put(0x84 | w, 1); operand(any(8), false); break;
	case 29: put(0x86 | w, 1); operand(any(8), false); break;
	case 30: { static uint8_t const single[] = { 0x98, 0x99, 0xf5, 0xf8, 0xf9, 0xfc, 0xfd, 0x90, 0x91, 0x96, 0x9f, 0x9e, 0x27, 0x9c }; put(single[any(14)], 1); break; }
	case 31: { bool const whole = any(2); put(whole ? 0x69 : 0x6b, 1); operand(any(8), false); put(number(), whole ? size : 1); break; }
	case 32: put(any(2) ? 0x68 : 0x6a, 1); put(number(), start[at - 1] == 0x68 ? size : 1); break;
	default: if (later) { put(0x0f, 1); put(0xc8 | any(4), 1); } else { put(0x90, 1); } break;
	}
}
static void keep(void) {
	// The stack and the two pointers back where they belong
	if (wide) {
		put(0xbc, 1); put(STACK, 4);
		put(0xbe, 1); put(DATA + any(0x1000), 4);
		put(0xbf, 1); put(DATA + any(0x1000), 4);
	} else {
		put(0xbc, 1); put(0x7ff0, 2);
	}
}
static void program(unsigned which) {
	for (uint32_t i = 0; i < SIZE; i += 4) {
		uint32_t const data = number();
		memcpy(start + i, &data, 4);
	}
	wide = which & 1;
	later = which & 2;
	at = CODE;
	uint32_t const top = at;
	uint32_t patched = 0;
	for (unsigned b = 0; b < 12; b++) {
		uint32_t const label = at;
		if (b % 3 == 0) {
			keep();
		}
		if (any(3) == 0) {
			patched = at + 1;
			put(0xb8 | any(4), 1);       // an operand that is written to below
			put(number(), wide ? 4 : 2);
		}
		for (unsigned i = any(14); i-- > 0;) {
			instruction();
		}
		if (patched && any(2)) {
			// inc of a byte of it
			if (wide) {
				put(0x05fe, 2); put(patched, 4);
			} else {
				put(0x062efe, 3); put(patched - CODE, 2);
				start[at - 5] = 0x2e; start[at - 4] = 0xfe; start[at - 3] = 0x06;
			}
		}
		switch (any(5)) {
		case 0: case 1: {                // a jump forward over a few instructions
			put(0x70 | any(16), 1);
			uint32_t const from = at++;
			for (unsigned i = any(4); i-- > 0;) {
				instruction();
			}
			start[from] = (uint8_t) (at - from - 1);
			break;
		}
		case 2: {                        // a call over which its routine is
			put(0xeb, 1);
			uint32_t const from = at++;
			for (unsigned i = any(3); i-- > 0;) {
				put(0x40 | any(4), 1);
			}
			uint32_t const routine = from + 1;
			put(0xc3, 1);
			start[from] = (uint8_t) (at - from - 1);
			put(0xe8, 1);
			put(routine - (at + (wide ? 4 : 2)), wide ? 4 : 2);
			break;
		}
		case 3:                          // round again, a few times
			if (at - label < 110) {
				bool const loop = any(3) == 0;
				if (loop) {
					put(0xb9, 1);        // (but for LOOP itself, which goes on after it)
					put(1, wide ? 4 : 2);
				} else if (wide) {
					put(0x0dfe, 2);
					put(DATA + 0x7f00 + b, 4);
				} else {
					put(0x0efe, 2);
					put(0x7f00 + b, 2);
				}
				put(loop ? 0xe2 : 0x75, 1);
				put(label - (at + 1), 1);
			}
			break;
		default: break;
		}
	}
	put(0xe9, 1);
	put(top - (at + (wide ? 4 : 2)), wide ? 4 : 2);
	// Every interrupt and fault goes on at the top
	for (unsigned v = 0; v < 256; v++) {
		uint32_t const gate[2] = { 0x00080000 | CODE % 0x10000, (CODE & 0xffff0000) | 0x8e00 }, real = (CODE >> 4) << 16;
		memcpy(start + 0x1000 + 8 * v, gate, 8);
		memcpy(start + 4 * v, &real, 4);
	}
}
static void set(unsigned which) {
	memcpy(memory, start, SIZE);
	x86ePower(which & 2 ? X86_486 : X86_386);
	static uint32_t const gdt[] = { 0, 0, 0x0000ffff, 0x00cf9a00, 0x0000ffff, 0x00cf9200, 0x0000ffff, 0x00409200 };
	memcpy(memory + 0x800, gdt, sizeof(gdt));
	lines = which & 4 ? 0xffffffff : 0xffefffff;
	for (unsigned s = 0; s < 6; s++) {
		cpu.s[s] = s == X86_CS ? 8 : 16;
		if (which & 1) {
			cpu.base[s] = 0;
			cpu.limit[s] = 0xffffffff;
			cpu.rights[s] = X86_BIG | X86_READABLE | (s == X86_CS ? X86_CODE : X86_WRITABLE);
			if (s == X86_ES && which & 8) {
				cpu.limit[s] = 0x23fff;
			}
		} else {
			x86eRealSegment_(s, (s == X86_CS ? CODE : s == X86_SS ? STACK - 0x8000 : DATA) >> 4);
		}
	}
	cpu.cr0 = which & 1 ? cpu.cr0 | X86_PE : cpu.cr0;
	cpu.gdt = 0x800;
	cpu.gdtLimit = 31;
	cpu.idt = which & 1 ? 0x1000 : 0;
	cpu.idtLimit = 0x7ff;
	cpu.ip = which & 1 ? CODE : 0;
	cpu.flags = 2 | (interrupts ? X86_IF : 0);
	x86eForgetPages_();
	x86eCare_();
	for (unsigned r = 0; r < 8; r++) {
		cpu.r[r] = start[0x5000 + r] * 0x01010101u;
	}
	cpu.r[X86_SP] = which & 1 ? STACK : 0x7ff0;
	now = 0;
	device = 1;
}

int main(int argc, char** argv) {
	uint32_t const from = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) : 1, count = argc > 2 ? (uint32_t) strtoul(argv[2], NULL, 0) : 300;
	unsigned long bad = 0;
	for (uint32_t s = from; s < from + count && bad < 5; s++) {
		seed = s * 2654435761u | 1;
		unsigned const which = any(16);
		interrupts = any(2);
		program(which);
		// Both are stopped at the same clocks, and an interrupt may come at each
		enum { STOPS = 1000 };
		static struct { struct X86 cpu; uint64_t now; uint32_t device; } was[STOPS];
		uint32_t gaps[STOPS];
		for (unsigned i = 0; i < STOPS; i++) {
			gaps[i] = 1 + any(i % 64 ? 500 : 20000);
		}
		uint32_t const calls = any(0xffffffff);
		for (unsigned pass = 0; pass < 2; pass++) {
			set(which);
			x86jForget();
			ending = 0;
			for (unsigned i = 0; i < STOPS; i++) {
				ending = now + gaps[i];
				cpu.irq = interrupts && calls >> (i & 31) & 1;
				if (pass) {
					x86jRun();
				} else {
					x86eRun();
				}
				if (!pass) {
					was[i].cpu = cpu;
					was[i].now = now;
					was[i].device = device;
				} else if (memcmp(&was[i].cpu.r, &cpu.r, 32) || was[i].cpu.ip != cpu.ip || was[i].cpu.flags != cpu.flags || was[i].now != now || was[i].device != device) {
					bad++;
					printf("seed %u (%u) stop %u, from ip %x: ip %x not %x, flags %x not %x, clock %llu not %llu, device %x not %x\n", s, which, i, i ? was[i - 1].cpu.ip : 0, cpu.ip, was[i].cpu.ip, cpu.flags,
						was[i].cpu.flags, (unsigned long long) now, (unsigned long long) was[i].now, device, was[i].device);
					for (unsigned r = 0; r < 8; r++) {
						if (cpu.r[r] != was[i].cpu.r[r]) {
							printf("  r%u %x not %x\n", r, cpu.r[r], was[i].cpu.r[r]);
						}
					}
					goto next;
				}
			}
			if (!pass) {
				memcpy(first, memory, SIZE);
			} else if (memcmp(first, memory, SIZE)) {
				uint32_t i = 0;
				while (first[i] == memory[i]) {
					i++;
				}
				bad++;
				printf("seed %u (%u): memory at %x is %02x not %02x\n", s, which, i, memory[i], first[i]);
			}
		}
	next:;
	}
	printf("%u programs, %lu differ; %d blocks in the last\n", count, bad, X86J_HERE ? x86j_.count : 0);
	x86jEnd();
	return bad != 0;
}
