/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_CGA_H
#define ARQ_DOS_CGA_H

#include "mc6845.h"

#include <stdint.h>

// IBM's Color/Graphics Monitor Adapter, and the Tandy 1000's, which is that with 16 colours, a palette and the picture in the RAM. Its 16 KB and the picture it is drawing are in the PC's memory array, where no RAM shows.

struct PcCga {
	uint64_t run;                    // the crystal's clock it has been run to
	uint64_t synced;                 // when the last vertical sync began
	struct Mc6845 crtc;
	uint8_t mode, color;             // the registers at 3D8h and 3D9h
	uint8_t frames;                  // counted for the blinking, which is the card's
	uint8_t steady;                  // the last two syncs were about a frame apart
	// The Tandy's: the register chosen at 3DAh, those written at 3DEh, and the one at 3DFh
	uint8_t at, mask, border, more, page;
	uint8_t reserved[1];
	uint8_t palette[16];
	uint16_t x, y;                   // the beam: dots since the horizontal sync, lines since the vertical
};
_Static_assert(sizeof(struct PcCga) == 8 + 8 + sizeof(struct Mc6845) + 26 + 4, "struct PcCga has no padding");

struct Pc;
void pcCgaPower(struct Pc* pc);
void pcCgaRun(struct Pc* pc, uint64_t to);
uint8_t pcCgaIn(struct Pc* pc, unsigned port);
void pcCgaOut(struct Pc* pc, unsigned port, uint8_t data);
void pcCgaLoaded(struct Pc* pc);

#endif
