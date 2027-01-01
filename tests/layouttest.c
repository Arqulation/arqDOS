/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// A known game's controller layout: a small program, under the names and sizes of files that have one, is run in the core with buttons held.
// It goes on putting what the joystick's port has at 0:4f0, and the keys are seen in the BIOS's buffer.

#include "libretro.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const uint8_t program[] = { 0xba, 0x01, 0x02, 0x31, 0xc0, 0x8e, 0xd8, 0xec, 0xa2, 0xf0, 0x04, 0xeb, 0xfa };
static char folder[] = "/tmp/arqdos-layouts-XXXXXX";
static const char* option;
static const char* chosen;
static unsigned held;            // a button, 16 and on the left stick's ways (up, down, left, right), 20 and on the right's; 99 none
static bool below;
enum { TYPES = 0x40 };
static char label[64];           // what the frontend is told of that button

static bool RETRO_CALLCONV environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) data = folder; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable* const v = data;
		v->value = option && !strcmp(v->key, option) ? chosen : NULL;
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
		label[0] = 0;
		for (const struct retro_input_descriptor* d = data; d->description; d++) {
			if (d->device == RETRO_DEVICE_JOYPAD && d->id == held) {
				snprintf(label, sizeof(label), "%s", d->description);
			}
		}
		return true;
	default: return false;
	}
}
static unsigned frame;
static void RETRO_CALLCONV picture(const void* data, unsigned width, unsigned height, size_t pitch) { (void) data, (void) width, (void) height, (void) pitch; }
static void RETRO_CALLCONV sample(int16_t l, int16_t r) { (void) l, (void) r; }
static size_t RETRO_CALLCONV samples(const int16_t* data, size_t frames) { return (void) data, frames; }
static void RETRO_CALLCONV poll(void) {}
static int16_t RETRO_CALLCONV input(unsigned port, unsigned device, unsigned index, unsigned id) {
	if (port || frame < 200) {
		return 0;
	}
	if (device == RETRO_DEVICE_ANALOG && held >= 16 && held < 24) {
		bool const ours = index == (held < 20 ? RETRO_DEVICE_INDEX_ANALOG_LEFT : RETRO_DEVICE_INDEX_ANALOG_RIGHT) &&
			id == ((held & 3) < 2 ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X);
		return !ours ? 0 : held & 1 ? 32767 : -32768;
	}
	// (The keyboard from Select, where L types: twice, as it doesn't close it)
	if (held == TYPES) {
		unsigned const now = frame < 203 ? RETRO_DEVICE_ID_JOYPAD_SELECT : (frame >= 215 && frame < 218) || (frame >= 225 && frame < 228) ? RETRO_DEVICE_ID_JOYPAD_L : 99;
		return device == RETRO_DEVICE_JOYPAD && id == now;
	}
	// (L opens the game's keys, and then A presses the first, or the one below it)
	if (held == RETRO_DEVICE_ID_JOYPAD_L) {
		unsigned const now = frame < 203 ? held : frame >= 215 && frame < 218 && below ? RETRO_DEVICE_ID_JOYPAD_DOWN : frame >= 225 && !option ? RETRO_DEVICE_ID_JOYPAD_A : 99;
		return device == RETRO_DEVICE_JOYPAD && id == now;
	}
	return device == RETRO_DEVICE_JOYPAD && id == held;
}

int main(int count, char** arguments) {
	void* const core = count > 1 ? dlopen(arguments[1], RTLD_NOW | RTLD_LOCAL) : NULL;
	if (!core || !mkdtemp(folder)) {
		printf("usage: layouttest CORE (%s)\n", core ? "no folder" : dlerror());
		return 1;
	}
#define GET(type, to, name) type; *(void**) &to = dlsym(core, name)
	GET(void (*setEnvironment)(retro_environment_t), setEnvironment, "retro_set_environment");
	GET(void (*setVideo)(retro_video_refresh_t), setVideo, "retro_set_video_refresh");
	GET(void (*setSample)(retro_audio_sample_t), setSample, "retro_set_audio_sample");
	GET(void (*setBatch)(retro_audio_sample_batch_t), setBatch, "retro_set_audio_sample_batch");
	GET(void (*setPoll)(retro_input_poll_t), setPoll, "retro_set_input_poll");
	GET(void (*setState)(retro_input_state_t), setState, "retro_set_input_state");
	GET(void (*init)(void), init, "retro_init");
	GET(bool (*load)(const struct retro_game_info*), load, "retro_load_game");
	GET(void (*run)(void), run, "retro_run");
	GET(void (*unload)(void), unload, "retro_unload_game");
	GET(const uint8_t* (*memory)(unsigned), memory, "retro_get_memory_data");
	setEnvironment(environment); setVideo(picture); setSample(sample); setBatch(samples); setPoll(poll); setState(input);
	init();

	enum { B = 0, SELECT = 2, A = 8, X = 9, L = 10, L_BELOW = L | 0x80, L3 = 14, LEFT_UP = 16, LEFT_LEFT = 18, RIGHT_UP = 20, NOTHING = 99, NO_STICK = 0xff, STICK = 0xf0 };
	static const struct { const char* file; unsigned size, held; const char* option; const char* chosen; uint16_t keys[2]; uint8_t port; const char* label; } tests[] = {
		// Two keys at once; the player's own key, and no layouts
		{ "GAME.COM", 35078, A, NULL, NULL, { 0x1071, 0x3920 }, NO_STICK, "Jump" },
		{ "game.com", 35078, A, NULL, NULL, { 0x1071, 0x3920 }, NO_STICK, "Jump" },
		{ "GAME.COM", 35078, A, "arq_dos_key_a", "F5", { 0x3f00 }, NO_STICK, "Key F5" },
		{ "GAME.COM", 35078, A, "arq_dos_layouts", "disabled", { 0x1c0d }, NO_STICK, "Key Return" },
		{ "GAME.COM", 35079, A, NULL, NULL, { 0x1c0d }, NO_STICK, "Key Return" },
		// A setup program has the usual keys
		{ "SETUP.EXE", 34864, A, NULL, NULL, { 0x1c0d }, NO_STICK, "Run/Backfire" },
		// Ctrl goes down before its letter. Select's is on L3, and on Select without the on-screen keyboard
		{ "PLAY.EXE", 2353, X, NULL, NULL, { 0x1910 }, NO_STICK, "Pause" },
		{ "PLAY.EXE", 2353, L3, NULL, NULL, { 0x1011 }, NO_STICK, "Quit to Title" },
		{ "PLAY.EXE", 2353, SELECT, NULL, NULL, { 0 }, NO_STICK, "On-Screen Keyboard" },
		{ "PLAY.EXE", 2353, SELECT, "arq_dos_osk", "disabled", { 0x1011 }, NO_STICK, "Quit to Title" },
		// The further keys of a wheel, five in two columns, and the player's own key
		{ "GAME.COM", 35078, L, NULL, NULL, { 0x1c0d }, NO_STICK, "Game Keys" },
		{ "GAME.COM", 35078, L_BELOW, NULL, NULL, { 0x0231 }, NO_STICK, "Game Keys" },
		{ "PLAY.EXE", 18929, L_BELOW, NULL, NULL, { 0x3e00 }, STICK, "Game Keys" },
		{ "GAME.COM", 35078, L, "arq_dos_key_l", "F5", { 0x3f00 }, NO_STICK, "Key F5" },
		{ "GAME.COM", 35078, L, "arq_dos_layouts", "disabled", { 0x0231 }, NO_STICK, "Key 1" },
		{ "GAME.COM", 35078, TYPES, "arq_dos_osk_thumbs", "buttons", { 0x2064, 0x2064 }, NO_STICK, "" },
		// Keys on the right stick, and the D-pad's on the left without a layout
		{ "PLAY.EXE", 15774, RIGHT_UP, NULL, NULL, { 0x4800 }, NO_STICK, "" },
		{ "GAME.COM", 35079, LEFT_LEFT, NULL, NULL, { 0x4b00 }, NO_STICK, "" },
		{ "GAME.COM", 35079, LEFT_LEFT, "arq_dos_key_left", "F5", { 0x3f00 }, NO_STICK, "" },
		// A joystick, and the option for one, which has the first buttons
		{ "START.COM", 1119, NOTHING, NULL, NULL, { 0 }, STICK, "" },
		{ "START.COM", 1119, B, NULL, NULL, { 0 }, STICK & ~0x10, "Fire" },
		{ "START.COM", 1119, B, "arq_dos_layouts", "disabled", { 0x3920 }, NO_STICK, "Key Space" },
		{ "START.COM", 1119, B, "arq_dos_joystick", "enabled", { 0 }, STICK & ~0x20, "Joystick Button 2" },
	};
	unsigned wrong = 0;
	for (unsigned n = 0; n < sizeof(tests) / sizeof(*tests); n++) {
		char path[512];
		snprintf(path, sizeof(path), "%s/%s", folder, tests[n].file);
		uint8_t* const data = calloc(1, tests[n].size);
		FILE* const f = fopen(path, "wb");
		if (!data || !f) {
			return 1;
		}
		memcpy(data, program, sizeof(program));
		fwrite(data, 1, tests[n].size, f);
		fclose(f);
		free(data);
		option = tests[n].option;
		chosen = tests[n].chosen;
		below = tests[n].held == L_BELOW;
		held = below ? L : tests[n].held;
		struct retro_game_info const game = { .path = path };
		if (!load(&game)) {
			return 1;
		}
		for (frame = 0; frame < (held == L || held == TYPES ? 232u : 210u); frame++) {
			run();
		}
		const uint8_t* const ram = memory(RETRO_MEMORY_SYSTEM_RAM);
		unsigned const keys = (unsigned) (ram[0x41c] - ram[0x41a]) / 2, wanted = !tests[n].keys[0] ? 0 : tests[n].keys[1] ? 2 : 1;
		const uint8_t* const buffer = ram + 0x400 + ram[0x41a];
		bool ok = keys == wanted && !strcmp(label, tests[n].label);
		for (unsigned k = 0; k < wanted && ok; k++) {
			ok = (buffer[k * 2] | buffer[k * 2 + 1] << 8) == tests[n].keys[k];
		}
		uint8_t const port = ram[0x4f0] | (tests[n].port == NO_STICK ? 0 : 0x0f);
		ok &= port == (tests[n].port == NO_STICK ? NO_STICK : tests[n].port | 0x0f);
		if (!ok) {
			printf("%s %u, button %u, %s: %u keys (%02x%02x %02x%02x), port %02x, \"%s\"\n", tests[n].file, tests[n].size, held, option ? option : "-", keys,
				buffer[1], buffer[0], buffer[3], buffer[2], ram[0x4f0], label);
			wrong++;
		}
		unload();
		remove(path);
	}
	rmdir(folder);
	printf("layouts: %u wrong\n", wrong);
	return wrong != 0;
}
