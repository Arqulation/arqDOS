/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The program dostest runs on our DOS services: each check that fails prints its letter, and the end prints "done".
// tools/dosprog.sh makes tests/dosprog.h of it, so that a build needs no assembler for the 8086.
	.code16
	.arch i8086
	.intel_syntax noprefix
	.globl _start
	.macro check letter, condition
	mov dl, \letter
	j\condition 9f
	call bad
9:
	.endm
	.macro dos function
	mov ah, \function
	int 0x21
	.endm
_start:
	cmp byte ptr [0x80], 0
	je parent
	// The child: says what it was given, and ends with a code
	mov dx, offset hello
	dos 9
	mov si, 0x81
	lodsb
	lodsb
	sub al, '0'
	dos 0x4c
parent:
	mov sp, offset stack
	mov bx, offset stack + 15
	mov cl, 4
	shr bx, cl
	dos 0x4a
	check 'a', nc
	// Memory: a block, freed, and more than there is
	mov bx, 0x100
	dos 0x48
	check 'b', nc
	mov es, ax
	dos 0x49
	check 'c', nc
	mov bx, 0xffff
	dos 0x48
	check 'd', c
	cmp ax, 8
	check 'e', e
	// A new file: written, sought in, read back
	mov dx, offset fresh
	xor cx, cx
	dos 0x3c
	check 'f', nc
	mov bx, ax
	mov dx, offset text
	mov cx, 10
	dos 0x40
	check 'g', nc
	mov ax, 0x4200
	xor cx, cx
	mov dx, 4
	int 0x21
	mov dx, offset buffer
	mov cx, 100
	dos 0x3f
	cmp ax, 6
	check 'h', e
	cmp word ptr buffer, 0x3534
	check 'i', e
	dos 0x3e
	check 'j', nc
	dos 0x3e
	check 'k', c
	// One of the player's: its middle changed, and the rest as it was
	mov dx, offset given
	mov ax, 0x3d02
	int 0x21
	check 'l', nc
	mov bx, ax
	mov ax, 0x4200
	xor cx, cx
	mov dx, 1500
	int 0x21
	mov dx, offset text
	mov cx, 2
	dos 0x40
	mov ax, 0x4200
	xor cx, cx
	mov dx, 1499
	int 0x21
	mov dx, offset buffer
	mov cx, 4
	dos 0x3f
	cmp word ptr buffer, 0x30db
	check 'm', e
	cmp word ptr buffer + 2, 0xde31
	check 'n', e
	mov ax, 0x4202
	xor cx, cx
	xor dx, dx
	int 0x21
	cmp ax, 3000
	check 'o', e
	dos 0x3e
	// Renamed, found under the new name only, and deleted
	mov dx, offset fresh
	mov di, offset renamed
	push ds
	pop es
	dos 0x56
	check 'p', nc
	mov dx, offset fresh
	mov ax, 0x3d00
	int 0x21
	check 'q', c
	cmp ax, 2
	check 'r', e
	mov dx, offset pattern
	xor cx, cx
	dos 0x4e
	check 's', nc
	cmp word ptr [0x80 + 0x1e], 0x454e
	check 't', e
	cmp word ptr [0x80 + 0x1a], 10
	check 'u', e
	dos 0x4f
	check 'v', c
	mov dx, offset renamed
	dos 0x41
	check 'w', nc
	// The older way: a record of the player's file by its control block
	mov si, offset block_name
	mov di, 0x5c
	mov ax, 0x2901
	int 0x21
	mov dx, 0x5c
	dos 0x0f
	or al, al
	check 'x', e
	mov dx, offset buffer
	dos 0x1a
	mov dx, 0x5c
	dos 0x14
	or al, al
	check 'y', e
	cmp word ptr buffer + 2, 0x0302
	check 'z', e
	// Itself as a child, and its code
	mov word ptr [parameters + 4], cs
	mov word ptr [parameters + 8], cs
	mov word ptr [parameters + 12], cs
	mov dx, offset itself
	mov bx, offset parameters
	mov ax, 0x4b00
	int 0x21
	check 'A', nc
	dos 0x4d
	cmp ax, 7
	check 'B', e
	// The date, and a second by the timer
	dos 0x2a
	cmp cx, 1990
	check 'C', e
	cmp al, 1
	check 'D', e
	dos 0x2c
	mov bl, dh
1:	dos 0x2c
	cmp bl, dh
	je 1b
	// What hooks the timer may use AX, DX and DS
	push es
	mov ax, 0x351c
	int 0x21
	mov cs:[ticks], bx
	mov cs:[ticks + 2], es
	pop es
	mov dx, offset hook
	mov ax, 0x251c
	int 0x21
	mov ax, 0x1234
	mov dx, 0x5678
	mov bp, ds
2:	mov bx, ds
	cmp ax, 0x1234
	jne 3f
	cmp dx, 0x5678
	jne 3f
	cmp bx, bp
	jne 3f
	cmp byte ptr cs:hooked, 6
	jb 2b
	cmp ax, ax
3:	pushf
	mov ds, bp
	lds dx, cs:[ticks]
	mov ax, 0x251c
	int 0x21
	mov ds, bp
	popf
	check 'L', e
	// The BIOS's picture: a character put and read
	mov ax, 0x0941
	mov bx, 0x1e
	mov cx, 1
	int 0x10
	mov ah, 8
	mov bh, 0
	int 0x10
	cmp ax, 0x1e41
	check 'E', e
	// A key: none yet, then waited for
	mov ah, 1
	int 0x16
	check 'F', z
	mov dx, offset prompt
	dos 9
	mov ah, 0
	int 0x16
	cmp ax, 0x1e61
	check 'G', e
	dos 8
	cmp al, 0
	check 'H', e
	dos 8
	cmp al, 0x48
	check 'I', e
	// A line, with a letter taken back
	mov dx, offset line
	dos 0x0a
	cmp word ptr line + 1, 0x4202
	check 'J', e
	cmp word ptr line + 3, 0x0d63
	check 'K', e
	// The disk's first sector, both ways, and one there isn't
	mov al, 2
	mov bx, offset buffer
	mov cx, 1
	xor dx, dx
	int 0x25
	pop dx
	check 'N', nc
	cmp word ptr buffer + 510, 0xaa55
	check 'O', e
	mov word ptr buffer + 510, 0
	mov word ptr packet + 8, ds
	mov al, 2
	mov bx, offset packet
	mov cx, 0xffff
	int 0x25
	pop dx
	check 'P', nc
	cmp word ptr buffer + 510, 0xaa55
	check 'Q', e
	mov al, 2
	mov cx, 1
	mov dx, 1
	int 0x25
	pop dx
	check 'R', c
	// A read over the segment's end goes on behind it, and not at its start
	mov dx, offset given
	mov al, 0
	dos 0x3d
	check 'S', nc
	mov bx, ax
	mov cx, 16
	mov dx, offset buffer
	dos 0x3f
	xor cx, cx
	xor dx, dx
	mov al, 0
	dos 0x42
	mov cx, 16
	mov dx, 0xfff8
	dos 0x3f
	cmp ax, 16
	check 'T', e
	dos 0x3e
	cmp word ptr [0], 0x20cd
	check 'U', e
	mov ax, ds
	add ax, 0x1000
	mov es, ax
	xor di, di
	mov si, offset buffer + 8
	mov cx, 8
	cld
	repe cmpsb
	check 'V', e
	push ds
	pop es
	// What an AT says of itself: no floppy drive without a disk, and the clock chip has the memory's size
	int 0x11
	test ah, 0xc0
	jz 4f
	test al, 0xc1
	check 'W', z
	mov al, 0x15
	out 0x70, al
	in al, 0x71
	cmp al, 0x80
	check 'X', e
	mov al, 0x16
	out 0x70, al
	in al, 0x71
	cmp al, 2
	check 'Y', e
	// The clock chip's interrupt goes on meanwhile, 1024 times a second
	push es
	mov ax, 0x3570
	int 0x21
	mov word ptr [before], bx
	mov word ptr [before + 2], es
	pop es
	mov dx, offset ticked
	mov ax, 0x2570
	int 0x21
	// The caller's registers are left below its stack, and below the interrupt's own six bytes (nothing else may come there meanwhile)
	push bp
	mov bp, sp
	mov si, 0x1234
	mov ah, 0x19
	cli
	int 0x21
	mov ax, [bp-16]
	mov dx, [bp-10]
	sti
	// (And where, in the program's own segment)
	lea cx, [bp-24]
	mov di, cs:[0x2e]
	pop bp
	mov bx, ds
	cmp dx, bx
	check '&', e
	cmp ax, 0x1234
	check '&', e
	cmp di, cx
	check '&', e
	// The country's routine for capitals: of one it changes, and of two it leaves
	mov dx, offset place
	mov ax, 0x3800
	int 0x21
	mov al, 0x81
	call dword ptr [place+18]
	cmp al, 0x9a
	check '(', e
	mov al, 'a'
	call dword ptr [place+18]
	cmp al, 'a'
	check '(', e
	mov al, 0xa6
	call dword ptr [place+18]
	cmp al, 0xa6
	check '(', e
	// What the BIOS says of the model, and where programs look for that
	push es
	mov ah, 0xc0
	stc
	int 0x15
	check '8', nc
	mov al, es:[bx+2]
	mov cx, 0xffff
	mov es, cx
	cmp al, es:[0xe]
	check '9', e
	cmp al, 0xfc
	check '0', e
	pop es
	// The wait that lets the program go on: 20 ms, and a second isn't taken meanwhile
	mov ax, 0x8300
	xor cx, cx
	mov dx, 20000
	mov bx, offset hooked
	mov byte ptr [bx], 1
	int 0x15
	check '1', nc
	mov ax, 0x8300
	int 0x15
	check '2', c
	// What is left of it is counted down in the BIOS's memory
	push es
	mov ax, 0x40
	mov es, ax
	xor cx, cx
5:	cmp word ptr es:[0x9c], 10000
	jbe 6f
	loop 5b
6:	cmp word ptr es:[0x9c], 10000
	pop es
	check '6', be
	xor cx, cx
5:	cmp byte ptr [hooked], 0x81
	loopne 5b
	check '3', e
	mov ax, [turns]
	sub ax, 19
	cmp ax, 3
	check '7', b
	push ds
	lds dx, [before]
	mov ax, 0x2570
	int 0x21
	pop ds
	// LOCK where the 80386 doesn't take it any more
	mov si, offset made
	mov di, offset hooked
	.byte 0xf0
	movsb
	cmp byte ptr [hooked], 'M'
	check '5', e
	// A line for the command interpreter
4:	push ds
	push es
	mov si, offset command
	int 0x2e
	pop es
	pop ds
	mov ax, 0x4300
	mov dx, offset made
	int 0x21
	check '4', nc
	mov dx, offset made
	dos 0x3a
	mov dx, offset end
	dos 9
	mov ax, 0x4c03
	int 0x21
hook:
	inc byte ptr cs:hooked
	mov ax, 0x40
	mov ds, ax
	xor dx, dx
	iret
bad:
	dos 2
	ret

command: .ascii "\x07md made\r"
made:	.asciz "MADE"
hello:	.ascii "child$"
prompt:	.ascii " key?$"
end:	.ascii "\r\n done\r\n$"
fresh:	.asciz "new.txt"
renamed: .asciz "C:\\SUB\\..\\sub\\newer.txt"
pattern: .asciz "sub\\*.TXT"
given:	.asciz "DATA.BIN"
itself:	.asciz "\\TEST.COM"
block_name: .asciz " data.bin "
text:	.ascii "0123456789"
tail:	.byte 2
	.ascii " 7\r"
packet:	.word 0, 0, 1, buffer, 0
parameters: .word 0, tail, 0, 0x5c, 0, 0x6c, 0
hooked:	.byte 0
turns:	.word 0
before:	.word 0, 0
ticked:	inc word ptr cs:[turns]
	jmp dword ptr cs:[before]
ticks:	.word 0, 0
line:	.byte 10, 0
	.space 12
	.balign 2
place:	.space 34
buffer:	.space 512
	.space 512
stack:
