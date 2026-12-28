/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Small things about the BIOS's and DOS's calls that games turned out to need, each called as its routine in the ROM would.

#include "../src/pc/service.h"

#include <stdio.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok) && failed++ < 20) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); } } while (0)

enum { SEGMENT = 0x3000 };
// A call with these flags, and those it comes back with
static uint16_t call(int service, uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx, uint16_t flags) {
	setSegment(pc, X86_SS, SEGMENT);
	setSegment(pc, X86_DS, SEGMENT);
	SP = 0x800;
	push16(pc, flags);
	push16(pc, SEGMENT);
	push16(pc, 0x100);
	AX = ax, BX = bx, CX = cx, DX = dx;
	pcService(pc, service);
	return get16(pc, SEGMENT, SP + 4u);
}
static void name(const char* text) {
	for (unsigned n = 0; n == 0 || text[n - 1]; n++) {
		put8(pc, SEGMENT, 0x200 + n, (uint8_t) text[n]);
	}
}

int main(void) {
	if (!pcCreate(pc, 1 << 24)) {
		return 1;
	}
	pc->processor = PC_80486;
	pc->card = PC_CARD_VGA;
	pcPower(pc);
	for (int n = 0; n < 30; n++) {
		pcRunFrame(pc);
	}
	// Interrupts are on after a disk's service and a look for a key, whatever they were; and after DOS's as before
	CHECK(call(PC_DISKS, 0x0000, 0, 0, 0, 2) & X86_IF);
	CHECK(call(PC_DISKS, 0x0800, 0, 0, 0x80, 2) & X86_IF);
	CHECK(call(PC_KEYS, 0x0100, 0, 0, 0, 2) & X86_IF);
	CHECK(!(call(PC_DOS, 0x3000, 0, 0, 0, 2) & X86_IF));
	CHECK(call(PC_DOS, 0x3000, 0, 0, 0, 2 | X86_IF) & X86_IF);

	// The root is a folder, by each of its names
	static char const* const roots[] = { ".", "\\", "C:\\", "C:." };
	for (unsigned n = 0; n < sizeof(roots) / sizeof(*roots); n++) {
		name(roots[n]);
		CHECK(!(call(PC_DOS, 0x4300, 0, 0, 0x200, 2) & X86_CF) && CX == 0x10);
	}
	name("NOTHERE");
	CHECK(call(PC_DOS, 0x4300, 0, 0, 0x200, 2) & X86_CF && AX == 2);

	// The VESA BIOS gives a line as long as was asked for where it can: 640 bytes, 648 for a dot more
	AX = 0x4f02, BX = 0x101;
	pcVideo(pc);
	CHECK(AX == 0x4f);
	static uint16_t const asked[][2] = { { 640, 640 }, { 641, 648 }, { 800, 800 }, { 1024, 1024 } };
	for (unsigned n = 0; n < 4; n++) {
		AX = 0x4f06, BX = 0, CX = asked[n][0];
		pcVideo(pc);
		CHECK(AX == 0x4f && BX == asked[n][1] && CX == asked[n][1]);
	}
	// The AT's port B turns a bit over at each refresh of the memory, every 18 of the timer's clocks: cli; again: in al,61h; and al,10h;
	// cmp al,ah; je again; mov ah,al; inc bx; jmp again
	static uint8_t const counts[] = { 0xfa, 0xe4, 0x61, 0x24, 0x10, 0x38, 0xe0, 0x74, 0xf8, 0x88, 0xc4, 0x43, 0xeb, 0xf3 };
	for (unsigned n = 0; n < sizeof(counts); n++) {
		put8(pc, SEGMENT, n, counts[n]);
	}
	setSegment(pc, X86_CS, SEGMENT);
	pc->m.cpu.ip = 0;
	pc->m.cpu.halted = 0;
	AX = BX = 0;
	uint64_t const began = pc->m.clock;
	pcRunFrame(pc);
	unsigned const turns = (unsigned) ((pc->m.clock - began) / (18 * PC_TIMER_CLOCK));
	CHECK(BX + 2u >= turns && BX <= turns + 2u);
	pcDestroy(pc);
	if (failed) {
		printf("%d wrong\n", failed);
		return 1;
	}
	printf("the calls are right\n");
	return 0;
}
