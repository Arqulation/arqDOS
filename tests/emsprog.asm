; Copyright (c) 2026 Magnominus
; SPDX-License-Identifier: GPL-2.0-or-later
; emstest.c has this assembled: nasm -f bin emsprog.asm. Expanded memory and upper memory blocks, on a PC with 4 MB: the first check that fails
; prints its number, and the end prints "ems works"
org 100h
cpu 286
%macro ems 1
	mov ax, %1
	int 67h
%endmacro
%macro good 0
	inc byte [number]
	or ah, ah
	jnz near bad
%endmacro
%macro is 2
	inc byte [number]
	cmp %1, %2
	jne near bad
%endmacro
	cli				; first something else: the clock goes on for a program that only asks the BIOS for it
	mov ah, 0
	int 1ah
	mov bx, dx
	add bx, 2
clock:	mov ah, 0
	int 1ah
	cmp dx, bx
	jne clock
	sti
	mov ax, 3d00h			; the driver by both ways programs look for it
	mov dx, name
	int 21h
	jc near bad
	mov bx, ax
	mov ax, 4400h
	int 21h
	test dl, 80h
	jz near bad
	mov ax, 4407h
	int 21h
	is al, 0ffh
	mov ah, 3eh
	int 21h
	mov ax, 3567h
	int 21h
	mov di, 10
	mov si, name
	mov cx, 8
	inc byte [number]
	repe cmpsb
	jne near bad
	push cs
	pop es
	ems 4000h
	good
	ems 4600h
	is ax, 0040h
	ems 4100h
	good
	is bx, 0d000h
	ems 4200h
	good
	is dx, 188			; 3 MB less 64 KB
	is bx, 188
	mov bx, 0
	ems 4300h
	is ah, 89h
	mov bx, 189
	ems 4300h
	is ah, 87h
	mov bx, 6
	ems 4300h
	good
	mov [one], dx
	mov bx, 2
	ems 4300h
	good
	mov [two], dx
	ems 4200h
	is bx, 180
	; XMS lends from the same memory
	mov ax, 4310h
	int 2fh
	mov [xms], bx
	mov [xms + 2], es
	push cs
	pop es
	mov ah, 8
	call far [xms]
	is dx, 180 * 16
	mov ah, 9			; a block of an odd size, so the next page has to be found past it
	mov dx, 3
	call far [xms]
	is ax, 1
	mov [three], dx
	mov dx, [one]			; and EMS's handles aren't its
	mov ah, 0ah
	call far [xms]
	is bl, 0a2h
	ems 4200h
	is bx, 179
	; each page written through another of the four
	mov si, 0
.write:	mov ax, si
	and al, 3
	mov ah, 44h
	mov bx, si
	mov dx, [one]
	int 67h
	good
	mov ax, si
	and ax, 3
	shl ax, 10
	add ax, 0d000h
	mov es, ax
	mov ax, si
	add ax, 1234h
	xor di, di
	mov cx, 2000h
	rep stosw
	inc si
	cmp si, 6
	jb .write
	mov dx, [one]
	mov bx, 6
	ems 4400h
	is ah, 8ah
	mov bx, 0
	ems 4404h
	is ah, 8bh
	mov dx, 77
	ems 4400h
	is ah, 83h
	; read back all through the third, with a word over two pages' edge
	mov si, 0
.read:	mov bx, si
	mov dx, [one]
	ems 4402h
	good
	push word 0d800h
	pop es
	mov ax, si
	add ax, 1234h
	is [es:0], ax
	is [es:3ffeh], ax
	inc si
	cmp si, 6
	jb .read
	push word 0d000h
	pop es
	mov dx, [one]
	mov bx, 4
	ems 4400h
	mov bx, 1
	ems 4401h
	is word [es:3fffh], 3512h	; the end of 1238h, the start of 1235h
	mov word [es:3fffh], 0abcdh
	is byte [es:3fffh], 0cdh
	is byte [es:4000h], 0abh
	; the map kept, changed and put back
	ems 4700h
	good
	ems 4700h
	is ah, 8dh
	push cs
	pop es
	mov di, buffer
	ems 4e00h
	good
	mov si, many
	mov cx, 3
	ems 5000h
	good
	push word 0d000h
	pop es
	is byte [es:1], 12h
	is byte [es:0], 36h		; page 2
	is word [es:4000h], 0ffffh	; none
	ems 4800h
	good
	is byte [es:3fffh], 0cdh
	mov si, buffer
	ems 4e01h
	good
	is byte [es:3fffh], 0cdh
	mov word [buffer], 9999h
	ems 4e01h
	is ah, 0a3h
	; more pages: they move, and what shows goes with them
	mov dx, [one]
	mov bx, 20
	ems 5100h
	good
	is bx, 20
	is byte [es:3fffh], 0cdh
	ems 4c00h
	is bx, 20
	; between pages and plain memory
	mov si, region
	mov ax, [one]
	mov [region + 5], ax
	mov [region + 16], cs
	ems 5700h
	good
	is word [buffer], 1239h
	is word [buffer + 2], 1239h
	; names
	push cs
	pop es
	mov si, name
	mov dx, [two]
	ems 5301h
	good
	mov dx, 0
	ems 5401h
	good
	is dx, [two]
	ems 4b00h
	is bx, 3
	ems 5402h			; all the handles there can be: as many as EMM386 has
	good
	is bx, 64
	mov dx, [one]
	ems 4500h
	good
	mov dx, [two]
	ems 4500h
	good
	mov dx, [three]
	mov ah, 0ah
	call far [xms]
	is ax, 1
	ems 4200h
	is bx, 188
	; upper memory
	mov ah, 10h
	mov dx, 0ffffh
	call far [xms]
	is bl, 0b0h
	is dx, 1000h
	mov ah, 10h
	mov dx, 0c00h
	call far [xms]
	is ax, 1
	is bx, 0e000h
	mov es, bx
	mov word [es:0bffeh], 5aa5h
	is word [es:0bffeh], 5aa5h
	mov ah, 10h
	mov dx, 400h
	call far [xms]
	is bx, 0ec00h
	mov ah, 10h
	mov dx, 1
	call far [xms]
	is bl, 0b1h
	mov ah, 11h
	mov dx, 0e000h
	call far [xms]
	is ax, 1
	mov ah, 11h
	call far [xms]
	is bl, 0b2h
	mov dx, yes
	jmp say
bad:	mov al, [number]
	aam
	add ax, 3030h
	mov [no + 8], ah
	mov [no + 9], al
	mov dx, no
say:	push cs
	pop ds
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
name:	db 'EMMXXXX0', 0
yes:	db 'ems works$'
no:	db 'ems bad 00$'
many:	dw 2, 0, 0ffffh, 1, 0, 3
region:	dd 4				; of page 5's end to buffer
	db 1
	dw 0, 100h, 5
	db 0
	dw 0, buffer, 0
number:	db 0
one:	dw 0
two:	dw 0
three:	dw 0
xms:	dd 0
buffer:	times 16 db 0
