/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 80386's protected mode, pages, virtual-8086 mode and debug registers, rule by rule, as Intel's 386 DX Programmer's Reference Manual
// (230985-003) has them: each test sets a processor up, runs an instruction or a few, and looks at what became of it. With 486 it is an
// 80486, which has to do all of that too, and what its own manual adds.

#include "x86.h"

#include <stdio.h>
#include <string.h>

static struct X86 cpu;
static uint8_t memory[1 << 21];
static unsigned left;
static enum X86Model model;

#define x86 cpu
#define AT(at) memory[(at) & 0x1fffff]
#define X86P_READ8(at) AT(at)
#define X86P_READ16(at) ((uint32_t) (AT(at) | AT((at) + 1) << 8))
#define X86P_READ32(at) (X86P_READ16(at) | X86P_READ16((at) + 2) << 16)
#define X86P_WRITE8(at, data) (AT(at) = (uint8_t) (data))
#define X86P_WRITE16(at, data) (AT(at) = (uint8_t) (data), AT((at) + 1) = (uint8_t) ((data) >> 8))
#define X86P_WRITE32(at, data) (X86P_WRITE16(at, data), X86P_WRITE16((at) + 2, (data) >> 16))
#define X86P_IN8(port) ((void) (port), 0x5a)
#define X86P_IN16(port) ((void) (port), 0x5aa5)
#define X86P_IN32(port) ((void) (port), 0x5aa55aa5u)
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) ((void) (n))
#define X86P_MORE (left && left--)
#define X86P_DOZE() (left = 0)
#define X86P_ERROR() 0x75
#define X86P_ACKNOWLEDGE() 0x40
#include "x86p.inc"
#include "x86e.inc"

static int failures, checks;
#define CHECK(what) do { checks++; if (!(what)) { printf("%s:%d: %s (ip %x cs %x ss %x sp %x cpl %d flags %x top %x %x %x)\n", __FILE__, __LINE__, #what, \
	cpu.ip, cpu.s[1], cpu.s[2], cpu.r[4], cpu.cpl, cpu.flags, top(0), top(1), top(2)); failures++; } } while (0)

enum {
	GDT = 0x1000, LDT = 0x2000, IDT = 0x3000, TSS = 0x4000, TSS2 = 0x4200, TSS3 = 0x4400, DIRECTORY = 0x90000, TABLE0 = 0x91000,
	START = 0x100, HANDLER = 0x8000,
};
// The GDT's selectors. Code and data of a level are at (level + 1) * 10000h, stacks at 50000h + level * 1000h, all of them 32-bit
enum {
	CODE = 0x08, DATA = 0x28, STACK = 0x48, OPEN0 = 0x68, ABSENT = 0x70, READONLY = 0x78, HIDDEN = 0x80, DOWN = 0x88, DOWN16 = 0x90,
	T1 = 0x98, T2 = 0xa0, TABLE = 0xa8, GATE0 = 0xb0, GATE3 = 0xb8, TASKGATE = 0xc0, BIG = 0xc8, CODE16 = 0xd0, STACK16 = 0xd8, GATE16 = 0xe0,
	T3 = 0xe8, INNER16 = 0xf0, LAST = 0xf8,
};
#define C(level) ((uint32_t) (CODE + 8 * (level) + (level)))
#define D(level) ((uint32_t) (DATA + 8 * (level) + (level)))
#define S(level) ((uint32_t) (STACK + 8 * (level) + (level)))
enum { UD = 6, DF = 8, TS = 10, NP = 11, SS = 12, GP = 13, PF = 14 };

static void word(uint32_t at, uint32_t data) { X86P_WRITE16(at, data); }
static void dword(uint32_t at, uint32_t data) { X86P_WRITE32(at, data); }
static uint32_t get(uint32_t at) { return X86P_READ32(at); }
static uint32_t get16(uint32_t at) { return X86P_READ16(at); }
static void describe(uint32_t at, uint32_t base, uint32_t limit, uint32_t access, uint32_t more) {
	dword(at, (limit & 0xffff) | base << 16);
	dword(at + 4, (base >> 16 & 0xff) | access << 8 | (limit & 0xf0000) | more << 20 | (base & 0xff000000));
}
static void gate(uint32_t at, uint32_t selector, uint32_t offset, unsigned words, uint32_t access) {
	dword(at, (offset & 0xffff) | selector << 16);
	dword(at + 4, words | access << 8 | (offset & 0xffff0000));
}
static uint32_t top(unsigned n) { return get(cpu.base[X86_SS] + cpu.r[X86_SP] + 4 * n); }
static uint32_t top16(unsigned n) { return get16(cpu.base[X86_SS] + ((cpu.r[X86_SP] + 2 * n) & 0xffff)); }
static uint8_t access(uint32_t selector) { return memory[GDT + (selector & 0xfff8) + 5]; }

static void put(unsigned segment, uint32_t selector) {
	struct X86eDescriptor const d = x86eDescriptor_(GDT + (selector & 0xfff8));
	x86eCache_(segment, selector, &d);
}
static void fresh(unsigned level) {
	memset(memory, 0, 0x94000);
	x86ePower(model);
	for (unsigned n = 0; n < 4; n++) {
		describe(GDT + CODE + 8 * n, 0x10000 + 0x10000 * n, 0xffff, 0x9a | n << 5, 4);
		describe(GDT + DATA + 8 * n, 0x10000 + 0x10000 * n, 0xffff, 0x92 | n << 5, 4);
		describe(GDT + STACK + 8 * n, 0x50000 + 0x1000 * n, 0xfff, 0x92 | n << 5, 4);
	}
	describe(GDT + OPEN0, 0x10000, 0xffff, 0x9e, 4);
	describe(GDT + ABSENT, 0x40000, 0xffff, 0x72, 4);
	describe(GDT + READONLY, 0x40000, 0xffff, 0xf0, 4);
	describe(GDT + HIDDEN, 0x40000, 0xffff, 0xf8, 4);
	describe(GDT + DOWN, 0x60000, 0xefff, 0xf6, 4);
	describe(GDT + DOWN16, 0x60000, 0xefff, 0xf6, 0);
	describe(GDT + T1, TSS, 0x7f, 0x8b, 0);
	describe(GDT + T2, TSS2, 0x7f, 0xe9, 0);
	describe(GDT + T3, TSS3, 43, 0xe1, 0);
	describe(GDT + TABLE, LDT, 15, 0x82, 0);
	gate(GDT + GATE0, C(0), 0x1234, 0, 0x8c);
	gate(GDT + GATE3, C(0), 0x1234, 2, 0xec);
	gate(GDT + GATE16, C(0), 0x77771234, 2, 0xe4);
	gate(GDT + TASKGATE, T2, 0, 0, 0xe5);
	describe(GDT + BIG, 0, 0xfffff, 0xf2, 12);
	describe(GDT + CODE16, 0x40000, 0xffff, 0xfa, 0);
	describe(GDT + STACK16, 0x53000, 0xffff, 0xf2, 0);
	describe(GDT + INNER16, 0x50000, 0xffff, 0x92, 0);
	describe(LDT + 8, 0x40000, 0x2ff, 0xf2, 4);
	for (unsigned n = 0; n < 0x42; n++) {
		gate(IDT + 8 * n, C(0), HANDLER + n, 0, n == 0x41 ? 0xef : 0x8e);
	}
	for (unsigned n = 0; n < 3; n++) {
		dword(TSS + 4 + 8 * n, 0xf00);
		dword(TSS + 8 + 8 * n, S(n));
		dword(TSS2 + 4 + 8 * n, 0xf00);
		dword(TSS2 + 8 + 8 * n, S(n));
		word(TSS3 + 2 + 4 * n, 0xf00);
		word(TSS3 + 4 + 4 * n, S(n));
	}
	dword(TSS + 0x64, 0xffff0000);
	dword(TSS2 + 0x64, 0xffff0000);
	// The other tasks, at level 3: an 80386's and an 80286's
	dword(TSS2 + 0x20, 0x400);
	dword(TSS2 + 0x24, 0x202);
	word(TSS3 + 14, 0x400);
	word(TSS3 + 16, 0x202);
	for (unsigned n = 0; n < 8; n++) {
		dword(TSS2 + 0x28 + 4 * n, n == X86_SP ? 0x800 : 0x11110 + n);
		word(TSS3 + 18 + 2 * n, n == X86_SP ? 0x800 : 0x1110 + n);
	}
	static uint8_t const order[] = { 0, 1, 2, 0 };
	for (unsigned n = 0; n < 4; n++) {
		uint32_t const s = order[n] == 1 ? C(3) : order[n] == 2 ? S(3) : D(3);
		dword(TSS2 + 0x48 + 4 * n, s);
		word(TSS3 + 34 + 2 * n, s);
	}
	dword(TSS2 + 0x60, TABLE);
	word(TSS3 + 42, TABLE);

	cpu.cr0 = X86_PE | X86_ET;
	cpu.gdt = GDT;
	cpu.gdtLimit = LAST - 1;
	cpu.idt = IDT;
	cpu.idtLimit = 0x42 * 8 - 1;
	cpu.tr = T1;
	cpu.tss = TSS;
	cpu.tssLimit = 0x7f;
	cpu.taskWide = 1;
	cpu.ldtr = TABLE;
	cpu.ldt = LDT;
	cpu.ldtLimit = 15;
	put(X86_CS, C(level));
	put(X86_SS, S(level));
	put(X86_DS, D(3));
	put(X86_ES, D(3));
	x86pNoSegment_(X86_FS, 0);
	x86pNoSegment_(X86_GS, 0);
	cpu.cpl = (uint8_t) level;
	cpu.r[X86_SP] = 0x800;
	cpu.ip = START;
}
// Runs so many instructions, the first being these bytes, which go where the segment has them: not through pages
static void run(unsigned count, unsigned size, const char* bytes) {
	for (unsigned n = 0; n < size; n++) {
		AT(cpu.base[X86_CS] + cpu.ip + n) = (uint8_t) bytes[n];
	}
	left = count;
	x86eRun();
}
#define RUN(bytes) run(1, sizeof(bytes) - 1, bytes)
// The fault's handler was reached with this error code and with the instruction to run again, which won't stop for its address then
static bool faulted(unsigned vector, uint32_t code, unsigned level) {
	return cpu.ip == HANDLER + vector && !cpu.cpl && cpu.s[X86_CS] == C(0) && top(0) == code && top(1) == START && top(2) == C(level) && top(3) & X86_RF &&
		cpu.r[X86_SP] == (level ? 0xf00u - 24 : 0x800u - 16) && (!level || (top(4) == 0x800 && top(5) == S(level)));
}
#define FAULTS(level, bytes, vector, code) do { fresh(level); RUN(bytes); CHECK(faulted(vector, code, level)); } while (0)
#define FAULTS_WITH(level, setup, bytes, vector, code) do { fresh(level); setup; RUN(bytes); CHECK(faulted(vector, code, level)); } while (0)
#define AX(value) (cpu.r[X86_AX] = (value))

static void segments(void) {
	// MOV DS, AX, and FS
	fresh(3); AX(D(3)); memory[GDT + (D(3) & ~7u) + 5] = 0xf2; RUN("\x8e\xd8");
	CHECK(cpu.ip == START + 2 && cpu.s[X86_DS] == D(3) && cpu.base[X86_DS] == 0x40000 && access(D(3)) == 0xf3);
	fresh(3); AX(BIG); RUN("\x8e\xe0"); CHECK(cpu.s[X86_FS] == BIG && cpu.limit[X86_FS] == 0xffffffff && !cpu.base[X86_FS]);
	fresh(3); AX(3); RUN("\x8e\xe8"); CHECK(cpu.ip == START + 2 && cpu.s[X86_GS] == 3 && !cpu.rights[X86_GS]);
	fresh(3); AX(0x0f); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2 && cpu.limit[X86_DS] == 0x2ff);
	FAULTS_WITH(3, AX(D(2)), "\x8e\xd8", GP, D(2) & ~3u);
	FAULTS_WITH(3, AX(D(2)), "\x8e\xe0", GP, D(2) & ~3u);
	FAULTS_WITH(1, AX(D(1) | 3), "\x8e\xd8", GP, D(1) & ~3u);
	FAULTS_WITH(3, AX(LAST), "\x8e\xd8", GP, LAST);
	FAULTS_WITH(3, AX(HIDDEN), "\x8e\xd8", GP, HIDDEN);
	FAULTS_WITH(3, AX(GATE3), "\x8e\xd8", GP, GATE3);
	FAULTS_WITH(3, AX(ABSENT), "\x8e\xd8", NP, ABSENT);
	// MOV SS, AX
	fresh(3); AX(D(3)); RUN("\x8e\xd0"); CHECK(cpu.ip == START + 2 && cpu.s[X86_SS] == D(3));
	FAULTS_WITH(3, AX(0), "\x8e\xd0", GP, 0);
	FAULTS_WITH(0, AX(D(3)), "\x8e\xd0", GP, D(3) & ~3u);
	FAULTS_WITH(3, AX(READONLY | 3), "\x8e\xd0", GP, READONLY);
	FAULTS_WITH(3, AX(ABSENT | 3), "\x8e\xd0", SS, ABSENT);
	// POP DS that fails, and LFS
	fresh(3); dword(0x53800, ABSENT); RUN("\x1f"); CHECK(faulted(NP, ABSENT, 3));
	fresh(3); dword(0x40010, 0x77777); dword(0x40014, D(0)); RUN("\x0f\xb4\x1d\x10\x00\x00\x00"); CHECK(faulted(GP, D(0), 3) && !cpu.r[X86_BX]);
	fresh(3); dword(0x40010, 0x77777); dword(0x40014, D(3)); RUN("\x0f\xb4\x1d\x10\x00\x00\x00"); CHECK(cpu.r[X86_BX] == 0x77777 && cpu.s[X86_FS] == D(3));

	// Limits and rights
	FAULTS_WITH(3, cpu.limit[X86_DS] = 0x1ff, "\xa1\xfd\x01\x00\x00", GP, 0);
	fresh(3); cpu.limit[X86_DS] = 0x1ff; RUN("\xa1\xfc\x01\x00\x00"); CHECK(cpu.ip == START + 5);
	FAULTS(3, "\xa1\xff\xff\xff\xff", GP, 0);
	FAULTS_WITH(3, put(X86_DS, READONLY | 3), "\xa3\x10\x00\x00\x00", GP, 0);
	FAULTS_WITH(3, put(X86_DS, DOWN | 3), "\xa1\xff\xef\x00\x00", GP, 0);
	fresh(3); put(X86_DS, DOWN | 3); RUN("\xa1\x00\xf0\x00\x00"); CHECK(cpu.ip == START + 5);
	fresh(3); put(X86_DS, DOWN | 3); RUN("\xa1\xfe\xff\x00\x00"); CHECK(cpu.ip == START + 5);       // (up to 4 GB,
	FAULTS_WITH(3, put(X86_DS, DOWN16 | 3), "\xa1\xfe\xff\x00\x00", GP, 0);                            // or 64 KB)
	FAULTS(3, "\x2e\xa3\x10\x00\x00\x00", GP, 0);
	FAULTS(3, "\x64\xa1\x10\x00\x00\x00", GP, 0);
	FAULTS(3, "\x36\xa1\xfe\x0f\x00\x00", SS, 0);
	fresh(3); cpu.r[X86_SP] = 0x1003; RUN("\x50"); CHECK(cpu.ip == HANDLER + SS && top(0) == 0 && top(4) == 0x1003);
	fresh(3); cpu.limit[X86_CS] = START; RUN("\xb0\x01"); CHECK(cpu.ip == HANDLER + GP && !(cpu.r[X86_AX] & 0xff));
	// The size of a segment's operands and addresses, and of its stack
	fresh(3); put(X86_CS, CODE16 | 3); RUN("\xb8\x34\x12\x90\x90"); CHECK(cpu.ip == START + 3 && cpu.r[X86_AX] == 0x1234);
	fresh(3); put(X86_CS, CODE16 | 3); RUN("\x66\xb8\x34\x12\x78\x56"); CHECK(cpu.ip == START + 6 && cpu.r[X86_AX] == 0x56781234);
	fresh(3); put(X86_SS, STACK16 | 3); cpu.r[X86_SP] = 0x99990000; AX(0x12345678); RUN("\x50"); CHECK(cpu.r[X86_SP] == 0x9999fffc && get(0x62ffc) == 0x12345678);
}

static void transfers(void) {
	fresh(3); RUN("\xea\x34\x12\x00\x00\x20\x00"); CHECK(cpu.ip == 0x1234 && cpu.s[X86_CS] == C(3));
	fresh(3); RUN("\x9a\x34\x12\x00\x00\x23\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x7f8 && top(0) == START + 7 && top(1) == C(3));
	fresh(3); RUN("\x66\x9a\x34\x12\x23\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x7fc && top16(0) == START + 6 && top16(1) == C(3));
	fresh(3); RUN("\x9a\x34\x12\x00\x00\x68\x00"); CHECK(cpu.ip == 0x1234 && cpu.cpl == 3 && cpu.s[X86_CS] == (OPEN0 | 3));
	fresh(3); RUN("\xea\x34\x12\x00\x00\xd3\x00"); CHECK(cpu.ip == 0x1234 && !(cpu.rights[X86_CS] & X86_BIG));
	FAULTS(3, "\xea\x34\x12\x00\x00\x00\x00", GP, 0);
	FAULTS(3, "\xea\x34\x12\x00\x00\x08\x00", GP, 0x08);
	FAULTS(0, "\xea\x34\x12\x00\x00\x20\x00", GP, 0x20);
	FAULTS(1, "\xea\x34\x12\x00\x00\x12\x00", GP, 0x10);
	FAULTS_WITH(3, memory[GDT + CODE + 24 + 5] &= 0x7f, "\xea\x34\x12\x00\x00\x20\x00", NP, 0x20);
	FAULTS(3, "\xea\x34\x12\x01\x00\x20\x00", GP, 0);

	// Through call gates: a 32-bit one, back again, and a 16-bit one
	fresh(3); dword(0x53800, 0xaaaaaaaa); dword(0x53804, 0xbbbbbbbb); RUN("\x9a\x00\x00\x00\x00\xb8\x00");
	CHECK(cpu.ip == 0x1234 && !cpu.cpl && cpu.s[X86_CS] == C(0) && cpu.s[X86_SS] == S(0) && cpu.r[X86_SP] == 0xf00 - 24);
	CHECK(top(0) == START + 7 && top(1) == C(3) && top(2) == 0xaaaaaaaa && top(3) == 0xbbbbbbbb && top(4) == 0x800 && top(5) == S(3));
	put(X86_ES, D(0)); put(X86_FS, D(1)); put(X86_GS, OPEN0); run(1, 3, "\xca\x08\x00");
	CHECK(cpu.ip == START + 7 && cpu.cpl == 3 && cpu.s[X86_SS] == S(3) && cpu.r[X86_SP] == 0x808 && cpu.s[X86_DS] == D(3));
	CHECK(!cpu.s[X86_ES] && !cpu.rights[X86_ES] && !cpu.s[X86_FS] && cpu.s[X86_GS] == OPEN0);
	fresh(3); word(0x53800, 0xaaaa); word(0x53802, 0xbbbb); RUN("\x9a\x00\x00\x00\x00\xe0\x00");
	CHECK(cpu.ip == 0x1234 && !cpu.cpl && cpu.r[X86_SP] == 0xf00 - 12 && top16(0) == START + 7 && top16(1) == C(3) && top16(2) == 0xaaaa && top16(3) == 0xbbbb && top16(4) == 0x800 && top16(5) == S(3));
	fresh(3); dword(TSS + 8, INNER16); dword(TSS + 4, 0x55550f00); cpu.r[X86_SP] = 0x800; RUN("\x9a\x00\x00\x00\x00\xb8\x00");
	CHECK(cpu.ip == 0x1234 && (cpu.r[X86_SP] & 0xffff) == 0xf00 - 24 && cpu.s[X86_SS] == INNER16);
	fresh(0); RUN("\x9a\x00\x00\x00\x00\xb0\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x7f8);
	fresh(0); RUN("\xea\x00\x00\x00\x00\xb0\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x800);
	FAULTS(3, "\x9a\x00\x00\x00\x00\xb0\x00", GP, GATE0);
	FAULTS(3, "\xea\x00\x00\x00\x00\xb8\x00", GP, 0x08);
	FAULTS_WITH(3, gate(GDT + GATE3, C(0), 0x1234, 0, 0x6c), "\x9a\x00\x00\x00\x00\xb8\x00", NP, GATE3);
	FAULTS_WITH(3, gate(GDT + GATE3, D(0), 0, 0, 0xec), "\x9a\x00\x00\x00\x00\xb8\x00", GP, D(0));
#define GATE1 gate(GDT + GATE3, C(1), 0x1234, 0, 0xec)
	FAULTS_WITH(3, GATE1; dword(TSS + 16, S(2)), "\x9a\x00\x00\x00\x00\xb8\x00", TS, S(2) & ~3u);
	FAULTS_WITH(3, GATE1; memory[GDT + (S(1) & ~7u) + 5] &= 0x7f, "\x9a\x00\x00\x00\x00\xb8\x00", SS, S(1) & ~3u);

	// RETF
	fresh(3); dword(0x53800, 0x1234); dword(0x53804, C(3)); RUN("\xcb"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x808);
	fresh(3); dword(0x53804, C(0)); RUN("\xcb"); CHECK(faulted(GP, C(0), 3));
	fresh(0); dword(0x50800, 0x1234); dword(0x50804, C(3)); dword(0x50808, 0x700); dword(0x5080c, S(3)); RUN("\xcb");
	CHECK(cpu.ip == 0x1234 && cpu.cpl == 3 && cpu.r[X86_SP] == 0x700 && cpu.s[X86_SS] == S(3));
	fresh(0); dword(0x50804, C(3)); dword(0x5080c, S(2)); RUN("\xcb"); CHECK(cpu.ip == HANDLER + GP && top(0) == (S(2) & ~3u) && !cpu.cpl);
}

static void interrupts(void) {
	fresh(3); cpu.flags = 0x302 | X86_NT; RUN("\xcd\x41");       // a trap gate: IF stays
	CHECK(cpu.ip == HANDLER + 0x41 && !cpu.cpl && cpu.flags == 0x202 && cpu.r[X86_SP] == 0xf00 - 20);
	CHECK(top(0) == START + 2 && top(1) == C(3) && top(2) == (0x302u | X86_NT) && top(3) == 0x800 && top(4) == S(3));
	dword(0x50000 + 0xf00 - 12, 0x3202); run(1, 1, "\xcf");
	CHECK(cpu.ip == START + 2 && cpu.cpl == 3 && cpu.flags == 0x3202 && cpu.r[X86_SP] == 0x800 && cpu.s[X86_SS] == S(3));
	fresh(0); cpu.flags = 0x202; RUN("\xcd\x40"); CHECK(cpu.ip == HANDLER + 0x40 && cpu.flags == 2 && cpu.r[X86_SP] == 0x800 - 12);
	fresh(3); gate(IDT + 8 * 0x41, C(0), 0x8041, 0, 0xe7); RUN("\xcd\x41"); CHECK(cpu.ip == 0x8041 && cpu.r[X86_SP] == 0xf00 - 10 && top16(0) == START + 2 && top16(3) == 0x800);
	FAULTS(3, "\xcd\x40", GP, 0x40 * 8 + 2);
	FAULTS(3, "\xcd\x42", GP, 0x42 * 8 + 2);
	FAULTS_WITH(3, memory[IDT + 0x41 * 8 + 5] &= 0x7f, "\xcd\x41", NP, 0x41 * 8 + 2);
	FAULTS_WITH(3, word(IDT + 0x41 * 8 + 2, D(0)), "\xcd\x41", GP, D(0));
	fresh(3); cpu.flags = 0x202; cpu.irq = 1; RUN("\x90"); CHECK(cpu.ip == HANDLER + 0x40 && top(0) == START && !(top(2) & X86_RF) && cpu.r[X86_SP] == 0xf00 - 20);
	fresh(3); cpu.flags = 0x102; run(2, 1, "\x90"); CHECK(cpu.ip == HANDLER + 1 && top(0) == START + 1 && top(2) == 0x102 && cpu.dr[6] & 0x4000);
	fresh(0); AX(ABSENT); memory[IDT + NP * 8 + 5] &= 0x7f; RUN("\x8e\xd8"); CHECK(faulted(DF, 0, 0));
	fresh(0); AX(ABSENT); cpu.idtLimit = 0; RUN("\x8e\xd8"); CHECK(cpu.shut && cpu.halted && cpu.ip == START);
}

static void trusted(void) {
	static const struct { char bytes[4]; uint8_t size; } io[] = {
		{ "\xe4\x60", 2 }, { "\xe6\x60", 2 }, { "\xec", 1 }, { "\xef", 1 }, { "\x6c", 1 }, { "\x6f", 1 },
	}, flag[] = { { "\xfa", 1 }, { "\xfb", 1 } }, zero[] = {
		{ "\xf4", 1 }, { "\x0f\x06", 2 }, { "\x0f\x01\xf0", 3 }, { "\x0f\x01\x17", 3 }, { "\x0f\x01\x1f", 3 }, { "\x0f\x00\xd0", 3 }, { "\x0f\x00\xd8", 3 },
		{ "\x0f\x20\xc0", 3 }, { "\x0f\x22\xd8", 3 }, { "\x0f\x21\xf8", 3 }, { "\x0f\x23\xc0", 3 },
	};
	for (unsigned n = 0; n < sizeof(io) / sizeof(*io); n++) {
		fresh(3); cpu.r[X86_DX] = 0x60; cpu.flags = 0x2002; run(1, io[n].size, io[n].bytes); CHECK(faulted(GP, 0, 3));
		fresh(3); cpu.r[X86_DX] = 0x60; cpu.flags = 0x3002; run(1, io[n].size, io[n].bytes); CHECK(cpu.ip == START + 0u + io[n].size);
		fresh(3); cpu.r[X86_DX] = 0x60; word(TSS + 0x66, 0x68); run(1, io[n].size, io[n].bytes); CHECK(cpu.ip == START + 0u + io[n].size);       // the map lets it
		fresh(3); cpu.r[X86_DX] = 0x60; word(TSS + 0x66, 0x68); memory[TSS + 0x68 + 12] = 1; run(1, io[n].size, io[n].bytes); CHECK(faulted(GP, 0, 3));
	}
	// Each of a port's bytes has its bit, a byte past the map is needed, and an 80286's task has no map
	fresh(3); cpu.r[X86_DX] = 0x5e; word(TSS + 0x66, 0x68); memory[TSS + 0x68 + 12] = 2; RUN("\xed"); CHECK(faulted(GP, 0, 3));
	fresh(3); cpu.r[X86_DX] = 0x5e; word(TSS + 0x66, 0x68); memory[TSS + 0x68 + 12] = 2; RUN("\x66\xed"); CHECK(cpu.ip == START + 2);
	fresh(3); cpu.r[X86_DX] = 0xb7; word(TSS + 0x66, 0x68); RUN("\xec"); CHECK(cpu.ip == START + 1);
	fresh(3); cpu.r[X86_DX] = 0xb8; word(TSS + 0x66, 0x68); RUN("\xec"); CHECK(faulted(GP, 0, 3));
	fresh(3); cpu.taskWide = 0; dword(TSS + 4, 0x480f00); word(TSS + 2, 0xf00); word(TSS + 4, S(0)); word(TSS + 0x66, 0x68); RUN("\xec"); CHECK(cpu.ip == HANDLER + GP);
	for (unsigned n = 0; n < 2; n++) {
		fresh(3); cpu.flags = 0x2002; run(1, 1, flag[n].bytes); CHECK(faulted(GP, 0, 3));
		fresh(3); cpu.flags = 0x3002; run(1, 1, flag[n].bytes); CHECK(cpu.ip == START + 1);
	}
	for (unsigned n = 0; n < sizeof(zero) / sizeof(*zero); n++) {
		fresh(1); cpu.flags = 0x3002; run(1, zero[n].size, zero[n].bytes); CHECK(faulted(GP, 0, 1));
	}
	fresh(3); dword(0x53800, 0x7202); cpu.flags = 0x2002; RUN("\x9d"); CHECK(cpu.flags == 0x6002 && cpu.ip == START + 1);
	fresh(3); dword(0x53800, 0x0002); cpu.flags = 0x3202; RUN("\x9d"); CHECK(cpu.flags == 0x3002);
	fresh(0); dword(0x50800, 0x37202); RUN("\x9d"); CHECK(cpu.flags == 0x7202);              // (POPFD leaves VM and RF)
	fresh(0); RUN("\x0f\x22\xc0"); CHECK(cpu.cr0 == X86_ET && cpu.ip == START + 3);           // (MOV CR0 can leave)
	FAULTS_WITH(0, AX(0x80000000), "\x0f\x22\xc0", GP, 0);
}

static void system(void) {
	fresh(0); cpu.ldtr = 0; cpu.ldtLimit = 0; AX(TABLE); RUN("\x0f\x00\xd0"); CHECK(cpu.ldtr == TABLE && cpu.ldt == LDT && cpu.ldtLimit == 15);
	FAULTS_WITH(0, AX(T2), "\x0f\x00\xd0", GP, T2);
	fresh(0); AX(T2); RUN("\x0f\x00\xd8"); CHECK(cpu.tr == T2 && cpu.tss == TSS2 && access(T2) == 0xeb && cpu.taskWide);
	fresh(0); AX(T3); RUN("\x0f\x00\xd8"); CHECK(cpu.tr == T3 && access(T3) == 0xe3 && !cpu.taskWide);
	FAULTS_WITH(0, AX(T1), "\x0f\x00\xd8", GP, T1);              // (busy)
	fresh(3); RUN("\x0f\x00\xc8"); CHECK(cpu.r[X86_AX] == T1);

	static const struct { uint16_t selector; uint8_t level, lar, lsl, verr, verw; } looks[] = {
		{ D(3), 3, 1, 1, 1, 1 }, { D(0), 3, 0, 0, 0, 0 }, { READONLY, 3, 1, 1, 1, 0 }, { HIDDEN, 3, 1, 1, 0, 0 }, { OPEN0, 3, 1, 1, 1, 0 },
		{ GATE3, 3, 1, 0, 0, 0 }, { T2, 3, 1, 1, 0, 0 }, { T3, 3, 1, 1, 0, 0 }, { 0, 0, 0, 0, 0, 0 }, { LAST, 0, 0, 0, 0, 0 }, { BIG, 3, 1, 1, 1, 1 },
	};
	for (unsigned n = 0; n < sizeof(looks) / sizeof(*looks); n++) {
		uint32_t const s = looks[n].selector, high = get(GDT + s % LAST / 8 * 8 + 4);
		uint32_t const limit = s == BIG ? 0xffffffff : s == T2 ? 0x7f : s == T3 ? 43 : 0xffff;
#define LOOK(bytes, yes, value) do { fresh(looks[n].level); AX(s); cpu.r[X86_BX] = 0x5555; cpu.flags = yes ? 2 : 0x42; RUN(bytes); \
		CHECK(cpu.ip == START + 3 && cpu.flags == (yes ? 0x42 : 2) && cpu.r[X86_BX] == (yes ? (value) : 0x5555u)); } while (0)
		LOOK("\x0f\x02\xd8", looks[n].lar, high & 0x00f0ff00);
		LOOK("\x0f\x03\xd8", looks[n].lsl, limit);
		LOOK("\x0f\x00\xe0", looks[n].verr, 0x5555u);
		LOOK("\x0f\x00\xe8", looks[n].verw, 0x5555u);
	}
	fresh(3); AX(D(0)); cpu.r[X86_BX] = 3; RUN("\x63\xd8"); CHECK(cpu.r[X86_AX] == (D(0) | 3) && cpu.flags & X86_ZF);
	fresh(3); AX(D(3)); cpu.r[X86_BX] = 1; RUN("\x63\xd8"); CHECK(cpu.r[X86_AX] == D(3) && !(cpu.flags & X86_ZF));
	fresh(3); put(X86_DS, READONLY | 3); word(0x40010, 3); RUN("\x63\x1d\x10\x00\x00\x00"); CHECK(cpu.ip == START + 6 && !(cpu.flags & X86_ZF));       // (nothing to write)
	FAULTS_WITH(3, put(X86_DS, READONLY | 3); cpu.r[X86_BX] = 3, "\x63\x1d\x10\x00\x00\x00", GP, 0);
}

static void tasks(void) {
	fresh(0); cpu.flags = 0x46; AX(0x99999999); cpu.dr[7] = 0x3ff; RUN("\x9a\x00\x00\x00\x00\xa0\x00");
	CHECK(cpu.ip == 0x400 && cpu.cpl == 3 && cpu.tr == T2 && cpu.tss == TSS2 && cpu.flags == (0x202u | X86_NT) && cpu.cr0 == (uint32_t) (X86_PE | X86_TS | X86_ET));
	CHECK(cpu.r[X86_AX] == 0x11110 && cpu.r[X86_DI] == 0x11117 && cpu.r[X86_SP] == 0x800 && cpu.s[X86_CS] == C(3) && cpu.s[X86_DS] == D(3) && cpu.ldt == LDT);
	CHECK(get16(TSS2) == T1 && access(T1) == 0x8b && access(T2) == 0xeb && get(TSS + 0x20) == START + 7 && get(TSS + 0x24) == 0x46 && get(TSS + 0x28) == 0x99999999);
	CHECK(cpu.dr[7] == 0x2aa);                                                      // (local breakpoints end)
	cpu.dr[7] = 0; dword(TSS + 0x60, TABLE); run(1, 1, "\xcf");
	CHECK(cpu.ip == START + 7 && !cpu.cpl && cpu.tr == T1 && cpu.flags == 0x46 && cpu.r[X86_AX] == 0x99999999 && cpu.r[X86_SP] == 0x800);
	CHECK(access(T1) == 0x8b && access(T2) == 0xe9 && get(TSS2 + 0x20) == 0x401 && !(get(TSS2 + 0x24) & X86_NT));
	// To an 80286's task and back
	fresh(0); AX(0x99999999); RUN("\x9a\x00\x00\x00\x00\xe8\x00");
	CHECK(cpu.ip == 0x400 && cpu.tr == T3 && !cpu.taskWide && cpu.r[X86_AX] == 0xffff1110 && cpu.s[X86_SS] == S(3) && !cpu.s[X86_FS] && cpu.ldtr == TABLE && get16(TSS3) == T1);
	run(1, 1, "\xcf"); CHECK(cpu.ip == START + 7 && cpu.tr == T1 && cpu.taskWide && cpu.r[X86_AX] == 0x99999999 && access(T3) == 0xe1 && get16(TSS3 + 14) == 0x401);
	fresh(3); RUN("\xea\x00\x00\x00\x00\xc0\x00");
	CHECK(cpu.ip == 0x400 && cpu.tr == T2 && !(cpu.flags & X86_NT) && access(T1) == 0x89 && access(T2) == 0xeb && !get16(TSS2));
	fresh(3); dword(TSS2 + 0x24, 0x202 | X86_NT); RUN("\xea\x00\x00\x00\x00\xa0\x00"); CHECK(cpu.tr == T2 && cpu.flags & X86_NT);       // (as it was saved)
	fresh(3); gate(IDT + NP * 8, T2, 0, 0, 0x85); AX(ABSENT); RUN("\x8e\xd8");
	CHECK(cpu.ip == 0x400 && cpu.tr == T2 && top(0) == ABSENT && cpu.r[X86_SP] == 0x7fc && get(TSS + 0x20) == START && get(TSS + 0x24) & X86_RF && get16(TSS2) == T1);
	// The debug trap bit
	fresh(3); word(TSS2 + 0x64, 1); run(2, 7, "\xea\x00\x00\x00\x00\xa0\x00"); CHECK(cpu.ip == HANDLER + 1 && top(0) == 0x400 && cpu.dr[6] & 0x8000);
	// To virtual-8086 mode
	fresh(0); dword(TSS2 + 0x24, X86_VM | 0x202); dword(TSS2 + 0x4c, 0x2000); dword(TSS2 + 0x50, 0x3000); dword(TSS2 + 0x54, 0x1234); RUN("\xea\x00\x00\x00\x00\xa0\x00");
	CHECK(cpu.flags & X86_VM && cpu.cpl == 3 && cpu.base[X86_CS] == 0x20000 && cpu.base[X86_DS] == 0x12340 && cpu.limit[X86_SS] == 0xffff && cpu.ip == 0x400);

	FAULTS(0, "\xea\x00\x00\x00\x00\x98\x00", GP, T1);
	FAULTS_WITH(3, memory[GDT + T2 + 5] = 0x89, "\xea\x00\x00\x00\x00\xa0\x00", GP, T2);
	FAULTS_WITH(3, memory[GDT + T2 + 5] = 0x69, "\xea\x00\x00\x00\x00\xa0\x00", NP, T2);
	FAULTS_WITH(3, word(GDT + T2, 102), "\xea\x00\x00\x00\x00\xa0\x00", TS, T2);
	FAULTS_WITH(3, cpu.flags |= X86_NT; word(TSS, D(0)), "\xcf", TS, D(0));
	static const struct { uint8_t at; uint16_t with; uint8_t vector; uint32_t code; } bad[] = {
		{ 0x60, T1, TS, T1 }, { 0x50, S(2), TS, S(2) & ~3u }, { 0x50, 0, TS, 0 }, { 0x4c, D(3), TS, D(3) & ~3u }, { 0x54, D(0), TS, D(0) }, { 0x48, ABSENT, NP, ABSENT },
		{ 0x5c, D(0), TS, D(0) },
	};
	for (unsigned n = 0; n < sizeof(bad) / sizeof(*bad); n++) {
		fresh(3); word(TSS2 + bad[n].at, bad[n].with); RUN("\xea\x00\x00\x00\x00\xa0\x00");
		CHECK(cpu.ip == HANDLER + 0u + bad[n].vector && cpu.tr == T2 && top(0) == bad[n].code && top(1) == 0x400 && !cpu.cpl);
	}
}

// Pages: linear is physical for the first 2 MB, a user's and writable, but for what a test changes
static void pages(void) {
	dword(DIRECTORY, TABLE0 | 7);
	for (uint32_t n = 0; n < 512; n++) {
		dword(TABLE0 + 4 * n, n << 12 | 7);
	}
	cpu.cr3 = DIRECTORY;
	cpu.cr0 |= X86_PG;
	x86eForgetPages_();
	x86eCare_();
}
#define ENTRY(at) (TABLE0 + 4 * ((uint32_t) (at) >> 12))
#define PAGED(level, setup) fresh(level); pages(); setup
static void paging(void) {
	PAGED(3, dword(ENTRY(0x45000), 0x60007)); dword(0x60010, 0x12345678); RUN("\xa1\x10\x50\x00\x00");
	CHECK(cpu.r[X86_AX] == 0x12345678 && get(ENTRY(0x45000)) == 0x60027 && get(DIRECTORY) == (TABLE0 | 0x27));
	PAGED(3, dword(ENTRY(0x45000), 0x60007)); AX(0x87654321); RUN("\xa3\x10\x50\x00\x00"); CHECK(get(0x60010) == 0x87654321 && get(ENTRY(0x45000)) == 0x60067);
	PAGED(3, dword(ENTRY(0x45000), 0x60007)); run(1, 5, "\xa1\x10\x50\x00\x00"); run(1, 5, "\xa3\x10\x50\x00\x00"); CHECK(get(ENTRY(0x45000)) == 0x60067);     // (read first: dirty all the same)

	// Absent, and what isn't allowed
	PAGED(3, dword(ENTRY(0x45000), 0x60006)); RUN("\xa1\x10\x50\x00\x00"); CHECK(faulted(PF, 4, 3) && cpu.cr2 == 0x45010 && get(ENTRY(0x45000)) == 0x60006);
	PAGED(3, dword(ENTRY(0x45000), 0x60006)); RUN("\xa3\x10\x50\x00\x00"); CHECK(faulted(PF, 6, 3));
	PAGED(0, dword(ENTRY(0x45000), 0x60006)); RUN("\xa1\x10\x50\x00\x00"); CHECK(faulted(PF, 0, 0) && cpu.cr2 == 0x45010);
	PAGED(3, dword(ENTRY(0x45000), 0x60005)); RUN("\xa3\x10\x50\x00\x00"); CHECK(faulted(PF, 7, 3));
	PAGED(3, dword(ENTRY(0x45000), 0x60005)); RUN("\xa1\x10\x50\x00\x00"); CHECK(cpu.ip == START + 5);
	PAGED(3, dword(ENTRY(0x45000), 0x60003)); RUN("\xa1\x10\x50\x00\x00"); CHECK(faulted(PF, 5, 3));
	PAGED(0, dword(ENTRY(0x45000), 0x60001)); AX(7); RUN("\xa3\x10\x50\x00\x00"); CHECK(cpu.ip == START + 5 && get(0x60010) == 7);      // (a supervisor may)
	PAGED(3, dword(DIRECTORY, TABLE0 | 5)); RUN("\xa3\x10\x50\x00\x00"); CHECK(faulted(PF, 7, 3));
	PAGED(3, put(X86_DS, BIG)); RUN("\xa1\x00\x00\x40\x00"); CHECK(faulted(PF, 4, 3) && cpu.cr2 == 0x400000);                              // (no table)

	// Over two pages: nothing is done unless all of it can be
	PAGED(3, dword(ENTRY(0x46000), 0)); RUN("\xa3\xfe\x5f\x00\x00"); CHECK(faulted(PF, 6, 3) && cpu.cr2 == 0x46000 && !get16(0x45ffe));
	PAGED(3, dword(ENTRY(0x46000), 0x60007)); AX(0x44332211); RUN("\xa3\xfe\x5f\x00\x00"); CHECK(get16(0x45ffe) == 0x2211 && get16(0x60000) == 0x4433);
	PAGED(3, dword(ENTRY(0x46000), 0x60007)); word(0x45ffe, 0x2211); word(0x60000, 0x4433); RUN("\xa1\xfe\x5f\x00\x00"); CHECK(cpu.r[X86_AX] == 0x44332211);
	// PUSHAD, a read-modify-write, and CALL
	PAGED(3, dword(ENTRY(0x53000), 0)); RUN("\x60"); CHECK(faulted(PF, 6, 3) && cpu.r[X86_BP] == 0);
	PAGED(3, dword(ENTRY(0x45000), 0x60005)); cpu.flags = 3; RUN("\x83\x15\x10\x50\x00\x00\x01"); CHECK(faulted(PF, 7, 3) && (top(3) & 0x8d5) == 1);
	PAGED(3, dword(ENTRY(0x46000), 0x60005)); cpu.flags = 3; RUN("\x83\x15\xfe\x5f\x00\x00\x01"); CHECK(faulted(PF, 7, 3) && cpu.cr2 == 0x46000 && (top(3) & 0x8d5) == 1);
	PAGED(3, dword(ENTRY(0x53000), 0)); RUN("\xe8\x00\x00\x00\x00"); CHECK(faulted(PF, 6, 3));
	PAGED(3, dword(ENTRY(0x52000), 0)); cpu.r[X86_SP] = 0x804; cpu.r[X86_BP] = 7; RUN("\xc8\x00\x10\x00"); CHECK(cpu.ip == HANDLER + PF && top(0) == 6 && top(4) == 0x804 && cpu.r[X86_BP] == 7);      // ENTER, where it ends
	// The instruction's own page
	PAGED(3, dword(ENTRY(0x40000), 0)); RUN("\x90"); CHECK(faulted(PF, 4, 3) && cpu.cr2 == 0x40100);
	PAGED(3, dword(ENTRY(0x41000), 0)); cpu.ip = 0xffe; RUN("\xb8\x01\x00\x00\x00"); CHECK(cpu.ip == HANDLER + PF && top(1) == 0xffe && cpu.cr2 == 0x41000);
	// A string goes as far as it can and goes on from there
	PAGED(3, dword(ENTRY(0x46000), 0)); cpu.r[X86_CX] = 8; cpu.r[X86_DI] = 0x5ffc; AX(0x77); RUN("\xf3\xaa");
	for (unsigned n = 0; n < 8 && cpu.cpl; n++) {
		left = 1; x86eRun();
	}
	CHECK(faulted(PF, 6, 3) && cpu.r[X86_CX] == 4 && cpu.r[X86_DI] == 0x6000 && get(0x45ffc) == 0x77777777);

	// What is remembered of a page, until CR3 is loaded
	PAGED(0, dword(0x60010, 6)); dword(0x45010, 4); RUN("\xa1\x10\x50\x00\x00"); dword(ENTRY(0x45000), 0x60007); RUN("\xa1\x10\x50\x00\x00"); CHECK(cpu.r[X86_AX] == 4);
	RUN("\x0f\x20\xdb"); CHECK(cpu.r[X86_BX] == DIRECTORY); RUN("\x0f\x22\xdb"); RUN("\xa1\x10\x50\x00\x00"); CHECK(cpu.r[X86_AX] == 6);
	// The processor's own tables and inner stacks are a supervisor's at any level
	PAGED(3, dword(ENTRY(GDT), GDT | 3)); dword(ENTRY(IDT), IDT | 3); dword(ENTRY(TSS), TSS | 3); dword(ENTRY(0x50000), 0x50003); AX(D(3)); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2);
	RUN("\xcd\x41"); CHECK(cpu.ip == HANDLER + 0x41 && top(0) == START + 4 && top(3) == 0x800);
	PAGED(3, dword(ENTRY(LDT), 0)); AX(0x0f); RUN("\x8e\xd8"); CHECK(faulted(PF, 0, 3) && cpu.cr2 == LDT + 8);
	// Fault upon fault
	PAGED(3, dword(ENTRY(0x45000), 0)); gate(IDT + PF * 8, D(0), 0, 0, 0x8e); RUN("\xa1\x10\x50\x00\x00"); CHECK(faulted(DF, 0, 3));
	PAGED(3, AX(ABSENT)); gate(IDT + NP * 8, T2, 0, 0, 0x85); dword(ENTRY(TSS2), 0); dword(ENTRY(0x50000), 0); RUN("\x8e\xd8"); CHECK(cpu.shut);
	// Tasks have their own
	PAGED(0, memcpy(memory + 0x92000, memory + DIRECTORY, 0x1000)); dword(TSS2 + 0x1c, 0x92000); RUN("\xea\x00\x00\x00\x00\xa0\x00"); CHECK(cpu.cr3 == 0x92000 && cpu.ip == 0x400);
}

static void virtual(uint32_t flags) {
	fresh(3);
	cpu.flags = X86_VM | flags | 2;
	static const uint16_t to[] = { 0x6000, 0x4000, 0x5300, 0x4000, 0x1111, 0x2222 };
	for (unsigned n = 0; n < 6; n++) {
		x86eVirtualSegment_(n, to[n]);
	}
}
// Its fault or interrupt came to level 0, with every segment on its stack
static bool left8086(unsigned vector, bool coded, uint32_t code, uint32_t ip) {
	unsigned const n = coded;
	return cpu.ip == HANDLER + vector && !cpu.cpl && !(cpu.flags & X86_VM) && cpu.r[X86_SP] == 0xf00u - 36 - 4 * n && (!coded || top(0) == code) && top(n) == ip &&
		top(n + 1) == 0x4000 && top(n + 2) & X86_VM && top(n + 3) == 0x800 && top(n + 4) == 0x5300 && top(n + 5) == 0x6000 && top(n + 6) == 0x4000 &&
		top(n + 7) == 0x1111 && top(n + 8) == 0x2222 && !cpu.s[X86_DS] && !cpu.rights[X86_ES] && !cpu.s[X86_FS] && !cpu.s[X86_GS] && cpu.s[X86_SS] == S(0);
}
static void old(void) {
	virtual(0); AX(0x1234); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2 && cpu.base[X86_DS] == 0x12340 && cpu.limit[X86_DS] == 0xffff);
	virtual(0); RUN("\xb8\x34\x12"); CHECK(cpu.ip == START + 3 && cpu.r[X86_AX] == 0x1234);
	virtual(0); RUN("\xea\x34\x12\x00\x30"); CHECK(cpu.ip == 0x1234 && cpu.base[X86_CS] == 0x30000);
	virtual(0); RUN("\xf4"); CHECK(left8086(GP, true, 0, START));
	virtual(0); RUN("\x0f\x00\xc0"); CHECK(left8086(UD, false, 0, START));
	virtual(0); RUN("\x63\xd8"); CHECK(left8086(UD, false, 0, START));
	virtual(0); RUN("\x0f\x20\xc0"); CHECK(left8086(GP, true, 0, START));
	virtual(0); RUN("\xa1\xff\xff"); CHECK(left8086(GP, true, 0, START));
	// What asks for IOPL, and what doesn't
	static const struct { char bytes[4]; uint8_t size; } asks[] = { { "\xfa", 1 }, { "\xfb", 1 }, { "\x9c", 1 }, { "\x9d", 1 }, { "\xcf", 1 }, { "\xcd\x41", 2 }, { "\xcd\x40", 2 } };
	for (unsigned n = 0; n < sizeof(asks) / sizeof(*asks); n++) {
		virtual(0x2000); run(1, asks[n].size, asks[n].bytes); CHECK(left8086(GP, true, 0, START));
		if (n < 5) {
			virtual(0x3000); run(1, asks[n].size, asks[n].bytes); CHECK(cpu.cpl == 3 && cpu.flags & X86_VM && (n == 4 || cpu.ip == START + 1));
		}
	}
	virtual(0x3000); RUN("\xcd\x41"); CHECK(left8086(0x41, false, 0, START + 2));
	virtual(0x3000); RUN("\xcd\x40"); CHECK(left8086(GP, true, 0x40 * 8 + 2, START));
	virtual(0); memory[IDT + 3 * 8 + 5] = 0xee; RUN("\xcc"); CHECK(left8086(3, false, 0, START + 1));
	virtual(0x3000); word(0x53800, 0x0002); RUN("\x9d"); CHECK((cpu.flags & 0x3000) == 0x3000 && cpu.flags & X86_VM);       // (IOPL stays)
	virtual(0x200); cpu.irq = 1; RUN("\x90"); CHECK(left8086(0x40, false, 0, START));
	// Ports go by the map alone
	virtual(0x3000); RUN("\xe4\x60"); CHECK(left8086(GP, true, 0, START));
	virtual(0); word(TSS + 0x66, 0x68); RUN("\xe4\x60"); CHECK(cpu.ip == START + 2 && (cpu.r[X86_AX] & 0xff) == 0x5a);
	// Its gates have to go to level 0
	virtual(0x3000); gate(IDT + 0x41 * 8, C(1), HANDLER, 0, 0xee); RUN("\xcd\x41"); CHECK(left8086(GP, true, C(1) & ~3u, START));
	// And back
	virtual(0x3000); RUN("\xcd\x41"); run(1, 1, "\xcf");
	CHECK(cpu.ip == START + 2 && cpu.cpl == 3 && cpu.flags == (X86_VM | 0x3002u) && cpu.r[X86_SP] == 0x800 && cpu.base[X86_SS] == 0x53000 && cpu.base[X86_ES] == 0x60000 &&
		cpu.base[X86_FS] == 0x11110 && cpu.base[X86_GS] == 0x22220 && cpu.s[X86_CS] == 0x4000);
	fresh(3); dword(0x53800, 0x1234); dword(0x53804, C(3)); dword(0x53808, X86_VM | 2); RUN("\xcf"); CHECK(cpu.ip == 0x1234 && !(cpu.flags & X86_VM));      // (level 0 only)
	// With pages it is a user
	virtual(0); pages(); dword(ENTRY(0x45000), 0x45003); RUN("\xa1\x00\x50"); CHECK(left8086(PF, true, 5, START) && cpu.cr2 == 0x45000);
}

static void watch(unsigned n, uint32_t at, unsigned kind) {
	cpu.dr[n] = at;
	cpu.dr[7] |= 2u << 2 * n | kind << (16 + 4 * n);
	cpu.dr[6] = 0;
	x86eCare_();
}
enum { RUNS = 0, WRITES = 1, USES = 3, TWO = 4, FOUR = 12 };
static void debug(void) {
	fresh(3); watch(0, 0x40100, RUNS); RUN("\x90"); CHECK(cpu.ip == HANDLER + 1 && top(0) == START && top(2) & X86_RF && cpu.dr[6] == 1);
	fresh(3); watch(0, 0x40100, RUNS); cpu.flags |= X86_RF; RUN("\x90"); CHECK(cpu.ip == START + 1 && !(cpu.flags & X86_RF));
	fresh(3); watch(0, 0x40100, RUNS); RUN("\x90"); memory[0x18001] = 0xcf; left = 2; x86eRun(); CHECK(cpu.ip == START + 1 && cpu.cpl == 3);     // IRETD, and on
	fresh(3); watch(1, 0x40101, RUNS); run(2, 2, "\x90\x90"); CHECK(cpu.ip == HANDLER + 1 && top(0) == START + 1 && cpu.dr[6] == 2);
	fresh(3); watch(2, 0x40010, WRITES); run(2, 5, "\xa3\x10\x00\x00\x00"); CHECK(cpu.ip == HANDLER + 1 && top(0) == START + 5 && cpu.dr[6] == 4);
	fresh(3); watch(2, 0x40010, WRITES); memory[0x40105] = 0x90; run(2, 5, "\xa1\x10\x00\x00\x00"); CHECK(cpu.ip == START + 6);
	fresh(3); watch(3, 0x40010, USES); run(2, 5, "\xa1\x10\x00\x00\x00"); CHECK(cpu.ip == HANDLER + 1 && cpu.dr[6] == 8);
	fresh(3); watch(0, 0x40100, USES); run(1, 1, "\x90"); CHECK(cpu.ip == START + 1);            // (not when it is run)
	// Table 12-1
	static const struct { uint32_t at; uint8_t size; bool traps; } examples[] = {
		{ 0xa001, 1, 1 }, { 0xa002, 1, 1 }, { 0xa001, 2, 1 }, { 0xa002, 2, 1 }, { 0xb002, 2, 1 }, { 0xb001, 4, 1 }, { 0xc000, 4, 1 }, { 0xc001, 2, 1 }, { 0xc003, 1, 1 },
		{ 0xa000, 1, 0 }, { 0xa003, 4, 0 }, { 0xb000, 2, 0 }, { 0xc004, 4, 0 },
	};
	for (unsigned n = 0; n < sizeof(examples) / sizeof(*examples); n++) {
		fresh(3); watch(0, 0x4a001, USES); watch(1, 0x4a002, USES); watch(2, 0x4b002, USES | TWO); watch(3, 0x4c000, USES | FOUR);
		x86eLoad_(0x40000 + examples[n].at, examples[n].size); CHECK(!!(cpu.trapped & 2) == examples[n].traps);
	}
	fresh(0); AX(0x401); RUN("\x0f\x23\xf8"); CHECK(cpu.care & X86_WATCHED); RUN("\x0f\x21\xfb"); CHECK((cpu.r[X86_BX] & 0xff) == 1);
}

// From real mode with pages and to virtual-8086 mode, as a memory manager goes
static void entry(void) {
	fresh(0);
	dword(DIRECTORY, TABLE0 | 7);
	for (uint32_t n = 0; n < 512; n++) {
		dword(TABLE0 + 4 * n, n << 12 | 7);
	}
	x86ePower(model);
	x86eRealSegment_(X86_CS, 0x1000);
	x86eRealSegment_(X86_SS, 0x5000);
	cpu.r[X86_SP] = 0x800;
	cpu.ip = START;
	word(0x600, LAST - 1);
	dword(0x602, GDT);
	// LGDT; MOV EAX, 90000h; MOV CR3, EAX; MOV EAX, 80000001h; MOV CR0, EAX; JMP 8:120h
	run(6, 28, "\x66\x0f\x01\x16\x00\x06\x66\xb8\x00\x00\x09\x00\x0f\x22\xd8\x66\xb8\x01\x00\x00\x80\x0f\x22\xc0\xea\x20\x01\x08");
	CHECK(cpu.ip == 0x120 && cpu.s[X86_CS] == C(0) && cpu.cr0 & X86_PG && !cpu.cpl && cpu.rights[X86_CS] & X86_BIG);
	static const uint32_t frame[] = { START, 0x4000, X86_VM | 0x202, 0x700, 0x5300, 1, 2, 3, 4 };
	for (unsigned n = 0; n < 9; n++) {
		dword(0x50700 + 4 * n, frame[n]);
	}
	put(X86_SS, S(0)); cpu.r[X86_SP] = 0x700; run(1, 1, "\xcf");
	CHECK(cpu.ip == START && cpu.flags == (X86_VM | 0x202u) && cpu.base[X86_CS] == 0x40000 && cpu.r[X86_SP] == 0x700 && cpu.base[X86_GS] == 0x40 && cpu.cpl == 3);
}

// What the 80486 adds
static void later(void) {
	enum { MF = 16, AC = 17 };
	#define MATHS(level) do { fresh(level); x87Initialize_(); } while (0)
	bool const has = model == X86_486;
	// The flag that tells it from an 80386
	fresh(0); cpu.r[X86_BX] = 0; run(3, 3, "\x53\x9d\x9c"); dword(0x507fc, 0x40002); cpu.r[X86_SP] = 0x7fc; run(2, 2, "\x9d\x9c");
	CHECK((top(0) & 0x40000) == (has ? 0x40000u : 0));
	static const struct { const char* bytes; unsigned size; } added[] = { { "\x0f\xc8", 2 }, { "\x0f\xb1\xd9", 3 }, { "\x0f\xc1\xd9", 3 }, { "\x0f\x08", 2 }, { "\x0f\x09", 2 }, { "\x0f\x01\x38", 3 } };
	for (unsigned n = 0; n < sizeof(added) / sizeof(*added); n++) {
		fresh(0); run(1, added[n].size, added[n].bytes); CHECK(has ? cpu.ip == START + added[n].size : cpu.ip == HANDLER + UD);
	}
	if (!has) {
		fresh(0); RUN("\xd9\xe8"); CHECK(cpu.ip == START + 2);     // (nobody is there to do it)
		fresh(0); AX(0x50011); RUN("\x0f\x22\xc0"); CHECK(cpu.cr0 == 0x11);
		return;
	}
	fresh(3); AX(0x12345678); RUN("\x0f\xc8"); CHECK(cpu.r[X86_AX] == 0x78563412);
	fresh(3); cpu.r[X86_DI] = 0x01020304; RUN("\x0f\xcf"); CHECK(cpu.r[X86_DI] == 0x04030201);
	// XADD
	fresh(3); cpu.r[X86_CX] = 5; cpu.r[X86_BX] = 0xffffffff; RUN("\x0f\xc1\xd9"); CHECK(cpu.r[X86_CX] == 4 && cpu.r[X86_BX] == 5 && cpu.flags & X86_CF && !(cpu.flags & X86_ZF));
	fresh(3); cpu.r[X86_CX] = 5; RUN("\x0f\xc1\xc9"); CHECK(cpu.r[X86_CX] == 10);
	fresh(3); dword(0x40010, 7); cpu.r[X86_BX] = 3; RUN("\xf0\x0f\xc1\x1d\x10\x00\x00\x00"); CHECK(get(0x40010) == 10 && cpu.r[X86_BX] == 7);
	fresh(3); dword(0x40010, 0x7f0); cpu.r[X86_BX] = 0x20; RUN("\x0f\xc0\x1d\x10\x00\x00\x00"); CHECK(get(0x40010) == 0x710 && cpu.r[X86_BX] == 0xf0 && cpu.flags & X86_CF);
	fresh(3); RUN("\xf0\x0f\xc1\xd9"); CHECK(cpu.ip == HANDLER + UD && top(0) == START);
	// CMPXCHG
	fresh(3); dword(0x40010, 7); AX(7); cpu.r[X86_BX] = 3; RUN("\xf0\x0f\xb1\x1d\x10\x00\x00\x00"); CHECK(get(0x40010) == 3 && cpu.r[X86_AX] == 7 && cpu.flags & X86_ZF);
	fresh(3); dword(0x40010, 8); AX(7); cpu.r[X86_BX] = 3; RUN("\x0f\xb1\x1d\x10\x00\x00\x00");
	CHECK(get(0x40010) == 8 && cpu.r[X86_AX] == 8 && !(cpu.flags & X86_ZF) && cpu.flags & X86_CF);
	fresh(3); AX(0x1107); cpu.r[X86_CX] = 0x2207; cpu.r[X86_BX] = 0x33; RUN("\x0f\xb0\xd9"); CHECK(cpu.r[X86_CX] == 0x2233 && cpu.r[X86_AX] == 0x1107);
	// Privilege, and the control register's bits
	FAULTS(3, "\x0f\x08", GP, 0);
	FAULTS(3, "\x0f\x09", GP, 0);
	FAULTS(3, "\x0f\x01\x38", GP, 0);
	fresh(0); RUN("\x0f\x01\xf8"); CHECK(cpu.ip == HANDLER + UD);
	fresh(0); AX(0x7fffffff); RUN("\x0f\x22\xc0"); CHECK(cpu.cr0 == 0x6005003f);
	FAULTS_WITH(0, AX(0x20000011), "\x0f\x22\xc0", GP, 0);
	// Pages: a supervisor's writes where a user may not, and one of them forgotten
	fresh(0); pages(); dword(ENTRY(0x10010), 0x10005); RUN("\xa3\x10\x00\x00\x00"); CHECK(cpu.ip == START + 5);
	fresh(0); pages(); cpu.cr0 |= X86_WP; dword(ENTRY(0x10010), 0x10005); RUN("\xa3\x10\x00\x00\x00"); CHECK(cpu.ip == HANDLER + PF || cpu.ip == START + 5);
	fresh(0); pages(); cpu.cr0 |= X86_WP; { uint32_t const at = cpu.base[X86_DS] + 0x10; dword(ENTRY(at), (at & ~0xfffu) | 5); }
	RUN("\xa3\x10\x00\x00\x00"); CHECK(cpu.ip == HANDLER + PF && top(0) == 3 && cpu.cr2 == cpu.base[X86_DS] + 0x10);
	fresh(0); pages(); { uint32_t const at = cpu.base[X86_DS] + 0x10; RUN("\xa1\x10\x00\x00\x00"); dword(ENTRY(at), 0); run(1, 5, "\xa1\x10\x00\x00\x00"); }
	CHECK(cpu.ip == START + 10);     // (it is still known)
	AX(0x10); run(2, 8, "\x0f\x01\x38\xa1\x10\x00\x00\x00"); CHECK(cpu.ip == HANDLER + PF);
	// Alignment: asked for, by a program at level 3, of data
	#define ASKS() (cpu.cr0 |= X86_AM, cpu.flags |= X86_AC, x86eCare_())
	FAULTS_WITH(3, ASKS(), "\xa1\x02\x00\x00\x00", AC, 0);
	FAULTS_WITH(3, ASKS(), "\xa3\x02\x00\x00\x00", AC, 0);
	FAULTS_WITH(3, ASKS(), "\x66\xa1\x01\x00\x00\x00", AC, 0);
	FAULTS_WITH(3, ASKS(), "\x01\x05\x02\x00\x00\x00", AC, 0);
	FAULTS_WITH(3, ASKS(), "\xdd\x05\x04\x00\x00\x00", AC, 0);
	fresh(3); ASKS(); RUN("\xa1\x04\x00\x00\x00"); CHECK(cpu.ip == START + 5);
	fresh(3); ASKS(); RUN("\xa0\x03\x00\x00\x00"); CHECK(cpu.ip == START + 5);
	fresh(3); ASKS(); cpu.flags &= ~(uint32_t) X86_AC; RUN("\xa1\x02\x00\x00\x00"); CHECK(cpu.ip == START + 5);
	fresh(0); ASKS(); RUN("\xa1\x02\x00\x00\x00"); CHECK(cpu.ip == START + 5);
	// The floating-point unit: asked for when it may not be used, and one there isn't
	enum { NM = 7 };
	MATHS(3); cpu.cr0 |= X86_EM; RUN("\xd9\xe8"); CHECK(cpu.ip == HANDLER + NM && top(0) == START);
	MATHS(3); cpu.cr0 |= X86_TS; RUN("\xdb\xe3"); CHECK(cpu.ip == HANDLER + NM);
	MATHS(3); cpu.cr0 |= X86_TS; RUN("\x9b"); CHECK(cpu.ip == START + 1);
	MATHS(3); cpu.cr0 |= X86_TS | X86_MP; RUN("\x9b"); CHECK(cpu.ip == HANDLER + NM);
	MATHS(3); RUN("\xd9\xe2"); CHECK(cpu.ip == HANDLER + UD);
	MATHS(3); RUN("\xd9\x08"); CHECK(cpu.ip == HANDLER + UD);
	MATHS(3); run(2, 4, "\xdb\xe3\xdf\xe0"); CHECK((cpu.r[X86_AX] & 0xffff) == 0);
	// What it leaves about itself: FLD1; FADD [10h]; FNSTENV [100h]
	MATHS(3); dword(0x40010, 0x40000000); run(3, 14, "\xd9\xe8\xd8\x05\x10\x00\x00\x00\xd9\x35\x00\x01\x00\x00");
	CHECK(get(0x40000 + 0x100) == 0xffff037f && get(0x40104) == 0xffff3800 && get(0x40108) == 0xffff3fff && get(0x4010c) == START + 2 && get(0x40110) == (C(3) | 0x5u << 16) &&
		get(0x40114) == 0x10 && get(0x40118) == (0xffff0000 | D(3)) && cpu.fpu.m[7] == 0xc000000000000000 && cpu.fpu.se[7] == 0x4000);
	// FNSAVE, FRSTOR
	MATHS(3); run(2, 8, "\xd9\xeb\xdd\x35\x00\x02\x00\x00"); CHECK(cpu.fpu.control == 0x37f && !cpu.fpu.status && !cpu.fpu.used && get(0x4021c) == 0x2168c235 && get16(0x40224) == 0x4000);
	cpu.fpu.m[7] = 0; run(1, 6, "\xdd\x25\x00\x02\x00\x00"); CHECK(cpu.fpu.m[7] == 0xc90fdaa22168c235 && cpu.fpu.used == 0x80 && cpu.fpu.status == 0x3800);
	// In real mode the pointers are addresses; 16 bits each here
	x86ePower(X86_486); x86eRealSegment_(X86_CS, 0x1234); x86eRealSegment_(X86_DS, 0x2345); cpu.ip = START; cpu.cr0 = X86_ET;
	word(0x23450 + 0x10, 3); run(2, 8, "\xdf\x06\x10\x00\xd9\x36\x00\x01");
	CHECK(get16(0x23450 + 0x106) == 0x2440 && get16(0x23450 + 0x108) == 0x1706 && get16(0x23450 + 0x10a) == 0x3460 && get16(0x23450 + 0x10c) == 0x2000);
	// An error that isn't masked comes with the next that waits: as a fault
	#define DIVIDES "\xd9\xe8\xd9\xee\xd8\xf9"
	MATHS(3); cpu.cr0 |= X86_NE; cpu.fpu.control = 0x37b; run(3, 6, "\xd9\xe8\xd9\xee\xd8\xf9"); CHECK(cpu.ip == START + 6 && (cpu.fpu.status & 0x80ff) == 0x8084 && !cpu.fpu.m[6]);
	run(1, 2, "\xdf\xe0"); CHECK(cpu.ip == START + 8); run(1, 1, "\x9b"); CHECK(cpu.ip == HANDLER + MF && top(0) == START + 8);
	// or as the board's interrupt, for which it stands still
	MATHS(3); cpu.fpu.control = 0x37b; cpu.flags &= ~(uint32_t) X86_IF; run(3, 6, "\xd9\xe8\xd9\xee\xd8\xf9"); run(1, 2, "\xd9\xe8"); CHECK(cpu.ip == START + 6);
	cpu.idtLimit = 0x7ff; gate(IDT + 8 * 0x75, C(0), HANDLER + 0x75, 0, 0x8e); cpu.flags |= X86_IF; run(1, 2, "\xd9\xe8"); CHECK(cpu.ip == HANDLER + 0x75 && top(0) == START + 6);
	cpu.fpu.ignored = 1; cpu.ip = START + 6; put(X86_CS, C(3)); put(X86_DS, D(3)); put(X86_SS, S(3)); cpu.cpl = 3; run(1, 2, "\xd9\xe8"); CHECK(cpu.ip == START + 8);
	run(1, 2, "\xdb\xe2"); CHECK(!(cpu.fpu.status & 0x80ff) && !cpu.fpu.ignored);
	// A store that faults leaves the stack as it was
	MATHS(3); RUN("\xd9\xe8"); cpu.ip = START; RUN("\xdd\x1d\xfc\xff\xff\xff"); CHECK(cpu.ip == HANDLER + GP && cpu.fpu.used == 0x80 && (cpu.fpu.status & 0x3800) == 0x3800);
}

int main(int argc, char** argv) {
	model = argc > 1 && !strcmp(argv[1], "486") ? X86_486 : X86_386;
	segments();
	transfers();
	interrupts();
	trusted();
	system();
	tasks();
	paging();
	old();
	debug();
	entry();
	later();
	printf("prottest386: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
