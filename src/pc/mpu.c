/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// After Roland's technical reference. Nothing is ever plugged into its MIDI IN. Not done: the reference tables' holding back of notes that
// overlap, the clocks (F8h) it sends all the time, the metronome, tape, and tempo changes that go gradually. How long it takes over
// a byte isn't in the reference: those times are guesses.

#include "pc.h"

#include <string.h>

enum { BYTE_CLOCKS = 4582, SHOW_CLOCKS = 400, TAKE_CLOCKS = 300, CABLE_FULL = 64, CONDUCTOR = 8, OVERFLOW = 240 };
#define TICK (14318180ull * 60 * 64)

static uint32_t rate(const struct PcMpu* m) {
	uint32_t const beats = (uint32_t) m->tempo * m->relative;
	return (uint32_t) m->base * 24 * (beats < 8 * 64 ? 8 * 64 : beats > 240 * 64 ? 240 * 64 : beats);
}
static bool ticks(const struct PcMpu* m) { return m->playing || m->recording == 2 || m->toHost; }

// --- Out by the cable, and to the PC

static uint64_t samplesBy(uint64_t clock) { return clock / 13125 * 44 + clock % 13125 * 44 / 13125; }   // (as many as the speaker has)

// The one of ours on the cable has what it plays from
static bool plays(const struct Pc* pc) {
	return (pc->m.mpu.there == PC_MIDI_SYNTH && pc->font) || (pc->m.mpu.there == PC_MIDI_MT32 && pc->mt32);
}

static void render(struct Pc* pc, uint64_t clock) {
	struct PcMpu* const m = &pc->m.mpu;
	uint64_t const last = samplesBy(clock);
	while (m->samples < last) {
		int32_t some[GM_BLOCK * 2] = { 0 };
		unsigned const n = last - m->samples < GM_BLOCK ? (unsigned) (last - m->samples) : GM_BLOCK;
		struct PcHeard* const h = &pc->midiHeard;
		if (m->there == PC_MIDI_MT32) {
			mt32Render(&pc->m.mt32, pc->mt32, some, n);
		} else {
			gmRender(&pc->m.gm, pc->font, some, n);
		}
		for (unsigned k = 0; k < n && h->count < PC_SAMPLES_MOST; k++, h->count++) {
			// (Three quarters, as the CD's)
			h->samples[h->count * 2] = some[k * 2] * 3 / 4;
			h->samples[h->count * 2 + 1] = some[k * 2 + 1] * 3 / 4;
		}
		m->samples += n;
	}
}

static void cable(struct PcMpu* m, uint8_t data, uint64_t now) {
	if (m->cableCount < PC_MPU_CABLE) {
		m->cable[(m->cableAt + m->cableCount++) % PC_MPU_CABLE] = data;
		m->sent = m->sent ? m->sent : now + BYTE_CLOCKS;
	}
}

static void toPc(struct PcMpu* m, uint8_t data, uint64_t now) {
	if (m->outCount < sizeof(m->outs)) {
		m->outs[m->outCount++] = data;
		if (!m->ready && !m->shown) {
			m->shown = now + SHOW_CLOCKS;
		}
	}
}

static unsigned lengthOf(uint8_t status) { return status >= 0xc0 && status < 0xe0 ? 2 : 3; }

static void voice(struct PcMpu* m, const uint8_t* bytes, uint64_t now) {
	uint8_t const kind = bytes[0] & 0xf0;
	if (kind == 0x80 || kind == 0x90) {
		uint8_t* const note = &m->notes[bytes[0] & 15][bytes[1] >> 3 & 15];
		uint8_t const bit = (uint8_t) (1u << (bytes[1] & 7));
		*note = (uint8_t) (kind == 0x90 && bytes[2] ? *note | bit : *note & ~bit);
	}
	for (unsigned n = 0; n < lengthOf(bytes[0]); n++) {
		cable(m, bytes[n], now);
	}
}

static void notesOff(struct PcMpu* m, uint64_t now) {
	for (unsigned channel = 0; channel < 16; channel++) {
		bool any = false;
		for (unsigned key = 0; key < 128; key++) {
			any |= m->notes[channel][key >> 3] >> (key & 7) & 1;
		}
		if (any) {
			// (One message rather than up to 128, which would fill the cable)
			cable(m, (uint8_t) (0xb0 | channel), now), cable(m, 0x7b, now), cable(m, 0, now);
		}
	}
	memset(m->notes, 0, sizeof(m->notes));
}

// --- The tracks

static void command(struct PcMpu* m, uint8_t data, bool conducted, uint64_t now);

static void ask(struct PcMpu* m, unsigned track) { m->asks |= (uint16_t) (1u << track); }

// The next track that needs data, one at a time and when the PC has read what there was
static void askNext(struct PcMpu* m, uint64_t now) {
	if (!m->playing || !m->asks || m->asking || (m->command && !m->conducted) || m->outCount || m->ready) {
		return;
	}
	unsigned track = m->asks >> CONDUCTOR & 1 ? CONDUCTOR : 0;
	while (!(m->asks >> track & 1)) {
		track++;
	}
	m->asks &= (uint16_t) ~(1u << track);
	m->asking = (uint8_t) (track + 1);
	m->tracks[track].have = 0;
	toPc(m, track == CONDUCTOR ? 0xf9 : (uint8_t) (0xf0 | track), now);
}

// A track's time has come
static void act(struct PcMpu* m, unsigned track, uint64_t now) {
	struct PcMpuTrack* const t = &m->tracks[track];
	uint8_t const first = t->bytes[1];
	t->full = 0;
	if (first == 0xfc) {
		m->active &= (uint16_t) ~(1u << track);
		if (!(m->active & 0xff)) {
			toPc(m, 0xfc, now);
		}
		return;
	}
	if (track == CONDUCTOR) {
		ask(m, track);
		if (first != 0xf8 && first != 0xf9) {
			command(m, first, true, now);
		}
		return;
	}
	if (first < 0xf0) {
		voice(m, &t->bytes[1], now);
	}
	ask(m, track);
}

static void trackByte(struct PcMpu* m, uint8_t data, uint64_t now) {
	unsigned const track = m->asking - 1u;
	struct PcMpuTrack* const t = &m->tracks[track];
	bool done = false;
	if (!t->have) {
		t->bytes[0] = data < OVERFLOW ? data : OVERFLOW;
		t->have = 1;
		if (data >= OVERFLOW) {
			t->bytes[1] = 0xf8;      // (nothing, after that time)
			done = true;
		}
	} else if (track == CONDUCTOR || (t->have == 1 && data >= 0xf0)) {
		t->bytes[1] = data;
		done = true;
	} else {
		if (t->have == 1) {
			if (data & 0x80) {
				t->status = data;
			}
			t->bytes[1] = t->status;
			t->have = 2;
			if (data & 0x80) {
				return;
			}
		}
		t->bytes[t->have++] = data & 0x7f;
		done = t->have > lengthOf(t->status);
	}
	if (done) {
		m->asking = 0;
		t->have = 0;
		t->full = 1;
		t->counter = t->bytes[0];
		if (!t->counter) {
			act(m, track, now);
		}
	}
}

static void tick(struct PcMpu* m, uint64_t now) {
	for (unsigned n = 0; m->playing && n < PC_MPU_TRACKS; n++) {
		struct PcMpuTrack* const t = &m->tracks[n];
		if (m->active >> n & 1 && t->full && (!t->counter || !--t->counter)) {
			act(m, n, now);
		}
	}
	if (m->recording == 2 && ++m->recorded == OVERFLOW) {
		m->recorded = 0;
		toPc(m, 0xf8, now);
	}
	if (m->toHost && ++m->since >= (m->every ? m->every + 3u : 256u) / 4) {
		m->since = 0;
		toPc(m, 0xfd, now);
	}
}

// --- Commands

static void clearPlay(struct PcMpu* m) {
	m->active = (uint16_t) (m->wanted | (m->conductor ? 1u << CONDUCTOR : 0));
	m->asks = 0;
	m->asking = 0;
	for (unsigned n = 0; n < PC_MPU_TRACKS; n++) {
		m->tracks[n].counter = m->tracks[n].full = m->tracks[n].have = 0;
	}
	if (m->playing) {
		m->asks = m->active;
	}
}

static void settle(struct PcMpu* m) {
	memset(m->tracks, 0, sizeof(m->tracks));
	memset(m->statuses, 0x90, sizeof(m->statuses));
	for (unsigned n = 0; n < PC_MPU_TRACKS; n++) {
		m->tracks[n].status = 0x90;
	}
	m->outCount = m->ready = m->asking = m->command = m->want = m->conducted = m->system = 0;
	m->uart = m->playing = m->recording = m->conductor = m->toHost = m->wanted = m->since = m->recorded = 0;
	m->active = m->asks = 0;
	m->shown = 0;
	m->base = 5;
	m->tempo = 100;
	m->relative = 64;
	m->every = 240;
}

static void transport(struct PcMpu* m, uint8_t data, uint64_t now) {
	static uint8_t const messages[4] = { 0, 0xfc, 0xfa, 0xfb };
	if (data & 3) {
		cable(m, messages[data & 3], now);
	}
	if ((data & 0x0c) == 4) {
		m->playing = 0;
		m->asking = 0;
		m->asks = 0;
		notesOff(m, now);
	} else if ((data & 0x0c) == 8 && !m->playing) {
		m->playing = 1;
		for (unsigned n = 0; n < PC_MPU_TRACKS; n++) {
			if (m->active >> n & 1 && !m->tracks[n].full) {
				ask(m, n);
			}
		}
	}
	if ((data & 0x30) == 0x10 && m->recording) {
		toPc(m, m->recorded, now), toPc(m, 0xfc, now);
		m->recording = m->recorded = 0;
	} else if ((data & 0x30) == 0x20) {
		m->recording = (data & 2) || m->playing ? 2 : 1;
		m->recorded = 0;
	} else if (m->recording == 1 && data & 2) {
		m->recording = 2;
	}
}

static void command(struct PcMpu* m, uint8_t data, bool conducted, uint64_t now) {
	if (!conducted) {
		toPc(m, 0xfe, now);
	}
	if (data < 0x30) {
		transport(m, data, now);
		return;
	}
	if ((data >= 0xd0 && data < 0xd8) || data == 0xdf || (data >= 0xe0 && data < 0xf0)) {
		m->command = data;
		m->want = 0;
		m->system = 0;
		m->conducted = conducted;
		return;
	}
	switch (data) {
	case 0x3f: m->uart = 1; break;
	case 0x8e: m->conductor = 0; break;
	case 0x8f: m->conductor = 1; break;
	case 0x94: m->toHost = 0; break;
	case 0x95: m->toHost = 1, m->since = 0; break;
	case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xa4: case 0xa5: case 0xa6: case 0xa7: toPc(m, m->tracks[data & 7].counter, now); break;
	case 0xab: toPc(m, m->recorded, now), m->recorded = 0; break;
	case 0xac: toPc(m, 0x15, now); break;
	case 0xad: toPc(m, 1, now); break;
	case 0xaf: toPc(m, m->tempo, now); break;
	case 0xb1: m->relative = 64; break;
	case 0xb8: clearPlay(m); break;
	case 0xb9: clearPlay(m), notesOff(m, now); break;
	case 0xba: m->recorded = 0; break;
	case 0xc2: case 0xc3: case 0xc4: case 0xc5: case 0xc6: case 0xc7: case 0xc8: m->base = data & 15; break;
	default: break;                  // (what is for MIDI IN, and for parts that aren't there)
	}
}

// What comes after a command
static void commandByte(struct PcMpu* m, uint8_t data, uint64_t now) {
	uint8_t const which = m->command;
	if (which == 0xdf) {
		bool const end = m->system && data & 0x80;
		if (!end || data == 0xf7) {
			cable(m, data, now);
		}
		if (!m->system) {
			// (How many bytes a common message has; an exclusive one goes on to its end)
			m->system = data;
			m->want = data == 0xf2 ? 2 : data == 0xf3 ? 1 : data == 0xf0 ? 255 : 0;
		} else if (m->system != 0xf0) {
			m->want--;
		}
		if (end || !m->want) {
			m->command = m->system = m->want = 0;
		}
		return;
	}
	if (which < 0xe0) {
		uint8_t* const status = &m->statuses[which & 7];
		uint8_t* const bytes = m->message;
		if (!m->want) {
			*status = data & 0x80 && data < 0xf0 ? data : *status;
			bytes[0] = *status;
			m->want = 1;
			if (data & 0x80) {
				return;
			}
		}
		bytes[m->want++] = data & 0x7f;
		if (m->want >= lengthOf(*status)) {
			voice(m, bytes, now);
			m->command = m->want = 0;
		}
		return;
	}
	m->command = 0;
	switch (which) {
	case 0xe0: m->tempo = data; break;
	case 0xe1: m->relative = data; break;
	case 0xe7: m->every = data; break;
	case 0xec: m->wanted = data; break;
	default: break;
	}
}

// --- Time

uint64_t pcMpuNext(const struct Pc* pc) {
	struct PcMpu const* const m = &pc->m.mpu;
	uint64_t next = m->sent ? m->sent : UINT64_MAX;
	next = m->shown && m->shown < next ? m->shown : next;
	if (ticks(m)) {
		uint64_t const at = m->run + (TICK - m->part + rate(m) - 1) / rate(m);
		next = at < next ? at : next;
	}
	return next;
}

void pcMpuTo(struct Pc* pc, uint64_t now) {
	struct PcMpu* const m = &pc->m.mpu;
	while (m->run < now) {
		uint64_t const next = pcMpuNext(pc), to = next < now ? next > m->run ? next : m->run : now;
		if (ticks(m)) {
			m->part += (to - m->run) * rate(m);
		}
		m->run = to;
		if (m->sent && m->sent <= to) {
			uint8_t const data = m->cable[m->cableAt];
			m->cableAt = (m->cableAt + 1) % PC_MPU_CABLE;
			m->sent = --m->cableCount ? m->sent + BYTE_CLOCKS : 0;
			if (m->there == PC_MIDI_HOST) {
				if (pc->midiSend) {
					pc->midiSend(data);
				}
			} else if (plays(pc)) {
				render(pc, to);
				if (m->there == PC_MIDI_MT32) {
					mt32Byte(&pc->m.mt32, data);
				} else {
					gmByte(&pc->m.gm, pc->font, data);
				}
			}
		}
		if (m->shown && m->shown <= to) {
			m->shown = 0;
			m->ready = 1;
			m->data = m->outs[0];
			memmove(m->outs, m->outs + 1, --m->outCount);
		}
		if (m->part >= TICK) {
			m->part -= TICK;
			tick(m, to);
		}
		askNext(m, to);
	}
}

void pcMpuEnd(struct Pc* pc, uint64_t now) {
	if (pc->m.mpu.there) {
		pcMpuTo(pc, now);
		if (plays(pc)) {
			render(pc, now);
			pcHeardMix(pc, &pc->midiHeard);
		}
		pc->m.mpu.samples = samplesBy(now);
	}
}

bool pcMpuLine(const struct Pc* pc) { return pc->m.mpu.ready; }

// --- The ports

bool pcMpuIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data) {
	struct PcMpu* const m = &pc->m.mpu;
	if ((port & 0x3fe) != 0x330) {
		return false;
	}
	pcMpuTo(pc, now);
	if (port & 1) {
		*data = (uint8_t) (0x3f | (m->ready ? 0 : 0x80) | (now < m->busy || m->cableCount >= CABLE_FULL ? 0x40 : 0));
		return true;
	}
	*data = m->data;
	if (m->ready) {
		m->ready = 0;
		if (m->outCount) {
			m->shown = now + SHOW_CLOCKS;
		} else {
			askNext(m, now);
		}
	}
	return true;
}

void pcMpuOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now) {
	struct PcMpu* const m = &pc->m.mpu;
	if (!m->there || (port & 0x3fe) != 0x330) {
		return;
	}
	pcMpuTo(pc, now);
	m->busy = now + TAKE_CLOCKS;
	if (port & 1) {
		if (data == 0xff) {
			// (An answer on its way still comes when it would have: some programs reset it over and over until one does)
			bool const quiet = m->uart;
			uint64_t const coming = m->shown;
			notesOff(m, now);
			settle(m);
			if (!quiet) {
				toPc(m, 0xfe, now);
				m->shown = coming ? coming : m->shown;
			}
		} else if (!m->uart) {
			command(m, data, false, now);
		}
	} else if (m->uart) {
		cable(m, data, now);
	} else if (m->command && (!m->conducted || m->asking == CONDUCTOR + 1)) {
		commandByte(m, data, now);
	} else if (m->asking) {
		trackByte(m, data, now);
	}
	askNext(m, now);
}

// --- Its state

void pcMpuPower(struct Pc* pc) {
	struct PcMpu* const m = &pc->m.mpu;
	memset(m, 0, sizeof(*m));
	memset(&pc->m.gm, 0, sizeof(pc->m.gm));
	memset(&pc->m.mt32, 0, sizeof(pc->m.mt32));
	if (pc->midi == PC_MIDI_NONE || pc->midi >= PC_MIDIS || (pc->midi == PC_MIDI_SYNTH && !pc->font) || (pc->midi == PC_MIDI_MT32 && !pc->mt32)) {
		return;
	}
	m->there = pc->midi;
	m->run = pc->m.clock;
	m->samples = samplesBy(m->run);
	settle(m);
	gmPower(&pc->m.gm);
	if (m->there == PC_MIDI_MT32) {
		mt32Power(&pc->m.mt32, pc->mt32);
	}
}

void pcMpuLoaded(struct Pc* pc) {
	struct PcMpu* const m = &pc->m.mpu;
	uint64_t const now = pc->m.clock;
	if (!m->there || m->there >= PC_MIDIS) {
		memset(m, 0, sizeof(*m));
		memset(&pc->m.gm, 0, sizeof(pc->m.gm));
		memset(&pc->m.mt32, 0, sizeof(pc->m.mt32));
		return;
	}
	m->run = now;
	m->samples = samplesBy(now);
	m->part %= TICK;
	m->cableAt %= PC_MPU_CABLE;
	m->cableCount = m->cableCount <= PC_MPU_CABLE ? m->cableCount : 0;
	m->sent = !m->cableCount ? 0 : m->sent > now && m->sent - now <= BYTE_CLOCKS ? m->sent : now + BYTE_CLOCKS;
	m->ready = m->ready != 0;
	m->outCount = m->outCount <= sizeof(m->outs) ? m->outCount : 0;
	m->shown = m->ready || !m->outCount ? 0 : m->shown > now && m->shown - now <= SHOW_CLOCKS ? m->shown : now + SHOW_CLOCKS;
	m->busy = m->busy <= now + TAKE_CLOCKS ? m->busy : now;
	m->active &= 0x1ff;
	m->asks &= 0x1ff;
	m->asking = m->asking <= PC_MPU_TRACKS ? m->asking : 0;
	uint8_t const c = m->command;
	m->command = (c >= 0xd0 && c < 0xd8) || c == 0xdf || (c >= 0xe0 && c < 0xf0) ? c : 0;
	m->want = m->command >= 0xd0 && m->command < 0xd8 ? m->want < 3 ? m->want : 0 : m->want;
	uint8_t* const flags[] = { &m->uart, &m->conducted, &m->playing, &m->conductor, &m->toHost };
	for (unsigned n = 0; n < sizeof(flags) / sizeof(*flags); n++) {
		*flags[n] = *flags[n] != 0;
	}
	m->recording = m->recording <= 2 ? m->recording : 0;
	m->recorded = m->recorded < OVERFLOW ? m->recorded : 0;
	m->base = m->base >= 2 && m->base <= 8 ? m->base : 5;
	for (unsigned n = 0; n < PC_MPU_TRACKS; n++) {
		struct PcMpuTrack* const t = &m->tracks[n];
		t->have = t->have <= 3 ? t->have : 0;
		t->status = t->status >= 0x80 && t->status < 0xf0 ? t->status : 0x90;
		t->full = t->full != 0;
	}
	for (unsigned n = 0; n < 8; n++) {
		m->statuses[n] = m->statuses[n] >= 0x80 && m->statuses[n] < 0xf0 ? m->statuses[n] : 0x90;
	}
	memset(m->reserved, 0, sizeof(m->reserved));
	if (pc->font) {
		gmLoaded(&pc->m.gm, pc->font);
	} else {
		gmPower(&pc->m.gm);
	}
	if (m->there == PC_MIDI_MT32 && pc->mt32) {
		mt32Loaded(&pc->m.mt32, pc->mt32);
	} else {
		memset(&pc->m.mt32, 0, sizeof(pc->m.mt32));
	}
}
