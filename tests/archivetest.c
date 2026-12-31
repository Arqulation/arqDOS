/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The core opens a game from a .zip and a .7z, and a CD from every kind of image, in archives too and each way the Archives option has: the
// program in them all is the same, so the picture has to be. What is damaged or has a file missing is refused with a message.

#include "libretro.h"
#include "archives.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static char folder[] = "/tmp/arqdos-archives-XXXXXX";
static const char* where;
static char said[1024];
static uint32_t sum;
static unsigned lit;

static void RETRO_CALLCONV report(enum retro_log_level level, const char* format, ...) {
	va_list list;
	va_start(list, format);
	if (level >= RETRO_LOG_WARN) {
		vsnprintf(said, sizeof(said), format, list);
	}
	va_end(list);
}
static bool RETRO_CALLCONV environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**) data = folder; return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback*) data)->log = report; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable* const v = data;
		v->value = !strcmp(v->key, "arq_dos_archives") ? where : NULL;
		return v->value != NULL;
	}
	default: return false;
	}
}
static void RETRO_CALLCONV picture(const void* data, unsigned width, unsigned height, size_t pitch) {
	if (data) {
		sum = 0;
		lit = 0;
		for (unsigned y = 0; y < height; y++) {
			const uint8_t* const row = (const uint8_t*) data + y * pitch;
			sum = (uint32_t) crc32(sum, row, width * 2);
			for (unsigned x = 0; x < width * 2; x++) {
				lit += row[x] != 0;
			}
		}
	}
}
static void RETRO_CALLCONV sample(int16_t l, int16_t r) { (void) l, (void) r; }
static size_t RETRO_CALLCONV samples(const int16_t* data, size_t frames) { return (void) data, frames; }
static void RETRO_CALLCONV poll(void) {}
static int16_t RETRO_CALLCONV input(unsigned port, unsigned device, unsigned index, unsigned id) { return (void) port, (void) device, (void) index, (void) id, 0; }

static bool (*load)(const struct retro_game_info*);
static void (*run)(void);
static void (*unload)(void);
static size_t (*stateSize)(void);
static bool (*stateSave)(void*, size_t);
static bool (*stateLoad)(const void*, size_t);

static uint32_t expected;
static bool good = true;

static void opens(const char* name) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	struct retro_game_info const game = { .path = path };
	said[0] = 0;
	bool ok = load(&game);
	if (ok) {
		for (unsigned n = 0; n < 200; n++) {
			run();
		}
		// (Two pictures: the cursor blinks)
		uint32_t seen = sum;
		for (unsigned n = 0; n < 40 && expected && seen != expected; n++) {
			run();
			seen = sum;
		}
		size_t const size = stateSize();
		void* const state = malloc(size);
		ok = lit > 200 && (!expected || seen == expected) && state && stateSave(state, size) && stateLoad(state, size);
		free(state);
		expected = expected ? expected : seen;
		run();
		unload();
	}
	good &= ok;
	printf("%-16s %-16s %s %s\n", name, where, ok ? "starts" : "WRONG", ok ? "" : said);
}
static void refuses(const char* name) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	struct retro_game_info const game = { .path = path };
	said[0] = 0;
	bool const opened = load(&game);
	if (opened) {
		unload();
	}
	good &= !opened && said[0];
	printf("%-16s %-16s %s %s\n", name, where, !opened && said[0] ? "refused" : "WRONG", said);
}
static void put(const char* name, const void* data, size_t size) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	FILE* const f = fopen(path, "wb");
	good &= f && fwrite(data, 1, size, f) == size;
	if (f) {
		fclose(f);
	}
}

int main(int count, char** arguments) {
	void* const core = count > 1 ? dlopen(arguments[1], RTLD_NOW | RTLD_LOCAL) : NULL;
	if (!core || !mkdtemp(folder)) {
		printf("usage: archivetest CORE (%s)\n", core ? "no folder" : dlerror());
		return 1;
	}
#define GET(to, name) *(void**) &to = dlsym(core, name)
	void (*setEnvironment)(retro_environment_t), (*setVideo)(retro_video_refresh_t), (*setSample)(retro_audio_sample_t);
	void (*setBatch)(retro_audio_sample_batch_t), (*setPoll)(retro_input_poll_t), (*setState)(retro_input_state_t), (*init)(void), (*deinit)(void);
	GET(setEnvironment, "retro_set_environment"); GET(setVideo, "retro_set_video_refresh"); GET(setSample, "retro_set_audio_sample");
	GET(setBatch, "retro_set_audio_sample_batch"); GET(setPoll, "retro_set_input_poll"); GET(setState, "retro_set_input_state");
	GET(init, "retro_init"); GET(deinit, "retro_deinit"); GET(load, "retro_load_game"); GET(run, "retro_run"); GET(unload, "retro_unload_game");
	GET(stateSize, "retro_serialize_size"); GET(stateSave, "retro_serialize"); GET(stateLoad, "retro_unserialize");
	setEnvironment(environment); setVideo(picture); setSample(sample); setBatch(samples); setPoll(poll); setState(input);
	init();
	for (const char* const* sub = (const char* const[]) { "cue", "ecm", "mds", "iso", "chd", NULL }; *sub; sub++) {
		char path[512];
		snprintf(path, sizeof(path), "%s/%s", folder, *sub);
		mkdir(path, 0700);
	}
	enum { FILES = sizeof(files) / sizeof(*files) };
	for (unsigned n = 0; n < FILES; n++) {
		uLongf size = files[n].whole;
		uint8_t* const data = malloc(size);
		if (!data || uncompress(data, &size, files[n].data, files[n].size) != Z_OK) {
			return 1;
		}
		put(files[n].name, data, size);
		if (!strcmp(files[n].name, "folder.7z") || !strcmp(files[n].name, "cd-cue.7z")) {
			char name[64];
			snprintf(name, sizeof(name), "short-%s", files[n].name);
			put(name, data, size / 2);
			// (its list is whole, and what it lists isn't)
			snprintf(name, sizeof(name), "bad-%s", files[n].name);
			memset(data + 40, 0x55, 60);
			put(name, data, size);
		}
		free(data);
	}
	static const char lone[] = "FILE \"none.bin\" BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:00:00\n";
	put("cue/lone.cue", lone, sizeof(lone) - 1);
	where = "In Place";
	for (unsigned n = 0; n < FILES; n++) {
		if (!strstr(files[n].name, ".bin") && !strstr(files[n].name, ".mdf")) {
			opens(files[n].name);
		}
	}
	for (const char* const* way = (const char* const[]) { "RAM", "RAM, compressed", "Storage", NULL }; *way; way++) {
		where = *way;
		opens("folder.7z");
		opens("cd-cue.zip");
		opens("cd-cue.7z");
		opens("cd-chd.zip");
		opens("cd-chd.7z");
	}
	where = "In Place";
	refuses("short-folder.7z");
	refuses("short-cd-cue.7z");
	refuses("bad-cd-cue.7z");
	refuses("bad-folder.7z");
	refuses("cue/lone.cue");
	refuses("none.7z");
	deinit();
	char command[64];
	snprintf(command, sizeof(command), "rm -r %s", folder);
	good &= !system(command);
	puts(good ? "archives: good" : "archives: WRONG");
	return !good;
}
