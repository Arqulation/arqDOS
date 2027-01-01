/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// What the PC-98 is heard with: its buzzer, on the timer's second counter, and NEC's PC-9801-86 board. That has Yamaha's YM2608 at 7.9872 MHz,
// which programs for the older boards' YM2203 take for theirs, with the two joysticks at its ports, and a DAC behind 32 KB of memory that the
// processor fills and that asks for more by interrupt. Its memory for the YM2608's own samples was sold apart, and isn't there.
//
// The CD's music goes through the board too, by one of its volumes.
//
// Everything is on interrupt 5. How loud the parts are to each other is from published recordings of two of these boards in a PC-9821Xe10 (the
// MiSTer_PC9821 project's SNDTEST, PCMVOL and XAUTO probes): a full PSG square is 8.79 dB under a full FM sine and a full sample 15.31 dB over it,
// as RMS. The older boards' balance, the buzzer's and the CD's are not measured: a CD is taken to be as loud as the samples.
#include "pc98.h"
#include "over.h"

#include <string.h>

#define AY8910_NAME(x) psg##x
#define AY8910_PORT_IN(s, n) joystick(n)
static uint8_t joystick(int port);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "ay8910.inc"
#pragma GCC diagnostic pop

enum {
	CHIP = 79872, DOTS = 210526,     // the YM2608's clocks to the display's
	FM_SAMPLE = 144, PSG_STEP = 32, BUSY = 192,
	BUZZER = 3000,
	DAC_RATE = 44100, DAC_PARTS = 32, CD_RATE = 44100,
	HAS_86 = 0x40,                   // the board's number, at the ports from 188h on
};
static uint8_t const rates[8] = { 32, 24, 16, 12, 8, 6, 4, 3 };   // of 44.1 kHz, in 32nds
// A PSG square from its bottom to its top at each volume, against FM at 5/8: the steps are the recordings' too, about 3 dB each
static uint16_t const loud[16] = { 0, 10, 17, 24, 36, 49, 72, 96, 137, 184, 264, 352, 504, 677, 975, 1312 };
// What the board's volumes leave, in 4096ths: the mean of the two boards
static uint16_t const left[16] = { 4096, 3688, 3230, 2738, 2230, 1752, 1338, 992, 709, 498, 347, 239, 162, 62, 3, 0 };
enum { SAMPLE = 1860 };                // a sample's share, in 4096ths

static struct Pc98* on;

static uint64_t chipClock(uint64_t clock) { return arqScale(clock, CHIP, DOTS); }
static uint64_t dotClock(uint64_t chip) { return arqScaleUp(chip, DOTS, CHIP); }
// To the clock the resampler counts in, the PC's of 14.31818 MHz
static uint64_t levelClock(uint64_t clock) { return arqScale(clock, 787500, 1157893); }

static uint8_t joystick(int port) {
	// Port A: the first or, by bit 6 of port B, the second one, all of whose lines are low when they are on; and the board's interrupt.
	// (The notes have 2 there for interrupt 5 and 3 for 6. A program that goes by it puts its handler at 5 for 3, and at none for 2)
	return port ? 0xff : (uint8_t) (0xc0 | (~on->pads[on->m.sound.psg.regs[15] >> 6 & 1] & 0x3f));
}

static void hold(struct Pc98* pc, uint64_t to) { pcLevelHold(&pc->m.sound.out, &pc->heard, levelClock(to)); }

static void mix(struct Pc98Sound* s) {
	int32_t psg = 0;
	for (unsigned n = 0; n < 3; n++) {
		psg += loud[s->psgLevel[n] & 15];
	}
	for (unsigned n = 0; n < 2; n++) {
		int32_t const music = (s->fmLevel[n] * 5 / 8 + psg) * left[s->volumes[0]] / 4096;
		int32_t const all = music + s->dac[n] * SAMPLE / 4096 * left[s->volumes[5]] / 4096 + s->cd[n] * SAMPLE / 4096 * left[s->volumes[2]] / 4096
			+ (s->buzzer ? BUZZER : 0);
		s->out.level[n] = all > 32767 ? 32767 : all < -32768 ? -32768 : all;
	}
}

// --- The DAC

static unsigned frameBytes(const struct Pc98Sound* s) { return (s->dacControl & 0x40 ? 1u : 2u) * ((s->dacControl & 0x30) == 0x30 ? 2 : 1); }
static bool dacRuns(const struct Pc98Sound* s) { return (s->fifoControl & 0xc0) == 0x80; }

static void dacNext(struct Pc98Sound* s) {
	uint64_t const all = (uint64_t) PC98_CLOCK_RATE * DAC_PARTS + s->dacPart;
	uint32_t const by = DAC_RATE * rates[s->fifoControl & 7];
	uint64_t const whole = arqOverAny(all, by);
	s->dacDue += whole;
	s->dacPart = (uint32_t) (all - whole * by);
}
static int16_t take(struct Pc98Sound* s) {
	unsigned const bytes = s->dacControl & 0x40 ? 1 : 2;
	int16_t const is = (int16_t) (s->fifo[s->first] << 8 | (bytes == 2 ? s->fifo[(s->first + 1) % PC98_FIFO] : 0));   // the high byte first
	s->first = (uint16_t) ((s->first + bytes) % PC98_FIFO);
	s->held = (uint16_t) (s->held - bytes);
	return is;
}
static void dacStep(struct Pc98Sound* s) {
	unsigned const bytes = frameBytes(s), asked = s->threshold * 128u, before = s->held;
	if (before >= bytes) {
		int16_t left = 0, right = 0;
		if (s->dacControl & 0x20) {
			left = take(s);
		}
		if (s->dacControl & 0x10) {
			right = take(s);
		}
		if (!(s->dacControl & 0x30)) {
			take(s);
		}
		s->dac[0] = left;
		s->dac[1] = right;
		if (before > asked && s->held <= asked) {
			s->asking = 1;
		}
	} else {
		s->dac[0] = s->dac[1] = 0;
	}
	dacNext(s);
}

// --- What happens in time

static uint8_t clocksShare(const struct Pc98Sound* s) { return (uint8_t) (s->fm.divider + 1); }

void pc98SoundRun(struct Pc98* pc, uint64_t to) {
	struct Pc98Sound* const s = &pc->m.sound;
	static struct OpnaMemory memory;
	memory = (struct OpnaMemory) { .drums = pc->roms->hasDrums ? pc->roms->drums : NULL };
	on = pc;
	uint64_t const chip = chipClock(to);
	for (;;) {
		uint64_t const music = s->fmNext < s->psgNext ? s->fmNext : s->psgNext;
		uint64_t const dac = dacRuns(s) ? s->dacDue : UINT64_MAX;
		if (pc->cd && (atapiPlays(&pc->m.cd) || s->cd[0] || s->cd[1])) {
			if (s->cdDue <= to && s->cdDue <= dac && s->cdDue <= dotClock(music)) {
				hold(pc, s->cdDue);
				atapiSample(pc->cd, &pc->m.cd, s->cd);
				uint32_t const all = PC98_CLOCK_RATE + s->cdPart;
				s->cdDue += all / CD_RATE;
				s->cdPart = all % CD_RATE;
				mix(s);
				continue;
			}
		} else {
			s->cdDue = to;
		}
		if (dac <= to && dac <= dotClock(music)) {
			hold(pc, dac);
			dacStep(s);
		} else if (music <= chip) {
			if (music == s->psgNext) {
				uint8_t level[3];
				psgStep(&s->psg, level);
				static uint8_t const times[4] = { 4, 2, 1, 1 };
				s->psgNext += PSG_STEP / 4 * times[s->fm.divider & 3];
				if (!memcmp(level, s->psgLevel, sizeof(level))) {
					continue;
				}
				hold(pc, dotClock(music));
				memcpy(s->psgLevel, level, sizeof(level));
			} else {
				int32_t out[2];
				opnaClock(&s->fm, &memory, out);
				s->fmNext += FM_SAMPLE / clocksShare(s);
				if (out[0] == s->fmLevel[0] && out[1] == s->fmLevel[1]) {
					continue;
				}
				hold(pc, dotClock(music));
				s->fmLevel[0] = (int16_t) out[0];
				s->fmLevel[1] = (int16_t) out[1];
			}
		} else {
			break;
		}
		mix(s);
	}
	hold(pc, to);
}

// When it can next ask for an interrupt, or before that
uint64_t pc98SoundNext(const struct Pc98* pc) {
	struct Pc98Sound const* const s = &pc->m.sound;
	uint32_t samples = UINT32_MAX;
	if (s->fm.fm.timerA.enable) {
		samples = s->fm.fm.timerA.enableLatch ? 1024u - s->fm.fm.timerA.counter : 1;
	}
	if (s->fm.fm.timerB.enable) {
		uint32_t const b = s->fm.fm.timerB.enableLatch ? (256u - s->fm.fm.timerB.counter) * 16 - s->fm.fm.timerB.divider : 1;
		samples = b < samples ? b : samples;
	}
	uint64_t next = samples == UINT32_MAX ? UINT64_MAX : dotClock(s->fmNext + (uint64_t) (samples - 1) * (FM_SAMPLE / clocksShare(s)));
	if (dacRuns(s) && s->fifoControl & 0x20 && s->held > s->threshold * 128u) {
		uint64_t const steps = (s->held - s->threshold * 128u + frameBytes(s) - 1) / frameBytes(s);
		uint64_t const dac = s->dacDue + arqOverAny((steps - 1) * PC98_CLOCK_RATE * DAC_PARTS + s->dacPart, DAC_RATE * rates[s->fifoControl & 7]);
		next = dac < next ? dac : next;
	}
	return next;
}
bool pc98SoundInterrupt(const struct Pc98* pc) {
	struct Pc98Sound const* const s = &pc->m.sound;
	return (opnaIrq(&s->fm) && !(s->mask & 2)) || (s->asking && s->fifoControl & 0x20);
}
void pc98SoundBuzzer(struct Pc98* pc, bool high) {
	struct Pc98Sound* const s = &pc->m.sound;
	if (s->buzzer != high) {
		s->buzzer = high;
		mix(s);
	}
}

// --- The ports

// The converter's clock, one period to a sample. It runs whether anything is played or not: NEC's driver looks for it to see that the board works
static uint8_t sampleClock(const struct Pc98Sound* s, uint64_t now) {
	uint64_t const time = now % ((uint64_t) PC98_CLOCK_RATE * DAC_PARTS);
	return time * 2 * DAC_RATE * rates[s->fifoControl & 7] / ((uint64_t) PC98_CLOCK_RATE * DAC_PARTS) & 1;
}
static uint8_t busy(const struct Pc98Sound* s, uint64_t now) { return chipClock(now) < s->busy ? 0x80 : 0; }

bool pc98SoundIn(struct Pc98* pc, uint16_t port, uint64_t now, uint8_t* data) {
	struct Pc98Sound* const s = &pc->m.sound;
	struct OpnaMemory const memory = { .drums = NULL };
	on = pc;
	switch (port) {
	case 0x188: case 0x18a: case 0x18c: case 0x18e: {
		unsigned const n = (port - 0x188) >> 1;
		if (s->mask & 2 || (n >= 2 && !(s->mask & 1))) {
			*data = 0xff;
			return true;
		}
		int const is = opnaRead(&s->fm, &memory, n);
		*data = is < 0 ? psgLoad(&s->psg, s->fm.address & 15) : (uint8_t) (is | (n & 1 ? 0 : busy(s, now)));
		return true;
	}
	case 0xa460: *data = (uint8_t) (HAS_86 | s->mask); return true;
	case 0xa466: *data = (uint8_t) ((s->held == PC98_FIFO ? 0x80 : 0) | (s->held ? 0 : 0x40) | sampleClock(s, now)); return true;
	case 0xa468: *data = (uint8_t) ((s->fifoControl & 0xef) | s->asking << 4); return true;
	case 0xa46a: *data = s->dacControl; return true;
	case 0xa46c: *data = 0; return true;   // (it would be what is recorded, and nothing is)
	default: return false;
	}
}

bool pc98SoundOut(struct Pc98* pc, uint16_t port, uint64_t now, uint8_t data) {
	struct Pc98Sound* const s = &pc->m.sound;
	struct OpnaMemory const memory = { .drums = NULL };
	on = pc;
	switch (port) {
	case 0x188: case 0x18a: case 0x18c: case 0x18e: {
		unsigned const n = (port - 0x188) >> 1;
		if (s->mask & 2 || (n >= 2 && !(s->mask & 1))) {
			return true;
		}
		if (!opnaWrite(&s->fm, &memory, n, data)) {
			psgStore(&s->psg, s->fm.address & 15, data);
		}
		if (n & 1) {
			s->busy = chipClock(now) + BUSY / clocksShare(s);
		}
		return true;
	}
	case 0xa460: s->mask = data & 3; return true;
	case 0xa466:
		s->volumes[data >> 5] = data & 15;
		mix(s);
		return true;
	case 0xa468: {
		bool const ran = dacRuns(s);
		uint8_t const was = s->fifoControl;
		s->fifoControl = data & 0xef;
		if (!(data & 0x10)) {
			s->asking = 0;
		}
		if (data & 8) {
			s->first = s->held = 0;
			s->asking = 0;
		}
		if (dacRuns(s) && (!ran || (was ^ data) & 7)) {
			s->dacDue = now;
			s->dacPart = 0;
			dacNext(s);
		} else if (ran && !dacRuns(s)) {
			s->dac[0] = s->dac[1] = 0;
			mix(s);
		}
		return true;
	}
	case 0xa46a:
		if (s->fifoControl & 0x20) {
			s->threshold = data;
		} else {
			s->dacControl = data;
		}
		return true;
	case 0xa46c:
		if (s->held < PC98_FIFO) {
			s->fifo[(s->first + s->held++) % PC98_FIFO] = data;
		}
		return true;
	default: return false;
	}
}

void pc98SoundPower(struct Pc98* pc) {
	struct Pc98Sound* const s = &pc->m.sound;
	opnaPower(&s->fm);
	psgPower(&s->psg);
	s->fmNext = FM_SAMPLE;
	s->psgNext = PSG_STEP;
	pc->heard.count = pc->heard.mixed = 0;
}

void pc98SoundLoaded(struct Pc98* pc) {
	struct Pc98Sound* const s = &pc->m.sound;
	uint64_t const chip = chipClock(pc->m.clock);
	opnaLoaded(&s->fm);
	psgLoaded(&s->psg);
	pcLevelLoaded(&s->out, levelClock(pc->m.clock));
	s->fmNext = s->fmNext > chip && s->fmNext <= chip + FM_SAMPLE ? s->fmNext : chip + FM_SAMPLE;
	s->psgNext = s->psgNext > chip && s->psgNext <= chip + PSG_STEP ? s->psgNext : chip + PSG_STEP;
	s->busy = s->busy <= chip + BUSY ? s->busy : 0;
	s->fifoControl &= 0xef;
	s->dacPart %= DAC_RATE * rates[s->fifoControl & 7];
	if (dacRuns(s) && (s->dacDue <= pc->m.clock || s->dacDue > pc->m.clock + 2 * (uint64_t) PC98_CLOCK_RATE * DAC_PARTS / (DAC_RATE * rates[s->fifoControl & 7]))) {
		s->dacDue = pc->m.clock;
		dacNext(s);
	}
	s->cdDue = s->cdDue + PC98_CLOCK_RATE / CD_RATE > pc->m.clock && s->cdDue <= pc->m.clock + PC98_CLOCK_RATE / CD_RATE + 1 ? s->cdDue : pc->m.clock;
	s->cdPart %= CD_RATE;
	s->first %= PC98_FIFO;
	s->held = s->held <= PC98_FIFO ? s->held : PC98_FIFO;
	s->threshold &= 0xff;
	s->buzzer = s->buzzer != 0;
	s->asking = s->asking != 0;
	s->mask &= 3;
	for (unsigned n = 0; n < 8; n++) {
		s->volumes[n] &= 15;
	}
}
