#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes the files of tests/archivetest.c: one small program by itself, in archives, and on a CD in each kind of image. Needs genisoimage,
# chdman and 7z. Usage: archives.py archives.h, or archives.py --folder F for the files themselves.
import os, struct, subprocess, sys, tempfile, zipfile, zlib

work = tempfile.mkdtemp()
def path(*names): return os.path.join(work, *names)
def write(name, data):
    os.makedirs(os.path.dirname(path(name)), exist_ok=True)
    open(path(name), 'wb').write(data)
def seven(name, folder, *options):
    subprocess.run(['7z', 'a', '-bso0', '-mtm=off', *options, path(name), '.'], cwd=path(folder), check=True)
def zipped(name, folder):
    with zipfile.ZipFile(path(name), 'w', zipfile.ZIP_DEFLATED) as z:
        for top, _, files in os.walk(path(folder)):
            for f in sorted(files):
                full = os.path.join(top, f)
                z.writestr(zipfile.ZipInfo(os.path.relpath(full, path(folder))), open(full, 'rb').read(), zipfile.ZIP_DEFLATED)

# It opens DATA\TEXT.DAT and prints it: a file that an archive has in another folder than the program, and in another block
program = bytes([0xb8, 0, 0x3d, 0xba, 0x24, 1, 0xcd, 0x21,          # mov ax,3d00h; mov dx,name; int 21h
                 0x93, 0xb4, 0x3f, 0xb9, 18, 0, 0xba, 0x32, 1, 0xcd, 0x21,  # xchg ax,bx; mov ah,3fh; mov cx,18; mov dx,text; int 21h
                 0xb4, 9, 0xba, 0x32, 1, 0xcd, 0x21, 0xeb, 0xfe]).ljust(0x24, b'\x90') + b'DATA\\TEXT.DAT\0' + b'NOT READ$'.ljust(20, b'$')
text = b'STARTED FROM HERE$'
for top in ('game/GAME', 'disc'):
    write(top + '/START.COM', program)
    write(top + '/DATA/TEXT.DAT', text)
write('game/GAME/DATA/\u00e9\u65e5.TXT', b'a name past ASCII')
zipped('folder.zip', 'game')
seven('folder.7z', 'game')
seven('blocks.7z', 'game', '-ms=off')
subprocess.run(['genisoimage', '-quiet', '-V', 'TEST', '-o', path('cd.iso'), path('disc')], check=True, stderr=subprocess.DEVNULL)
iso = open(path('cd.iso'), 'rb').read()
sectors = len(iso) // 2048
bcd = lambda n: n // 10 << 4 | n % 10
raw = ecm = b''
for n in range(sectors):
    address = bytes([bcd((n + 150) // 4500), bcd((n + 150) // 75 % 60), bcd((n + 150) % 75)])
    data = iso[n * 2048:n * 2048 + 2048]
    raw += b'\0' + b'\xff' * 10 + b'\0' + address + b'\1' + data + bytes(288)
    ecm += address + data
count = sectors - 1
head = [1 | (count & 31) << 2 | (0x80 if count >> 5 else 0)]
count >>= 5
while count:
    head.append(count & 127 | (0x80 if count >> 7 else 0))
    count >>= 7
write('ecm/cd.ecm', b'ECM\0' + bytes(head) + ecm + bytes([0xfc | 0, 0xff, 0xff, 0xff, 0x3f]) + bytes(4))
write('cue/cd.cue', b'FILE "cd one.bin" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n')
write('cue/cd one.bin', raw)
# One session of one track: the header, the session, its track, what the track is long, and the .mdf's name
mds = bytearray(b'MEDIA DESCRIPTOR\x01\x05' + struct.pack('<HH', 0, 1)).ljust(0x50, b'\0') + struct.pack('<I', 0x58) + bytes(4)
mds += struct.pack('<iiHBBHHII', -150, sectors, 1, 1, 0, 1, 1, 0, 0x70)
track = bytearray(80)
track[0], track[2], track[4], track[10] = 0xaa, 0x14, 1, 0
struct.pack_into('<IH', track, 12, 0xc0, 2352)
struct.pack_into('<IQII', track, 36, 0, 0, 1, 0xc8)
mds += track + struct.pack('<II', 150, sectors) + struct.pack('<IIII', 0xd8, 0, 0, 0) + b'*.mdf\0'
write('mds/cd.mds', bytes(mds))
write('mds/cd.mdf', raw)
os.makedirs(path('iso')); os.rename(path('cd.iso'), path('iso/cd.iso'))
os.makedirs(path('chd'))
subprocess.run(['chdman', 'createcd', '-i', path('cue/cd.cue'), '-o', path('chd/cd.chd')], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for kind in ('cue', 'ecm', 'mds', 'iso', 'chd'):
    zipped('cd-' + kind + '.zip', kind)
    seven('cd-' + kind + '.7z', kind)
names = ['folder.zip', 'folder.7z', 'blocks.7z', 'cue/cd.cue', 'cue/cd one.bin', 'ecm/cd.ecm', 'mds/cd.mds', 'mds/cd.mdf', 'iso/cd.iso', 'chd/cd.chd'] + ['cd-%s.%s' % (k, a) for k in ('cue', 'ecm', 'mds', 'iso', 'chd') for a in ('zip', '7z')]
if sys.argv[1] == '--folder':
    for name in names:
        to = os.path.join(sys.argv[2], name)
        os.makedirs(os.path.dirname(to), exist_ok=True)
        open(to, 'wb').write(open(path(name), 'rb').read())
    sys.exit()
with open(sys.argv[1], 'w') as out:
    out.write('/* Copyright (c) 2026 Magnominus\n *\n * SPDX-License-Identifier: GPL-2.0-or-later */\n// Made by archives.py: each file compressed with zlib\n')
    for n, name in enumerate(names):
        data = zlib.compress(open(path(name), 'rb').read(), 9)
        out.write('static const uint8_t file%d[] = {' % n)
        for at in range(0, len(data), 32):
            out.write('\n\t' + ','.join(map(str, data[at:at + 32])) + ',')
        out.write('\n};\n')
    out.write('static const struct { const char* name; const uint8_t* data; size_t size, whole; } files[] = {\n')
    for n, name in enumerate(names):
        out.write('\t{ "%s", file%d, sizeof(file%d), %d },\n' % (name, n, n, os.path.getsize(path(name))))
    out.write('};\n')
