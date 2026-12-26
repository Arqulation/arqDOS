/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "inplace.h"
#include "keys.h"
#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The libretro core: the player's files, keyboard and picture.

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t logger;

static struct Pc pc;
static bool loaded;

// --- The player's files: a zip's, or one program on its own. Small ones are kept in memory once they've been read

enum { KEPT_MOST = 16 << 20 };
struct Member { struct InPlaceFile* file; uint8_t* kept; };
static struct InPlace* zip;
static struct InPlaceFile* single;
static const char* singleName;
static struct Member* members;
static unsigned memberCount;

static struct InPlaceFile* memberFile(unsigned n) {
	if (!members[n].file) {
		members[n].file = zip ? inPlaceMember(zip, (int) n) : single;
	}
	return members[n].file;
}
static const char* memberName(void* from, unsigned n) { return (void) from, zip ? inPlaceName(zip, (int) n) : singleName; }
static int64_t memberSize(void* from, unsigned n) {
	struct InPlaceFile* const f = memberFile(n);
	return (void) from, f ? inPlaceFileSize(f) : -1;
}
static bool memberRead(void* from, unsigned n, uint32_t at, void* to, uint32_t size) {
	(void) from;
	struct InPlaceFile* const f = memberFile(n);
	int64_t const whole = f ? inPlaceFileSize(f) : 0;
	if (!f || at + (int64_t) size > whole) {
		return false;
	}
	if (!members[n].kept && whole <= KEPT_MOST && (members[n].kept = malloc((size_t) whole))) {
		inPlaceFileRead(f, 0, members[n].kept, (size_t) whole);
	}
	if (members[n].kept) {
		memcpy(to, members[n].kept + at, size);
		return true;
	}
	return inPlaceFileRead(f, at, to, size);
}

static void closeFiles(void) {
	for (unsigned n = 0; n < memberCount; n++) {
		free(members[n].kept);
	}
	free(members);
	members = NULL;
	memberCount = 0;
	if (zip) {
		inPlaceClose(zip);
	}
	if (single) {
		inPlaceFileClose(single);
	}
	zip = NULL;
	single = NULL;
}

static bool openFiles(const char* path) {
	if (arqHasExtension(path, "zip")) {
		zip = inPlaceOpen(path);
		memberCount = zip ? (unsigned) inPlaceCount(zip) : 0;
	} else {
		single = inPlaceFileOpen(path);
		const char* const slash = strrchr(path, '/');
		singleName = slash ? slash + 1 : path;
		memberCount = single ? 1 : 0;
	}
	members = memberCount ? calloc(memberCount, sizeof(*members)) : NULL;
	return members != NULL;
}

// --- The keyboard: the XT's codes

static const struct KeysHeld heldKeys[] = {
	{ RETROK_ESCAPE, 0x01, -1 }, { RETROK_1, 0x02, -1 }, { RETROK_2, 0x03, -1 }, { RETROK_3, 0x04, -1 }, { RETROK_4, 0x05, -1 },
	{ RETROK_5, 0x06, -1 }, { RETROK_6, 0x07, -1 }, { RETROK_7, 0x08, -1 }, { RETROK_8, 0x09, -1 }, { RETROK_9, 0x0a, -1 },
	{ RETROK_0, 0x0b, -1 }, { RETROK_MINUS, 0x0c, -1 }, { RETROK_EQUALS, 0x0d, -1 }, { RETROK_BACKSPACE, 0x0e, -1 },
	{ RETROK_TAB, 0x0f, -1 }, { RETROK_q, 0x10, -1 }, { RETROK_w, 0x11, -1 }, { RETROK_e, 0x12, -1 }, { RETROK_r, 0x13, -1 },
	{ RETROK_t, 0x14, -1 }, { RETROK_y, 0x15, -1 }, { RETROK_u, 0x16, -1 }, { RETROK_i, 0x17, -1 }, { RETROK_o, 0x18, -1 },
	{ RETROK_p, 0x19, -1 }, { RETROK_LEFTBRACKET, 0x1a, -1 }, { RETROK_RIGHTBRACKET, 0x1b, -1 }, { RETROK_RETURN, 0x1c, -1 },
	{ RETROK_KP_ENTER, 0x1c, -1 }, { RETROK_LCTRL, 0x1d, -1 }, { RETROK_RCTRL, 0x1d, -1 }, { RETROK_a, 0x1e, -1 },
	{ RETROK_s, 0x1f, -1 }, { RETROK_d, 0x20, -1 }, { RETROK_f, 0x21, -1 }, { RETROK_g, 0x22, -1 }, { RETROK_h, 0x23, -1 },
	{ RETROK_j, 0x24, -1 }, { RETROK_k, 0x25, -1 }, { RETROK_l, 0x26, -1 }, { RETROK_SEMICOLON, 0x27, -1 }, { RETROK_QUOTE, 0x28, -1 },
	{ RETROK_BACKQUOTE, 0x29, -1 }, { RETROK_LSHIFT, 0x2a, -1 }, { RETROK_BACKSLASH, 0x2b, -1 }, { RETROK_z, 0x2c, -1 },
	{ RETROK_x, 0x2d, -1 }, { RETROK_c, 0x2e, -1 }, { RETROK_v, 0x2f, -1 }, { RETROK_b, 0x30, -1 }, { RETROK_n, 0x31, -1 },
	{ RETROK_m, 0x32, -1 }, { RETROK_COMMA, 0x33, -1 }, { RETROK_PERIOD, 0x34, -1 }, { RETROK_SLASH, 0x35, -1 },
	{ RETROK_KP_DIVIDE, 0x35, -1 }, { RETROK_RSHIFT, 0x36, -1 }, { RETROK_KP_MULTIPLY, 0x37, -1 }, { RETROK_LALT, 0x38, -1 },
	{ RETROK_RALT, 0x38, -1 }, { RETROK_SPACE, 0x39, -1 }, { RETROK_CAPSLOCK, 0x3a, -1 }, { RETROK_F1, 0x3b, -1 },
	{ RETROK_F2, 0x3c, -1 }, { RETROK_F3, 0x3d, -1 }, { RETROK_F4, 0x3e, -1 }, { RETROK_F5, 0x3f, -1 }, { RETROK_F6, 0x40, -1 },
	{ RETROK_F7, 0x41, -1 }, { RETROK_F8, 0x42, -1 }, { RETROK_F9, 0x43, -1 }, { RETROK_F10, 0x44, -1 }, { RETROK_NUMLOCK, 0x45, -1 },
	{ RETROK_SCROLLOCK, 0x46, -1 }, { RETROK_HOME, 0x47, -1 }, { RETROK_KP7, 0x47, -1 }, { RETROK_UP, 0x48, -1 }, { RETROK_KP8, 0x48, -1 },
	{ RETROK_PAGEUP, 0x49, -1 }, { RETROK_KP9, 0x49, -1 }, { RETROK_KP_MINUS, 0x4a, -1 }, { RETROK_LEFT, 0x4b, -1 },
	{ RETROK_KP4, 0x4b, -1 }, { RETROK_KP5, 0x4c, -1 }, { RETROK_RIGHT, 0x4d, -1 }, { RETROK_KP6, 0x4d, -1 }, { RETROK_KP_PLUS, 0x4e, -1 },
	{ RETROK_END, 0x4f, -1 }, { RETROK_KP1, 0x4f, -1 }, { RETROK_DOWN, 0x50, -1 }, { RETROK_KP2, 0x50, -1 }, { RETROK_PAGEDOWN, 0x51, -1 },
	{ RETROK_KP3, 0x51, -1 }, { RETROK_INSERT, 0x52, -1 }, { RETROK_KP0, 0x52, -1 }, { RETROK_DELETE, 0x53, -1 },
	{ RETROK_KP_PERIOD, 0x53, -1 }, { RETROK_UNKNOWN, 0, 0 },
};
static uint8_t pressed[0x54];

static void press(int key) { pressed[key] = 1; }

// The machine's state has which keys are down, so a state loaded with others held is put right in the next frame
static void readKeys(void) {
	memset(pressed, 0, sizeof(pressed));
	keysRead(input_state_cb, heldKeys, press);
	for (uint8_t n = 1; n < sizeof(pressed); n++) {
		if (pressed[n] != (pc.m.keyboard.down[n >> 3] >> (n & 7) & 1)) {
			pcKey(&pc, n, pressed[n]);
		}
	}
}

// --- The frontend

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	bool noGame = true;   // (a PC starts without one)
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &noGame);
	arqVfsSetup(cb);
	struct retro_log_callback log;
	logger = cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log) ? log.log : NULL;
}

void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void) cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }
void retro_init(void) {}
void retro_deinit(void) {}
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void) port, (void) device; }

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = "arqDOS";
	info->library_version = "0.1";
	info->valid_extensions = "zip|exe|com|bat";
	info->need_fullpath = true;    // (a zip can be a CD's size)
	info->block_extract = true;    // (a zip's files belong together)
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	info->geometry.base_width = info->geometry.max_width = PC_WIDTH;
	info->geometry.base_height = info->geometry.max_height = PC_HEIGHT;
	info->geometry.aspect_ratio = 4.f / 3.f;
	info->timing.fps = PC_CLOCK_RATE / PC_FRAME_CLOCKS;
	info->timing.sample_rate = PC_SOUND_RATE;
}

unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }

void retro_run(void) {
	input_poll_cb();
	readKeys();
	pcRunFrame(&pc);
	audio_batch_cb(pc.sound, pc.soundCount);
	video_cb(pc.picture, PC_WIDTH, PC_HEIGHT, PC_WIDTH * sizeof(uint32_t));
}

void retro_reset(void) { pcPower(&pc); }

// --- Games

bool retro_load_game(const struct retro_game_info* game) {
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	// (Read only, always: what a game writes is in the save file)
	arqSetFopen(arqVfsOpen);
	if (game && game->path && !openFiles(game->path)) {
		closeFiles();
		arqLoadError(environ_cb, logger, "arqDOS", "the game's file can't be read");
		return false;
	}
	struct PcContent const content = { .count = memberCount, .name = memberName, .size = memberSize, .read = memberRead };
	if (!pcCreate(&pc, 1 << 20) || !pcDiskGive(&pc, &content)) {
		pcDestroy(&pc);
		closeFiles();
		arqLoadError(environ_cb, logger, "arqDOS", "there isn't enough memory for the PC's");
		return false;
	}
	loaded = true;
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void) type, (void) info, (void) num;
	return false;
}

void retro_unload_game(void) {
	if (loaded) {
		pcDestroy(&pc);
		closeFiles();
	}
	loaded = false;
}

// --- Save states and memory

size_t retro_serialize_size(void) { return loaded ? pcStateSize(&pc) : 0; }

bool retro_serialize(void* data, size_t size) {
	if (!loaded || size < pcStateSize(&pc)) {
		return false;
	}
	// Run-ahead's states are only for this core as it runs, and made every frame
	enum retro_savestate_context context = RETRO_SAVESTATE_CONTEXT_NORMAL;
	if (environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) && context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE) {
		pcSaveQuick(&pc, data);
	} else {
		pcSaveState(&pc, data);
	}
	return true;
}

bool retro_unserialize(const void* data, size_t size) { return loaded && pcLoadState(&pc, data, size); }

void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index, (void) enabled, (void) code;
}

// The save file is what the game changed on drive C
void* retro_get_memory_data(unsigned id) {
	return !loaded ? NULL : id == RETRO_MEMORY_SYSTEM_RAM ? pc.ram : id == RETRO_MEMORY_SAVE_RAM ? pc.ram + pc.ramSize : NULL;
}
size_t retro_get_memory_size(unsigned id) {
	return !loaded ? 0 : id == RETRO_MEMORY_SYSTEM_RAM ? pc.ramSize : id == RETRO_MEMORY_SAVE_RAM ? PC_DISK_SIZE : 0;
}
