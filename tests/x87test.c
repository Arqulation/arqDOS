/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The floating-point unit's arithmetic (Arqulators' x87.inc), on numbers of every kind with every rounding, precision and mask:
//   x87test                    whether the results are those it gave when they were compared with a chip's, on any machine
//   x87test quick [times]      whether the recompiler's shortest way comes to what the long one does
//   x87test chip [each [part parts]]    compares them now, with the x87 of the PC this runs on
// The transcendental instructions' results are compared to a last place or two: chips differ among themselves there.

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "x86.h"

static struct X86 x86;
static uint8_t memory[1 << 20];
static unsigned left;
#define AT(at) memory[(at) & 0xfffff]
#define X86P_READ8(at) AT(at)
#define X86P_READ16(at) ((uint32_t) (AT(at) | AT((at) + 1) << 8))
#define X86P_READ32(at) (X86P_READ16(at) | X86P_READ16((at) + 2) << 16)
#define X86P_WRITE8(at, data) (AT(at) = (uint8_t) (data))
#define X86P_WRITE16(at, data) (AT(at) = (uint8_t) (data), AT((at) + 1) = (uint8_t) ((data) >> 8))
#define X86P_WRITE32(at, data) (X86P_WRITE16(at, data), X86P_WRITE16((at) + 2, (data) >> 16))
#define X86P_IN8(port) ((void) (port), 0)
#define X86P_IN16(port) ((void) (port), 0)
#define X86P_IN32(port) ((void) (port), 0)
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) ((void) (n))
#define X86P_MORE (left && left--)
#define X86P_DOZE() (left = 0)
#define X86P_ACKNOWLEDGE() 0
#define X86P_ERROR() 0x75
#include "x86p.inc"
#include "x86e.inc"
enum { PROGRAM = 0x10000, DATA = 0x20000, OPERAND = 0x200 };

static uint64_t seed;
static uint64_t next(void) {
	seed += 0x9e3779b97f4a7c15;
	uint64_t z = seed;
	z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
	z = (z ^ z >> 27) * 0x94d049bb133111eb;
	return z ^ z >> 31;
}
// (Never two of these in one expression: which comes first would be the compiler's choice)
static unsigned below(unsigned most) { return (unsigned) (next() >> 32) % most; }

// A number: ordinary, near another, whole, short, at an end of the range, or none at all
static struct X87Real number(void) {
	uint64_t m = next() | (uint64_t) 1 << 63;
	unsigned e = 16383, sign = below(2) << 15;
	switch (below(4)) {
	case 0: m &= ~(uint64_t) 0 << below(64); m |= (uint64_t) 1 << 63; break;
	case 1: m = ~(uint64_t) 0 << below(64) | (uint64_t) 1 << 63; break;
	default: break;
	}
	switch (below(16)) {
	case 0: e = 0; m = 0; break;
	case 1: e = 0x7fff; m = (uint64_t) 1 << 63; break;
	case 2: e = 0x7fff; break;
	case 3: e = 0; m >>= below(64); break;
	case 4: e = below(80); break;
	case 5: e = 0x7ffe - below(80); break;
	case 6: e = below(0x8000); m &= next(); break;
	case 7: e = below(0x7fff); break;
	case 8: e = 16383 + below(20); m &= ~(uint64_t) 0 << (63 - (e - 16383)); break;
	default: e = 16383 - 40 + below(110); break;
	}
	return (struct X87Real) { m, (uint16_t) (sign | e) };
}
// What the transcendental ones may be given
static struct X87Real narrow(int least, int most) {
	uint64_t const m = next() | (uint64_t) 1 << 63;
	unsigned const sign = below(2) << 15;
	return (struct X87Real) { m, (uint16_t) (sign | (unsigned) (16383 + least + (int) below((unsigned) (most - least + 1)))) };
}

static void fresh(void) {
	memset(&x86.fpu, 0, sizeof(x86.fpu));
	unsigned const ways = below(16) << 8;
	x86.fpu.control = (uint16_t) (0x40 | ways | (below(4) ? 0x3f : below(64)));
	x86.fpu.status = (uint16_t) (next() & 0x7f00);
	unsigned const depth = below(6) ? 2 + below(5) : below(9);
	for (unsigned n = 0; n < depth; n++) {
		x87Set_(n, number());
	}
	if (depth > 1 && !below(4)) {    // two near each other
		struct X87Real r = x87Get_(0);
		uint64_t const change = next();
		r.m ^= change >> below(64) & ~((uint64_t) 1 << 63);
		unsigned const how = below(4);
		r.se ^= (uint16_t) (how << 15 | how >> 1);
		x87Set_(1, r);
	}
}

// kind: what its operand in memory is, if it has one
enum Kind { NONE, SINGLE, DOUBLE, EXTENDED, INTEGER, DECIMAL };
struct Row { const char* name; uint8_t op, byte, many, loose, kind; uint64_t sum; };
static struct Row const rows[] = {
#include "x87sums.h"
};
enum { COUNT = sizeof(rows) / sizeof(rows[0]) };

static void prepare(const struct Row* row) {
	fresh();
	if (!row->loose || !below(8)) {
		return;
	}
	x86.fpu.status &= 0x7f00;
	x86.fpu.used = 0;
	switch (row->byte) {
	case 0xf0: x87Set_(0, narrow(-70, -1)); break;
	case 0xf9: x87Set_(1, narrow(-20, 20)); x87Set_(0, narrow(-70, -3)); break;
	case 0xf1: { bool const near = below(2); struct X87Real r = narrow(near ? -1 : -300, near ? 0 : 300); r.se &= 0x7fff; x87Set_(1, narrow(-20, 20)); x87Set_(0, r); break; }
	case 0xf3: x87Set_(1, narrow(-40, 40)); x87Set_(0, narrow(-40, 40)); break;
	default: x87Set_(0, narrow(-40, below(4) ? 6 : 64)); break;
	}
}

static void operand(enum Kind kind, uint8_t* to) {
	struct X87Real const r = number();
	uint64_t data = 0;
	switch (kind) {
	case EXTENDED: memcpy(to, &r.m, 8); memcpy(to + 8, &r.se, 2); return;
	case SINGLE: case DOUBLE: {
		// (Its own ends of the range)
		unsigned const bits = kind == SINGLE ? 8 : 11, all = (1u << bits) - 1, e = r.se & 0x7fff;
		unsigned const field = below(3) ? (all >> 1) - 20 + below(60) : below(2) ? all - below(3) : below(3);
		data = (uint64_t) (r.se >> 15) << 63 | (uint64_t) (e == 0 ? 0 : e == 0x7fff ? all : field) << (63 - bits) | r.m << 1 >> (bits + 1);
		data = kind == SINGLE ? data >> 32 : data;
		break;
	}
	case DECIMAL:
		for (unsigned n = 0; n < 9; n++) {
			unsigned const both = below(100);
			to[n] = (uint8_t) (both % 10 | both / 10 << 4);
		}
		to[9] = (uint8_t) (below(2) << 7);
		return;
	default: data = below(8) ? next() : 0; data >>= below(64); data = below(2) ? -data : data; break;
	}
	memcpy(to, &data, 8);
}
// Runs it on ours: alone, or as the whole processor does with its operand
static bool runs(const struct Row* row, unsigned byte, uint8_t* data) {
	if (!row->kind) {
		x87Begin_();
		bool const known = x87Registers_(row->op, byte);
		x87End_();
		return known;
	}
	struct X87 const f = x86.fpu;
	x86ePower(X86_486);
	x86.fpu = f;
	x86eRealSegment_(X86_CS, PROGRAM >> 4);
	x86eRealSegment_(X86_DS, DATA >> 4);
	x86.ip = 0;
	memory[PROGRAM] = 0xd8 | row->op;
	memory[PROGRAM + 1] = (uint8_t) byte;
	memory[PROGRAM + 2] = OPERAND & 0xff;
	memory[PROGRAM + 3] = OPERAND >> 8;
	memcpy(memory + DATA + OPERAND, data, 16);
	left = 1;
	x86eRun();
	memcpy(data, memory + DATA + OPERAND, 16);
	return x86.ip == 4;
}

static uint64_t sum(uint64_t all, uint64_t more) { return (all ^ more) * 0x100000001b3 ^ all >> 29; }

#ifdef __x86_64__
#include <sys/mman.h>
struct Image { uint32_t control, status, tags, ip, cs, data, ds; uint8_t registers[80]; };
static uint8_t* code;
static void chip(unsigned op, unsigned byte, struct Image* image, uint8_t* data) {
	uint8_t const all[] = { 0xdd, 0x27, (uint8_t) (0xd8 | op), (uint8_t) byte, 0xdd, 0x37, 0xc3 };   // frstor [rdi], the instruction with [rsi], fnsave [rdi], ret
	memcpy(code, all, sizeof(all));
	__builtin___clear_cache((char*) code, (char*) code + sizeof(all));
	((void (*)(struct Image*, uint8_t*)) (uintptr_t) code)(image, data);
}
static struct Image imageOf(void) {
	struct Image i = { .control = x86.fpu.control, .status = x86.fpu.status };
	for (unsigned n = 0; n < 8; n++) {
		i.tags |= x86.fpu.used >> n & 1 ? 0 : 3u << 2 * n;
		struct X87Real const r = x87Get_(n);
		memcpy(i.registers + 10 * n, &r.m, 8);
		memcpy(i.registers + 10 * n + 8, &r.se, 2);
	}
	return i;
}
static struct X87Real held(const struct Image* i, unsigned n) {
	struct X87Real r = { 0, 0 };
	memcpy(&r.m, i->registers + 10 * n, 8);
	memcpy(&r.se, i->registers + 10 * n + 8, 2);
	return r;
}
static double places(struct X87Real a, struct X87Real b) {
	int const e = (a.se & 0x7fff) - (b.se & 0x7fff);
	if ((a.se ^ b.se) >> 15 || e > 1 || e < -1) {
		return 1e9;
	}
	double const d = e == 0 ? (double) (int64_t) (a.m - b.m) : e > 0 ? (double) (int64_t) ((a.m << 1) - b.m) : (double) (int64_t) (a.m - (b.m << 1));
	return fabs(d);
}
static int compare(unsigned each, unsigned part, unsigned parts) {
	code = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (code == MAP_FAILED) {
		return 2;
	}
	unsigned wrong = 0;
	for (unsigned k = part; k < COUNT; k += parts) {
		struct Row const* const row = &rows[k];
		unsigned different = 0, flags = 0;
		double most = 0;
		for (unsigned t = 0; t < each; t++) {
			seed = (uint64_t) k << 40 | t;
			prepare(row);
			unsigned const byte = row->byte + (row->many ? below(8) : 0);
			struct Image theirs = imageOf();
			struct Image const before = theirs;
			uint8_t data[16] = { 0 }, others[16];
			if (row->kind) {
				operand(row->kind, data);
			}
			memcpy(others, data, 16);
			bool const known = runs(row, byte, data);
			chip(row->op, byte, &theirs, others);
			struct Image const ours = imageOf();
			unsigned const loosely = row->loose ? 0x7dff : 0xffff;     // (the last rounding's way)
			bool ok = known && ((ours.status ^ theirs.status) & loosely) == 0 && !memcmp(data, others, 16);
			flags += !ok;
			for (unsigned n = 0; n < 8; n++) {
				unsigned const at = ((theirs.status >> 11) + n) & 7;
				bool const there = (theirs.tags >> 2 * at & 3) != 3;
				struct X87Real const a = held(&ours, n), b = held(&theirs, n);
				bool same = there == (x86.fpu.used >> at & 1) && (!there || (a.m == b.m && a.se == b.se));
				if (!same && row->loose && there && x86.fpu.used >> at & 1) {
					double const far = places(a, b);
					if (far < 1e8) {
						most = far > most ? far : most;
						same = true;
					}
				}
				ok = ok && same;
			}
			if (!ok && different++ < 2) {
				struct X87Real const a = held(&before, 0), b = held(&before, byte < 0xf0 && row->many ? byte & 7 : 1), x = held(&ours, 0), y = held(&theirs, 0);
				printf("  %s %02X: control %03X status %04X tags %04X, %04X.%016llX %04X.%016llX: status %04X not %04X, %04X.%016llX not %04X.%016llX\n", row->name, byte,
					before.control, before.status, before.tags, a.se, (unsigned long long) a.m, b.se, (unsigned long long) b.m, ours.status, theirs.status & 0xffff,
					x.se, (unsigned long long) x.m, y.se, (unsigned long long) y.m);
				if (row->kind) {
					uint64_t mine, its;
					memcpy(&mine, data, 8);
					memcpy(&its, others, 8);
					printf("    memory %02X%02X %016llX, chip %02X%02X %016llX\n", data[9], data[8], (unsigned long long) mine, others[9], others[8], (unsigned long long) its);
				}
			}
		}
		if (different || row->loose) {
			printf("%-8s %u of %u differ (%u in the status)", row->name, different, each, flags);
			printf(row->loose ? ", the rest by up to %.0f in the last place\n" : "\n", most);
		}
		wrong += different;
	}
	printf("%u differ\n", wrong);
	return wrong != 0;
}
#endif

// The recompiler's shortest way against the long one: what it does do has to be the same to the bit
static struct X87Real some(void) {
	unsigned const how = below(16);
	// (Exponents near each other, near the ends of the formats, or any; significands with few bits, many, or all ones)
	unsigned const e = how < 8 ? 0x3fff - 40 + below(80) : how < 10 ? 0x3fff - 1080 + below(120) : how < 12 ? 0x3fff + 1000 + below(60) : how == 12 ? 0x3fff - 160 + below(60) : how == 13 ? 0x3fff + 110 + below(40) : below(0x8000);
	uint64_t m = next();
	switch (below(6)) {
	case 0: m &= ~(uint64_t) 0 << 40; break;
	case 1: m &= ~(uint64_t) 0 << 11; break;
	case 2: m |= ~(uint64_t) 0 >> 1 >> below(63); break;
	case 3: m = (uint64_t) 1 << 63 | (uint64_t) 1 << below(63); break;
	default: break;
	}
	if (below(40) == 0) {
		return (struct X87Real) { 0, (uint16_t) (below(2) << 15) };
	}
	return (struct X87Real) { below(60) ? m | (uint64_t) 1 << 63 : m, (uint16_t) (below(2) << 15 | (e & 0x7fff)) };
}
static unsigned quick(unsigned times) {
	unsigned wrong = 0, done = 0, tried = 0;
	for (unsigned t = 0; t < times; t++) {
		seed = (uint64_t) 77 << 40 | t;
		memset(&x86.fpu, 0, sizeof(x86.fpu));
		x86.fpu.control = (uint16_t) (0x40 | below(4) << 8 | (below(8) ? 3 * below(2) : below(4)) << 10 | (below(4) ? 0x3f : below(64)));
		x86.fpu.status = (uint16_t) (below(8) << 11 | (next() & 0x4700) | (below(2) ? 0 : 0x20));
		// (Mostly all there but the last, which is where the next goes)
		x86.fpu.used = (uint8_t) (below(8) ? 0xff & ~(1u << x87Place_(7)) : next());
		for (unsigned n = 0; n < 8; n++) {
			struct X87Real const r = some();
			x86.fpu.m[n] = r.m;
			x86.fpu.se[n] = r.se;
		}
		if (!x87QuickMode_()) {
			continue;
		}
		static uint8_t const ops[] = { 0, 1, 4, 5, 6 };
		unsigned const op = ops[below(5)], byte = 0xc0 | below(64), all = op << 3 | (byte >> 3 & 7);
		bool const memory_ = op != 6 && below(2), gives = memory_ && op & 1 && (all & 6) == 2;
		if (memory_ && op & 1 && all & 7 && !gives) {
			continue;
		}
		uint64_t low = next(), other = 0;
		if (memory_ && !gives && below(16)) {
			// (An ordinary number of its format)
			low = op & 4 ? (low & 0x800fffffffffffff) | (uint64_t) (1023 - 30 + below(60)) << 52 : (low & 0x807fffff) | (127 - 30 + below(60)) << 23;
		}
		low = memory_ && !(op & 4) ? (uint32_t) low : low;
		tried++;
		struct X87 const was = x86.fpu;
		unsigned clocks = 0;
		uint32_t const seen = !memory_ ? x87QuickRegisters_(op, byte) : gives ? x86fQuickGive_(all, &low, &clocks) : x86fQuickTake_(all, low, &clocks);
		struct X87 got = x86.fpu;
		if (seen == X87_LONG) {
			if (memcmp(&got, &was, sizeof(got))) {
				wrong++;
				printf("quick %u: op %o left something done\n", t, all);
			}
			continue;
		}
		x87QuickEnd_(seen);
		got = x86.fpu;
		clocks = memory_ ? clocks : x87QuickTime_(op, byte);
		done++;
		x86.fpu = was;
		uint32_t high = 0;
		x87Begin_();
		unsigned const right = !memory_ ? x87Registers_(op, byte) : gives ? x86fGive_(all, &other, &high) : x86fTake_(all, low, high);
		if (gives && x87Stores_()) {
			x86fGiven_(all);
		}
		x87End_();
		if (memcmp(&got, &x86.fpu, sizeof(got)) || (gives && low != other) || clocks != right) {
			wrong++;
			if (wrong < 20) {
				printf("quick %u: op %o memory %d control %x: status %x not %x, clocks %u not %u\n", t, all, memory_, was.control, got.status, x86.fpu.status, clocks, right);
			}
		}
	}
	printf("%u of %u the shortest way, %u wrong\n", done, tried, wrong);
	return wrong + (done < tried / 4);
}

int main(int argc, char** argv) {
	if (argc > 1 && !strcmp(argv[1], "quick")) {
		return quick(argc > 2 ? (unsigned) atoi(argv[2]) : 2000000) != 0;
	}
#ifdef __x86_64__
	if (argc > 1 && !strcmp(argv[1], "chip")) {
		return compare(argc > 2 ? (unsigned) atoi(argv[2]) : 200000, argc > 4 ? (unsigned) atoi(argv[3]) : 0, argc > 4 ? (unsigned) atoi(argv[4]) : 1);
	}
#endif
	bool const print = argc > 1 && !strcmp(argv[1], "sums");
	unsigned wrong = 0;
	for (unsigned k = 0; k < COUNT; k++) {
		struct Row const* const row = &rows[k];
		uint64_t all = 0;
		for (unsigned t = 0; t < 20000; t++) {
			seed = (uint64_t) k << 40 | t;
			prepare(row);
			unsigned const byte = row->byte + (row->many ? below(8) : 0);
			uint8_t data[16] = { 0 };
			if (row->kind) {
				operand(row->kind, data);
			}
			runs(row, byte, data);
			uint64_t stored[2];
			memcpy(stored, data, 16);
			all = sum(sum(all, stored[0]), stored[1]);
			all = sum(all, (uint64_t) x86.fpu.status << 8 | x86.fpu.used);
			for (unsigned n = 0; n < 8; n++) {
				all = sum(sum(all, x86.fpu.m[n]), x86.fpu.se[n]);
			}
		}
		if (print) {
			printf("\t{ \"%s\", %u, 0x%02x, %u, %u, %u, 0x%016llx },\n", row->name, row->op, row->byte, row->many, row->loose, row->kind, (unsigned long long) all);
		} else if (all != row->sum) {
			printf("%s: %016llx, not %016llx\n", row->name, (unsigned long long) all, (unsigned long long) row->sum);
			wrong++;
		}
	}
	if (!print) {
		printf("x87test: %u of %u instructions differ\n", wrong, (unsigned) COUNT);
	}
	return wrong != 0;
}
