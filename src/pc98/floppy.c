/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98's floppy disks: one controller that's at either of two places, each with its own ports, interrupt and DMA channel, as the
// drives with 1 MB disks and those with 640 KB ones had before one drive read both. Port BEh says which, and how the disk is read.
//
// A 1.44 MB disk turns 300 times a minute where the 1 MB ones turn 360, with its cells as long; here it turns as they do, its cells
// closer together, and takes 5/6 as long to go round as it should.
#include "pc98.h"
#include <stdlib.h>

enum { PORT_1MB = 1, DISK_1MB = 2, MOTOR_CONTROLLED = 4 };                         // port BEh
enum { DENSE_SET = 0x10 };                                                        // port 4BEh
enum { RESET = 0x80, LOOK_READY = 0x40, MOTOR = 8, TIMER_ON = 4, TIMER_START = 1 };    // ports 94h and CCh
// (Bit 4 of the control ports, which the notes have as the DMA's, isn't needed: the BIOS reads 1 MB disks without it)
enum { COMMAND_UNDER_WAY = 0x10, EXECUTING = 0x20, TO_PROCESSOR = 0x40, READY = 0x80 };                      // the controller's status
enum {
	STEP = 8000,                 // nanoseconds: less than any byte takes, for none to be missed
	TIMER = 100000000,
	LOOK_BUSY = 1400, LOOK = 21000,   // clocks until it is looked at again: about 66 microseconds, and a millisecond
};

static unsigned channel(const struct Pc98Floppy* f) { return f->mode & PORT_1MB ? 2 : 3; }

// A drive set for 1.44 MB finds nothing on a 1 MB disk, and the other way round
static void density(struct Pc98* pc) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	unsigned const drive = f->chip.command[1] & 1;
	bool const isDense = f->mode & PORT_1MB && f->dense >> drive & 1;
	upd765Density(&f->chip, f->mode & DISK_1MB && (!pc->drives.disk[drive] || !arqDiskHigh(pc->drives.disk[drive]) || isDense == pc->denseDisk[drive]));
}

static void motor(struct Pc98* pc) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	bool const always = f->mode & PORT_1MB && !(f->mode & MOTOR_CONTROLLED);
	upd765Motor(&f->chip, always || f->control & MOTOR);
	density(pc);
	pc->drives.forced = f->control & LOOK_READY;     // (which is how the BIOS finds the drives there are, with nothing in them)
}

// What the drives are, which no state has: a machine can be given one before it was ever switched on
void pc98FloppyCreate(struct Pc98* pc) {
	for (unsigned n = 0; n < PC98_DRIVES; n++) {
		pc->drives.heads[n] = 2;
	}
	pc->drives.cylinders = ARQ_DISK_CYLINDERS;
	pc->drives.four = true;
	pc->drives.clock = 4000000;
}

void pc98FloppyPower(struct Pc98* pc) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	upd765Reset(&f->chip);
	f->mode = PORT_1MB | DISK_1MB;
	motor(pc);
}

// The DMA's side of the memory: the RAM, and the display's as the processor has it
static bool isPlain(const struct Pc98* pc, uint32_t at) {
	return at < PC98_LOW_RAM || (at >= 1 << 20 && at < pc->ramSize) || (pc->m.expanded && at >= 0xb0000 && at < 0xc0000);
}
static bool isDisplay(uint32_t at) { return at < 1 << 20 && pc98IsVideo(at); }
static bool isDeep(const struct Pc98* pc, uint32_t at) { return pc->m.video.deep && (at - 0xe0000 < PC98_PLANE || pc98DeepAt(pc, at) != UINT32_MAX); }
static uint8_t dmaRead(struct Pc98* pc, uint32_t at) {
	if (isPlain(pc, at)) {
		return pc->ram[at];
	}
	if (isDeep(pc, at)) {
		return pc98DeepRead(pc, at);
	}
	if (!isDisplay(at)) {
		return 0xff;
	}
	return pc98EgcOn(pc) && at >= 0xa8000 ? (uint8_t) pc98EgcRead(pc, at, 8) : pc98VideoRead(pc, at);
}
static void dmaWrite(struct Pc98* pc, uint32_t at, uint8_t data) {
	if (isPlain(pc, at)) {
		pc->ram[at] = data;
		pc98BoardWrote(pc, at, 1);
	} else if (isDeep(pc, at)) {
		pc98DeepWrite(pc, at, data);
	} else if (!isDisplay(at)) {
		return;
	} else if (pc98EgcOn(pc) && at >= 0xa8000) {
		pc98EgcWrite(pc, at, data, 8);
	} else {
		pc98VideoWrite(pc, at, data);
	}
}

// One byte between the disk and the memory, when the controller has one or wants one
static void transfer(struct Pc98* pc) {
	struct Pc98State* const m = &pc->m;
	struct Pc98Floppy* const f = &m->floppy;
	unsigned const n = channel(f);
	uint8_t const status = upd765Status(&f->chip);
	i8237Line(&m->dma, n, (status & (EXECUTING | READY)) == (EXECUTING | READY));
	if (i8237Next(&m->dma) == (int) n) {
		struct I8237Transfer const t = i8237Transfer(&m->dma, n);
		uint32_t const at = (uint32_t) m->banks[n] << 16 | t.address;
		if (status & TO_PROCESSOR) {
			uint8_t const data = upd765Read(&f->chip);
			if (t.kind == I8237_TO_MEMORY) {
				dmaWrite(pc, at, data);
			}
		} else {
			upd765Write(&f->chip, &pc->drives, t.kind == I8237_FROM_MEMORY ? dmaRead(pc, at) : 0xff);
		}
		uint16_t const next = m->dma.channels[n].address;
		if (m->bankModes[n] && !t.last && (next == 0 || next == 0xffff) && (uint16_t) (next ^ t.address) == 0xffff) {
			uint8_t const most = m->bankModes[n] == 3 ? 0xff : 15;
			m->banks[n] = (uint8_t) ((m->banks[n] & ~most) | ((m->banks[n] + (next ? -1 : 1)) & most));
		}
		if (t.last) {
			upd765Tc(&f->chip);
		}
	}
	i8237Line(&m->dma, n, false);
}

// Whether a command is being carried out: the bit for that comes on a little after it began, and until then nothing is asked for or given
static bool isBusy(const struct Pc98Floppy* f) {
	uint8_t const status = upd765Status(&f->chip);
	return status & EXECUTING || (status & (COMMAND_UNDER_WAY | READY)) == COMMAND_UNDER_WAY;
}

// (A clock is 47.5 ns)
void pc98FloppyRun(struct Pc98* pc, uint64_t to) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	uint64_t const time = to * 95 / 2;
	while (f->time < time) {
		uint64_t const left = time - f->time;
		bool const busy = isBusy(f);
		uint32_t const step = busy ? STEP : ARQ_DISK_TURN / 4;
		uint32_t const part = left < step ? (uint32_t) left : step;
		upd765Run(&f->chip, &pc->drives, part);
		f->time += part;
		if (busy && !f->byProcessor) {
			transfer(pc);
		}
	}
	if (f->timer && f->time >= f->timer) {
		f->timer = 0;
		f->timed = f->control & TIMER_ON;
	}
}

uint64_t pc98FloppyNext(const struct Pc98* pc) {
	struct Pc98Floppy const* const f = &pc->m.floppy;
	return (f->time * 2 + 94) / 95 + (isBusy(f) ? LOOK_BUSY : LOOK);
}

bool pc98FloppyInterrupt(const struct Pc98* pc, bool oneMb) {
	struct Pc98Floppy const* const f = &pc->m.floppy;
	if (oneMb != (bool) (f->mode & PORT_1MB)) {
		return false;
	}
	bool const moving = !f->byProcessor && isBusy(f);
	return f->timed || (!moving && upd765Interrupt(&f->chip));
}

static bool isOurs(const struct Pc98Floppy* f, uint16_t port) {
	unsigned const first = f->mode & PORT_1MB ? 0x90 : 0xc8;
	return port == first || port == first + 2 || port == first + 4;
}

bool pc98FloppyIn(struct Pc98* pc, uint16_t port, uint8_t* data) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	if (port == 0xbe) {
		*data = (uint8_t) (0xf8 | (f->mode & (PORT_1MB | DISK_1MB)));   // (it starts with 1 MB disks, and may be changed)
		return true;
	}
	if (port == 0x4be) {
		bool const can = f->mode & PORT_1MB && f->asked < PC98_DRIVES;
		*data = (uint8_t) (0xee | can << 4 | (can && f->dense >> f->asked & 1));
		return true;
	}
	if (!isOurs(f, port)) {
		return false;
	}
	switch (port & 6) {
	case 0: *data = upd765Status(&f->chip); break;
	case 2: *data = upd765Read(&f->chip); break;
	default: *data = f->mode & PORT_1MB ? 0x44 : 0x74; break;   // (the drives inside are the first two)
	}
	return true;
}

bool pc98FloppyOut(struct Pc98* pc, uint16_t port, uint8_t data) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	if (port == 0xbe) {
		f->mode = data & 7;
		motor(pc);
		return true;
	}
	if (port == 0x4be) {
		f->asked = data >> 5 & 3;
		if (data & DENSE_SET && f->asked < PC98_DRIVES) {
			f->dense = (uint8_t) ((f->dense & ~(1u << f->asked)) | (data & 1u) << f->asked);
			density(pc);
		}
		return true;
	}
	if (!isOurs(f, port)) {
		return false;
	}
	switch (port & 6) {
	case 0: break;
	case 2:
		// (The last bit of the SPECIFY command's says who moves the bytes, the DMA or the processor with an interrupt for each)
		if (f->specify) {
			f->byProcessor = --f->specify ? f->byProcessor : data & 1;
		} else if ((upd765Status(&f->chip) & (READY | TO_PROCESSOR | COMMAND_UNDER_WAY)) == READY && (data & 31) == 3) {
			f->specify = 2;
		}
		upd765Write(&f->chip, &pc->drives, data);
		density(pc);                 // (the drive may be another one now)
		break;
	default:
		if (data & RESET) {
			upd765Reset(&f->chip);
			f->specify = 0;
		}
		f->control = data;
		f->timed = 0;
		if (data & TIMER_START) {
			f->timer = f->time + TIMER;
		}
		motor(pc);
		break;
	}
	return true;
}

struct ArqDisk* pc98Disk(const uint8_t* image, size_t size) {
	size_t made = size;
	uint8_t* const own = pc98Image(image, size, &made);
	struct ArqDisk* const disk = arqDiskOpenHigh(own ? own : image, made);
	free(own);
	return disk;
}

// Whether a disk is one of 1.44 MB: more sectors of 512 bytes to a track than a 1 MB disk has room for, on two of its tracks
static bool isDense(struct ArqDisk* disk) {
	enum { MOST = 16 };
	for (unsigned cylinder = 1; cylinder < 3; cylinder++) {
		const struct ArqDiskTrack* const t = arqDiskTrack(disk, cylinder, 0);
		unsigned found = 0;
		uint64_t last = 0;
		uint32_t mark = 0;
		for (uint32_t n = 0; n < t->count && found <= MOST; n++) {
			last = last << 1 | (t->cells[n >> 3] >> (~n & 7) & 1);
			if (last == 0x4489448944895554) {   // three A1h without a clock, and FEh: a sector's ID, whose last byte is its size
				mark = n;
			} else if (mark && n == mark + 64) {
				unsigned size = 0;
				for (unsigned bit = 0; bit < 8; bit++) {
					size |= (unsigned) (last >> 2 * bit & 1) << bit;
				}
				found += size == 2;
				mark = 0;
			}
		}
		if (found <= MOST) {
			return false;
		}
	}
	return true;
}

void pc98Give(struct Pc98* pc, unsigned drive, struct ArqDisk* disk) {
	if (pc->drives.disk[drive] != disk) {
		pc->drives.disk[drive] = disk;
		pc->denseDisk[drive] = disk && arqDiskHigh(disk) && isDense(disk);
		density(pc);
		upd765Changed(&pc->m.floppy.chip, &pc->drives);
	}
}

void pc98FloppyLoaded(struct Pc98* pc) {
	struct Pc98Floppy* const f = &pc->m.floppy;
	f->time = pc->m.clock * 95 / 2;
	f->timer = f->timer && f->timer <= f->time + TIMER ? f->timer : 0;
	f->mode &= 7;
	f->dense &= 3;
	f->asked &= 3;
	f->specify = f->specify > 2 ? 0 : f->specify;
	upd765Loaded(&f->chip, &pc->drives);
	motor(pc);
}
