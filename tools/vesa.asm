; Copyright (c) 2026 Magnominus
; SPDX-License-Identifier: GPL-2.0-or-later
; What the VESA BIOS gives programs to call themselves; src/pc/vesa.c has it assembled: nasm -f bin vesa.asm
; The table and code for protected mode (function 0Ah): all of it may be copied anywhere
bits 32
org 0
table:	dw window, start, palette, ports
window:	push eax			; DX = the bank
	push edx
	mov ah, dl
	mov al, 6ah
	mov dx, 3d4h
	out dx, ax
	pop edx
	pop eax
	ret
start:	push eax			; DX:CX = the first dot's address in units of 4 bytes, BL's top bit to wait
	push ecx
	push edx
	mov ah, dl
	mov al, 69h
	mov dx, 3d4h
	out dx, ax
	mov al, 0ch
	mov ah, ch
	out dx, ax
	mov al, 0dh
	mov ah, cl
	out dx, ax
	call retrace
	pop edx
	pop ecx
	pop eax
	ret
palette: push eax			; CX colours from DX on, from ES:EDI, BL's top bit to wait
	push ecx
	push edx
	push edi
	call retrace
	movzx ecx, cx
	jecxz .out
	mov al, dl
	mov dx, 3c8h
	out dx, al
	inc edx
.next:	mov al, [es:edi + 2]
	out dx, al
	mov al, [es:edi + 1]
	out dx, al
	mov al, [es:edi]
	out dx, al
	add edi, 4
	dec ecx
	jnz .next
.out:	pop edi
	pop edx
	pop ecx
	pop eax
	ret
retrace:	test bl, 80h
	jz .out
	push eax
	push edx
	mov dx, 3dah
.in:	in al, dx
	test al, 8
	jnz .in
.not:	in al, dx
	test al, 8
	jz .not
	pop edx
	pop eax
.out:	ret
ports:	dw 3c8h, 3c9h, 3d4h, 3d5h, 3dah, 0ffffh, 0ffffh

