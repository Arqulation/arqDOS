/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQDOS_CODES_H
#define ARQDOS_CODES_H

// The core's codes for keys: the XT's, pc.h's for the later ones, then what isn't one key of its own there
enum {
	KEY_F11 = 0x54, KEY_F12, KEY_PAUSE,
	MOUSE_LEFT, MOUSE_RIGHT,
	PAD_7, PAD_8, PAD_9, PAD_4, PAD_6, PAD_1, PAD_2, PAD_3, PAD_0, PAD_POINT,   // the number pad's, which a PC-98 has apart from the arrows
	PC98_XFER, PC98_NFER,
	STICK_UP, STICK_DOWN, STICK_LEFT, STICK_RIGHT, STICK_1, STICK_2,   // the joystick's, for the controller layouts
	GAME_KEY,                        // the first of a layout's wheel's, on the on-screen keyboard
	KEY_CODES = GAME_KEY + 12,
};

#endif
