/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 80286's protected mode, rule by rule, as Intel's 80286 Programmer's Reference Manual (210498-005) has them: each test sets a
// processor up at a privilege level, runs an instruction or a few, and looks at what became of it.

#include "x86.h"

#include <stdio.h>
#include <string.h>

static struct X86 cpu;
static uint8_t memory[1 << 20];
static unsigned left;

#define x86 cpu
#define AT(at) memory[(at) & 0xfffff]
#define X86P_READ8(at) AT(at)
#define X86P_READ16(at) (AT(at) | AT((at) + 1) << 8)
#define X86P_WRITE8(at, data) (AT(at) = (uint8_t) (data))
#define X86P_WRITE16(at, data) (AT(at) = (uint8_t) (data), AT((at) + 1) = (uint8_t) ((data) >> 8))
#define X86P_IN8(port) ((void) (port), 0x5a)
#define X86P_IN16(port) ((void) (port), 0x5aa5)
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) ((void) (n))
#define X86P_MORE (left && left--)
#define X86P_DOZE() (left = 0)
#define X86P_ACKNOWLEDGE() 0x40
#include "x86p.inc"

static int failures, checks;
#define CHECK(what) do { checks++; if (!(what)) { printf("%s:%d: %s (ip %x cs %x sp %x cpl %d)\n", __FILE__, __LINE__, #what, cpu.ip, cpu.s[1], cpu.r[4], cpu.cpl); failures++; } } while (0)

enum { GDT = 0x1000, LDT = 0x2000, IDT = 0x3000, TSS = 0x4000, TSS2 = 0x4100, START = 0x100, HANDLER = 0x8000 };
// The GDT's selectors. Code and data of a level are at (level + 1) * 10000h, stacks at 50000h + level * 1000h
enum {
	CODE = 0x08, DATA = 0x28, STACK = 0x48, OPEN0 = 0x68, OPEN3 = 0x70, ABSENT = 0x78, READONLY = 0x80, HIDDEN = 0x88, DOWN = 0x90,
	T1 = 0x98, T2 = 0xa0, TABLE = 0xa8, GATE0 = 0xb0, GATE3 = 0xb8, TASKGATE = 0xc0, SHORT = 0xc8, ABSENTSTACK = 0xd0, ABSENTGATE = 0xd8, LAST = 0xe0,
};
#define C(level) ((uint32_t) (CODE + 8 * (level) + (level)))
#define D(level) ((uint32_t) (DATA + 8 * (level) + (level)))
#define S(level) ((uint32_t) (STACK + 8 * (level) + (level)))

static void word(uint32_t at, uint32_t data) { X86P_WRITE16(at, data); }
static uint32_t get(uint32_t at) { return (uint32_t) (X86P_READ16(at)); }
static void describe(uint32_t at, uint32_t base, uint32_t limit, uint32_t access) {
	word(at, limit);
	word(at + 2, base);
	word(at + 4, access << 8 | base >> 16);
	word(at + 6, 0);
}
static void gate(uint32_t at, uint32_t selector, uint32_t offset, unsigned words, uint32_t access) { describe(at, selector | words << 16, offset, access); }
static uint32_t top(unsigned n) { return get(cpu.base[X86_SS] + ((cpu.r[X86_SP] + 2 * n) & 0xffff)); }
static uint8_t access(uint32_t selector) { return memory[GDT + (selector & 0xfff8) + 5]; }

static void put(unsigned segment, uint32_t selector) {
	struct X86pDescriptor const d = x86pDescriptor_(GDT + (selector & 0xfff8));
	x86pCache_(segment, selector, &d);
}
static void fresh(unsigned level) {
	memset(memory, 0, 0x90000);
	x86pPower();
	for (unsigned n = 0; n < 4; n++) {
		describe(GDT + CODE + 8 * n, 0x10000 + 0x10000 * n, 0xffff, 0x9a | n << 5);
		describe(GDT + DATA + 8 * n, 0x10000 + 0x10000 * n, 0xffff, 0x92 | n << 5);
		describe(GDT + STACK + 8 * n, 0x50000 + 0x1000 * n, 0xfff, 0x92 | n << 5);
	}
	describe(GDT + OPEN0, 0x10000, 0xffff, 0x9e);
	describe(GDT + OPEN3, 0x40000, 0xffff, 0xfe);
	describe(GDT + ABSENT, 0x40000, 0xffff, 0x72);
	describe(GDT + READONLY, 0x40000, 0xffff, 0xf0);
	describe(GDT + HIDDEN, 0x40000, 0xffff, 0xf8);
	describe(GDT + DOWN, 0x60000, 0xefff, 0xf6);
	describe(GDT + T1, TSS, 43, 0x83);
	describe(GDT + T2, TSS2, 43, 0xe1);
	describe(GDT + TABLE, LDT, 15, 0x82);
	gate(GDT + GATE0, C(0), 0x1234, 0, 0x84);
	gate(GDT + GATE3, C(0), 0x1234, 2, 0xe4);
	gate(GDT + TASKGATE, T2, 0, 0, 0xe5);
	describe(GDT + SHORT, 0x40000, 0x1ff, 0xf2);
	describe(GDT + ABSENTSTACK, 0x40000, 0xffff, 0x12);
	gate(GDT + ABSENTGATE, C(0), 0x1234, 0, 0x64);
	describe(LDT + 8, 0x40000, 0x2ff, 0xf2);
	for (unsigned n = 0; n < 0x42; n++) {
		gate(IDT + 8 * n, C(0), HANDLER + n, 0, n == 0x41 ? 0xe7 : 0x86);
	}
	for (unsigned n = 0; n < 3; n++) {
		word(TSS + 2 + 4 * n, 0xf00);
		word(TSS + 4 + 4 * n, S(n));
	}
	// The other task, at level 3
	memcpy(memory + TSS2, memory + TSS, 14);
	word(TSS2 + 14, 0x400);
	word(TSS2 + 16, 0x202);
	for (unsigned n = 0; n < 8; n++) {
		word(TSS2 + 18 + 2 * n, n == X86_SP ? 0x800 : 0x1110 + n);
	}
	word(TSS2 + 34, D(3));
	word(TSS2 + 36, C(3));
	word(TSS2 + 38, S(3));
	word(TSS2 + 40, D(3));
	word(TSS2 + 42, TABLE);

	cpu.cr0 = X86_PE;
	cpu.gdt = GDT;
	cpu.gdtLimit = LAST - 1;
	cpu.idt = IDT;
	cpu.idtLimit = 0x42 * 8 - 1;
	cpu.tr = T1;
	cpu.tss = TSS;
	cpu.tssLimit = 43;
	cpu.ldtr = TABLE;
	cpu.ldt = LDT;
	cpu.ldtLimit = 15;
	put(X86_CS, C(level));
	put(X86_SS, S(level));
	put(X86_DS, D(3));
	put(X86_ES, D(3));
	cpu.cpl = (uint8_t) level;
	cpu.r[X86_SP] = 0x800;
	cpu.ip = START;
}
// Runs so many instructions, the first being these bytes
static void run(unsigned count, unsigned size, const char* bytes) {
	memcpy(memory + ((cpu.base[X86_CS] + cpu.ip) & 0xfffff), bytes, size);
	left = count;
	x86pRun();
}
#define RUN(bytes) run(1, sizeof(bytes) - 1, bytes)
// The fault's handler was reached with this error code and with the instruction to run again; the registers are as they were
static bool faulted(unsigned vector, uint32_t code, unsigned level) {
	return cpu.ip == HANDLER + vector && !cpu.cpl && cpu.s[X86_CS] == C(0) && top(0) == code && top(1) == START && top(2) == (uint32_t) C(level) &&
		cpu.r[X86_SP] == (level ? 0xf00 - 12 : 0x800 - 8) && (!level || (top(4) == 0x800 && top(5) == (uint32_t) S(level)));
}
static bool undefinedAt(unsigned vector) { return cpu.ip == HANDLER + vector && top(0) == START; }   // (those without an error code)
#define FAULTS(level, bytes, vector, code) do { fresh(level); RUN(bytes); CHECK(faulted(vector, code, level)); } while (0)
#define FAULTS_WITH(level, setup, bytes, vector, code) do { fresh(level); setup; RUN(bytes); CHECK(faulted(vector, code, level)); } while (0)
#define AX(value) (cpu.r[X86_AX] = (value))

enum { UD = 6, NM = 7, DF = 8, TS = 10, NP = 11, SS = 12, GP = 13 };

static void segments(void) {
	// MOV DS, AX
	fresh(3); AX(D(3)); memory[GDT + (D(3) & ~7) + 5] = 0xf2; RUN("\x8e\xd8");
	CHECK(cpu.ip == START + 2 && cpu.s[X86_DS] == D(3) && cpu.base[X86_DS] == 0x40000 && access(D(3)) == 0xf3);
	fresh(3); AX(3); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2 && cpu.s[X86_DS] == 3 && !cpu.rights[X86_DS]);
	fresh(0); AX(D(3) & ~3); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2);
	fresh(3); AX(0x0f); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2 && cpu.limit[X86_DS] == 0x2ff);   // (the local table's)
	fresh(3); AX(OPEN0); RUN("\x8e\xd8"); CHECK(cpu.ip == START + 2 && cpu.rights[X86_DS] & X86_READABLE && !(cpu.rights[X86_DS] & X86_WRITABLE));
	FAULTS_WITH(3, AX(D(2)), "\x8e\xd8", GP, D(2) & ~3u);
	FAULTS_WITH(1, AX(D(1) | 3), "\x8e\xd8", GP, D(1) & ~3u);
	FAULTS_WITH(3, AX(LAST), "\x8e\xd8", GP, LAST);
	FAULTS_WITH(3, AX(0x17), "\x8e\xd8", GP, 0x14);
	FAULTS_WITH(3, AX(HIDDEN), "\x8e\xd8", GP, HIDDEN);
	FAULTS_WITH(3, AX(GATE3), "\x8e\xd8", GP, GATE3);
	FAULTS_WITH(3, AX(ABSENT), "\x8e\xd8", NP, ABSENT);
	FAULTS_WITH(3, cpu.ldtLimit = 0; AX(0x0f), "\x8e\xd8", GP, 0x0c);
	// MOV SS, AX
	fresh(3); AX(D(3)); RUN("\x8e\xd0"); CHECK(cpu.ip == START + 2 && cpu.s[X86_SS] == D(3));
	FAULTS_WITH(3, AX(0), "\x8e\xd0", GP, 0);
	FAULTS_WITH(3, AX(D(3) & ~3), "\x8e\xd0", GP, D(3) & ~3u);
	FAULTS_WITH(0, AX(D(3)), "\x8e\xd0", GP, D(3) & ~3u);
	FAULTS_WITH(3, AX(READONLY | 3), "\x8e\xd0", GP, READONLY);
	FAULTS_WITH(0, AX(ABSENTSTACK), "\x8e\xd0", SS, ABSENTSTACK);
	// POP DS and LDS that fail leave SP and the register alone
	fresh(3); word(0x53800, ABSENT); RUN("\x1f"); CHECK(cpu.ip == HANDLER + NP && top(0) == ABSENT && top(4) == 0x800);
	fresh(3); word(0x40010, 0x7777); word(0x40012, D(0)); RUN("\xc5\x1e\x10\x00"); CHECK(faulted(GP, D(0), 3) && !cpu.r[X86_BX]);

	// Limits and rights
	FAULTS_WITH(3, put(X86_DS, SHORT | 3), "\xa1\xff\x01", GP, 0);
	fresh(3); put(X86_DS, SHORT | 3); RUN("\xa1\xfe\x01"); CHECK(cpu.ip == START + 3);
	FAULTS_WITH(3, put(X86_DS, READONLY | 3), "\xa3\x10\x00", GP, 0);
	FAULTS_WITH(3, put(X86_DS, DOWN | 3), "\xa1\xff\xef", GP, 0);
	fresh(3); put(X86_DS, DOWN | 3); RUN("\xa1\x00\xf0"); CHECK(cpu.ip == START + 3);
	FAULTS(3, "\x2e\xa3\x10\x00", GP, 0);
	FAULTS_WITH(3, x86pNoSegment_(X86_DS, 0), "\xa1\x10\x00", GP, 0);
	FAULTS(3, "\x36\xa1\xff\x0f", SS, 0);
	fresh(3); cpu.r[X86_SP] = 0x1002; RUN("\x50"); CHECK(cpu.ip == HANDLER + SS && top(0) == 0 && top(4) == 0x1002);
	fresh(3); cpu.limit[X86_CS] = START; RUN("\xb0\x01"); CHECK(cpu.ip == HANDLER + GP && !(cpu.r[X86_AX] & 0xff));
}

static void transfers(void) {
	// JMP and CALL to code
	fresh(3); RUN("\xea\x34\x12\x20\x00"); CHECK(cpu.ip == 0x1234 && cpu.s[X86_CS] == C(3));
	fresh(3); RUN("\x9a\x34\x12\x23\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x7fc && top(0) == START + 5 && top(1) == C(3));
	fresh(3); RUN("\x9a\x34\x12\x68\x00"); CHECK(cpu.ip == 0x1234 && cpu.cpl == 3 && cpu.s[X86_CS] == (OPEN0 | 3));
	FAULTS(3, "\xea\x34\x12\x00\x00", GP, 0);
	FAULTS(3, "\xea\x34\x12\x08\x00", GP, 0x08);
	FAULTS(0, "\xea\x34\x12\x20\x00", GP, 0x20);
	FAULTS(1, "\xea\x34\x12\x12\x00", GP, 0x10);
	FAULTS(0, "\xea\x34\x12\x70\x00", GP, OPEN3);
	FAULTS(3, "\xea\x34\x12\x40\x00", GP, 0x40);
	FAULTS_WITH(3, memory[GDT + CODE + 24 + 5] &= 0x7f, "\xea\x34\x12\x20\x00", NP, 0x20);
	FAULTS_WITH(3, word(GDT + CODE + 24, 0x1233), "\xea\x34\x12\x20\x00", GP, 0);
	FAULTS_WITH(3, word(GDT + CODE + 24, 0x1233), "\x9a\x34\x12\x20\x00", GP, 0);
	fresh(3); cpu.r[X86_SP] = 2; cpu.limit[X86_SS] = 0xffd; RUN("\x9a\x34\x12\x20\x00"); CHECK(cpu.ip == HANDLER + SS && top(4) == 2);

	// Through call gates
	fresh(3); word(0x53800, 0xaaaa); word(0x53802, 0xbbbb); RUN("\x9a\x00\x00\xb8\x00");
	CHECK(cpu.ip == 0x1234 && !cpu.cpl && cpu.s[X86_CS] == C(0) && cpu.s[X86_SS] == S(0) && cpu.r[X86_SP] == 0xf00 - 12);
	CHECK(top(0) == START + 5 && top(1) == C(3) && top(2) == 0xaaaa && top(3) == 0xbbbb && top(4) == 0x800 && top(5) == S(3));
	cpu.s[X86_ES] = D(0); put(X86_ES, D(0)); run(1, 3, "\xca\x04\x00");       // and back, with what was given let go of on both stacks
	CHECK(cpu.ip == START + 5 && cpu.cpl == 3 && cpu.s[X86_SS] == S(3) && cpu.r[X86_SP] == 0x804 && cpu.s[X86_DS] == D(3) && !cpu.s[X86_ES] && !cpu.rights[X86_ES]);
	fresh(0); RUN("\x9a\x00\x00\xb0\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x7fc);
	fresh(0); RUN("\xea\x00\x00\xb0\x00"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x800);
	FAULTS(3, "\x9a\x00\x00\xb0\x00", GP, GATE0);
	FAULTS(0, "\x9a\x00\x00\xb1\x00", GP, GATE0);
	FAULTS(3, "\xea\x00\x00\xb8\x00", GP, 0x08);
	FAULTS(3, "\x9a\x00\x00\xd8\x00", NP, ABSENTGATE);
	FAULTS_WITH(3, gate(GDT + GATE3, D(0), 0, 0, 0xe4), "\x9a\x00\x00\xb8\x00", GP, D(0));
	FAULTS_WITH(3, gate(GDT + GATE3, 0, 0, 0, 0xe4), "\x9a\x00\x00\xb8\x00", GP, 0);
	// (a bad stack for the inner level can't take its fault either: a gate to level 1 shows it)
#define GATE1 gate(GDT + GATE3, C(1), 0x1234, 0, 0xe4)
	FAULTS_WITH(3, GATE1; word(TSS + 8, S(2)), "\x9a\x00\x00\xb8\x00", TS, S(2) & ~3u);
	FAULTS_WITH(3, GATE1; word(TSS + 8, 0), "\x9a\x00\x00\xb8\x00", TS, 0);
	FAULTS_WITH(3, GATE1; memory[GDT + (S(1) & ~7) + 5] &= 0x7f, "\x9a\x00\x00\xb8\x00", SS, S(1) & ~3u);
	FAULTS_WITH(3, GATE1; word(TSS + 6, 6), "\x9a\x00\x00\xb8\x00", SS, 0);

	// RETF
	fresh(3); word(0x53800, 0x1234); word(0x53802, C(3)); RUN("\xcb"); CHECK(cpu.ip == 0x1234 && cpu.r[X86_SP] == 0x804);
	fresh(3); word(0x53802, C(0)); RUN("\xcb"); CHECK(faulted(GP, C(0), 3));
	fresh(0); word(0x50800, 0x1234); word(0x50802, C(3)); word(0x50804, 0x700); word(0x50806, S(3)); RUN("\xcb");
	CHECK(cpu.ip == 0x1234 && cpu.cpl == 3 && cpu.r[X86_SP] == 0x700 && cpu.s[X86_SS] == S(3));
	fresh(0); word(0x50802, C(3)); word(0x50806, S(2)); RUN("\xcb"); CHECK(cpu.ip == HANDLER + GP && top(0) == (S(2) & ~3u) && !cpu.cpl);
	fresh(0); word(0x50802, D(0)); RUN("\xcb"); CHECK(cpu.ip == HANDLER + GP && top(0) == D(0));
}

static void interrupts(void) {
	fresh(3); cpu.flags = 0x302 | X86_NT; RUN("\xcd\x41");       // a trap gate: IF stays
	CHECK(cpu.ip == HANDLER + 0x41 && !cpu.cpl && cpu.flags == 0x202 && cpu.r[X86_SP] == 0xf00 - 10);
	CHECK(top(0) == START + 2 && top(1) == C(3) && top(2) == (0x302u | X86_NT) && top(3) == 0x800 && top(4) == S(3));
	word(0x50000 + 0xf00 - 6, 0x3202); run(1, 1, "\xcf");         // (IRET from level 0 sets IOPL)
	CHECK(cpu.ip == START + 2 && cpu.cpl == 3 && cpu.flags == 0x3202 && cpu.r[X86_SP] == 0x800 && cpu.s[X86_SS] == S(3));
	fresh(0); cpu.flags = 0x202; RUN("\xcd\x40"); CHECK(cpu.ip == HANDLER + 0x40 && cpu.flags == 2 && cpu.r[X86_SP] == 0x800 - 6);
	FAULTS(3, "\xcd\x40", GP, 0x40 * 8 + 2);
	FAULTS(3, "\xcd\x42", GP, 0x42 * 8 + 2);
	FAULTS_WITH(3, memory[IDT + 0x41 * 8 + 5] &= 0x7f, "\xcd\x41", NP, 0x41 * 8 + 2);
	FAULTS_WITH(3, word(IDT + 0x41 * 8 + 2, D(0)), "\xcd\x41", GP, D(0));
	fresh(3); cpu.flags = 0x202; cpu.irq = 1; RUN("\x90"); CHECK(cpu.ip == HANDLER + 0x40 && top(0) == START && cpu.r[X86_SP] == 0xf00 - 10);
	fresh(3); cpu.flags = 0x202; cpu.irq = 1; memory[IDT + 0x40 * 8 + 5] &= 0x7f; RUN("\x90"); CHECK(faulted(NP, 0x40 * 8 + 3, 3));
	fresh(3); cpu.flags = 0x102; run(2, 1, "\x90"); CHECK(cpu.ip == HANDLER + 1 && top(0) == START + 1 && top(2) == 0x102 && !(cpu.flags & X86_TF));
	fresh(3); cpu.flags = 0x102; AX(ABSENT); run(1, 2, "\x8e\xd8"); CHECK(faulted(NP, ABSENT, 3) && !cpu.trapped);

	// Faults while a fault is delivered
	fresh(0); AX(ABSENT); memory[IDT + NP * 8 + 5] &= 0x7f; RUN("\x8e\xd8"); CHECK(faulted(DF, 0, 0));
	fresh(0); memory[IDT + UD * 8 + 5] &= 0x7f; RUN("\x0f\xff"); CHECK(faulted(NP, UD * 8 + 3, 0));
	fresh(0); AX(ABSENT); cpu.idtLimit = 0; RUN("\x8e\xd8"); CHECK(cpu.shut && cpu.halted && cpu.ip == START);
	cpu.idtLimit = 0x41 * 8; x86pNmi(); left = 1; x86pRun(); CHECK(!cpu.shut && cpu.ip == HANDLER + 2);
}

static void trusted(void) {
	static const struct { char bytes[4]; uint8_t size; } io[] = {
		{ "\xe4\x60", 2 }, { "\xe6\x60", 2 }, { "\xec", 1 }, { "\xef", 1 }, { "\x6c", 1 }, { "\x6f", 1 }, { "\xfa", 1 }, { "\xfb", 1 }, { "\xf0\x90", 2 },
	}, zero[] = { { "\xf4", 1 }, { "\x0f\x06", 2 }, { "\x0f\x01\xf0", 3 }, { "\x0f\x01\x17", 3 }, { "\x0f\x01\x1f", 3 }, { "\x0f\x00\xd0", 3 }, { "\x0f\x00\xd8", 3 } };
	for (unsigned n = 0; n < sizeof(io) / sizeof(*io); n++) {
		fresh(3); cpu.flags = 0x2002; run(1, io[n].size, io[n].bytes); CHECK(faulted(GP, 0, 3));
		fresh(3); cpu.flags = 0x3002; run(1, io[n].size, io[n].bytes); CHECK(cpu.ip == START + 0u + io[n].size);
		fresh(0); run(1, io[n].size, io[n].bytes); CHECK(cpu.ip == START + 0u + io[n].size);
	}
	for (unsigned n = 0; n < sizeof(zero) / sizeof(*zero); n++) {
		fresh(1); cpu.flags = 0x3002; run(1, zero[n].size, zero[n].bytes); CHECK(faulted(GP, 0, 1));
	}
	// POPF: IOPL only from level 0, IF only from IOPL
	fresh(3); word(0x53800, 0x7202); cpu.flags = 0x2002; RUN("\x9d"); CHECK(cpu.flags == 0x6002 && cpu.ip == START + 1);
	fresh(3); word(0x53800, 0x0002); cpu.flags = 0x3202; RUN("\x9d"); CHECK(cpu.flags == 0x3002);
	fresh(0); word(0x50800, 0x7202); RUN("\x9d"); CHECK(cpu.flags == 0x7202);
}

static void system(void) {
	fresh(0); cpu.ldtr = 0; cpu.ldtLimit = 0; AX(TABLE); RUN("\x0f\x00\xd0"); CHECK(cpu.ldtr == TABLE && cpu.ldt == LDT && cpu.ldtLimit == 15);
	fresh(0); RUN("\x0f\x00\xd0"); CHECK(!cpu.ldtr && !cpu.ldtLimit && cpu.ip == START + 3);
	FAULTS_WITH(0, AX(T2), "\x0f\x00\xd0", GP, T2);
	FAULTS_WITH(0, AX(TABLE); memory[GDT + TABLE + 5] = 2, "\x0f\x00\xd0", NP, TABLE);
	fresh(0); AX(T2); RUN("\x0f\x00\xd8"); CHECK(cpu.tr == T2 && cpu.tss == TSS2 && access(T2) == 0xe3);
	FAULTS_WITH(0, AX(T1), "\x0f\x00\xd8", GP, T1);              // (busy)
	fresh(3); RUN("\x0f\x00\xc8"); CHECK(cpu.r[X86_AX] == T1);
	fresh(3); RUN("\x0f\x00\xc0"); CHECK(cpu.r[X86_AX] == TABLE);
	fresh(3); RUN("\x0f\x01\xe0"); CHECK(cpu.r[X86_AX] == 0xfff1);
	fresh(0); RUN("\x0f\x01\xf0"); CHECK(cpu.cr0 == X86_PE);     // (LMSW can't leave)

	static const struct { uint16_t selector; uint8_t level, lar, lsl, verr, verw; } looks[] = {
		{ D(3), 3, 1, 1, 1, 1 }, { D(0), 3, 0, 0, 0, 0 }, { D(1) | 3, 0, 0, 0, 0, 0 }, { READONLY, 3, 1, 1, 1, 0 }, { HIDDEN, 3, 1, 1, 0, 0 }, { OPEN0, 3, 1, 1, 1, 0 },
		{ GATE3, 3, 1, 0, 0, 0 }, { T2, 3, 1, 1, 0, 0 }, { 0, 0, 0, 0, 0, 0 }, { LAST, 0, 0, 0, 0, 0 }, { ABSENT, 3, 1, 1, 1, 1 },
	};
	for (unsigned n = 0; n < sizeof(looks) / sizeof(*looks); n++) {
		uint16_t const s = looks[n].selector;
#define LOOK(bytes, yes, value) do { fresh(looks[n].level); AX(s); cpu.r[X86_BX] = 0x5555; cpu.flags = yes ? 2 : 0x42; RUN(bytes); \
		CHECK(cpu.ip == START + 3 && cpu.flags == (yes ? 0x42 : 2) && cpu.r[X86_BX] == (yes ? (value) : 0x5555u)); } while (0)
		LOOK("\x0f\x02\xd8", looks[n].lar, (uint32_t) access(s) << 8);
		LOOK("\x0f\x03\xd8", looks[n].lsl, get(GDT + (s & 0xfff8)));
		LOOK("\x0f\x00\xe0", looks[n].verr, 0x5555u);
		LOOK("\x0f\x00\xe8", looks[n].verw, 0x5555u);
	}
	fresh(3); AX(D(0)); cpu.r[X86_BX] = 3; RUN("\x63\xd8"); CHECK(cpu.r[X86_AX] == (D(0) | 3) && cpu.flags & X86_ZF);
	fresh(3); AX(D(3)); cpu.r[X86_BX] = 1; RUN("\x63\xd8"); CHECK(cpu.r[X86_AX] == D(3) && !(cpu.flags & X86_ZF));
	// None of these are there in real mode
	static const char real[][4] = { "\x0f\x00\xc0", "\x0f\x02\xd8", "\x0f\x03\xd8", "\x63\xd8" };
	for (unsigned n = 0; n < 4; n++) {
		fresh(0); cpu.cr0 = 0; cpu.idtLimit = 0x3ff; cpu.idt = 0x70000; word(0x70000 + UD * 4, HANDLER + UD);
		run(1, 3, real[n]); CHECK(undefinedAt(UD));
	}
}

static void tasks(void) {
	fresh(0); cpu.flags = 0x46; AX(0x9999); RUN("\x9a\x00\x00\xa0\x00");         // CALL a state segment
	CHECK(cpu.ip == 0x400 && cpu.cpl == 3 && cpu.tr == T2 && cpu.tss == TSS2 && cpu.flags == (0x202u | X86_NT) && cpu.cr0 == (uint32_t) (X86_PE | X86_TS));
	CHECK(cpu.r[X86_AX] == 0x1110 && cpu.r[X86_DI] == 0x1117 && cpu.r[X86_SP] == 0x800 && cpu.s[X86_CS] == C(3) && cpu.s[X86_DS] == D(3) && cpu.ldt == LDT);
	CHECK(get(TSS2) == T1 && access(T1) == 0x83 && access(T2) == 0xe3 && get(TSS + 14) == START + 5 && get(TSS + 16) == 0x46 && get(TSS + 18) == 0x9999);
	word(TSS + 42, TABLE); run(1, 1, "\xcf");                                      // and IRET back
	CHECK(cpu.ip == START + 5 && !cpu.cpl && cpu.tr == T1 && cpu.flags == 0x46 && cpu.r[X86_AX] == 0x9999 && cpu.r[X86_SP] == 0x800);
	CHECK(access(T1) == 0x83 && access(T2) == 0xe1 && get(TSS2 + 14) == 0x401 && !(get(TSS2 + 16) & X86_NT));
	fresh(3); RUN("\xea\x00\x00\xc0\x00");                                         // JMP through a task gate
	CHECK(cpu.ip == 0x400 && cpu.tr == T2 && !(cpu.flags & X86_NT) && access(T1) == 0x81 && access(T2) == 0xe3 && !get(TSS2));
	// A fault with an error code through a task gate
	fresh(3); gate(IDT + NP * 8, T2, 0, 0, 0x85); AX(ABSENT); RUN("\x8e\xd8");
	CHECK(cpu.ip == 0x400 && cpu.tr == T2 && top(0) == ABSENT && cpu.r[X86_SP] == 0x7fe && get(TSS + 14) == START && get(TSS2) == T1);

	FAULTS(0, "\xea\x00\x00\x98\x00", GP, T1);
	FAULTS_WITH(3, memory[GDT + T2 + 5] = 0x81, "\xea\x00\x00\xa0\x00", GP, T2);
	FAULTS_WITH(3, memory[GDT + T2 + 5] = 0x61, "\xea\x00\x00\xa0\x00", NP, T2);
	FAULTS_WITH(3, word(GDT + T2, 42), "\xea\x00\x00\xa0\x00", TS, T2);
	FAULTS_WITH(3, gate(GDT + TASKGATE, T1, 0, 0, 0xe5), "\xea\x00\x00\xc0\x00", GP, T1);
	FAULTS_WITH(3, cpu.flags |= X86_NT; word(TSS, D(0)), "\xcf", TS, D(0));
	// A task that can't run: the fault is its own
	static const struct { uint8_t at; uint16_t with; uint8_t vector; uint32_t code; } bad[] = {
		{ 42, T1, TS, T1 }, { 38, S(2), TS, S(2) & ~3u }, { 38, 0, TS, 0 }, { 36, D(3), TS, D(3) & ~3u }, { 36, 0, TS, 0 }, { 40, D(0), TS, D(0) }, { 34, ABSENT, NP, ABSENT },
	};
	for (unsigned n = 0; n < sizeof(bad) / sizeof(*bad); n++) {
		fresh(3); word(TSS2 + bad[n].at, bad[n].with);
		if (!bad[n].with && bad[n].at == 36) {
			word(TSS2 + 38, S(0));
		}
		RUN("\xea\x00\x00\xa0\x00");
		CHECK(cpu.ip == HANDLER + 0u + bad[n].vector && cpu.tr == T2 && top(0) == bad[n].code && top(1) == 0x400 && !cpu.cpl);
	}
}

// From real mode, as a program goes: LGDT, LMSW, a far jump
static void entry(void) {
	fresh(0);
	x86pPower();
	x86pRealSegment_(X86_CS, 0x1000);
	x86pRealSegment_(X86_SS, 0x5000);
	cpu.r[X86_SP] = 0x800;
	cpu.ip = START;
	word(0x600, LAST - 1);
	word(0x602, GDT);
	word(0x604, 0);
	run(5, 19, "\x0f\x01\x16\x00\x06\xb8\x01\x00\x0f\x01\xf0\xea\x10\x01\x08\x00\x8c\xc8\x90");
	CHECK(cpu.ip == START + 18 && cpu.s[X86_CS] == C(0) && cpu.r[X86_AX] == C(0) && cpu.cr0 == X86_PE && !cpu.cpl && cpu.base[X86_CS] == 0x10000);
}

int main(void) {
	segments();
	transfers();
	interrupts();
	trusted();
	system();
	tasks();
	entry();
	printf("prottest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
