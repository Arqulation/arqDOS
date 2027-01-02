/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The XT's system board, from IBM's Technical Reference: the 8088, its support chips and what is wired between them. The
// CPU's clock drives everything: the chips are caught up when something of theirs is due and at each access to a port.

#include "pc.h"
#include "over.h"
#include "service.h"

#include <string.h>

enum {
	// A code takes about ten of the keyboard's own clocks of 0.1 ms to arrive, and a reset is a clock held low for 20 ms.
	// A key held for half a second comes again 10.9 times a second.
	CODE_TIME = 14318, RESET_TIME = 286364, SELF_TEST_TIME = 143182, REPEAT_FIRST = 7159091, REPEAT_NEXT = 1313595,
	REFRESH_CLOCKS = 4,              // of the CPU's, that it has to wait for the bus
	REFRESH_TICKS = 18,              // of the timer's, from one to the next
};

// While it runs, the CPU and the times it looks at in every clock are here
static struct X86 cpu;
static struct Pc* on;
static uint64_t now, due, busFree;

static void catchUp(void);

static inline void videoRun(struct Pc* pc, uint64_t to) {
	if (pcHasEga(pc)) {
		pcEgaRun(pc, to);
	} else if (pcHasHerc(pc)) {
		pcHercRun(pc, to);
	} else {
		pcCgaRun(pc, to);
	}
}

static inline void tick(void) {
	now += PC_CPU_CLOCK;
	if (__builtin_expect(now >= due, 0)) {
		catchUp();
	}
}

// A cycle can't end until the DMA controller is off the bus, and a port's has a wait state of the board's
static inline unsigned waits(unsigned cycle) {
	unsigned const taken = busFree > now ? (unsigned) (busFree - now + PC_CPU_CLOCK - 1) / PC_CPU_CLOCK : 0;
	return taken + (cycle == X86_IN || cycle == X86_OUT);
}

static uint8_t acknowledge(void);
static uint8_t in(uint16_t port);
static void out(uint16_t port, uint8_t data);

static inline uint16_t read16(uint32_t at) { return (uint16_t) (pcRead8(on, at) | pcRead8(on, at + 1) << 8); }
// (The picture is drawn up to here before its memory changes)
static inline void write8(uint32_t at, uint8_t data) {
	if (__builtin_expect(pcIsVideo(at), 0)) {
		if (pcHasEga(on)) {
			pcEgaWriteAt(on, at, data, now);
			return;
		}
		videoRun(on, now);
	}
	pcWrite8(on, at, data);
}
static inline void write16(uint32_t at, uint16_t data) {
	write8(at, (uint8_t) data);
	write8(at + 1, (uint8_t) (data >> 8));
}
static inline uint16_t in16(uint16_t port) {
	uint8_t const low = in(port);
	return (uint16_t) (low | in((uint16_t) (port + 1)) << 8);
}
static inline void out16(uint16_t port, uint16_t data) {
	out(port, (uint8_t) data);
	out((uint16_t) (port + 1), (uint8_t) (data >> 8));
}

#define x86 cpu
#define X86_WIDE 0
#define X86_CLOCK(cycle, t, queue) tick()
#define X86_WAITS(cycle) waits(cycle)
#define X86_READ8(at) pcRead8(on, at)
#define X86_READ16(at) read16(at)
#define X86_WRITE8(at, data) write8(at, (uint8_t) (data))
#define X86_WRITE16(at, data) write16(at, (uint16_t) (data))
#define X86_IN8(port) in(port)
#define X86_IN16(port) in16(port)
#define X86_OUT8(port, data) out(port, data)
#define X86_OUT16(port, data) out16(port, (uint16_t) (data))
#define X86_ACKNOWLEDGE() acknowledge()
#include "x86.inc"

// The 80286, on a card in the 8088's place as they were sold for the XT: its 8 MHz are 176 clocks to 315 of the crystal's, its
// memory has one wait state as the PC AT's, and what is on the 8-bit bus has more. The memory past the first megabyte is
// on the card, and with it what a PC AT has to reach it: ports 60h and 64h as its keyboard controller's, 70h and 71h, and 92h of the PS/2.
// (The 80386's 33 MHz are 242 to 105; with a cache its memory has none, and an access to the bus takes as long as the 80286's. The 80486 is
// also a DX2 at 66 MHz and a DX4 at 100, twice and three times its bus's, and its video card is on a local bus as they came to be then: four
// bytes at once, in about 120 ns written and 360 read. The Pentiums are three to seven times theirs, a PCI one of 30 or 33 MHz that is taken to be
// as quick, and have the same about them. As with the others, all of a program is in the cache.)
enum { FAST_CLOCK = 3465, MEMORY_WAITS = 1, SLOW_WAITS = 4, QUICK_WAITS = 23, LOCAL_WRITE = 4, LOCAL_READ = 12 };   // clocks in PC_FRACTIONS of the crystal's
static struct { uint16_t clock; uint8_t times, model; uint16_t is; } const quick[PC_PROCESSORS] = {   // from the 80386 on: its clock, how many its bus's, and what it says it is
	[PC_80386] = { 840, 1, X86_386, 0x0308 },
	[PC_80486] = { 840, 1, X86_486, 0x0404 },
	[PC_80486DX2] = { 420, 2, X86_486, 0x0432 },
	[PC_80486DX4] = { 280, 3, X86_486, 0x0480 },
	[PC_PENTIUM_90] = { 308, 3, X86_PENTIUM, 0x052c },
	[PC_PENTIUM_133] = { 208, 4, X86_PENTIUM, 0x052c },
	[PC_PENTIUM_166] = { 166, 5, X86_PENTIUM, 0x052c },
	[PC_PENTIUM_200] = { 139, 6, X86_PENTIUM, 0x052c },
	[PC_PENTIUM_MMX_166] = { 166, 5, X86_PENTIUM_MMX, 0x0543 },
	[PC_PENTIUM_MMX_233] = { 119, 7, X86_PENTIUM_MMX, 0x0543 },
};
static uint32_t fraction, clocksTo = FAST_CLOCK;
static uint64_t clocksInverse = UINT64_MAX / FAST_CLOCK;
static uint32_t lines;               // the address lines let through
static unsigned times = 1;           // the processor's clocks to one of its bus's
static unsigned busWaits = QUICK_WAITS;   // from the 80386 on, its clocks for a byte on the slow bus
static bool local;                   // the video card is on the other one
static uint64_t ending;              // where the CPU is to stop

static inline void spend(unsigned clocks) {
	fraction += clocks * clocksTo;
	now += fraction / PC_FRACTIONS;
	fraction %= PC_FRACTIONS;
	if (__builtin_expect(now >= due, 0)) {
		catchUp();
		now = busFree > now ? busFree : now;   // (the refresh has the bus)
	}
}
static inline uint8_t fastRead8(uint32_t at) {
	at &= lines;
	if (__builtin_expect(pcIsVideo(at), 0)) {
		spend(SLOW_WAITS);
	}
	return pcRead8(on, at);
}
static inline uint16_t fastRead16(uint32_t at) {
	spend(MEMORY_WAITS);
	return (uint16_t) (fastRead8(at) | fastRead8(at + 1) << 8);
}
static inline void fastWrite8(uint32_t at, uint8_t data) {
	at &= lines;
	if (__builtin_expect(pcIsVideo(at), 0)) {
		spend(SLOW_WAITS);
	}
	write8(at, data);
}
static inline void fastWrite16(uint32_t at, uint16_t data) {
	fastWrite8(at, (uint8_t) data);
	fastWrite8(at + 1, (uint8_t) (data >> 8));
}
static void fastReset(void);
// Halted, nothing happens before the next thing due. (A processor that has given up is reset by the board.)
static void fastDoze(void) {
	if (cpu.shut) {
		fastReset();
		return;
	}
	uint64_t const end = due < ending ? due : ending;
	if (end > now) {
		now = end;
		fraction = 0;
	}
	if (now >= due) {
		catchUp();
	}
}

#define X86P_READ8(at) fastRead8(at)
#define X86P_READ16(at) fastRead16(at)
#define X86P_WRITE8(at, data) fastWrite8(at, (uint8_t) (data))
#define X86P_WRITE16(at, data) fastWrite16(at, (uint16_t) (data))
#define X86P_IN8(port) (spend(SLOW_WAITS), in(port))
#define X86P_IN16(port) (spend(2 * SLOW_WAITS), in16(port))
#define X86P_OUT8(port, data) (spend(SLOW_WAITS), out(port, data))
#define X86P_OUT16(port, data) (spend(2 * SLOW_WAITS), out16(port, (uint16_t) (data)))
#define X86P_SPEND(clocks) spend(clocks)
#define X86P_DOZE() fastDoze()
#define X86P_MORE (now < ending)
#define X86P_ACKNOWLEDGE() acknowledge()
#include "x86p.inc"
static uint64_t clocksNow(void) { return arqOverBy(now * PC_FRACTIONS + fraction, clocksTo, clocksInverse); }
#define X86P_TIME() clocksNow()

// The 80386 and 80486, in the same place and with the same about it
// The Voodoo's memory, on the same bus. It can hold that up for as long as it draws
static inline bool isVoodoo(uint32_t at) {
	struct PcVoodoo const* const v = &on->m.voodoo;
	return v->there && at - v->card.base < PC_VOODOO_MOST && v->card.command & 2;
}
static void waitUntil(uint64_t then) {
	if (then > now) {
		now = then;
		fraction = 0;
		spend(0);
	}
}
static __attribute__((noinline)) uint32_t busRead(uint32_t at, unsigned n) {
	uint32_t whole;
	if (isVoodoo(at & lines)) {
		spend(LOCAL_READ * times);
		uint64_t then = now;
		uint32_t const data = pcVoodooRead(on, (at & lines) - on->m.voodoo.card.base, n, &then);
		waitUntil(then);
		return data;
	}
	if (((at ^ (at + n - 1)) & ~0x3fffu) == 0 && pcUpperAt(on, at & lines, &whole)) {
		uint32_t all = 0;
		memcpy(&all, on->ram + whole, n);
		return all;
	}
	if (pcSvgaAt(on, at & lines, n, &whole)) {
		spend(LOCAL_READ * times);
		uint32_t all = 0;
		memcpy(&all, on->ram + whole, n);
		return all;
	}
	uint32_t data = 0;
	if (local && pcIsVideo(at & lines)) {
		spend(LOCAL_READ * times);
	}
	for (unsigned i = 0; i < n; i++) {
		uint32_t const place = (at + i) & lines;
		if (!local && pcIsVideo(place)) {
			spend(busWaits);
		}
		data |= (uint32_t) pcRead8(on, place) << 8 * i;
	}
	return data;
}
static __attribute__((noinline)) void busWrite(uint32_t at, unsigned n, uint32_t data) {
	uint32_t whole;
	if (isVoodoo(at & lines)) {
		spend(LOCAL_WRITE * times);
		uint64_t then = now;
		pcVoodooWrite(on, (at & lines) - on->m.voodoo.card.base, n, data, &then);
		waitUntil(then);
		return;
	}
	if (((at ^ (at + n - 1)) & ~0x3fffu) == 0 && pcUpperAt(on, at & lines, &whole)) {
		memcpy(on->ram + whole, &data, n);
		pcTouch(on, whole);
		return;
	}
	if (pcSvgaAt(on, at & lines, n, &whole)) {
		spend(LOCAL_WRITE * times);
		memcpy(on->ram + whole, &data, n);
		pcTouch(on, whole);
		pcTouch(on, whole + n - 1);
		return;
	}
	if (local && pcIsVideo(at & lines)) {
		spend(LOCAL_WRITE * times);
		if (pcEgaWriteWhole(on, at & lines, n, data, now)) {
			return;
		}
	}
	if (on->m.ega.s3.mapped && (at & lines) - 0xa0000 <= 0x10000 - n) {
		pcEgaRun(on, now);
		pcS3Write(on, at & 0xffff, n, data);
		return;
	}
	for (unsigned i = 0; i < n; i++) {
		uint32_t const place = (at + i) & lines;
		if (!local && pcIsVideo(place)) {
			spend(busWaits);
		}
		write8(place, (uint8_t) (data >> 8 * i));
	}
}
// (Most of it is RAM: the four bytes there are all of it or none)
static inline bool isRam(uint32_t at) { return at < PC_LOW_RAM - 3 || (at >= 1 << 20 && at < on->ramSize - 3); }
static inline uint32_t quickRead(uint32_t at, unsigned n) {
	uint32_t const place = at & lines;
	if (__builtin_expect(!isRam(place), 0)) {
		return busRead(at, n);
	}
	uint8_t const* const p = on->ram + place;
	// (Whole, not a byte at a time: what was just written is often read again at once)
	if (n == 1) {
		return *p;
	}
	if (n == 2) {
		uint16_t data;
		memcpy(&data, p, 2);
		return data;
	}
	uint32_t data;
	memcpy(&data, p, 4);
	return data;
}
static void codeWritten(uint32_t at, uint32_t n);
static inline void quickWrite(uint32_t at, unsigned n, uint32_t data) {
	uint32_t const place = at & lines;
	if (__builtin_expect(!isRam(place), 0)) {
		busWrite(at, n, data);
		return;
	}
	uint8_t* const p = on->ram + place;
	if (n == 1) {
		*p = (uint8_t) data;
	} else if (n == 2) {
		memcpy(p, &data, 2);
	} else {
		memcpy(p, &data, 4);
	}
	on->touched[place >> PC_PAGE] = on->touched[(place + n - 1) >> PC_PAGE] = 0xff;
	if (__builtin_expect(on->code && (on->code[place >> PC_PAGE] | on->code[(place + n - 1) >> PC_PAGE]), 0)) {
		codeWritten(place, n);
	}
}
#undef X86P_READ8
#undef X86P_READ16
#undef X86P_WRITE8
#undef X86P_WRITE16
#undef X86P_IN8
#undef X86P_IN16
#undef X86P_OUT8
#undef X86P_OUT16
#define X86P_READ8(at) quickRead(at, 1)
#define X86P_READ16(at) quickRead(at, 2)
#define X86P_READ32(at) quickRead(at, 4)
#define X86P_WRITE8(at, data) quickWrite(at, 1, data)
#define X86P_WRITE16(at, data) quickWrite(at, 2, data)
#define X86P_WRITE32(at, data) quickWrite(at, 4, data)
#define X86P_IN8(port) (spend(busWaits), in(port))
#define X86P_IN16(port) (spend(2 * busWaits), in16(port))
#define X86P_IN32(port) in32(port)
#define X86P_OUT8(port, data) (spend(busWaits), out(port, (uint8_t) (data)))
#define X86P_OUT16(port, data) (spend(2 * busWaits), out16(port, (uint16_t) (data)))
// (The PC AT has it on its second interrupt controller's IRQ 13. There is only the first here, and nothing masks this)
#define X86P_ERROR() 0x75
#define X86P_OUT32(port, data) (X86P_OUT16(port, data), X86P_OUT16((uint16_t) ((port) + 2), (data) >> 16))
static uint32_t in32(uint16_t port) {
	uint32_t const low = X86P_IN16(port);
	return low | (uint32_t) X86P_IN16((uint16_t) (port + 2)) << 16;
}
#include "x86e.inc"

// A write to the VGA in a block that is but bytes put in a place: with the planes in a chain, and to a single one of them. How it is and how much
// has to be left for nothing to be drawn from there before it changes only where the time does as well, after which it isn't known (most times
// nobody asks)
static uint64_t quickEnd;
static int32_t quickLeast;
static uint32_t quickPlanes, quickApart;     // where the planes are, and the one written to when they aren't in a chain
static bool quickKnown, quickThere;
static uint32_t quickPlane(void) {
	uint32_t const planes = on->simplePlanes;
	return planes == 0xff ? 0 : planes == 0xff00 ? 1 : planes == 0xff0000 ? 2 : planes == 0xff000000 ? 3 : 4;
}
static __attribute__((noinline)) void quicken(void) {
	quickKnown = true;
	quickThere = local && pcIsVideo(0xa0000) && !on->m.ega.s3.mapped && (on->simple == PC_EGA_CHAINED || (on->simple == PC_EGA_APART && quickPlane() < 4));
	if (!quickThere) {
		return;
	}
	uint64_t const least = on->quiet < quickEnd ? arqOverBy((quickEnd - on->quiet) * PC_FRACTIONS + clocksTo - 1, clocksTo, clocksInverse) : 0;
	quickLeast = least < INT32_MAX ? (int32_t) least : INT32_MAX;
	quickPlanes = pcPlanesAt(on);
	quickApart = on->simple == PC_EGA_CHAINED ? UINT32_MAX : quickPlane();
}
static inline bool quickly(uint32_t at, unsigned n, uint32_t data, int32_t left, int32_t rest) {
	uint32_t const offset = at - 0xa0000;
	if (offset >= 0x10000) {
		return false;
	}
	if (!quickKnown) {
		quicken();
	}
	left -= (int32_t) (LOCAL_WRITE * times);
	if (!quickThere || left <= rest || left < quickLeast) {
		return false;
	}
	if (quickApart == UINT32_MAX) {
		uint32_t const four = quickPlanes + (offset & ~3u) * 4;
		if ((offset & 3) + n > 4 || four - on->quietFrom < on->quietSize) {
			return false;
		}
		on->touched[four >> PC_PAGE] = 0xff;
		uint8_t* const to = on->ram + four + (offset & 3);
		if (n == 1) {
			*to = (uint8_t) data;
		} else if (n == 2) {
			memcpy(to, &data, 2);
		} else {
			memcpy(to, &data, 4);
		}
		return true;
	}
	uint32_t const four = quickPlanes + offset * 4, last = four + (n - 1) * 4;
	if (offset + n > 0x10000 || four - on->quietFrom < on->quietSize || last - on->quietFrom < on->quietSize) {
		return false;
	}
	on->touched[four >> PC_PAGE] = on->touched[last >> PC_PAGE] = 0xff;
	uint8_t* const to = on->ram + four + quickApart;
	to[0] = (uint8_t) data;
	if (n > 1) {
		to[4] = (uint8_t) (data >> 8);
	}
	if (n > 2) {
		to[8] = (uint8_t) (data >> 16);
		to[12] = (uint8_t) (data >> 24);
	}
	return true;
}
// The clocks to go before anything is due
static inline int32_t clocksLeft(void) {
	uint64_t const end = due < ending ? due : ending;
	quickEnd = end;
	quickKnown = false;
	return end > now ? (int32_t) arqOverBy((uint32_t) (end - now < 1 << 20 ? end - now : 1 << 20) * PC_FRACTIONS - 1 - fraction, clocksTo, clocksInverse) : 0;
}
// A repeated string's writes to the VGA, n bytes and so many clocks of the processor's each: how many there were in one go, with nothing due
// before their end and nothing drawn from what they change
static uint32_t busWriteMany(uint32_t at, const uint8_t* from, uint32_t data, unsigned n, uint32_t count, unsigned clocks) {
	uint64_t end = due < ending ? due : ending;
	end = on->quiet < end ? on->quiet : end;
	at &= lines;
	if (!local || !pcIsVideo(at) || end <= now + 1) {
		return 0;
	}
	uint64_t const each = (uint64_t) (LOCAL_WRITE * times + clocks) * clocksTo, room = arqOverAny((end - now - 1) * PC_FRACTIONS, each);
	count = room < count ? (uint32_t) room : count;
	if (count < 2 || !pcEgaWriteMany(on, at, from, data, n, count * n)) {
		return 0;
	}
	uint64_t const all = fraction + count * each;
	uint64_t const whole = arqOver(all, PC_FRACTIONS);
	now += whole;
	fraction = (uint32_t) (all - whole * PC_FRACTIONS);
	return count;
}
// A write before pc->quiet, where it is known how: false when it has to be asked about
static inline bool pcEgaWriteSoon(struct Pc* pc, uint32_t address, unsigned n, uint32_t data) {
	uint32_t const offset = address - 0xa0000, last = offset + n - 1;
	if (pc->simple < PC_EGA_CHAINED || offset >= 0x10000 || last >= 0x10000 || pc->m.ega.s3.mapped) {
		return false;
	}
	uint32_t const planes = pcPlanesAt(pc);
	if (pc->simple == PC_EGA_CHAINED) {
		uint32_t const low = planes + (offset & ~3u) * 4, high = planes + (last & ~3u) * 4;
		if (low - pc->quietFrom < pc->quietSize || high - pc->quietFrom < pc->quietSize) {
			return false;
		}
		if (n == 4 && low == high) {
			memcpy(pc->ram + low, &data, 4);
		} else {
			for (unsigned i = 0; i < n; i++) {
				pc->ram[planes + ((offset + i) & ~3u) * 4 + ((offset + i) & 3)] = (uint8_t) (data >> 8 * i);
			}
		}
		pc->touched[low >> PC_PAGE] = pc->touched[high >> PC_PAGE] = 0xff;
		return true;
	}
	uint32_t const low = planes + offset * 4, high = planes + last * 4, mask = pc->simplePlanes;
	if (low - pc->quietFrom < pc->quietSize || high - pc->quietFrom < pc->quietSize) {
		return false;
	}
	for (unsigned i = 0; i < n; i++) {
		uint32_t const at = low + 4 * i;
		uint32_t four;
		memcpy(&four, pc->ram + at, 4);
		four = (four & ~mask) | ((data >> 8 * i & 0xff) * 0x01010101u & mask);
		memcpy(pc->ram + at, &four, 4);
	}
	pc->touched[low >> PC_PAGE] = pc->touched[high >> PC_PAGE] = 0xff;
	return true;
}

// One write to the VGA whose time doesn't have to be known, only that it is before anything is due or drawn from there: the clocks it takes, or 0
static inline unsigned busWriteSoon(uint32_t at, unsigned n, uint32_t data, int32_t left, int32_t rest) {
	at &= lines;
	unsigned const took = LOCAL_WRITE * times;
	left -= (int32_t) took;
	// (Of the Trio64's own window to its memory, or its pages at A0000h, nothing is drawn before the picture's end)
	uint32_t whole;
	if (left > rest && !isVoodoo(at) && pcSvgaAt(on, at, n, &whole)) {
		memcpy(on->ram + whole, &data, n);
		pcTouch(on, whole);
		pcTouch(on, whole + n - 1);
		return took;
	}
	if (!pcIsVideo(at)) {
		return 0;
	}
	uint64_t const end = due < ending ? due : ending;
	// (What is left is rounded down, so the time is no later than this makes it)
	if (!local || left <= rest || (on->quiet < end && (uint64_t) left * clocksTo < (end - on->quiet) * PC_FRACTIONS)) {
		return 0;
	}
	return pcEgaWriteSoon(on, at, n, data) ? took : 0;
}
#define X86J_STORE(at, n, data, left, rest) busWriteSoon(at, n, data, left, rest)
#define X86J_QUICK(at, n, data, left, rest) quickly(at, n, data, left, rest)
#define X86J_QUICK_CLOCKS ((int32_t) (LOCAL_WRITE * times))
#define X86J_STORES(at, from, data, n, count, clocks) busWriteMany(at, from, data, n, count, clocks)
#define X86J_RAM on->ram
#define X86J_RAM_SIZE on->ramSize
#define X86J_IS_RAM(at) isRam(at)
#define X86J_LINES lines
#define X86J_LEFT() clocksLeft()
#define X86J_SLACK slack(f->at)
#define X86J_TOUCHED(page) (on->touched[page] = 0xff)
#define X86J_PORT(port, write) portIsPlain(port)
// (Where the Voodoo could hold up the bus, there's never time enough)
static inline int32_t slack(uint32_t at) {
	return isVoodoo(at & lines) && sst1CouldWait(&on->m.voodoo.card, at - on->m.voodoo.card.base) ? 1 << 24 : (int32_t) (4 * busWaits + LOCAL_READ * times);
}
// Those of the DMA, the interrupts, the timer, the speaker, the joystick, the sound cards and the graphics card. Not those that can turn an
// address line off or start the processor again, nor the ROM's
static inline bool portIsPlain(unsigned port) {
	return port < 0x60 || port == 0x61 || (port >= 0x200 && port < 0x3e0) || pcS3Port(port);
}
#undef SP                            // (service.h's)
#include "x86j.inc"
#undef x86

static struct Pc* coded;             // whose memory it is compiled from
static void codeWritten(uint32_t at, uint32_t n) { x86jWritten(at, n); }
void pcBoardWritten(struct Pc* pc, uint32_t address) { (void) pc; x86jWritten(address, 1); }
void pcBoardPage(struct Pc* pc, uint32_t page) { (void) pc; x86jWritten(page << PC_PAGE, 1u << PC_PAGE); }
void pcBoardForget(struct Pc* pc) {
	if (coded == pc) {
		x86jForget();
	}
}
void pcBoardMark(struct Pc* pc) {
	if (coded == pc) {
		x86jForgetWrites();
	}
}
void pcBoardEnd(struct Pc* pc) {
	if (coded == pc) {
		x86jEnd();
		pc->code = NULL;
		coded = NULL;
	}
}
static bool compiles(struct Pc* pc) {
	if (pc->interpreted) {
		return false;
	}
	if (coded != pc) {
		if (coded) {
			pcBoardEnd(coded);
		}
		coded = pc;
	}
	bool const yes = x86jReady();
	pc->code = x86jPages();
	return yes;
}

static void gateLines(const struct PcState* m) { lines = (m->processor >= PC_80386 ? 0xffffffff : 0xffffff) & ~(m->gate.a20 ? 0u : 1u << 20); }
static void fastPower(void) {
	if (on->m.processor >= PC_80386) {
		x86ePower((enum X86Model) quick[on->m.processor].model);
		cpu.r[X86_DX] = quick[on->m.processor].is;
		cpu.cr0 = X86_ET;            // (its cache on, as a BIOS leaves it)
	} else {
		x86pPower();
	}
	cpu.base[X86_CS] = PC_ROM;       // (the ROM is only at the end of the first megabyte)
}
static void fastReset(void) {
	fastPower();
	cpu.irq = i8259Output(&on->m.pic);
	on->m.gate.reset = 1;
}

// The clock chip's interrupts: one that comes again and again, from twice to 8192 times a second, and one a second. Its crystal's turns since
// power-on, 32,768 a second, are the clock's by 11264 / 4921875
enum { CLOCK_PERIODIC = 0x40, CLOCK_SECOND = 0x10, CLOCK_READ = 1 };
static uint64_t crystal(uint64_t at) { return at * 11264 / 4921875; }
static unsigned clockShift(const struct PcGate* g) {
	unsigned const rate = (g->clockA ^ 0x26) & 15;
	return !rate ? 0 : rate < 3 ? rate + 6 : rate - 1;
}
static bool clockAsks(const struct PcGate* g) { return g->clockC & (g->clockB ^ 2) & (CLOCK_PERIODIC | CLOCK_SECOND); }
// From one time to another, both in the timer's clocks
static void clockRun(struct PcGate* g, uint64_t from, uint64_t to) {
	uint64_t const before = crystal(from * PC_TIMER_CLOCK), after = crystal(to * PC_TIMER_CLOCK);
	unsigned const rate = (g->clockA ^ 0x26) & 15;
	if (rate && before >> clockShift(g) != after >> clockShift(g)) {
		g->clockC |= CLOCK_PERIODIC;
	}
	if (before >> 15 != after >> 15) {
		g->clockC |= CLOCK_SECOND;
	}
}
// When it next has something to ask for
static uint64_t clockNext(const struct PcGate* g, uint64_t timed) {
	uint64_t const turns = crystal(timed * PC_TIMER_CLOCK);
	unsigned const on = g->clockB ^ 2, shift = on & CLOCK_PERIODIC && (g->clockA ^ 0x26) & 15 ? clockShift(g) : on & CLOCK_SECOND ? 15 : 64;
	if (shift == 64) {
		return UINT64_MAX;
	}
	uint64_t const at = (((turns >> shift) + 1) << shift) * 4921875 / 11264 + 1;
	return (at + PC_TIMER_CLOCK - 1) / PC_TIMER_CLOCK * PC_TIMER_CLOCK;
}

// The second interrupt controller
static bool slaveAsks(const struct PcState* m) {
	return m->slave.open & 1 && !(m->slave.serving & 1) && !(m->slave.how & PC_SLAVE_TAKEN) && clockAsks(&m->gate);
}
static void slaveWrite(struct PcSlave* s, unsigned a0, uint8_t data) {
	unsigned const step = s->how & PC_SLAVE_STEP;
	if (a0 && step) {
		if (step == 1) {
			s->base = (data & 0xf8) ^ 0x70;
		}
		unsigned const next = step == 1 ? 2 : step == 2 && s->how & PC_SLAVE_FOURTH ? 3 : 0;
		s->how = (uint8_t) ((s->how & ~PC_SLAVE_STEP) | next);
	} else if (a0) {
		s->open = (uint8_t) ~data;
	} else if (data & 0x10) {
		s->open = 0xff;
		s->serving = 0;
		s->how = (uint8_t) (1 | (data & 1 ? PC_SLAVE_FOURTH : 0));
	} else if (data & 8) {
		s->how = data & 2 ? (uint8_t) ((s->how & ~PC_SLAVE_ISR) | (data & 1 ? PC_SLAVE_ISR : 0)) : s->how;
	} else if (data & 0x20) {
		s->serving &= (uint8_t) (data & 0x40 ? ~(1u << (data & 7)) : s->serving - 1u);
	}
}

// The PC AT's ports: false if this isn't one
static bool gateIn(struct PcState* m, uint16_t port, uint8_t* data) {
	struct PcGate* const g = &m->gate;
	switch (port) {
	case 0x60:
		if (g->command != 0xd0) {
			return false;
		}
		g->command = 0;
		*data = (uint8_t) (0xcd | g->a20 << 1);
		return true;
	case 0x64: *data = (uint8_t) (0x14 | (g->command == 0xd0 || m->keyboard.full)); return true;
	case 0x70: return true;
	case 0x71: {
		uint32_t const more = (on->ramSize >> 10) - 1024;
		switch (g->index) {
		case 0x0a: *data = g->clockA ^ 0x26; break;
		case 0x0b: *data = g->clockB ^ 2; break;
		case 0x0c:
			if (!(g->clockC & CLOCK_READ)) {
				g->clockC |= CLOCK_PERIODIC | CLOCK_SECOND;     // (nobody has asked since power-on)
			}
			*data = (uint8_t) ((g->clockC & ~CLOCK_READ) | (clockAsks(g) ? 0x80 : 0));
			g->clockC = CLOCK_READ;
			m->slave.how &= (uint8_t) ~PC_SLAVE_TAKEN;
			catchUp();
			break;
		case 0x0f: *data = g->shutdown; break;
		case 0x15: *data = (uint8_t) (PC_LOW_RAM >> 10 & 0xff); break;
		case 0x16: *data = PC_LOW_RAM >> 18; break;
		case 0x17: case 0x30: *data = (uint8_t) more; break;
		case 0x18: case 0x31: *data = (uint8_t) (more >> 8); break;
		default: *data = pcClockRead(on, g->index); break;
		}
		return true;
	}
	case 0x92: *data = (uint8_t) (g->a20 << 1); return true;
	case 0xa0: *data = m->slave.how & PC_SLAVE_ISR ? m->slave.serving : clockAsks(g) && !(m->slave.how & PC_SLAVE_TAKEN); return true;
	case 0xa1: *data = (uint8_t) ~m->slave.open; return true;
	default: return false;
	}
}

static bool gateOut(struct PcState* m, uint16_t port, uint8_t data) {
	struct PcGate* const g = &m->gate;
	switch (port) {
	case 0x60:
		if (g->command != 0xd1) {
			return false;
		}
		g->command = 0;
		g->a20 = data >> 1 & 1;
		if (!(data & 1)) {
			fastReset();
		}
		break;
	case 0x64:
		g->command = data == 0xd0 || data == 0xd1 ? data : 0;
		if (data >= 0xf0 && !(data & 1)) {
			fastReset();
		}
		break;
	case 0x70: g->index = data & 0x7f; break;
	case 0x71:
		if (g->index == 0x0f) {
			g->shutdown = data;
		} else if (g->index == 0x0a || g->index == 0x0b) {
			*(g->index == 0x0a ? &g->clockA : &g->clockB) = g->index == 0x0a ? (data & 0x7f) ^ 0x26 : data ^ 2;
			catchUp();
		}
		break;
	case 0xa0: case 0xa1:
		slaveWrite(&m->slave, port & 1, data);
		catchUp();
		break;
	case 0xf0: cpu.fpu.ignored = cpu.fpu.status >> 7 & 1; break;   // the program has seen the floating-point error
	case 0x92:
		g->a20 = data >> 1 & 1;
		if (data & 1) {
			fastReset();
		}
		break;
	default: return false;
	}
	gateLines(m);
	return true;
}

// --- The keyboard: it sends while its clock isn't held and the last code has been cleared. That is by port B in the PC, and by reading
// the code in an AT, whose port B has nothing to do with it

static void keyboardSend(struct PcState* m, uint64_t at) {
	struct PcKeyboard* const k = &m->keyboard;
	if (!k->due && k->count && !k->full && (m->processor != PC_8088 || (!k->held && !(i8255Output(&m->ppi, 1) & 0x80)))) {
		k->due = at + CODE_TIME;
	}
}

static void keyboardQueue(struct PcKeyboard* k, uint8_t code) {
	if (k->count < sizeof(k->codes)) {
		k->codes[k->count++] = code;
	}
}

static void keyboardRun(struct PcState* m) {
	struct PcKeyboard* const k = &m->keyboard;
	if (k->repeat && now >= k->repeat) {
		keyboardQueue(k, k->key);
		k->repeat += REPEAT_NEXT;
	}
	if (k->due && now >= k->due) {
		k->due = 0;
		k->latch = k->codes[0];
		k->full = 1;
		k->count--;
		memmove(k->codes, k->codes + 1, k->count);
		i8259Line(&m->pic, 1, true);
	}
	keyboardSend(m, now);
}

static void keyboardTaken(struct PcState* m) {
	m->keyboard.full = 0;
	i8259Line(&m->pic, 1, false);
	keyboardSend(m, now);
	catchUp();
}
// Port B changed: bit 7 clears what has arrived, bit 6 low holds the clock
static void keyboardLines(struct PcState* m) {
	struct PcKeyboard* const k = &m->keyboard;
	uint8_t const lines = i8255Output(&m->ppi, 1);
	if (lines & 0x80) {
		k->latch = k->full = 0;
		k->due = 0;                  // (a code cut off is sent again)
		i8259Line(&m->pic, 1, false);
	}
	if (!(lines & 0x40) && !k->held) {
		k->held = 1;
		k->heldAt = now;
		k->due = 0;
	} else if (lines & 0x40 && k->held) {
		k->held = 0;
		if (now - k->heldAt >= RESET_TIME) {
			k->count = k->key = 0;
			k->repeat = 0;
			keyboardQueue(k, 0xaa);  // its self-test is done, and all is well
			k->due = lines & 0x80 ? 0 : now + SELF_TEST_TIME;
		}
	}
	keyboardSend(m, now);
}

void pcKey(struct Pc* pc, uint8_t code, bool down) {
	struct PcKeyboard* const k = &pc->m.keyboard;
	uint8_t const bit = (uint8_t) (1u << (code & 7));
	if (!code || code > PC_KEY_PAUSE || down == !!(k->down[code >> 3] & bit)) {
		return;
	}
	k->down[code >> 3] ^= bit;
	if (code == PC_KEY_PAUSE) {
		// It sends all it has as it goes down, and never comes again: Ctrl and Num Lock, or Scroll Lock while Ctrl is held
		static uint8_t const pause[] = { 0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5 }, stop[] = { 0xe0, 0x46, 0xe0, 0xc6 };
		bool const control = k->down[0x1d >> 3] >> (0x1d & 7) & 1;
		for (unsigned n = 0; down && n < (control ? sizeof(stop) : sizeof(pause)); n++) {
			keyboardQueue(k, control ? stop[n] : pause[n]);
		}
		if (down) {
			k->key = 0;
			k->repeat = 0;
		}
		keyboardSend(&pc->m, pc->m.clock);
		return;
	}
	code = code == PC_KEY_F11 ? 0x57 : code == PC_KEY_F12 ? 0x58 : code;
	keyboardQueue(k, down ? code : code | 0x80);
	if (down) {
		k->key = code;
		k->repeat = pc->m.clock + REPEAT_FIRST;
	} else if (k->key == code) {
		k->key = 0;
		k->repeat = 0;
	}
	keyboardSend(&pc->m, pc->m.clock);
}

// --- The joystick. Each position is a resistance of 0 to 100 kilohms, and its bit is up for 24.2 us and 0.011 us an ohm after a
// write to the port. The second joystick's never comes down again, with nothing there to charge it.

void pcJoystick(struct Pc* pc, bool there, uint8_t x, uint8_t y, uint8_t buttons) {
	struct PcJoystick* const j = &pc->m.joystick;
	j->there = there;
	j->x = x;
	j->y = y;
	j->buttons = buttons & 3;
}

static uint8_t joystickIn(const struct PcJoystick* j) {
	if (!j->there) {
		return 0xff;
	}
	uint64_t const since = now - j->fired;
	bool const x = j->asked && since < 346 + j->x * 15750u / 255, y = j->asked && since < 346 + j->y * 15750u / 255;
	return (uint8_t) (0xc0 | (~j->buttons & 3) << 4 | (j->asked ? 0x0c : 0) | y << 1 | x);
}

// --- What is due

// The DMA controller takes the bus after the cycle that's on it. (The refresh is the only one there is yet.)
static void refresh(struct PcState* m) {
	i8237Line(&m->dma, 0, true);
	if (i8237Next(&m->dma) == 0) {
		i8237Transfer(&m->dma, 0);
		i8237Line(&m->dma, 0, false);
		uint64_t const idle = now + (cpu.t ? (4u - cpu.t + cpu.waits) * PC_CPU_CLOCK : 0);
		busFree = (busFree > idle ? busFree : idle) + REFRESH_CLOCKS * PC_CPU_CLOCK;
	}
}

unsigned pcBoardDma(struct Pc* pc, unsigned channel, bool toMemory, uint16_t* data) {
	static uint8_t const places[8] = { 7, 3, 1, 2, 15, 11, 9, 10 };
	struct PcState* const m = &pc->m;
	bool const wide = channel > 3;
	struct I8237* const dma = wide ? &m->dma2 : &m->dma;
	i8237Line(dma, channel & 3, true);
	bool const let = i8237Next(dma) == (int) (channel & 3);
	bool last = false;
	if (let) {
		struct I8237Transfer const t = i8237Transfer(dma, channel & 3);
		last = t.last;
		uint32_t const page = m->pages[places[channel]], at = wide ? (page & 0xfe) << 16 | (uint32_t) t.address << 1 : page << 16 | t.address;
		if (toMemory && t.kind == I8237_TO_MEMORY) {
			write8(at, (uint8_t) *data);
			if (wide) {
				write8(at + 1, (uint8_t) (*data >> 8));
			}
		} else if (!toMemory) {
			*data = wide ? read16(at) : pcRead8(pc, at);
		}
		uint64_t const idle = now + (cpu.t ? (4u - cpu.t + cpu.waits) * PC_CPU_CLOCK : 0);
		busFree = (busFree > idle ? busFree : idle) + REFRESH_CLOCKS * PC_CPU_CLOCK;
	}
	i8237Line(dma, channel & 3, false);
	return !let ? 0 : last ? PC_DMA_LAST : PC_DMA_DONE;
}

// The speaker follows the third output while port B's bit 1 lets it, from a clock on
static void speaker(struct PcState* m, uint64_t at) {
	uint8_t const high = m->pit.counters[2].out && i8255Output(&m->ppi, 1) & 2;
	if (high != m->speaker.high) {
		pcSpeakerRun(on, at);
		m->speaker.high = high;
	}
}

// From the 80386 on a board refreshes its memory while nobody has the bus, so that nothing waits for it
static inline bool hidesRefresh(const struct PcState* m) { return m->processor >= PC_80386; }

static void timerRun(struct PcState* m, unsigned counter, uint32_t clocks) {
	if (counter == 1 && hidesRefresh(m)) {
		i8253Run(&m->pit, 1, clocks);
		return;
	}
	uint32_t const all = clocks;
	struct I8253Counter const* const c = &m->pit.counters[counter];
	while (clocks) {
		uint32_t const next = i8253Next(&m->pit, counter), some = next < clocks ? next : clocks;
		uint8_t const was = c->out;
		i8253Run(&m->pit, counter, some);
		clocks -= some;
		if (c->out != was && counter == 0) {
			i8259Line(&m->pic, 0, c->out);
		} else if (c->out && !was && counter == 1) {
			refresh(m);
		} else if (c->out != was && counter == 2) {
			speaker(m, (m->timed + all - clocks) * PC_TIMER_CLOCK);
		}
	}
}

static void catchUp(void) {
	struct PcState* const m = &on->m;
	uint64_t const timed = arqOver(now, PC_TIMER_CLOCK);
	uint32_t const clocks = (uint32_t) (timed - m->timed);
	for (unsigned n = 0; n < 3; n++) {
		timerRun(m, n, clocks);
	}
	bool const clock = m->processor != PC_8088 && (m->gate.clockC & CLOCK_READ || (m->gate.clockB ^ 2) & (CLOCK_PERIODIC | CLOCK_SECOND));
	if (__builtin_expect(clock, 0)) {
		clockRun(&m->gate, m->timed, timed);
		m->slave.how &= (uint8_t) (clockAsks(&m->gate) ? 0xff : ~PC_SLAVE_TAKEN);
	}
	m->timed = timed;
	keyboardRun(m);
	bool const syncs = pcHasEga(on) && pcEgaInterrupts(on);
	if (syncs) {
		pcEgaRun(on, now);
	}
	struct PcSound const* const s = &m->sound;
	unsigned up = syncs && pcEgaLine(on) ? 1u << 2 : 0;
	if (s->card) {
		pcSoundTo(on, now);
		up |= s->interrupts ? 1u << pcSoundIrq(on) & 0xa0 : 0;
	}
	if (m->gus.there) {
		pcGusTo(on, now);
		up |= pcGusLines(on);
	}
	if (m->mpu.there) {
		pcMpuTo(on, now);
		up |= pcMpuLine(on) ? 1u << 2 : 0;
	}
	up |= clock && slaveAsks(m) ? 1u << 2 : 0;
	for (unsigned n = 2; n < 8; n++) {
		if (0xac >> n & 1) {
			i8259Line(&m->pic, n, up >> n & 1);
		}
	}
	cpu.irq = i8259Output(&m->pic);
	uint32_t const tick = i8253Next(&m->pit, 0), row = hidesRefresh(m) ? tick : i8253Next(&m->pit, 1);
	due = (timed + (tick < row ? tick : row)) * PC_TIMER_CLOCK;
	if (__builtin_expect(clock, 0)) {
		uint64_t const next = clockNext(&m->gate, timed);
		due = next < due ? next : due;
	}
	if (syncs) {
		uint64_t const sync = pcEgaNext(on);
		due = sync < due ? sync : due;
	}
	struct PcKeyboard const* const k = &m->keyboard;
	due = k->due && k->due < due ? k->due : due;
	due = k->repeat && k->repeat < due ? k->repeat : due;
	due = s->due && s->due < due ? s->due : due;
	if (m->gus.there) {
		uint64_t const next = pcGusNext(on);
		due = next < due ? next : due;
	}
	if (m->mpu.there) {
		uint64_t const next = pcMpuNext(on);
		due = next < due ? next : due;
	}
	if (__builtin_expect(on->ram[PC_WAITING] & 1, 0)) {
		if (now >= m->delay) {
			pcWaitOver(on);
		} else {
			// What is left is counted down in the BIOS's memory, by 976 about 1024 times a second as the AT's clock chip has it done:
			// some programs start the longest wait there is, and time themselves by that
			uint32_t const count = (uint32_t) ((m->delay - now) * 22 / 315 / 976 * 976);
			for (unsigned n = 0; n < 4; n++) {
				on->ram[PC_WAIT_LEFT + n] = (uint8_t) (count >> n * 8);
			}
			uint64_t const next = count ? m->delay - (uint64_t) count * 315 / 22 + 1 : m->delay;
			due = next < due ? next : due;
		}
	}
}

static uint8_t acknowledge(void) {
	struct PcState* const m = &on->m;
	catchUp();
	unsigned const level = i8259Acknowledge(&m->pic);
	if (level == 2 && m->processor != PC_8088 && slaveAsks(m)) {
		m->slave.serving |= 1;
		m->slave.how |= PC_SLAVE_TAKEN;
		i8259Line(&m->pic, 2, false);        // (a card on the same line comes after it)
		catchUp();
		return m->slave.base ^ 0x70;
	}
	uint8_t const vector = i8259Vector(&m->pic, level);
	cpu.irq = i8259Output(&m->pic);
	return vector;
}

// --- The ports. The board looks at bits 5 to 9 of the address, so each chip is there more than once; the CGA is at 3D0h,
// the EGA there or at 3B0h and at 3C0h.

// Port C: the switches (no 8087, all four banks of memory, an 80-column display in colour or not, one drive), and the timer's third output
static uint8_t portC(const struct PcState* m) {
	unsigned const switches = i8255Output(&m->ppi, 1) & 0x08 ? m->card == PC_CARD_HERC ? 0x03 : 0x02 : 0x0d;
	return (uint8_t) (switches | (unsigned) m->pit.counters[2].out << 5);
}

static uint8_t in(uint16_t port) {
	struct PcState* const m = &on->m;
	uint8_t data = 0xff;
	// (The VGA's status alone, for which programs wait by the thousand: with nothing due yet, no other chip has a part in it)
	if ((port == 0x3da || port == 0x3ba) && now < due && pcHasEga(on) && pcEgaStatus(on, port, now, &data)) {
		return data;
	}
	catchUp();
	if (m->processor != PC_8088 && gateIn(m, port, &data)) {
		return data;
	}
	if (m->sound.card && pcSoundIn(on, port, now, &data)) {
		catchUp();                   // (what is read can let an interrupt go)
		return data;
	}
	if (m->gus.there && pcGusIn(on, port, now, &data)) {
		catchUp();
		return data;
	}
	if (m->mpu.there && pcMpuIn(on, port, now, &data)) {
		catchUp();
		return data;
	}
	if (m->voodoo.there && pcPciPort(port)) {
		return pcPciIn(on, port, now);
	}
	if (pcS3Port(port) && pcHasSvga(on)) {
		pcEgaRun(on, now);
		return pcS3In(on, port);
	}
	switch (port >> 5 & 31) {
	case 0: data = i8237Read(&m->dma, port & 15); break;
	case 1: data = i8259Read(&m->pic, port & 1); break;
	case 2: data = i8253Read(&m->pit, port & 3); break;
	case 3:
		data = i8255Read(&m->ppi, port & 3, (port & 3) == 0 ? m->keyboard.latch : (port & 3) == 2 ? portC(m) : 0xff);
		if (port == 0x61 && m->processor != PC_8088 && !pcHasTandy(on)) {
			// (An AT's: each refresh turns bit 4 over, by which programs time themselves, and bit 5 is the speaker's timer)
			data = (uint8_t) ((data & 15) | (arqOver(now, REFRESH_TICKS * PC_TIMER_CLOCK) & 1) << 4 | (unsigned) m->pit.counters[2].out << 5);
		}
		if (m->processor != PC_8088 && port == 0x60 && m->keyboard.full) {
			keyboardTaken(m);
		}
		break;
	case 4: data = m->processor != PC_8088 ? m->pages[port & 15] : 0xff; break;
	case 6: data = m->processor != PC_8088 && !pcHasTandy(on) ? i8237Read(&m->dma2, port >> 1 & 15) : 0xff; break;
	case 16: data = (port & 0x3ff) == 0x201 ? joystickIn(&m->joystick) : 0xff; break;
	case 29: case 30:
		if (pcHasEga(on)) {
			if (!pcEgaStatus(on, port & 0x3ff, now, &data)) {
				pcEgaRun(on, now);
				data = pcEgaIn(on, port & 0x3ff);
			}
		} else if (pcHasHerc(on)) {
			if ((port & 0x3f0) == 0x3b0) {
				pcHercRun(on, now);
				data = pcHercIn(on, port);
			}
		} else if ((port & 0x3f0) == 0x3d0) {
			pcCgaRun(on, now);
			data = pcCgaIn(on, port);
		}
		break;
	default: break;
	}
	cpu.irq = i8259Output(&m->pic);   // (a poll acknowledges)
	return data;
}

static void out(uint16_t port, uint8_t data) {
	struct PcState* const m = &on->m;
	// (Which of the VGA's planes are written, and how: for some games that is most of what they send, and it is nothing to any other chip)
	if (port >= 0x3c4 && port <= 0x3cf && now < due && pcHasEga(on) && pcEgaPortIsApart(on, port)) {
		pcEgaOut(on, port, data);
		return;
	}
	catchUp();
	if (m->processor != PC_8088 && gateOut(m, port, data)) {
		return;
	}
	if (m->voodoo.there && pcPciPort(port)) {
		pcPciOut(on, port, data);
		return;
	}
	if (pcS3Port(port) && pcHasSvga(on)) {
		pcEgaRun(on, now);
		pcS3Out(on, port, data);
		catchUp();
		return;
	}
	switch (port >> 5 & 31) {
	case 0: i8237Write(&m->dma, port & 15, data); break;
	case 1: i8259Write(&m->pic, port & 1, data); break;
	case 2: {
		uint8_t const was = m->pit.counters[0].out;
		i8253Write(&m->pit, port & 3, data);
		if (m->pit.counters[0].out != was) {
			i8259Line(&m->pic, 0, !was);
		}
		speaker(m, now);
		break;
	}
	case 3:
		i8255Write(&m->ppi, port & 3, data);
		i8253Gate(&m->pit, 2, i8255Output(&m->ppi, 1) & 1);
		speaker(m, now);
		if (m->processor == PC_8088) {
			keyboardLines(m);
		}
		break;
	case 4:
		if (m->processor == PC_8088) {
			m->pages[port & 3] = data & 15;
		} else {
			m->pages[port & 15] = data;
		}
		break;
	case 6:
		// (The Tandy 1000's sound chip is where a PC AT has the second DMA controller)
		if (pcHasTandy(on)) {
			if ((port & 0x1f) < 8) {
				pcSpeakerRun(on, now);
				pcSpeakerOut(on, data);
			}
		} else if (m->processor != PC_8088) {
			i8237Write(&m->dma2, port >> 1 & 15, data);
		}
		break;
	case 5: m->nmiOn = data >> 7; break;
	case 7:
		// The ROM's own port: the service whose code this is
		if (port == PC_SERVICE_PORT && cpu.s[X86_CS] == PC_ROM >> 4 && (!(cpu.cr0 & X86_PE) || cpu.flags & X86_VM) && pcServiceAt(cpu.ip) >= 0) {
			videoRun(on, now);
			m->cpu = cpu;
			pcService(on, pcServiceAt(cpu.ip));
			cpu = m->cpu;
			if (m->processor != PC_8088) {
				uint32_t const kept = cpu.flags & X86_VM ? X86_VM | X86_IOPL | X86_NT : 0;
				cpu.flags = (cpu.flags & (X86_ARITHMETIC | X86_TF | X86_IF | X86_DF | kept)) | 2;
				gateLines(m);
			}
		}
		break;
	case 17: pcSoundOut(on, port, data, now); break;
	case 18: case 26: pcGusOut(on, port, data, now); break;
	case 25: pcMpuOut(on, port, data, now); break;
	case 28:
		pcSoundOut(on, port, data, now);
		pcGusOut(on, port, data, now);
		break;
	case 16:
		if ((port & 0x3ff) == 0x201) {
			m->joystick.fired = now;
			m->joystick.asked = 1;
		}
		break;
	case 29: case 30:
		if (pcHasEga(on)) {
			if (!pcEgaPortIsApart(on, port & 0x3ff)) {
				pcEgaRun(on, now);
			}
			pcEgaOut(on, port & 0x3ff, data);
		} else if (pcHasHerc(on)) {
			if ((port & 0x3f0) == 0x3b0) {
				pcHercRun(on, now);
				pcHercOut(on, port, data);
			}
		} else if ((port & 0x3f0) == 0x3d0) {
			pcCgaRun(on, now);
			pcCgaOut(on, port, data);
		}
		break;
	default: break;
	}
	catchUp();
}

uint64_t pcBoardNow(void) { return now; }
void pcBoardOut(struct Pc* pc, uint16_t port, uint8_t data) { (void) pc, out(port, data); }

// --- Running it

void pcBoardPower(struct Pc* pc) {
	struct PcState* const m = &pc->m;
	on = pc;
	if (m->processor == PC_8088) {
		x86Power();
	} else {
		fastPower();
	}
	m->cpu = cpu;
	i8253Power(&m->pit, false);
	i8253Gate(&m->pit, 0, true);
	i8253Gate(&m->pit, 1, true);
	i8237Power(&m->dma);
	i8237Power(&m->dma2);
	pcSoundPower(pc);
	pcGusPower(pc);
	pcMpuPower(pc);
	pcVoodooPower(pc);
	i8259Power(&m->pic);
	i8255Power(&m->ppi);
	pcCgaPower(pc);
	pcEgaPower(pc);
	pcHercPower(pc);
	pcSpeakerPower(pc);
	i8253Gate(&m->pit, 2, true);     // (its lines are inputs, and high)
}

// Halted, with nothing on the bus and no line up, the clocks before the next thing due do nothing: to the last of them
static inline void doze(uint64_t until) {
	uint64_t const end = due < until ? due : until;
	if (!cpu.due && !cpu.halting && !cpu.t && !cpu.next && !cpu.arriving && !cpu.flushed && !cpu.irq && !cpu.nmi && !cpu.seen &&
			!cpu.tracing && !cpu.trapped && !cpu.waited && end > now) {
		now += (end - 1 - now) / PC_CPU_CLOCK * PC_CPU_CLOCK;
	}
}

void pcBoardRun(struct Pc* pc, uint64_t until) {
	struct PcState* const m = &pc->m;
	on = pc;
	cpu = m->cpu;
	now = m->clock;
	busFree = m->busFree;
	catchUp();
	fraction = m->fraction;
	gateLines(m);
	ending = until;
	times = m->processor >= PC_80386 ? quick[m->processor].times : 1;
	clocksTo = m->processor >= PC_80386 ? quick[m->processor].clock : FAST_CLOCK;
	clocksInverse = arqInverse(clocksTo);
	local = m->processor >= PC_80486;
	busWaits = times * QUICK_WAITS;
	if (m->processor >= PC_80386) {
		if (compiles(pc)) {
			x86jRun();
		} else {
			x86eRun();
		}
	} else if (m->processor != PC_8088) {
		x86pRun();
	}
	while (now < until) {
		if (cpu.halted) {
			doze(until);
		}
		x86Instruction();
	}
	catchUp();
	videoRun(pc, now);
	pcSpeakerRun(pc, now);
	pcSoundEnd(pc, now);
	pcGusEnd(pc, now);
	pcMpuEnd(pc, now);
	pcVoodooRun(pc, now);
	m->cpu = cpu;
	m->clock = now;
	m->fraction = fraction;
	m->busFree = busFree > now ? busFree : 0;
}

void pcBoardLoaded(struct Pc* pc) {
	struct PcState* const m = &pc->m;
	struct PcKeyboard* const k = &m->keyboard;
	cpu = m->cpu;
	if (m->processor == PC_8088) {
		x86Loaded();
	} else if (m->processor >= PC_80386) {
		cpu.model = quick[m->processor].model;
		x86eLoaded();
	} else {
		x86pLoaded();
	}
	m->cpu = cpu;
	i8253Loaded(&m->pit);
	i8237Loaded(&m->dma);
	i8237Loaded(&m->dma2);
	i8259Loaded(&m->pic);
	i8255Loaded(&m->ppi);
	// (The card that isn't there stands still)
	if (pcHasEga(pc)) {
		pcEgaLoaded(pc);
	} else if (pcHasHerc(pc)) {
		pcHercLoaded(pc);
	} else {
		pcCgaLoaded(pc);
	}
	pcSpeakerLoaded(pc);
	pcSoundLoaded(pc);
	pcGusLoaded(pc);
	pcMpuLoaded(pc);
	pcVoodooLoaded(pc);
	struct PcJoystick* const j = &m->joystick;
	j->there = j->there != 0;
	j->asked = j->asked != 0;
	j->buttons &= 3;
	j->fired = j->fired <= m->clock ? j->fired : m->clock;
	memset(j->reserved, 0, sizeof(j->reserved));
	m->timed = m->clock / PC_TIMER_CLOCK;
	if (m->busFree && (m->busFree <= m->clock || m->busFree - m->clock > 1000)) {
		m->busFree = 0;
	}
	k->count = k->count <= sizeof(k->codes) ? k->count : 0;
	k->full = k->full != 0;
	k->held = k->held != 0;
	k->heldAt = k->heldAt <= m->clock ? k->heldAt : m->clock;
	if (k->due && (!k->count || k->due > m->clock + SELF_TEST_TIME)) {
		k->due = 0;
	}
	k->key = k->key <= 0x58 ? k->key : 0;
	if (!k->key || k->repeat > m->clock + REPEAT_FIRST || k->repeat + REPEAT_NEXT < m->clock) {
		k->key = 0;
		k->repeat = 0;
	}
	k->down[0] &= 0xfe;
	k->down[10] &= 0x7f;
	// (The PC's page registers have four bits, the PC AT's eight)
	for (int n = 0; m->processor == PC_8088 && n < 4; n++) {
		m->pages[n] &= 15;
	}
	m->nmiOn = m->nmiOn != 0;
	m->gate.a20 = m->processor != PC_8088 && m->gate.a20;
	m->gate.reset = m->gate.reset != 0;
}
