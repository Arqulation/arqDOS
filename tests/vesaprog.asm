; Copyright (c) 2026 Magnominus
; SPDX-License-Identifier: GPL-2.0-or-later
; vesatest.c has this assembled: nasm -f bin vesaprog.asm. In every mode the BIOS lists it fills the memory through the window, then all in
; one from protected mode, waits for a key after each, and says so at the end
org 100h
cpu 386
	mov ax, cs
	mov [backs], ax
	movzx eax, ax
	shl eax, 4
	mov [gdt + 24 + 2], eax		; the 16-bit code's base, and the 32-bit's
	mov byte [gdt + 24 + 5], 9ah
	lea ebx, [eax + copy]
	mov [gdt + 8 + 2], ebx
	mov byte [gdt + 8 + 5], 9ah
	add eax, gdt
	mov [gdtr + 2], eax
	in al, 92h			; address line 20
	or al, 2
	and al, 0feh
	out 92h, al
	mov ax, 4f0ah			; the code for protected mode, copied, and a way back behind it
	xor bx, bx
	int 10h
	cmp ax, 4fh
	jne bad
	push ds
	push es
	pop ds
	mov si, di
	pop es
	mov di, copy
	push cx
	rep movsb
	push cs
	pop ds
	pop cx
	mov [behind], cx
	mov ax, 4f00h
	mov di, info
	int 10h
	cmp ax, 4fh
	jne bad
	cmp dword [info], 'VESA'
	jne bad
	lgs si, [info + 14]
next:	mov cx, [gs:si]
	inc cx
	jz near over
	dec cx
	add si, 2
	push ds
	pop es
	mov ax, 4f01h
	mov di, mode
	int 10h
	cmp ax, 4fh
	jne bad
	cmp byte [mode + 25], 4		; planes
	je next
	; through the window
	mov bx, cx
	mov ax, 4f02h
	int 10h
	cmp ax, 4fh
	jne bad
	xor dx, dx
	mov edi, 0
.bank:	mov ax, 4f05h
	xor bx, bx
	call far [mode + 12]
	push word 0a000h
	pop es
	xor bx, bx
.dword:	imul eax, edi, 9e3779b1h
	rol eax, 9
	mov [es:bx], eax
	add edi, 4
	add bx, 4
	jnz .dword
	inc dx
	cmp dx, 32
	jb .bank
	mov ax, 4f07h
	mov bx, 80h
	mov cx, 4
	mov dx, 3
	int 10h
	cmp ax, 4fh
	jne bad
	call wait_key
	; all in one, set by the code for protected mode
	mov bx, [gs:si - 2]
	or bx, 4000h
	mov ax, 4f02h
	int 10h
	cmp ax, 4fh
	jne bad
	mov eax, [mode + 40]
	mov [linear], eax
	mov word [what], 2
	mov bx, 80h
	mov cx, 1234h
	mov dx, 1
	mov byte [fill], 1
	call protected
	mov word [what], 0
	xor bx, bx
	mov dx, 5
	mov byte [fill], 0
	call protected
	mov ax, 4f05h
	mov bx, 100h
	int 10h
	cmp dx, 5
	jne bad
	call wait_key
	jmp next
over:	mov ax, 3
	int 10h
	mov dx, good
	jmp say
bad:	mov ax, 3
	int 10h
	mov dx, wrong
say:	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
wait_key: mov ah, 0
	int 16h
	ret

protected: pushad
	push es
	push bx
	mov bx, [behind]		; behind the table: call the function, and return as 16-bit code called
	add bx, copy
	mov dword [bx], 0cb66d3ffh	; call ebx; o16 retf
	pop bx
	cli
	lgdt [gdtr]
	mov eax, cr0
	or al, 1
	mov cr0, eax
	jmp 18h:.in
.in:	mov ax, 10h
	mov es, ax
	cmp byte [fill], 0
	je .call
	mov edi, [linear]
	xor esi, esi
.dword:	imul eax, esi, 9e3779b1h
	ror eax, 5
	mov [es:edi + esi], eax
	add esi, 4
	cmp esi, 200000h
	jb .dword
.call:	push ebx
	pop eax				; (the function is given in EBX, what it takes in BX: by way of EBP)
	mov ebp, eax
	mov di, [what]
	add di, copy
	movzx edi, word [di]
	mov bx, bp
	mov eax, [behind]
	mov [away], ax
	mov word [away + 2], 8
	; call edi instead
	mov bx, [behind]
	mov byte [bx + copy + 1], 0d7h
	mov bx, bp
	call far [away]
	mov eax, cr0
	and al, 0feh
	mov cr0, eax
	jmp far [back]
.real:	sti
	pop es
	popad
	ret
back:	dw protected.real
backs:	dw 0
gdt:	dq 0
	dw 0ffffh, 0, 0, 0040h		; 32 bits, its base to come
	dw 0ffffh, 0, 9200h, 00cfh	; everything
	dw 0ffffh, 0, 0, 0		; this
gdtr:	dw 31
	dd 0
linear:	dd 0
behind:	dd 0
away:	dd 0
what:	dw 0
fill:	db 0
good:	db 'vesa works$'
wrong:	db 'vesa fails$'
mode:	times 256 db 0
info:	times 256 db 0
copy:	times 256 db 0
