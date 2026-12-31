/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98's board: the processor, its memory with what can be put in the places of it, two interrupt controllers, the timer, the DMA
// controller, the keyboard's serial chip, the calendar and the system's ports.

#include "pc98.h"
#include "over.h"

#include <string.h>

enum {
	FRACTIONS = 1000,                // of the display's clock, that the processor's are counted in
	TIMER_UP = 12288, TIMER_DOWN = 105263,   // the timer's 2.4576 MHz to the display's 21.0526
	CODE_TIME = 12100,               // eleven bits at 19,200 a second
	SLOW = 4,                        // the bus's own clocks for a port or the display's memory
	WAIT_TIME = 13,                  // a write to port 5Fh: 0.6 us and a little, whatever the processor
	PORT_LEAST = 2,                  // what a port takes besides waiting for the bus
	WATCHED = 64,                    // reads the cache is followed for after port 43Dh was looked at
	SELF_TEST = 210526,              // how long after its reset the keyboard has nothing to say
};
// Its clock in those fractions, how many of them to one of the bus's, and what it says it is
static struct { uint16_t clock; uint8_t times, model; uint16_t is; } const kinds[PC98_PROCESSORS] = {
	[PC98_80386] = { 1071, 2, X86_386, 0x0308 },
	[PC98_80486] = { 635, 3, X86_486, 0x0404 },
	[PC98_80486DX2] = { 318, 6, X86_486, 0x0432 },
};

static struct X86 cpu;
static struct Pc98* on;
static uint64_t now, due, ending;
static uint32_t fraction, clocksTo, lines, slow;
static uint64_t clocksInverse;         // of clocksTo
static uint32_t lowTop, highTop;     // up to where the memory is plain, below 640 KB and from 1 MB on
static struct Pc98* coded;           // whose memory it is compiled from
static uint32_t codedTop;            // and what lowTop was then
static unsigned codedRoms, there;    // and the ROMs, and which are there now

static void codeWritten(uint32_t at, uint32_t n);
static inline void wrote(uint32_t at, uint32_t n) {
	if (__builtin_expect(on->code && (on->code[at >> 12] | on->code[(at + n - 1) >> 12]), 0)) {
		codeWritten(at, n);
	}
}

static void catchUp(void);
static uint8_t in(uint16_t port);
static void out(uint16_t port, uint8_t data);
static uint8_t acknowledge(void);
static void resetProcessor(void);
static void gates(void);

static inline void spend(unsigned clocks) {
	fraction += clocks * clocksTo;
	now += fraction / FRACTIONS;
	fraction %= FRACTIONS;
	if (__builtin_expect(now >= due, 0)) {
		catchUp();
	}
}

static inline bool isRam(uint32_t at) { return at < lowTop - 3 || (at >= 1 << 20 && at < highTop); }

// Where an address of the first megabyte has RAM: UINT32_MAX where it doesn't
static uint32_t ramAt(uint32_t at, bool writes) {
	struct Pc98State const* const m = &on->m;
	if (at >= 1 << 20) {
		return at < on->ramSize ? at : UINT32_MAX;
	}
	if (at < 0x80000) {
		return at;
	}
	if (at < PC98_TEXT) {
		uint32_t const to = (uint32_t) (m->windows[0] & 0xfe) << 16 | (at & 0x1ffff);
		return to >= 0x80000 && to < on->ramSize ? to : UINT32_MAX;
	}
	if (m->expanded && at >= 0xb0000 && at < 0xc0000) {
		return at;
	}
	if (at < 0xc0000) {
		uint32_t const to = (uint32_t) (m->windows[1] & 0xfe) << 16 | (at & 0x1ffff);
		return to >= 1 << 20 && to < on->ramSize ? to : UINT32_MAX;
	}
	if (at - PC98_DISK_WORK < PC98_DISK_WORK_SIZE && (on->hard || on->cd) && m->bank == 1) {
		return at;
	}
	(void) writes;
	return at >= PC98_BIOS && m->shadow & 2 && !(m->itf && at >= PC98_ITF) ? at : UINT32_MAX;
}

// The display is as far as anything in its memory needs
static inline void videoSeen(void) {
	if (now >= on->quiet) {
		pc98VideoRun(on, now);
	}
}
// What is read at an address of the ROMs, and at one of code outside the plain RAM: a ROM's or that of the RAM over it
static uint8_t const* romAt(uint32_t at) {
	if (at >= 1 << 20 || at < PC98_DISK) {
		return NULL;
	}
	if (at >= PC98_ITF && on->m.itf) {
		return on->roms->itf + (at - PC98_ITF);
	}
	if (at >= PC98_BIOS) {
		return on->m.shadow & 2 ? NULL : on->roms->bios + (at - PC98_BIOS);
	}
	return at - PC98_DISK < PC98_DISK_SIZE && on->roms->hasDisk && on->m.bank == 1 && ramAt(at, false) == UINT32_MAX ? on->roms->disk + (at - PC98_DISK) : NULL;
}
static uint8_t const* codeAt(uint32_t at) {
	uint8_t const* const rom = romAt(at);
	return rom || at < PC98_BIOS || at >= 1 << 20 ? rom : on->ram + at;
}
// Which of them are there, a bit for each, and those of the disk's
enum { DISK_THERE = 4 };
static unsigned romsNow(const struct Pc98State* m) { return (m->itf ? 1 : 0) | (m->shadow & 2) | (m->bank == 1 ? DISK_THERE : 0); }

static uint8_t slowRead(uint32_t at) {
	uint32_t const ram = ramAt(at, false);
	if (ram != UINT32_MAX) {
		return on->ram[ram];
	}
	if (at >= 1 << 20) {
		return 0xff;
	}
	if (pc98IsVideo(at)) {
		spend(slow);
		videoSeen();
		return pc98VideoRead(on, at);
	}
	if (at >= PC98_DISK) {
		spend(slow);
	}
	uint8_t const* const rom = romAt(at);
	return rom ? *rom : 0xff;
}
static void slowWrite(uint32_t at, uint8_t data) {
	uint32_t const ram = ramAt(at, true);
	if (ram != UINT32_MAX) {
		on->ram[ram] = data;
		wrote(ram, 1);
	} else if (at < 1 << 20 && pc98IsVideo(at)) {
		spend(slow);
		videoSeen();
		pc98VideoWrite(on, at, data);
	}
}
// (Everything there was in it before it was watched is taken to be gone)
static void cacheRead(uint32_t at) {
	struct Pc98Cache* const c = &on->m.cache;
	uint32_t* const set = c->tags[at >> 4 & 127];
	uint32_t const tag = (at & ~15u) | 1;
	unsigned way = 0;
	while (way < 4 && set[way] != tag) {
		way++;
	}
	c->missed = way == 4;
	if (way < 4 || !(cpu.cr0 & X86_CD)) {
		memmove(set + 1, set, (way < 3 ? way : 3) * sizeof(*set));
		set[0] = tag;
	}
	if (!--c->watched) {
		gates();
	}
}
// (Twice the width of the planes' way to the processor)
static inline bool isDeep(uint32_t at) {
	if (__builtin_expect(!on->m.video.deep, 1)) {
		return false;
	}
	if (at - 0xa8000 < 0x10000) {
		// (Unless there is RAM, by ramAt's rules for here)
		uint32_t const to = (uint32_t) (on->m.windows[1] & 0xfe) << 16 | (at & 0x1ffff);
		return !(on->m.expanded && at >= 0xb0000) && !(to >= 1 << 20 && to < on->ramSize);
	}
	return at - 0xe0000 < PC98_PLANE || (at >= 0xf00000 && at >= on->ramSize && pc98DeepAt(on, at) != UINT32_MAX);
}
static bool isEgc(uint32_t at) { return at >= 0xa8000 && pc98IsVideo(at) && at < 0xf0000 && pc98EgcOn(on) && ramAt(at, false) == UINT32_MAX; }
static inline uint32_t memoryRead(uint32_t at, unsigned n) {
	uint32_t const place = at & lines;
	uint32_t data = 0;
	if (__builtin_expect(isRam(place), 1)) {
		memcpy(&data, on->ram + place, n);
		return data;
	}
	if (on->m.cache.watched && ramAt(place, false) != UINT32_MAX) {
		cacheRead(place);
	}
	if (__builtin_expect(isDeep(place), 0)) {
		spend(slow);
		for (unsigned i = 0; i < n; i++) {
			data |= (uint32_t) pc98DeepRead(on, place + i) << 8 * i;
		}
		return data;
	}
	if (__builtin_expect(isEgc(place), 0)) {
		for (unsigned i = 0, each; i < n; i += each) {
			each = !((at + i) & 1) && n - i >= 2 ? 2 : 1;
			spend(slow);
			videoSeen();
			data |= (uint32_t) pc98EgcRead(on, at + i, 8 * each) << 8 * i;
		}
		return data;
	}
	for (unsigned i = 0; i < n; i++) {
		data |= (uint32_t) slowRead((at + i) & lines) << 8 * i;
	}
	return data;
}
// Code out of a ROM is fetched ahead, while the processor does other things. What it reads there by itself it waits for
static inline uint32_t fetch(uint32_t at, unsigned n) {
	uint32_t data = 0;
	if (__builtin_expect(isRam(at & lines), 1)) {
		memcpy(&data, on->ram + (at & lines), n);
		return data;
	}
	for (unsigned i = 0; i < n; i++) {
		uint8_t const* const rom = romAt((at + i) & lines);
		data |= (rom ? *rom : memoryRead(at + i, 1)) << 8 * i;
	}
	return data;
}
static inline void memoryWrite(uint32_t at, unsigned n, uint32_t data) {
	uint32_t const place = at & lines;
	if (__builtin_expect(isRam(place), 1)) {
		memcpy(on->ram + place, &data, n);
		wrote(place, n);
		return;
	}
	if (__builtin_expect(isDeep(place), 0)) {
		spend(slow);
		videoSeen();
		for (unsigned i = 0; i < n; i++) {
			pc98DeepWrite(on, place + i, (uint8_t) (data >> 8 * i));
		}
		return;
	}
	if (__builtin_expect(isEgc(place), 0)) {
		for (unsigned i = 0, each; i < n; i += each) {
			each = !((at + i) & 1) && n - i >= 2 ? 2 : 1;
			spend(slow);
			videoSeen();
			pc98EgcWrite(on, at + i, (uint16_t) (data >> 8 * i), 8 * each);
		}
		return;
	}
	for (unsigned i = 0; i < n; i++) {
		slowWrite((at + i) & lines, (uint8_t) (data >> 8 * i));
	}
}
// The later machines' counter, 307,200 a second from the reset on: its lower 16 bits at 5Ch and its upper ones at 5Eh
static uint32_t stamp(void) { return (uint32_t) (arqScale(now, TIMER_UP, TIMER_DOWN) >> 3) & 0xffffff; }
// The bus and the timer have one clock, so an access to a port ends with one of the timer's. How they stand to each other is in no document:
// this is from the self-test of a 486's, which writes a count, latches it at once and wants it back as it was, so that just one of the timer's
// clocks has to be in between each time. It is so at 66 MHz; at 33 and with the 80386 the instructions alone take longer than that here
static void portTime(void) {
	uint64_t const next = arqScale(now + PORT_LEAST, TIMER_UP, TIMER_DOWN) + 1;
	now = arqScaleUp(next, TIMER_DOWN, TIMER_UP);
	fraction = 0;
	spend(0);
}
static uint32_t ins(uint16_t port, unsigned n) {
	uint32_t data = 0;
	if (n == 2 && (port & ~2u) == 0x5c) {
		portTime();                  // (a word of it is of one moment)
		return stamp() >> (port & 2 ? 8 : 0) & 0xffff;
	}
	if (port == 0x640 && n == 2) {
		uint16_t word;
		portTime();
		catchUp();
		pc98IdeIn(on, port, n, now, &word);
		catchUp();
		return word;
	}
	for (unsigned i = 0; i < n; i++) {
		portTime();
		data |= (uint32_t) in((uint16_t) (port + i)) << 8 * i;
	}
	return data;
}
static void outs(uint16_t port, unsigned n, uint32_t data) {
	if (port == 0x640 && n == 2) {
		portTime();
		catchUp();
		pc98IdeOut(on, port, now, (uint16_t) data);
		catchUp();
		return;
	}
	for (unsigned i = 0; i < n; i++) {
		portTime();
		out((uint16_t) (port + i), (uint8_t) (data >> 8 * i));
	}
}
// Halted, nothing happens before the next thing due
static void doze(void) {
	// (By what the ROMs do with it: the BIOS turns the speed over before it starts the self-test again, and that turns it back, halts with the
	// interrupts off and has nothing after it. So the processor starts again with another speed once it has halted)
	if (cpu.shut || (on->m.turned && !(cpu.flags & X86_IF))) {
		on->m.turned = 0;
		resetProcessor();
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

#define x86 cpu
#define X86P_FETCH(at, n) fetch(at, n)
#define X86P_READ8(at) memoryRead(at, 1)
#define X86P_READ16(at) memoryRead(at, 2)
#define X86P_READ32(at) memoryRead(at, 4)
#define X86P_WRITE8(at, data) memoryWrite(at, 1, data)
#define X86P_WRITE16(at, data) memoryWrite(at, 2, data)
#define X86P_WRITE32(at, data) memoryWrite(at, 4, data)
#define X86P_IN8(port) ((uint8_t) ins(port, 1))
#define X86P_IN16(port) ((uint16_t) ins(port, 2))
#define X86P_IN32(port) ins(port, 4)
#define X86P_OUT8(port, data) outs(port, 1, data)
#define X86P_OUT16(port, data) outs(port, 2, data)
#define X86P_OUT32(port, data) outs(port, 4, data)
#define X86P_SPEND(clocks) spend(clocks)
#define X86P_DOZE() doze()
#define X86P_MORE (now < ending)
#define X86P_ACKNOWLEDGE() acknowledge()
#define X86P_ERROR() 0x16
#define X86P_TIME() arqOverBy(now * FRACTIONS + fraction, clocksTo, clocksInverse)
#include "x86p.inc"
#include "x86e.inc"

// --- What the recompiler asks of the board

// The 256 colours' two windows for a write in a block, and all of them in one piece at the two places that is: where they are, NULL when they aren't, and how much has to be left for the display not
// to have come to its next line. All of it changes only where the time does as well, after which this is asked again
static uint8_t* quickTo[4];
static int32_t quickLeast;
static uint64_t quickEnd;               // what comes next, until when
static bool quickKnown;                 // (worked out by the first write that asks: most times none does)
static __attribute__((noinline)) void quicken(void) {
	uint64_t const end = quickEnd;
	quickKnown = true;
	uint64_t const least = on->quiet < end ? arqOverBy((end - on->quiet) * FRACTIONS + clocksTo - 1, clocksTo, clocksInverse) : 0;
	quickLeast = least < INT32_MAX ? (int32_t) least : INT32_MAX;
	for (unsigned n = 0; n < 2; n++) {
		uint32_t const at = 0xa8000 + n * 0x8000;
		quickTo[n] = isDeep(at) ? on->deep + pc98DeepAt(on, at) : NULL;
		uint32_t const flat = n ? 0xfff00000 : 0xf00000;
		quickTo[2 + n] = lines & 1 << 20 && isDeep(flat) ? on->deep + pc98DeepAt(on, flat) : NULL;
	}
}
static inline bool quickly(uint32_t at, unsigned n, uint32_t data, int32_t left, int32_t rest) {
	uint32_t const place = at - 0xa8000, high = at >> 19;
	unsigned const window = high == 0xf00000 >> 19 ? 2 : high == 0xfff00000 >> 19 ? 3 : place < 0x10000 ? place >> 15 : 4;
	if (window > 3) {
		return false;
	}
	if (!quickKnown) {
		quicken();
	}
	left -= (int32_t) slow;
	if ((at & 0x7fff) + n > 0x8000 || left <= rest || left < quickLeast || !quickTo[window]) {
		return false;
	}
	uint8_t* const to = quickTo[window] + (window < 2 ? at & 0x7fff : at & 0x7ffff);
	if (n == 1) {
		*to = (uint8_t) data;
	} else if (n == 2) {
		memcpy(to, &data, 2);
	} else {
		memcpy(to, &data, 4);
	}
	return true;
}
// The clocks to go before anything is due
static inline int32_t clocksLeft(void) {
	uint64_t const end = due < ending ? due : ending;
	quickEnd = end;
	quickKnown = false;
	return end > now ? (int32_t) arqOverBy((uint32_t) (end - now < 1 << 20 ? end - now : 1 << 20) * FRACTIONS - 1 - fraction, clocksTo, clocksInverse) : 0;
}
// Those that do nothing to the processor but its interrupt line: not those that start it again, turn an address line off or put other
// memory or another ROM in a place
static inline bool portIsPlain(unsigned port) { return port < 0x50 || (port > 0x53 && port < 0xf0) || port - 0x188 < 8 || (port & ~6u) == 0x7fd9 || (port & ~15u) == 0xa460; }
// A write to the display's memory while a block runs, before the display's next line ends: only the clocks it takes are to be known
static unsigned writeSoon(uint32_t at, unsigned n, uint32_t data, int32_t left, int32_t rest) {
	at &= lines;
	uint64_t const end = due < ending ? due : ending;
	// (What is left is rounded down, so the time is no later than this makes it)
	if (at < PC98_TEXT) {
		return 0;
	}
	bool const deep = isDeep(at);
	unsigned const took = deep ? slow : n * slow;
	left -= (int32_t) took;
	if (left <= rest || (on->quiet < end && (uint64_t) left * clocksTo < (end - on->quiet) * FRACTIONS)) {
		return 0;
	}
	if (deep) {
		uint32_t const place = pc98DeepAt(on, at);
		if (place == UINT32_MAX || (at & 0x7fff) + n > 0x8000) {
			return 0;
		}
		memcpy(on->deep + place, &data, n);
		return took;
	}
	if (at >= 1 << 20 || !pc98IsVideo(at) || !pc98IsVideo(at + n - 1) || (at < 0xc0000 && at + n > 0xc0000) || ramAt(at, true) != UINT32_MAX || isEgc(at) || isEgc(at + n - 1)) {
		return 0;
	}
	for (unsigned i = 0; i < n; i++) {
		pc98VideoWrite(on, at + i, (uint8_t) (data >> 8 * i));
	}
	return took;
}
// And many of them in a row, as many as come before anything is due
static uint32_t writeMany(uint32_t at, const uint8_t* from, uint32_t data, unsigned n, uint32_t count, unsigned clocks) {
	uint64_t const next = due < ending ? due : ending, end = on->quiet < next ? on->quiet : next;
	at &= lines;
	if (end <= now + 1 || at < 0xa8000 || !isDeep(at) || pc98DeepAt(on, at) == UINT32_MAX) {
		return 0;
	}
	uint64_t const each = (uint64_t) (slow + clocks) * clocksTo, room = arqOverAny((end - now - 1) * FRACTIONS, each);
	uint32_t const fits = (0x8000 - (at & 0x7fff)) / n;
	count = room < count ? (uint32_t) room : count;
	count = fits < count ? fits : count;
	uint8_t* const to = on->deep + pc98DeepAt(on, at);
	if (from) {
		memcpy(to, from, count * n);
	} else {
		for (uint32_t i = 0; i < count; i++) {
			memcpy(to + i * n, &data, n);
		}
	}
	uint64_t const all = fraction + count * each;
	uint64_t const whole = arqOver(all, FRACTIONS);
	now += whole;
	fraction = (uint32_t) (all - whole * FRACTIONS);
	return count;
}
#define X86J_STORE(at, n, data, left, rest) writeSoon(at, n, data, left, rest)
#define X86J_QUICK(at, n, data, left, rest) quickly(at, n, data, left, rest)
#define X86J_QUICK_CLOCKS ((int32_t) slow)
#define X86J_STORES(at, from, data, n, count, clocks) writeMany(at, from, data, n, count, clocks)
#define X86J_RAM on->ram
#define X86J_RAM_SIZE on->ramSize
#define X86J_IS_RAM(at) isRam(at)
#define X86J_CODE(at) codeAt(at)
#define X86J_LINES lines
#define X86J_LEFT() clocksLeft()
#define X86J_SLACK ((int32_t) (4 * slow + 1))
#define X86J_TOUCHED(page) ((void) (page))
#define X86J_PORT(port, write) portIsPlain(port)
#include "x86j.inc"
#undef x86

static void codeWritten(uint32_t at, uint32_t n) { x86jWritten(at, n); }
void pc98BoardWrote(struct Pc98* pc, uint32_t at, uint32_t n) {
	if (coded == pc && pc->code) {
		x86jWritten(at, n);
	}
}
void pc98BoardForget(struct Pc98* pc) {
	if (coded == pc) {
		x86jForget();
	}
}
void pc98BoardEnd(struct Pc98* pc) {
	if (coded == pc) {
		x86jEnd();
		pc->code = NULL;
		coded = NULL;
	}
}
static bool compiles(struct Pc98* pc) {
	if (pc->interpreted) {
		return false;
	}
	if (coded != pc) {
		if (coded) {
			pc98BoardEnd(coded);
		}
		coded = pc;
		codedTop = lowTop;
		codedRoms = there;
	}
	bool const yes = x86jReady();
	pc->code = x86jPages();
	if (yes && codedTop != lowTop) {
		x86jRemap(0x80000, PC98_LOW_RAM - 0x80000);
		codedTop = lowTop;
	}
	if (yes && codedRoms != there) {
		if ((codedRoms ^ there) & DISK_THERE) {
			x86jRemap(PC98_DISK, PC98_DISK_SIZE);
		}
		if ((codedRoms ^ there) & ~(unsigned) DISK_THERE) {
			x86jRemap(PC98_BIOS, (1 << 20) - PC98_BIOS);
		}
		codedRoms = there;
	}
	return yes;
}

static void gates(void) {
	struct Pc98State const* const m = &on->m;
	uint32_t const was = lowTop;
	unsigned const were = there;
	there = romsNow(m);
	lines = 0xffffffff & ~(m->a20 ? 0u : 1u << 20);
	lowTop = m->cache.watched ? 3 : (m->windows[0] & 0xfe) == 8 ? PC98_LOW_RAM : 0x80000;
	highTop = m->cache.watched ? 0 : on->ramSize - 3;
	if (lowTop != was || there != were) {
		ending = now;                // (for pc98BoardRun to see how to go on)
	}
}
// (What ROM is at the end stays: the BIOS starts the processor again to change its mode, and finds itself there by port 35h's bit 7)
static void resetProcessor(void) {
	struct Pc98State* const m = &on->m;
	x86ePower((enum X86Model) kinds[m->processor].model);
	cpu.r[X86_DX] = kinds[m->processor].is;
	cpu.cr0 = X86_ET;
	cpu.base[X86_CS] = 0xf0000;      // (the ROM is only at the end of the first megabyte)
	cpu.irq = i8259Output(&m->pics[0]);
	m->a20 = 0;
	gates();
}

// --- Interrupts

static void interrupts(struct Pc98State* m) {
	i8259Line(&m->pics[0], 0, m->pit.counters[0].out);
	i8259Line(&m->pics[0], 1, m->keyboard.full);
	i8259Line(&m->pics[0], 2, m->video.waiting);
	i8259Line(&m->pics[1], 1, pc98IdeInterrupt(on));
	i8259Line(&m->pics[1], 2, pc98FloppyInterrupt(on, false));
	i8259Line(&m->pics[1], 3, pc98FloppyInterrupt(on, true));
	i8259Line(&m->pics[1], 4, pc98SoundInterrupt(on));
	i8259Line(&m->pics[1], 5, m->mouse.asking);
	i8259Line(&m->pics[0], 7, i8259Output(&m->pics[1]));
	cpu.irq = i8259Output(&m->pics[0]);
}
static uint8_t acknowledge(void) {
	struct Pc98State* const m = &on->m;
	catchUp();
	unsigned const level = i8259Acknowledge(&m->pics[0]);
	uint8_t vector = i8259Vector(&m->pics[0], level);
	if (level == 7 && m->pics[0].isr & 0x80 && m->pics[0].icw3 & 0x80) {
		unsigned const second = i8259Acknowledge(&m->pics[1]);
		vector = i8259Vector(&m->pics[1], second);
		m->mouse.asking &= second != 5;
	}
	interrupts(m);
	return vector;
}

// --- The keyboard: codes one after the other, each when the last has been read

static void keyboardRun(struct Pc98State* m) {
	struct Pc98Keyboard* const k = &m->keyboard;
	if (k->due && now >= k->due) {
		k->due = 0;
		k->latch = k->codes[0];
		k->full = 1;
		memmove(k->codes, k->codes + 1, --k->count);
	}
	if (!k->due && !k->full && k->count && !(k->command & 0x20)) {
		k->due = now + CODE_TIME;
	}
}
static void keyboardSay(struct Pc98Keyboard* k, uint8_t code) {
	if (k->count < sizeof(k->codes)) {
		k->codes[k->count++] = code;
	}
}
static void keyboardTold(struct Pc98Keyboard* k, uint8_t data) {
	if (k->parameter) {
		k->parameter = 0;
		keyboardSay(k, 0xfa);
		return;
	}
	switch (data) {
	case 0x95: case 0x9c: case 0x9d:
		k->parameter = data;
		keyboardSay(k, 0xfa);
		break;
	case 0x9f:
		keyboardSay(k, 0xfa);
		keyboardSay(k, 0xa0);
		keyboardSay(k, 0x80);
		break;
	default: keyboardSay(k, 0xfc); break;
	}
}

// --- The calendar: a command at the strobe's rise, a bit at the clock's

static uint8_t bcd(unsigned n) { return (uint8_t) (n / 10 << 4 | n % 10); }
static uint64_t calendarNow(const struct Pc98Calendar* c) {
	static uint8_t const lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	uint64_t const seconds = c->base + now / PC98_CLOCK_RATE;
	unsigned days = (unsigned) (seconds / 86400), year = 80, month = 0;
	unsigned const weekday = (days + 2) % 7, time = (unsigned) (seconds % 86400);   // (1980 began on a Tuesday)
	for (; days >= (year % 4 ? 365u : 366u); year++) {
		days -= year % 4 ? 365 : 366;
	}
	for (; days >= lengths[month] + (month == 1 && year % 4 == 0 ? 1u : 0u); month++) {
		days -= lengths[month] + (month == 1 && year % 4 == 0 ? 1u : 0u);
	}
	return (uint64_t) bcd(year % 100) << 40 | (uint64_t) ((month + 1) << 4 | weekday) << 32 | (uint64_t) bcd(days + 1) << 24 |
		(uint64_t) bcd(time / 3600) << 16 | (uint64_t) bcd(time / 60 % 60) << 8 | bcd(time % 60);
}
static void calendarOut(struct Pc98Calendar* c, uint8_t data) {
	uint8_t const up = data & ~c->port;
	c->port = data;
	if (up & 8) {
		unsigned const command = (data & 7) == 7 ? c->extended & 15 : data & 7;
		if (command == 3) {
			c->shift = calendarNow(c);
		}
		c->mode = (uint8_t) command;
	}
	if (up & 16) {
		c->extended = (uint8_t) (c->extended >> 1 | (data & 32 ? 8 : 0));
		if (c->mode == 1) {
			c->shift = c->shift >> 1 | (uint64_t) (data >> 5 & 1) << 47;
		}
	}
}

// --- The ports

// (Port 35h's bit 3 is 1 for a silent buzzer. Faster than it could be heard, it would only take time)
static bool buzzes(const struct Pc98State* m) { return !(i8255Output(&m->system, 2) & 8) && m->pit.counters[1].reload > 60; }

static void catchUp(void) {
	struct Pc98State* const m = &on->m;
	uint64_t const timed = arqScale(now, TIMER_UP, TIMER_DOWN);
	for (unsigned n = 0; n < 3; n++) {
		i8253Run(&m->pit, n, (uint32_t) (timed - m->timed));
	}
	m->timed = timed;
	pc98SoundRun(on, now);
	pc98SoundBuzzer(on, buzzes(m) && m->pit.counters[1].out);
	pc98VideoRun(on, now);
	keyboardRun(m);
	pc98MouseRun(on, now);
	pc98FloppyRun(on, now);
	pc98IdeRun(on, now);
	interrupts(m);
	uint32_t next = i8253Next(&m->pit, 0);
	if (buzzes(m)) {
		uint32_t const edge = i8253Next(&m->pit, 1);
		next = edge < next ? edge : next;
	}
	due = next == UINT32_MAX ? UINT64_MAX : arqScaleUp(timed + next, TIMER_DOWN, TIMER_UP);
	uint64_t const line = pc98VideoNext(on);
	due = line < due ? line : due;
#ifdef EVERY_LINE
	due = on->quiet > now && on->quiet < due ? on->quiet : due;
#endif
	uint64_t const sound = pc98SoundNext(on);
	due = sound < due ? sound : due;
	uint64_t const disk = pc98FloppyNext(on);
	due = disk < due ? disk : due;
	uint64_t const hard = pc98IdeNext(on);
	due = hard < due ? hard : due;
	uint64_t const mouse = pc98MouseNext(on);
	due = mouse < due ? mouse : due;
	due = m->keyboard.due && m->keyboard.due < due ? m->keyboard.due : due;
}

enum { HIGH_RESOLUTION = 8 };        // the display's switch, at port 33h

// Port 31h: the switches that were real ones once, from those the setup keeps at 851Eh and 871Eh
static uint8_t switches(void) {
	uint8_t const* const s = on->switches[0];
	return (uint8_t) ((s[1] & 0xef) | (s[3] & 0x20) >> 1);
}
static bool isSwitch(uint16_t port) { return (port & 0xff) == 0x1e && port >= 0x841e && port <= 0x8f1e; }

static uint8_t inNow(uint16_t port) {
	struct Pc98State* const m = &on->m;
	uint8_t data;
	uint16_t word;
	if (pc98IdeIn(on, port, 1, now, &word)) {
		return (uint8_t) word;
	}
	if (pc98VideoIn(on, port, &data) || pc98FloppyIn(on, port, &data) || pc98SoundIn(on, port, now, &data) || pc98MouseIn(on, port, &data)) {
		return data;
	}
	if (port < 0x20 && port & 1) {
		return i8237Read(&m->dma, port >> 1);
	}
	if (isSwitch(port)) {
		return on->switches[m->back][(port >> 8) - 0x84];
	}
	switch (port) {
	case 0x00: case 0x02: return i8259Read(&m->pics[0], port >> 1);
	case 0x08: case 0x0a: return i8259Read(&m->pics[1], port >> 1 & 1);
	case 0x30: return 0xff;
	case 0x32: return 0x05;          // (the serial port's chip: nothing comes, and what is sent is gone)
	case 0x31: return i8255Read(&m->system, 0, switches());
	case 0x33: return i8255Read(&m->system, 1, (uint8_t) (0xe0 | HIGH_RESOLUTION | (m->calendar.shift & 1)));
	case 0x35: return i8255Read(&m->system, 2, 0xff);
	case 0x40: return i8255Read(&m->printer, 0, 0xff);
	case 0x42: return i8255Read(&m->printer, 1, 0x94);   // (of the later kind, with a 10 MHz bus, no plasma display, the extended graphics, a printer that isn't busy)
	case 0x44: return i8255Read(&m->printer, 2, 0xff);
	case 0x41:
		m->keyboard.full = 0;
		return m->keyboard.latch;
	case 0x43: return (uint8_t) (0x85 | m->keyboard.full << 1);
	case 0x5c: case 0x5d: return (uint8_t) (stamp() >> (port & 1 ? 8 : 0));
	case 0x5e: case 0x5f: return (uint8_t) (stamp() >> (port & 1 ? 16 : 8));
	case 0x71: case 0x73: case 0x75: case 0x3fd9: case 0x3fdb: case 0x3fdd: return i8253Read(&m->pit, (port >> 1) & 3);
	case 0xf0: return on->hard ? 0xd5 : 0xf5;   // (whether there's a disk inside, the normal refresh, not the V30)
	case 0xf2: return (uint8_t) (0xfe | !m->a20);
	case 0xf6: return (uint8_t) (0xfc | m->nmiOn << 1 | !m->a20);
	case 0x435: return on->hard ? 0xfd : 0xff;
	case 0x439: return m->control;
	case 0x43d:                      // (the notes have bit 2 the other way round; the self-test wants it clear for what is in the cache.
		// Bit 1 is the ROM's: another machine's self-test reads the port, changes bit 4 and writes it back, and goes on in its own ROM)
		if (m->processor < PC98_80486) {
			return (uint8_t) (0xfd | !m->itf << 1);
		}
		m->cache.watched = WATCHED;
		gates();
		return (uint8_t) (0xf9 | m->cache.missed << 2 | !m->itf << 1);
	case 0x63c: return (uint8_t) (0xfc | m->bank);
	case 0x534: return (uint8_t) (0x80 | m->speed);
	default: return 0xff;
	}
}
static uint8_t in(uint16_t port) {
	// (What programs ask most is of one chip, that has nothing due yet and isn't changed by it: the others needn't be there)
	bool const display = port == 0x60 || port == 0xa0;
	if ((display || port == 0x188 || port == 0x18a) && !on->trace) {
		if (display) {
			pc98VideoRun(on, now);
		} else {
			pc98SoundRun(on, now);
		}
		return inNow(port);
	}
	catchUp();
	uint8_t const data = inNow(port);
	if (__builtin_expect(on->trace != NULL, 0)) {
		on->trace(false, port, data);
	}
	catchUp();
	return data;
}

static void out(uint16_t port, uint8_t data) {
	struct Pc98State* const m = &on->m;
	if (port == 0x5f && !on->trace) {
		now += WAIT_TIME;
		if (now >= due) {
			catchUp();
		}
		return;
	}
	catchUp();
	if (__builtin_expect(on->trace != NULL, 0)) {
		on->trace(true, port, data);
	}
	if (pc98IdeOut(on, port, now, data) || pc98VideoOut(on, port, data) || pc98FloppyOut(on, port, data) || pc98SoundOut(on, port, now, data) || pc98MouseOut(on, port, data)) {
		catchUp();
		return;
	}
	if (port < 0x20 && port & 1) {
		i8237Write(&m->dma, port >> 1, data);
		return;
	}
	if (isSwitch(port)) {
		on->switches[m->back][(port >> 8) - 0x84] = data;
		return;
	}
	switch (port) {
	case 0x00: case 0x02: i8259Write(&m->pics[0], port >> 1, data); break;
	case 0x08: case 0x0a: i8259Write(&m->pics[1], port >> 1 & 1, data); break;
	case 0x20: calendarOut(&m->calendar, data); break;
	case 0x21: case 0x23: case 0x25: case 0x27: m->banks[((port - 0x21) / 2 + 1) & 3] = data; break;
	case 0x29: m->bankModes[data & 3] = data >> 2 & 3; break;
	case 0x31: case 0x33: case 0x35: case 0x37: i8255Write(&m->system, (port - 0x31) >> 1, data); break;
	case 0x40: case 0x42: case 0x44: case 0x46: i8255Write(&m->printer, (port - 0x40) >> 1, data); break;
	case 0x41: keyboardTold(&m->keyboard, data); break;
	case 0x43:
		// (After a reset comes the mode, and then commands)
		if (!m->keyboard.set) {
			m->keyboard.set = 1;
		} else if (data & 0x40) {
			m->keyboard.set = 0;
			m->keyboard.full = 0;
		} else {
			m->keyboard.command = data;
		}
		break;
	case 0x50: m->nmiOn = 0; break;
	case 0x52: m->nmiOn = 1; break;
	case 0x5f:
		now += WAIT_TIME;
		break;
	case 0x71: case 0x73: case 0x75: case 0x77: case 0x3fd9: case 0x3fdb: case 0x3fdd: case 0x3fdf: i8253Write(&m->pit, (port >> 1) & 3, data); break;
	case 0xf0: resetProcessor(); break;
	case 0xf2: m->a20 = 1; break;
	case 0xf6:
		if ((data & 0xfe) == 2) {
			m->a20 = !(data & 1);
		} else if (data == 0xa0 || data == 0xe0) {
			m->back = data >> 6 & 1;
		}
		break;
	case 0x8f1f: m->back = data >> 6 & 1; break;
	case 0x439: m->control = data; break;
	case 0x43d:
		memset(m->cache.tags, 0, sizeof(m->cache.tags));
		m->itf = !(data & 2);        // (0, 10h and 18h are the self-test's; 2, which it writes when it is done, and 12h the BIOS)
		break;
	case 0x43f:
		memset(m->cache.tags, 0, sizeof(m->cache.tags));   // (either of the two empties the cache)
		if ((data & 0xfd) == 0x20) {
			m->expanded = data >> 1 & 1;
		}
		break;
	case 0x461: m->windows[0] = data; break;
	case 0x463: m->windows[1] = data; break;
	case 0x63c: m->bank = data & 3; break;
	case 0x534:
		m->turned |= (m->speed ^ data) & 1;
		m->speed = data & 15;
		break;
	case 0x53d: m->shadow = data; break;
	default: break;
	}
	gates();
	catchUp();
}

const struct X86* pc98Now(void) { return &cpu; }

void pc98BoardPower(struct Pc98* pc) {
	struct Pc98State* const m = &pc->m;
	on = pc;
	now = 0;
	fraction = 0;
	clocksTo = kinds[m->processor].clock;
	clocksInverse = arqInverse(clocksTo);
	i8253Power(&m->pit, true);
	for (unsigned n = 0; n < 3; n++) {
		i8253Gate(&m->pit, n, true);
	}
	i8237Power(&m->dma);
	i8259Power(&m->pics[0]);
	i8259Power(&m->pics[1]);
	i8255Power(&m->system);
	i8255Power(&m->printer);
	pc98MousePower(pc);
	m->itf = 1;
	m->bank = 1;
	m->speed = 12;
	m->windows[0] = 8;
	m->windows[1] = 10;
	m->calendar.base = 5113ull * 86400;   // (the first of 1994)
	resetProcessor();
	m->cpu = cpu;
}

void pc98BoardLoaded(struct Pc98* pc) {
	struct Pc98State* const m = &pc->m;
	if (m->frameEnd > 1ull << 48 || m->frameEnd < PC98_FRAME_CLOCKS) {
		m->frameEnd = PC98_FRAME_CLOCKS;
	}
	if (m->clock >= m->frameEnd || m->frameEnd - m->clock > PC98_FRAME_CLOCKS) {
		m->clock = m->frameEnd - PC98_FRAME_CLOCKS;
	}
	m->processor = m->processor < PC98_PROCESSORS ? m->processor : 0;
	m->fraction %= FRACTIONS;
	m->timed = arqScale(m->clock, TIMER_UP, TIMER_DOWN);
	m->keyboard.count = m->keyboard.count <= sizeof(m->keyboard.codes) ? m->keyboard.count : 0;
	m->keyboard.due = m->keyboard.count && m->keyboard.due <= m->clock + CODE_TIME ? m->keyboard.due : 0;
	m->cache.watched = m->cache.watched <= WATCHED ? m->cache.watched : 0;
	for (unsigned n = 0; n < 4; n++) {
		m->bankModes[n] &= 3;
	}
	i8253Loaded(&m->pit);
	i8237Loaded(&m->dma);
	i8259Loaded(&m->pics[0]);
	i8259Loaded(&m->pics[1]);
	i8255Loaded(&m->system);
	i8255Loaded(&m->printer);
	m->itf = m->itf != 0;
	m->back &= 1;
	m->bank &= 3;
	on = pc;
	cpu = m->cpu;
	x86eLoaded();
	m->cpu = cpu;
}

void pc98BoardRun(struct Pc98* pc, uint64_t until) {
	struct Pc98State* const m = &pc->m;
	on = pc;
	cpu = m->cpu;
	now = m->clock;
	fraction = m->fraction;
	clocksTo = kinds[m->processor].clock;
	clocksInverse = arqInverse(clocksTo);
	slow = SLOW * kinds[m->processor].times;
	gates();
	ending = until;
	catchUp();
	while (now < until) {
		ending = until;
		if (!m->cache.watched && compiles(pc)) {
			x86jRun();
		} else {
			x86eRun();
		}
	}
	catchUp();
	m->cpu = cpu;
	m->clock = now;
	m->fraction = fraction;
}
