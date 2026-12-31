/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Gravis Ultrasound with 1 MB, from Gravis's and Forte's Low Level Toolkit (revision 2.01). Where that says nothing:
//   - A voice in the middle is 3 dB down on both sides, and the places between follow a circle.
//   - A volume is (256 + its lower 8 bits) shifted by its upper 4, and the sum of the voices stops at 16 bits.
//   - A voice's registers can be read by the numbers they are written to, too: there are games that do.
//   - Writing an interrupt's bit and the one that allows it asks for that interrupt.
//   - It starts as ULTRINIT leaves it with what ULTRASND says: DMA 3, and the interrupt the Sound Blaster hasn't.
// Recording never gives anything. What is sent by MIDI goes nowhere but back, if asked. There is no Sound Blaster made of
// software, nor the later cards' mixer.

#include "pc.h"

#include <stdio.h>
#include <string.h>

enum {
	STOPPED = 0x01, STOP = 0x02, WIDE = 0x04, LOOP = 0x08, BOTH_WAYS = 0x10, ASK = 0x20, DOWN = 0x40, PENDING = 0x80,   // a voice's control
	ROLL_OVER = 0x04,                // and its ramp's, besides the same
	RUN = 0x01, DAC = 0x02, ALLOW = 0x04,   // register 4Ch
	DMA_ON = 0x01, DMA_READ = 0x02, DMA_WIDE = 0x04, DMA_16 = 0x40,
	PLACE = 0x1fffffff,
	MEMORY = PC_GUS_SIZE - 1,
	DMA_TIME = 22, DMA_BATCH = 16,   // clocks to a transfer at 650 kHz, and how many are done at once
	MIDI_TIME = 4582,                // ten bits at 31,250 a second
	LATCHES = 0x08, NO_OUT = 0x02, LOOPBACK = 0x20,
};

static uint16_t const pans[16] = { 4096, 4070, 3993, 3866, 3690, 3468, 3202, 2896, 2598, 2276, 1931, 1567, 1189, 799, 401, 0 };
static uint16_t const others[16] = { 0, 457, 911, 1354, 1777, 2179, 2554, 2896, 3166, 3405, 3612, 3784, 3920, 4017, 4076, 4096 };

static inline uint8_t* memory(struct Pc* pc) { return pc->ram + pcGusMemory(pc); }
static inline bool runs(uint8_t control) { return !(control & (STOPPED | STOP)); }

// --- The voices

// 16-bit samples are counted in words, in one of the four 256 KB
static inline uint32_t wideAt(uint32_t at) { return (at & 0xc0000) | (at << 1 & 0x3fffe); }

static inline int32_t sampleAt(const uint8_t* from, uint32_t at, bool wide) {
	if (wide) {
		at = wideAt(at);
		return (int16_t) (from[at] | from[at + 1] << 8);
	}
	return (int8_t) from[at] * 256;
}

static inline void move(struct PcGus* g, struct PcGusVoice* v, uint32_t bit) {
	int32_t const by = v->frequency >> 1;
	int32_t at = (int32_t) v->at + (v->control & DOWN ? -by : by);
	int32_t const past = v->control & DOWN ? (int32_t) v->start - at : at - (int32_t) v->end;
	if (past >= 0) {
		if (v->control & ASK) {
			g->waves |= bit;
		}
		if (v->ramp & ROLL_OVER) {
			// (On it goes)
		} else if (!(v->control & LOOP)) {
			v->control |= STOPPED;
			at = (int32_t) (v->control & DOWN ? v->start : v->end);
		} else if (v->control & BOTH_WAYS) {
			at = v->control & DOWN ? (int32_t) v->start + past : (int32_t) v->end - past;
			v->control ^= DOWN;
		} else {
			at = v->control & DOWN ? (int32_t) v->end - past : (int32_t) v->start + past;
		}
	}
	v->at = (uint32_t) at & PLACE;
}

static inline void rampUp(struct PcGus* g, struct PcGusVoice* v, uint32_t bit) {
	if (g->steps & ((1u << (v->rate >> 6) * 3) - 1)) {
		return;
	}
	int32_t const by = v->rate & 63, low = v->low << 4, high = v->high << 4;
	int32_t volume = (v->volume >> 4) + (v->ramp & DOWN ? -by : by);
	int32_t const past = v->ramp & DOWN ? low - volume : volume - high;
	if (past >= 0) {
		if (v->ramp & ASK) {
			g->ramps |= bit;
		}
		if (!(v->ramp & LOOP)) {
			v->ramp |= STOPPED;
			volume = v->ramp & DOWN ? low : high;
		} else if (v->ramp & BOTH_WAYS) {
			volume = v->ramp & DOWN ? low + past : high - past;
			v->ramp ^= DOWN;
		} else {
			volume = v->ramp & DOWN ? high - past : low + past;
		}
	}
	v->volume = (uint16_t) ((volume < 0 ? 0 : volume > 4095 ? 4095 : volume) << 4);
}

static void step(struct Pc* pc) {
	struct PcGus* const g = &pc->m.gus;
	uint8_t const* const from = memory(pc);
	int32_t left = 0, right = 0;
	for (unsigned n = 0; n < g->active; n++) {
		struct PcGusVoice* const v = &g->voices[n];
		uint32_t const linear = (256u + (v->volume >> 4 & 255)) << (v->volume >> 12) >> 8;
		if (linear > 1) {
			uint32_t const at = v->at >> 9;
			bool const wide = v->control & WIDE;
			int32_t const one = sampleAt(from, at, wide), two = sampleAt(from, (at + 1) & MEMORY, wide);
			int32_t const all = (one + (two - one) * (int32_t) (v->at & 511) / 512) * (int32_t) linear / 65536;
			left += all * pans[v->pan] / 4096;
			right += all * others[v->pan] / 4096;
		}
		if (runs(v->control)) {
			move(g, v, 1u << n);
		}
		if (runs(v->ramp)) {
			rampUp(g, v, 1u << n);
		}
	}
	g->steps++;
	bool const heard = g->reset & DAC && !(g->mix & NO_OUT);
	g->out.level[0] = !heard ? 0 : left > 32767 ? 32767 : left < -32768 ? -32768 : left;
	g->out.level[1] = !heard ? 0 : right > 32767 ? 32767 : right < -32768 ? -32768 : right;
}

// Each voice takes 1.62 us: 44,100 steps a second with 14 of them
static void later(struct PcGus* g) {
	uint32_t const all = g->active * 12500u + g->part;
	g->next += all / 539;
	g->part = (uint16_t) (all % 539);
}

// --- The DMA into its memory, or out of it

static unsigned channel(const struct PcGus* g) {
	static uint8_t const channels[8] = { 0, 1, 3, 5, 6, 7, 0, 0 };
	return channels[g->dmas & 7];
}

static void transfer(struct Pc* pc) {
	struct PcGus* const g = &pc->m.gus;
	uint8_t* const at = memory(pc);
	unsigned const from = channel(g), size = from > 3 ? 2 : 1;
	g->dma += DMA_BATCH * DMA_TIME * (1u + (g->dmaControl >> 3 & 3));
	for (unsigned n = 0; from && n < DMA_BATCH; n++) {
		uint32_t const place = g->dmaAt & MEMORY & ~(size - 1);
		// (Samples that are unsigned become signed: in 16-bit ones it's the higher byte's bit)
		uint8_t const low = !(g->dmaControl & PENDING) || (g->dmaControl & DMA_16 && !(place & 1)) ? 0 : 0x80;
		uint8_t const high = g->dmaControl & PENDING ? 0x80 : 0;
		uint16_t data = (uint16_t) ((at[place] ^ low) | (size > 1 ? at[place + 1] ^ high : 0xff) << 8);
		unsigned const done = pcBoardDma(pc, from, g->dmaControl & DMA_READ, &data);
		if (!done) {
			return;
		}
		if (!(g->dmaControl & DMA_READ)) {
			at[place] = (uint8_t) data ^ low;
			if (size > 1) {
				at[place + 1] = (uint8_t) (data >> 8) ^ high;
			}
			pcTouch(pc, pcGusMemory(pc) + place);
		}
		g->dmaAt = (g->dmaAt + size) & MEMORY;
		if (done == PC_DMA_LAST) {
			g->dmaControl &= (uint8_t) ~DMA_ON;
			g->dma = 0;
			g->dmaDone |= g->dmaControl & ASK ? 1 : 0;
			return;
		}
	}
}

// --- The timers, of 80 and 320 us, and MIDI

static void timerStart(struct PcGus* g, unsigned n) {
	uint32_t const all = (256u - g->counts[n]) * 12600 * (n ? 4 : 1) + g->timerPart[n];
	g->timers[n] += all / 11;
	g->timerPart[n] = (uint8_t) (all % 11);
}

static void timerEnd(struct PcGus* g, unsigned n) {
	if (!(g->running & 0x40 >> n)) {
		g->timerFlags |= (uint8_t) (0x40 >> n);
	}
	g->timerIrqs |= g->timerControl & 4 << n;
	timerStart(g, n);
}

static void midiEnd(struct PcGus* g) {
	g->midi = 0;
	g->midiIrq = 1;
	if (g->mix & LOOPBACK) {
		g->midiData = g->midiSent;
		g->midiFull = 1;
	}
}

static uint8_t midiAsks(const struct PcGus* g) {
	return (uint8_t) ((g->midiControl & 0x60) == 0x20 && g->midiIrq ? 1 : 0) | (g->midiControl & 0x80 && g->midiFull ? 2 : 0);
}

void pcGusTo(struct Pc* pc, uint64_t now) {
	struct PcGus* const g = &pc->m.gus;
	while (g->next && g->next <= now) {
		pcLevelHold(&g->out, &pc->gusHeard, g->next);
		step(pc);
		later(g);
	}
	while (g->dma && g->dma <= now) {
		transfer(pc);
	}
	for (unsigned n = 0; n < 2; n++) {
		while (g->timers[n] && g->timers[n] <= now) {
			timerEnd(g, n);
		}
	}
	if (g->midi && g->midi <= now) {
		midiEnd(g);
	}
}

uint64_t pcGusNext(const struct Pc* pc) {
	struct PcGus const* const g = &pc->m.gus;
	uint64_t next = UINT64_MAX;
	uint64_t const all[4] = { g->dma, g->timers[0], g->timers[1], g->midi };
	for (unsigned n = 0; n < 4; n++) {
		next = all[n] && all[n] < next ? all[n] : next;
	}
	for (unsigned n = 0; g->next && g->next < next && n < g->active; n++) {
		struct PcGusVoice const* const v = &g->voices[n];
		if ((runs(v->control) && v->control & ASK) || (runs(v->ramp) && v->ramp & ASK)) {
			next = g->next;
		}
	}
	return next;
}

// --- The registers

static void reset(struct PcGus* g) {
	memset(g->voices, 0, sizeof(g->voices));
	for (unsigned n = 0; n < PC_GUS_VOICES; n++) {
		g->voices[n].control = g->voices[n].ramp = STOPPED;
		g->voices[n].pan = 7;
	}
	g->waves = g->ramps = 0;
	g->active = 14;
	g->next = g->dma = g->timers[0] = g->timers[1] = 0;
	g->dmaControl = g->dmaDone = g->timerControl = g->timerIrqs = g->timerFlags = g->running = g->sampling = 0;
	g->out.level[0] = g->out.level[1] = 0;
}

// The next voice that asks for the PC, whose interrupts are then gone
static uint8_t asking(struct PcGus* g) {
	uint32_t const all = g->waves | g->ramps;
	if (!all) {
		return 0xe0;
	}
	do {
		g->last = (g->last + 1) & 31;
	} while (!(all >> g->last & 1));
	uint32_t const bit = 1u << g->last;
	uint8_t const data = (uint8_t) (0x20 | g->last | (g->waves & bit ? 0 : 0x80) | (g->ramps & bit ? 0 : 0x40));
	g->waves &= ~bit;
	g->ramps &= ~bit;
	return data;
}

// Those of 16 bits, by the number they are written to
static uint16_t wideRegister(const struct PcGus* g, uint8_t at) {
	struct PcGusVoice const* const v = &g->voices[g->page];
	switch (at) {
	case 0x01: return v->frequency;
	case 0x02: return (uint16_t) (v->start >> 16);
	case 0x03: return (uint16_t) v->start;
	case 0x04: return (uint16_t) (v->end >> 16);
	case 0x05: return (uint16_t) v->end;
	case 0x09: return v->volume;
	case 0x0a: return (uint16_t) (v->at >> 16);
	case 0x0b: return (uint16_t) v->at;
	case 0x42: return g->dmaStart;
	case 0x43: return (uint16_t) g->peekAt;
	default: return 0;
	}
}

static void upper(uint32_t* place, uint16_t data) { *place = (*place & 0xffff) | (data & 0x1fffu) << 16; }
static void lower(uint32_t* place, uint16_t data) { *place = (*place & ~0xffffu) | data; }

static void setWide(struct PcGus* g, uint8_t at, uint16_t data) {
	struct PcGusVoice* const v = &g->voices[g->page];
	switch (at) {
	case 0x01: v->frequency = data; break;
	case 0x02: upper(&v->start, data); break;
	case 0x03: lower(&v->start, data & 0xffe0); break;
	case 0x04: upper(&v->end, data); break;
	case 0x05: lower(&v->end, data & 0xffe0); break;
	case 0x09: v->volume = data & 0xfff0; break;
	case 0x0a: upper(&v->at, data); break;
	case 0x0b: lower(&v->at, data); break;
	case 0x42: g->dmaStart = data; break;
	case 0x43: g->peekAt = (g->peekAt & 0xf0000) | data; break;
	default: break;
	}
}

static uint8_t byteRegister(struct PcGus* g, uint8_t at) {
	struct PcGusVoice const* const v = &g->voices[g->page];
	uint32_t const bit = 1u << g->page;
	switch (at) {
	case 0x80: return (uint8_t) (v->control | (v->control & STOP ? STOPPED : 0) | (g->waves & bit ? PENDING : 0));
	case 0x86: return v->rate;
	case 0x87: return v->low;
	case 0x88: return v->high;
	case 0x8c: return v->pan;
	case 0x8d: return (uint8_t) (v->ramp | (v->ramp & STOP ? STOPPED : 0) | (g->ramps & bit ? PENDING : 0));
	case 0x8e: return (uint8_t) (0xc0 | (g->active - 1));
	case 0x8f: return asking(g);
	case 0x41: {
		uint8_t const data = (uint8_t) ((g->dmaControl & 0x3f) | (g->dmaDone ? 0x40 : 0));
		g->dmaDone = 0;
		return data;
	}
	case 0x45: return g->timerControl;
	case 0x49: return g->sampling & 0x3f;
	case 0x4c: return g->reset;
	default: return 0xff;
	}
}

// Its control, or its ramp's: the bit of an interrupt goes to those that wait
static uint8_t controlled(uint32_t* waiting, uint32_t bit, uint8_t data) {
	*waiting = (*waiting & ~bit) | ((data & (PENDING | ASK)) == (PENDING | ASK) ? bit : 0);
	return data & 0x7f;
}

static void setByte(struct PcGus* g, uint8_t at, uint8_t data, uint64_t now) {
	struct PcGusVoice* const v = &g->voices[g->page];
	uint32_t const bit = 1u << g->page;
	switch (at) {
	case 0x00: v->control = controlled(&g->waves, bit, data); break;
	case 0x06: v->rate = data; break;
	case 0x07: v->low = data; break;
	case 0x08: v->high = data; break;
	case 0x0c: v->pan = data & 15; break;
	case 0x0d: v->ramp = controlled(&g->ramps, bit, data); break;
	case 0x0e: g->active = (uint8_t) ((data & 31) < 13 ? 14 : (data & 31) + 1); break;
	case 0x41:
		g->dmaControl = data;
		g->dmaDone = 0;
		g->dmaAt = (uint32_t) g->dmaStart << 4;
		if (data & DMA_WIDE) {
			g->dmaAt = wideAt(g->dmaAt);
		}
		g->dma = data & DMA_ON ? now + DMA_TIME : 0;
		break;
	case 0x44: g->peekAt = (g->peekAt & 0xffff) | (data & 15u) << 16; break;
	case 0x45:
		g->timerControl = data & 0x0c;
		g->timerIrqs &= g->timerControl;
		break;
	case 0x46: case 0x47: g->counts[at - 0x46] = data; break;
	case 0x48: g->samplingRate = data; break;
	case 0x49: g->sampling = data; break;
	case 0x4c:
		if (!(data & RUN)) {
			reset(g);
		} else if (!g->next) {
			g->next = now;
			g->part = 0;
			later(g);
		}
		g->reset = data & 7;
		break;
	default: break;
	}
}

static bool isWide(uint8_t at) { return (at >= 0x01 && at <= 0x05) || (at >= 0x09 && at <= 0x0b) || at == 0x42 || at == 0x43; }

// --- The ports: 240h to 24Fh and 340h to 347h, and the AdLib's timers at 388h if no other card has them

static uint8_t timerStatus(const struct PcGus* g) { return (uint8_t) (g->timerFlags | (g->timerFlags ? 0x80 : 0)); }

static uint8_t status(const struct PcGus* g) {
	return (uint8_t) ((g->dmaDone ? 0x80 : 0) | (g->ramps ? 0x40 : 0) | (g->waves ? 0x20 : 0) | g->timerIrqs | midiAsks(g));
}

bool pcGusIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data) {
	struct PcGus* const g = &pc->m.gus;
	port &= 0x3ff;
	if (!g->there) {
		return false;
	}
	bool const adlib = !pc->m.sound.card && (port & 0x3fe) == 0x388;
	if ((port & 0x3f0) != 0x240 && (port & 0x3f8) != 0x340 && !adlib) {
		return false;
	}
	pcGusTo(pc, now);
	*data = 0xff;
	uint8_t const at = g->select & 0x7f;
	bool const isVoice = at < 0x10;
	switch (adlib ? 0x248 + (port & 1) : port) {
	case 0x246: *data = status(g); break;
	case 0x248: *data = timerStatus(g); break;
	case 0x24a: *data = g->command; break;
	case 0x340: *data = (uint8_t) ((g->midi ? 0 : 2) | (g->midiFull ? 1 : 0) | (midiAsks(g) ? 0x80 : 0)); break;
	case 0x341:
		*data = g->midiData;
		g->midiFull = 0;
		break;
	case 0x342: *data = g->page; break;
	// (One maker's drivers write 0CEh to a register's data and want it back here, or there is no card for them)
	case 0x343: *data = g->wrote; break;
	case 0x344: *data = isVoice && isWide(at) ? (uint8_t) wideRegister(g, at) : 0; break;
	case 0x345: *data = isVoice && isWide(at) ? (uint8_t) (wideRegister(g, at) >> 8) : byteRegister(g, isVoice ? at | 0x80 : at); break;
	case 0x347: *data = memory(pc)[g->peekAt & MEMORY]; break;
	default: break;
	}
	return true;
}

static void run(struct PcGus* g, uint8_t data, uint64_t now) {
	if (data & 0x80) {
		g->timerFlags = 0;
		return;
	}
	for (unsigned n = 0; n < 2; n++) {
		if (!(data & 1 << n)) {
			g->timers[n] = 0;
		} else if (!g->timers[n]) {
			g->timers[n] = now;
			g->timerPart[n] = 0;
			timerStart(g, n);
		}
	}
	g->running = data;
}

void pcGusOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now) {
	struct PcGus* const g = &pc->m.gus;
	port &= 0x3ff;
	bool const adlib = !pc->m.sound.card && (port & 0x3fe) == 0x388;
	if (!g->there || ((port & 0x3f0) != 0x240 && (port & 0x3f8) != 0x340 && !adlib)) {
		return;
	}
	pcGusTo(pc, now);
	pcLevelHold(&g->out, &pc->gusHeard, now);
	bool const armed = g->armed;
	g->armed = 0;
	switch (adlib ? 0x248 + (port & 1) : port) {
	case 0x240:
		g->mix = data;
		g->armed = 1;
		break;
	case 0x248: g->command = data; break;
	case 0x249:
		if (g->command == 4) {
			run(g, data, now);
		}
		break;
	case 0x24b:
		if (armed && g->mix & 0x40) {
			g->irqs = data & 0x7f;
		} else if (armed) {
			g->dmas = data & 0x7f;
		}
		break;
	case 0x340:
		g->midiControl = data;
		if ((data & 3) == 3) {
			g->midi = 0;
			g->midiFull = 0;
			g->midiIrq = 1;
		}
		break;
	case 0x341:
		g->midiSent = data;
		g->midiIrq = 0;
		g->midi = now + MIDI_TIME;
		break;
	case 0x342: g->page = data & 31; break;
	case 0x343: g->select = g->wrote = data; break;
	case 0x344:
		g->wrote = data;
		if (isWide(g->select)) {
			setWide(g, g->select, (uint16_t) ((wideRegister(g, g->select) & 0xff00) | data));
		}
		break;
	case 0x345:
		g->wrote = data;
		if (isWide(g->select)) {
			setWide(g, g->select, (uint16_t) ((wideRegister(g, g->select) & 0x00ff) | data << 8));
		} else {
			setByte(g, g->select, data, now);
		}
		break;
	case 0x347:
		memory(pc)[g->peekAt & MEMORY] = data;
		pcTouch(pc, pcGusMemory(pc) + (g->peekAt & MEMORY));
		break;
	default: break;
	}
}

unsigned pcGusLines(const struct Pc* pc) {
	static uint8_t const lines[8] = { 0, 2, 5, 3, 7, 0, 0, 0 };   // (11, 12 and 15 are on the controller that isn't there)
	struct PcGus const* const g = &pc->m.gus;
	if (!g->there || !(g->mix & LATCHES)) {
		return 0;
	}
	bool const one = g->irqs & 0x40 || g->mix & 0x10;
	unsigned up = 0;
	if ((g->reset & ALLOW && status(g) & 0xec) || (one && midiAsks(g))) {
		up |= 1u << lines[g->irqs & 7];
	}
	if (!one && midiAsks(g)) {
		up |= 1u << lines[g->irqs >> 3 & 7];
	}
	return up & ~1u;
}

void pcGusVariable(const struct Pc* pc, char* to, unsigned size) {
	static uint8_t const lines[8] = { 0, 2, 5, 3, 7, 11, 12, 15 };
	struct PcGus const* const g = &pc->m.gus;
	to[0] = 0;
	if (g->there) {
		unsigned const irq = lines[g->irqs & 7], dma = channel(g);
		snprintf(to, size, "ULTRASND=240,%u,%u,%u,%u", dma, dma, irq, irq);
	}
}

// --- Its state

void pcGusPower(struct Pc* pc) {
	struct PcGus* const g = &pc->m.gus;
	memset(g, 0, sizeof(*g));
	g->there = pc->gus && pcGusSize(pc);
	if (!g->there) {
		return;
	}
	reset(g);
	g->mix = LATCHES | 1;
	g->irqs = (uint8_t) (0x40 | (pc->soundIrq == 5 ? 4 : 2));
	g->dmas = 0x40 | 2;
	g->last = 31;
}

void pcGusEnd(struct Pc* pc, uint64_t now) {
	struct PcGus* const g = &pc->m.gus;
	if (g->there) {
		pcGusTo(pc, now);
		pcLevelHold(&g->out, &pc->gusHeard, now);
		pcHeardMix(pc, &pc->gusHeard);
	}
}

static uint64_t soon(uint64_t when, uint64_t clock, uint32_t most) {
	return !when ? 0 : when > clock && when - clock <= most ? when : clock + 1;
}

void pcGusLoaded(struct Pc* pc) {
	struct PcGus* const g = &pc->m.gus;
	uint64_t const clock = pc->m.clock;
	if (g->there != 1 || !pcGusSize(pc)) {
		memset(g, 0, sizeof(*g));    // (one that isn't there stands still)
		return;
	}
	pcLevelLoaded(&g->out, clock);
	for (unsigned n = 0; n < PC_GUS_VOICES; n++) {
		struct PcGusVoice* const v = &g->voices[n];
		v->at &= PLACE;
		v->start &= PLACE & ~31u;
		v->end &= PLACE & ~31u;
		v->volume &= 0xfff0;
		v->control &= 0x7f;
		v->ramp &= 0x7f;
		v->pan &= 15;
		memset(v->reserved, 0, sizeof(v->reserved));
	}
	g->active = g->active >= 14 && g->active <= 32 ? g->active : 14;
	g->reset &= 7;
	g->next = g->reset & RUN ? soon(g->next ? g->next : clock + 1, clock, 743) : 0;
	g->part %= 539;
	g->dma = g->dmaControl & DMA_ON ? soon(g->dma ? g->dma : clock + 1, clock, 4 * DMA_BATCH * DMA_TIME) : 0;
	for (unsigned n = 0; n < 2; n++) {
		g->timers[n] = soon(g->timers[n], clock, 1172946);
		g->timerPart[n] %= 11;
	}
	g->midi = soon(g->midi, clock, MIDI_TIME);
	g->dmaAt &= MEMORY;
	g->peekAt &= MEMORY;
	g->page &= 31;
	g->last &= 31;
	g->irqs &= 0x7f;
	g->dmas &= 0x7f;
	g->timerControl &= 0x0c;
	g->timerIrqs &= g->timerControl;
	g->timerFlags &= 0x60;
	uint8_t* const flags[] = { &g->dmaDone, &g->armed, &g->midiFull, &g->midiIrq };
	for (unsigned n = 0; n < sizeof(flags) / sizeof(*flags); n++) {
		*flags[n] = *flags[n] != 0;
	}
	memset(g->reserved, 0, sizeof(g->reserved));
}
