/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_SERVICE_H
#define ARQ_DOS_SERVICE_H

// The BIOS and DOS services: our own, from public documentation. Interrupts lead to short routines in our ROM, each of
// which writes to a port of its own; the board then calls the service here, and the routine's IRET goes back to
// the program. Services work on the CPU's registers in PcState and on the frame the interrupt left on the stack, so a
// program can hook, chain and call them as it can the real ones. They take no time but the routines'.

#include "pc.h"

enum { PC_SERVICE_PORT = 0xe6, PC_SERVICES = 0xe000, PC_SERVICE_SIZE = 32, PC_SERVICE_WAIT = 24 };
enum PcServices {
	PC_BOOT, PC_SHELL, PC_DIVIDE, PC_TIMER, PC_KEYBOARD, PC_VIDEO, PC_EQUIPMENT, PC_MEMORY, PC_DISKS, PC_SERIAL, PC_CASSETTE,
	PC_KEYS, PC_PRINTER, PC_TIME, PC_DOS_END, PC_DOS, PC_XMS, PC_DOS_STAY, PC_FAST_OUT, PC_DOS_BREAK,
	PC_MULTIPLEX, PC_ABSOLUTE, PC_MOUSE, PC_MOUSE_IRQ, PC_EMS, PC_ABSOLUTE_WRITE, PC_CD_STRATEGY, PC_CD_INTERRUPT, PC_DELAY,
	PC_SERVICE_COUNT,
	// (PC_XMS's address ends in 00: some programs take what they were told of it, still in BL after a call that worked, for an error)
	PC_CRITICAL = PC_SERVICE_COUNT, PC_NOTHING, PC_NO_IRQ, PC_MOUSE_END, PC_MATHS,   // (these need nothing of ours)
	PC_COMMAND, PC_INVALID, PC_CLOCK_TICK, PC_ROUTINES,     // (services too, here because save states have the addresses of those before)
};

_Static_assert(!(PC_XMS * PC_SERVICE_SIZE & 0xff), "the address of PC_XMS");
enum { PC_UPPER_AT = 0x1a00 };                       // DOS's routine for a letter's capital, which programs are told of with the country
void pcServiceRom(uint8_t* rom);
void pcModelRom(struct Pc* pc);                      // what in it depends on the card: a Tandy 1000 says it is one
// The service whose routine has an instruction ending here, or -1
static inline int pcServiceAt(uint32_t ip) {
	uint32_t const n = (ip - PC_SERVICES) / PC_SERVICE_SIZE;
	return ip >= PC_SERVICES && (n < PC_SERVICE_COUNT || n == PC_COMMAND || n == PC_INVALID || n == PC_CLOCK_TICK) ? (int) n : -1;
}
void pcService(struct Pc* pc, int service);
enum { PC_WAIT_LEFT = 0x49c, PC_WAITING = 0x4a0 };                         // INT 15h's wait while a program goes on, in the BIOS's memory: 1 while there is one
void pcWaitOver(struct Pc* pc);

// The CPU's registers
typedef uint16_t __attribute__((may_alias)) PcHalf;
#define R16(n) (*(PcHalf*) &pc->m.cpu.r[n])
#define AX R16(X86_AX)
#define BX R16(X86_BX)
#define CX R16(X86_CX)
#define DX R16(X86_DX)
#define SI R16(X86_SI)
#define DI R16(X86_DI)
#define BP R16(X86_BP)
#define SP R16(X86_SP)
#define R8(n, high) (((uint8_t*) &pc->m.cpu.r[n])[high])
#define AL R8(X86_AX, 0)
#define AH R8(X86_AX, 1)
#define BL R8(X86_BX, 0)
#define BH R8(X86_BX, 1)
#define CL R8(X86_CX, 0)
#define CH R8(X86_CX, 1)
#define DL R8(X86_DX, 0)
#define DH R8(X86_DX, 1)
#define SEG(n) (pc->m.cpu.s[n])

// Where an address is, on a processor whose pages are turned about: a memory manager has upper memory from anywhere (0xffffffff: nowhere)
uint32_t pcPaged(const struct Pc* pc, uint32_t linear);
static inline uint32_t pcAt(const struct Pc* pc, uint16_t segment, uint32_t offset) {
	uint32_t at = ((uint32_t) segment << 4) + (offset & 0xffff);
	if (__builtin_expect(pc->m.cpu.cr0 >> 31, 0)) {
		at = pcPaged(pc, at);
		return pc->m.gate.a20 ? at : at & ~(1u << 20);
	}
	return at & (pc->m.gate.a20 ? 0x1fffff : 0xfffff);
}
static inline uint8_t get8(const struct Pc* pc, uint16_t segment, uint32_t offset) { return pcRead8(pc, pcAt(pc, segment, offset)); }
static inline uint16_t get16(const struct Pc* pc, uint16_t segment, uint32_t offset) {
	return (uint16_t) (get8(pc, segment, offset) | get8(pc, segment, offset + 1) << 8);
}
static inline void put8(struct Pc* pc, uint16_t segment, uint32_t offset, uint8_t data) { pcWrite8(pc, pcAt(pc, segment, offset), data); }
static inline void put16(struct Pc* pc, uint16_t segment, uint32_t offset, uint16_t data) {
	put8(pc, segment, offset, (uint8_t) data);
	put8(pc, segment, offset + 1, (uint8_t) (data >> 8));
}
static inline void setSegment(struct Pc* pc, unsigned n, uint16_t selector) {
	pc->m.cpu.s[n] = selector;
	pc->m.cpu.base[n] = (uint32_t) selector << 4;
}
static inline void push16(struct Pc* pc, uint16_t data) {
	SP = (uint16_t) (SP - 2);
	put16(pc, SEG(X86_SS), SP, data);
}
static inline uint16_t pop16(struct Pc* pc) {
	uint16_t const data = get16(pc, SEG(X86_SS), SP);
	SP = (uint16_t) (SP + 2);
	return data;
}
// The flags the program gets back
static inline void setFlag(struct Pc* pc, uint16_t flag, bool on) {
	uint16_t const flags = get16(pc, SEG(X86_SS), SP + 4u);
	put16(pc, SEG(X86_SS), SP + 4u, (uint16_t) (on ? flags | flag : flags & ~flag));
}
// Halts with interrupts on, and calls the service again after one: for a service that found nothing to give yet
void pcServiceAgain(struct Pc* pc, int service);
uint64_t pcBoardNow(void);                           // the clock in the middle of a frame

// The BIOS's data in segment 40h
static inline uint8_t bda8(const struct Pc* pc, unsigned at) { return get8(pc, 0x40, at); }
static inline uint16_t bda16(const struct Pc* pc, unsigned at) { return get16(pc, 0x40, at); }
static inline void setBda8(struct Pc* pc, unsigned at, uint8_t data) { put8(pc, 0x40, at, data); }
static inline void setBda16(struct Pc* pc, unsigned at, uint16_t data) { put16(pc, 0x40, at, data); }

// bios.c
uint8_t pcClockRead(const struct Pc* pc, uint8_t at);   // the AT's clock and calendar, by its registers
void pcType(struct Pc* pc, uint8_t character);       // as a teletype, on the page shown
void pcConsole(struct Pc* pc, uint8_t character);    // the same with ANSI.SYS's control codes, for DOS's CON
void pcSetMode(struct Pc* pc, uint8_t mode);
void pcSetCursor(struct Pc* pc, unsigned page, unsigned row, unsigned column);
bool pcKeyWaiting(const struct Pc* pc, uint16_t* key);   // the next one, still in the buffer
void pcKeyTaken(struct Pc* pc);
// video.c
void pcVideo(struct Pc* pc);
void pcCardRom(uint8_t* rom);                        // the EGA's: its fonts, and what programs know the card by
// vesa.c
void pcVesa(struct Pc* pc);                         // INT 10h, function 4Fh
void pcVesaRom(uint8_t* rom);
unsigned pcVideoStateSize(unsigned parts);
void pcVideoState(struct Pc* pc, unsigned parts, bool back);
// xms.c
void pcXmsStart(struct Pc* pc);
void pcXmsLoaded(struct Pc* pc);
void pcXms(struct Pc* pc);
uint32_t pcBlocksFree(const struct Pc* pc, uint32_t unit, uint32_t* all);
int pcBlockTake(struct Pc* pc, uint32_t size, uint32_t align, uint8_t use);
bool pcBlockResize(struct Pc* pc, struct PcXmsBlock* b, uint32_t size, uint32_t align);
// ems.c
void pcEms(struct Pc* pc);                           // INT 67h
void pcEmsLoaded(struct Pc* pc);
void pcMultiplex(struct Pc* pc);                     // INT 2Fh
bool pcExtendedMemory(struct Pc* pc);                // INT 15h, functions 87h and 88h: whether it was one of them
// The card's memory for a row and column of text, and a dot of the picture: its colour, and with one that isn't negative a new one
uint32_t pcCell(const struct Pc* pc, unsigned page, unsigned row, unsigned column);
uint8_t pcDot(struct Pc* pc, unsigned page, unsigned x, unsigned y, int color);
// mouse.c
void pcMouseStart(struct Pc* pc);
void pcMouseMode(struct Pc* pc);
void pcMouseLoaded(struct Pc* pc);
void pcMouseMoved(struct Pc* pc);
void pcMouseService(struct Pc* pc);                  // INT 33h
// floppy.c
enum { PC_FLOPPY_TABLE = 0xefc7 };                   // where IBM's BIOS has it
enum { PC_HARD_TABLE = 0x300 };                      // among the interrupt vectors nothing has
void pcFloppyService(struct Pc* pc);                 // INT 13h
bool pcFloppyBoot(struct Pc* pc);
void pcHardStart(struct Pc* pc);                    // at power-on: what memory says of the hard disk
uint32_t pcFloppySize(const struct Pc* pc, unsigned drive);   // of the image in it, 0 none
bool pcFloppySector(struct Pc* pc, unsigned drive, uint32_t sector, uint8_t data[512], bool write);
void pcFloppyRom(uint8_t* rom);
// cd.c
bool pcCdMultiplex(struct Pc* pc);                   // INT 2Fh, function 15h
void pcCdDriver(struct Pc* pc, bool strategy);
bool pcCdControl(struct Pc* pc, bool out);
void pcCdRom(uint8_t* rom);
// dos.c
void pcDosNewCd(struct Pc* pc);
// A path as programs know it, with its drive
void pcFull(const char* path, char out[PC_PATH + 3]);
// The current directory of a drive, from 0; NULL for one that isn't there
char* pcCurrent(struct Pc* pc, unsigned drive);
// Makes a directory the current one of its drive: false if there's none of the name
bool pcChangeTo(struct Pc* pc, const char* name);
// By whole paths: 0 or DOS's error
uint16_t pcFolder(struct Pc* pc, const char* path, bool make);   // or takes it away
uint16_t pcRename(struct Pc* pc, const char* from, const char* to);
void pcDosStart(struct Pc* pc);
void pcDosLoaded(struct Pc* pc);
void pcDosService(struct Pc* pc, int service);
void pcPrint(struct Pc* pc, const char* text);
// For the command line: 0, or DOS's error. The path is a whole one; the program's registers are set and the CPU's IRET starts it
uint16_t pcExecute(struct Pc* pc, const char* path, const char* tail);
// A name as a program gives it, made whole: 0, or DOS's error
uint16_t pcWhole(const struct Pc* pc, const char* name, char out[PC_PATH]);
// A line typed into PcDos.line: 1 it's all there, 0 not yet, -1 the program was stopped
int pcReadLine(struct Pc* pc, unsigned most);
// The command line's own stack, with a return to it
void pcShellFrame(struct Pc* pc);
enum { PC_MASTER_ENV = 0x90, PC_MASTER_ENV_SIZE = 0x200 };   // the variables' segment and room
bool pcMatches(const char* name, const char* pattern);
// shell.c
void pcShellStart(struct Pc* pc);
void pcShell(struct Pc* pc);
void pcShellOutput(struct Pc* pc, int file, uint32_t at);      // where the next program's output goes: a file, or nowhere (-1)
void pcShellOutputBack(struct Pc* pc);
// A program asked COMMAND.COM for it: 0 with the program started, 1 done already, or 2 no such program
int pcShellCommand(struct Pc* pc, const char* line);

#endif
