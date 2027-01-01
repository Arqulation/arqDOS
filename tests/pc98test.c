/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98's board with a ROM of our own in place of NEC's: a few instructions that a reset starts, which set a chip up and leave what
// they find in the memory.

#include "pc98.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc98 pc;
static struct Pc98Roms roms;
static unsigned bad, checks;
static void is(const char* what, unsigned long got, unsigned long wanted) {
	checks++;
	if (got != wanted) {
		bad++;
		printf("%s: %lx, not %lx\n", what, got, wanted);
	}
}

static uint8_t* at;
static void bytes(const char* hex) {
	for (; *hex; hex++) {
		if (*hex != ' ') {
			*at++ = (uint8_t) strtoul((char[]) { hex[0], hex[1], 0 }, NULL, 16);
			hex++;
		}
	}
}
static void out(unsigned port, unsigned data) {
	*at++ = 0xb0;                    // mov al, data; out port, al
	*at++ = (uint8_t) data;
	*at++ = 0xe6;
	*at++ = (uint8_t) port;
}
static void in(unsigned port, unsigned to) {
	*at++ = 0xe4;                    // in al, port; mov [to], al
	*at++ = (uint8_t) port;
	*at++ = 0xa2;
	*at++ = (uint8_t) to;
	*at++ = (uint8_t) (to >> 8);
}
static void begin(void) {
	memset(&roms, 0, sizeof(roms));
	memcpy(roms.itf + 0x7ff0, (uint8_t[]) { 0xea, 0, 0, 0, 0xf8 }, 5);
	at = roms.itf;
	bytes("fa 31c0 8ed8 8ed0 bc0070");   // cli; ds = ss = 0; sp = 7000h
}
static void run(unsigned frames) {
	bytes("f4 ebfd");                // hlt; and again
	pc98Power(&pc);
	for (unsigned n = 0; n < frames; n++) {
		pc98RunFrame(&pc);
	}
}

static void memory(void) {
	begin();
	bytes("b85aa5 a30010");          // [1000h] = a55ah
	bytes("b80080 8ec0 26c70600003412");   // [80000h] = 1234h
	out(0xf2, 0);                    // address line 20
	run(1);
	is("low memory", pc.ram[0x1000] | pc.ram[0x1001] << 8, 0xa55a);
	is("memory at 80000h", pc.ram[0x80000] | pc.ram[0x80001] << 8, 0x1234);
	is("address line 20", pc.m.a20, 1);
	is("a reset starts in the self-test", pc.m.itf, 1);
}

// The timer's 100 interrupts a second, and the display's 56
static void interrupts(void) {
	begin();
	bytes("c70620000002 c70622000000 c70628002002 c7062a000000");   // vectors 8 and 10: 200h and 220h
	bytes("c7060002ff06 c70602020011 c7060402b020 c7060602e600 c6060802cf");   // inc word [1100h]; mov al, 20h; out 0, al; iret
	bytes("c7062002ff06 c70622020211 c7062402e664 c7062602b020 c7062802e600 c6062a02cf");   // inc word [1102h]; out 64h, al; and so on
	out(0x00, 0x11);
	out(0x02, 0x08);
	out(0x02, 0x80);
	out(0x02, 0x1d);
	out(0x08, 0x11);
	out(0x0a, 0x10);
	out(0x0a, 0x07);
	out(0x0a, 0x09);
	out(0x0a, 0xff);
	out(0x02, 0xfa);
	out(0x77, 0x36);
	out(0x71, 0x00);
	out(0x71, 0x60);                 // 2457600 / 24576
	static uint8_t const sync[8] = { 0x10, 0x4e, 0x07, 0x25, 0x07, 0x07, 0x90, 0x65 };   // 80 characters, 400 lines, 848 by 440 with the rest
	out(0x62, 0x0e);
	for (unsigned n = 0; n < 8; n++) {
		out(0x60, sync[n]);
	}
	out(0x62, 0x6f);
	out(0x64, 0);
	bytes("fb");
	run(113);                        // two seconds
	unsigned const ticks = pc.ram[0x1100] | pc.ram[0x1101] << 8, frames = pc.ram[0x1102] | pc.ram[0x1103] << 8;
	is("the timer's interrupts in two seconds", ticks >= 199 && ticks <= 201, 1);
	is("the display's in 113 frames", frames >= 112 && frames <= 114, 1);
}

static void keyboard(void) {
	begin();
	bytes("e443 a802 74fa");         // until there is a code
	in(0x41, 0x1200);
	bytes("e443 a802 74fa");
	in(0x41, 0x1201);
	in(0x43, 0x1202);
	bytes("f4 ebfd");
	pc98Power(&pc);
	pc98RunFrame(&pc);
	pc98Key(&pc, 0x1c, true);
	pc98Key(&pc, 0x1c, true);        // (held, it says nothing more)
	pc98Key(&pc, 0x1c, false);
	pc98RunFrame(&pc);
	is("a key down", pc.ram[0x1200], 0x1c);
	is("and up", pc.ram[0x1201], 0x9c);
	is("and nothing more", pc.ram[0x1202] & 2, 0);
}

// The planes, plainly and through the GRCG
static void planes(void) {
	begin();
	bytes("b800a8 8ec0");            // the blue plane
	out(0x6a, 0x01);                 // 16 colours
	bytes("26c606100081");
	out(0x7c, 0xc0);                 // the tiles where the processor's bits are
	out(0x7e, 0xff);
	out(0x7e, 0x00);
	out(0x7e, 0xf0);
	out(0x7e, 0x0f);
	bytes("26c60620003c");
	out(0x7c, 0x80);                 // and compared with them
	bytes("26a02000 a20013");
	out(0x7c, 0x00);
	bytes("26a02000 a20113");
	run(1);
	is("a plane", pc.planes[0][0][0x10], 0x81);
	is("the GRCG's first plane", pc.planes[0][0][0x20], 0x3c);
	is("its second", pc.planes[0][1][0x20], 0x00);
	is("its third", pc.planes[0][2][0x20], 0x30);
	is("its fourth", pc.planes[0][3][0x20], 0x0c);
	is("compared", pc.ram[0x1300], 0x3c);
	is("read plainly", pc.ram[0x1301], 0x3c);
}

// 64 KB of RAM in the place of the red and green planes, and those again
static void expanded(void) {
	begin();
	bytes("b800b0 8ec0 26c606300011");
	bytes("ba3f04 b022 ee 26c606300022");
	bytes("26a03000 a20014 b020 ee 26a03000 a20114");
	run(1);
	is("the RAM at B0000h", pc.ram[0x1400], 0x22);
	is("the plane there", pc.ram[0x1401], 0x11);
	is("and in the picture", pc.planes[0][1][0x30], 0x11);
}

// A count latched as soon as it is written is still the one written, as the self-test of a 486's machine wants it: FFh and then 0, a hundred
// times each with something else in between that takes longer each time
static void latched(void) {
	begin();
	out(0x77, 0x10);
	bytes("31ed bb6400");            // bp counts those that are wrong; bx = 100
	uint8_t const* const again = at;
	for (unsigned n = 0; n < 2; n++) {
		bytes(n ? "b400" : "b4ff");  // ah = what it is to be
		bytes("88e0 e671 b000 e677 e471 38c4 7401 45");
		bytes("89d9 90 e2fd");       // cx = bx; nop; loop
	}
	bytes("4b 7402");
	*at++ = 0xeb;
	at++;
	at[-1] = (uint8_t) (again - at);
	bytes("892e0016");
	run(3);
	is("counts that weren't as they were written", pc.ram[0x1600] | pc.ram[0x1601] << 8, 0);
	is("and all were tried", pc.m.cpu.r[X86_BX] & 0xffff, 0);
}

// With a byte read from its ROM in between it has to have moved, wherever in the timer's clock that begins: another of its tests
static void moving(void) {
	begin();
	out(0x77, 0x10);
	bytes("31ed bb6400");
	uint8_t const* const again = at;
	bytes("b0ff e671 2e8a060001 b000 e677 e471 3cff 7501 45 89d9 90 e2fd");   // mov al, cs:[100h]
	bytes("4b 7402");
	*at++ = 0xeb;
	at++;
	at[-1] = (uint8_t) (again - at);
	bytes("892e0016");
	run(3);
	is("counts that hadn't moved", pc.ram[0x1600] | pc.ram[0x1601] << 8, 0);
	is("and all of those were tried", pc.m.cpu.r[X86_BX] & 0xffff, 0);
}

// The self-test's end: from a few bytes in the RAM the BIOS comes to its place, and starts where a reset does
static void handed(void) {
	begin();
	bytes("ba3d04 c7060005eeea c70602050000 c7060405ffff b002 ea00050000");   // out dx, al; jmp ffff:0
	memcpy(roms.bios + 0x17ff0, (uint8_t[]) { 0xea, 0, 0, 0x80, 0xfd }, 5);
	at = roms.bios + 0x15800;
	bytes("31c0 8ed8 c70600179598");
	run(1);
	is("the BIOS runs", pc.ram[0x1700] | pc.ram[0x1701] << 8, 0x9895);
	is("and is in its place", pc.m.itf, 0);
}

// The BIOS starts the processor again, with where to go on on its stack, and is still in its place after it
static void restarted(void) {
	begin();
	bytes("ba3d04 c7060005eeea c70602050000 c7060405ffff b002 ea00050000");
	memcpy(roms.bios + 0x17ff0, (uint8_t[]) { 0xea, 0, 0, 0x80, 0xfd }, 5);
	at = roms.bios + 0x15800;
	bytes("fa 31c0 8ed8 e435 a880 740a");   // port 35h's bit 7 clear: the stack is at 0:404h, and back
	bytes("b092 e637 b00e e637 eb0a");
	bytes("8e160604 8b260404 cb 90");
	bytes("b83000 8ed0 bcfe00 0e 684000 8c160604 89260404 31c0 e6f0 f4");
	at = roms.bios + 0x15840;
	bytes("c70600189598");
	run(1);
	is("on after a restart", pc.ram[0x1800] | pc.ram[0x1801] << 8, 0x9895);
	is("the BIOS still there", pc.m.itf, 0);
}

// The disk's ROM at D8000h, in one of four banks
static void banked(void) {
	begin();
	roms.hasDisk = true;
	roms.disk[0x10] = 0x47;
	bytes("b800d8 8ec0 26a01000 a20019 ba3c06 b0fe ee 26a01000 a20119 b0fd ee 26a01000 a20219");
	run(1);
	is("the disk's ROM, another bank, and again", pc.ram[0x1900] << 16 | pc.ram[0x1901] << 8 | pc.ram[0x1902], 0x47ff47);
}

// A disk of 1 MB, as .d88 has them: 77 cylinders, two heads, 8 sectors of 1024 bytes, each full of its own number
static uint8_t image[0x2b0 + 154 * 8 * (16 + 1024)];
static void put32(uint8_t* to, uint32_t n) {
	for (unsigned i = 0; i < 4; i++) {
		to[i] = (uint8_t) (n >> 8 * i);
	}
}
static void disk(void) {
	uint8_t* to = image + 0x2b0;
	memset(image, 0, sizeof(image));
	image[0x1b] = 0x20;
	put32(image + 0x1c, sizeof(image));
	for (unsigned track = 0; track < 154; track++) {
		put32(image + 0x20 + 4 * track, (uint32_t) (to - image));
		for (unsigned s = 1; s <= 8; s++, to += 16 + 1024) {
			memcpy(to, (uint8_t[16]) { (uint8_t) (track / 2), track & 1, (uint8_t) s, 3, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4 }, 16);
			memset(to + 16, (int) (track * 8 + s) & 255, 1024);
		}
	}
}
// A disk of the higher density with little on it, which its .nfd says
static void sparse(void) {
	static uint8_t disk[0x120 + 16 * 26 * 163 + 1024];
	memcpy(disk, "T98FDDIMAGE.R0", 14);
	put32(disk + 0x110, sizeof(disk) - 1024);
	memset(disk + 0x120, 0xff, 16 * 26 * 163);
	for (unsigned drive = 0x10; drive <= 0x90; drive += 0x80) {
		memcpy(disk + 0x120, (uint8_t[16]) { 0, 0, 1, 3, 1, 0, 0, 0, 0, 0, (uint8_t) drive }, 16);
		size_t made = 0;
		uint8_t* const image98 = pc98Image(disk, sizeof(disk), &made);
		is("the density an .nfd says", image98 ? image98[0x1b] : 0, drive == 0x90 ? 0x20 : 0x10);
		free(image98);
	}
}
// The same disk in another form
static size_t formed(unsigned form, uint8_t* to) {
	size_t at = 0;
	if (form == 0) {
		memcpy(to, image, sizeof(image));
		return sizeof(image);
	}
	memset(to, 0, 0x20000);
	if (form == 2) {                 // .fdi
		uint32_t const header[8] = { 0, 0x90, 4096, 1261568, 1024, 8, 2, 77 };
		for (unsigned n = 0; n < 8; n++) {
			put32(to + 4 * n, header[n]);
		}
		at = 4096;
	} else if (form == 3) {          // .fdd
		memcpy(to, "VFD1.00", 7);
		memset(to + 0xdc, 0xff, 12 * 26 * 160);
		at = 0xdc + 12 * 26 * 160;
	} else if (form >= 4) {          // .nfd, of both kinds
		memcpy(to, form == 4 ? "T98FDDIMAGE.R0" : "T98FDDIMAGE.R1", 14);
		memset(to + 0x120, form == 4 ? 0xff : 0, 16 * 26 * 163);
		at = 0x120 + 16 * 26 * 163;
		put32(to + 0x110, (uint32_t) at);
	}
	for (unsigned track = 0; track < 154; track++) {
		uint32_t const own = 0x120 + 4 * 164 + track * 16 * 9;
		if (form == 5) {
			put32(to + 0x120 + 4 * track, own);
			to[own] = 8;
		}
		for (unsigned s = 0; s < 8; s++) {
			uint8_t const* const from = image + 0x2b0 + (track * 8 + s) * 1040;
			if (form == 3) {
				uint8_t* const e = to + 0xdc + 12 * (26 * track + s);
				memcpy(e, from, 4);
				e[4] = from[16];
				e[5] = 0;
				e[6] = e[7] = 1;
				put32(e + 8, s & 1 ? UINT32_MAX : (uint32_t) at);
				if (s & 1) {
					continue;        // (full of one byte)
				}
			} else if (form >= 4) {
				uint8_t* const e = to + (form == 4 ? 0x120 + 16 * (26 * track + s) : own + 16 + 16 * s);
				memset(e, 0, 16);
				memcpy(e, from, 4);
				e[4] = 1;
				e[10] = form == 5 && s == 0 ? 2 : 0x90 * (form == 4);
				if (e[10] == 2) {
					memset(to + at + 1024, 0, 2048);     // (two more readings)
				}
			}
			memcpy(to + at, from + 16, 1024);
			at += form == 5 && s == 0 ? 3072 : 1024;
		}
	}
	return at;
}
static void command(const char* hex) {
	for (; *hex; hex += 2) {
		char const byte[3] = { hex[0], hex[1], 0 };
		bytes("e490 24c0 3c80 75f8");    // until it wants a byte
		out(0x92, (unsigned) strtoul(byte, NULL, 16));
	}
}
// The controller with its DMA channel: back to cylinder 0, on to 5, and two sectors of it to 1FE00h, over the end of a bank or not
static bool put(unsigned drive, const uint8_t* data, size_t size) {
	static struct ArqDisk* in[2];
	struct ArqDisk* const disk = data ? pc98Disk(data, size) : NULL;
	pc98Give(&pc, drive, disk);
	if (in[drive]) {
		arqDiskClose(in[drive]);
	}
	in[drive] = disk;
	return disk;
}
static void floppy(void) {
	static uint8_t file[2 << 20];
	for (unsigned form = 0; form < 10; form++) {
		// (6 reads into the blue plane, 7 writes, 8 reads that after a restart, and 9 reads into the memory of 256 colours)
		unsigned const over = form & 1, deep = form == 9, screen = form == 6 || deep, writes = form == 7, again = form == 8, what = again ? 0x5a : 83;
		begin();
		disk();
		if (!again) {
			is("the disk is one", put(0, file, formed(form % 6, file)), 1);
		}
		if (deep) {
			out(0x6a, 7); out(0x6a, 0x21);
			bytes("b800e0 8ec0 26c70604000300");     // the first window at the fourth 32 KB
		}
		if (writes) {
			bytes("b8e01f 8ec0 31ff b05a b90004 f3aa");   // 1 KB of 5ah at 1fe00h, and of 5bh after it
			bytes("b82020 8ec0 31ff b05b b90004 f3aa");
		}
		// The slave's interrupt 3 counts at 0:1A00h
		bytes("c7064c000005 c7064e0000f8");
		out(0x00, 0x11); out(0x02, 0x08); out(0x02, 0x80); out(0x02, 0x1d); out(0x02, 0x7f);
		out(0x08, 0x11); out(0x0a, 0x10); out(0x0a, 0x07); out(0x0a, 0x09); out(0x0a, 0xf7);
		out(0x94, 0x80); out(0x94, 0x00);
		bytes("fb 803e001a01 72f9");     // the first: the drive has become ready
		command("08");
		in(0x92, 0x1a10); in(0x92, 0x1a11);
		bytes("c606001a00");
		command("0700");
		bytes("803e001a01 72f9");
		command("08");
		in(0x92, 0x1a12); in(0x92, 0x1a13);
		bytes("c606001a00");
		command("0f0005");
		bytes("803e001a01 72f9");
		command("08");
		in(0x92, 0x1a14); in(0x92, 0x1a15);
		bytes("c606001a00");
		out(0x29, over ? 6 : 2);
		out(0x17, writes ? 0x4a : 0x46); out(0x19, 0);
		out(0x09, 0x00); out(0x09, screen ? 0x90 : 0xfe); out(0x23, screen ? 10 : 1);
		out(0x0b, 0xff); out(0x0b, 0x07);
		out(0x15, 2);
		command(writes ? "450005000303083574" : "460005000303083574");
		bytes("803e001a01 72f9");
		for (unsigned n = 0; n < 7; n++) {
			in(0x92, 0x1a16 + n);
		}
		bytes("c606ff1a01");
		uint8_t* const main = at;
		at = roms.itf + 0x500;
		bytes("50 fe06001a b020 e608 e600 58 cf");
		at = main;
		run(150);
		is("the disk's program is through", pc.ram[0x1aff], 1);
		is("ready, back and on", (unsigned long) pc.ram[0x1a12] << 24 | (unsigned) pc.ram[0x1a13] << 16 | (unsigned) pc.ram[0x1a14] << 8 | pc.ram[0x1a15], 0x20002005);
		is("the reading's end", (unsigned) pc.ram[0x1a16] << 16 | (unsigned) pc.ram[0x1a17] << 8 | pc.ram[0x1a18], 0);
		if (deep) {
			is("the first sector in 256 colours", pc.deep[0x19000], 83);
			is("the second one", pc.deep[0x19400], 84);
			is("nothing after those there", pc.deep[0x19800], 0);
			is("nor in the plane", pc.planes[0][0][0x1000], 0);
			put(0, NULL, 0);
			continue;
		}
		if (screen) {
			is("the first sector's start on the screen", pc.planes[0][0][0x1000], 83);
			is("its end", pc.planes[0][0][0x13ff], 83);
			is("the second one's there", pc.planes[0][0][0x1400], 84);
			is("and nothing after those", pc.planes[0][0][0x1800], 0);
			put(0, NULL, 0);
			continue;
		}
		if (writes) {
			is("the disk is written on", arqDiskChanged(pc.drives.disk[0]), 1);
			continue;
		}
		is("the first sector", pc.ram[0x1fe00], what);
		is("up to the bank's end", pc.ram[0x1ffff], what);
		is("over it", pc.ram[over ? 0x20000 : 0x10000], what);
		is("the second sector", pc.ram[over ? 0x20200 : 0x10200], what + 1);
		is("and nothing after it", pc.ram[over ? 0x20600 : 0x10600], 0);
		put(0, NULL, 0);
	}
}

// A 1.44 MB disk: its last sector is read with the drive set for one by port 4BEh, and nothing is found without; nor on a 1 MB disk with it
static void dense(void) {
	static uint8_t file[1474560];
	for (unsigned n = 0; n < sizeof(file) / 512; n++) {
		memset(file + 512 * n, (int) (n * 7 + (n >> 8)), 512);
	}
	unsigned const which = (5 * 2 + 1) * 18 + 17;
	for (unsigned form = 0; form < 3; form++) {
		begin();
		disk();
		is("the disk is one", put(0, file, form == 2 ? 1228800 : sizeof(file)), 1);
		bytes(form ? "babe04 b011 ee ec a2201a" : "babe04 b010 ee ec a2201a");
		bytes("b020 ee ec a2211a");
		bytes("c7064c000005 c7064e0000f8");
		out(0x00, 0x11); out(0x02, 0x08); out(0x02, 0x80); out(0x02, 0x1d); out(0x02, 0x7f);
		out(0x08, 0x11); out(0x0a, 0x10); out(0x0a, 0x07); out(0x0a, 0x09); out(0x0a, 0xf7);
		out(0x94, 0x80); out(0x94, 0x00);
		bytes("fb 803e001a01 72f9");
		command("08");
		in(0x92, 0x1a10); in(0x92, 0x1a11);
		bytes("c606001a00");
		command("0f0405");
		bytes("803e001a01 72f9");
		command("08");
		in(0x92, 0x1a14); in(0x92, 0x1a15);
		bytes("c606001a00");
		out(0x29, 2); out(0x17, 0x46); out(0x19, 0);
		out(0x09, 0x00); out(0x09, 0xe0); out(0x23, 1);
		out(0x0b, 0xff); out(0x0b, 0x01);
		out(0x15, 2);
		command(form == 2 ? "4604050101020f1bff" : "460405011202121bff");
		bytes("803e001a01 72f9");
		for (unsigned n = 0; n < 7; n++) {
			in(0x92, 0x1a16 + n);
		}
		bytes("c606ff1a01");
		uint8_t* const main = at;
		at = roms.itf + 0x500;
		bytes("50 fe06001a b020 e608 e600 58 cf");
		at = main;
		run(150);
		is("the dense disk's program is through", pc.ram[0x1aff], 1);
		is("the first drive's mode", pc.ram[0x1a20], form ? 0xff : 0xfe);
		is("the second one's", pc.ram[0x1a21], 0xfe);
		is("whether it was read", pc.ram[0x1a16] >> 6, form != 1);
		is("what was", pc.ram[0x1e000], form == 1 ? (uint8_t) (which * 7 + (which >> 8)) : 0);
		put(0, NULL, 0);
	}
}

// A kanji in the text, its two halves told apart by the first byte's bit 7, and the simple graphics
static void written(void) {
	begin();
	unsigned const glyph = 0x1800 + ((0x46 - 0x20 - 1) * 96 + 0x7c - 0x20) * 32;
	roms.font[glyph] = 0x81;
	roms.font[glyph + 16] = 0x42;
	bytes("b800a0 8ec0 26c7060000267c 26c7060200a67c 26c70604000900");
	bytes("26c7060600267c 26c7060800267c 26c7060a00267c");   // and with the same code in both its cells, and a third
	memset(pc.ownFont, 0, sizeof(pc.ownFont));
	pc.ownFont[0][0x21 * 32] = 0x81;
	pc.ownFont[0][0x21 * 32 + 16] = 0x42;
	bytes("26c7060e005621 26c70610005621 26c70612005621 26c70614000000 26c6060e20e1 26c6061020e1 26c6061220e1");
	bytes("26c6060020e1 26c6060220e1 26c6060420f1 26c6060620e1 26c6060820e1 26c6060a20e1");
	bytes("26c7061800267c 26c7061a000000 26c6061820e1 26c6061a20e1");      // and one with an empty cell after it, where its right half still is
	static uint8_t const sync[8] = { 0x10, 0x4e, 0x07, 0x25, 0x07, 0x07, 0x90, 0x65 };
	out(0x62, 0x0e);
	for (unsigned n = 0; n < 8; n++) {
		out(0x60, sync[n]);
	}
	out(0x62, 0x47); out(0x60, 80);
	out(0x62, 0x4b); out(0x60, 0x0f); out(0x60, 0x00); out(0x60, 0x7b);
	out(0x68, 0x0f); out(0x68, 0x01); out(0x62, 0x6f); out(0x62, 0x0d);
	run(4);
	unsigned got = 0, blocks = 0;
	for (unsigned x = 0; x < 16; x++) {
		got = got << 1 | (pc.picture[x] != 0);
	}
	for (unsigned x = 16; x < 24; x++) {
		blocks = blocks << 1 | (pc.picture[x] != 0);
	}
	is("a kanji's first line", got, 0x8142);
	got = 0;
	for (unsigned x = 24; x < 48; x++) {
		got = got << 1 | (pc.picture[x] != 0);
	}
	is("the same code twice, and again", got, 0x814281);
	got = 0;
	for (unsigned x = 56; x < 80; x++) {
		got = got << 1 | (pc.picture[x] != 0);
	}
	is("and with a character made here", got, 0x814281);
	got = 0;
	for (unsigned x = 96; x < 112; x++) {
		got = got << 1 | (pc.picture[x] != 0);
	}
	is("and with an empty cell after it", got, 0x8142);
	is("simple graphics", blocks, 0xf0);
	is("and three blocks on", pc.picture[12 * 640 + 16] ? 1 : 0, 1);
}

// Switch 2-8 in what the battery keeps, with its byte's parity; and the 256 colours' palette is another than the eight's
static void clocked(void) {
	for (unsigned fast = 0; fast < 2; fast++) {
		pc.fast = fast;
		pc.switches[0][1] = fast ? 0xf2 : 0x73;
		pc.ownFont[1][49] = pc.switches[0][1];
		begin();
		bytes("b021 e66a b0ff e6a8 e6aa e6ae b020 e66a");
		out(0x6a, 0x83); out(0x6a, 0x85); out(0x6a, 0x82 + fast);
		in(0x31, 0x1900);
		run(1);
		is("switch 2-8", pc.ram[0x1900] >> 7, !fast);
		is("its byte's parity", __builtin_popcount(pc.switches[0][1]) & 1, 1);
		is("and what the self-test keeps of it", pc.ownFont[1][49], pc.switches[0][1]);
		is("the eight colours", pc.m.video.digital[0], 0x37);
		is("the 256 colours", pc.m.video.deepColors[255][2], 0xff);
		is("the clock", pc.m.video.clocks, 2 + fast);
	}
	pc.fast = false;
	memset(pc.switches, 0, sizeof(pc.switches));
	pc.ownFont[1][49] = 0;
}

// What the battery keeps in the characters' memory is in a bank of its own
static void apart(void) {
	begin();
	out(0xa1, 0x20); out(0xa3, 0x56); out(0xa5, 8);
	bytes("ba1e8e b004 ee b0aa e6a9 b000 ee b033 e6a9 b004 ee e4a9 a20019 b000 ee e4a9 a20119");
	run(1);
	is("the kept one and the usual one", pc.ram[0x1900] << 8 | pc.ram[0x1901], 0xaa33);
}

static void out16(unsigned port, unsigned data) {
	*at++ = 0xba; *at++ = (uint8_t) port; *at++ = (uint8_t) (port >> 8);
	*at++ = 0xb8; *at++ = (uint8_t) data; *at++ = (uint8_t) (data >> 8);
	*at++ = 0xef;
}
// How often what is heard goes up through nothing in 20 frames
static unsigned waves(unsigned* loudest) {
	unsigned times = 0;
	bool low = false;
	*loudest = 0;
	for (unsigned frame = 0; frame < 24; frame++) {
		pc98RunFrame(&pc);
		for (unsigned n = 0; n < pc.heard.count && frame >= 4; n++) {
			int const v = pc.heard.samples[2 * n];
			*loudest = v > (int) *loudest ? (unsigned) v : *loudest;
			times += low && v > 200;
			low = v < -200 || (low && v <= 200);
		}
	}
	return times;
}
static void ym(unsigned reg, unsigned data) { out16(0x188, 0); at -= 4; bytes("b0"); *at++ = (uint8_t) reg; bytes("ee ba8a01 b0"); *at++ = (uint8_t) data; bytes("ee"); }
static bool near(unsigned is, unsigned wanted) { return is + 3 >= wanted && is <= wanted + 3; }
static void heard(void) {
	unsigned loudest;
	// 20 frames are 0.3545 s
	begin();
	run(1);
	is("nothing to hear", waves(&loudest), 0);
	is("samples in a frame", pc.heard.count >= 850 && pc.heard.count <= 852, 1);
	begin();
	out16(0x3fdf, 0); at -= 4; bytes("b076 ee badb3f b000 ee b00a ee");   // 2.4576 MHz by 2560: 960 Hz
	out(0x37, 0x92);
	out(0x37, 6);
	run(1);
	is("the buzzer", near(waves(&loudest), 340), 1);
	begin();
	ym(0, 0x7d); ym(1, 0); ym(7, 0x3e); ym(8, 15);   // 1.9968 MHz by 16 and 125: 998 Hz
	run(1);
	is("the PSG", near(waves(&loudest), 354), 1);
	begin();
	ym(0x28, 0); ym(0xb0, 7); ym(0xb4, 0xc0);
	for (unsigned n = 0; n < 16; n += 4) {
		ym(0x30 + n, 1); ym(0x40 + n, n == 12 ? 0 : 127); ym(0x50 + n, 31); ym(0x60 + n, 0); ym(0x70 + n, 0); ym(0x80 + n, 15);
	}
	ym(0xa4, 0x22); ym(0xa0, 0x69); ym(0x28, 0xf0);   // 617 * 2^3 * 55467 / 2^20: 261 Hz
	run(1);
	is("the FM", near(waves(&loudest), 93), 1);
	is("the FM is heard", loudest > 2000, 1);
}
// Its timer's interrupt, the DAC's, and a joystick
static void asked(void) {
	begin();
	ym(0x24, 0xff); ym(0x25, 0); ym(0x27, 0x05);     // four samples from now
	bytes("ba8801 b9ffff ec a801 e0fb a20017");      // in al, dx; test al, 1; loopnz... until the flag is there
	run(2);
	is("timer A's flag", pc.ram[0x1700] & 3, 0);
	run(2);
	pc98RunFrame(&pc);
	uint8_t flags;
	pc98SoundIn(&pc, 0x188, pc.m.clock, &flags);
	is("it is set later", flags & 3, 1);
	is("and interrupts", pc98SoundInterrupt(&pc), 1);
	pc.pads[0] = 0x11;
	pc98SoundOut(&pc, 0x188, 0, 14);
	pc98SoundIn(&pc, 0x18a, 0, &flags);
	is("up, the first button and interrupt 5", flags, 0xee);
	begin();
	run(1);
	uint64_t const from = pc.m.clock;
	pc98SoundOut(&pc, 0xa46a, from, 0xb2);           // 16 bits, both sides
	pc98SoundOut(&pc, 0xa468, from, 0x08);
	pc98SoundOut(&pc, 0xa468, from, 0x24);           // 11.025 kHz
	pc98SoundOut(&pc, 0xa46a, from, 1);              // to ask with 128 left
	pc98SoundOut(&pc, 0xa468, from, 0xa4);
	for (unsigned n = 0; n < 528; n++) {
		pc98SoundOut(&pc, 0xa46c, from, n & 2 ? 0x10 : 0x20);
	}
	uint64_t const next = pc98SoundNext(&pc);        // a hundred samples
	is("when the DAC asks for more", next - from >= 190952 && next - from <= 190956, 1);
	pc98SoundRun(&pc, next - 100);
	is("not before", pc98SoundInterrupt(&pc), 0);
	pc98SoundRun(&pc, next + 1);
	is("and then", pc98SoundInterrupt(&pc), 1);
	is("left", pc.m.sound.dac[0], 0x2020);
	is("right", pc.m.sound.dac[1], 0x1010);
	pc98SoundOut(&pc, 0xa468, next, 0xa4);
	is("taken back", pc98SoundInterrupt(&pc), 0);
}
// A tone's top and bottom in what comes out, over a tenth of a second
static int swing(uint64_t* now) {
	int least = 1 << 20, most = -least;
	pc98SoundRun(&pc, *now += 200000);
	for (unsigned n = 0; n < 50000; n++) {
		pc98SoundRun(&pc, *now += 42);
		int const level = pc.m.sound.out.level[0];
		least = level < least ? level : least;
		most = level > most ? level : most;
	}
	return most - least;
}
// The PC-9801-86's balance and its volumes, as recorded: a PSG square is 8.79 dB under an FM sine, and samples reach 15.31 dB over it
static void balance(void) {
	static uint8_t const sine[][2] = {
		{ 0x30, 1 }, { 0x40, 0 }, { 0x44, 0x7f }, { 0x48, 0x7f }, { 0x4c, 0x7f }, { 0x50, 0x1f }, { 0x54, 0x1f }, { 0x58, 0x1f }, { 0x5c, 0x1f },
		{ 0x60, 0 }, { 0x70, 0 }, { 0x80, 15 }, { 0xb0, 7 }, { 0xb4, 0xc0 }, { 0xa4, 0x2a }, { 0xa0, 8 }, { 0x28, 0xf0 },
	};
	begin();
	run(1);
	uint64_t now = pc.m.clock;
#define YM(r, v) (pc98SoundOut(&pc, 0x188, now, r), pc98SoundOut(&pc, 0x18a, now, v), pc98SoundRun(&pc, now += 1000))
	for (unsigned n = 0; n < sizeof(sine) / 2; n++) {
		YM(sine[n][0], sine[n][1]);
	}
	int const fm = swing(&now);
	YM(0x40, 0x7f);
	YM(0, 0x1c); YM(1, 1); YM(7, 0xbe); YM(8, 15);
	int const psg = swing(&now);
	is("the PSG under the FM", psg * 1000 / fm >= 254 && psg * 1000 / fm <= 260, 1);      // 10^(-8.79/20) / sqrt 2 = 0.257
	YM(8, 12);
	int const lower = swing(&now);
	is("its volume 12", lower * 1000 / psg >= 380 && lower * 1000 / psg <= 388, 1);        // -8.32 dB
	pc98SoundOut(&pc, 0xa466, now, 8);
	YM(8, 15);
	int const turned = swing(&now);
	is("the board's volume at 8", turned * 1000 / psg >= 168 && turned * 1000 / psg <= 178, 1);   // -15.2 dB
	YM(8, 0);
	pc.m.sound.dac[0] = 32767;
	pc98SoundOut(&pc, 0xa466, now, 0xa0);
	int const sample = pc.m.sound.out.level[0] * 2;
	is("a full sample over the FM", sample * 100 / fm >= 577 && sample * 100 / fm <= 589, 1);  // 10^(15.31/20) = 5.83
#undef YM
}

// A state goes on as the machine did, and one with anything in it does no harm
static uint32_t sumOf(const void* data, size_t size, uint32_t sum) {
	for (size_t n = 0; n < size; n++) {
		sum = (sum ^ ((const uint8_t*) data)[n]) * 16777619;
	}
	return sum;
}
static uint32_t goesOn(void) {
	uint32_t sum = 2166136261;
	for (unsigned n = 0; n < 4; n++) {
		pc98RunFrame(&pc);
		sum = sumOf(pc.heard.samples, pc.heard.count * 2 * sizeof(int32_t), sumOf(pc.picture, sizeof(pc.picture), sum));
	}
	return sumOf(pc.ram, 0x4000, sum);
}
static void stated(void) {
	begin();
	ym(0, 0x7d); ym(7, 0x3e); ym(8, 15);
	ym(0xb0, 7); ym(0xb4, 0xc0); ym(0x40, 0); ym(0x50, 31); ym(0x80, 15); ym(0xa4, 0x22); ym(0xa0, 0x69); ym(0x28, 0xf0);
	bytes("ff061019 8b161019 81e2ff3f 71f4 ebf2");   // counts, for ever
	run(3);
	size_t const size = pc98StateSize(&pc);
	uint8_t* const state = malloc(size);
	pc98SaveState(&pc, state);
	uint32_t const first = goesOn();
	is("a state is taken back", pc98LoadState(&pc, state, size), 1);
	is("and goes on the same", goesOn() == first, 1);
	is("not a short one", pc98LoadState(&pc, state, size - 1), 0);
	// One that was never switched on takes it too, and has the same drives
	static struct Pc98 fresh;
	is("a machine that was never on", pc98Create(&fresh, pc.ramSize, pc.roms) && pc98LoadState(&fresh, state, size), 1);
	is("has its drives", !memcmp(fresh.drives.heads, pc.drives.heads, sizeof(pc.drives.heads)) && fresh.drives.heads[1] == 2 && fresh.drives.cylinders == pc.drives.cylinders && fresh.drives.four && fresh.drives.clock == pc.drives.clock, 1);
	uint8_t* const again = malloc(size);
	pc98SaveState(&fresh, again);
	is("and the same state", memcmp(state, again, size), 0);
	free(again);
	pc98Destroy(&fresh);
	uint32_t random = 1;
	uint8_t* const spoilt = malloc(size);
	for (unsigned test = 0; test < 150; test++) {
		memcpy(spoilt, state, size);
		for (unsigned n = 0; n < 1u << (test % 11); n++) {
			random = random * 1103515245 + 12345;
			spoilt[16 + (random >> 8) % sizeof(pc.m)] = (uint8_t) (random >> 3);
		}
		is("a spoilt one is taken", pc98LoadState(&pc, spoilt, size), 1);
		pc98RunFrame(&pc);
	}
	free(state);
	free(spoilt);
}

// Compiled and interpreted, a program does the same to the clock: with the timer's interrupt, ports, both displays' memory, the memory's window
// at 80000h put elsewhere and back, and code that is written over
static uint32_t runs(bool interpreted, uint32_t* counted) {
	pc.interpreted = interpreted;
	begin();
	bytes("c70620000005 c706220000f8");
	out(0x00, 0x11); out(0x02, 0x08); out(0x02, 0x80); out(0x02, 0x1d); out(0x02, 0xfe);
	out(0x77, 0x36); out(0x71, 0x37); out(0x71, 0x13);
	// The program goes to 1000:0, where the memory is plain, and runs there
	bytes("b80010 8ec0 0e 1f be0006 31ff b90001 f3a4 31c0 8ed8 ea00000010");
	uint8_t* const main = at;
	at = roms.itf + 0x500;
	bytes("50 ff060010 b020 e600 58 cf");
	at = roms.itf + 0x600;
	bytes("fb b800a8 8ec0 31ff 31db"               // es = a800h
		"b91200 01cb d1c3 31db 01c3 8907 268805 268a25 47 81e7ff3f e2ea"
		"66ff060410 e460 2401 00060810"           // counts, and the display's status
		"2efe063b00 b000 00060910"                // (the byte at 3bh is the one the instruction before writes)
		"ba6104 b008 ee a10010 2ea3f000"
		"ebc3");
	at = main;
	uint32_t sum = 2166136261;
	pc.trace = NULL;
	bytes("f4 ebfd");
	pc98Power(&pc);
	for (unsigned n = 0; n < 40; n++) {
		pc98RunFrame(&pc);
		struct X86 const* const c = &pc.m.cpu;
		sum = sumOf(c->r, sizeof(c->r), sumOf(&c->ip, 4, sumOf(&pc.m.clock, 8, sumOf(pc.ram, 0x20000, sumOf(pc.planes, sizeof(pc.planes), sum)))));
	}
	memcpy(counted, pc.ram + 0x1004, 4);
	pc.interpreted = false;
	return sum;
}
static void compiled(void) {
	uint32_t counted[2];
	uint32_t const own = runs(true, &counted[0]), other = runs(false, &counted[1]);
	is("the program runs", counted[0] > 500, 1);
	is("as often when compiled", counted[1], counted[0]);
	is("and does all the same", other == own, 1);
}

// Another speed at port 534h, and a halt with the interrupts off: the processor starts again
static void speed(void) {
	begin();
	bytes("bb0010 8edb fe060000 803e000003 7307 ba3405 ec 3401 ee f4 ebfd");   // counts, and changes it the first two times
	pc98Power(&pc);
	for (unsigned n = 0; n < 3; n++) {
		pc98RunFrame(&pc);
	}
	is("another speed starts the processor again", pc.ram[0x10000], 3);
	is("and only another", pc.m.cpu.halted, 1);
}

// The hard disk: a sector read through the ports, each time with its interrupt, and written to another place. From a state the same happens again
static uint8_t sectors[10 * 8 * 17][512];
static bool sectorRead(void* o, uint32_t n, uint8_t* data) { return (void) o, memcpy(data, sectors[n], 512), true; }
static bool sectorWrite(void* o, uint32_t n, const uint8_t* data) { return (void) o, memcpy(sectors[n], data, 512), true; }
static void wide(unsigned port, unsigned data) {
	*at++ = 0xba;                    // mov dx, port; mov al, data; out dx, al
	*at++ = (uint8_t) port;
	*at++ = (uint8_t) (port >> 8);
	*at++ = 0xb0;
	*at++ = (uint8_t) data;
	*at++ = 0xee;
}
static void ask(unsigned cylinder, unsigned head, unsigned sector, unsigned what) {
	wide(0x644, 1);
	wide(0x646, sector);
	wide(0x648, cylinder);
	wide(0x64a, 0);
	wide(0x64c, 0xa0 | head);
	wide(0x64e, what);
	bytes("ba4c07 ec 2488 3c08 75f9 ba4006 b90001");   // until it has or wants data, by the port that leaves the interrupt; 256 words
}
static void hardDisk(void) {
	static struct AtaStore const store = { sectorRead, sectorWrite, NULL };
	for (unsigned n = 0; n < sizeof(sectors); n++) {
		sectors[n >> 9][n & 511] = (uint8_t) (n * 7 + (n >> 9));
	}
	begin();
	bytes("8ec0 c70644000006 c706460000f8");
	out(0x00, 0x11); out(0x02, 0x08); out(0x02, 0x80); out(0x02, 0x1d); out(0x02, 0x7f);
	out(0x08, 0x11); out(0x0a, 0x10); out(0x0a, 0x07); out(0x0a, 0x09); out(0x0a, 0xfd);
	bytes("fb bb0000 ba4c07 ec a880 75fb");           // (it is busy after the power comes on)
	ask(3, 2, 5, 0x20);
	bytes("bf0020 f36d bb0800 b90000 e2fe 4b 75f8");  // (and a pause of more than a frame)
	ask(7, 1, 9, 0x30);
	bytes("be0020 f36f ba4c07 ec a880 75fb");
	wide(0x432, 1);                                   // the second connector, where nothing is
	bytes("ba4e06 ec a20130 f4 ebfd");
	at = roms.itf + 0x600;
	bytes("50 52 ba4e06 ec fe060030 b020 e608 e600 5a 58 cf");
	pc.hard = ataOpenStore(&store, 10, 8, 17, PC98_CLOCK_RATE);
	pc98Power(&pc);
	enum { FROM = (3 * 8 + 2) * 17 + 4, TO = (7 * 8 + 1) * 17 + 8, FRAMES = 60 };
	static uint8_t state[8 << 20];
	bool fits = pc98StateSize(&pc) <= sizeof(state);
	for (unsigned n = 0; n < FRAMES; n++) {
		if (n == 1 && fits) {                         // (between the two)
			pc98SaveState(&pc, state);
		}
		pc98RunFrame(&pc);
	}
	is("a sector is read", memcmp(pc.ram + 0x2000, sectors[FROM], 512), 0);
	is("and written elsewhere", memcmp(sectors[TO], sectors[FROM], 512), 0);
	is("with an interrupt for each", pc.ram[0x3000], 2);
	is("nothing is on the second connector", pc.ram[0x3001], 0x7f);
	uint32_t const sum = sumOf(pc.ram, 0x4000, 0);
	is("the state fits", fits, 1);
	memset(sectors[TO], 0, 512);
	is("a state is taken back", fits && pc98LoadState(&pc, state, pc98StateSize(&pc)), 1);
	for (unsigned n = 1; n < FRAMES; n++) {
		pc98RunFrame(&pc);
	}
	is("and the same comes of it", sumOf(pc.ram, 0x4000, 0), sum);
	is("on the disk too", memcmp(sectors[TO], sectors[FROM], 512), 0);
	ataClose(pc.hard);
	pc.hard = NULL;
}

// The graphics controller draws the same rectangle with either clock, for which programs count its pitch in cycles of the display
static void boxed(void) {
	static uint8_t first[sizeof(pc.planes[0])];
	for (unsigned fast = 0; fast < 2; fast++) {
		static uint8_t const all[] = { 1, 0x47, 0, 0, 1, 0x0f, 0, 2, 1, 0x78, 0, 0xff, 0, 0xff, 1, 0x23, 1, 0x49, 0, 0x91, 0, 0x41, 0, 0x50,
			1, 0x4c, 0, 0x40, 0, 3, 0, 0x40, 0, 21, 0, 0, 0, 13, 0, 0, 0, 0xff, 0, 0xff, 0, 21, 0, 0, 1, 0x6c };   // (20 dots along and 10 down, 14 by 22)
		begin();
		out(0x6a, 7); out(0x6a, 0x82 + fast); out(0x6a, 0x84 + fast);
		for (unsigned n = 0; n < sizeof(all); n += 2) {
			out(all[n] ? 0xa2 : 0xa0, n == 2 ? 40u << fast : all[n + 1]);
		}
		run(4);
		unsigned dots = 0;
		for (unsigned n = 0; n < sizeof(first); n++) {
			dots += (unsigned) __builtin_popcount(((uint8_t const*) pc.planes[0])[n]);
		}
		is("a rectangle's dots", dots, 2 * 14 + 2 * 22 - 4);
		if (!fast) {
			memcpy(first, pc.planes[0], sizeof(first));
		}
		is("in the same places with both clocks", memcmp(first, pc.planes[0], sizeof(first)), 0);
	}
}

// A drive with nothing in it is only there for the chip while the board holds its ready line
static void emptyDrive(void) {
	begin();
	run(2);
	for (unsigned forced = 0; forced < 2; forced++) {
		uint8_t data;
		pc98FloppyOut(&pc, 0x94, 0x98);
		pc98FloppyOut(&pc, 0x94, forced ? 0x58 : 0x18);
		for (unsigned n = 0; n < 40; n++) {
			pc98RunFrame(&pc);
		}
		for (unsigned n = 0; n < 8; n++) {           // (what it told of so far)
			pc98FloppyOut(&pc, 0x92, 8);
			pc98FloppyIn(&pc, 0x92, &data);
			if (data == 0x80) {
				break;
			}
			pc98FloppyIn(&pc, 0x92, &data);
		}
		pc98FloppyOut(&pc, 0x92, 7);
		pc98FloppyOut(&pc, 0x92, 1);
		for (unsigned n = 0; n < 60; n++) {
			pc98RunFrame(&pc);
		}
		pc98FloppyOut(&pc, 0x92, 8);
		pc98FloppyIn(&pc, 0x92, &data);
		is("an empty drive", data, forced ? 0x21 : 0x69);
	}
}

// 256 colours: a byte to a dot, through two windows whose places are set where the fourth plane was, or all of it at once above 15 MB
static void deep(void) {
	begin();
	out(0x6a, 7); out(0x6a, 0x21); out(0x68, 0x0f);
	static uint8_t const sync[8] = { 0x02, 0x26, 0x03, 0x11, 0x83, 0x07, 0x90, 0x65 };
	for (unsigned port = 0x60; port <= 0xa0; port += 0x40) {
		out(port + 2, 0x0e);
		for (unsigned n = 0; n < 8; n++) {
			out(port, port == 0x60 && n == 1 ? 0x4e : port == 0x60 && n == 2 ? 0x07 : port == 0x60 && n == 3 ? 0x25 : port == 0x60 && n == 4 ? 0x07 : sync[n]);
		}
	}
	out(0x62, 0x6f);
	out(0xa2, 0x47); out(0xa0, 40); out(0xa2, 0x70); out(0xa0, 0); out(0xa0, 0); out(0xa0, 0x00); out(0xa0, 0x19); out(0xa2, 0x6e); out(0xa2, 0x0d);
	out(0xa8, 0x9c); out(0xaa, 0x12); out(0xac, 0x34); out(0xae, 0x56);
	bytes("b800e0 8ec0 26c70604000100 26c70606000900");     // es = E000h; the windows at the memory's second 32 KB and its tenth
	bytes("b800a8 8ec0 26c606050077 b800b0 8ec0 26c60607009c");
	bytes("26a00700 a20020");
	// RAM from above the first megabyte over the windows, and away again
	bytes("ba6304 b012 ee b800a8 8ec0 26c606060033 26a00600 a20120 ba6304 b00a ee 26a00600 a20220");
	run(3);
	is("RAM over the window has what is written there", pc.ram[0x128006], 0x33);
	is("and is read", pc.ram[0x2001], 0x33);
	is("and the dots don't have it", pc.deep[0x8006] | pc.ram[0x2002], 0);
	is("a dot is in its bank", pc.deep[0x8005], 0x77);
	is("and one of the other window", pc.deep[0x9 * 0x8000 + 7], 0x9c);
	is("where it is read again", pc.ram[0x2000], 0x9c);
	is("the planes don't have it", pc.planes[0][0][5] | pc.planes[0][1][7], 0);
	uint8_t data = 0;
	pc98VideoOut(&pc, 0x9a0, 0x0a);
	pc98VideoIn(&pc, 0x9a0, &data); is("the mode is told of", data & 1, 1);
	pc98VideoOut(&pc, 0xa8, 0x9c);
	pc98VideoIn(&pc, 0xac, &data); is("and a colour's red", data, 0x34);
	is("no flat window yet", pc98DeepAt(&pc, 0xf08005), UINT32_MAX);
	pc98DeepWrite(&pc, 0xe0102, 1);
	is("then there is", pc98DeepRead(&pc, 0xf08005), 0x77);
	is("at the end of the addresses too", pc98DeepRead(&pc, 0xfff08005), 0x77);
	pc.deep[640 * 3 + 21] = 0x9c;
	pc.deep[0x40000 + 640 * 3 + 22] = 0x9c;
	pc98RunFrame(&pc);
	is("it is seen", pc.picture[640 * 3 + 21] & 0xffffff, 0x341256);
	pc98VideoOut(&pc, 0xa4, 1);
	pc98RunFrame(&pc);
	is("and the other page", pc.picture[640 * 3 + 22] & 0xffffff, 0x341256);
}

// Writes all over the 256 colours' windows and what is beside them, while their banks change: the same whether they are compiled code's or not
static uint32_t scattered(bool interpreted) {
	pc.interpreted = interpreted;
	begin();
	out(0xf2, 0);                    // all the address lines
	out(0x6a, 7); out(0x6a, 0x21); out(0x68, 0x0f);
	static uint8_t const sync[2][8] = { { 0x02, 0x4e, 0x07, 0x25, 0x07, 0x07, 0x90, 0x65 }, { 0x02, 0x26, 0x03, 0x11, 0x83, 0x07, 0x90, 0x65 } };
	for (unsigned g = 0; g < 2; g++) {
		out(g ? 0xa2 : 0x62, 0x0e);
		for (unsigned n = 0; n < 8; n++) {
			out(g ? 0xa0 : 0x60, sync[g][n]);
		}
	}
	out(0x62, 0x6f); out(0xa2, 0x6e); out(0x62, 0x0d); out(0xa2, 0x0d);
	bytes("b90001 88c8 e6a8 e6aa f6d0 e6ac e6ae e2f2");   // the colours
	// es from 0 to the end of all addresses, by way of protected mode; the flat window; then to 1000:0
	bytes("2e0f0116f006 0f20c0 0c01 0f22c0 eb00 b80800 8ec0 0f20c0 24fe 0f22c0 2667c60502010e0001");
	bytes("0e 1f be0008 06 b80010 8ec0 31ff b90002 f3a4 07 31c0 8ed8 66bb78563412 ea00000010");
	uint8_t* const main = at;
	at = roms.itf + 0x6f0;
	bytes("0f00 00870f00");
	at = roms.itf + 0x708;
	bytes("ffff0000 0092cf00");
	at = roms.itf + 0x800;
	static const char* const places[] = { "6681e7ffff0100 6681c700800a00", "6681e7ffff0f00 6681c70000f000", "6681e7ffff0700 6681c70000f0ff" };
	for (unsigned n = 0; n < 3; n++) {
		bytes("6669db0d661900 6681c35ff36e3c 6689df 66c1ef07");
		bytes(places[n]);
		bytes("266766891f 2667895f05 2667885f0b");
	}
	bytes("2667881d04000e00 66ff060410 e9");
	unsigned const back = 0x800 - (unsigned) (at + 2 - roms.itf);
	*at++ = (uint8_t) back;
	*at++ = (uint8_t) (back >> 8);
	at = main;
	bytes("f4 ebfd");
	pc98Power(&pc);
	uint32_t sum = 2166136261;
	for (unsigned n = 0; n < 20; n++) {
		pc98RunFrame(&pc);
		sum = sumOf(pc.m.cpu.r, sizeof(pc.m.cpu.r), sumOf(&pc.m.clock, 8, sumOf(pc.ram, 0x20000, sumOf(pc.planes, sizeof(pc.planes), sumOf(pc.deep, sizeof(pc.deep), sumOf(pc.picture, PC98_WIDTH * 400 * 4, sum))))));
	}
	pc.interpreted = false;
	return sum;
}
static void scattering(void) {
	uint32_t const own = scattered(true);
	uint32_t rounds, lit[2] = { 0 };
	memcpy(&rounds, pc.ram + 0x1004, 4);
	for (unsigned n = 0; n < sizeof(pc.deep); n++) {
		lit[n >= sizeof(pc.deep) / 2] += !!pc.deep[n];
	}
	is("writes to the windows go on", rounds > 500, 1);
	is("and reach all of the dots", lit[0] > 1000 && lit[1] > 1000, 1);
	is("the same when compiled", scattered(false) == own, 1);
}

// Lines that stay as they were aren't drawn again: a frame after any change is as one drawn with nothing known
static uint32_t dice = 1;
static unsigned any(unsigned below) {
	dice ^= dice << 13;
	dice ^= dice >> 17;
	dice ^= dice << 5;
	return (dice >> 8) % below;
}
static void redrawn(void) {
	static uint32_t picture[PC98_WIDTH * PC98_TALLEST];
	uint8_t* const state = malloc(pc98StateSize(&pc));
	begin();
	for (unsigned n = 0; n < sizeof(roms.font); n++) {
		roms.font[n] = any(3) ? 0 : (uint8_t) any(256);
	}
	static uint8_t const sync[2][8] = { { 0x10, 0x4e, 0x07, 0x25, 0x07, 0x07, 0x90, 0x65 }, { 0x06, 0x26, 0x03, 0x11, 0x83, 0x07, 0x90, 0x65 } };
	for (unsigned g = 0; g < 2; g++) {
		unsigned const port = g ? 0xa0 : 0x60;
		out(port + 2, 0x0e);
		for (unsigned n = 0; n < 8; n++) {
			out(port, sync[g][n]);
		}
		out(port + 2, 0x47); out(port, g ? 40 : 80);
		out(port + 2, 0x4b); out(port, g ? 0 : 0x0f); out(port, 0); out(port, 0x7b);
	}
	out(0xa2, 0x70); out(0xa0, 0); out(0xa0, 0); out(0xa0, 0); out(0xa0, 0x19);
	out(0x68, 0x0f); out(0x62, 0x6f); out(0xa2, 0x6e); out(0x62, 0x0d); out(0xa2, 0x0d);
	run(3);
	unsigned differ = 0, still = 0, lit = 0;
	for (unsigned round = 0; round < 400; round++) {
		for (unsigned changes = any(4); changes; changes--) {
			unsigned const place = any(80 * 25) * 2;
			switch (any(16)) {
			case 0: case 1: pc.text[place] = (uint8_t) (any(3) ? any(256) : 0x36 + any(2) * 128); break;
			case 2: pc.text[place + 1] = (uint8_t) (any(2) ? any(128) : 0); break;
			case 3: case 4: pc.text[0x2000 + place] = (uint8_t) any(256); break;
			case 5: pc.text[place] = 0x56; pc.text[place + 1] = 0x21; pc.text[0x2000 + place] = 0xe1; break;
			case 6: pc.ownFont[any(2)][0x21 * 32 + any(32)] = (uint8_t) any(256); break;
			case 7: case 8: pc.planes[any(2)][any(4)][any(80 * 400)] = (uint8_t) any(256); break;
			case 9: pc.deep[any(PC98_DEEP)] = (uint8_t) any(256); break;
			case 10: pc98VideoOut(&pc, 0x68, any(6) ? any(12) : 14 + (any(4) != 0)); break;
			case 11: pc98VideoOut(&pc, 0xa8, any(256)); pc98VideoOut(&pc, 0xaa + 2 * any(3), any(256)); break;
			case 12: pc98VideoOut(&pc, 0x6a, any(2)); pc98VideoOut(&pc, 0xa4, any(2)); break;
			case 13: pc.m.video.deep = any(3) == 0; pc.m.video.deepWhole = any(2); break;
			case 14: pc.m.video.text.cursor[any(3)] = (uint8_t) any(256); pc.m.video.text.place = any(80 * 25); break;
			default: pc.m.video.lines[1] = (uint8_t) any(16); break;
			}
		}
		pc98SaveState(&pc, state);
		pc98RunFrame(&pc);
		memcpy(picture, pc.picture, sizeof(picture));
		unsigned known = 0;
		for (unsigned y = 0; y < PC98_TALLEST; y++) {
			known += pc.drawn[y].known;
			pc.drawn[y].known = false;
		}
		still += known >= PC98_HEIGHT;
		pc98LoadState(&pc, state, pc98StateSize(&pc));
		pc98RunFrame(&pc);
		differ += memcmp(picture, pc.picture, sizeof(picture)) != 0;
		for (unsigned n = 0; n < PC98_WIDTH * PC98_HEIGHT; n++) {
			if (picture[n]) {
				lit++;
				break;
			}
		}
	}
	is("frames that weren't as if all of it were drawn", differ, 0);
	is("(and something was seen in most)", lit > 200 && still > 200, 1);
	free(state);
}

// The window on a character has both halves of a wide one, and one half of the special rows'
static void windowed(void) {
	begin();
	roms.font[0x1800 + ((0x10 - 1) * 96 + 0x21 - 32) * 32 + 3] = 0xa1;
	roms.font[0x1800 + ((0x10 - 1) * 96 + 0x21 - 32) * 32 + 16 + 3] = 0xa2;
	roms.font[0x1800 + ((0x0c - 1) * 96 + 0x21 - 32) * 32 + 3] = 0xb1;
	roms.font[0x1800 + ((0x0c - 1) * 96 + 0x21 - 32) * 32 + 16 + 3] = 0xb2;
	run(1);
	pc98VideoOut(&pc, 0xa3, 0x10); pc98VideoOut(&pc, 0xa1, 0x21); pc98VideoOut(&pc, 0xa5, 0);
	is("a wide character's left half", pc98VideoRead(&pc, 0xa4006), 0xa1);
	is("and its right one", pc98VideoRead(&pc, 0xa4007), 0xa2);
	pc98VideoOut(&pc, 0xa3, 0x0c);
	is("a special one's right half", pc98VideoRead(&pc, 0xa4007), 0xb2);
	pc98VideoOut(&pc, 0xa5, 0x20);
	is("and its left one, at the same place", pc98VideoRead(&pc, 0xa4007), 0xb1);
}

// 640 by 480 at 31.47 kHz: as many lines in the picture, and 59.94 of them a second
static void tall(void) {
	begin();
	bytes("baa809 b001 ee");         // mov dx, 9a8h; mov al, 1; out dx, al
	static uint8_t const sync[2][8] = { { 0x10, 0x4e, 0x4b, 0x0c, 0x03, 0x0b, 0xdb, 0x95 }, { 0x02, 0x26, 0x45, 0x04, 0x81, 0x06, 0xe0, 0x95 } };
	for (unsigned port = 0x60; port <= 0xa0; port += 0x40) {
		out(port + 2, 0x0e);
		for (unsigned n = 0; n < 8; n++) {
			out(port, sync[port == 0xa0][n]);
		}
	}
	out(0x62, 0x6f); out(0xa2, 0x6e); out(0x6a, 7); out(0x6a, 0x21); out(0x6a, 0x69); out(0x68, 0x0f);
	out(0xa8, 0x9c); out(0xaa, 0x12); out(0xac, 0x34); out(0xae, 0x56);
	out(0xa2, 0x47); out(0xa0, 40); out(0xa2, 0x70); out(0xa0, 0); out(0xa0, 0); out(0xa0, 0x00); out(0xa0, 0x1e); out(0xa2, 0x0d);
	run(2);
	uint8_t data = 0;
	pc98VideoIn(&pc, 0x9a8, &data);
	is("31.47 kHz", data & 1, 1);
	is("480 lines", pc.height, 480);
	pc.deep[640 * 479 + 639] = 0x9c;
	uint32_t const from = pc.m.video.frames;
	for (unsigned n = 0; n < 564; n++) {
		pc98RunFrame(&pc);
	}
	is("the last dot", pc.picture[640 * 479 + 639] & 0xffffff, 0x341256);
	unsigned const pictures = pc.m.video.frames - from;   // in 9.996 s
	is("the pictures in 10 seconds", pictures >= 598 && pictures <= 600, 1);
}

// The CD-ROM drive by its ports: a disc of a data track and a music track, made here
static uint64_t cdNow;
static unsigned cdPort(unsigned reg) { uint16_t data = 0; pc98IdeIn(&pc, (uint16_t) (0x640 + 2 * reg), reg ? 1 : 2, cdNow, &data); return data; }
static void cdTell(unsigned reg, unsigned data) { pc98IdeOut(&pc, (uint16_t) (0x640 + 2 * reg), cdNow, (uint16_t) data); }
static void cdWait(void) {
	while (cdPort(7) & 0x80 && pc98IdeNext(&pc) != UINT64_MAX) {
		cdNow = pc98IdeNext(&pc);
		pc98IdeRun(&pc, cdNow);
		if (pc98IdeInterrupt(&pc)) {
			break;
		}
	}
}
static uint8_t cdGot[65536];
static unsigned cdParts;
// How many bytes came of a packet, or the error's register with 10000h
static unsigned packet(const char* hex, unsigned limit) {
	uint8_t p[12] = { 0 };
	for (unsigned n = 0; hex[0] && n < 12; n++, hex += hex[2] ? 3 : 2) {
		p[n] = (uint8_t) strtoul(hex, NULL, 16);
	}
	cdTell(6, 0xe0); cdTell(4, limit & 255); cdTell(5, limit >> 8); cdTell(7, 0xa0);
	cdWait();
	if (pc98IdeInterrupt(&pc) || (cdPort(7) & 0x88) != 8 || cdPort(2) != 1) {
		return 0x20000;
	}
	for (unsigned n = 0; n < 12; n += 2) {
		cdTell(0, p[n] | p[n + 1] << 8);
	}
	unsigned got = 0;
	for (cdParts = 0;; cdParts++) {
		cdWait();
		if (!pc98IdeInterrupt(&pc)) {
			return 0x30000;
		}
		unsigned const status = cdPort(7);
		if (!(status & 8)) {
			return status & 1 ? 0x10000 | cdPort(1) : got;
		}
		unsigned const size = cdPort(4) | cdPort(5) << 8;
		for (unsigned n = 0; n < size; n += 2) {
			if (cdPort(2) & 2) {
				unsigned const data = cdPort(0);
				cdGot[(got + n) & 65535] = (uint8_t) data, cdGot[(got + n + 1) & 65535] = (uint8_t) (data >> 8);
			} else {
				cdTell(0, cdGot[n] | cdGot[n + 1] << 8);
			}
		}
		got += size;
	}
}
static void cdRom(void) {
	enum { DATA = 40, MUSIC = 150 };
	static char const sheet[] = "FILE \"pc98test.bin\" BINARY\n TRACK 01 MODE1/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 00:00:40\n";
	static uint8_t raw[2352];
	static struct AtapiDrive drive;
	FILE* file = fopen("pc98test.bin", "wb");
	for (unsigned s = 0; file && s < DATA + MUSIC; s++) {
		for (unsigned n = 0; n < sizeof(raw); n++) {
			raw[n] = (uint8_t) (s < DATA ? n * 5 + s * 3 : n & 1 ? (n & 2 ? 0x10 : 0x20) : 0);   // (2000h on the left, 1000h on the right)
		}
		if (s < DATA) {
			memset(raw, 255, 12), raw[0] = raw[11] = 0, raw[12] = 0, raw[13] = 2, raw[14] = (uint8_t) (s / 10 << 4 | s % 10), raw[15] = 1;
		}
		fwrite(raw, 1, sizeof(raw), file);
	}
	if (file) {
		fclose(file);
	}
	file = fopen("pc98test.cue", "w");
	if (file) {
		fputs(sheet, file);
		fclose(file);
	}
	struct Disc* const disc = discOpen("pc98test.cue");
	is("the test's own disc opens", disc != NULL, 1);
	if (!disc) {
		return;
	}
	begin();
	bytes("fa ba3c06 b001 ee b800da 8ec0 26c60600005a 26a00000 a2001a ebfe");   // the disk's ROM and memory in, and a byte into that and back
	pc.cd = &drive;
	run(3);
	is("the disk's program has its memory with only a CD-ROM drive", pc.ram[0x1a00], 0x5a);
	pc.cd = NULL;
	begin();
	bytes("fa ebfe");
	pc.cd = &drive;
	drive.disc = disc;
	pc98Power(&pc);
	pc98GiveCd(&pc, disc);
	cdNow = 0;
	is("nothing is on the first connector", cdPort(7), 0x7f);
	pc98IdeOut(&pc, 0x432, cdNow, 0x21);
	is("nor does the self-test's 21h choose the second", cdPort(7), 0x7f);
	pc98IdeOut(&pc, 0x432, cdNow, 1);
	is("a drive by packets is on the second", cdPort(4) | cdPort(5) << 8, 0xeb14);
	is("which a hard disk's program doesn't take for one", cdPort(7), 0);
	cdTell(7, 0xec);
	is("nor by asking it", cdPort(7) & 1, 1);
	cdTell(7, 8);
	cdWait();
	is("a reset makes it ready", cdPort(7), 0x50);
	cdTell(7, 0xa1);
	cdWait();
	is("it says that it is a CD-ROM drive", cdPort(0), 0x85c0);
	for (unsigned n = 1; n < 256; n++) {
		cdPort(0);
	}
	is("and that is all", cdPort(7), 0x50);
	is("it has a name", packet("12 00 00 00 24", 36), 36);
	is("which NEC's driver knows", memcmp(cdGot + 8, "NEC     CD-ROM DRIVE", 20), 0);
	is("it tells of the reset", packet("00", 0), 0x10060);
	is("why", packet("03 00 00 00 12", 18), 18);
	is("by its number", cdGot[2] << 8 | cdGot[12], 0x629);
	is("then of the disc", packet("00", 0), 0x10060);
	is("then nothing", packet("00", 0), 0);
	is("its table of contents", packet("43 02 00 00 00 00 00 01 00", 4096), 28);
	is("has two tracks", cdGot[0] << 24 | cdGot[1] << 16 | cdGot[2] << 8 | cdGot[3], 0x1a0102);
	is("the second is music", cdGot[13], 0x10);
	is("from 2 seconds and 40 on", cdGot[17] << 16 | cdGot[18] << 8 | cdGot[19], 0x000240);
	is("and the end comes after", (uint32_t) cdGot[22] << 24 | cdGot[25] << 16 | cdGot[26] << 8 | cdGot[27], 0xaa000440);
	drive.bcd = 0;
	is("which other makers' drives", packet("43 02 00 00 00 00 00 01 00", 4096), 28);
	is("tell in plain numbers", cdGot[17] << 16 | cdGot[18] << 8 | cdGot[19], 0x000228);
	drive.bcd = 1;
	is("how much it has", packet("25", 8), 8);
	is("to its last sector", cdGot[2] << 8 | cdGot[3], DATA + MUSIC - 1);
	is("three sectors", packet("28 00 00 00 00 05 00 00 03", 0x140), 3 * 2048);
	is("are three parts", cdParts, 3);
	unsigned wrong = 0;
	for (unsigned n = 0; n < 3 * 2048; n++) {
		wrong += cdGot[n] != (uint8_t) ((16 + (n & 2047)) * 5 + (5 + (n >> 11)) * 3);
	}
	is("with what is on the disc", wrong, 0);
	is("music isn't data", packet("28 00 00 00 00 28 00 00 01", 2048), 0x10050);
	is("which it says", packet("03 00 00 00 12", 18), 18);
	is("by a number too", cdGot[2] << 8 | cdGot[12], 0x564);
	is("after the end there is nothing", packet("28 00 00 00 01 00 00 00 01", 2048), 0x10050);
	is("a sector with its header, as NEC asks", packet("d4 00 00 00 00 07 00 00 01", 2048), 2340);
	is("in one part", cdParts << 8 | cdGot[2], 1 << 8 | 7);
	is("music as data", packet("be 04 00 00 00 28 00 00 02 10", 2352), 2 * 2352);
	is("is what it is", cdGot[1] << 8 | cdGot[3], 0x2010);
	is("a command that there isn't", packet("ff", 0), 0x10054);
	is("what it can do, as NEC's driver asks", packet("5a 00 0f 00 00 00 00 00 18", 24), 24);
	is("isn't locked in", cdGot[8] << 16 | cdGot[9] << 8 | (cdGot[14] & 2), 0x0f0e00);
	is("it is locked", packet("1e 00 00 00 01", 0), 0);
	is("which it can say", packet("5a 00 0f 00 00 00 00 00 18", 24), 24);
	is("in the same place", cdGot[14] & 2, 2);
	is("and isn't again", packet("1e 00 00 00 00", 0), 0);
	drive.bcd = 0;
	is("other makers' drives have no such page", packet("5a 00 0f 00 00 00 00 00 18", 24), 0x10050);
	drive.bcd = 1;
	// The music: 100 sectors from the second track on, with the right side's volume at the half
	is("the volumes are asked for", packet("5a 00 0e 00 00 00 00 00 18", 24), 24);
	memset(cdGot, 0, 8);
	cdGot[17] = 255, cdGot[19] = 128;
	is("and set", packet("55 10 0e 00 00 00 00 00 18", 24), 24);
	is("it plays", packet("47 00 00 00 02 40 00 03 65", 0), 0);
	pc.m.clock = pc.m.clock > cdNow ? pc.m.clock : cdNow;
	is("and says so", packet("42 02 40 01 00 00 00 00 10", 16), 16);
	is("where it is", cdGot[1] << 24 | cdGot[5] << 16 | cdGot[6] << 8 | cdGot[7], 0x11100201);
	int most[2] = { 0 };
	static uint8_t state[8 << 20];
	uint32_t sum = 0;
	int32_t from = 0;
	for (unsigned again = 0; again < 2; again++) {
		for (unsigned f = 0; f < 40; f++) {
			pc98RunFrame(&pc);
			for (unsigned n = 0; n < pc.heard.count; n++) {
				for (unsigned side = 0; side < 2; side++) {
					most[side] = pc.heard.samples[2 * n + side] > most[side] ? pc.heard.samples[2 * n + side] : most[side];
				}
			}
			if (!again && f == 20) {
				pc98SaveState(&pc, state);
				from = pc.m.cd.play;
			}
		}
		if (!again) {
			sum = (uint32_t) pc.m.cd.play << 16 | pc.m.cd.sample;
			is("a state is taken back with it", pc98LoadState(&pc, state, pc98StateSize(&pc)), 1);
			for (unsigned f = 21; f < 40; f++) {
				pc98RunFrame(&pc);
			}
			is("and it plays on from there", (uint32_t) pc.m.cd.play << 16 | pc.m.cd.sample, sum);
			is("a second has 75 sectors", pc.m.cd.play - from >= 24 && pc.m.cd.play - from <= 27, 1);
		}
	}
	is("it is heard on the left", most[0] > 2900 && most[0] < 4720, 1);
	is("and half as loud on the right", most[1] > most[0] / 5 && most[1] < most[0] / 3, 1);
	for (unsigned f = 0; f < 40; f++) {
		pc98RunFrame(&pc);
	}
	cdNow = pc.m.clock;
	is("it ends by itself", packet("42 02 40 01 00 00 00 00 10", 16), 16);
	is("which it says once", cdGot[1], 0x13);
	pc98GiveCd(&pc, NULL);
	is("the disc is out", packet("00", 0), 0x10060);
	is("and there's none", packet("00", 0), 0x10020);
	pc.cd = NULL;
	discClose(disc);
	remove("pc98test.bin");
	remove("pc98test.cue");
}

// The EGC moves dots of all four planes from any place to any other, and fills with a colour: against the same done dot by dot
static unsigned dot(unsigned plane, unsigned x) { return pc.planes[0][plane][x >> 3] >> (7 - (x & 7)) & 1; }
static void moved(void) {
	for (unsigned test = 0; test < 40; test++) {
		unsigned const fill = test >= 32, from = fill ? 0 : test * 7 & 15, to = test * 5 & 15, length = 17 + test * 13 % 200, down = test & 1;
		begin();
		bytes("b800a8 8ec0 8ed8");
		// A picture in each plane's first 64 bytes, from the self-test's own ROM
		out(0x6a, 1); out(0x6a, 7); out(0x6a, 5);
		for (unsigned plane = 0; plane < 4; plane++) {
			static uint8_t const where[4] = { 0xa8, 0xb0, 0xb8, 0xe0 };
			bytes("b8"); *at++ = 0; *at++ = where[plane];
			bytes("8ec0 b800f8 8ed8 31ff b92000 fc be"); *at++ = (uint8_t) (plane * 16); *at++ = 0x60;
			bytes("f3a5");
		}
		for (unsigned n = 0; n < 128; n++) {
			roms.itf[0x6000 + n] = (uint8_t) (n * 73 ^ n * n >> 3);
		}
		bytes("b800a8 8ec0 8ed8");
		out(0x7c, 0x80);
		out16(0x4a0, 0xfff0); out16(0x4a2, fill ? 0x40ff : 0x00ff); out16(0x4a4, fill ? 0x2caa : 0x28f0); out16(0x4a6, fill ? 0x000a : 0);
		out16(0x4a8, fill ? 0 : 0xffff); out16(0x4ac, down << 12 | to << 4 | from); out16(0x4ae, length - 1);
		unsigned const words = (to + length + 15) / 16;
		bytes(down ? "fd" : "fc");
		bytes("be"); *at++ = down ? 60 : 0; *at++ = 0;
		bytes("bf"); *at++ = down ? 0xfe : 0x80; *at++ = 0;
		if (from > to) {
			bytes("ad");             // (the first word has too few dots)
		}
		bytes("b9"); *at++ = (uint8_t) words; *at++ = 0;
		bytes("f3a5");
		out(0x7c, 0);
		run(2);
		unsigned wrong = 0;
		for (unsigned plane = 0; plane < 4; plane++) {
			for (unsigned n = 0; n < 384; n++) {
				unsigned const place = down ? 128 * 8 - 1 + 128 * 8 - n : 128 * 8 + n, in = n - to;
				if (place >= 2048) {
					continue;
				}
				unsigned const source = down ? 62 * 8 - 1 - from - in : from + in;
				unsigned const wanted = n < to || in >= length ? 0 : fill ? 10u >> plane & 1 : dot(plane, source);
				wrong += dot(plane, place) != wanted;
			}
		}
		is("dots the EGC moved wrong", wrong, 0);
	}
}

// Port 43Dh written as it was read: the self-test's ROM stays
static void same(void) {
	begin();
	bytes("ba3d04 ec 24ef ee c606001977");
	run(1);
	is("the ROM after its port is written back", pc.ram[0x1900], 0x77);
	is("is the self-test's", pc.m.itf, pc.m.processor >= PC98_80486);
}

// Without a hard disk nothing is busy, and the port that says which one is as it was set
static void diskless(void) {
	begin();
	bytes("ba3204 b001 ee b080 ee ec a20019 ba4e06 ec a20119");
	run(1);
	is("which hard disk", pc.ram[0x1900], 1);
	is("and it isn't busy", pc.ram[0x1901] & 0x80, 0);
}

// The cache as port 43Dh tells of it: emptied, the first word of each line isn't there and the others are, and again they all are
static void cached(void) {
	begin();
	bytes("0f20c0 6625ffffff9f 0f22c0");   // (its two bits in the control register off)
	bytes("ba3f04 b0a0 ee ba3d04 ec");
	bytes("be0080 bf0010 b90800");   // eight words from 8000h, what the port says of each to 1000h
	bytes("66ad ec aa e2fa");
	bytes("be0080 66ad ec a20810");
	run(1);
	uint8_t const* const p = pc.ram + 0x1000;
	unsigned missed = 0;
	for (unsigned n = 0; n < 9; n++) {
		missed |= (unsigned) (p[n] >> 2 & 1) << n;
	}
	is("the words that weren't in the cache", missed, 0x11);
}

// A write to the port that waits takes 0.6 us or more with every processor, and longer than one to a port that isn't there, by the counter
static void waiting(void) {
	begin();
	bytes("e55c a30015 b9e803 e65f e2fc e55c a30215");
	bytes("b9e803 e65d e2fc e55c a30415");
	run(1);
	unsigned read[3];
	for (unsigned n = 0; n < 3; n++) {
		read[n] = pc.ram[0x1500 + 2 * n] | pc.ram[0x1501 + 2 * n] << 8;
	}
	unsigned const waited = (uint16_t) (read[1] - read[0]), plain = (uint16_t) (read[2] - read[1]);
	is("a thousand waits of 0.6 us", waited >= 184 && waited >= plain + 120, 1);
	if (waited < 184 || waited < plain + 120) {
		printf("(%u and %u of the counter's)\n", waited, plain);
	}
}

// The switches of both kinds are kept, and the memory's are locked
static void kept(void) {
	begin();
	bytes("ba1e84 b05a ee");         // out 841Eh, 5ah
	bytes("b800a0 8ec0 26c606e23f77");   // locked
	out(0x68, 0x0d);
	bytes("26c606e63f66");
	run(1);
	is("the setup's switches", pc.switches[0][0], 0x5a);
	is("a memory switch, locked", pc.text[0x3fe2], 0);
	is("and unlocked", pc.text[0x3fe6], 0x66);
	pc98Power(&pc);
	is("after a restart", pc.switches[0][0] << 8 | pc.text[0x3fe6], 0x5a66);
}

// Port 43Dh says which ROM is there, whatever the processor is: a self-test changes another bit of it and goes on in its own ROM
static void told(void) {
	begin();
	bytes("ba3d04 ec 24ef ee a20010 b0a5 a20110");
	run(2);
	is("the self-test's ROM is there", pc.ram[0x1000] & 2, 0);
	is("and still is", pc.ram[0x1001], 0xa5);
}

// The mouse: read as its driver does, and its interrupt counted at 0:1A00h
static void pointed(void) {
	begin();
	bytes("c70654000005 c706560000f8");
	out(0x00, 0x11); out(0x02, 0x08); out(0x02, 0x80); out(0x02, 0x1d); out(0x02, 0x7f);
	out(0x08, 0x11); out(0x0a, 0x10); out(0x0a, 0x07); out(0x0a, 0x09); out(0x0a, 0xdf);
	bytes("badf7f b093 ee badbbf b001 ee");          // the 8255's ways, and 60 a second
	bytes("fb");
	uint8_t* const main = at;
	at = roms.itf + 0x500;
	bytes("50 fe06001a b020 e608 e600 58 cf");
	at = main;
	run(57);
	is("about 60 interrupts in 57 frames", pc.ram[0x1a00] >= 58 && pc.ram[0x1a00] <= 61, 1);
	uint8_t const before = pc.ram[0x1a00];
	pc98MouseOut(&pc, 0x7fdd, 0x10);
	pc98RunFrame(&pc); pc98RunFrame(&pc);
	is("none when silent", pc.ram[0x1a00], before);
	pc98Mouse(&pc, 0x25, -3, 1);
	uint8_t data;
	pc98MouseOut(&pc, 0x7fdd, 0x90);
	pc98Mouse(&pc, 5, 0, 1);                         // (counts on for the next time)
	pc98MouseIn(&pc, 0x7fd9, &data); is("across, and the left button", data, 0x75);
	pc98MouseOut(&pc, 0x7fdd, 0xb0); pc98MouseIn(&pc, 0x7fd9, &data); is("its upper half", data, 0x72);
	pc98MouseOut(&pc, 0x7fdd, 0xd0); pc98MouseIn(&pc, 0x7fd9, &data); is("up", data, 0x7d);
	pc98MouseOut(&pc, 0x7fdd, 0xf0); pc98MouseIn(&pc, 0x7fd9, &data); is("its upper half", data, 0x7f);
	pc98MouseOut(&pc, 0x7fdd, 0x10); pc98MouseIn(&pc, 0x7fd9, &data); is("since then", data, 0x75);
	pc98Mouse(&pc, 100, 0, 1); pc98Mouse(&pc, 100, 0, 1);
	pc98MouseIn(&pc, 0x7fd9, &data); is("and round, when nobody clears it", data, 0x7d);
}

// Which processor to test, by its number, or all of them
int main(int argc, char** argv) {
	unsigned const only = argc > 1 ? (unsigned) atoi(argv[1]) : PC98_PROCESSORS;
	if (!pc98Create(&pc, 4 << 20, &roms)) {
		return 1;
	}
	for (pc.processor = 0; pc.processor < PC98_PROCESSORS; pc.processor++) {
		if (only < PC98_PROCESSORS && pc.processor != only) {
			continue;
		}
		memory();
		interrupts();
		keyboard();
		planes();
		expanded();
		if (pc.processor == PC98_80486DX2) {
			latched();
			moving();
			cached();
		}
		handed();
		restarted();
		banked();
		diskless();
		clocked();
		moved();
		heard();
		balance();
		asked();
		pointed();
		told();
		compiled();
		hardDisk();
		cdRom();
		boxed();
		deep();
		scattering();
		windowed();
		redrawn();
		tall();
		emptyDrive();
		speed();
			stated();
			sparse();
		apart();
		written();
		if (pc.processor >= PC98_80486) {
			same();
		}
		floppy();
		dense();
		waiting();
		kept();
		memset(pc.text, 0, sizeof(pc.text));
	}
	pc98Destroy(&pc);
	printf("%u checks, %u wrong\n", checks, bad);
	return bad != 0;
}
