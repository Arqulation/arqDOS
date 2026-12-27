/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// A two-button serial mouse and its driver's INT 33h, by the interface Ralf Brown's Interrupt List describes. What the mouse
// sends arrives by IRQ 4; there is no serial port to find it at. The pointer is drawn in the card's memory, over what is kept of it.

#include "service.h"

#include <string.h>

enum { BUTTONS = 2, SIZE = 16 };

// A screen of the driver's coordinates: 640 across in every mode, and the lines there are, or 8 to a row of text
struct Screen {
	int width, height;
	unsigned across, down;           // the steps the positions have
	unsigned dot;                    // the coordinates to one of the picture's dots
	bool text;
};
static struct Screen screenOf(const struct Pc* pc) {
	uint8_t const mode = bda8(pc, 0x49);
	unsigned const wide = bda16(pc, 0x4a);
	if (mode < 4 || mode == 7) {
		unsigned const rows = pcHasEga(pc) ? bda8(pc, 0x84) + 1u : 25;
		return (struct Screen) { .width = 640, .height = (int) rows * 8, .across = wide == 40 ? 16 : 8, .down = 8, .dot = 1, .text = true };
	}
	unsigned const dot = mode == 4 || mode == 5 || mode == 9 || mode == 13 || mode == 19 ? 2 : mode == 8 ? 4 : 1;
	return (struct Screen) { .width = 640, .height = mode == 16 ? 350 : mode == 17 || mode == 18 ? 480 : 200, .across = dot, .down = 1, .dot = dot };
}

static int clamp(int at, int low, int high) { return at < low ? low : at > high ? high : at; }
static uint16_t column(const struct Pc* pc) { return (uint16_t) (pc->m.mouse.x & -(int) screenOf(pc).across); }
static uint16_t row(const struct Pc* pc) { return (uint16_t) (pc->m.mouse.y & -(int) screenOf(pc).down); }

// --- The pointer

static uint32_t under(const struct Pc* pc) {
	struct PcMouse const* const m = &pc->m.mouse;
	return pcCell(pc, m->page, (unsigned) m->drawnY / 8, (unsigned) m->drawnX / screenOf(pc).across);
}

static void lift(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	if (!m->drawn) {
		return;
	}
	m->drawn = 0;
	if (pc->m.ega.svga) {
		return;
	}
	struct Screen const s = screenOf(pc);
	if (s.text) {
		pcWrite8(pc, under(pc), m->kept[0]);
		pcWrite8(pc, under(pc) + 1, m->kept[1]);
		return;
	}
	for (int n = 0; n < SIZE * SIZE; n++) {
		int const x = m->drawnX + n % SIZE, y = m->drawnY + n / SIZE;
		if (x >= 0 && y >= 0 && x < s.width / (int) s.dot && y < s.height) {
			pcDot(pc, m->page, (unsigned) x, (unsigned) y, m->kept[n]);
		}
	}
}

static void place(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	lift(pc);
	struct Screen const s = screenOf(pc);
	int const left = column(pc) - (s.text ? 0 : m->hotX * (int) s.dot), top = row(pc) - (s.text ? 0 : m->hotY);
	int const right = left + (s.text ? (int) s.across : SIZE * (int) s.dot), bottom = top + (s.text ? 8 : SIZE);
	if (m->hidden || pc->m.ega.svga || (m->barred && left <= m->bar[2] && right > m->bar[0] && top <= m->bar[3] && bottom > m->bar[1])) {
		return;
	}
	m->drawn = 1;
	if (s.text) {
		m->drawnX = (int16_t) left;
		m->drawnY = (int16_t) top;
		uint32_t const at = under(pc);
		m->kept[0] = pcRead8(pc, at);
		m->kept[1] = pcRead8(pc, at + 1);
		uint16_t const cell = (uint16_t) (((m->kept[0] | m->kept[1] << 8) & m->textMasks[0]) ^ m->textMasks[1]);
		pcWrite8(pc, at, (uint8_t) cell);
		pcWrite8(pc, at + 1, (uint8_t) (cell >> 8));
		return;
	}
	m->drawnX = (int16_t) (left / (int) s.dot);
	m->drawnY = (int16_t) top;
	for (int n = 0; n < SIZE * SIZE; n++) {
		int const x = m->drawnX + n % SIZE, y = m->drawnY + n / SIZE;
		if (x < 0 || y < 0 || x >= s.width / (int) s.dot || y >= s.height) {
			continue;
		}
		uint8_t const was = pcDot(pc, m->page, (unsigned) x, (unsigned) y, -1);
		unsigned const bit = 0x8000u >> (n % SIZE);
		m->kept[n] = was;
		pcDot(pc, m->page, (unsigned) x, (unsigned) y, (m->masks[n / SIZE] & bit ? was : 0) ^ (m->masks[SIZE + n / SIZE] & bit ? 15 : 0));
	}
}

// --- What it starts with

static void range(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	struct Screen const s = screenOf(pc);
	m->low[0] = m->low[1] = 0;
	m->high[0] = (int16_t) (s.width - 1);
	m->high[1] = (int16_t) (s.height - 1);
	m->x = (int16_t) (s.width / 2);
	m->y = (int16_t) (s.height / 2);
}

static void reset(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	// An arrow, drawn by us: where the screen is cleared, and what is white of it
	static uint16_t const arrow[2 * SIZE] = {
		0x7fff, 0x3fff, 0x1fff, 0x0fff, 0x07ff, 0x03ff, 0x01ff, 0x00ff, 0x007f, 0x003f, 0x01ff, 0x10ff, 0x30ff, 0xf87f, 0xf87f, 0xfcff,
		0x0000, 0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7c00, 0x7e00, 0x7f00, 0x7c00, 0x6c00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0000,
	};
	lift(pc);
	uint8_t const buttons = m->buttons;
	*m = (struct PcMouse) { .buttons = buttons, .hidden = 1, .ratio = { 8, 16 }, .speed = { 50, 50, 64 }, .textMasks = { 0x77ff, 0x7700 } };
	memcpy(m->masks, arrow, sizeof(arrow));
	range(pc);
}

void pcMouseStart(struct Pc* pc) {
	pc->m.mouse.drawn = 0;
	reset(pc);
}

// The mode was changed: the pointer went with the old one's picture
void pcMouseMode(struct Pc* pc) {
	pc->m.mouse.drawn = 0;
	pc->m.mouse.hidden = 1;
	pc->m.mouse.page = 0;
	range(pc);
}

void pcMouseLoaded(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	m->drawn = m->drawn != 0;
	m->barred = m->barred != 0;
	m->buttons &= 3;
	m->sent &= 3;
	m->page &= 7;
	m->drawnX = (int16_t) clamp(m->drawnX, -300, 640);
	m->drawnY = (int16_t) clamp(m->drawnY, -300, 400);
	if (screenOf(pc).text) {
		m->drawnX = (int16_t) clamp(m->drawnX, 0, 639);
		m->drawnY = (int16_t) clamp(m->drawnY, 0, 399);
	}
	for (unsigned n = 0; n < 2; n++) {
		m->rest[n] = (int16_t) (m->ratio[n] ? m->rest[n] % (int) m->ratio[n] : 0);
	}
}

// --- What it sends

void pcMouse(struct Pc* pc, int dx, int dy, uint8_t buttons) {
	struct PcMouse* const m = &pc->m.mouse;
	m->sentX = (int16_t) clamp(m->sentX + dx, -4096, 4096);
	m->sentY = (int16_t) clamp(m->sentY + dy, -4096, 4096);
	m->sent = buttons & 3;
	if (m->sentX || m->sentY || m->sent != m->buttons) {
		i8259Line(&pc->m.pic, 4, true);
	}
}

static int moved(struct PcMouse* m, unsigned axis, int at, int mickeys) {
	int const ratio = m->ratio[axis] ? m->ratio[axis] : 8, all = m->rest[axis] + mickeys * 8, by = all / ratio;
	m->rest[axis] = (int16_t) (all - by * ratio);
	m->mickeys[axis] = (int16_t) (uint16_t) (m->mickeys[axis] + mickeys);
	return clamp(at + by, m->low[axis], m->high[axis]);
}

// IRQ 4: the program's own routine is called when it asked for this, and then or otherwise the end of ours
void pcMouseMoved(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	i8259Line(&pc->m.pic, 4, false);
	unsigned const changed = m->sent ^ m->buttons;
	unsigned why = m->sentX || m->sentY;
	m->x = (int16_t) moved(m, 0, m->x, m->sentX);
	m->y = (int16_t) moved(m, 1, m->y, m->sentY);
	m->buttons = m->sent;
	m->sentX = m->sentY = 0;
	for (unsigned n = 0; n < BUTTONS; n++) {
		if (changed >> n & 1) {
			struct PcMousePresses* const p = &m->presses[n][m->sent >> n & 1];
			p->count += p->count < 0x7fff;
			p->x = column(pc);
			p->y = row(pc);
			why |= (m->sent >> n & 1 ? 2u : 4u) << (2 * n);
		}
	}
	if (why & 1) {
		place(pc);
	}
	push16(pc, PC_ROM >> 4);
	push16(pc, PC_SERVICES + PC_MOUSE_END * PC_SERVICE_SIZE);
	if (why & m->mask) {
		push16(pc, m->handler[1]);
		push16(pc, m->handler[0]);
		AX = (uint16_t) (why & m->mask);
		BX = m->buttons;
		CX = column(pc);
		DX = row(pc);
		SI = (uint16_t) m->mickeys[0];
		DI = (uint16_t) m->mickeys[1];
	}
}

// --- INT 33h

void pcMouseService(struct Pc* pc) {
	struct PcMouse* const m = &pc->m.mouse;
	switch (AX) {
	case 0x00: case 0x21:
		reset(pc);
		AX = 0xffff;
		BX = BUTTONS;
		break;
	case 0x01:
		m->barred = 0;
		m->hidden -= m->hidden > 0;
		place(pc);
		break;
	case 0x02:
		m->hidden += m->hidden < 0xffff;
		lift(pc);
		break;
	case 0x03:
		BX = m->buttons;
		CX = column(pc);
		DX = row(pc);
		break;
	case 0x04:
		m->x = (int16_t) clamp((int16_t) CX, m->low[0], m->high[0]);
		m->y = (int16_t) clamp((int16_t) DX, m->low[1], m->high[1]);
		place(pc);
		break;
	case 0x05: case 0x06: {
		struct PcMousePresses* const p = &m->presses[BX < BUTTONS ? BX : 0][AX == 5];
		bool const there = BX < BUTTONS;
		AX = m->buttons;
		BX = there ? p->count : 0;
		CX = there ? p->x : 0;
		DX = there ? p->y : 0;
		p->count = there ? 0 : p->count;
		break;
	}
	case 0x07: case 0x08: {
		unsigned const axis = AX - 7;
		int const a = (int16_t) CX, b = (int16_t) DX;
		m->low[axis] = (int16_t) (a < b ? a : b);
		m->high[axis] = (int16_t) (a < b ? b : a);
		m->x = (int16_t) clamp(m->x, m->low[0], m->high[0]);
		m->y = (int16_t) clamp(m->y, m->low[1], m->high[1]);
		place(pc);
		break;
	}
	case 0x09:
		m->hotX = (int8_t) BL;
		m->hotY = (int8_t) CL;
		for (unsigned n = 0; n < 2 * SIZE; n++) {
			m->masks[n] = get16(pc, SEG(X86_ES), DX + 2 * n);
		}
		place(pc);
		break;
	case 0x0a:
		// (The card's own cursor isn't used: the character is shown the other way round instead)
		m->textMasks[0] = BX ? 0x77ff : CX;
		m->textMasks[1] = BX ? 0x7700 : DX;
		place(pc);
		break;
	case 0x0b:
		CX = (uint16_t) m->mickeys[0];
		DX = (uint16_t) m->mickeys[1];
		m->mickeys[0] = m->mickeys[1] = 0;
		break;
	case 0x0c: case 0x14: {
		uint16_t const mask = m->mask, offset = m->handler[0], segment = m->handler[1];
		m->mask = CX;
		m->handler[0] = DX;
		m->handler[1] = SEG(X86_ES);
		if (AX == 0x14) {
			CX = mask;
			DX = offset;
			setSegment(pc, X86_ES, segment);
		}
		break;
	}
	case 0x0f:
		m->ratio[0] = CX && CX < 0x8000 ? CX : 8;
		m->ratio[1] = DX && DX < 0x8000 ? DX : 16;
		m->rest[0] = m->rest[1] = 0;
		break;
	case 0x10:
		m->barred = 1;
		m->bar[0] = (int16_t) CX;
		m->bar[1] = (int16_t) DX;
		m->bar[2] = (int16_t) SI;
		m->bar[3] = (int16_t) DI;
		place(pc);
		break;
	case 0x13: m->speed[2] = DX ? DX : 64; break;     // (kept, but the player's own pointer has a speed of its own)
	case 0x15: BX = sizeof(*m); break;
	case 0x16:
		for (unsigned n = 0; n < sizeof(*m); n++) {
			put8(pc, SEG(X86_ES), DX + n, ((const uint8_t*) m)[n]);
		}
		break;
	case 0x17: {
		struct PcMouse const now = *m;
		lift(pc);
		for (unsigned n = 0; n < sizeof(*m); n++) {
			((uint8_t*) m)[n] = get8(pc, SEG(X86_ES), DX + n);
		}
		m->buttons = now.buttons;
		m->sent = now.sent;
		m->sentX = now.sentX;
		m->sentY = now.sentY;
		m->drawn = 0;
		pcMouseLoaded(pc);
		place(pc);
		break;
	}
	case 0x1a:
		m->speed[0] = BX;
		m->speed[1] = CX;
		m->speed[2] = DX;
		break;
	case 0x1b:
		BX = m->speed[0];
		CX = m->speed[1];
		DX = m->speed[2];
		break;
	case 0x1d:
		lift(pc);
		m->page = BX & 7;
		place(pc);
		break;
	case 0x1e: BX = m->page; break;
	case 0x24:
		BX = 0x0626;
		CX = 0x0204;                 // a serial one, at IRQ 4
		break;
	case 0x26: {
		struct Screen const s = screenOf(pc);
		BX = 0;
		CX = (uint16_t) (s.width - 1);
		DX = (uint16_t) (s.height - 1);
		break;
	}
	case 0x2a:
		AX = (uint16_t) -m->hidden;
		BX = (uint16_t) m->hotX;
		CX = (uint16_t) m->hotY;
		DX = 2;
		break;
	default: break;
	}
}
