/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_PACKS_H
#define ARQ_DOS_PACKS_H
// The files of a .zip or .7z, read a piece at a time. A .zip's are read where they are; a .7z packs many files as one, so those are
// unpacked into memory together.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
struct Pack;
bool packIs(const char* path);
// NULL with why in error
struct Pack* packOpen(const char* path, char* error, size_t errorSize);
unsigned packCount(const struct Pack* p);
const char* packName(struct Pack* p, unsigned n);
int64_t packSize(struct Pack* p, unsigned n);          // -1 for a file that can't be read
bool packRead(struct Pack* p, unsigned n, uint64_t at, void* to, size_t size);
// Unpacks all of a .7z that isn't elsewhere, so that one that is damaged or too large says so when it's opened, not in the game
bool packReady(struct Pack* p, char* error, size_t errorSize);
// The .7z's files are in a folder already, unpacked with its discs: they are read there, by folder and name
void packElsewhere(struct Pack* p, const char* folder, FILE* (*open)(const char* path));
void packClose(struct Pack* p);
#endif
