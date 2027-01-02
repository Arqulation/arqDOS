/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// jittest [first seed] [how many]: made-up programs run by the interpreter and by the recompiler, which have to agree on every register, flag,
// byte of memory and clock, wherever they are stopped. A device's reads count, so that one too many shows.

#include "x86.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZE = 2 << 20, CODE = 0x10000, DATA = 0x20000, STACK = 0x38000, PAGES = 0x180000, DEVICE_WAITS = 7 };

static struct X86 cpu;
static uint8_t memory[SIZE], start[SIZE], first[SIZE];
static uint64_t now, ending;
static uint32_t device, lines, soon, turned;
static bool interrupts;
static enum X86Model model;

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
// A ROM with the program in it too, that takes no time to fetch from. Read otherwise its place is the device's
enum { ROM = 0xe0000 };
static bool rom;
static uint8_t const* codeAt(uint32_t at) { return rom && at - ROM < 0x10000 ? start + CODE + (at - ROM) : NULL; }
static uint32_t fetch(uint32_t at, unsigned n) {
	uint32_t data = 0;
	for (unsigned i = 0; i < n; i++) {
		uint8_t const* const code = codeAt((at + i) & lines);
		data |= (code ? *code : load(at + i, 1)) << 8 * i;
	}
	return data;
}
// A port's data is as the device's; and it lets an interrupt come or go
static uint32_t portIn(uint32_t port) {
	now += DEVICE_WAITS;
	device = device * 1664525 + 1013904223 + (uint32_t) now + port;
	cpu.irq = interrupts && device >> 28 == 3;
	return device >> 8;
}
static void portOut(uint32_t port, uint32_t data) {
	now += DEVICE_WAITS;
	device = device * 69069 + data * 31 + port + (uint32_t) now;
	cpu.irq = interrupts && device >> 29 == 3;
	if (device >> 20 & 1 && ending - now > 200) {
		ending = now + 60 + (device >> 8 & 127);
		// (And the 21st address line comes or goes, as by the PC's port 92h)
		if (device >> 15 & 1) {
			lines ^= 1u << 20;
			turned++;
		}
	}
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
#define X86P_FETCH(at, n) fetch(at, n)
#define X86P_READ8(at) load(at, 1)
#define X86P_READ16(at) load(at, 2)
#define X86P_READ32(at) load(at, 4)
#define X86P_WRITE8(at, data) store(at, 1, data)
#define X86P_WRITE16(at, data) store(at, 2, data)
#define X86P_WRITE32(at, data) store(at, 4, data)
#define X86P_IN8(port) (portIn(port) & 0xff)
#define X86P_IN16(port) (portIn(port) & 0xffff)
#define X86P_IN32(port) ((void) (port), 0xffffffff)
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_OUT8(port, data) portOut(port, (uint8_t) (data))
#define X86P_OUT16(port, data) portOut(port, (uint16_t) (data))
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
#define X86J_CODE(at) codeAt(at)
#define X86J_LINES lines
#define X86J_LEFT() ((int32_t) (ending > now ? ending - now - 1 : 0))
#define X86J_SLACK (4 * DEVICE_WAITS + 1)
#define X86J_TOUCHED(page) ((void) (page))
// (Half of the writes to the device alone: the time they are at is worked out of the clocks left)
static unsigned storeSoon(uint32_t at, unsigned n, uint32_t data, int32_t left, int32_t rest) {
	uint32_t const place = at & lines;
	if (place < 0xa0000 || place > (1 << 20) - n || device & 0x10000 || left - (int32_t) (n * DEVICE_WAITS) <= rest) {
		return 0;
	}
	uint64_t const was = now;
	now = ending - 1 - (uint64_t) left;
	store(at, n, data);
	now = was;
	soon++;
	return n * DEVICE_WAITS;
}
#define X86J_STORE(at, n, data, left, rest) storeSoon(at, n, data, left, rest)
#define X86J_PORT(port, write) (((port) & 0xf0) != 0x60)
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
static bool wide, later, paged, virtual, vectors;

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
		// (Or a megabyte above it, which is the same place while the 21st address line is off)
		put(reg << 3 | 5, 1);
		put(DATA + any(0x4000) + (any(4) ? 0 : 1 << 20), 4);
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
static void keep(void);
static bool stacks;
static bool downs;                    // the data and stack segments go down                         // a program that goes from stack to stack
static void instruction(void) {
	unsigned const big = wide ? any(8) != 0 : any(6) == 0;
	unsigned const size = big ? 4 : 2;
	if ((size == 4) != wide) {
		put(0x66, 1);
	}
	unsigned const w = any(3) != 0, n = w ? size : 1;
	unsigned const kind = any(vectors ? 51 : 48);
	switch (stacks && any(2) ? 36 : kind == 47 && !vectors ? 50 : kind) {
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
	case 19: case 20: put(0xc0 | w, 1); operand(any(8), false); put(any(4) ? any(32) : any(256), 1); break;
	case 21: put(0xd0 | w, 1); operand(any(8), false); break;
	case 22: put(0xf6 | w, 1); { unsigned const r = any(6); operand(r, false); if (r < 2) { put(number(), n); } } break;
	case 23: put(0xfe | w, 1); operand(any(2), false); break;
	case 24: put(0x0f, 1); put(any(2) ? 0xb6 | any(2) | any(2) << 3 : 0xaf, 1); operand(any(8), false); break;
	case 25:
		put(0x0f, 1);
		if (any(2)) {
			put(any(2) ? 0xa4 : 0xac, 1);
			operand(any(8), false);
		} else {
			put(0xba, 1);                  // BT, BTS, BTR and BTC
			operand(4 + any(4), false);
		}
		put(any(4) ? any(32) : any(256), 1);
		break;
	case 26: put(0x0f, 1); put(0x90 | any(16), 1); operand(0, false); break;
	case 27: put(0x8d, 1); operand(any(8), true); break;
	case 28: put(0x84 | w, 1); operand(any(8), false); break;
	case 29: put(0x86 | w, 1); operand(any(8), false); break;
	case 30: { static uint8_t const single[] = { 0x98, 0x99, 0xf5, 0xf8, 0xf9, 0xfc, 0xfd, 0x90, 0x91, 0x96, 0x9f, 0x9e, 0x27, 0x9c }; put(single[any(14)], 1); break; }
	case 34:
		if (any(2)) {
			// By nothing or by little, with the flags of what was before, and then they're looked at
			put(any(8) << 3 | 1, 1); put(0xc0 | any(4) << 3 | any(4), 1);
			put(0xb1, 1); put(any(3) ? 0 : any(34), 1);
			put(0xd2 | w, 1); put(0xc0 | (4 + any(4)) << 3 | any(4), 1);
			put(0x0f, 1); put(0x90 | any(16), 1); put(0xc0 | any(4), 1);
			break;
		}
		put(0xd2 | w, 1); operand(any(8), false);
		break;
	case 35: put(0xfa | any(2), 1); break;
	case 38: { bool const named = any(2); put((named ? 0xe4 : 0xec) | any(4), 1); if (named) { put(any(256), 1); } break; }
	case 36:                             // segments: a push of one, or one read
		if (any(3) == 0) {
			// Another stack for a while: no interrupt comes right after either load
			if (wide && any(stacks ? 1 : 3) == 0) {
				for (unsigned k = 0; k < 2; k++) {
					put(0x8c, 1); put(0xd1, 1);
					put(0xb8, 1); put((12 + k) * 8, 4);
					put(0x8e, 1); put(0xd0, 1);
					if (!k) {
						// (ESP points elsewhere than SP)
						put(0x89, 1); put(0xe5, 1); put(0x81, 1); put(0xcc, 1); put(0x10000, 4);
						put(0x53, 1); put(0x5a, 1);
						put(0x89, 1); put(0xec, 1);
					}
					put(0x8e, 1); put(0xd1, 1);
				}
				break;
			}
			static uint8_t const kinds[] = { 1, 2, 2, 4, 5, 7, 10, 12, 13 };
			put(0x8c, 1); put(0xd1, 1);
			put(0xb8, 1); put(wide ? kinds[any(9)] * 8u + (any(2) ? 3 : 0) : ((STACK - 0x8000) >> 4) + any(64), size);
			if (any(3)) {
				put(0x8e, 1); put(0xd0, 1);
			} else {
				put(0x50, 1); put(0x17, 1);
			}
			switch (any(4)) {
			case 0: put(0x53, 1); put(0x5a, 1); break;
			case 1: put(0x89, 1); put(0xe3, 1); break;
			case 2: put(0xfb, 1); break;
			default: break;
			}
			put(0x8e, 1); put(0xd1, 1);
			break;
		}
		if (any(2)) {
			put(any(4) << 3 | 6, 1);
			if (start[at - 1] == 0x0e || any(3) == 0) {
				break;
			}
			put(start[at - 1] | 1, 1);
			if (start[at - 1] == 0x17) {
				start[at - 1] = 0x1f;
			}
		} else {
			if (any(2)) {
				put(0x8c, 1);
				operand(any(6), false);
			} else {
				// SLDT, STR and SMSW
				unsigned const which = any(3);
				put(0x0f, 1); put(which == 2, 1);
				operand(which == 2 ? 4 : which, false);
			}
		}
		break;
	case 37:
		if (wide && size == 4 && any(4) == 0) {
			// To the next instruction, by the segment there is most often
			put(0xea, 1); put(at + 6, 4); put(any(8) ? 8 + (any(2) ? 3 : 0) : any(11) * 8 + any(4), 2);
		} else if (wide && size == 4 && any(2)) {
			// Of one kind and then of another, and what is there is used, at the end of one too
			static uint8_t const which[] = { 0xc0, 0xe0, 0xe8 }, prefix[] = { 0x26, 0x64, 0x65 }, kinds[] = { 4, 5, 7, 10, 2, 0 };
			unsigned const s = any(3), one = any(6);
			for (unsigned k = 0; k < 2; k++) {
				unsigned const kind = kinds[(one + k * (1 + any(5))) % 6];
				put(0xb8, 1); put(kind * 8 + (any(4) ? 0 : 3), 4);
				put(0x8e, 1); put(which[s], 1);
				if (kind || any(8) == 0) {
					put(prefix[s], 1); put(0xa0 | (any(4) ? 0 : 2) | any(2), 1); put(any(4) ? DATA % (kind == 7 ? 0x10000 : SIZE) + any(0x3000) : (kind == 7 ? 0xfffc : 0x23ffc) + any(6), 4);
				}
			}
		} else if (wide) {
			static uint8_t const which[] = { 0xc0, 0xe0, 0xe8 }, pushed[] = { 0x07, 0xa1, 0xa9 };
			unsigned const s = any(3), selector = (any(8) ? 4 + any(2) : any(11)) * 8 + (any(4) ? 0 : 3);
			if (any(2)) {
				put(0xb8, 1); put(selector, 4);
				put(0x8e, 1); put(which[s], 1);
			} else {
				put(0x68, 1); put(selector, 4);
				if (s) {
					put(0x0f, 1);
				}
				put(pushed[s], 1);
			}
		} else if (any(4)) {
			put(0xb8, 1); put(0x1f00 + any(0x200), 2);
			if (size == 4) {
				put(0, 2);
			}
			put(0x8e, 1); put(0xc0 | (any(2) ? 3 : 0) << 3, 1);
		} else {
			put(0xc4 | any(2), 1); operand(any(8), true);
		}
		break;
	case 39: put(0xf6 | w, 1); operand(4 + any(4), false); break;
	case 47: case 48: case 49: {             // MMX
		for (unsigned k = 1 + any(5); k; k--) {
			unsigned op;
			do {
				op = 0x60 + any(0xa0);
			} while (!x86mIs_(op) || (op == 0x77 && any(4)));
			if (any(12) == 0) {
				put(0x66, 1);
			}
			put(0x0f, 1);
			put(op, 1);
			if (x86mIsShift_(op)) {
				put(0xc0 | (op == 0x73 ? 2 + 4 * any(2) : 2 + 2 * any(3)) << 3 | any(8), 1);
				put(any(4) ? any(20) : any(256), 1);
			} else if (op != 0x77) {
				operand(any(8), false);
			}
		}
		break;
	}
	case 40: put(any(2) ? 0x9f : 0x9c, 1); break;
	case 41: case 42: {                  // strings, a few times or many
		static uint8_t const which[] = { 0xa4, 0xaa, 0xac, 0xa6, 0xae };
		if (any(2)) {
			unsigned const times = any(4) ? any(20) : any(700);
			put(0xb9, 1); put(times, size);
			if (size == 2 && wide) {
				put(0xc9b70f, 3);
			}
			if (any(4) == 0) {
				put(0xfd, 1);
			}
			// (Now and then to the device, from it, or both)
			unsigned const away = wide ? any(8) : 0;
			for (unsigned k = 0; k < 2; k++) {
				if (away & 1u << k && away < 4) {
					put(0xbe + k, 1); put(0xa1000 + any(0x8000), 4);
				}
			}
			// (And now and then what is compared is the same all along)
			if (!away && any(4) == 0) {
				put(0xf789, 2);
			}
			put(0xf2 | (any(4) != 0), 1);
			put(which[any(5)] | (any(3) != 0), 1);
			put(0xfc, 1);
			if (away && away < 4) {
				put(0xbe, 1); put(DATA + any(0x1000), 4);
				put(0xbf, 1); put(DATA + any(0x1000), 4);
			}
		} else {
			put(which[any(5)] | w, 1);
		}
		break;
	}
	case 43: {                           // a stack's flags, an interrupt that comes back, a table
		unsigned const how = any(3);
		if (how == 0) {
			put(0x68, 1); put(number() & ~0x100u, size);
			if (size != (wide ? 4u : 2u)) {
				put(0x66, 1);
			}
			put(0x9d, 1);
		} else if (how == 1 && !wide) {
			// (To the IRET after it, by a vector set now)
			put(0xcd, 1); put(0xe0, 1);
		} else {
			put(0xd7, 1);
		}
		break;
	}
	case 44 ... 46:
		if (later) {
			unsigned const op = any(8);
			if (any(6) == 0) {
				static uint16_t const some[] = { 0xe0df, 0x9b9b, 0xe8d9, 0xeed9, 0xe3db, 0xe2db, 0xebd9 };
				put(some[any(7)], 2);
			} else {
				put(0xd8 | op, 1); operand(any(8), false);
			}
		} else {
			put(0x9b, 1);
		}
		break;
	case 31: { bool const whole = any(2); put(whole ? 0x69 : 0x6b, 1); operand(any(8), false); put(number(), whole ? size : 1); break; }
	case 50: {
		unsigned const what = any(4);
		if (what < 2) {
			// (POPA takes what there is on the stack: the pointers are put back)
			put(0x60 | what, 1);
			if (what) {
				keep();
			}
		} else {
			put(0xc8, 1); put(any(3) ? any(64) : any(0x2000), 2); put(any(4) ? 0 : any(3), 1);
			if (any(2)) { put(0xc9, 1); }
		}
		break;
	}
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
// INC, ADD or a write of a field of each of the instructions after it
static void rewritten(void) {
	unsigned const count = 1 + any(12), size = wide ? 4 : 2;
	uint32_t const writes = at;
	uint32_t fields[12];
	at += count * (wide ? 6 : 5);
	for (unsigned i = 0; i < count; i++) {
		switch (any(4)) {
		case 0: put(0xb8 | any(4), 1); fields[i] = at; put(number(), size); break;                        // MOV r, n
		case 1: put(0xc1, 1); put(0xe0 | any(2) << 3 | any(4), 1); fields[i] = at; put(any(32), 1); break;   // SHL or SHR r, n
		case 2: put(0x80, 1); put(0xc0 | any(8) << 3 | any(4), 1); fields[i] = at; put(any(256), 1); break;  // ADD to CMP r, n
		default: put(0x8a, 1); put(any(4) << 3 | (wide ? 5 : 6), 1); fields[i] = at; put(DATA - (wide ? 0 : CODE) + any(0x1000), size); break;   // MOV r, [n]
		}
	}
	uint32_t const end = at;
	at = writes;
	for (unsigned i = 0; i < count; i++) {
		if (wide) {
			put(0x05fe, 2); put(fields[i], 4);
		} else {
			put(0x2e, 1); put(0x06fe, 2); put(fields[i] - CODE, 2);
		}
	}
	at = end;
}

static void program(unsigned which) {
	for (uint32_t i = 0; i < SIZE; i += 4) {
		uint32_t const data = number();
		memcpy(start + i, &data, 4);
	}
	wide = which & 1;
	later = which & 2;
	vectors = model == X86_PENTIUM_MMX;
	paged = wide && which & 16;
	virtual = !wide && which & 16;       // virtual-8086 mode, with 32 its I/O privilege level is 3
	at = CODE;
	uint32_t const top = at;
	uint32_t patched = 0;
	unsigned const loop = any(16);       // one that rewrites many instructions in a row, over and over, as drawing loops do
	for (unsigned b = 0; b < 12; b++) {
		uint32_t const label = at;
		if (b % 3 == 0) {
			keep();
		}
		if (paged && any(6) == 0) {
			put(any(2) ? 0x22d8200f : 0x90909090, 4);     // CR3 read and written, which forgets the pages, or not
			if (start[at - 1] == 0x22) {
				start[at - 1] = 0x0f;
				put(0xd822, 2);
			}
		}
		if (any(3) == 0) {
			patched = at + 1;
			put(0xb8 | any(4), 1);       // an operand that is written to below
			put(number(), wide ? 4 : 2);
		}
		for (unsigned i = any(14); i-- > 0;) {
			instruction();
		}
		if (b == loop) {
			uint32_t const top = at;
			rewritten();
			put(0xe9, 1);
			put(top - (at + (wide ? 4 : 2)), wide ? 4 : 2);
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
		switch (any(6)) {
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
			bool const far = !wide && any(2);
			put(0xeb, 1);
			uint32_t const from = at++;
			for (unsigned i = any(3); i-- > 0;) {
				put(0x40 | any(4), 1);
			}
			uint32_t const routine = from + 1;
			put(far ? 0xcb : 0xc3, 1);
			start[from] = (uint8_t) (at - from - 1);
			if (far) {
				// (The same place by another segment, that it goes on in; and by a pointer)
				uint32_t const back = any(3), to = (routine - CODE + back * 16) | ((CODE >> 4) - back) << 16;
				if (any(3)) {
					put(0x9a, 1);
					put(to, 4);
				} else {
					put(0x04eb, 2);
					put(to, 4);
					put(0x1eff2e, 3);
					put(at - CODE - 7, 2);
				}
				break;
			}
			put(0xe8, 1);
			put(routine - (at + (wide ? 4 : 2)), wide ? 4 : 2);
			break;
		}
		case 4: {                        // a loop that starts with the carry its own end leaves
			static uint8_t const ends[] = { 0, 2, 2, 3, 3, 5 };   // ADD ADC SBB SUB
			uint32_t const first = at;
			for (unsigned i = 0; i < 2; i++) {
				unsigned const bytes = any(2) ? (wide ? 4 : 2) : 1, op = i ? ends[any(6)] : 2 + any(2);
				if (any(2)) {
					put(op << 3 | any(2) << 1 | (bytes > 1), 1);
					operand(any(8), false);
				} else {
					put(0x80 | (bytes > 1), 1);
					operand(op, false);
					put(number(), bytes);
				}
				put(0xb0 | any(8), 1);
				put(any(256), 1);
			}
			if (wide) {
				put(0x0dfe, 2);
				put(DATA + 0x7f00 + b, 4);
			} else {
				put(0x0efe, 2);
				put(0x7f00 + b, 2);
			}
			put(0x75, 1);
			put(first - (at + 1), 1);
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
	// Pages: most where they say, some of the data's changed about, a few not to be written or not there
	for (uint32_t n = 0; n < 1024; n++) {
		bool const data = n >= DATA >> 12 && n < (DATA >> 12) + 8, odd = data || any(16) == 0;
		uint32_t const to = data ? (n & ~7u) | ((n * 3 + 1) & 7) : n;
		uint32_t const page = to << 12 | (odd && any(12) == 0 && n > 32 ? 0 : 1) | (any(24) && n != CODE >> 12 ? 2 : 0) | (any(24) || n == CODE >> 12 ? 4 : 0) | (any(2) ? 0x60 : 0);
		memcpy(start + PAGES + 0x1000 + 4 * n, &page, 4);
	}
	uint32_t const directory[2] = { (PAGES + 0x1000) | 7, 0 };
	memset(start + PAGES, 0, 0x1000);
	memcpy(start + PAGES, directory, 8);
	// Every interrupt and fault goes on at the top
	for (unsigned v = 0; v < 256; v++) {
		uint32_t const gate[2] = { 0x00080000 | CODE % 0x10000, (CODE & 0xffff0000) | 0x8e00 }, real = (CODE >> 4) << 16;
		memcpy(start + 0x1000 + 8 * v, gate, 8);
		memcpy(start + 4 * v, &real, 4);
	}
	if (!wide) {
		uint32_t const back = 0x7e00u | (CODE >> 4) << 16;
		memcpy(start + 4 * 0xe0, &back, 4);
		start[CODE + 0x7e00] = 0xcf;
	}
	if (virtual) {
		// There every one comes to a supervisor that goes on at the top as well, and the ports have a map
		uint32_t const handler = CODE + 0x7e40, gate[2] = { 0x00080000 | (handler & 0xffff), (handler & 0xffff0000) | 0xee00 };
		for (unsigned v = 0; v < 256; v++) {
			memcpy(start + 0x1000 + 8 * v, gate, 8);
		}
		at = handler;
		uint32_t const frame[] = { DATA >> 4, DATA >> 4, DATA >> 4, DATA >> 4, (STACK - 0x8000) >> 4, 0x7ff0, X86_VM | 2 | (which & 32 ? 3 << 12 : 0) | (any(2) ? X86_IF : 0), CODE >> 4, 0 };
		for (unsigned n = 0; n < sizeof(frame) / sizeof(*frame); n++) {
			put(0x68, 1); put(frame[n], 4);
		}
		put(0xcf, 1);
		uint32_t const stack[2] = { STACK + 0x4000, 16 };
		memset(start + 0x900, 0, 0x700);
		memcpy(start + 0x904, stack, 8);
		start[0x966] = 104;
		for (unsigned n = 104; n < 0x700; n++) {
			start[0x900 + n] = any(8) ? 0 : (uint8_t) any(256);
		}
	}
}
static void set(unsigned which) {
	memcpy(memory, start, SIZE);
	x86ePower(model);
	static uint32_t const gdt[] = { 0, 0, 0x0000ffff, 0x00cf9a00, 0x0000ffff, 0x00cf9200, 0x0000ffff, 0x00409200,
		// And for ES, FS and GS: some alike, one not yet read, one of 64 KB, one that isn't there, all there is
		0x00003fff, 0x0042f300, 0x00403fff, 0x0042f300, 0x00803fff, 0x0042f200, 0x0000ffff, 0x0040f300, 0x00003fff, 0x00427300, 0x0000ffff, 0x00cff300,
		// And for SS: two that differ only in how wide its pointer is
		0x00003fff, 0x00029300, 0x00003fff, 0x00429300 };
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
			if (downs && (s == X86_DS || s == X86_SS || s == X86_ES)) {
				// (One that goes down: what's above its limit is in it. Some of what the program wants isn't)
				bool const small = s == X86_ES && which & 8;
				cpu.limit[s] = small ? 0x3fff : s == X86_SS ? STACK - 0x2001 : DATA + 0x10ff;
				cpu.rights[s] = (small ? 0 : X86_BIG) | X86_DOWN | X86_READABLE | X86_WRITABLE;
			}
		} else {
			x86eRealSegment_(s, (s == X86_CS ? CODE : s == X86_SS ? STACK - 0x8000 : DATA) >> 4);
		}
	}
	rom = !(which & 1) && !virtual && which & 32;
	if (rom) {
		x86eRealSegment_(X86_CS, ROM >> 4);
	}
	for (unsigned s = 0; s < 6 && !(which & 1) && !virtual && which & 8; s++) {
		// (Real mode after a time in protected mode that left it longer segments)
		cpu.limit[s] = s == X86_CS || (s == X86_SS && which & 4) ? 0xffff : s == X86_FS ? 0x23fff : 0xffffffff;
	}
	cpu.cr0 = which & 1 ? cpu.cr0 | X86_PE : cpu.cr0;
	cpu.ldtr = 0x1230;                 // (only to be read)
	cpu.tr = 0x4568;
	cpu.gdt = 0x800;
	cpu.gdtLimit = sizeof(gdt) - 1;
	cpu.idt = which & 17 ? 0x1000 : 0;
	cpu.idtLimit = 0x7ff;
	cpu.ip = which & 1 ? CODE : 0;
	cpu.flags = 2 | (interrupts ? X86_IF : 0);
	if (which & 1 && which & 16) {
		cpu.cr0 |= X86_PG | (which & 2 && which & 4 ? X86_WP : 0);
		cpu.cr3 = PAGES;
		if (which & 32) {
			// A user's, until its first interrupt or fault
			uint32_t const stack[2] = { STACK + 0x4000, 16 };
			memcpy(memory + 0x904, stack, 8);
			cpu.tss = 0x900;
			cpu.tssLimit = 103;
			cpu.taskWide = 1;
			cpu.cpl = 3;
			cpu.flags |= which & 2 ? 3 << 12 : 0;   // (or one that may use the ports, and let interrupts)
			cpu.s[X86_CS] = 11;
			cpu.s[X86_SS] = 19;
		}
	}
	if (virtual) {
		cpu.cr0 |= X86_PE | X86_PG;
		cpu.cr3 = PAGES;
		cpu.flags |= X86_VM | (which & 32 ? 3 << 12 : 0);
		cpu.cpl = 3;
		cpu.tss = 0x900;
		cpu.tssLimit = 0x6ff;
		cpu.taskWide = 1;
	}
	x86eForgetPages_();
	x86eCare_();
	for (unsigned r = 0; r < 8; r++) {
		cpu.r[r] = start[0x5000 + r] * 0x01010101u;
	}
	cpu.r[X86_SP] = which & 1 ? STACK : 0x7ff0;
	now = 0;
	device = 1;
}

#ifdef X86J_OPS
#include "jitops.inc"
#endif

int main(int argc, char** argv) {
	uint32_t const from = argc > 1 ? (uint32_t) strtoul(argv[1], NULL, 0) : 1, count = argc > 2 ? (uint32_t) strtoul(argv[2], NULL, 0) : 300;
	unsigned long bad = 0;
	uint64_t all[3] = { 0 }, compiled[3] = { 0 };   // the clocks, without pages, with them, and of virtual-8086 mode
	for (uint32_t s = from; s < from + count && bad < 5; s++) {
		seed = s * 2654435761u | 1;
		stacks = s % 8 == 5;
		downs = s % 8 == 3 || s % 8 == 6;
		unsigned const which = any(64);
		interrupts = any(2);
		model = which & 2 ? (enum X86Model) (X86_486 + any(3)) : X86_386;
		program(which);
		// Both are stopped at the same clocks, and an interrupt may come at each
		enum { STOPS = 1000 };
		static struct { struct X86 cpu; uint64_t now; uint32_t device; } was[STOPS];
		uint32_t gaps[STOPS];
		for (unsigned i = 0; i < STOPS; i++) {
			// (Small ones for some: to stop right after an instruction that lets no interrupt in is rare)
			gaps[i] = 1 + any(i % 64 ? (s % 4 ? 500 : 50) : 20000);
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
				} else if (memcmp(&was[i].cpu.r, &cpu.r, 32) || was[i].cpu.ip != cpu.ip || was[i].cpu.flags != cpu.flags || was[i].cpu.inhibit != cpu.inhibit || memcmp(&was[i].cpu.s, &cpu.s, 12) || memcmp(&was[i].cpu.base, &cpu.base, 24) || memcmp(&was[i].cpu.tlb, &cpu.tlb, sizeof(cpu.tlb)) || memcmp(&was[i].cpu.fpu, &cpu.fpu, sizeof(cpu.fpu)) || was[i].cpu.pipe != cpu.pipe || was[i].now != now || was[i].device != device) {
					bad++;
					printf("seed %u (%u, %u) stop %u, from ip %x: ip %x not %x, flags %x not %x, clock %llu not %llu, device %x not %x\n", s, which, model, i, i ? was[i - 1].cpu.ip : 0, cpu.ip, was[i].cpu.ip, cpu.flags,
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
		all[virtual ? 2 : paged] += now;
#if X86J_HERE
		compiled[virtual ? 2 : paged] += x86j_.done;
		x86j_.done = 0;
#endif
	}
	printf("%u programs, %lu differ; %.2f%% of the clocks were compiled code's, %.0f%% with pages, %.0f%% in virtual-8086 mode; %u writes to the device in short; %u turns of the 21st address line\n", count, bad, 100.0 * (double) compiled[0] / (double) (all[0] + 1), 100.0 * (double) compiled[1] / (double) (all[1] + 1), 100.0 * (double) compiled[2] / (double) (all[2] + 1), soon, turned);
#ifdef X86J_OPS
	bad += operations();
#endif
	x86jEnd();
	return bad != 0;
}
