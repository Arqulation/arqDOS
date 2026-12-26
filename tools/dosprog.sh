#!/bin/sh
# Makes tests/dosprog.h of tests/dosprog.S, tests/highprog.h and tests/mouseprog.h of theirs, with GNU's assembler on an x86 computer
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
for P in dos high mouse; do
	as --32 -o $T/p.o tests/${P}prog.S
	ld -m elf_i386 -Ttext 0x100 --oformat binary -o $T/p.com $T/p.o
	{ echo "// Made of tests/${P}prog.S by tools/dosprog.sh"; echo "static uint8_t const ${P}Program[] = {"; xxd -i < $T/p.com; echo "};"; } > tests/${P}prog.h
done
rm -r "$T"
