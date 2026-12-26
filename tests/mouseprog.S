/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The program mousetest runs: the mouse driver's calls and events, while the test moves the mouse, and in each mode of graphics
// that showing and hiding the pointer leaves the picture as it was. Each check that fails prints its letter; the end prints "done".
// tools/dosprog.sh makes tests/mouseprog.h of it.
	.code16
	.arch i8086
	.intel_syntax noprefix
	.globl _start
	.macro check letter, condition
	j\condition 9f
	push dx
	mov dl, \letter
	call bad
	pop dx
9:
	.endm
	.macro is letter, what, value
	cmp \what, \value
	check \letter, e
	.endm
	.macro mouse function
	mov ax, \function
	int 0x33
	.endm
_start:
	mov ax, 0x3533
	int 0x21
	mov ax, es
	or ax, bx
	check 'a', nz
	is 'b', "byte ptr es:[bx]", 0xe6
	push ds
	pop es
	mouse 0
	is 'c', ax, 0xffff
	is 'd', bx, 2
	mouse 3
	is 'e', bx, 0
	is 'f', cx, 320
	is 'g', dx, 96
	mouse 1
	mov cx, 0x1f
	mov dx, offset handler
	mouse 0x0c
	// The test moves the mouse 80 and 64, presses the left button and lets it go
1:	cmp word ptr [events + 4], 1
	jne 1b
	is 'h', "word ptr [events + 2]", 1
	test word ptr [events], 0xffff
	check 'i', nz
	is 'j', "word ptr [at]", 400
	is 'k', "word ptr [at + 2]", 128
	mouse 0x0b
	is 'l', cx, 80
	is 'm', dx, 64
	mouse 0x0b
	is 'n', cx, 0
	xor bx, bx
	mouse 5
	is 'o', bx, 1
	is 'p', cx, 400
	xor bx, bx
	mouse 5
	is 'q', bx, 0
	mov bx, 0
	mouse 6
	is 'r', bx, 1
	mov bx, 1
	mouse 6
	is 's', bx, 0
	mov cx, 100
	mov dx, 200
	mouse 7
	mouse 3
	is 't', cx, 200
	// (a routine taken away again isn't called)
	xor cx, cx
	mov dx, cx
	mouse 0x14
	is 'u', cx, 0x1f
	is 'v', dx, "offset handler"
	push ds
	pop es
	mouse 2

	mov si, offset modes
next:
	lodsb
	cmp al, 0xff
	je finish
	mov [mode], al
	xor ah, ah
	int 0x10
	mov ah, 0x0f
	int 0x10
	cmp al, [mode]
	// (the card hasn't got it)
	jne next
	push si
	mouse 0
	// Something for it to be over, all across the picture
	mov cx, 2000
	mov ax, 0x0ab1
	mov bx, 3
	int 0x10
	call sum
	mov [before], ax
	mov di, offset places
2:	mov cx, [di]
	mov dx, [di + 2]
	push di
	mouse 4
	mouse 1
	call sum
	cmp ax, [before]
	check 'w', ne
	mouse 2
	call sum
	cmp ax, [before]
	check 'x', e
	pop di
	add di, 4
	cmp di, offset places_end
	jb 2b
	// Shown while it moves, too
	mouse 1
	mov cx, 200
	mov dx, 50
	mouse 4
	mov cx, 333
	mov dx, 77
	mouse 4
	mouse 2
	call sum
	cmp ax, [before]
	check 'y', e
	pop si
	jmp next
finish:
	mov ax, 3
	int 0x10
	mov dx, offset letters
	mov ah, 9
	int 0x21
	mov ax, 0x4c00
	int 0x21
	// The card's memory added up: at B800h, or a plane at A000h
sum:
	push ds
	push si
	push cx
	push bx
	mov ax, 0xb800
	cmp byte ptr [mode], 13
	jb 3f
	mov ax, 0xa000
3:	mov ds, ax
	xor si, si
	xor bx, bx
	mov cx, 0x2000
	cld
4:	lodsw
	rol bx, 1
	add bx, ax
	loop 4b
	mov ax, bx
	pop bx
	pop cx
	pop si
	pop ds
	ret
bad:
	// (The modes' pictures go, so the letters are kept to the end)
	push bx
	mov bx, [bads]
	mov [bx], dl
	cmp bx, offset letters_end
	jae 5f
	inc word ptr [bads]
5:	pop bx
	ret
handler:
	push ds
	push cs
	pop ds
	mov [at], cx
	mov [at + 2], dx
	test al, 1
	jz 6f
	inc word ptr [events]
6:	test al, 2
	jz 7f
	inc word ptr [events + 2]
7:	test al, 4
	jz 8f
	inc word ptr [events + 4]
8:	pop ds
	xor ax, ax
	mov bx, ax
	mov si, ax
	retf

	.balign 2
events:	.word 0, 0, 0
at:	.word 0, 0
before:	.word 0
bads:	.word letters
places:	.word 0, 0, 320, 100, 632, 193, 5, 190
places_end:
modes:	.byte 4, 5, 6, 13, 14, 16, 0xff
mode:	.byte 0
letters: .ascii "                   "
letters_end: .ascii " mouse done\r\n$"
