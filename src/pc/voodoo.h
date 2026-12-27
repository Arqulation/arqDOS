/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PC_VOODOO_H
#define PC_VOODOO_H

#include "sst1.h"

#include <stdbool.h>
#include <stdint.h>

// A PCI bus with 3Dfx's Voodoo Graphics on it (voodoo.c), which shows its own picture in place of the VGA's

struct Pc;
struct PcVoodoo {
	struct Sst1 card;
	uint32_t address;                // the configuration's
	uint8_t there;
	uint8_t reserved[3];
};
enum { PC_VOODOO_MOST = 16 << 20 };  // its addresses

// Between pcCreate and pcPower, or before another pcPower: whether it has one, whose memory is behind the rest; false without room for it
bool pcVoodoo(struct Pc* pc, bool wanted);
void pcVoodooPower(struct Pc* pc);
void pcVoodooLoaded(struct Pc* pc);
// Until all it was told to draw is drawn: before its memory or state is looked at, changed or freed
void pcVoodooSettle(struct Pc* pc);
// Whether it draws on a thread of its own, which comes to the same
void pcVoodooThread(struct Pc* pc, bool wanted);
void pcVoodooRun(struct Pc* pc, uint64_t now);
// The bus's own ports, 0CF8h to 0CFFh
static inline bool pcPciPort(unsigned port) { return (port & 0xfff8) == 0xcf8; }
uint8_t pcPciIn(struct Pc* pc, unsigned port, uint64_t now);
void pcPciOut(struct Pc* pc, unsigned port, uint8_t data);
// The BIOS's services for it, INT 1Ah with AH=B1h
void pcPciService(struct Pc* pc);
// Its memory: `now` becomes when it's over, as the card can make the bus wait
uint32_t pcVoodooRead(struct Pc* pc, uint32_t at, unsigned bytes, uint64_t* now);
void pcVoodooWrite(struct Pc* pc, uint32_t at, unsigned bytes, uint32_t data, uint64_t* now);
// When the frame that's shown began, and how long they are
uint64_t pcVoodooSynced(const struct Pc* pc);
uint32_t pcVoodooPeriod(const struct Pc* pc);
void pcVoodooShow(struct Pc* pc);

#endif
