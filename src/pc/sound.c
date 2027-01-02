/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Sound Blasters, from Creative's Hardware Programming Guide, and the AdLib, which is their FM chip alone. Where this
// isn't as the guide has it, or the guide says nothing:
//   - Every card has the YMF262; the AdLib and the 2.0 show only the half of it that is a YM3812.
//   - The mixers' volumes are up after a reset, as the cards' own software sets them, and not at -11 to -14 dB.
//   - A new transfer replaces one that repeats at once, not at its block's end.
//   - The output filters are of the second order: the guide has the Pro's at 3.2 kHz, and says only that the 16's goes by the sampling
//     rate, which is taken for 0.45 of it. The 2.0's, if it has one, isn't described.
//   - Recording gives silence. The input filters, tone controls and MIDI aren't here, nor commands E2h and E3h.
//   - The ADPCM formats aren't described there: they are as is generally known of them, not checked against a card.
//   - Commands E0h, E4h, E8h, F2h and F3h aren't in the guide, but programs use them to find a card.

#include "pc.h"
#include "over.h"

#include <stdio.h>
#include <string.h>

enum Kind { IDLE, BYTES, WORDS, PACKED, PAUSE };
enum {
	RESET_TIME = 1002,               // 70 us: a program is to take it that there is no card when 100 have gone by, and some only look a hundred times
	BYTE_TIME = 36,                  // 2.5 us, for a command's byte
	IRQ_8 = 1, IRQ_16 = 2,
	MIDDLE = 128,
};

// 4096 less 2 dB each, and the Pro's 3 bits: 0 to 7 are -46 dB to 0, 4 is -11
static uint16_t const steps2[32] = { 4096, 3254, 2584, 2053, 1631, 1295, 1029, 817, 649, 516, 410, 325, 258, 205, 163, 130,
	103, 82, 65, 52, 41, 33, 26, 21, 16, 13, 10, 8, 6, 5, 4, 3 };
static uint16_t const levels3[8] = { 21, 290, 460, 728, 1154, 1830, 2584, 4096 };

static inline bool isBlaster(const struct PcSound* s) { return s->card >= PC_SOUND_SB2; }
static inline bool is16(const struct PcSound* s) { return s->card == PC_SOUND_SB16; }
static inline int32_t within(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

// --- What comes out

// How far the filter goes in half a sample of the FM chip's, in 65536ths: twice the sine of pi times its frequency over 99432 Hz. 0 for none
static int32_t filterStep(const struct PcSound* s) {
	if (s->card == PC_SOUND_SBPRO) {
		return s->mixer[0x0e] & 0x20 ? 0 : 13229;
	}
	if (!is16(s) || !s->steps || !s->per) {
		return 0;
	}
	uint64_t const x = 13341490ull * s->per / s->steps;
	if (x > 31500) {                 // (from 34 kHz on it is past what can be heard)
		return 0;
	}
	uint64_t const cube = x * x * x >> 32;
	return (int32_t) (2 * (x - cube / 6 + (cube * x >> 16) * x / 120 / 65536));
}
// True when what comes out has changed
static bool filterRun(struct PcSound* s, int32_t step) {
	bool changed = false;
	for (unsigned n = 0; n < 2; n++) {
		int32_t low = s->low[n], band = s->band[n];
		for (unsigned twice = 0; twice < 2; twice++) {
			low = within(low + (int32_t) (((int64_t) step * band + 32768) >> 16));
			int32_t const more = s->dac[n] - low - (int32_t) ((92682ll * band + 32768) >> 16);
			band = within(band + (int32_t) (((int64_t) step * more + 32768) >> 16));
		}
		changed |= low != s->low[n];
		s->low[n] = (int16_t) low;
		s->band[n] = (int16_t) band;
	}
	return changed;
}

static void mix(struct PcSound* s) {
	if (!filterStep(s)) {
		memcpy(s->low, s->dac, sizeof(s->low));
		s->band[0] = s->band[1] = 0;
	}
	for (unsigned n = 0; n < 2; n++) {
		int32_t fm = s->fmLevel[n], voice = s->low[n];
		if (s->card == PC_SOUND_SBPRO) {
			unsigned const shift = n ? 1 : 5;
			fm = fm * levels3[s->mixer[0x26] >> shift & 7] >> 12;
			voice = voice * levels3[s->mixer[0x04] >> shift & 7] >> 12;
			s->out.level[n] = within((fm + voice) * 5 / 8 * levels3[s->mixer[0x22] >> shift & 7] >> 12);
		} else if (is16(s)) {
			fm = fm * steps2[31 - (s->mixer[0x34 + n] >> 3)] >> 12;
			voice = voice * steps2[31 - (s->mixer[0x32 + n] >> 3)] >> 12;
			int32_t const all = (fm + voice) * 5 / 8 * steps2[31 - (s->mixer[0x30 + n] >> 3)] >> 12;
			s->out.level[n] = within(all * (1 << (s->mixer[0x41 + n] >> 6)));
		} else {
			s->out.level[n] = within((fm + voice) * 5 / 8);
		}
	}
}

static void listen(struct Pc* pc, uint64_t to) {
	struct PcSound* const s = &pc->m.sound;
	int32_t const step = filterStep(s);
	for (; s->fmNext <= to; s->fmNext += YMF262_SAMPLE) {
		bool const changed = step && filterRun(s, step);
		if (!s->fmUsed && !changed) {
			continue;
		}
		pcLevelHold(&s->out, &pc->cardHeard, s->fmNext);
		if (!s->fmUsed) {
			mix(s);
			continue;
		}
		int32_t out[4];
		ymf262Clock(&s->fm);
		ymf262Output(&s->fm, out);
		s->fmLevel[0] = (int16_t) within(out[0]);
		s->fmLevel[1] = (int16_t) within(out[1]);
		mix(s);
	}
	pcLevelHold(&s->out, &pc->cardHeard, to);
}

// --- The DSP

static void say(struct PcSound* s, uint8_t data) {
	if (s->outCount < sizeof(s->outs)) {
		s->outs[s->outCount++] = data;
	}
}

static void speak(struct PcSound* s, int32_t left, int32_t right) {
	bool const heard = s->speaker || is16(s);
	s->dac[0] = (int16_t) (heard ? left : 0);
	s->dac[1] = (int16_t) (heard ? right : 0);
	mix(s);
}

// (By a time constant a sample's time is shared by the channels; by a rate it isn't)
static void next(struct PcSound* s) {
	uint64_t const all = (uint64_t) s->steps * (s->constant && s->stereo ? 2 : 1) + s->part;
	uint64_t const whole = arqOverAny(all, s->per);
	s->due += whole;
	s->part = (uint32_t) (all - whole * s->per);
}

static void begin(struct PcSound* s, uint8_t kind, int32_t length, bool again, uint64_t now) {
	s->kind = kind;
	s->length = s->left = length;
	s->again = again;
	s->input = s->isSigned = s->stereo = s->fast = s->ending = s->right = s->paused = 0;
	s->part = 0;
	s->due = now;
	next(s);
}

static unsigned channelOf(const struct PcSound* s, bool wide) {
	unsigned const set = s->mixer[0x81];
	if (!is16(s)) {
		return 1;
	}
	return wide ? (set & 0x80 ? 7 : set & 0x40 ? 6 : 5) : set & 0x08 ? 3 : set & 0x01 ? 0 : 1;
}

// One of the transfer's samples: false while the DMA controller doesn't give it
static bool take(struct Pc* pc, int32_t* sample) {
	struct PcSound* const s = &pc->m.sound;
	uint16_t data = (uint16_t) (s->isSigned ? 0 : s->kind == WORDS ? 0x8000 : MIDDLE);
	if (s->kind != WORDS) {
		if (!pcBoardDma(pc, channelOf(s, false), s->input, &data)) {
			return false;
		}
		*sample = s->isSigned ? (int8_t) data * 256 : ((int32_t) (data & 0xff) - MIDDLE) * 256;
		return true;
	}
	if (s->mixer[0x81] & 0xe0 && pc->m.processor != PC_8088) {
		if (!pcBoardDma(pc, channelOf(s, true), s->input, &data)) {
			return false;
		}
	} else {
		uint16_t low = data & 0xff, high = data >> 8;
		if (!pcBoardDma(pc, channelOf(s, false), s->input, &low)) {
			return false;
		}
		pcBoardDma(pc, channelOf(s, false), s->input, &high);
		data = (uint16_t) ((low & 0xff) | high << 8);
	}
	*sample = s->isSigned ? (int16_t) data : (int32_t) data - 0x8000;
	return true;
}

static void finished(struct PcSound* s) {
	s->interrupts |= s->kind == WORDS ? IRQ_16 : IRQ_8;
	if (s->again && !s->ending) {
		s->left = s->length;
	} else {
		s->kind = IDLE;
		s->due = 0;
		s->fast = 0;
	}
}

// ADPCM: a sign and a size for each sample, times a step that follows the sizes
static void unpack(struct PcSound* s) {
	unsigned const bits = s->bits == 3 && s->codesLeft == 1 ? 2 : s->bits, code = s->codes >> (8 - bits);
	unsigned size = code & ((1u << (bits - 1)) - 1);
	bool const minus = code >> (bits - 1);
	s->codes = (uint8_t) (s->codes << bits);
	size <<= s->bits - bits;
	int const by = (int) (size * s->step + s->step / 2), to = s->value + (minus ? -by : by);
	s->value = (uint8_t) (to < 0 ? 0 : to > 255 ? 255 : to);
	unsigned const most = s->bits == 4 ? 8 : 16, large = s->bits == 4 ? 5 : s->bits == 3 ? 3 : 1;
	s->step = (uint8_t) (size >= large ? (s->step * 2u < most ? s->step * 2u : most) : !size && s->step > 1 ? s->step / 2 : s->step);
	s->codesLeft--;
}

static void transfer(struct Pc* pc) {
	struct PcSound* const s = &pc->m.sound;
	int32_t one, two;
	switch (s->kind) {
	case PAUSE:
		if (--s->left <= 0) {
			finished(s);
		}
		return;
	case PACKED:
		if (!s->codesLeft) {
			if (s->left <= 0) {
				finished(s);
				if (s->kind == IDLE) {
					return;
				}
			}
			if (!take(pc, &one)) {
				return;
			}
			uint8_t const byte = (uint8_t) (one / 256 + MIDDLE);
			s->left--;
			if (s->reference) {
				s->reference = 0;
				s->value = byte;
				s->step = 1;
				speak(s, one, one);
				return;
			}
			s->codes = byte;
			s->codesLeft = s->bits == 4 ? 2 : s->bits == 3 ? 3 : 4;
		}
		unpack(s);
		one = (s->value - MIDDLE) * 256;
		speak(s, one, one);
		return;
	default: break;
	}
	if (!take(pc, &one)) {
		return;
	}
	s->left--;
	if (s->stereo) {
		two = one;
		if (s->left > 0) {
			take(pc, &two);
			s->left--;
		}
		if (!s->input) {
			speak(s, one, two);
		}
	} else if (s->card == PC_SOUND_SBPRO && s->mixer[0x0e] & 2) {
		if (!s->input) {
			speak(s, s->right ? s->dac[0] : one, s->right ? one : s->dac[1]);
		}
		s->right ^= 1;
	} else if (!s->input) {
		speak(s, one, one);
	}
	if (s->left <= 0) {
		finished(s);
	}
}

void pcSoundTo(struct Pc* pc, uint64_t now) {
	struct PcSound* const s = &pc->m.sound;
	while (s->due && s->due <= now) {
		listen(pc, s->due);
		transfer(pc);
		if (s->due) {
			next(s);
		}
	}
}

static unsigned argsOf(const struct PcSound* s, uint8_t command) {
	if (command >= 0xb0 && command < 0xd0) {
		return is16(s) ? 3 : 0;
	}
	switch (command) {
	case 0x14: case 0x16: case 0x17: case 0x24: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: return 2;
	case 0x05: case 0x0e: case 0x41: case 0x42: return is16(s) ? 2 : 0;
	case 0x04: case 0x08: case 0x0f: return is16(s) ? 1 : 0;
	case 0x10: case 0x38: case 0x40: case 0xe0: case 0xe2: case 0xe4: return 1;
	default: return 0;
	}
}

static void packed(struct PcSound* s, uint8_t bits, bool reference, int32_t length, bool again, uint64_t now) {
	begin(s, PACKED, length, again, now);
	s->bits = bits;
	s->reference = reference;
	s->codesLeft = 0;
}

static void obey(struct Pc* pc, struct PcSound* s, uint64_t now) {
	uint8_t const command = s->command, * const a = s->args;
	int32_t const length = (a[0] | a[1] << 8) + 1, block = s->block + 1;
	if (command >= 0xb0 && command < 0xd0) {
		if (is16(s)) {
			begin(s, command < 0xc0 ? WORDS : BYTES, (a[1] | a[2] << 8) + 1, command & 4, now);
			s->input = command >> 3 & 1;
			s->stereo = a[0] >> 5 & 1;
			s->isSigned = a[0] >> 4 & 1;
			s->due = now;
			s->part = 0;
			next(s);
		}
		return;
	}
	switch (command) {
	case 0x10: speak(s, (a[0] - MIDDLE) * 256, (a[0] - MIDDLE) * 256); break;
	case 0x14: begin(s, BYTES, length, false, now); break;
	case 0x16: packed(s, 2, false, length, false, now); break;
	case 0x17: packed(s, 2, true, length, false, now); break;
	case 0x1c: begin(s, BYTES, block, true, now); break;
	case 0x1f: packed(s, 2, true, block, true, now); break;
	case 0x20: say(s, MIDDLE); break;
	case 0x24: begin(s, BYTES, length, false, now); s->input = 1; break;
	case 0x2c: begin(s, BYTES, block, true, now); s->input = 1; break;
	case 0x34: case 0x35: case 0x36: case 0x37: s->uart = 1; break;
	case 0x40:
		s->steps = 315u * (256u - a[0]);
		s->per = 22;
		s->part = 0;
		s->constant = 1;
		break;
	case 0x41: case 0x42:
		if (is16(s)) {
			unsigned const rate = (unsigned) (a[0] << 8 | a[1]), some = rate < 5000 ? 5000 : rate > 45000 ? 45000 : rate;
			s->steps = 315000000;
			s->per = 22 * some;
			s->part = 0;
			s->constant = 0;
		}
		break;
	// The Sound Blaster 16's place for a second signal processor (04h, 05h and 0Eh set it up) is empty: nothing drives its lines
	case 0x08: case 0x0f:
		if (is16(s)) {
			say(s, 0xff);
		}
		break;
	case 0x48: s->block = (uint16_t) (length - 1); break;
	case 0x74: packed(s, 4, false, length, false, now); break;
	case 0x75: packed(s, 4, true, length, false, now); break;
	case 0x76: packed(s, 3, false, length, false, now); break;
	case 0x77: packed(s, 3, true, length, false, now); break;
	case 0x7d: packed(s, 4, true, block, true, now); break;
	case 0x7f: packed(s, 3, true, block, true, now); break;
	case 0x80: begin(s, PAUSE, length, false, now); break;
	case 0x90: case 0x91: case 0x98: case 0x99:
		begin(s, BYTES, block, !(command & 1), now);
		s->input = command >> 3 & 1;
		s->fast = !is16(s);
		break;
	case 0xd0: case 0xd5:
		if (s->due && (s->kind == WORDS) == (command == 0xd5)) {
			s->paused = 1;
			s->due = 0;
		}
		break;
	case 0xd4: case 0xd6:
		if (s->paused && (s->kind == WORDS) == (command == 0xd6)) {
			s->paused = 0;
			s->due = now;
			next(s);
		}
		break;
	case 0xd1: s->speaker = 1; break;
	case 0xd3:
		s->speaker = 0;
		if (!is16(s)) {
			speak(s, 0, 0);
		}
		break;
	case 0xd8: say(s, s->speaker ? 0xff : 0); break;
	case 0xd9: case 0xda: s->ending = 1; break;
	case 0xe0: say(s, (uint8_t) ~a[0]); break;
	case 0xe1:
		say(s, is16(s) ? 4 : s->card == PC_SOUND_SBPRO ? 3 : 2);
		say(s, is16(s) ? 5 : s->card == PC_SOUND_SBPRO ? 2 : 1);
		break;
	case 0xe2: {
		// Creative's drivers ask the card whether it is one of theirs: each byte goes into a sum by a key that turns, and the sum
		// into memory by DMA. (CT-VOICE.DRV has its first and last values: 06h and 6Bh after a reset are to make 3Ah and 08h)
		uint8_t const key = s->proofKey ^ 0x96;
		uint8_t const sum = (uint8_t) ((s->proof ^ 0xaa) + (a[0] ^ key));
		uint16_t data = sum;
		s->proof = sum ^ 0xaa;
		s->proofKey = (uint8_t) (key >> 2 | key << 6) ^ 0x96;
		pcBoardDma(pc, channelOf(s, false), true, &data);
		break;
	}
	case 0xe3:
		// (Creative's drivers ask for it to know their own card by)
		for (const char* c = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992."; is16(s); c++) {
			say(s, (uint8_t) *c);
			if (!*c) {
				break;
			}
		}
		break;
	case 0xe4: s->tested = a[0]; break;
	case 0xe8: say(s, s->tested); break;
	case 0xf2: s->interrupts |= IRQ_8; break;
	case 0xf3: s->interrupts |= is16(s) ? IRQ_16 : 0; break;
	default: break;
	}
}

static void dspReset(struct PcSound* s) {
	s->proof = s->proofKey = 0;
	s->kind = IDLE;
	s->due = s->busy = 0;
	s->input = s->again = s->stereo = s->isSigned = s->fast = s->ending = s->paused = s->right = 0;
	s->speaker = s->uart = s->command = s->argCount = s->outCount = s->interrupts = 0;
	speak(s, 0, 0);
}

static void wake(struct PcSound* s, uint64_t now) {
	if (s->ready && now >= s->ready) {
		s->ready = 0;
		say(s, 0xaa);
	}
}

static void dspWrite(struct Pc* pc, struct PcSound* s, uint8_t data, uint64_t now) {
	wake(s, now);
	if (s->resetting || s->ready || s->fast || s->uart) {
		return;
	}
	s->busy = now + BYTE_TIME;
	if (!s->command) {
		s->command = data;
		s->argCount = 0;
	} else {
		s->args[s->argCount++] = data;
	}
	if (s->argCount >= argsOf(s, s->command)) {
		obey(pc, s, now);
		s->command = s->argCount = 0;
	}
}

// --- The mixers

static void mixerReset(struct PcSound* s) {
	uint8_t const irq = s->mixer[0x80], dma = s->mixer[0x81];
	memset(s->mixer, 0, sizeof(s->mixer));
	if (s->card == PC_SOUND_SBPRO) {
		s->mixer[0x04] = s->mixer[0x22] = s->mixer[0x26] = 0xee;
	} else if (is16(s)) {
		s->mixer[0x04] = s->mixer[0x22] = s->mixer[0x26] = 0xff;
		memset(s->mixer + 0x30, 0xf8, 6);
		s->mixer[0x3c] = 0x1f;
		s->mixer[0x3d] = 0x15;
		s->mixer[0x3e] = 0x0b;
		memset(s->mixer + 0x44, 0x80, 4);
	}
	s->mixer[0x80] = irq;
	s->mixer[0x81] = dma;
	mix(s);
}

// The first one's registers are the new ones' upper four bits
static uint8_t newer(uint8_t at) {
	switch (at) {
	case 0x04: return 0x32;
	case 0x22: return 0x30;
	case 0x26: return 0x34;
	case 0x28: return 0x36;
	case 0x2e: return 0x38;
	default: return 0;
	}
}

static void mixerWrite(struct PcSound* s, uint8_t data) {
	static uint8_t const older[5] = { 0x22, 0x04, 0x26, 0x28, 0x2e };
	uint8_t const at = s->mixerAt;
	if (at == 0) {
		mixerReset(s);
		return;
	}
	if (at == 0x82 || (!is16(s) && at >= 0x30)) {
		return;
	}
	s->mixer[at] = data;
	if (is16(s) && newer(at)) {
		s->mixer[newer(at)] = (uint8_t) ((data & 0xf0) | 8);
		s->mixer[newer(at) + 1] = (uint8_t) (data << 4 | 8);
	} else if (is16(s) && at >= 0x30 && at < 0x3a) {
		uint8_t const pair = at & 0xfe;
		s->mixer[older[(at - 0x30) >> 1]] = (uint8_t) ((s->mixer[pair] & 0xf0) | s->mixer[pair + 1] >> 4);
	}
	mix(s);
}

static uint8_t mixerRead(const struct PcSound* s) {
	return s->mixerAt == 0x82 ? (is16(s) ? s->interrupts : 0xff) : s->mixer[s->mixerAt];
}

unsigned pcSoundIrq(const struct Pc* pc) {
	unsigned const set = pc->m.sound.mixer[0x80];
	return set & 4 ? 7 : set & 2 ? 5 : 0;
}

void pcSoundVariable(const struct Pc* pc, char* to, unsigned size) {
	struct PcSound const* const s = &pc->m.sound;
	to[0] = 0;
	if (isBlaster(s)) {
		char high[8] = "";
		if (is16(s)) {
			snprintf(high, sizeof(high), " H%u", s->mixer[0x81] & 0xe0 ? channelOf(s, true) : channelOf(s, false));
		}
		snprintf(to, size, "BLASTER=A220 I%u D%u%s T%u", pcSoundIrq(pc), channelOf(s, false), high, is16(s) ? 6 : s->card == PC_SOUND_SBPRO ? 4 : 3);
	}
}

// --- The ports

// The FM chip is at 388h, and at 220h and 228h too
static bool fmPort(const struct PcSound* s, uint16_t port, unsigned* at) {
	*at = port & 3;
	if (port >= 0x388 && port < 0x38c) {
		return *at < 2 || s->card >= PC_SOUND_SBPRO;
	}
	return (isBlaster(s) && (port & 0x3fe) == 0x228) || (s->card >= PC_SOUND_SBPRO && port >= 0x220 && port < 0x224);
}

bool pcSoundIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data) {
	struct PcSound* const s = &pc->m.sound;
	unsigned at;
	port &= 0x3ff;
	if (!s->card) {
		return false;
	}
	if (fmPort(s, port, &at)) {
		bool const both = s->card >= PC_SOUND_SBPRO;
		ymf262Timers(&s->fm, (int64_t) (now - s->base));
		*data = at & 1 && !both ? 0xff : (uint8_t) (ymf262Status(&s->fm) | (both ? 0 : 6));
		return true;
	}
	if (!isBlaster(s) || port < 0x220 || port > 0x22f) {
		return false;
	}
	pcSoundTo(pc, now);
	wake(s, now);
	switch (port & 15) {
	case 4: *data = s->card >= PC_SOUND_SBPRO ? s->mixerAt : 0xff; break;
	case 5: *data = s->card >= PC_SOUND_SBPRO ? mixerRead(s) : 0xff; break;
	case 0xa:
		if (s->outCount) {
			s->last = s->outs[0];
			memmove(s->outs, s->outs + 1, --s->outCount);
		}
		*data = s->last;
		break;
	case 0xc: *data = s->fast || s->resetting || s->ready || now < s->busy ? 0xff : 0x7f; break;
	case 0xe:
		s->interrupts &= (uint8_t) ~IRQ_8;
		*data = s->outCount ? 0xff : 0x7f;
		break;
	case 0xf:
		s->interrupts &= (uint8_t) ~IRQ_16;
		*data = 0xff;
		break;
	default: *data = 0xff; break;
	}
	return true;
}

void pcSoundOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now) {
	struct PcSound* const s = &pc->m.sound;
	unsigned at;
	port &= 0x3ff;
	if (!s->card) {
		return;
	}
	pcSoundTo(pc, now);
	if (fmPort(s, port, &at)) {
		int64_t const when = (int64_t) (now - s->base);
		if (!(at & 1)) {
			ymf262Address(&s->fm, (at & 2) << 7 | data);
			return;
		}
		listen(pc, now);
		ymf262Timers(&s->fm, when);
		if (s->card < PC_SOUND_SBPRO && s->fm.address == 5) {
			return;
		}
		s->fmUsed |= (s->fm.address & 0xff) >= 0x20;
		ymf262Write(&s->fm, data, when);
		return;
	}
	if (!isBlaster(s) || port < 0x220 || port > 0x22f) {
		return;
	}
	listen(pc, now);
	switch (port & 15) {
	case 4: s->mixerAt = data; break;
	case 5:
		if (s->card >= PC_SOUND_SBPRO) {
			mixerWrite(s, data);
		}
		break;
	case 6:
		if (data & 1) {
			dspReset(s);
			s->resetting = 1;
			s->ready = 0;
		} else if (s->resetting) {
			s->resetting = 0;
			s->ready = now + RESET_TIME;
		}
		break;
	case 0xc: dspWrite(pc, s, data, now); break;
	default: break;
	}
}

// --- Its state

void pcSoundPower(struct Pc* pc) {
	struct PcSound* const s = &pc->m.sound;
	memset(s, 0, sizeof(*s));
	s->card = pc->soundCard < PC_SOUNDS ? pc->soundCard : PC_SOUND_NONE;
	if (!s->card) {
		return;
	}
	ymf262Power(&s->fm, YMF262_SAMPLE);
	s->fmNext = YMF262_SAMPLE;
	s->mixer[0x80] = pc->soundIrq == 5 ? 2 : 4;
	s->mixer[0x81] = pc->m.processor == PC_8088 ? 0x02 : 0x22;
	s->steps = 315 * 128;
	s->per = 22;
	s->step = 1;
	s->length = 1;
	s->bits = 4;
	s->constant = 1;
	mixerReset(s);
}

void pcSoundEnd(struct Pc* pc, uint64_t now) {
	struct PcSound* const s = &pc->m.sound;
	if (!s->card) {
		return;
	}
	pcSoundTo(pc, now);
	listen(pc, now);
	ymf262Timers(&s->fm, (int64_t) (now - s->base));
	ymf262Frame(&s->fm, (int64_t) (now - s->base));
	s->base = now;
	pcHeardMix(pc, &pc->cardHeard);
}

void pcSoundLoaded(struct Pc* pc) {
	struct PcSound* const s = &pc->m.sound;
	uint64_t const clock = pc->m.clock;
	if (!s->card || s->card >= PC_SOUNDS) {
		memset(s, 0, sizeof(*s));    // (one that isn't there stands still)
		return;
	}
	pcLevelLoaded(&s->out, clock);
	s->base = clock;
	s->fmNext = s->fmNext > clock && s->fmNext - clock <= YMF262_SAMPLE ? s->fmNext : clock + YMF262_SAMPLE;
	ymf262Loaded(&s->fm);
	s->fm.each = YMF262_SAMPLE;
	s->constant = s->constant != 0;
	if (s->constant ? s->per != 22 || !s->steps || s->steps > 315 * 256 : s->per < 22 * 5000 || s->per > 22 * 45000 || s->steps != 315000000) {
		s->steps = 315 * 128;
		s->per = 22;
		s->constant = 1;
	}
	s->part %= s->per;
	s->kind = s->kind <= PAUSE && isBlaster(s) ? s->kind : IDLE;
	s->length = s->length >= 1 && s->length <= 65536 ? s->length : 1;
	s->left = s->left >= 0 && s->left <= s->length ? s->left : s->length;
	// (A sample takes 2931 clocks at most, or twice that)
	s->due = s->kind == IDLE || s->paused ? 0 : s->due > clock && s->due - clock < 8000 ? s->due : clock + 1;
	s->busy = s->busy <= clock + BYTE_TIME ? s->busy : 0;
	s->ready = s->ready <= clock + RESET_TIME ? s->ready : clock;
	s->bits = s->bits >= 2 && s->bits <= 4 ? s->bits : 4;
	s->codesLeft = s->codesLeft <= 4 ? s->codesLeft : 0;
	s->step = s->step >= 1 && s->step <= 16 ? s->step : 1;
	s->outCount = s->outCount <= sizeof(s->outs) ? s->outCount : 0;
	s->argCount = s->command && s->argCount < argsOf(s, s->command) ? s->argCount : 0;
	s->command = argsOf(s, s->command) ? s->command : 0;
	s->interrupts &= IRQ_8 | IRQ_16;
	uint8_t* const flags[] = { &s->input, &s->again, &s->stereo, &s->isSigned, &s->fast, &s->ending, &s->paused, &s->right, &s->speaker,
		&s->resetting, &s->uart, &s->reference, &s->fmUsed };
	for (unsigned n = 0; n < sizeof(flags) / sizeof(*flags); n++) {
		*flags[n] = *flags[n] != 0;
	}
	s->reserved = 0;
	mix(s);
}
