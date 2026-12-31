/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_HERC_H
#define ARQ_DOS_HERC_H

#include "mc6845.h"

#include <stdint.h>

// The Hercules Graphics Card with its monochrome display: IBM's Monochrome Display Adapter's text, and 720 by 348 dots. Its
// 64 KB are in the PC's memory array at B0000h, where no RAM shows, and the picture it is drawing where the EGA's is, a byte a dot.

struct PcHerc {
	uint64_t run;                    // the crystal's clock it has been run to
	uint32_t part;                   // and how far into that clock, for the card's own 16.257 MHz
	uint16_t x, y;                   // the beam, from the picture's first dot
	struct Mc6845 crtc;
	uint8_t mode, allowed;           // the registers at 3B8h and 3BFh
	uint8_t frames;                  // counted for the blinking
	uint8_t lit;                     // the last dot
	uint8_t drew;                    // the line had some of the picture
	uint8_t reserved[1];
};
_Static_assert(sizeof(struct PcHerc) == 16 + sizeof(struct Mc6845) + 6, "struct PcHerc has no padding");

struct Pc;
void pcHercPower(struct Pc* pc);
void pcHercRun(struct Pc* pc, uint64_t to);
uint8_t pcHercIn(struct Pc* pc, unsigned port);
void pcHercOut(struct Pc* pc, unsigned port, uint8_t data);
void pcHercLoaded(struct Pc* pc);
void pcHercPicture(struct Pc* pc);   // the last finished one, once the memory is loaded too

#endif
