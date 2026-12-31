/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Lines of the VGA's or the EGA's picture that stay aren't made again: it is as one made whole every time, whatever is changed.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// mov ax, 13h (or another mode, or 4F02h); mov bx, 0 (or the VESA mode); int 10h; jmp $
static uint8_t program[] = { 0xb8, 0x13, 0x00, 0xbb, 0x00, 0x00, 0xcd, 0x10, 0xeb, 0xfe };
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "STILL.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, program + at, count);
	return true;
}
static unsigned dice = 1;
static unsigned below(unsigned n) { return ((dice = dice * 1664525u + 1013904223u) >> 8) % n; }

int main(void) {
	static struct Pc pcs[2];
	static uint16_t const modes[] = { 0x13, 0x03, 0x0d, 0x12, 0x10, 0x04, 0x0d, 0x10, 0x03, 0x101, 0x105, 0x111, 0x112, 0x102 };   // (three on an EGA, then the SVGA's)
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	unsigned differ = 0, still = 0, kept = 0, frames = 0;
	for (unsigned m = 0; m < sizeof(modes) / sizeof(*modes); m++) {
		bool const svga = modes[m] >= 0x100;
		program[1] = svga ? 2 : (uint8_t) modes[m];
		program[2] = svga ? 0x4f : 0;
		program[4] = (uint8_t) modes[m];
		program[5] = modes[m] >> 8;
		for (unsigned n = 0; n < 2; n++) {
			if (!pcCreate(&pcs[n], 1 << 24) || !pcDiskGive(&pcs[n], &content)) {
				return 1;
			}
			pcs[n].processor = PC_80486DX2;
			pcs[n].card = m < 6 || svga ? PC_CARD_VGA : PC_CARD_EGA;
			pcPower(&pcs[n]);
		}
		size_t const room = pcStateSize(&pcs[0]);
		uint8_t* const states[2] = { calloc(1, room), calloc(1, room) };
		bool have = false, seen = false;
		for (unsigned frame = 0; frame < 400; frame++, frames++) {
			unsigned const what = frame < 60 ? 99 : below(16), a = below(256), b = below(256), at = below(0x8000), count = below(40);
			uint32_t const seed = dice;
			for (unsigned n = 0; n < 2; n++) {
				struct Pc* const pc = &pcs[n];
				dice = seed;
				if (what < 5) {
					for (unsigned k = 0; k < count; k++) {
						pcEgaWrite(pc, (modes[m] == 3 || modes[m] == 4 ? 0xb8000 : 0xa0000) + (at + k * 37) % 0x8000, (uint8_t) below(256));
					}
				} else if (what < 7) {
					pcEgaOut(pc, 0x3c8, (uint8_t) a);
					for (unsigned k = 0; k < 3; k++) {
						pcEgaOut(pc, 0x3c9, (uint8_t) below(64));
					}
				} else if (what == 7) {
					pcEgaOut(pc, 0x3d4, 0x0d);
					pcEgaOut(pc, 0x3d5, (uint8_t) a);
				} else if (what == 8) {
					// (its border, and a height of one more line or less)
					(void) pcEgaIn(pc, 0x3da);
					pcEgaOut(pc, 0x3c0, 0x31);
					pcEgaOut(pc, 0x3c0, (uint8_t) b);
				} else if (what == 9 && svga) {
					// (which 64 KB are written to, and now and then its own cursor)
					pcEgaOut(pc, 0x3d4, a & 7 ? 0x6a : 0x45);
					pcEgaOut(pc, 0x3d5, a & 7 ? b & 31 : b & 1);
				} else if (what == 9) {
					pcEgaOut(pc, 0x3d4, 0x12);
					pcEgaOut(pc, 0x3d5, (uint8_t) (0x80 + a % 16));
				} else if (what == 10 && have) {
					pcLoadState(pc, states[n], room);
				} else if (what == 11) {
					pcSaveState(pc, states[n]);
				}
				pcRunFrame(pc);
				kept += !n && pc->shownAs;
			}
			have |= what == 11;
			still += what > 11;
			seen |= pcs[0].m.ega.svga;
			differ += pcs[0].width != pcs[1].width || pcs[0].height != pcs[1].height || memcmp(pcs[0].picture, pcs[1].picture, sizeof(pcs[0].picture));
			pcs[1].shownAs = 0;
		}
		differ += seen != svga;
		for (unsigned n = 0; n < 2; n++) {
			free(states[n]);
			pcDestroy(&pcs[n]);
		}
	}
	printf("vgastilltest: %u frames, %u of them after no change, %u kept, %u differ\n", frames, still, kept, differ);
	return differ || kept < frames / 2;
}
