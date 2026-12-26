/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The program hightest runs on an 80286 with 4 MB: the BIOS's extended memory, the XMS driver, address line 20, and protected
// mode and back. Each check that fails prints its letter, and the end prints "done".
// tools/dosprog.sh makes tests/highprog.h of it.
	.code16
	.arch i286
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
	.macro xms function
	mov ah, \function
	call dword ptr [driver]
	.endm
	.macro is letter, register, value
	cmp \register, \value
	check \letter, e
	.endm
_start:
	mov ah, 0x88
	int 0x15
	check 'a', nc
	is 'b', ax, 3072
	mov ax, 0x4300
	int 0x2f
	is 'c', al, 0x80
	mov ax, 0x4310
	int 0x2f
	mov [driver], bx
	mov [driver + 2], es
	is 'd', "byte ptr es:[bx]", 0xeb
	push ds
	pop es
	mov ah, 0x88
	int 0x15
	is 'e', ax, 0
	xms 0
	is 'f', ax, 0x200
	is 'g', dx, 1
	xms 8
	is 'h', ax, 3008
	is 'i', dx, 3008

	// Line 20: FFFF:0510h is 0:0500h without it
	call wraps
	check 'j', e
	xms 5
	is 'k', ax, 1
	call wraps
	check 'l', ne
	xms 7
	is 'm', ax, 1
	xms 6
	is 'n', ax, 1
	call wraps
	check 'o', e
	mov al, 2
	out 0x92, al
	call wraps
	check 'p', ne
	in al, 0x92
	is 'q', al, 2
	mov al, 0xd1
	out 0x64, al
	mov al, 0xdd
	out 0x60, al
	call wraps
	check 'r', e
	mov al, 0xd0
	out 0x64, al
	in al, 0x60
	test al, 2
	check 's', z

	// Blocks
	mov dx, 100
	xms 9
	is 't', ax, 1
	mov [to_handle], dx
	mov [back_handle], dx
	mov [handle], dx
	xms 0x0c
	is 'u', dx, 0x11
	is 'v', bx, 0
	mov dx, [handle]
	xms 0x0a
	is 'w', bl, 0xab
	mov dx, [handle]
	xms 0x0d
	mov [to_segment], ds
	mov [back_segment], ds
	mov si, offset to
	xms 0x0b
	is 'x', ax, 1
	mov dx, 50
	// (in the way of the first one's growing)
	xms 9
	mov dx, [handle]
	mov bx, 200
	xms 0x0f
	is 'y', ax, 1
	mov dx, [handle]
	xms 0x0c
	// (110000h + 150 KB)
	is 'z', dx, 0x13
	is 'A', bx, 0x5800
	mov si, offset back
	xms 0x0b
	is 'B', ax, 1
	mov si, offset text
	mov di, offset read
	mov cx, 5
	repe cmpsw
	check 'C', e
	inc word ptr [back_offset + 2]
	inc word ptr [back_offset + 2]
	inc word ptr [back_offset + 2]
	mov si, offset back
	xms 0x0b
	is 'D', bl, 0xa4
	xms 8
	is 'E', dx, 2758

	// Protected mode, a word at 300000h, and back by the reset
	mov ax, cs
	mov bx, 16
	mul bx
	mov [code_base], ax
	mov [code_base + 2], dl
	add ax, offset table
	adc dl, 0
	mov [table_at], ax
	mov [table_at + 2], dl
	xms 3
	push ds
	mov ax, 0x40
	mov ds, ax
	mov word ptr [0x67], offset again
	mov [0x69], cs
	pop ds
	mov al, 0x0f
	out 0x70, al
	mov al, 0x0a
	out 0x71, al
	mov [stack], sp
	mov [stack + 2], ss
	cli
	lgdt [table_size]
	mov ax, 1
	lmsw ax
	.byte 0xea
	.word inside, 8
inside:
	mov ax, 0x10
	mov ds, ax
	mov word ptr [0], 0x1234
	mov al, 0xfe
	out 0x64, al
	hlt
again:
	mov ax, cs
	mov ds, ax
	mov es, ax
	mov ss, [stack + 2]
	mov sp, [stack]
	sti
	smsw ax
	test al, 1
	check 'F', z
	mov si, offset moves
	mov ax, ds
	mov bx, 16
	mul bx
	add ax, offset read
	adc dl, 0
	mov [moves + 0x1a], ax
	mov [moves + 0x1c], dl
	mov cx, 1
	mov ah, 0x87
	int 0x15
	check 'G', nc
	is 'H', "word ptr [read]", 0x1234
	mov cx, 2
	mov ah, 0x87
	int 0x15
	check 'I', c
	mov dx, offset end
	mov ah, 9
	int 0x21
	mov ax, 0x4c00
	int 0x21
bad:
	push ax
	mov ah, 2
	int 0x21
	pop ax
	ret
wraps:
	push ds
	push es
	xor ax, ax
	mov ds, ax
	dec ax
	mov es, ax
	mov word ptr ds:[0x500], 0x55aa
	mov word ptr es:[0x510], 0x1221
	cmp word ptr ds:[0x500], 0x1221
	pop es
	pop ds
	ret

end:	.ascii "\r\n high done\r\n$"
text:	.ascii "0123456789"
	.balign 2
driver:	.word 0, 0
handle:	.word 0
stack:	.word 0, 0
to:	.long 10
	.word 0, text
to_segment: .word 0
to_handle: .word 0
	.long 99 * 1024
back:	.long 10
back_handle: .word 0
back_offset: .long 99 * 1024
	.word 0, read
back_segment: .word 0
table_size: .word 23
table_at: .word 0, 0
table:	.quad 0
	.word 0xffff
code_base: .word 0
	.byte 0, 0x9a
	.word 0
	.word 0xffff, 0
	.byte 0x30, 0x93
	.word 0
moves:	.space 16
	.word 1, 0
	.byte 0x30, 0x93
	.word 0
	.word 1, 0
	.byte 0, 0x93
	.word 0
	.space 16
read:	.space 10
