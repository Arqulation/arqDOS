/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cds.h"
#include "files.h"

#include <disc.h>
#include <inplace.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { MOST = 16 };
static struct Disc* discs[MOST];
static char labels[MOST][64];
static unsigned count, chosen;
static bool ejected;
static struct Archive* archive;
static struct Pc* machine;
static void (*other)(struct Disc* disc);   // or the other machine's

static bool hasKind(const char* path, const char* kinds) {
	char kind[8];
	for (; *kinds; kinds += strlen(kind) + (kinds[strlen(kind)] != 0)) {
		snprintf(kind, sizeof(kind), "%.*s", (int) strcspn(kinds, "|"), kinds);
		if (arqHasExtension(path, kind)) {
			return true;
		}
	}
	return false;
}
bool cdsIs(const char* path) { return hasKind(path, CDS_KINDS); }

static void add(struct Disc* disc, const char* path) {
	if (!disc || count == MOST) {
		discClose(disc);
		return;
	}
	const char* const slash = strrchr(path, '/');
	snprintf(labels[count], sizeof(labels[count]), "%s", slash ? slash + 1 : path);
	discs[count++] = disc;
}

static int byName(const void* a, const void* b) { return strcasecmp(*(const char* const*) a, *(const char* const*) b); }

static size_t folder(const char* name) {
	const char* const slash = strrchr(name, '/');
	return slash ? (size_t) (slash - name) + 1 : 0;
}

// Music in compressed files can be in the archive too
static FILE* openAny(const char* path) {
	FILE* const file = archiveFopen(path);
	return file ? file : arqVfsOpen(path);
}

static bool besideSheet(struct Pack* pack, const char* name) {
	bool found = false;
	for (unsigned i = 0; i < packCount(pack) && !found; i++) {
		const char* const other = packName(pack, i);
		found = hasKind(other, "cue|ccd|mds") && folder(other) == folder(name) && !strncmp(other, name, folder(name));
	}
	return found;
}

// The archive's sheets and .chd files, and the .iso and .ecm files in folders without a sheet (which else is about them)
static bool addPack(struct Pack* pack, const char* path, const struct CdsHow* how) {
	unsigned const all = packCount(pack);
	const char** const names = all ? calloc(all, sizeof(*names)) : NULL;
	unsigned found = 0;
	for (unsigned n = 0; n < all && names; n++) {
		const char* const name = packName(pack, n);
		bool image = hasKind(name, "cue|ccd|mds|chd") || (hasKind(name, "iso|ecm") && !besideSheet(pack, name));
		// (One disc can have sheets of two kinds)
		for (unsigned i = 0; i < all && image && hasKind(name, "ccd|mds"); i++) {
			const char* const other = packName(pack, i);
			image = !hasKind(other, "cue") || strlen(other) != strlen(name) || strncasecmp(other, name, strlen(name) - 3);
		}
		if (image) {
			names[found++] = name;
		}
	}
	if (!found) {
		free(names);
		return true;
	}
	char text[512];
	archive = archiveOpen(path, how->mode, how->folder, text, sizeof(text));
	if (!archive) {
		snprintf(how->said, how->saidSize, "%s", text);
		free(names);
		return false;
	}
	archiveDescribe(archive, how->said, how->saidSize);
	// Its image's path is where they all are, and then a name in the archive
	char where[8300];
	snprintf(where, sizeof(where), "%s", archiveImage(archive));
	size_t most = 0;
	for (unsigned n = 0; n < all; n++) {
		size_t const length = strlen(packName(pack, n)), whole = strlen(where);
		if (length > most && length < whole && !strcmp(where + whole - length, packName(pack, n)) && (where[whole - length - 1] == '/' || where[whole - length - 1] == '#')) {
			most = length;
		}
	}
	where[strlen(where) - most] = 0;
	packElsewhere(pack, where, openAny);
	qsort(names, found, sizeof(*names), byName);
	for (unsigned n = 0; n < found; n++) {
		char full[8300 + 1024];
		snprintf(full, sizeof(full), "%s%s", where, names[n]);
		add(discOpen(full), names[n]);
	}
	free(names);
	return true;
}

bool cdsOpen(const char* path, struct Pack* pack, const struct CdsHow* how) {
	arqSetFopen(openAny);
	how->said[0] = 0;
	if (pack) {
		return addPack(pack, path, how);
	}
	if (cdsIs(path)) {
		int const all = discCount(path);
		for (int n = 0; n < all && n < MOST; n++) {
			add(discOpenIndex(path, n), path);
		}
		return count != 0;
	}
	return true;
}

// --- Disk control

// A game with several floppies and no more than one CD has the disk in drive A changed instead. The machine knows which that is, as
// BOOT and the prompt change it too
enum { FLOPPIES = 64 };
static char images[FLOPPIES][PC_PATH];
static unsigned imageCount;

static unsigned inA(void) {
	unsigned n = 0;
	for (; n < imageCount && strcmp(images[n], machine->m.floppies.disks[0]); n++) {}
	return n;
}
static void put(void) {
	if (other) {
		other(ejected || chosen >= count ? NULL : discs[chosen]);
		return;
	}
	if (!imageCount) {
		pcCdInsert(machine, ejected || chosen >= count ? 0 : chosen + 1);
		return;
	}
	const char* const next = ejected || chosen >= imageCount ? NULL : images[chosen];
	if (next && !strcmp(next, machine->m.floppies.disks[1])) {
		// (It comes out of B, which gets the other)
		unsigned const other = inA();
		pcFloppyInsert(machine, 1, other < imageCount ? images[other] : NULL);
	}
	pcFloppyInsert(machine, 0, next);
}
static void look(void) {
	if (imageCount) {
		unsigned const now = inA();
		ejected = now == imageCount;
		chosen = ejected ? chosen : now;
	}
}
static bool RETRO_CALLCONV setEject(bool now) {
	look();
	if (ejected == now) {
		return true;
	}
	ejected = now;
	put();
	return true;
}
static bool RETRO_CALLCONV getEject(void) { return look(), ejected; }
static unsigned RETRO_CALLCONV getIndex(void) { return look(), chosen; }
static unsigned RETRO_CALLCONV getCount(void) { return imageCount ? imageCount : count; }
static bool RETRO_CALLCONV setIndex(unsigned n) {
	look();
	chosen = n < getCount() ? n : getCount();
	if (!ejected || !imageCount) {
		put();
	}
	return true;
}
static bool RETRO_CALLCONV replace(unsigned n, const struct retro_game_info* info) { return (void) n, (void) info, false; }
static bool RETRO_CALLCONV append(void) { return false; }
static bool RETRO_CALLCONV setInitial(unsigned n, const char* path) { return (void) n, (void) path, false; }
static bool RETRO_CALLCONV getPath(unsigned n, char* to, size_t size) { return n < getCount() && size && (snprintf(to, size, "%s", imageCount ? images[n] : labels[n]), true); }

static void offer(retro_environment_t environment) {
	static struct retro_disk_control_ext_callback ext = { setEject, getEject, getIndex, setIndex, getCount, replace, append, setInitial, getPath, getPath };
	static struct retro_disk_control_callback basic = { setEject, getEject, getIndex, setIndex, getCount, replace, append };
	unsigned version = 0;
	if (environment(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION, &version) && version >= 1) {
		environment(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &ext);
	} else {
		environment(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &basic);
	}
}

bool cdsGive(struct Pc* pc, retro_environment_t environment) {
	machine = pc;
	imageCount = 0;
	char last[PC_PATH] = "";
	while (count < 2 && imageCount < FLOPPIES && pcFloppyAfter(pc, last, last)) {
		memcpy(images[imageCount++], last, PC_PATH);
	}
	imageCount = imageCount > 1 ? imageCount : 0;
	if (count > 1 || imageCount) {
		offer(environment);
	}
	return !count || pcCdGive(pc, discs, count);
}

void cdsGiveTo(void (*insert)(struct Disc* disc), retro_environment_t environment) {
	other = insert;
	imageCount = 0;
	offer(environment);
	put();
}
unsigned cdsIn(void) { return ejected || chosen >= count ? 0 : chosen + 1; }
void cdsPut(unsigned number) {
	if (!other) {
		return;                      // (a game on floppies)
	}
	ejected = !number || number > count;
	chosen = ejected ? chosen : number - 1;
	put();
}
unsigned cdsCount(void) { return count; }

void cdsLoaded(void) {
	if (machine && count && !imageCount) {
		ejected = !machine->m.cd.disc;
		chosen = ejected ? chosen : machine->m.cd.disc - 1u;
	}
}

void cdsClose(void) {
	while (count) {
		discClose(discs[--count]);
	}
	if (archive) {
		archiveClose(archive);
	}
	archive = NULL;
	machine = NULL;
	other = NULL;
	chosen = 0;
	ejected = false;
}
