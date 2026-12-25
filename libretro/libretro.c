/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

// The libretro core. So far the machine has no CPU: a game is found and its picture is black.

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t logger;

static struct Pc pc;
static bool loaded;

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
	if (game && game->path) {
		// (Read only, always: what a game writes will be kept beside the saves)
		FILE* f = fopen(game->path, "rb");
		f = f ? f : arqVfsOpen(game->path);
		if (!f) {
			arqLoadError(environ_cb, logger, "arqDOS", "the game's file can't be read");
			return false;
		}
		fclose(f);
	}
	if (!pcCreate(&pc, 1 << 20)) {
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

void* retro_get_memory_data(unsigned id) { return loaded && id == RETRO_MEMORY_SYSTEM_RAM ? pc.ram : NULL; }
size_t retro_get_memory_size(unsigned id) { return loaded && id == RETRO_MEMORY_SYSTEM_RAM ? pc.ramSize : 0; }
