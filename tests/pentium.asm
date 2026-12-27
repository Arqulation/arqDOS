; Copyright (c) 2026 Magnominus
; SPDX-License-Identifier: GPL-2.0-or-later
; pentiumtest.c has this assembled: nasm -f bin pentium.asm. What the Pentium has and the 80486 hasn't, each with a letter when it is right:
; its name and features, its counter of clocks, CMPXCHG8B, the fourth control register, and from protected mode a page of 4 MB and a
; virtual-8086 task with interrupts of its own
org 100h
cpu 586
%define TABLES 60000h			; the page directory, then the task's state segment
	pushfd				; I: the flag that says CPUID is there
	pop eax
	mov ebx, eax
	xor eax, 200000h
	push eax
	popfd
	pushfd
	pop eax
	cmp eax, ebx
	je near done
	mov al, 'I'
	call say
	xor eax, eax			; N: its name
	cpuid
	cmp ebx, 'Genu'
	jne near done
	cmp edx, 'ineI'
	jne near done
	cmp ecx, 'ntel'
	jne near done
	mov al, 'N'
	call say
	mov eax, 1			; M or P: with MMX or without
	cpuid
	and ah, 15
	cmp ah, 5
	jne near done
	mov al, 'P'
	test edx, 800000h
	jz .plain
	mov al, 'M'
.plain:	call say
	and edx, 1bfh
	cmp edx, 1bfh
	jne near done
	rdtsc				; T: the clocks pass, and by RDMSR they are the same
	mov esi, eax
	mov ecx, 1000
.wait:	dec ecx
	jnz .wait
	mov ecx, 10h
	rdmsr
	sub eax, esi
	cmp eax, 1000
	jb near done
	cmp eax, 8000
	ja near done
	mov al, 'T'
	call say
	mov eax, 11223344h		; X: 64 bits exchanged when they are the same, and only then
	mov edx, 55667788h
	mov ebx, 1
	mov ecx, 2
	cmpxchg8b [pair]
	jnz near done
	cmpxchg8b [pair]
	jz near done
	cmp eax, 1
	jne near done
	cmp edx, 2
	jne near done
	mov al, 'X'
	call say
	mov eax, 11h			; 4: virtual-8086 extensions, and 4 MB pages
	mov cr4, eax
	mov ebx, cr4
	cmp eax, ebx
	jne near done
	mov al, '4'
	call say

	mov ax, cs			; the tables
	mov [backs], ax
	mov [task8086 + 4], ax
	movzx eax, ax
	shl eax, 4
	mov [base], eax
	mov [gdt + 8 + 2], eax
	mov byte [gdt + 8 + 5], 9ah
	mov [gdt + 24 + 2], eax
	mov byte [gdt + 24 + 5], 9ah
	mov [gdt + 32 + 2], eax
	mov byte [gdt + 32 + 5], 92h
	add eax, gdt
	mov [gdtr + 2], eax
	mov eax, [base]
	add eax, idt
	mov [idtr + 2], eax
	mov ax, TABLES >> 4
	mov es, ax
	xor di, di
	xor eax, eax
	mov cx, 2048 + 1024
	rep stosd
	mov dword [es:0], 87h		; the first 4 MB, and again behind themselves
	mov dword [es:4], 87h
	mov dword [es:1000h + 4], TABLES + 3000h	; the stack for level 0
	mov dword [es:1000h + 8], 16
	mov word [es:1000h + 102], 104 + 32
	mov byte [es:1000h + 104 + 61h / 8], 2		; INT 61h isn't the program's own
	mov byte [es:1000h + 104 + 32 + 1000h], 0ffh
	push es
	xor ax, ax
	mov es, ax
	mov word [es:60h * 4], mine
	mov [es:60h * 4 + 2], cs
	pop es
	cli
	push dword 2			; (DOS starts programs with the nested task flag)
	popfd
	mov [stack], sp
	lgdt [gdtr]
	lidt [idtr]
	mov eax, TABLES
	mov cr3, eax
	mov eax, cr0
	or eax, 80000001h
	mov cr0, eax
	jmp 8:inside
bits 32
inside:	mov ax, 16
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov esp, TABLES + 3000h
	mov ax, 40
	ltr ax
	mov eax, [TABLES + 400000h]	; B: the same memory at both ends, and what was touched is marked
	cmp eax, 0e7h
	jne out32
	mov dword [TABLES + 400000h + 3800h], 12345678h
	cmp dword [TABLES + 3800h], 12345678h
	jne out32
	cmp dword [TABLES + 4], 0e7h
	jne out32
	mov ebp, [cs:base]
	mov byte [ebp + big], 1
	movzx eax, word [ebp + backs]
	push eax			; GS FS DS ES SS SP flags CS IP, and off into virtual-8086 mode
	push eax
	push eax
	push eax
	push eax
	push dword 0fff0h
	push dword 20202h		; (the real interrupts let through, though none comes; its own not)
	push eax
	push dword task
	mov al, 0ffh
	out 21h, al
	iretd
; A general protection fault: from INT 61h, then from STI with an interrupt kept
guard:	mov ebp, [cs:base]
	mov ax, 16
	mov ds, ax
	inc byte [ebp + faults]
	cmp byte [ebp + faults], 2
	je .out
	add esp, 4
	add dword [esp], 2		; past it
	or dword [esp + 8], 100000h	; one is kept
	iretd
.out:
out32:	jmp 24:out16
bits 16
out16:	mov ax, 32
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov eax, cr0
	and eax, 7ffffffeh
	mov cr0, eax
	jmp far [task8086 + 2]
real:	mov ax, cs
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov sp, [stack]
	lidt [oldidt]
	xor eax, eax
	mov cr4, eax
	mov al, 0
	out 21h, al
	sti
	cmp byte [big], 1
	jne done
	mov al, 'B'
	call say
	cmp byte [good], 3		; V: its flag, its interrupt
	jne done
	mov al, 'V'
	call say
	cmp byte [faults], 2		; F: and the two faults
	jne done
	mov al, 'F'
	call say
done:	mov ax, 4c00h
	int 21h
say:	pushad
	mov dl, al
	mov ah, 2
	int 21h
	popad
	ret
; The task, whose I/O privilege level isn't 3
task:	cli
	pushf
	pop ax
	and ax, 3200h
	cmp ax, 3000h
	jne .no
	sti
	pushf
	pop ax
	and ax, 3200h
	cmp ax, 3200h
	jne .no
	inc byte [good]
	int 60h
	pushf				; (and back as it was)
	pop ax
	test ax, 200h
	jz .no
	inc byte [good]
.no:	cli
	int 61h
	sti				; (it never comes past this)
	mov byte [good], 0
	jmp .no
mine:	pushf
	pop ax
	test ax, 200h
	jnz .no
	inc byte [good]
.no:	iret
	align 8
pair:	dd 11223344h, 55667788h
base:	dd 0
backs:	dw 0
stack:	dw 0
task8086: dw 0, real, 0
big:	db 0
good:	db 0
faults:	db 0
	align 8
gdt:	dq 0
	dw 0ffffh, 0, 9a00h, 0040h	; 8: this in 32 bits
	dw 0ffffh, 0, 9200h, 00cfh	; 16: everything
	dw 0ffffh, 0, 9a00h, 0		; 24: this in 16
	dw 0ffffh, 0, 9200h, 0		; 32: its data
	dw 1fffh, TABLES + 1000h & 0ffffh, 8900h | (TABLES + 1000h) >> 16, 0	; 40: the task
gdtr:	dw 47
	dd 0
idt:	times 13 dq 0
	dw guard, 8, 8e00h, 0
idtr:	dw 14 * 8 - 1
	dd 0
oldidt:	dw 3ffh
	dd 0
