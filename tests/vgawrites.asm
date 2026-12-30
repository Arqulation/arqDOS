; Copyright (c) 2026 Magnominus
; SPDX-License-Identifier: GPL-2.0-or-later
; vgawrites.asm: writes all over the VGA's memory, with the planes in a chain and not, for vgawritestest.c.
; nasm -f bin -o vgawrites.com vgawrites.asm
	cpu 486
	org 0x100
	mov ax, 0x13
	int 0x10
	push word 0xa000
	pop es
	mov ebx, 0x12345678
	xor bp, bp
again:
	; the planes: in a chain a quarter of the time, or those of a mask (one of them half of those times)
	call dice
	mov si, dx
	mov dx, 0x3c4
	mov ax, 0x0e04                  ; in a chain, and then all of them have to be written to
	mov cx, 0x0f02
	test si, 3
	jz set
	mov ax, 0x0604
	mov ch, 1
	xchg ax, di
	mov ax, si
	shr ax, 4
	mov cl, al
	and cl, 3
	shl ch, cl
	test ax, 4
	jz one
	shr ax, 3
	and al, 15
	mov ch, al
one:
	mov cl, 2
	xchg ax, di
set:
	out dx, ax
	mov ax, cx
	out dx, ax
	mov cx, 60
writes:
	call dice
	mov di, dx
	mov [es:di], bl
	call dice
	mov di, dx
	and di, 0xfffc                  ; (not over the segment's end)
	mov [es:di], bx
	call dice
	mov di, dx
	and di, 0xfffc
	mov [es:di], ebx
	call dice
	mov di, dx
	cmp di, 0xfff0
	ja odd
	mov [es:di+1], ebx
odd:
	; from a line's last byte to the next one's first
	call dice
	mov al, dh
	mov ah, 80
	mul ah
	dec ax
	mov di, ax
	cmp di, 0xfff0
	ja over
	mov [es:di], bx
over:
	dec cx
	jnz writes
	; and from the window's end to what is after it
	push es
	push word 0xa001
	pop es
	mov [es:0xffef], bx
	mov [es:0xffed], ebx
	pop es
	inc bp
	mov [count], bp
	jmp again
dice:
	imul ebx, ebx, 0x19660d
	add ebx, 0x3c6ef35f
	mov edx, ebx
	shr edx, 9
	ret
	align 2
	db 'ROUNDS'
count:	dw 0
