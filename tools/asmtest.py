#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
# SPDX-License-Identifier: GPL-2.0-or-later
# asmtest.py TEST PROGRAM: puts an assembled program's bytes into the test's array of them, but for the zeros at its end
import re, sys
code = open(sys.argv[2], 'rb').read().rstrip(b'\0') + b'\0'
rows = '\n'.join('\t' + ' '.join('0x%02x,' % b for b in code[i:i + 24]) for i in range(0, len(code), 24))
text = open(sys.argv[1]).read()
text, count = re.subn(r'(program\[\] = \{\n).*?\n?(\};)', lambda m: m[1] + rows + '\n' + m[2], text, count=1, flags=re.S)
assert count
open(sys.argv[1], 'w').write(text)
