#!/bin/sh
# Makes tests/dosprog.h of tests/dosprog.S, with GNU's assembler on an x86 computer
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
as --32 -o $T/p.o tests/dosprog.S
ld -m elf_i386 -Ttext 0x100 --oformat binary -o $T/p.com $T/p.o
{ echo "// Made of tests/dosprog.S by tools/dosprog.sh"; echo "static uint8_t const dosProgram[] = {"; xxd -i < $T/p.com; echo "};"; } > tests/dosprog.h
rm -r "$T"
