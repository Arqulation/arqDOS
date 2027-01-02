/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "inplace.h"
#include "keys.h"
#include "osk.h"
#include "cds.h"
#include "era.h"
#include "layouts.h"
#include "codes.h"
#include "nec.h"
#include "pc/pc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// The libretro core: the player's files, keyboard and picture.

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t logger;

static struct Pc pc;
static bool loaded;
static bool nec;                      // it's the PC-98 that is on, and not the PC

// --- The player's files: an archive's, or one program on its own. Small ones are kept in memory once they've been read

enum { KEPT_MOST = 16 << 20 };
static struct Pack* pack;
static struct InPlaceFile* single;
static const char* singleName;
static uint8_t** kept;
static unsigned memberCount;

static const char* memberName(void* from, unsigned n) { return (void) from, pack ? packName(pack, n) : singleName; }
static int64_t memberSize(void* from, unsigned n) { return (void) from, pack ? packSize(pack, n) : inPlaceFileSize(single); }
static bool readMember(unsigned n, uint32_t at, void* to, uint32_t size) {
	return pack ? packRead(pack, n, at, to, size) : inPlaceFileRead(single, at, to, size);
}
static bool memberRead(void* from, unsigned n, uint32_t at, void* to, uint32_t size) {
	int64_t const whole = memberSize(from, n);
	if (whole < 0 || at + (int64_t) size > whole) {
		return false;
	}
	if (!kept[n] && whole && whole <= KEPT_MOST && (kept[n] = malloc((size_t) whole)) && !readMember(n, 0, kept[n], (uint32_t) whole)) {
		free(kept[n]);
		kept[n] = NULL;
	}
	if (kept[n]) {
		memcpy(to, kept[n] + at, size);
		return true;
	}
	return readMember(n, at, to, size);
}

static void closeFiles(void) {
	for (unsigned n = 0; n < memberCount; n++) {
		free(kept[n]);
	}
	free(kept);
	kept = NULL;
	memberCount = 0;
	if (pack) {
		packClose(pack);              // (before the discs' archive, whose files it may have open)
	}
	cdsClose();
	if (single) {
		inPlaceFileClose(single);
	}
	pack = NULL;
	single = NULL;
}

static struct CdsHow archives(char* said, size_t size) {
	struct retro_variable v = { "arq_dos_archives", NULL };
	const char* const where = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value ? v.value : "";
	struct CdsHow how = { ARCHIVE_IN_PLACE, NULL, said, size };
	how.mode = !strcmp(where, "RAM") ? ARCHIVE_RAM : !strcmp(where, "RAM, compressed") ? ARCHIVE_RAM_COMPRESSED : !strcmp(where, "Storage") ? ARCHIVE_STORAGE : ARCHIVE_IN_PLACE;
	if (how.mode == ARCHIVE_STORAGE && !environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &how.folder)) {
		how.folder = NULL;
	}
	return how;
}

static bool openFiles(const char* path, const struct CdsHow* how) {
	snprintf(how->said, how->saidSize, "the game's file can't be read");
	if (cdsIs(path)) {
		bool const good = cdsOpen(path, NULL, how);
		snprintf(how->said, how->saidSize, "%s", good ? "" : "the disc can't be read: a file of it is missing or damaged");
		return good;
	}
	if (packIs(path)) {
		pack = packOpen(path, how->said, how->saidSize);
		memberCount = pack ? packCount(pack) : 0;
	} else {
		single = inPlaceFileOpen(path);
		const char* const slash = strrchr(path, '/');
		singleName = slash ? slash + 1 : path;
		memberCount = single ? 1 : 0;
	}
	kept = memberCount ? calloc(memberCount, sizeof(*kept)) : NULL;
	return kept && cdsOpen(path, pack, how) && (!pack || packReady(pack, how->said, how->saidSize));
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
	{ RETROK_SCROLLOCK, 0x46, -1 }, { RETROK_HOME, 0x47, -1 }, { RETROK_KP7, PAD_7, -1 }, { RETROK_UP, 0x48, -1 }, { RETROK_KP8, PAD_8, -1 },
	{ RETROK_PAGEUP, 0x49, -1 }, { RETROK_KP9, PAD_9, -1 }, { RETROK_KP_MINUS, 0x4a, -1 }, { RETROK_LEFT, 0x4b, -1 },
	{ RETROK_KP4, PAD_4, -1 }, { RETROK_KP5, 0x4c, -1 }, { RETROK_RIGHT, 0x4d, -1 }, { RETROK_KP6, PAD_6, -1 }, { RETROK_KP_PLUS, 0x4e, -1 },
	{ RETROK_END, 0x4f, -1 }, { RETROK_KP1, PAD_1, -1 }, { RETROK_DOWN, 0x50, -1 }, { RETROK_KP2, PAD_2, -1 }, { RETROK_PAGEDOWN, 0x51, -1 },
	{ RETROK_KP3, PAD_3, -1 }, { RETROK_INSERT, 0x52, -1 }, { RETROK_KP0, PAD_0, -1 }, { RETROK_DELETE, 0x53, -1 },
	{ RETROK_KP_PERIOD, PAD_POINT, -1 }, { RETROK_F11, KEY_F11, -1 }, { RETROK_F12, KEY_F12, -1 }, { RETROK_PAUSE, KEY_PAUSE, -1 }, { RETROK_UNKNOWN, 0, 0 },
};
static uint8_t pressed[KEY_CODES];

// The pad's buttons press keys the player picks, and there's a keyboard on the screen
static const struct KeysName keyNames[] = {
	{ "Escape", 0x01 }, { "Return", 0x1c }, { "Space", 0x39 }, { "Ctrl", 0x1d }, { "Alt", 0x38 }, { "Left Shift", 0x2a },
	{ "Right Shift", 0x36 }, { "Tab", 0x0f }, { "Backspace", 0x0e }, { "Up", 0x48 }, { "Down", 0x50 }, { "Left", 0x4b },
	{ "Right", 0x4d }, { "Home", 0x47 }, { "End", 0x4f }, { "Page Up", 0x49 }, { "Page Down", 0x51 }, { "Insert", 0x52 },
	{ "Delete", 0x53 }, { "Keypad 5", 0x4c }, { "Keypad -", 0x4a }, { "Keypad +", 0x4e }, { "Keypad *", 0x37 },
	{ "F1", 0x3b }, { "F2", 0x3c }, { "F3", 0x3d }, { "F4", 0x3e }, { "F5", 0x3f }, { "F6", 0x40 }, { "F7", 0x41 },
	{ "F8", 0x42 }, { "F9", 0x43 }, { "F10", 0x44 }, { "F11", KEY_F11 }, { "F12", KEY_F12 }, { "Pause", KEY_PAUSE }, { "1", 0x02 }, { "2", 0x03 }, { "3", 0x04 }, { "4", 0x05 },
	{ "5", 0x06 }, { "6", 0x07 }, { "7", 0x08 }, { "8", 0x09 }, { "9", 0x0a }, { "0", 0x0b }, { "A", 0x1e },
	{ "B", 0x30 }, { "C", 0x2e }, { "D", 0x20 }, { "E", 0x12 }, { "F", 0x21 }, { "G", 0x22 }, { "H", 0x23 },
	{ "I", 0x17 }, { "J", 0x24 }, { "K", 0x25 }, { "L", 0x26 }, { "M", 0x32 }, { "N", 0x31 }, { "O", 0x18 },
	{ "P", 0x19 }, { "Q", 0x10 }, { "R", 0x13 }, { "S", 0x1f }, { "T", 0x14 }, { "U", 0x16 }, { "V", 0x2f },
	{ "W", 0x11 }, { "X", 0x2d }, { "Y", 0x15 }, { "Z", 0x2c }, { "-", 0x0c }, { "=", 0x0d }, { "[", 0x1a },
	{ "]", 0x1b }, { ";", 0x27 }, { "'", 0x28 }, { "`", 0x29 }, { "\\", 0x2b }, { ",", 0x33 }, { ".", 0x34 },
	{ "/", 0x35 }, { "Caps Lock", 0x3a }, { "Num Lock", 0x45 }, { "Scroll Lock", 0x46 },
	{ "Keypad 0", PAD_0 }, { "Keypad 1", PAD_1 }, { "Keypad 2", PAD_2 }, { "Keypad 3", PAD_3 }, { "Keypad 4", PAD_4 }, { "Keypad 6", PAD_6 },
	{ "Keypad 7", PAD_7 }, { "Keypad 8", PAD_8 }, { "Keypad 9", PAD_9 }, { "Keypad .", PAD_POINT }, { "XFER (PC-98)", PC98_XFER }, { "NFER (PC-98)", PC98_NFER },
	{ "Mouse Left", MOUSE_LEFT }, { "Mouse Right", MOUSE_RIGHT },
	{ NULL, 0 },
};
// (With what each types while Shift is held)
static const struct OskKey keyboardKeys[] = {
	{ "ESC", 0, 0, 3, 0, 0x01 }, { "F1", 0, 3, 3, 0, 0x3b }, { "F2", 0, 6, 3, 0, 0x3c }, { "F3", 0, 9, 3, 0, 0x3d }, { "F4", 0, 12, 3, 0, 0x3e },
	{ "F5", 0, 15, 3, 0, 0x3f }, { "F6", 0, 18, 3, 0, 0x40 }, { "F7", 0, 21, 3, 0, 0x41 }, { "F8", 0, 24, 3, 0, 0x42 }, { "F9", 0, 27, 3, 0, 0x43 },
	{ "F10", 0, 30, 4, 0, 0x44 }, { "1\n!", 1, 0, 2, 0, 0x02 }, { "2\n@", 1, 2, 2, 0, 0x03 }, { "3\n#", 1, 4, 2, 0, 0x04 }, { "4\n$", 1, 6, 2, 0, 0x05 },
	{ "5\n%", 1, 8, 2, 0, 0x06 }, { "6\n\3", 1, 10, 2, 0, 0x07 }, { "7\n&", 1, 12, 2, 0, 0x08 }, { "8\n*", 1, 14, 2, 0, 0x09 },
	{ "9\n(", 1, 16, 2, 0, 0x0a }, { "0\n)", 1, 18, 2, 0, 0x0b }, { "-\n_", 1, 20, 2, 0, 0x0c }, { "=\n+", 1, 22, 2, 0, 0x0d },
	{ "\\\n|", 1, 24, 2, 0, 0x2b }, { "BS", 1, 26, 4, 0, 0x0e }, { "DEL", 1, 30, 4, 0, 0x53 }, { "TAB", 2, 0, 3, 0, 0x0f }, { "Q", 2, 3, 2, 0, 0x10 },
	{ "W", 2, 5, 2, 0, 0x11 }, { "E", 2, 7, 2, 0, 0x12 }, { "R", 2, 9, 2, 0, 0x13 }, { "T", 2, 11, 2, 0, 0x14 }, { "Y", 2, 13, 2, 0, 0x15 },
	{ "U", 2, 15, 2, 0, 0x16 }, { "I", 2, 17, 2, 0, 0x17 }, { "O", 2, 19, 2, 0, 0x18 }, { "P", 2, 21, 2, 0, 0x19 }, { "[\n\5", 2, 23, 2, 0, 0x1a },
	{ "]\n\6", 2, 25, 2, 0, 0x1b }, { "RETURN", 2, 27, 7, 0, 0x1c }, { "CTRL", 3, 0, 4, 0, 0x1d }, { "A", 3, 4, 2, 0, 0x1e }, { "S", 3, 6, 2, 0, 0x1f },
	{ "D", 3, 8, 2, 0, 0x20 }, { "F", 3, 10, 2, 0, 0x21 }, { "G", 3, 12, 2, 0, 0x22 }, { "H", 3, 14, 2, 0, 0x23 }, { "J", 3, 16, 2, 0, 0x24 },
	{ "K", 3, 18, 2, 0, 0x25 }, { "L", 3, 20, 2, 0, 0x26 }, { ";\n:", 3, 22, 2, 0, 0x27 }, { "'\n\"", 3, 24, 2, 0, 0x28 }, { "`\n\4", 3, 26, 4, 0, 0x29 },
	{ "INS", 3, 30, 4, 0, 0x52 }, { "SHIFT\n\1", 4, 0, 5, 0, 0x2a }, { "Z", 4, 5, 2, 0, 0x2c }, { "X", 4, 7, 2, 0, 0x2d }, { "C", 4, 9, 2, 0, 0x2e },
	{ "V", 4, 11, 2, 0, 0x2f }, { "B", 4, 13, 2, 0, 0x30 }, { "N", 4, 15, 2, 0, 0x31 }, { "M", 4, 17, 2, 0, 0x32 }, { ",\n<", 4, 19, 2, 0, 0x33 },
	{ ".\n>", 4, 21, 2, 0, 0x34 }, { "/\n?", 4, 23, 2, 0, 0x35 }, { "SHIFT\n\1", 4, 25, 5, 0, 0x36 }, { "CAPS", 4, 30, 4, 0, 0x3a },
	{ "ALT", 5, 0, 4, 0, 0x38 }, { "SPACE", 5, 4, 14, 0, 0x39 }, { "{", 5, 18, 2, 0, 0x4b }, { "~", 5, 20, 2, 0, 0x50 }, { "^", 5, 22, 2, 0, 0x48 },
	{ "}", 5, 24, 2, 0, 0x4d }, { "HOME", 5, 26, 4, 0, 0x47 }, { "END", 5, 30, 4, 0, 0x4f },
};
// The PC-98's own signs, as its BIOS gives them
static const struct OskKey necKeyboardKeys[] = {
	{ "ESC", 0, 0, 3, 0, 0x01 }, { "F1", 0, 3, 3, 0, 0x3b }, { "F2", 0, 6, 3, 0, 0x3c }, { "F3", 0, 9, 3, 0, 0x3d }, { "F4", 0, 12, 3, 0, 0x3e },
	{ "F5", 0, 15, 3, 0, 0x3f }, { "F6", 0, 18, 3, 0, 0x40 }, { "F7", 0, 21, 3, 0, 0x41 }, { "F8", 0, 24, 3, 0, 0x42 }, { "F9", 0, 27, 3, 0, 0x43 },
	{ "F10", 0, 30, 4, 0, 0x44 }, { "1\n!", 1, 0, 2, 0, 0x02 }, { "2\n\"", 1, 2, 2, 0, 0x03 }, { "3\n#", 1, 4, 2, 0, 0x04 }, { "4\n$", 1, 6, 2, 0, 0x05 },
	{ "5\n%", 1, 8, 2, 0, 0x06 }, { "6\n&", 1, 10, 2, 0, 0x07 }, { "7\n'", 1, 12, 2, 0, 0x08 }, { "8\n(", 1, 14, 2, 0, 0x09 },
	{ "9\n)", 1, 16, 2, 0, 0x0a }, { "0", 1, 18, 2, 0, 0x0b }, { "-\n=", 1, 20, 2, 0, 0x0c }, { "\3\n`", 1, 22, 2, 0, 0x0d },
	{ "\\\n|", 1, 24, 2, 0, 0x2b }, { "BS", 1, 26, 4, 0, 0x0e }, { "DEL", 1, 30, 4, 0, 0x53 }, { "TAB", 2, 0, 3, 0, 0x0f }, { "Q", 2, 3, 2, 0, 0x10 },
	{ "W", 2, 5, 2, 0, 0x11 }, { "E", 2, 7, 2, 0, 0x12 }, { "R", 2, 9, 2, 0, 0x13 }, { "T", 2, 11, 2, 0, 0x14 }, { "Y", 2, 13, 2, 0, 0x15 },
	{ "U", 2, 15, 2, 0, 0x16 }, { "I", 2, 17, 2, 0, 0x17 }, { "O", 2, 19, 2, 0, 0x18 }, { "P", 2, 21, 2, 0, 0x19 }, { "[\n\5", 2, 23, 2, 0, 0x1a },
	{ "]\n\6", 2, 25, 2, 0, 0x1b }, { "RETURN", 2, 27, 7, 0, 0x1c }, { "CTRL", 3, 0, 4, 0, 0x1d }, { "A", 3, 4, 2, 0, 0x1e }, { "S", 3, 6, 2, 0, 0x1f },
	{ "D", 3, 8, 2, 0, 0x20 }, { "F", 3, 10, 2, 0, 0x21 }, { "G", 3, 12, 2, 0, 0x22 }, { "H", 3, 14, 2, 0, 0x23 }, { "J", 3, 16, 2, 0, 0x24 },
	{ "K", 3, 18, 2, 0, 0x25 }, { "L", 3, 20, 2, 0, 0x26 }, { ";\n+", 3, 22, 2, 0, 0x27 }, { ":\n*", 3, 24, 2, 0, 0x28 }, { "@\n\4", 3, 26, 4, 0, 0x29 },
	{ "INS", 3, 30, 4, 0, 0x52 }, { "SHIFT\n\1", 4, 0, 5, 0, 0x2a }, { "Z", 4, 5, 2, 0, 0x2c }, { "X", 4, 7, 2, 0, 0x2d }, { "C", 4, 9, 2, 0, 0x2e },
	{ "V", 4, 11, 2, 0, 0x2f }, { "B", 4, 13, 2, 0, 0x30 }, { "N", 4, 15, 2, 0, 0x31 }, { "M", 4, 17, 2, 0, 0x32 }, { ",\n<", 4, 19, 2, 0, 0x33 },
	{ ".\n>", 4, 21, 2, 0, 0x34 }, { "/\n?", 4, 23, 2, 0, 0x35 }, { "SHIFT\n\1", 4, 25, 5, 0, 0x36 }, { "CAPS", 4, 30, 4, 0, 0x3a },
	{ "GRPH", 5, 0, 4, 0, 0x38 }, { "SPACE", 5, 4, 14, 0, 0x39 }, { "{", 5, 18, 2, 0, 0x4b }, { "~", 5, 20, 2, 0, 0x50 }, { "^", 5, 22, 2, 0, 0x48 },
	{ "}", 5, 24, 2, 0, 0x4d }, { "CLR", 5, 26, 4, 0, 0x47 }, { "HELP", 5, 30, 4, 0, 0x4f },
};
static const struct OskKey numberKeys[] = {
	{ "7", 0, 0, 2, 0, PAD_7 }, { "8", 0, 2, 2, 0, PAD_8 }, { "9", 0, 4, 2, 0, PAD_9 }, { "-", 0, 6, 2, 0, 0x4a },
	{ "4", 1, 0, 2, 0, PAD_4 }, { "5", 1, 2, 2, 0, 0x4c }, { "6", 1, 4, 2, 0, PAD_6 }, { "+", 1, 6, 2, 0, 0x4e },
	{ "1", 2, 0, 2, 0, PAD_1 }, { "2", 2, 2, 2, 0, PAD_2 }, { "3", 2, 4, 2, 0, PAD_3 }, { "*", 2, 6, 2, 0, 0x37 },
	{ "0", 3, 0, 4, 0, PAD_0 }, { ".", 3, 4, 2, 0, PAD_POINT }, { "PGUP", 0, 9, 5, 0, 0x49 }, { "PGDN", 1, 9, 5, 0, 0x51 },
	{ "NUM", 2, 9, 5, 0, 0x45 }, { "SCRL", 3, 9, 5, 0, 0x46 }, { "BS", 4, 0, 6, 0, 0x0e }, { "RETURN", 4, 6, 8, 0, 0x1c },
	{ "F11", 5, 0, 4, 0, KEY_F11 }, { "F12", 5, 4, 4, 0, KEY_F12 }, { "PAUSE", 5, 8, 6, 0, KEY_PAUSE },
};
static const struct OskPage keyboardPage = { "KEYBOARD", keyboardKeys, sizeof(keyboardKeys) / sizeof(*keyboardKeys), "BS", "RETURN" };
static const struct OskPage necKeyboardPage = { "KEYBOARD", necKeyboardKeys, sizeof(necKeyboardKeys) / sizeof(*necKeyboardKeys), "BS", "RETURN" };
static const struct OskKey necKeys[] = {
	{ "XFER", 0, 0, 5, 0, PC98_XFER }, { "NFER", 0, 5, 5, 0, PC98_NFER }, { "KANA", 1, 0, 5, 0, 0x45 }, { "GRPH", 1, 5, 5, 0, 0x38 },
	{ "STOP", 2, 0, 5, 0, 0x46 }, { "HELP", 2, 5, 5, 0, 0x4f }, { "BS", 3, 0, 5, 0, 0x0e }, { "RETURN", 3, 5, 5, 0, 0x1c },
};
static const struct OskPage necPage = { "PC-98", necKeys, sizeof(necKeys) / sizeof(*necKeys), "BS", "RETURN" };
// (The PC-98 has none of the last three)
static const struct OskPage necNumberPage = { "NUMBER PAD", numberKeys, sizeof(numberKeys) / sizeof(*numberKeys) - 3, "BS", "RETURN" };
static const struct OskPage numberPage = { "NUMBER PAD", numberKeys, sizeof(numberKeys) / sizeof(*numberKeys), "BS", "RETURN" };

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The PC's processor and cards." },
	{ "system_performance", "System: Performance", "What makes the emulation faster." },
	{ "pc98", "PC-98", "NEC's PC-9801, which is another machine than the PC." },
	{ "media", "Media and Saves", "How discs in archives are read." },
	{ "input", "Input", "The keyboard on the screen." },
	{ "input_keys", "Input: Keys", "The keys controller 1's buttons press, or the mouse's buttons. The right stick moves the mouse." },
	{ NULL, NULL, NULL },
};
static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_dos_machine", "Machine", NULL, "Automatic is the PC, and NEC's PC-98 for that machine's disk images (.d88, .fdi, .hdm, .fdd, .nfd, .hdi, .nhd), archives of them, and CDs and other files in a folder named pc98. The PC-98 needs BIOS.ROM, ITF.ROM and FONT.ROM in the folder np2kai of the system folder. Applies when a game is opened.", NULL,
		"system", { { "auto", "Automatic" }, { "pc", "PC" }, { "pc98", "PC-98" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_pc98_cpu", "PC-98 Processor", NULL, "The 80386 suits most games. The others are for games of about 1993 and later that are slow with it, and take a much faster device. Applies on Restart.", NULL,
		"pc98", { { "80386", "80386 (20 MHz)" }, { "80486", "80486 (33 MHz)" }, { "80486dx2", "80486 DX2 (66 MHz)" }, { NULL, NULL } }, "80386" },
	{ "arq_dos_pc98_drive2", "PC-98 Second Disk Drive", NULL, "The disk in the second drive. Automatic is the game's second disk, while that isn't in the first. Change the first drive's disk in the frontend's disk control. What a game writes is kept apart from its images, and there is a blank disk for it to save on.", NULL,
		"pc98", { { "auto", "Automatic" }, { "1", "Disk 1" }, { "2", "Disk 2" }, { "3", "Disk 3" }, { "4", "Disk 4" }, { "5", "Disk 5" }, { "6", "Disk 6" }, { "7", "Disk 7" }, { "8", "Disk 8" }, { "9", "Disk 9" }, { "10", "Disk 10" }, { "none", "Empty" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_pc98_hard", "PC-98 Hard Disk", NULL, "An empty one, for a DOS to be installed on from its own disks. It is a file in the save folder, the same for every game, so what is on it stays. Games on CD need one, with NEC's MS-DOS and its CD-ROM driver on it: after installing MS-DOS 6.2, choose the set-up disk in the frontend's disk control and type B: and then ARQSETUP, which does the rest (the colon is a US keyboard's apostrophe). Save states don't have it in them. A game's disk in the first drive starts before it. Needs D8000.ROM with the other ROMs. Applies when a game is opened.", NULL,
		"pc98", { { "none", "None" }, { "40", "40 MB" }, { "120", "120 MB" }, { NULL, NULL } }, "none" },
	{ "arq_dos_pc98_gdc", "PC-98 Graphics Clock", NULL, "A switch of the machine's own. A few later games ask for 5 MHz, and older ones are drawn wrong with it. Applies on Restart.", NULL,
		"pc98", { { "2.5", "2.5 MHz" }, { "5", "5 MHz" }, { NULL, NULL } }, "2.5" },
	{ "arq_dos_cpu", "Processor", NULL, "Automatic goes by the year in the file's name, as in Name (1993).zip: 8088 to 1986, 80286 to 1988, 80386 to 1991, 80486 DX2 to 1995, and DX4 after that. Without a year it is the 80386, or the DX2 for a game with a DOS extender. Choose another if a game runs too fast, too slowly or not at all. The Pentium is for the 3D games of 1996 and later, and a few of 1997 want MMX. From 66 MHz on it takes a fast device: choose no more than the game needs. Applies on Restart.", NULL,
		"system", { { "auto", "Automatic" }, { "8088", "8088 (4.77 MHz)" }, { "80286", "80286 (8 MHz)" }, { "80386", "80386 (33 MHz)" }, { "80486", "80486 DX (33 MHz)" }, { "80486dx2", "80486 DX2 (66 MHz)" }, { "80486dx4", "80486 DX4 (100 MHz)" }, { "pentium90", "Pentium (90 MHz)" }, { "pentium133", "Pentium (133 MHz)" }, { "pentium166", "Pentium (166 MHz)" }, { "pentium200", "Pentium (200 MHz)" }, { "mmx166", "Pentium MMX (166 MHz)" }, { "mmx233", "Pentium MMX (233 MHz)" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_memory", "Memory", NULL, "Automatic gives each processor what was usual with it: 1 MB with the 8088, 4 MB with the 80286, 16 MB with the 80386 and 80486, and 32 MB with the Pentium. A few 3D games want 64 MB. More memory makes save states larger. The 8088 and 80286 can't use more. Applies when a game is opened.", NULL,
		"system", { { "auto", "Automatic" }, { "8", "8 MB" }, { "16", "16 MB" }, { "32", "32 MB" }, { "64", "64 MB" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_menu", "Program List", NULL, "A game's files don't say which program starts it. The list of them comes first, with the likeliest marked, or the one you chose last. Or the likeliest starts by itself and the list comes when it ends: what you choose then starts by itself from then on. A game with one program has no list. Applies on Restart.", NULL,
		"system", { { "first", "At Every Start" }, { "after", "When a Program Ends" }, { "never", "Never" }, { NULL, NULL } }, "first" },
	{ "arq_dos_menu_view", "Program List View", NULL, "Folders has each program under its folder's name. One List has them all together, the likeliest first, with the folder beside each.", NULL,
		"system", { { "folders", "Folders" }, { "flat", "One List" }, { NULL, NULL } }, "folders" },
	{ "arq_dos_ems", "Expanded Memory", NULL, "Many games from about 1988 to 1994 use it, but a few refuse to start while it is there. Turn it off for those. A few more want the machine without any memory driver, and say so when they start. Not for the 8088. Applies on Restart.", NULL,
		"system", { { "enabled", "On" }, { "disabled", "Off" }, { "none", "Off, and No Extended Memory Driver" }, { NULL, NULL } }, "enabled" },
	{ "arq_dos_video", "Graphics Card", NULL, "Automatic is the VGA, or the Tandy for a game that comes with the Tandy 1000's own BASIC. VGA has 256 colors and up to 640x480, and shows nearly all EGA and CGA games too. EGA has 16 colors and takes less work. CGA has 4 colors, and suits a few early games better. Tandy is a Tandy 1000's, with 16 colors and three voices of sound for the games of the 1980s that know it; choose the 8088 or 80286 with it. Hercules is sharp and has one color. Applies on Restart.", NULL,
		"system", { { "auto", "Automatic" }, { "vga", "VGA" }, { "ega", "EGA" }, { "cga", "CGA" }, { "tandy", "Tandy" }, { "hercules", "Hercules" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_voodoo", "3dfx Voodoo", NULL, "A 3D card beside the VGA, for the games of 1996 to 1999 with a version for 3dfx or Glide. Choose the Pentium with it, or at least the 80486. Only with the VGA. Applies when a game is opened.", NULL,
		"system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_dos_rate", "Frame Rate", NULL, "VGA shows 70 pictures a second in most games, more than a 60 Hz screen can, so at 60 one in seven is left out. If your screen does 70 Hz or more, follow the graphics card for smoother movement. The screen may blink when a game changes modes.", NULL,
		"system", { { "60", "60 a Second" }, { "card", "Follow the Graphics Card" }, { NULL, NULL } }, "60" },
	{ "arq_dos_mono_display", "Hercules Display", NULL, "The color of the monochrome display. Only for the Hercules Graphics Card.", NULL,
		"system", { { "green", "Green" }, { "amber", "Amber" }, { "white", "White" }, { NULL, NULL } }, "green" },
	{ "arq_dos_cga_display", "CGA Display", NULL, "Composite shows the CGA as a television did. Some early games are made for its extra colors. Only for the CGA Graphics Card.", NULL,
		"system", { { "rgb", "RGB" }, { "composite", "Composite" }, { NULL, NULL } }, "rgb" },
	{ "arq_dos_sound", "Sound Card", NULL, "The Sound Blaster 16 plays what most games have for any of these. A few older games want one of the others. Games often have to be told which card there is in their own setup: port 220, DMA 1 and, for the 16, high DMA 5. Applies on Restart.", NULL,
		"system", { { "sb16", "Sound Blaster 16" }, { "sbpro", "Sound Blaster Pro" }, { "sb2", "Sound Blaster 2.0" }, { "adlib", "AdLib" }, { "none", "None" }, { NULL, NULL } }, "sb16" },
	{ "arq_dos_ultrasound", "Gravis Ultrasound", NULL, "A second sound card beside the other, with its own memory for instruments: port 240, DMA 3, and IRQ 5, or 7 when the other card has 5. Some games and most demos of the early 1990s sound best with it. Many games also need Gravis's own files in a ULTRASND folder. Not for the 8088 and 80286. Applies on Restart.", NULL,
		"system", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_dos_midi", "MIDI Music", NULL, "An MPU-401 at port 330 with IRQ 2, for games that have General MIDI, Roland or Sound Canvas in their setup. SoundFont plays it here, with a file you put in the system folder: arqDOS.sf2. The Roland MT-32 is what most games of 1988 to 1992 were written for, and the CM-32L is a later one with more sounds: each needs its two ROMs in the system folder, MT32_CONTROL.ROM and MT32_PCM.ROM, or CM32L_CONTROL.ROM and CM32L_PCM.ROM. MIDI Output sends it to the synthesizer chosen in the frontend's own settings. Applies on Restart.", NULL,
		"system", { { "disabled", "Off" }, { "soundfont", "SoundFont" }, { "mt32", "Roland MT-32" }, { "cm32l", "Roland CM-32L" }, { "output", "MIDI Output" }, { NULL, NULL } }, "disabled" },
	{ "arq_dos_sound_irq", "Sound Card IRQ", NULL, "The interrupt the Sound Blaster uses. It has to be what the game's setup says. Applies on Restart.", NULL,
		"system", { { "7", "7" }, { "5", "5" }, { NULL, NULL } }, "7" },
	{ "arq_dos_voodoo_thread", "Voodoo Drawing Thread", NULL, "The 3dfx Voodoo draws on another of the device's cores, which is faster and looks the same. Turn it off if that slows other things down. Applies on Restart.", NULL,
		"system_performance", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_dos_archives", "Archives", NULL, "How a disc in a .zip or .7z is read. In Place reads it from the archive as it is (a .7z, or a CHD inside, goes to RAM). RAM refuses a disc it has no room for; Compressed RAM needs about a quarter less. Programs in an archive aren't affected. Applies when a game next starts.", NULL,
		"media", { { "In Place", NULL }, { "RAM", NULL }, { "RAM, compressed", "Compressed RAM" }, { "Storage", NULL }, { NULL, NULL } }, "In Place" },
	{ "arq_dos_osk", "On-Screen Keyboard", NULL, "Select opens a keyboard on the screen. The sticks move over its halves and L2 and R2 type, or the D-pad and A. R3 moves it to the picture's other end. Y holds a key down, X deletes, Start is Return, L and R change the page. On a touch screen, type on the keys.", NULL,
		"input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_dos_osk_thumbs", "Two-Thumb Typing", NULL, "How two thumbs type on the on-screen keyboard. Buttons is for controllers without sticks: the D-pad and L type on the left half, A, B, X and Y and R on the right. L2 deletes, R2 holds a key down, Start changes the page.", NULL,
		"input", { { "sticks", "Sticks" }, { "buttons", "Buttons" }, { NULL, NULL } }, "sticks" },
	{ "arq_dos_osk_type", "Keyboard Typing Buttons", NULL, "Which buttons press the on-screen keyboard's highlighted keys. The other two then do what these did. Auto is L2 and R2 with sticks, and L and R with Two-Thumb Typing on Buttons.", NULL,
		"input", { { "auto", "Auto" }, { "l_r", "L and R" }, { "l2_r2", "L2 and R2" }, { NULL, NULL } }, "auto" },
	{ "arq_dos_osk_opacity", "Keyboard Opacity", NULL, "How much of the picture the on-screen keyboard's keys hide.", NULL,
		"input", { OSK_OPACITY_VALUES, { NULL, NULL } }, "50" },
	{ "arq_dos_osk_place", "Keyboard Position", NULL, "Where on the picture the on-screen keyboard is. Top is for what is shown or typed at the bottom.", NULL,
		"input", { { "bottom", "Bottom" }, { "top", "Top" }, { NULL, NULL } }, "bottom" },
	{ "arq_dos_joystick", "Joystick", NULL, "Plugs in a joystick: controller 1's left stick and D-pad move it, and A and B are its buttons instead of keys. Some games ask for it to be centered at their start.", NULL,
		"input", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_dos_layouts", "Controller Layouts", NULL, "Some 3,500 games have a layout of their own, made by the Keyb2Joypad Project, which is used for the buttons left at their default under Keys. What it has on Select is on L3. Where a game has further keys, L opens a list of them. Setup programs have the usual keys.", NULL,
		"input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_dos_key_up", "Key for D-Pad Up", "D-Pad Up", "The key controller 1's D-pad's up presses.", NULL, "input_keys", { { NULL, NULL } }, "Up" },
	{ "arq_dos_key_down", "Key for D-Pad Down", "D-Pad Down", "The key controller 1's D-pad's down presses.", NULL, "input_keys", { { NULL, NULL } }, "Down" },
	{ "arq_dos_key_left", "Key for D-Pad Left", "D-Pad Left", "The key controller 1's D-pad's left presses.", NULL, "input_keys", { { NULL, NULL } }, "Left" },
	{ "arq_dos_key_right", "Key for D-Pad Right", "D-Pad Right", "The key controller 1's D-pad's right presses.", NULL, "input_keys", { { NULL, NULL } }, "Right" },
	{ "arq_dos_key_a", "Key for A", "A", "The key controller 1's A button presses.", NULL, "input_keys", { { NULL, NULL } }, "Return" },
	{ "arq_dos_key_b", "Key for B", "B", "The key controller 1's B button presses.", NULL, "input_keys", { { NULL, NULL } }, "Space" },
	{ "arq_dos_key_x", "Key for X", "X", "The key controller 1's X button presses.", NULL, "input_keys", { { NULL, NULL } }, "Ctrl" },
	{ "arq_dos_key_y", "Key for Y", "Y", "The key controller 1's Y button presses.", NULL, "input_keys", { { NULL, NULL } }, "Alt" },
	{ "arq_dos_key_l", "Key for L", "L", "The key controller 1's L button presses.", NULL, "input_keys", { { NULL, NULL } }, "1" },
	{ "arq_dos_key_r", "Key for R", "R", "The key controller 1's R button presses.", NULL, "input_keys", { { NULL, NULL } }, "2" },
	{ "arq_dos_key_l2", "Key for L2", "L2", "The key controller 1's L2 button presses.", NULL, "input_keys", { { NULL, NULL } }, "Mouse Right" },
	{ "arq_dos_key_r2", "Key for R2", "R2", "The key controller 1's R2 button presses.", NULL, "input_keys", { { NULL, NULL } }, "Mouse Left" },
	{ "arq_dos_key_l3", "Key for L3", "L3", "The key controller 1's L3 button presses.", NULL, "input_keys", { { NULL, NULL } }, "F1" },
	{ "arq_dos_key_r3", "Key for R3", "R3", "The key controller 1's R3 button presses.", NULL, "input_keys", { { NULL, NULL } }, "F2" },
	{ "arq_dos_key_start", "Key for Start", "Start", "The key controller 1's Start button presses.", NULL, "input_keys", { { NULL, NULL } }, "Escape" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};
static struct retro_core_options_v2 options = { categories, optionDefinitions };
static const struct { unsigned id; const char* option; int key; } buttons[] = {
	{ RETRO_DEVICE_ID_JOYPAD_UP, "arq_dos_key_up", 0x48 },
	{ RETRO_DEVICE_ID_JOYPAD_DOWN, "arq_dos_key_down", 0x50 },
	{ RETRO_DEVICE_ID_JOYPAD_LEFT, "arq_dos_key_left", 0x4b },
	{ RETRO_DEVICE_ID_JOYPAD_RIGHT, "arq_dos_key_right", 0x4d },
	{ RETRO_DEVICE_ID_JOYPAD_A, "arq_dos_key_a", 0x1c },
	{ RETRO_DEVICE_ID_JOYPAD_B, "arq_dos_key_b", 0x39 },
	{ RETRO_DEVICE_ID_JOYPAD_X, "arq_dos_key_x", 0x1d },
	{ RETRO_DEVICE_ID_JOYPAD_Y, "arq_dos_key_y", 0x38 },
	{ RETRO_DEVICE_ID_JOYPAD_L, "arq_dos_key_l", 0x02 },
	{ RETRO_DEVICE_ID_JOYPAD_R, "arq_dos_key_r", 0x03 },
	{ RETRO_DEVICE_ID_JOYPAD_L2, "arq_dos_key_l2", MOUSE_RIGHT },
	{ RETRO_DEVICE_ID_JOYPAD_R2, "arq_dos_key_r2", MOUSE_LEFT },
	{ RETRO_DEVICE_ID_JOYPAD_L3, "arq_dos_key_l3", 0x3b },
	{ RETRO_DEVICE_ID_JOYPAD_R3, "arq_dos_key_r3", 0x3c },
	{ RETRO_DEVICE_ID_JOYPAD_START, "arq_dos_key_start", 0x01 },
};
enum { BUTTONS = sizeof(buttons) / sizeof(*buttons) };
static struct Layout layout;                                   // this game's, if it's a known one
static uint8_t controls[LAYOUT_CONTROLS][LAYOUT_KEYS];         // what each button and stick presses, from the options and the layout
static uint8_t usual[LAYOUT_CONTROLS];                         // and from the options alone, which a game's setup program has
static bool joystick;
// The layout's wheel, as a page of the on-screen keyboard
static struct OskKey gameKeys[LAYOUT_WHEEL_KEYS];
static char gameKeyLabels[LAYOUT_WHEEL_KEYS][40];
static struct OskPage gamePage = { "GAME KEYS", gameKeys, 0, NULL, NULL };
static bool gameKeysOnL, keyboardToo; // (L opens it, unless the player has a key there; and whether there's a keyboard after it)
static bool layoutStick;              // the layout has a joystick
static bool rightKeys;                // and keys on the right stick, which isn't the mouse then
enum { JOYSTICK_BUTTONS = 6 };        // (the first of the buttons are the joystick's when it's there)

static void giveOptions(void) {
	keysOptions(optionDefinitions, "arq_dos_key_", keyNames);
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options);
}

static uint8_t suits = PC_80386;   // the processor for this game, if the player leaves it to us (era.h)

static uint8_t chosenProcessor(void) {
	struct retro_variable processor = { "arq_dos_cpu", NULL };
	if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &processor) || !processor.value) {
		return suits;
	}
	static struct { const char* name; uint8_t processor; } const all[] = {
		{ "8088", PC_8088 }, { "80286", PC_80286 }, { "80386", PC_80386 }, { "80486", PC_80486 }, { "80486dx2", PC_80486DX2 }, { "80486dx4", PC_80486DX4 }, { "pentium90", PC_PENTIUM_90 }, { "pentium133", PC_PENTIUM_133 },
		{ "pentium166", PC_PENTIUM_166 }, { "pentium200", PC_PENTIUM_200 }, { "mmx166", PC_PENTIUM_MMX_166 }, { "mmx233", PC_PENTIUM_MMX_233 },
	};
	for (unsigned n = 0; n < sizeof(all) / sizeof(all[0]); n++) {
		if (!strcmp(processor.value, all[n].name)) {
			return all[n].processor;
		}
	}
	return suits;
}
// --- MIDI: the SoundFont or the MT-32's ROMs from the system folder, or the frontend's output

static uint8_t* fontData;
static struct GmFont font;
static struct Mt32Roms mt32Roms;
static int16_t* mt32Samples;
static bool fontTried, midiSent, cm32l, mt32Tried, mt32Old;
static struct retro_midi_interface midiOut;

static void midiByte(uint8_t data) {
	if (midiOut.write && midiOut.output_enabled && midiOut.output_enabled()) {
		midiSent |= midiOut.write(data, 0);
	}
}

// (Notes that are on would sound for ever)
static void midiQuiet(void) {
	for (uint8_t n = 0; pc.m.mpu.there == PC_MIDI_HOST && n < 16; n++) {
		midiByte((uint8_t) (0xb0 | n)), midiByte(0x7b), midiByte(0);
	}
	if (midiSent && midiOut.flush) {
		midiOut.flush();
	}
	midiSent = false;
}

static void midiSay(const char* text) {
	struct retro_message const message = { text, 360 };
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &message);
}

static void mt32Forget(void) {
	free(mt32Samples);
	mt32Samples = NULL;
	pc.mt32 = NULL;
	mt32Tried = false;
}

// (Only when the PC is switched on: the one that plays needs its own)
static void mt32Ready(void) {
	if (pc.midi != PC_MIDI_MT32 || (mt32Tried && mt32Old == !cm32l)) {
		return;
	}
	mt32Forget();
	mt32Tried = true;
	mt32Old = !cm32l;
	static char const* const names[2][2] = { { "MT32_CONTROL.ROM", "MT32_PCM.ROM" }, { "CM32L_CONTROL.ROM", "CM32L_PCM.ROM" } };
	size_t sizes[2] = { 0, 0 };
	uint8_t* roms[2];
	static char text[160];
	text[0] = 0;
	for (unsigned n = 0; n < 2; n++) {
		roms[n] = arqSystemFile(environ_cb, names[cm32l][n], &sizes[n]);
	}
	int const version = roms[0] ? mt32Version(roms[0], sizes[0]) : -1;
	if (!roms[0] || !roms[1]) {
		snprintf(text, sizeof(text), "The %s needs %s%s%s in the system folder: no MIDI music", cm32l ? "CM-32L" : "MT-32", roms[0] ? "" : names[cm32l][0],
			roms[0] || roms[1] ? "" : " and ", roms[1] ? "" : names[cm32l][1]);
	} else if (version < 0 || !mt32IsPcm(version, roms[1], sizes[1])) {
		snprintf(text, sizeof(text), "%s in the system folder isn't a known ROM of the %s: no MIDI music", names[cm32l][version >= 0], cm32l ? "CM-32L" : "MT-32");
	} else {
		mt32Samples = malloc(mt32PcmSize(version));
		if (mt32Samples && mt32Open(&mt32Roms, version, roms[0], sizes[0], roms[1], mt32Samples)) {
			pc.mt32 = &mt32Roms;
		}
	}
	if (text[0]) {
		midiSay(text);
	}
	free(roms[0]);
	free(roms[1]);
}

static void midiReady(void) {
	if (pc.midi == PC_MIDI_HOST && !midiOut.write && environ_cb(RETRO_ENVIRONMENT_GET_MIDI_INTERFACE, &midiOut)) {
		pc.midiSend = midiByte;
	}
	if (pc.midi != PC_MIDI_SYNTH || fontTried) {
		return;
	}
	fontTried = true;
	size_t size = 0;
	fontData = arqSystemFile(environ_cb, "arqDOS.sf2", &size);
	if (fontData && gmOpen(&font, fontData, size)) {
		pc.font = &font;
		return;
	}
	midiSay(fontData ? "arqDOS.sf2 in the system folder isn't a SoundFont 2 file: no MIDI music" :
		"MIDI music needs a SoundFont named arqDOS.sf2 in the system folder");
	free(fontData);
	fontData = NULL;
}

static bool suitsTandy;
static uint8_t chosenCard(void) {
	struct retro_variable video = { "arq_dos_video", NULL };
	bool const given = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &video) && video.value;
	return given && !strcmp(video.value, "tandy") ? PC_CARD_TANDY : given && !strcmp(video.value, "hercules") ? PC_CARD_HERC : given && !strcmp(video.value, "cga") ? PC_CARD_CGA : given && !strcmp(video.value, "ega") ? PC_CARD_EGA :
		(!given || !strcmp(video.value, "auto")) && suitsTandy ? PC_CARD_TANDY : PC_CARD_VGA;
}
static uint32_t chosenMemory(void) {
	int const processor = chosenProcessor();
	if (processor == PC_8088 || processor == PC_80286) {
		return processor == PC_8088 ? 1 << 20 : 4 << 20;
	}
	struct retro_variable v = { "arq_dos_memory", NULL };
	int const own = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value ? atoi(v.value) : 0;
	return (uint32_t) (own == 8 || own == 16 || own == 32 || own == 64 ? own : processor >= PC_PENTIUM_90 ? 32 : 16) << 20;
}
static bool wantsVoodoo(void) {
	struct retro_variable v = { "arq_dos_voodoo", NULL };
	return environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value && !strcmp(v.value, "enabled");
}
static void readInputOptions(void);
static void readOptions(void) {
	if (nec) {
		necOptions();
		readInputOptions();
		return;
	}
	struct retro_variable thread = { "arq_dos_voodoo_thread", NULL };
	pcVoodooThread(&pc, pc.voodooSize && !(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &thread) && thread.value && !strcmp(thread.value, "disabled")));
	pc.processor = chosenProcessor();
	struct retro_variable menu = { "arq_dos_menu", NULL };
	bool const listed = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &menu) && menu.value;
	pc.menu = listed && !strcmp(menu.value, "never") ? PC_MENU_NEVER : listed && !strcmp(menu.value, "after") ? PC_MENU_AFTER : PC_MENU_FIRST;
	struct retro_variable view = { "arq_dos_menu_view", NULL };
	pc.menuFlat = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &view) && view.value && !strcmp(view.value, "flat");
	struct retro_variable ems = { "arq_dos_ems", NULL };
	pc.noEms = 0;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &ems) && ems.value) {
		pc.noEms = !strcmp(ems.value, "disabled") ? 1 : !strcmp(ems.value, "none") ? 2 : 0;
	}
	struct retro_variable rate = { "arq_dos_rate", NULL };
	pc.ownRate = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &rate) && rate.value && !strcmp(rate.value, "card");
	struct retro_variable mono = { "arq_dos_mono_display", NULL };
	bool const colored = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &mono) && mono.value;
	pc.phosphor = colored && !strcmp(mono.value, "amber") ? PC_AMBER : colored && !strcmp(mono.value, "white") ? PC_WHITE : PC_GREEN;
	pc.card = chosenCard();
	static char const* const cards[] = { "none", "adlib", "sb2", "sbpro", "sb16" };
	struct retro_variable sound = { "arq_dos_sound", NULL };
	bool const chosen = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &sound) && sound.value;
	pc.soundCard = PC_SOUND_SB16;
	for (uint8_t n = 0; chosen && n < PC_SOUNDS; n++) {
		pc.soundCard = !strcmp(sound.value, cards[n]) ? n : pc.soundCard;
	}
	struct retro_variable irq = { "arq_dos_sound_irq", NULL };
	pc.soundIrq = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &irq) && irq.value && !strcmp(irq.value, "5") ? 5 : 7;
	struct retro_variable gravis = { "arq_dos_ultrasound", NULL };
	pc.gus = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &gravis) && gravis.value && !strcmp(gravis.value, "enabled");
	struct retro_variable midi = { "arq_dos_midi", NULL };
	bool const asked = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &midi) && midi.value;
	pc.midi = !asked ? PC_MIDI_NONE : !strcmp(midi.value, "soundfont") ? PC_MIDI_SYNTH : !strcmp(midi.value, "output") ? PC_MIDI_HOST :
		!strcmp(midi.value, "mt32") || !strcmp(midi.value, "cm32l") ? PC_MIDI_MT32 : PC_MIDI_NONE;
	cm32l = asked && !strcmp(midi.value, "cm32l");
	midiReady();
	struct retro_variable display = { "arq_dos_cga_display", NULL };
	pc.composite = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &display) && display.value && !strcmp(display.value, "composite");
	readInputOptions();
}

// The wheel's keys in a list, in two columns if there are many, in capitals as the keyboard's are
static void nameGameKeys(void) {
	unsigned count = 0;
	while (count < LAYOUT_WHEEL_KEYS && layout.binds[LAYOUT_WHEEL + count]) {
		count++;
	}
	for (unsigned n = 0; n < count; n++) {
		const struct LayoutBind* const bind = layout.binds[LAYOUT_WHEEL + n];
		char* const label = gameKeyLabels[n];
		snprintf(label, sizeof(gameKeyLabels[n]), "%s", bind->label);
		for (unsigned k = 0; !bind->label[0] && k < LAYOUT_KEYS && bind->keys[k]; k++) {
			const struct KeysName* name = keyNames;
			while (name->name && name->key != bind->keys[k]) {
				name++;
			}
			size_t const length = strlen(label);
			snprintf(label + length, sizeof(gameKeyLabels[n]) - length, "%s%s", k ? "+" : "", name->name ? name->name : "?");
		}
		for (char* c = label; *c; c++) {
			*c = *c >= 'a' && *c <= 'z' ? (char) (*c - 32) : strchr("^~{}", *c) ? ' ' : *c;
		}
		gameKeys[n] = (struct OskKey) { label, (uint8_t) (count > 4 ? n / 2 : n), count > 4 && n & 1 ? 10 : 0, 10, 0, GAME_KEY + n };
	}
	gamePage.count = count;
}

static void readInputOptions(void) {
	struct retro_variable osk = { "arq_dos_osk", NULL };
	bool const wanted = !environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &osk) || !osk.value || strcmp(osk.value, "disabled");
	struct retro_variable stick = { "arq_dos_joystick", NULL };
	joystick = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &stick) && stick.value && !strcmp(stick.value, "enabled");
	struct retro_variable made = { "arq_dos_layouts", NULL };
	bool const layouts = !environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &made) || !made.value || strcmp(made.value, "disabled");
	static const struct OskPage *const pages[] = { &gamePage, &keyboardPage, &numberPage }, *const necPages[] = { &necKeyboardPage, &necNumberPage, &necPage };
	bool const wheel = layouts && !nec && layout.binds[LAYOUT_WHEEL];
	oskUse(nec ? necPages : wheel ? pages : pages + 1, (wanted ? nec ? 3 : 2 : 0) + wheel);
	gameKeysOnL = wheel && keysOption(environ_cb, "arq_dos_key_l", keyNames, 0x02) == 0x02;
	keyboardToo = wanted;
	struct retro_variable thumbs = { "arq_dos_osk_thumbs", NULL };
	oskPadThumbs(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &thumbs) && thumbs.value && !strcmp(thumbs.value, "buttons"));
	struct retro_variable type = { "arq_dos_osk_type", NULL };
	char const* const by = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &type) && type.value ? type.value : "auto";
	oskTypeWith(!strcmp(by, "l_r") ? OSK_TYPE_L_R : !strcmp(by, "l2_r2") ? OSK_TYPE_L2_R2 : OSK_TYPE_AUTO);
	struct retro_variable opacity = { "arq_dos_osk_opacity", NULL };
	oskOpacity(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &opacity) && opacity.value ? (unsigned) atoi(opacity.value) : 50);
	struct retro_variable place = { "arq_dos_osk_place", NULL };
	oskAtTop(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &place) && place.value && !strcmp(place.value, "top"));
	static struct retro_input_descriptor d[BUTTONS + 6];
	static char texts[BUTTONS][48];
	unsigned count = 0;
	static char const* const stickTexts[JOYSTICK_BUTTONS] = { "Joystick Up", "Joystick Down", "Joystick Left", "Joystick Right", "Joystick Button 1", "Joystick Button 2" };
	memset(controls, 0, sizeof(controls));
	memset(usual, 0, sizeof(usual));
	const struct LayoutBind* const select = layouts ? layout.binds[RETRO_DEVICE_ID_JOYPAD_SELECT] : NULL;
	for (unsigned n = 0; n < BUTTONS; n++) {
		if (joystick && n < JOYSTICK_BUTTONS) {
			d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[n].id, stickTexts[n] };
			continue;
		}
		int const key = keysOption(environ_cb, buttons[n].option, keyNames, buttons[n].key);
		// The game's layout has the buttons the player left as they were. What it has on Select goes to L3, which no layout uses, as Select
		// is the on-screen keyboard's
		const struct LayoutBind* bind = layouts && key == buttons[n].key ? layout.binds[buttons[n].id] : NULL;
		bind = !bind && buttons[n].id == RETRO_DEVICE_ID_JOYPAD_L3 && key == buttons[n].key ? select : bind;
		uint8_t* const keys = controls[buttons[n].id];
		usual[buttons[n].id] = (uint8_t) (key > 0 ? key : 0);
		if (gameKeysOnL && buttons[n].id == RETRO_DEVICE_ID_JOYPAD_L) {
			d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, "Game Keys" };
			continue;
		}
		if (bind) {
			memcpy(keys, bind->keys, LAYOUT_KEYS);
		} else {
			keys[0] = usual[buttons[n].id];
		}
		if (bind && bind->label[0]) {
			snprintf(texts[n], sizeof(texts[n]), "%s", bind->label);
			d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[n].id, texts[n] };
			continue;
		}
		for (const struct KeysName* k = keyNames; k->name; k++) {
			if (keys[0] && k->key == keys[0]) {
				snprintf(texts[n], sizeof(texts[n]), k->key == MOUSE_LEFT || k->key == MOUSE_RIGHT ? "%s" : "Key %s", k->name);
				d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[n].id, texts[n] };
				break;
			}
		}
	}
	if (select && !wanted) {
		memcpy(controls[RETRO_DEVICE_ID_JOYPAD_SELECT], select->keys, LAYOUT_KEYS);
		d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, select->label[0] ? select->label : "Key" };
	}
	// The left stick is the D-pad too, unless the layout has something else there
	for (unsigned n = 0; n < 4 && !joystick; n++) {
		const struct LayoutBind* const bind = layouts && keysOption(environ_cb, buttons[n].option, keyNames, buttons[n].key) == buttons[n].key ? layout.binds[LAYOUT_LEFT_STICK + n] : NULL;
		usual[LAYOUT_LEFT_STICK + n] = usual[buttons[n].id];
		memcpy(controls[LAYOUT_LEFT_STICK + n], bind ? bind->keys : controls[buttons[n].id], LAYOUT_KEYS);
	}
	rightKeys = false;
	for (unsigned n = LAYOUT_RIGHT_STICK; n < LAYOUT_CONTROLS; n++) {
		if (layouts && layout.binds[n]) {
			memcpy(controls[n], layout.binds[n]->keys, LAYOUT_KEYS);
			rightKeys = true;
		}
	}
	layoutStick = false;
	for (unsigned n = 0; n < LAYOUT_CONTROLS * LAYOUT_KEYS; n++) {
		uint8_t const key = controls[n / LAYOUT_KEYS][n % LAYOUT_KEYS];
		layoutStick |= key >= STICK_UP && key <= STICK_2;
	}
	if (!rightKeys) {
		d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Mouse X" };
		d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Mouse Y" };
	}
	if (wanted) {
		d[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "On-Screen Keyboard" };
	}
	d[count] = (struct retro_input_descriptor) { 0 };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, d);
}

static void press(int key) { pressed[key] = 1; }
static void pressOsk(const struct OskKey* key) {
	if (key->code < GAME_KEY) {
		pressed[key->code] = 1;
		return;
	}
	const struct LayoutBind* const bind = layout.binds[LAYOUT_WHEEL + key->code - GAME_KEY];
	for (unsigned k = 0; bind && k < LAYOUT_KEYS && bind->keys[k]; k++) {
		pressed[bind->keys[k]] = 1;
	}
}
static bool button(unsigned id) { return input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, id) != 0; }

// Whether a stick is held one of its ways
static bool stickHeld(unsigned control) {
	unsigned const way = control & 3;
	int const at = input_state_cb(0, RETRO_DEVICE_ANALOG, control < LAYOUT_RIGHT_STICK ? RETRO_DEVICE_INDEX_ANALOG_LEFT : RETRO_DEVICE_INDEX_ANALOG_RIGHT,
		way < 2 ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X);
	return way & 1 ? at > 13000 : at < -13000;
}

static bool settingUp(void) { return !nec && pcSettingUp(&pc); }

static void readPad(void) {
	if (oskHas()) {
		// (L opens the game's keys and closes them, and isn't the keyboard's then. On the keyboard's other pages it is, for as long as
		// it's held)
		static bool lHeld, lOurs;
		bool const l = gameKeysOnL && button(RETRO_DEVICE_ID_JOYPAD_L);
		lOurs = l && (lHeld ? lOurs : oskPage() <= 0 && !pcMenuShown(&pc) && !settingUp());
		lHeld = l;
		oskFirstOnL(gameKeysOnL);
		oskStartOn(!gameKeysOnL ? -1 : lOurs || !keyboardToo ? 0 : 1);
		unsigned const held = oskButtons(input_state_cb, 0, (keyboardToo && button(RETRO_DEVICE_ID_JOYPAD_SELECT)) || lOurs);
		oskUpdate(lOurs ? held & ~(unsigned) (OSK_PREVIOUS | OSK_LEFT_PRESS | OSK_LATCH | OSK_ERASE) : held);
		oskForEachDown(pressOsk);
	}
	// (The list of programs takes the D-pad, A and Start whatever keys they are, or the joystick's)
	if (oskTakesPad()) {
		return;
	}
	if (!nec && pcMenuShown(&pc)) {
		for (unsigned n = 0; n < BUTTONS; n++) {
			if (button(buttons[n].id) || (n < 4 && stickHeld(LAYOUT_LEFT_STICK + n))) {
				press(buttons[n].key);
			}
		}
		return;
	}
	bool const setup = settingUp();
	for (unsigned n = 0; n < LAYOUT_CONTROLS; n++) {
		const uint8_t* const keys = setup ? &usual[n] : controls[n];
		if (keys[0] && (n < LAYOUT_LEFT_STICK ? button(n) : stickHeld(n))) {
			for (unsigned k = 0; k < (setup ? 1 : LAYOUT_KEYS) && keys[k]; k++) {
				press(keys[k]);
			}
		}
	}
}

static unsigned width = PC_WIDTH, height = PC_HEIGHT;   // what the frontend knows of

// The D-pad moves the joystick all the way
static uint8_t axis(unsigned id, unsigned less, unsigned more) {
	int at = input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, id);
	at = button(less) ? -32768 : button(more) ? 32767 : at;
	return (uint8_t) ((at + 32768) >> 8);
}
static void readJoystick(void) {
	if ((!joystick && !layoutStick) || oskTakesPad()) {
		pcJoystick(&pc, joystick || layoutStick, 128, 128, 0);
		return;
	}
	uint8_t const held = (uint8_t) (pressed[STICK_1] | pressed[STICK_2] << 1);
	if (!joystick) {
		// (As far as the left stick is moved, if it's that stick)
		int const x = controls[LAYOUT_LEFT_STICK + 2][0] == STICK_LEFT ? input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X) : 0;
		int const y = controls[LAYOUT_LEFT_STICK][0] == STICK_UP ? input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y) : 0;
		bool const stickX = x < -13000 || x > 13000, stickY = y < -13000 || y > 13000;
		pcJoystick(&pc, true, pressed[STICK_LEFT] && !stickX ? 0 : pressed[STICK_RIGHT] && !stickX ? 255 : (uint8_t) ((x + 32768) >> 8),
			pressed[STICK_UP] && !stickY ? 0 : pressed[STICK_DOWN] && !stickY ? 255 : (uint8_t) ((y + 32768) >> 8), held);
		return;
	}
	pcJoystick(&pc, true, axis(RETRO_DEVICE_ID_ANALOG_X, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT),
		axis(RETRO_DEVICE_ID_ANALOG_Y, RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN),
		(uint8_t) (button(RETRO_DEVICE_ID_JOYPAD_A) | button(RETRO_DEVICE_ID_JOYPAD_B) << 1 | held));
}

// The picture shows through the keyboard, and only what has changed of it is drawn anew, so the keyboard goes on a copy
static void drawOsk(void) {
	const uint32_t* const picture = nec ? necPicture() : pc.picture;
	unsigned const across = nec ? NEC_WIDTH : pc.width, down = nec ? necHeight() : pc.height;
	static uint32_t shown[PC_PICTURE_WIDTH * PC_PICTURE_HEIGHT];
	if (across != width || down != height) {
		struct retro_system_av_info info;
		retro_get_system_av_info(&info);
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &info.geometry);
		width = across;
		height = down;
	}
	if (!oskOpen()) {
		video_cb(picture, width, height, width * sizeof(uint32_t));
		return;
	}
	for (unsigned n = 0; n < width * height; n++) {
		shown[n] = picture[n] | 0xff000000;
	}
	oskDraw32(shown, width, width, height);
	video_cb(shown, width, height, width * sizeof(uint32_t));
}

// The machine's state has which keys are down, so a state loaded with others held is put right in the next frame
static void readKeys(void) {
	memset(pressed, 0, sizeof(pressed));
	keysRead(input_state_cb, heldKeys, press);
	readPad();
	if (nec) {
		return;
	}
	// (The PC's number pad has the arrows' codes)
	static const uint8_t pads[] = { 0x47, 0x48, 0x49, 0x4b, 0x4d, 0x4f, 0x50, 0x51, 0x52, 0x53 };
	for (unsigned n = 0; n < sizeof(pads); n++) {
		pressed[pads[n]] |= pressed[PAD_7 + n];
	}
	// (Of keys that change together, Ctrl, Shift and Alt go down first and come up last)
	for (unsigned pass = 0; pass < 2; pass++) {
		for (uint8_t n = 1; n < MOUSE_LEFT; n++) {
			bool const shifts = n == 0x1d || n == 0x2a || n == 0x36 || n == 0x38;
			if (pressed[n] != (pc.m.keyboard.down[n >> 3] >> (n & 7) & 1) && (pressed[n] == shifts) == !pass) {
				pcKey(&pc, n, pressed[n]);
			}
		}
	}
}

// The mouse, or the right stick: the further it's held the faster the pointer goes, across the screen in a second at most
static int stickSpeed(unsigned id) {
	int const at = input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, id), size = (at < 0 ? -at : at) >> 5;
	int const speed = size < 160 ? 0 : 1 + size * size * 10 / (1024 * 1024);
	return at < 0 ? -speed : speed;
}
static void readMouse(int* across, int* down, uint8_t* held) {
	// (While the keyboard is open the stick is its own, and so are the touches that a frontend gives as a mouse)
	if (oskTakesPad()) {
		*across = *down = *held = 0;
		return;
	}
	bool const keys = rightKeys && !settingUp();
	int const x = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X), y = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);
	bool const left = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) || pressed[MOUSE_LEFT];
	bool const right = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT) || pressed[MOUSE_RIGHT];
	*across = x + (keys ? 0 : stickSpeed(RETRO_DEVICE_ID_ANALOG_X));
	*down = y + (keys ? 0 : stickSpeed(RETRO_DEVICE_ID_ANALOG_Y));
	*held = (uint8_t) (left | right << 1);
}

static void runNec(void) {
	struct NecInput input = { .keys = pressed };
	readMouse(&input.x, &input.y, &input.buttons);
	if (joystick && !oskTakesPad()) {
		uint8_t const x = axis(RETRO_DEVICE_ID_ANALOG_X, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT);
		uint8_t const y = axis(RETRO_DEVICE_ID_ANALOG_Y, RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN);
		input.stick = (uint8_t) ((y < 64) | (y > 192) << 1 | (x < 64) << 2 | (x > 192) << 3 | button(RETRO_DEVICE_ID_JOYPAD_A) << 4 | button(RETRO_DEVICE_ID_JOYPAD_B) << 5);
	}
	necFrame(&input);
	size_t count;
	const int16_t* const sound = necSound(&count);
	audio_batch_cb(sound, count);
	drawOsk();
}

static void giveOptions(void);

// --- The frontend

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	bool noGame = true;   // (a PC starts without one)
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &noGame);
	giveOptions();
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
	info->library_version = "1.0.3";
	info->valid_extensions = "zip|7z|exe|com|bat|img|ima|" CDS_KINDS "|" NEC_DISKS;
	info->need_fullpath = true;    // (a zip can be a CD's size)
	info->block_extract = true;    // (a zip's files belong together)
}

static uint32_t ratedAs;       // a frame's clocks as the frontend knows them, 0 the usual
static unsigned otherFor;      // frames that weren't as long as that, one after another

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	info->geometry.base_width = loaded && nec ? NEC_WIDTH : loaded ? pc.width : PC_WIDTH;
	info->geometry.max_width = PC_PICTURE_WIDTH;
	info->geometry.base_height = loaded && nec ? necHeight() : loaded ? pc.height : PC_HEIGHT;
	info->geometry.max_height = PC_PICTURE_HEIGHT;
	info->geometry.aspect_ratio = 4.f / 3.f;
	info->timing.fps = loaded && nec ? necRate() : (double) PC_CLOCK_RATE / (ratedAs ? ratedAs : PC_FRAME_CLOCKS);
	info->timing.sample_rate = PC_SOUND_RATE;
}

unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }

void retro_run(void) {
	bool changed = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && changed) {
		readOptions();
	}
	input_poll_cb();
	readKeys();
	if (nec) {
		runNec();
		return;
	}
	int x, y;
	uint8_t held;
	readMouse(&x, &y, &held);
	pcMouse(&pc, x, y, held);
	readJoystick();
	pcRunFrame(&pc);
	// (A new rate can make the frontend set up its display again, so it has to have lasted)
	uint32_t const known = ratedAs ? ratedAs : PC_FRAME_CLOCKS, apart = pc.frameClocks > known ? pc.frameClocks - known : known - pc.frameClocks;
	otherFor = apart > known / 200 ? otherFor + 1 : 0;
	if (otherFor >= 20) {
		ratedAs = pc.frameClocks;
		otherFor = 0;
		struct retro_system_av_info info;
		retro_get_system_av_info(&info);
		environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
	}
	if (midiSent && midiOut.flush) {
		midiOut.flush();
		midiSent = false;
	}
	audio_batch_cb(pc.sound, pc.soundCount);
	drawOsk();
}

void retro_reset(void) {
	if (nec) {
		necReset();
		return;
	}
	midiQuiet();
	mt32Ready();
	pcPower(&pc);
}

// --- Games

// CDs and plain images don't say which machine they are for; the folder they are in can, or one that is in
static bool inNecFolder(const char* path) {
	static char const* const names[] = { "pc98", "pc9801", "pc9821", "necpc98", "necpc9801", "necpc9821" };
	if (!path || arqHasExtension(path, "exe") || arqHasExtension(path, "com") || arqHasExtension(path, "bat")) {
		return false;
	}
	char name[12];
	unsigned length = 0;
	for (; *path; path++) {
		if (*path == '/' || *path == '\\') {
			name[length < sizeof(name) ? length : 0] = 0;
			for (unsigned n = 0; n < sizeof(names) / sizeof(*names); n++) {
				if (!strcmp(name, names[n])) {
					return true;
				}
			}
			length = 0;
		} else if (isalnum((unsigned char) *path)) {
			if (length < sizeof(name)) {
				name[length] = (char) tolower((unsigned char) *path);
			}
			length++;
		}
	}
	return false;
}

bool retro_load_game(const struct retro_game_info* game) {
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	// (Read only, always: what a game writes is in the save file)
	arqSetFopen(arqVfsOpen);
	const char* const path = game ? game->path : NULL;
	struct retro_variable machine = { "arq_dos_machine", NULL };
	bool const chosen = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &machine) && machine.value;
	nec = !(chosen && !strcmp(machine.value, "pc")) && necIs(path, (chosen && !strcmp(machine.value, "pc98")) || inNecFolder(path));
	char said[512] = "";
	struct CdsHow const how = archives(said, sizeof(said));
	if (nec) {
		if (!necOpen(environ_cb, logger, path, &how)) {
			nec = false;
			return false;
		}
		readInputOptions();
		loaded = true;
		width = NEC_WIDTH;
		height = necHeight();
		return true;
	}
	if (game && game->path && !openFiles(game->path, &how)) {
		closeFiles();
		arqLoadError(environ_cb, logger, "arqDOS", "%s", said);
		return false;
	}
	if (said[0]) {
		struct retro_message const message = { said, 6 * 60 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &message);
	}
	struct PcContent const content = { .count = memberCount, .name = memberName, .size = memberSize, .read = memberRead, .title = path };
	suits = eraProcessor(path, &content);
	suitsTandy = eraTandy(&content);
	// (The memory is in the save states, whose size may not change while the game is open)
	bool ready = pcCreate(&pc, chosenMemory()) && pcVoodoo(&pc, wantsVoodoo());
	pc.card = chosenCard();          // (some games have a program for each)
	ready = ready && pcDiskGive(&pc, &content) && cdsGive(&pc, environ_cb);
	if (!ready) {
		pcDestroy(&pc);
		closeFiles();
		arqLoadError(environ_cb, logger, "arqDOS", "there isn't enough memory for the PC's");
		return false;
	}
	if (layoutFind(&layout, &content, pc.program) && logger) {
		logger(RETRO_LOG_INFO, "[arqDOS] There is a controller layout for this game\n");
	}
	nameGameKeys();
	readOptions();
	mt32Ready();
	pcPower(&pc);                    // (with the card just chosen)
	loaded = true;
	width = PC_WIDTH;
	height = PC_HEIGHT;
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void) type, (void) info, (void) num;
	return false;
}

void retro_unload_game(void) {
	if (loaded && nec) {
		necClose();
	} else if (loaded) {
		midiQuiet();
		pcVoodooThread(&pc, false);
		pcDestroy(&pc);
		closeFiles();
		free(fontData);
		fontData = NULL;
		pc.font = NULL;
		fontTried = false;
		mt32Forget();
	}
	loaded = false;
	layout = (struct Layout) { 0 };
	ratedAs = otherFor = 0;
	nec = false;
	oskUse(NULL, 0);
}

// --- Save states and memory

static size_t machineSize(void) { return nec ? necStateSize() : pcStateSize(&pc); }
size_t retro_serialize_size(void) { return loaded ? machineSize() + OSK_STATE_SIZE + (nec ? NEC_PLACE : 0) : 0; }

bool retro_serialize(void* data, size_t size) {
	if (!loaded || size < retro_serialize_size()) {
		return false;
	}
	if (nec) {
		oskSave((uint8_t*) data + machineSize());
		necPlace((uint8_t*) data + machineSize() + OSK_STATE_SIZE);
		return necSave(data);
	}
	// Run-ahead's states are only for this core as it runs, and made every frame
	enum retro_savestate_context context = RETRO_SAVESTATE_CONTEXT_NORMAL;
	if (environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) && context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE) {
		pcSaveQuick(&pc, data);
	} else {
		pcSaveState(&pc, data);
	}
	oskSave((uint8_t*) data + pcStateSize(&pc));
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	size_t const own = loaded ? machineSize() : 0;
	if (!loaded || size < own + OSK_STATE_SIZE || !(nec ? necLoad(data, own) : pcLoadState(&pc, data, size))) {
		return false;
	}
	oskLoad((const uint8_t*) data + own, OSK_STATE_SIZE);
	if (nec) {
		necGo(size >= own + OSK_STATE_SIZE + NEC_PLACE ? (const uint8_t*) data + own + OSK_STATE_SIZE : NULL);
	} else {
		cdsLoaded();
	}
	return true;
}

void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index, (void) enabled, (void) code;
}

// The save file is what the game changed on drive C, or what the PC-98's battery keeps
void* retro_get_memory_data(unsigned id) {
	size_t size;
	if (loaded && nec) {
		return necMemory(id, &size);
	}
	return !loaded ? NULL : id == RETRO_MEMORY_SYSTEM_RAM ? pc.ram : id == RETRO_MEMORY_SAVE_RAM ? pc.ram + pc.ramSize : NULL;
}
size_t retro_get_memory_size(unsigned id) {
	size_t size = 0;
	if (loaded && nec) {
		necMemory(id, &size);
		return size;
	}
	return !loaded ? 0 : id == RETRO_MEMORY_SYSTEM_RAM ? pc.ramSize : id == RETRO_MEMORY_SAVE_RAM ? PC_DISK_SIZE : 0;
}
