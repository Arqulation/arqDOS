# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes libretro/layouts.inc of the Keyb2Joypad Project's controller layouts, as DOSBox Pure has them (keyb2joypad.yml):
#   python3 tools/layouts.py keyb2joypad.yml > libretro/layouts.inc
# A program is known by a hash of its file's name and size, so no game is named here, and a label that names one is left out.
# Alt+Pause is left out too: it is DOSBox's own pause and not the game's. A wheel's keys come after the buttons and sticks.

import re
import sys

KEYS = {
	'ESC': 0x01, 'MINUS': 0x0c, 'EQUALS': 0x0d, 'BACKSPACE': 0x0e, 'TAB': 0x0f, 'LEFTBRACKET': 0x1a, 'RIGHTBRACKET': 0x1b, 'ENTER': 0x1c,
	'KPENTER': 0x1c, 'LEFTCTRL': 0x1d, 'RIGHTCTRL': 0x1d, 'SEMICOLON': 0x27, 'QUOTE': 0x28, 'GRAVE': 0x29, 'LEFTSHIFT': 0x2a, 'BACKSLASH': 0x2b,
	'COMMA': 0x33, 'PERIOD': 0x34, 'SLASH': 0x35, 'KPDIVIDE': 0x35, 'RIGHTSHIFT': 0x36, 'KPMULTIPLY': 0x37, 'LEFTALT': 0x38, 'RIGHTALT': 0x38,
	'SPACE': 0x39, 'CAPSLOCK': 0x3a, 'NUMLOCK': 0x45, 'SCROLLLOCK': 0x46, 'HOME': 0x47, 'KP7': 0x47, 'UP': 0x48, 'KP8': 0x48, 'PAGEUP': 0x49,
	'KP9': 0x49, 'KPMINUS': 0x4a, 'LEFT': 0x4b, 'KP4': 0x4b, 'KP5': 0x4c, 'RIGHT': 0x4d, 'KP6': 0x4d, 'KPPLUS': 0x4e, 'END': 0x4f, 'KP1': 0x4f,
	'DOWN': 0x50, 'KP2': 0x50, 'PAGEDOWN': 0x51, 'KP3': 0x51, 'INSERT': 0x52, 'KP0': 0x52, 'DELETE': 0x53, 'KPPERIOD': 0x53,
}
KEYS.update({'F%d' % n: 0x3a + n for n in range(1, 11)})
for first, row in ((0x02, '1234567890'), (0x10, 'qwertyuiop'), (0x1e, 'asdfghjkl'), (0x2c, 'zxcvbnm')):
	KEYS.update({key: first + n for n, key in enumerate(row)})
# (codes.h)
NAMED = {
	'mouse_left_click': 'MOUSE_LEFT', 'mouse_right_click': 'MOUSE_RIGHT', 'joy_up': 'STICK_UP', 'joy_down': 'STICK_DOWN', 'joy_left': 'STICK_LEFT',
	'F11': 'KEY_F11', 'F12': 'KEY_F12', 'PAUSE': 'KEY_PAUSE', 'joy_right': 'STICK_RIGHT', 'joy_button1': 'STICK_1', 'joy_button2': 'STICK_2',
}
# (libretro's numbers for the buttons, then the sticks: layouts.h)
CONTROLS = ['b', 'y', 'select', 'start', 'up', 'down', 'left', 'right', 'a', 'x', 'l', 'r', 'l2', 'r2', 'l3', 'r3',
	'lstick_up', 'lstick_down', 'lstick_left', 'lstick_right', 'rstick_up', 'rstick_down', 'rstick_left', 'rstick_right']
WHEEL = len(CONTROLS)


def file_hash(name, size):
	h = 0xcbf29ce484222325
	for byte in name.upper().encode('ascii') + b'\0' + size.to_bytes(4, 'little'):
		h = (h ^ byte) * 0x100000001b3 & 0xffffffffffffffff
	return h


def plain(text):
	return ' ' + re.sub(r'\W+', ' ', text.lower()).strip() + ' '


games = []
for line in open(sys.argv[1], encoding='utf-8'):
	line = line.rstrip('\n')
	if line == '-':
		games.append({'files': [], 'binds': []})
	found = re.match(r' ([a-z_0-9]+): (.*)', line)
	if not found:
		continue
	field, value = found.groups()
	if field == 'name':
		games[-1]['name'] = plain(value)
	elif field.startswith('identifier_'):
		name, size = value.rsplit(',', 1)
		games[-1]['files'].append(file_hash(name, int(size)))
	elif field.startswith(('input_pad_', 'input_wheel_')):
		keys, _, label = value.partition(' ')
		keys = [KEYS.get(key) or NAMED.get(key) for key in keys.split('+')]
		if all(keys) and not ('KEY_PAUSE' in keys and KEYS['LEFTALT'] in keys):
			games[-1]['binds'].append((CONTROLS.index(field[10:]) if field.startswith('input_pad_') else WHEEL + sum(b[0] >= WHEEL for b in games[-1]['binds']), tuple(keys), label))

# (A word that a label has from its own game's title is no name if other games' labels have it too, as "Fire")
used = {}
for number, game in enumerate(games):
	for _, _, label in game['binds']:
		for word in plain(label).split():
			used.setdefault(word, set()).add(number)
titles = {game['name'] for game in games if len(game['name'].split()) > 1}
binds, layouts, files = {}, {}, {}
for game in games:
	layout = []
	for control, keys, label in sorted(game['binds'], key=lambda b: b[0]):
		words = plain(label)
		own = [word for word in game['name'].split() if len(word) > 3 and ' ' + word + ' ' in words and len(used[word]) < 5]
		if own or game['name'] in words or any(title in words for title in titles):
			label = ''
		layout.append(binds.setdefault((control, keys, label), len(binds)))
	if layout:
		number = layouts.setdefault(tuple(layout), len(layouts))
		for h in game['files']:
			if files.setdefault(h, number) != number:
				sys.exit('two games have the same file')
assert len(binds) < 65536 and len(layouts) < 65536


def rows(items, across):
	for n in range(0, len(items), across):
		print('\t' + ' '.join(items[n:n + across]))


print('''// Original mapping data from the Keyb2Joypad Project
// Copyright Jemy Murphy and bigjim, used with permission
// Amendments and fixes done by the DOSBox Pure project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Made by tools/layouts.py: don't edit

static const struct LayoutBind binds[] = {''')
rows(['{ %d, { %s }, "%s" },' % (control, ', '.join(hex(k) if isinstance(k, int) else k for k in keys), label.replace('\\', '\\\\').replace('"', '\\"'))
	for control, keys, label in binds], 4)
print('};\n// Each layout\'s binds, one after another, and where each starts\nstatic const uint16_t layoutBinds[] = {')
rows(['%d,' % bind for layout in layouts for bind in layout], 32)
print('};\nstatic const uint32_t layoutStarts[] = {')
starts = [0]
for layout in layouts:
	starts.append(starts[-1] + len(layout))
rows(['%d,' % start for start in starts], 24)
print('};\n// By the hash\nstatic const struct { uint64_t file; uint16_t layout; } layoutFiles[] = {')
rows(['{ 0x%016x, %d },' % item for item in sorted(files.items())], 5)
print('};')
print(len(games), 'games,', len(files), 'files,', len(layouts), 'layouts,', len(binds), 'binds', file=sys.stderr)
