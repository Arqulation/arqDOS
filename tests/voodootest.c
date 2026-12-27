/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PCI bus and the Voodoo Graphics on it: found by the BIOS and by the ports, given the monitor, drawn to by the processor's bus and shown,
// and in the save states of both kinds, with its drawing on a thread and without. (What it draws is Arqulators' sst1test's.)

#include "../src/pc/service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok) && failed++ < 20) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); } } while (0)

enum { SLOT_BX = 12 << 3 };
static void service(uint8_t function, uint16_t bx, uint32_t cx, uint16_t dx, uint16_t si, uint16_t di) {
	uint32_t* const r = pc->m.cpu.r;
	AX = (uint16_t) (0xb100 | function), BX = bx, DX = dx, SI = si, DI = di;
	r[X86_CX] = cx;
	pcPciService(pc);
}
static uint32_t base;
static void put(uint32_t at, uint32_t data) {
	uint64_t now = pc->m.clock;
	pcVoodooWrite(pc, at, 4, data, &now);
	pc->m.clock = now;
}
static uint32_t get(uint32_t at) {
	uint64_t now = pc->m.clock;
	uint32_t const data = pcVoodooRead(pc, at, 4, &now);
	pc->m.clock = now;
	return data;
}

// 640 by 480 at 60 pictures a second, as programs set it
static void setUp(void) {
	service(0x0d, SLOT_BX, 3, 0, 0, 0x40);               // (its registers unlocked, and it takes commands)
	put(0x210, 1);
	put(0x214, 10 << 4 | 8 | 1 << 20);
	put(0x218, 150 << 11 | 0x40);
	put(0x21c, 479u << 22);
	put(0x20c, 480 << 16 | 639);
	put(0x220, 704 << 16 | 95);
	put(0x224, 523 << 16 | 2);
	put(0x22c, 0x400);                                   // the first clock: 25.2 MHz
	put(0x22c, 0x500 | (102 - 2));
	put(0x22c, 0x500 | (29 - 2));
	for (uint32_t n = 0; n <= 32; n++) {                 // colors as they are
		put(0x228, n << 24 | (n < 32 ? n * 8 : 255) * 0x010101);
	}
	put(0x118, 640);
	put(0x11c, 480);
	put(0x110, 1 << 9 | 1 << 10 | 1 << 14);              // (into the picture that isn't shown)
}
static void rectangle(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color) {
	put(0x118, x << 16 | (x + w));
	put(0x11c, y << 16 | (y + h));
	put(0x148, color);
	put(0x124, 0);
}
static void pass(unsigned frames) {
	while (frames--) {
		pcRunFrame(pc);
	}
}
static uint32_t sum(void) {
	uint32_t made = 1;
	pcVoodooSettle(pc);
	for (uint32_t n = pcVoodooMemory(pc); n < pcVoodooMemory(pc) + pc->voodooSize; n++) {
		made = (made ^ pc->ram[n]) * 16777619;
	}
	return made;
}

static uint32_t run(bool thread) {
	pcVoodooThread(pc, thread);
	pcPower(pc);
	service(1, 0, 0, 0, 0, 0);
	CHECK(AH == 0 && pc->m.cpu.r[X86_DX] == 0x20494350);
	service(2, 0, 1, 0x121a, 0, 0);
	CHECK(AH == 0 && BX == SLOT_BX);
	service(2, 0, 1, 0x121a, 1, 0);
	CHECK(AH == 0x86);
	service(0x0a, SLOT_BX, 0, 0, 0, 0);
	CHECK(AH == 0 && pc->m.cpu.r[X86_CX] == 0x0001121a);
	service(0x0a, SLOT_BX, 0, 0, 0, 1);
	CHECK(AH == 0x87);
	service(0x0a, 9 << 3, 0, 0, 0, 0);
	CHECK(pc->m.cpu.r[X86_CX] == 0xffffffff);
	service(0x0a, SLOT_BX, 0, 0, 0, 0x10);
	base = pc->m.cpu.r[X86_CX];
	CHECK(base && !(base & (PC_VOODOO_MOST - 1)));
	// The same by the ports, a byte at a time
	uint32_t const address = 0x80000000 | (uint32_t) SLOT_BX << 8;
	for (unsigned n = 0; n < 4; n++) {
		pcBoardOut(pc, (uint16_t) (0xcf8 + n), (uint8_t) (address >> n * 8));
	}
	CHECK(pcPciIn(pc, 0xcfc, 0) == 0x1a && pcPciIn(pc, 0xcfd, 0) == 0x12 && pcPciIn(pc, 0xcfe, 0) == 1);
	setUp();
	rectangle(0, 0, 640, 480, 0x0000ff);
	rectangle(100, 50, 40, 30, 0xff0000);
	put(0x128, 0);
	pass(3);
	CHECK(!(get(0) & 0x380));                            // (it has done it all)
	CHECK(pc->width == 640 && pc->height == 480);
	CHECK((pc->picture[60 * 640 + 120] & 0xffffff) == 0xfe0000 && (pc->picture[60 * 640 + 90] & 0xffffff) == 0x0000fe);
	CHECK((pc->picture[79 * 640 + 139] & 0xffffff) == 0xfe0000 && (pc->picture[80 * 640 + 139] & 0xffffff) == 0x0000fe);
	return sum();
}

int main(void) {
	if (!pcCreate(pc, 32 << 20)) {
		return 1;
	}
	pc->processor = PC_PENTIUM_90;
	pc->card = PC_CARD_VGA;
	pcPower(pc);
	CHECK(!pc->m.voodoo.there);
	CHECK(pcVoodoo(pc, true));
	uint32_t const plain = run(false), threaded = run(true);
	CHECK(plain == threaded);

	// The states, with something still to draw when each is made
	size_t const size = pcStateSize(pc);
	uint8_t* const whole = malloc(size), *const quick = malloc(size);
	rectangle(7, 9, 300, 200, 0x00ff00);
	pass(1);
	pcSaveState(pc, whole);
	pcSaveQuick(pc, quick);
	uint32_t const then = sum();
	for (int n = 0; n < 4; n++) {
		rectangle(20, 20, 500, 400, 0x123456 * (unsigned) (n + 1));
		pass(1);
		CHECK(sum() != then);
		rectangle(1, 1, 600, 300, 0x654321);
		CHECK(pcLoadState(pc, n & 1 ? whole : quick, size));
		CHECK(sum() == then);
	}
	uint8_t* const again = malloc(size);
	pcSaveState(pc, again);
	CHECK(!memcmp(whole, again, size));

	// Without it there's none, and an older processor has no such bus
	CHECK(pcVoodoo(pc, false) && pcStateSize(pc) == size - SST1_MEMORY);
	CHECK(!pcLoadState(pc, whole, size));
	pcPower(pc);
	CHECK(!pc->m.voodoo.there);
	CHECK(pcVoodoo(pc, true));
	pc->processor = PC_80386;
	pcPower(pc);
	CHECK(!pc->m.voodoo.there);
	pcVoodooThread(pc, false);
	pcDestroy(pc);
	free(whole);
	free(quick);
	free(again);
	if (failed) {
		printf("%d wrong\n", failed);
		return 1;
	}
	printf("the Voodoo is on its bus\n");
	return 0;
}
