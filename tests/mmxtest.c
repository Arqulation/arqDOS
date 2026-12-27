/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// MMX's operations, each with many operands: beside a real processor's where this runs on one, and elsewhere by what one made of them

#include "x86.h"

#include <stdio.h>
#include <string.h>

static struct X86 cpu;
static uint32_t nothing(void) { return 0; }
#define x86 cpu
#define X86P_READ8(at) ((void) (at), nothing())
#define X86P_READ16(at) ((void) (at), nothing())
#define X86P_READ32(at) ((void) (at), nothing())
#define X86P_WRITE8(at, data) ((void) (at), (void) (data))
#define X86P_WRITE16(at, data) ((void) (at), (void) (data))
#define X86P_WRITE32(at, data) ((void) (at), (void) (data))
#define X86P_IN8(port) ((void) (port), nothing())
#define X86P_IN16(port) ((void) (port), nothing())
#define X86P_IN32(port) ((void) (port), nothing())
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) ((void) (n))
#define X86P_MORE false
#define X86P_DOZE() ((void) 0)
#define X86P_ERROR() 0x75
#define X86P_ACKNOWLEDGE() 0x20
#include "x86p.inc"
#include "x86e.inc"

#if defined(__x86_64__) && defined(__linux__)
#include <sys/mman.h>
#define REAL 1
#else
#define REAL 0
#endif

static uint64_t seed = 1;
static uint64_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return seed * 0x9e3779b97f4a7c15u;
}
// Often a value at an edge, in some of its parts
static uint64_t operand(void) {
	static uint64_t const edges[] = { 0, 0xffffffffffffffff, 0x8000800080008000, 0x7fff7fff7fff7fff, 0x8080808080808080, 0x7f7f7f7f7f7f7f7f, 0x8000000080000000, 0x0001000100010001 };
	uint64_t const mask = any() | any();
	return (any() & mask) | (edges[any() >> 61] & ~mask);
}

int main(void) {
	uint64_t hash = 1;
	unsigned wrong = 0;
#if REAL
	uint8_t* const code = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (code == MAP_FAILED) {
		return 1;
	}
#endif
	for (unsigned op = 0x60; op < 0x100; op++) {
		if (!x86mIs_(op) || x86mIsShift_(op) || op == 0x6e || op == 0x6f || op == 0x7e || op == 0x7f || op == 0x77) {
			continue;
		}
#if REAL
		// movq mm0, [rdi]; movq mm1, [rsi]; the operation; movq [rdi], mm0; emms; ret
		uint8_t const now[] = { 0x0f, 0x6f, 0x07, 0x0f, 0x6f, 0x0e, 0x0f, (uint8_t) op, 0xc1, 0x0f, 0x7f, 0x07, 0x0f, 0x77, 0xc3 };
		memcpy(code, now, sizeof(now));
		void (*run)(uint64_t*, const uint64_t*);
		memcpy(&run, &code, sizeof(run));
#endif
		bool const shifts = op > 0xd0 && (op & 15) && (op & 15) < 4;
		for (unsigned n = 0; n < 20000; n++) {
			uint64_t const a = operand(), b = shifts && n & 3 ? any() >> 57 : operand(), made = x86mOperate_(op, a, b);
			hash = (hash ^ made) * 1099511628211u;
			hash ^= hash >> 29;
#if REAL
			uint64_t real = a;
			run(&real, &b);
			if (real != made && wrong++ < 10) {
				printf("mmxtest: %02x of %016llx and %016llx is %016llx, not %016llx\n", op, (unsigned long long) a, (unsigned long long) b, (unsigned long long) real, (unsigned long long) made);
			}
#endif
		}
	}
	if (hash != 0xf924fbf27ae7956a) {
		printf("mmxtest: %016llx is another sum\n", (unsigned long long) hash);
		wrong++;
	}
	printf("mmxtest: %s\n", wrong ? "FAILED" : "MMX is as a real processor has it");
	return wrong != 0;
}
