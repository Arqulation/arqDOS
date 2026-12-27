/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PC_MPU_H
#define PC_MPU_H

#include "gm.h"
#include "mt32.h"
#include <stdbool.h>
#include <stdint.h>

// Roland's MPU-401 at port 330h with IRQ 2, and what is at the other end of its MIDI cable

enum PcMidi { PC_MIDI_NONE, PC_MIDI_SYNTH, PC_MIDI_HOST, PC_MIDI_MT32, PC_MIDIS };   // no card, our own synthesizer, the host's output, an MT-32
enum { PC_MPU_TRACKS = 9, PC_MPU_CABLE = 256 };                       // (the last track is the conductor)

struct PcMpuTrack {
	uint8_t counter;                 // ticks to go
	uint8_t full;                    // there is something to do then
	uint8_t have, status;            // bytes of it so far, the timing's too, and the running status
	uint8_t bytes[4];                // the timing, and a message or a mark
};

struct PcMpu {
	uint64_t run;                    // the crystal's clock it has been run to
	uint64_t part;                   // of a tick
	uint64_t sent;                   // when the byte on the cable is out, 0 with none
	uint64_t shown;                  // when the next byte for the PC is there, 0 with none
	uint64_t busy;                   // it takes nothing from the PC before
	uint64_t samples;                // of the synthesizer's, made so far
	struct PcMpuTrack tracks[PC_MPU_TRACKS];
	uint8_t outs[32];                // for the PC
	uint8_t cable[PC_MPU_CABLE];
	uint8_t notes[16][16];           // that it has turned on, a bit each
	uint16_t cableAt, cableCount;
	uint16_t active, asks;           // tracks, a bit each: playing, and waiting to ask for data
	uint8_t there;
	uint8_t uart;
	uint8_t outCount, ready, data;   // the last is what the data port has, ready while it wasn't read
	uint8_t asking;                  // the track whose data comes next, from 1
	uint8_t command;                 // the one whose data comes next, or 0
	uint8_t want, statuses[8];       // how much of it, and the tracks' running statuses for D0h to D7h
	uint8_t conducted;               // that is the conductor's
	uint8_t playing, recording, conductor, toHost;   // switches
	uint8_t wanted;                  // the active tracks from the next start on
	uint8_t base, tempo, relative;   // ticks a beat in 24ths, beats a minute, and 64ths of that
	uint8_t every, since;            // quarters of the ticks from one FDh to the next, and ticks since
	uint8_t recorded;                // the record counter
	uint8_t system;                  // DFh's message is under way
	uint8_t message[3];              // D0h to D7h's
	uint8_t reserved[8];
};

struct Pc;
void pcMpuPower(struct Pc* pc);
void pcMpuLoaded(struct Pc* pc);
void pcMpuTo(struct Pc* pc, uint64_t now);
void pcMpuEnd(struct Pc* pc, uint64_t now);        // and the synthesizer's sound, added to the speaker's
uint64_t pcMpuNext(const struct Pc* pc);           // when it may have something for the PC next, UINT64_MAX never
bool pcMpuIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data);   // false: not one of its ports
void pcMpuOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now);
bool pcMpuLine(const struct Pc* pc);

#endif
