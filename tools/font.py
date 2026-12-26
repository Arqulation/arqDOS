#!/usr/bin/env python3
# font.py > src/pc/font.c: the text modes' characters, 8 by 8, in code page 437's order. Drawn for arqDOS: letters are 5 by 7
# strokes made two dots wide, lines and shades follow rules, and accented letters are put together. No ROM's are in it.
# font.py --show prints them.
import sys

# Seven rows of five dots each, as digits in base 32 (0-9, a-v); ' marks a row higher than usual, for what hangs below
A = {
'!': '4444404', '$': '4fke5u4', '%': 'op248j3', '&': '8kk8lid', "'": '4480000',
'(': '2488842', ')': '8422248', '*': '04lel40', '+': '044v440', ',': '0000448', '-': '000v000', '.': '00000cc',
'/': '01248g0', '0': 'ehjlphe', '1': '4c4444e', '2': 'eh1248v', '3': 'v2421he', '4': '26aiv22', '5': 'vgu11he',
'6': '68guhhe', '7': 'v124888', '8': 'ehhehhe', '9': 'ehhf12c', ':': '0cc0cc0', ';': '0cc0448', '<': '248g842',
'=': '00v0v00', '>': '8421248', '?': 'eh12404', '@': 'eh1dlle',
'A': '4ahhvhh', 'B': 'uhhuhhu', 'C': 'ehggghe', 'D': 'sihhhis', 'E': 'vggsggv', 'F': 'vggsggg', 'G': 'ehgnhhf',
'H': 'hhhvhhh', 'I': 'e44444e', 'J': '72222ic', 'K': 'hikokih', 'L': 'ggggggv', 'N': 'hhpljhh',
'O': 'ehhhhhe', 'P': 'uhhuggg', 'Q': 'ehhhlid', 'R': 'uhhukih', 'S': 'fgge11u', 'T': 'v444444', 'U': 'hhhhhhe',
'V': 'hhhhha4', 'X': 'hha4ahh', 'Y': 'hhha444', 'Z': 'v1248gv', '[': 'e88888e', '\\': '0g84210', ']': 'e22222e',
'^': '4ah0000', '_': '000000v', '`': '8420000',
'a': '00e1fhf', 'b': 'ggmphhu', 'c': '00egghe', 'd': '11djhhf', 'e': '00ehvge', 'f': '698s888',
'h': 'ggmphhh', 'i': '40c444e', 'k': 'ggikoki', 'l': 'c44444e', 'n': '00mphhh', 'o': '00ehhhe',
'r': '00mpggg', 's': '00fge1u', 't': '88s8896', 'u': '00hhhjd', 'v': '00hhha4', 'x': '00ha4ah', 'z': '00v248v',
'{': '2448442', '|': '4444444', '}': '8442448', '~': '008l200',
}
# Eight rows: those that hang
D = { 'g': '00fhhf1e', 'j': '202222ic', 'p': '00uhhugg', 'q': '00fhhf11', 'y': '00hhhf1e' }
# Drawn whole, eight rows of eight dots in hexadecimal
W = {
'M': 'c6eefed6c6c6c600', 'W': 'c6c6c6d6feee4400', 'm': '0000ecfed6d6c600', 'w': '0000c6d6d6fe6c00', '"': '6c6c6c0000000000', '#': '6c6cfe6cfe6c6c00',
}
S = {
1: '7e81a581bd99817e', 2: '7effdbffc3e7ff7e', 3: '006cfefe7c381000', 4: '0010387cfe7c3810', 5: '3838d6fed610387c',
6: '10387cfefe54107c', 7: '0000183c3c180000', 8: 'ffffe7c3c3e7ffff', 9: '003c664242663c00', 10: 'ffc399bdbd99c3ff',
11: '0f030d78cccccc78', 12: '3c6666663c187e18', 13: '1e121e101070f060', 14: '3e223e22226ee6c0', 15: '105438ee38541000',
16: '80e0f8fef8e08000', 17: '020e3efe3e0e0200', 18: '183c7e18187e3c18', 19: '6666666666006600', 20: '7edada7a1a1a1a00',
21: '3c603c66663c063c', 22: '0000000000fefe00', 23: '183c7e187e3c18ff', 24: '183c7e1818181800', 25: '181818187e3c1800',
26: '00180cfe0c180000', 27: '003060fe60300000', 28: '000060606060fe00', 29: '002466ff66240000', 30: '0010387c7cfefe00',
31: '00fefe7c7c381000', 127: '0010386cc6c6fe00',
0x9b: '107cd6d0d67c1000', 0x9c: '386460f06062fc00', 0x9d: 'c66c38fe38fe3800', 0x9e: 'f8ccf8c4ccdeccc6', 0x9f: '0e1b183c1818d870',
0xa6: '3c6c6c3e007e0000', 0xa7: '386c6c38007c0000', 0xa8: '1800183060663c00', 0xa9: '000000fcc0c00000', 0xaa: '000000fc0c0c0000',
0xab: 'c0c2ccd8366c981e', 0xac: 'c0c2ccd8346c9e06', 0xad: '1800181818181800', 0xae: '003366cc66330000', 0xaf: '00cc663366cc0000',
0xe0: '000076dcc8dc7600', 0xe1: '78ccd8ccccccd8c0', 0xe2: 'fec6c0c0c0c0c000', 0xe3: '0000fe6c6c6c6c00',
0xe4: 'fec6603060c6fe00', 0xe5: '00007ed8d8d87000', 0xe6: '0000666666667cc0', 0xe7: '000076dc18181800', 0xe8: 'fc3078cccc7830fc',
0xe9: '386cc6fec66c3800', 0xea: '386cc6c66c6cee00', 0xeb: '1c30187ccccc7800',
0xec: '00007edbdb7e0000', 0xed: '060c7edbdb7e60c0', 0xee: '3860c0f8c0603800', 0xef: '78cccccccccccc00', 0xf0: '00fc00fc00fc0000',
0xf1: '3030fc303000fc00', 0xf2: '603018306000fc00', 0xf3: '183060301800fc00', 0xf4: '0e1b1b1818181818', 0xf5: '1818181818d8d870',
0xf6: '303000fc00303000', 0xf7: '0076dc0076dc0000', 0xf8: '386c6c3800000000', 0xf9: '0000001818000000', 0xfa: '0000000018000000',
0xfb: '0f0c0c0cec6c3c1c', 0xfc: '786c6c6c6c000000', 0xfd: '7018306078000000', 0xfe: '00003c3c3c3c0000',
}
def stroke(rows):
	out = []
	for ch in rows:
		n = int(ch, 32) << 2
		out.append((n | n << 1) & 0xff)
	return (out + [0] * 8)[:8]
def whole(h):
	assert len(h) == 16, h
	return list(bytes.fromhex(h))
font = [[0] * 8 for _ in range(256)]
for c, rows in A.items():
	assert len(rows) == 7, c
	font[ord(c)] = stroke(rows)
for c, rows in D.items():
	assert len(rows) == 8, c
	font[ord(c)] = stroke(rows)
for c, h in W.items(): font[ord(c)] = whole(h)
for c, h in S.items(): font[c] = whole(h)

# Accents over the small letters, which start in the third row; a capital is squeezed under its own
MARK = { "'": (0x18, 0x30), '`': (0x30, 0x18), '^': (0x38, 0x6c), ':': (0x6c, 0x00), 'o': (0x38, 0x38), '~': (0x34, 0x58) }
def over(base, mark):
	g = list(font[ord(base)])
	if base == 'i': g[0] = 0
	if base.isupper():
		g = g[:3] + g[4:7] + [0]        # one row shorter
		return [MARK[mark][0]] + ([0] + g[:6] if mark != '~' else [MARK[mark][1]] + g[:6])
	g[0], g[1] = MARK[mark]
	return g
def tail(base):
	g = list(font[ord(base)]); g[6] = 0x7c if base == 'C' else g[6]; g[7] = 0x30
	return g
for code, base, mark in [(0x81,'u',':'),(0x82,'e',"'"),(0x83,'a','^'),(0x84,'a',':'),(0x85,'a','`'),(0x86,'a','o'),(0x88,'e','^'),
	(0x89,'e',':'),(0x8a,'e','`'),(0x8b,'i',':'),(0x8c,'i','^'),(0x8d,'i','`'),(0x8e,'A',':'),(0x8f,'A','o'),(0x90,'E',"'"),
	(0x93,'o','^'),(0x94,'o',':'),(0x95,'o','`'),(0x96,'u','^'),(0x97,'u','`'),(0x98,'y',':'),(0x99,'O',':'),(0x9a,'U',':'),
	(0xa0,'a',"'"),(0xa1,'i',"'"),(0xa2,'o',"'"),(0xa3,'u',"'"),(0xa4,'n','~'),(0xa5,'N','~')]:
	font[code] = over(base, mark)
font[0x80], font[0x87] = tail('C'), tail('c')
font[0x91], font[0x92] = whole('00006c167ed06e00'), whole('3e6cccfeccccce00')

# Lines: from the middle up, down, left and right, each none, single or double
def line(up, down, left, right):
	g = [0] * 8
	dots = lambda n, lo, hi: sum(0x80 >> x for x in range(lo, hi))
	v = { 0: 0, 1: 0x18, 2: 0x66 }
	for y in range(8):
		half = up if y < 3 else down if y > 4 else max(up, down)
		g[y] |= v[half] if not (y in (3, 4) and not (up and down)) else 0
	wide = max(up, down)
	for side, n in ((0, left), (1, right)):
		for y in ((3,) if n == 1 else (2, 4) if n == 2 else ()):
			inner = { 0: 4, 1: 5, 2: 3 }[wide] if side == 0 else { 0: 4, 1: 3, 2: 5 }[wide]
			if wide == 2 and not (left and right):
				# a corner's outer line goes on to the far stroke, its inner one stops at the near
				outer = not (up and down) and ((y == 2) if not up else (y == 4)) or (n == 1 and not (up and down))
				inner = (7 if outer else 3) if side == 0 else (1 if outer else 5)
			g[y] |= dots(0, 0, inner) if side == 0 else dots(0, inner, 8)
	if wide == 2 and left and right and not (up and down):
		y = 4 if up else 2
		if left == 2: g[y] |= 0xff
		else: g[3] = 0xff
		if not up and left == 2: g[2] = 0xff
	# strokes reach the lines they meet
	ys = [3] if 1 in (left, right) else [2, 4] if 2 in (left, right) else []
	if ys and not (up and down):
		for y in range(8):
			if (up and y <= max(ys)) or (down and y >= min(ys)):
				inside = up and 2 in (left, right) and wide == 2 and y > 2 or down and 2 in (left, right) and wide == 2 and y < 4
				if not inside: g[y] |= v[wide]
				elif not (left and right): g[y] |= (0x06 if left else 0x60)
	return g
for code, u, d, l, r in [(0xb3,1,1,0,0),(0xb4,1,1,1,0),(0xb5,1,1,2,0),(0xb6,2,2,1,0),(0xb7,0,2,1,0),(0xb8,0,1,2,0),(0xb9,2,2,2,0),
	(0xba,2,2,0,0),(0xbb,0,2,2,0),(0xbc,2,0,2,0),(0xbd,2,0,1,0),(0xbe,1,0,2,0),(0xbf,0,1,1,0),(0xc0,1,0,0,1),(0xc1,1,0,1,1),
	(0xc2,0,1,1,1),(0xc3,1,1,0,1),(0xc4,0,0,1,1),(0xc5,1,1,1,1),(0xc6,1,1,0,2),(0xc7,2,2,0,1),(0xc8,2,0,0,2),(0xc9,0,2,0,2),
	(0xca,2,0,2,2),(0xcb,0,2,2,2),(0xcc,2,2,0,2),(0xcd,0,0,2,2),(0xce,2,2,2,2),(0xcf,1,0,2,2),(0xd0,2,0,1,1),(0xd1,0,1,2,2),
	(0xd2,0,2,1,1),(0xd3,2,0,0,1),(0xd4,1,0,0,2),(0xd5,0,1,0,2),(0xd6,0,2,0,1),(0xd7,2,2,1,1),(0xd8,1,1,2,2),(0xd9,1,0,1,0),
	(0xda,0,1,0,1)]:
	font[code] = line(u, d, l, r)
font[0xb0], font[0xb1], font[0xb2] = [0x22, 0x88] * 4, [0x55, 0xaa] * 4, [0xdd, 0x77] * 4
font[0xdb], font[0xdc], font[0xdd], font[0xde], font[0xdf] = [255] * 8, [0] * 4 + [255] * 4, [0xf0] * 8, [15] * 8, [255] * 4 + [0] * 4

# The EGA's 14 lines, from the 8: letters stand on the 11th line, and get two rows more by repeating the ones where it changes
# least, small letters only below their tops, so that they stay as high as each other
def tall(c):
	g = font[c]
	if 0xb3 <= c <= 0xda:
		return [g[0]] * 6 + [g[2], g[3], g[4]] + [g[7]] * 5
	if 0xb0 <= c <= 0xb2 or c == 0xdb: return (g * 2)[:14]
	if 0xdc <= c <= 0xdf: return [g[0]] * 7 + [g[7]] * 7
	if c < 32 or c == 127: return [0] + [g[y * 8 // 12] for y in range(12)] + [0]
	cost = lambda y: (bin(g[y] ^ g[y + 1]).count('1') + bin(g[y] ^ g[y - 1]).count('1'), bin(g[y]).count('1'))
	small = chr(c).islower() or c in (0x91, 0xe0, 0xe3, 0xe5, 0xe6, 0xe7, 0xed, 0xee) or 0x81 <= c <= 0x98 and c not in (0x8e, 0x8f, 0x90, 0x92) or 0xa0 <= c <= 0xa4
	first = min((3, 4) if small else (1, 2), key=cost)
	second = min((y for y in ((3, 4, 5) if small else (4, 5)) if y != first), key=cost)
	rows = [y for y in range(7) for _ in range(1 + (y in (first, second)))]
	below = g[7]
	return [0, 0] + [g[y] for y in rows] + ([below, below, 0] if below and g[6] else [below, 0, 0])
fontTall = [tall(c) for c in range(256)]

# The VGA's 16, from those: a line more above the letters and one below, which lines and blocks go through
def full(c):
	g = fontTall[c]
	return g[:1] + g + g[-1:] if 0xb3 <= c <= 0xdf else (font[c] * 2) if 0xb0 <= c <= 0xb2 else [0] + g + [0]
fontFull = [full(c) for c in range(256)]

if '--tall' in sys.argv:
	# (Two by three dots each, as the display's are higher than wide)
	print('P1\n%d %d' % (32 * 9 * 2, 8 * 15 * 3))
	for y in range(8 * 15 * 3):
		line_ = []
		for x in range(32 * 9 * 2):
			c, row, dot = y // 45 * 32 + x // 18, y // 3 % 15, x // 2 % 9
			line_.append(str(fontTall[c][row] >> (7 - dot) & 1 if row < 14 and dot < 8 else 0))
		print(' '.join(line_))
elif '--show' in sys.argv:
	for row in range(16):
		for y in range(8):
			print(' '.join(''.join('#' if font[row * 16 + c][y] >> (7 - x) & 1 else '.' for x in range(8)) for c in range(16)))
		print()
elif '--pbm' in sys.argv:
	print('P1\n%d %d' % (16 * 9 * 5, 16 * 9 * 5))
	for y in range(16 * 9 * 5):
		print(' '.join(str(font[y // 45 * 16 + x // 45][y // 5 % 9] >> (7 - x // 5 % 9) & 1 if y // 5 % 9 < 8 and x // 5 % 9 < 8 else 0) for x in range(16 * 9 * 5)))
else:
	print('/* Copyright (c) 2026 Magnominus\n *\n * SPDX-License-Identifier: GPL-2.0-or-later */')
	print("// Made by tools/font.py, which has the drawings\n#include \"pc.h\"\n\nuint8_t const pcFont[256][8] = {")
	for c in range(256):
		print('\t{ ' + ', '.join('0x%02x' % b for b in font[c]) + ' },' + ('   // ' + chr(c) if 32 < c < 127 and chr(c) != '\\' else ''))
	print('};')
	print("\nuint8_t const pcFontTall[256][14] = {")
	for c in range(256):
		print('\t{ ' + ', '.join('0x%02x' % b for b in fontTall[c]) + ' },')
	print('};')
	print("\nuint8_t const pcFontFull[256][16] = {")
	for c in range(256):
		print('\t{ ' + ', '.join('0x%02x' % b for b in fontFull[c]) + ' },')
	print('};')
