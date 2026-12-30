/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The machine without a frontend: its memory, its clock and its save states, the quick ones for running ahead
// against whole ones after random writes, and a program of its own on the board's chips. Needs no files.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #what); failures++; } } while (0)

static uint32_t seed = 1;
static uint32_t rnd(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static struct Pc pc;

static void scribble(void) {
	for (unsigned n = rnd() % 200; n; n--) {
		pcWrite8(&pc, rnd() % (pc.ramSize + 0x1000), (uint8_t) rnd());
	}
	pcRunFrame(&pc);
}

// Sets up the chips, then counts in [700h]; the timer's interrupts in [702h], the keyboard's in [706h] with the code in [704h]
static uint8_t const program[] = {
	0xfa, 0x31, 0xc0, 0x8e, 0xd8, 0x8e, 0xd0, 0xbc, 0x00, 0x06,         // cli; xor ax,ax; mov ds,ax; mov ss,ax; mov sp,600h
	0xc7, 0x06, 0x20, 0x00, 0x00, 0x01, 0xc7, 0x06, 0x22, 0x00, 0x00, 0xf0,   // mov word [20h],100h; mov word [22h],f000h
	0xc7, 0x06, 0x24, 0x00, 0x20, 0x01, 0xc7, 0x06, 0x26, 0x00, 0x00, 0xf0,   // mov word [24h],120h; mov word [26h],f000h
	0xb0, 0x99, 0xe6, 0x63, 0xb0, 0xc8, 0xe6, 0x61, 0xb0, 0x48, 0xe6, 0x61,   // the 8255, and the keyboard's latch cleared
	0xb0, 0x13, 0xe6, 0x20, 0xb0, 0x08, 0xe6, 0x21, 0xb0, 0x01, 0xe6, 0x21, 0xb0, 0xfc, 0xe6, 0x21,   // the 8259
	0xb0, 0x36, 0xe6, 0x43, 0xb0, 0x00, 0xe6, 0x40, 0xb0, 0x10, 0xe6, 0x40,   // counter 0: mode 3, 1000h
	0xb0, 0xff, 0xe6, 0x01, 0xe6, 0x01, 0xb0, 0x58, 0xe6, 0x0b, 0xb0, 0x00, 0xe6, 0x0a,   // DMA channel 0
	0xb0, 0x54, 0xe6, 0x43, 0xb0, 0x12, 0xe6, 0x41,                     // counter 1: mode 2, 18
	0xfb, 0xff, 0x06, 0x00, 0x07, 0xa1, 0x00, 0x05, 0xa1, 0x00, 0x05, 0xa1, 0x00, 0x05, 0xeb, 0xf1,   // sti; again: inc word [700h]; mov ax,[500h] 3 times; jmp again
};
static uint8_t const onTick[] = { 0x50, 0xff, 0x06, 0x02, 0x07, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf };
static uint8_t const onKey[] = {
	0x50, 0xe4, 0x60, 0xa2, 0x04, 0x07, 0xe4, 0x61, 0x0c, 0x80, 0xe6, 0x61, 0x24, 0x7f, 0xe6, 0x61,
	0xff, 0x06, 0x06, 0x07, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf,
};
static unsigned word(uint32_t at) { return pcRead8(&pc, at) | (unsigned) pcRead8(&pc, at + 1) << 8; }
static void frames(unsigned count) {
	while (count--) {
		pcRunFrame(&pc);
	}
}

static void board(void) {
	static uint8_t const start[] = { 0xea, 0x00, 0x00, 0x00, 0xf0 };
	uint8_t kept[sizeof(start)];
	memcpy(kept, pc.rom + 0xfff0, sizeof(kept));
	memcpy(pc.rom + 0xfff0, start, sizeof(start));
	memcpy(pc.rom, program, sizeof(program));
	memcpy(pc.rom + 0x100, onTick, sizeof(onTick));
	memcpy(pc.rom + 0x120, onKey, sizeof(onKey));
	pcPower(&pc);
	frames(60);
	unsigned const expected = (unsigned) (pc.m.frameEnd / 12 / 0x1000), ticks = word(0x702);
	CHECK(ticks == expected || ticks == expected + 1);   // (one more: setting mode 3 raises the output)
	CHECK(!word(0x706));

	// How often it goes round, with the memory refreshed and without
	unsigned const from = word(0x700);
	frames(6);
	unsigned const with = (word(0x700) - from) & 0xffff;
	pc.m.dma.mask |= 1;
	unsigned const again = word(0x700);
	frames(6);
	unsigned const without = (word(0x700) - again) & 0xffff;
	printf("the loop's rounds in 6 frames: %u, %u without refresh\n", with, without);
	CHECK(with < without && with > without - without * 7 / 100 && with < without - without * 3 / 100);
	pc.m.dma.mask &= 0xfe;

	// A key goes down, up, and is held
	pcKey(&pc, 0x1e, true);
	frames(1);
	CHECK(word(0x706) == 1 && pcRead8(&pc, 0x704) == 0x1e);
	pcKey(&pc, 0x1e, false);
	frames(1);
	CHECK(word(0x706) == 2 && pcRead8(&pc, 0x704) == 0x9e);
	pcKey(&pc, 0x1c, true);
	frames(29);
	CHECK(word(0x706) == 3);
	frames(60);
	CHECK(word(0x706) == 3 + 11);
	pcKey(&pc, 0x1c, false);
	frames(1);
	CHECK(pcRead8(&pc, 0x704) == 0x9c);

	// A state in the middle of all this goes on the same way
	size_t const size = pcStateSize(&pc);
	uint8_t* const a = malloc(size);
	uint8_t* const b = malloc(size);
	uint8_t* const c = malloc(size);
	for (int i = 0; i < 20; i++) {
		pcKey(&pc, (uint8_t) (0x10 + i), i & 1);
		// (The chip leaves a sync's count at 16 once it's over, a state has it as 0, and the next one starts it at that)
		pc.m.cga.crtc.vsyncCount &= 15;
		pcSaveState(&pc, a);
		frames(3);
		pcSaveState(&pc, b);
		CHECK(pcLoadState(&pc, a, size));
		pcSaveState(&pc, c);
		CHECK(!memcmp(a, c, size));
		frames(3);
		pcSaveState(&pc, c);
		CHECK(!memcmp(b, c, size));
	}
	free(a);
	free(b);
	free(c);
	memcpy(pc.rom + 0xfff0, kept, sizeof(kept));
	pcPower(&pc);
}

// The card's modes as IBM's table sets them: a program writes them to the ports, the memory is filled from here, and the picture
// must have every dot where the memory says
static uint8_t const modes[4][18] = {
	{ 0x38, 0x28, 0x2d, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7, 0, 0, 0, 0x29, 0x08, 0x00 },     // 40 by 25; the cursor on the second row
	{ 0x71, 0x50, 0x5a, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7, 0, 0, 0, 0x51, 0x29, 0x00 },     // 80 by 25, blinking
	{ 0x38, 0x28, 0x2d, 0x0a, 0x7f, 6, 0x64, 0x70, 2, 1, 6, 7, 0, 0, 0, 0, 0x0a, 0x31 },        // 320 by 200, bright cyan, magenta, white on blue
	{ 0x38, 0x28, 0x2d, 0x0a, 0x7f, 6, 0x64, 0x70, 2, 1, 6, 7, 0, 0, 0, 0, 0x1e, 0x0e },        // 640 by 200, yellow
};
static uint32_t const rgb[16] = {
	0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
	0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
};

static uint32_t expected(unsigned mode, unsigned x, unsigned y, bool blink, bool cursor) {
	if (mode < 2) {
		unsigned const wide = mode ? 8 : 16, columns = mode ? 80 : 40, cell = y / 8 * columns + x / wide;
		uint8_t const attribute = pcRead8(&pc, 0xb8001 + cell * 2);
		bool set = pcFont[pcRead8(&pc, 0xb8000 + cell * 2)][y % 8] >> (7 - x % wide * 8 / wide) & 1;
		set = set && !(mode && attribute & 0x80 && blink);
		set = set || (cursor && cell == columns + 1 && y % 8 >= 6);
		return rgb[set ? attribute & 15 : attribute >> 4 & (mode ? 7 : 15)];
	}
	uint8_t const byte = pcRead8(&pc, 0xb8000 + y % 2 * 0x2000 + y / 2 * 80 + x / 8);
	static uint8_t const four[4] = { 1, 11, 13, 15 };
	return mode == 2 ? rgb[four[byte >> (6 - x / 2 % 4 * 2) & 3]] : rgb[byte >> (7 - x % 8) & 1 ? 14 : 0];
}

// Four dots of the composite output are one wave of the carrier, so a repeated pattern of them is one colour: the known ones
static void composite(void) {
	pc.composite = true;
	for (unsigned gray = 0; gray < 2; gray++) {
		for (unsigned pattern = 0; pattern < 16; pattern++) {
			pcPower(&pc);
			pcRunFrame(&pc);
			pcRunFrame(&pc);
			static uint8_t const regs[16] = { 56, 40, 45, 10, 127, 6, 100, 112, 2, 1, 6, 7, 0, 0, 0, 0 };
			memcpy(pc.m.cga.crtc.regs, regs, 16);
			pc.m.cga.mode = gray ? 0x1e : 0x1a;
			pc.m.cga.color = 15;
			memset(pc.ram + PC_CGA, (int) (pattern * 0x11), PC_CGA_SIZE);
			for (unsigned n = 0; n < 5; n++) {
				pcRunFrame(&pc);
			}
			uint32_t const* const line = pc.picture + 100 * PC_WIDTH;
			int const red = line[320] >> 16 & 255, green = line[320] >> 8 & 255, blue = line[320] & 255;
			unsigned uneven = 0;
			for (unsigned x = 8; x < PC_WIDTH - 8; x++) {
				uneven += line[x] != line[320];
			}
			bool ok;
			if (gray) {
				ok = !(pattern % 15) == !uneven && red == green && green == blue;
			} else {
				ok = !uneven;
				switch (pattern) {
				case 0: ok = ok && !red && !green && !blue; break;
				case 15: ok = ok && red > 250 && green > 250 && blue > 250; break;
				case 5: case 10: ok = ok && red == green && green == blue && red > 110 && red < 140; break;
				case 1: ok = ok && green > red + 60 && green > blue + 20; break;
				case 2: ok = ok && blue > green + 60 && blue > red + 60; break;
				case 4: ok = ok && red > green + 60 && blue > green + 60; break;     // (purple: between red and blue)
				case 12: ok = ok && red > green + 100 && red > blue + 60; break;
				case 8: ok = ok && red > blue + 60 && green > blue + 40; break;
				case 13: ok = ok && red > blue + 50 && green > blue + 50; break;   // yellow, without the blue dot
				default: break;
				}
			}
			if (!ok) {
				printf("composite %u gray %u: %d %d %d, %u uneven\n", pattern, gray, red, green, blue, uneven);
				failures++;
			}
		}
	}
	pc.composite = false;
}

// The joystick's times as a program sees them, by the timer: out 201h, then in until its bit falls
static void joystick(void) {
	static uint8_t const code[] = {
		0xfa, 0xba, 0x01, 0x02,                                      // cli; mov dx,201h
		0x31, 0xc9, 0xee,                                            // again: xor cx,cx; out dx,al
		0x41, 0xec, 0x84, 0xc4, 0x75, 0xfa,                          // wait: inc cx; in al,dx; test ah,al; jnz wait
		0x2e, 0x89, 0x0e, 0x40, 0x00, 0xeb, 0xef,                    // mov cs:[40h],cx; jmp again
	};
	unsigned counts[3][2];
	for (unsigned n = 0; n < 6; n++) {
		static uint8_t const at[3] = { 0, 128, 255 };
		pcPower(&pc);
		for (unsigned b = 0; b < sizeof(code); b++) {
			pcWrite8(&pc, 0x20000 + b, code[b]);
		}
		pc.m.cpu.s[X86_CS] = 0x2000;
		pc.m.cpu.base[X86_CS] = 0x20000;
		pc.m.cpu.ip = 0;
		pc.m.cpu.r[X86_AX] = (n & 1 ? 2 : 1) << 8;
		pcJoystick(&pc, true, n & 1 ? 7 : at[n >> 1], n & 1 ? at[n >> 1] : 7, 0);
		pcRunFrame(&pc);
		pcRunFrame(&pc);
		counts[n >> 1][n & 1] = pcRead8(&pc, 0x20040) | (unsigned) pcRead8(&pc, 0x20041) << 8;
	}
	printf("the joystick's counts: %u, %u, %u\n", counts[0][0], counts[1][0], counts[2][0]);
	for (unsigned n = 0; n < 3; n++) {
		CHECK(counts[n][0] >= 1 && counts[n][0] - counts[n][1] + 1 < 3);
	}
	// 24.2 us, 576 and 1124 are as 1 to 24 to 46, with a loop of about 10 us
	CHECK(counts[1][0] > 45 && counts[1][0] < 75 && counts[2][0] > 2 * counts[1][0] - 8 && counts[2][0] < 2 * counts[1][0] + 4);
	pcJoystick(&pc, false, 0, 0, 0);
}

static void pictures(void) {
	static uint8_t const start[] = { 0xea, 0x00, 0x00, 0x00, 0xf0 };
	// cli; mov si,300h; mov cx,38; next: cs lodsw; mov dx,ax; cs lodsb; out dx,al; loop next; again: hlt; jmp again
	static uint8_t const sets[] = {
		0xfa, 0xbe, 0x00, 0x03, 0xb9, 38, 0, 0x2e, 0xad, 0x89, 0xc2, 0x2e, 0xac, 0xee, 0xe2, 0xf7, 0xf4, 0xeb, 0xfd,
	};
	memcpy(pc.rom + 0xfff0, start, sizeof(start));
	memcpy(pc.rom, sets, sizeof(sets));
	for (unsigned mode = 0; mode < 4; mode++) {
		uint8_t* at = pc.rom + 0x300;
#define OUT(port, data) (*at++ = (uint8_t) (port), *at++ = (uint8_t) ((port) >> 8), *at++ = (uint8_t) (data))
		OUT(0x3d8, 0);
		for (unsigned n = 0; n < 16; n++) {
			OUT(0x3d4, n);
			OUT(0x3d5, modes[mode][n]);
		}
		OUT(0x3d9, modes[mode][17]);
		for (int n = 0; n < 4; n++) {
			OUT(0x3d8, modes[mode][16]);
		}
		pcPower(&pc);
		for (unsigned n = 0; n < 0x4000; n++) {
			// (Half through the card's second place)
			pcWrite8(&pc, (n & 1 ? 0xbc000 : 0xb8000) + n, (uint8_t) (mode == 1 && n < 512 ? (n & 1 ? 0x1e : n >> 1) : rnd()));
		}
		frames(8);                            // (from its power-on the chip goes through all 128 rows once before it is where it should be)
		uint64_t const synced = pc.m.cga.synced;
		unsigned seen = 0;
		for (unsigned f = 0; f < 40; f++) {
			frames(1);
			CHECK(pc.m.cga.synced == synced + (f + 1) * (uint64_t) PC_FRAME_CLOCKS);
			CHECK(pc.m.frameEnd == pc.m.cga.synced + 912);
			// (The picture just finished was drawn with the count before)
			unsigned const count = (pc.m.cga.frames - 1u) & 0xff;
			bool const blink = count & 16, cursor = !(count & 8);
			seen |= 1u << (blink * 2 + cursor);
			unsigned wrong = 0;
			for (unsigned n = 0; n < PC_WIDTH * PC_HEIGHT; n++) {
				wrong += pc.picture[n] != expected(mode, n % PC_WIDTH, n / PC_WIDTH, blink, cursor);
			}
			CHECK(!wrong);
			if (wrong) {
				printf("mode %u, frame %u: %u dots wrong\n", mode, f, wrong);
				break;
			}
		}
		CHECK(seen == 15);
		// PCTEST_PPM=<name>: the pictures, as <name><mode>.ppm
		if (getenv("PCTEST_PPM")) {
			char name[512];
			snprintf(name, sizeof(name), "%s%u.ppm", getenv("PCTEST_PPM"), mode);
			FILE* const file = fopen(name, "wb");
			if (file) {
				fprintf(file, "P6 %d %d 255\n", PC_WIDTH, PC_HEIGHT);
				for (unsigned n = 0; n < PC_WIDTH * PC_HEIGHT; n++) {
					fputc(pc.picture[n] >> 16 & 255, file);
					fputc(pc.picture[n] >> 8 & 255, file);
					fputc(pc.picture[n] & 255, file);
				}
				fclose(file);
			}
		}
	}
	memset(pc.rom, 0xff, 0x400);
	pc.rom[0xfff0] = 0xfa;
	pc.rom[0xfff1] = 0xf4;
	pcPower(&pc);
}

static uint64_t samplesBy(uint64_t clock) { return clock / 13125 * 44 + clock % 13125 * 44 / 13125; }

// The speaker fed by hand: square waves come out at their pitch, one above hearing is silent, and narrow pulses are as loud as they are wide
static void speaker(void) {
	static struct { unsigned half, high; int least, most; } const waves[] = {
		{ 7159, 7159, 5600, 6100 },                                          // 1000 Hz
		{ 239, 239, 0, 120 },                                                // 30 kHz
		{ 200, 50, -1, -1 },                                                 // pulses of an eighth, then of three
	};
	for (unsigned n = 0; n < 3; n++) {
		pcPower(&pc);
		struct PcSpeaker* const s = &pc.m.speaker;
		uint64_t at = 0;
		int64_t sum = 0;
		unsigned crossings = 0;
		int was = 0, before = 0;
		for (unsigned part = 0; part < 2; part++) {
			pc.soundCount = 0;
			for (uint64_t const end = at + 7159090; at < end; ) {
				unsigned const high = waves[n].high * (n == 2 && part ? 3 : 1);
				s->high = 1;
				pcSpeakerRun(&pc, at += high);
				s->high = 0;
				pcSpeakerRun(&pc, at += waves[n].half * 2 - high);
			}
			CHECK(pc.soundCount >= 23995 && pc.soundCount <= 24050);
			if (n == 2) {
				int mean = 0;
				for (unsigned i = 0; i < 64; i++) {
					mean += pc.sound[(part ? 68 + i : pc.soundCount - 1 - i) * 2];
				}
				CHECK(!part || (mean / 64 - before > 2600 && mean / 64 - before < 2800));   // 3000, less what has settled by then
				before = mean / 64;
				continue;
			}
			for (unsigned i = 12000; i < pc.soundCount; i++) {
				int const v = pc.sound[i * 2];
				sum += v < 0 ? -v : v;
				crossings += part && v >= 0 && was < 0;
				was = v;
			}
		}
		if (n < 2) {
			CHECK(sum / 24000 >= waves[n].least && sum / 24000 <= waves[n].most);
			CHECK(n || (crossings >= 249 && crossings <= 251));
		}
	}
	pcPower(&pc);
}

int main(int argc, char** argv) {
	setvbuf(stdout, NULL, _IOLBF, 0);
	CHECK(!pcCreate(&pc, 0));
	CHECK(!pcCreate(&pc, PC_RAM_LEAST + 1));
	if (!pcCreate(&pc, 1 << 20)) {
		printf("no memory\n");
		return 1;
	}
	board();
	pictures();
	composite();
	joystick();
	speaker();
	// pctest <frames>: only so many frames of that program with 80 columns shown, to time
	if (argc > 1) {
		memcpy(pc.rom, program, sizeof(program));
		static uint8_t const start[] = { 0xea, 0x00, 0x00, 0x00, 0xf0 };
		memcpy(pc.rom + 0xfff0, start, sizeof(start));
		pcPower(&pc);
		memcpy(pc.m.cga.crtc.regs, modes[1], 16);
		pc.m.cga.mode = modes[1][16];
		for (unsigned n = 0; n < 0x4000; n++) {
			pcWrite8(&pc, 0xb8000 + n, (uint8_t) rnd());
		}
		frames((unsigned) atoi(argv[1]));
		return failures != 0;
	}
	// The memory, and the empty bus past it
	pcWrite8(&pc, 0x12345, 0x5a);
	pcWrite8(&pc, pc.ramSize, 0x5a);
	CHECK(pcRead8(&pc, 0x12345) == 0x5a);
	CHECK(pcRead8(&pc, pc.ramSize) == 0xff);

	// The sound comes to its clock's worth, from power-on, an hour in and a thousand hours in, and no frame has more than there's
	// room for
	size_t const size = pcStateSize(&pc);
	uint8_t* const now = malloc(size);
	static uint64_t const hours[3] = { 0, 1, 1000 };
	for (int h = 0; h < 3; h++) {
		uint64_t const on = hours[h] * 215723 * PC_FRAME_CLOCKS;
		pcPower(&pc);
		pc.m.clock += on;
		pc.m.frameEnd += on;
		pc.m.cga.run += on;
		pc.m.cga.synced += on;
		pc.m.speaker.run += on;
		pcSaveState(&pc, now);
		CHECK(pcLoadState(&pc, now, size));
		uint64_t samples = samplesBy(pc.m.clock);
		unsigned most = 0;
		for (int i = 0; i < 1500; i++) {
			pcRunFrame(&pc);
			samples += pc.soundCount;
			most = pc.soundCount > most ? pc.soundCount : most;
		}
		CHECK(samples == samplesBy(pc.m.clock));
		CHECK(most <= 803);
	}

	// Quick states in more places than are kept track of, saved and loaded in any order: each gives back what a whole
	// state made at the same time has
	enum { PLACES = PC_PLACES + 3 };
	uint8_t* quick[PLACES];
	uint8_t* whole[PLACES];
	bool made[PLACES] = { false };
	for (int i = 0; i < PLACES; i++) {
		quick[i] = calloc(1, size);
		whole[i] = malloc(size);
	}
	for (int i = 0; i < 3000 && !failures; i++) {
		int const p = (int) (rnd() % PLACES);
		scribble();
		pc.m.cga.crtc.vsyncCount &= 15;       // (as above)
		if (rnd() & 1) {
			pcSaveState(&pc, whole[p]);
			pcSaveQuick(&pc, quick[p]);
			made[p] = true;
		} else if (made[p]) {
			CHECK(pcLoadState(&pc, quick[p], size));
			pcSaveState(&pc, now);
			CHECK(!memcmp(now, whole[p], size));
		}
	}

	// Another machine's state is refused, and a made-up one is brought into range
	CHECK(!pcLoadState(&pc, now, size - 1));
	pcSaveState(&pc, now);
	now[8] ^= 1;
	CHECK(!pcLoadState(&pc, now, size));
	now[8] ^= 1;
	memset(now + 16, 0xff, sizeof(struct PcState));
	CHECK(pcLoadState(&pc, now, size));
	pcRunFrame(&pc);
	CHECK(pc.soundCount <= PC_SAMPLES_MOST);

	for (int i = 0; i < PLACES; i++) {
		free(quick[i]);
		free(whole[i]);
	}
	free(now);
	pcDestroy(&pc);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
