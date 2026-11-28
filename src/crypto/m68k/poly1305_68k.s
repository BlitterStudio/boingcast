; poly1305_68k.s - Poly1305 block function for 68020/030/040 (vasm, Motorola).
;
; Twenty-five 32x32->64 multiplies per 16-byte block, and the 68020 eats
; each one in a single instruction. This is where the magic happens for
; every packet tag on the classic 68k.
;
; Same prototype and result as bc_poly1305_blocks_c (radix 2^26):
;   void f(uint32_t h[5], const uint32_t r[5], const uint8_t *m,
;          size_t n, uint32_t hibit)
; Uses mulu.l <ea>,Dh:Dl (32x32 -> 64), which the 68060 does not have (it
; traps into 68060.library): the dispatcher never picks this for a 68060.
;
; Per block: add the message limbs to h, then d_k = sum h_i * r_(k-i) (with
; the 5*r wrap for the upper products) into 64-bit sums, then the carry
; chain exactly as the C code does it.

	machine	68020
	section	"CODE",code
	xdef	_bc_poly1305_blocks_020

SAVED	equ	44				; d2-d7/a2-a6
LOCALS	equ	64
ARGS	equ	SAVED+LOCALS+4
A_H	equ	ARGS
A_R	equ	ARGS+4
A_M	equ	ARGS+8
A_N	equ	ARGS+12
A_HIBIT	equ	ARGS+16

; locals (from sp): h0..h4 at 0..16, r0..r4 at 20..36, s1..s4 at 40..52
H0	equ	0
H1	equ	4
H2	equ	8
H3	equ	12
H4	equ	16
R0	equ	20
R1	equ	24
R2	equ	28
R3	equ	32
R4	equ	36
S1	equ	40
S2	equ	44
S3	equ	48
S4	equ	52

; acc (d1 = high, d0 = low) += \1 * \2 (locals through a6); d2/d3 trashed
MAC	macro
	move.l	\1(a6),d2
	mulu.l	\2(a6),d3:d2
	add.l	d2,d0
	addx.l	d3,d1
	endm

; one 64-bit sum d_k into (a4)+ as hi, lo: five MACs, operands h0..h4
; against the r / s column given as \1..\5
DSUM	macro
	moveq	#0,d0
	moveq	#0,d1
	MAC	H0,\1
	MAC	H1,\2
	MAC	H2,\3
	MAC	H3,\4
	MAC	H4,\5
	move.l	d1,(a4)+
	move.l	d0,(a4)+
	endm

; little-endian 32-bit word at (a2)+ into \1 (byte loads: m may be odd)
LDLE	macro
	move.b	3(a2),\1
	lsl.l	#8,\1
	move.b	2(a2),\1
	lsl.l	#8,\1
	move.b	1(a2),\1
	lsl.l	#8,\1
	move.b	(a2),\1
	addq.l	#4,a2
	endm

; entry: copy h and r into the locals, precompute s_i = 5 * r_i, then
; loop over the blocks with a3 as the counter
_bc_poly1305_blocks_020:
	movem.l	d2-d7/a2-a6,-(sp)
	lea	-LOCALS(sp),sp
	move.l	A_H(sp),a0
	movem.l	(a0),d0-d4
	movem.l	d0-d4,H0(sp)
	move.l	A_R(sp),a1
	movem.l	(a1),d0-d4
	movem.l	d0-d4,R0(sp)
	move.l	d1,d5				; s_i = 5 * r_i
	lsl.l	#2,d5
	add.l	d1,d5
	move.l	d5,S1(sp)
	move.l	d2,d5
	lsl.l	#2,d5
	add.l	d2,d5
	move.l	d5,S2(sp)
	move.l	d3,d5
	lsl.l	#2,d5
	add.l	d3,d5
	move.l	d5,S3(sp)
	move.l	d4,d5
	lsl.l	#2,d5
	add.l	d4,d5
	move.l	d5,S4(sp)
	move.l	A_M(sp),a2
	move.l	A_N(sp),a3			; blocks left
	move.l	#$3ffffff,a5			; M26
	lea	-40(sp),sp			; room for d0..d4 (hi, lo)
	lea	40(sp),a6			; a6 = locals (h, r, s)
	bra	.test
.block:
	; t0..t3 = message words, little-endian
	LDLE	d4
	LDLE	d5
	LDLE	d6
	LDLE	d7
	move.l	a5,d3				; M26
	; h0 += t0 & M26
	move.l	d4,d0
	and.l	d3,d0
	add.l	d0,H0(a6)
	; h1 += ((t0 >> 26) | (t1 << 6)) & M26
	move.l	d4,d0
	moveq	#26,d2
	lsr.l	d2,d0
	move.l	d5,d1
	lsl.l	#6,d1
	or.l	d1,d0
	and.l	d3,d0
	add.l	d0,H1(a6)
	; h2 += ((t1 >> 20) | (t2 << 12)) & M26
	move.l	d5,d0
	moveq	#20,d2
	lsr.l	d2,d0
	move.l	d6,d1
	moveq	#12,d2
	lsl.l	d2,d1
	or.l	d1,d0
	and.l	d3,d0
	add.l	d0,H2(a6)
	; h3 += ((t2 >> 14) | (t3 << 18)) & M26
	move.l	d6,d0
	moveq	#14,d2
	lsr.l	d2,d0
	move.l	d7,d1
	moveq	#18,d2
	lsl.l	d2,d1
	or.l	d1,d0
	and.l	d3,d0
	add.l	d0,H3(a6)
	; h4 += (t3 >> 8) | hibit
	move.l	d7,d0
	lsr.l	#8,d0
	or.l	A_HIBIT+40(sp),d0
	add.l	d0,H4(a6)

	; the five sums, from the old h (plus this block): the hot spot
	move.l	sp,a4			; the 40-byte sum area below the locals
	DSUM	R0,S4,S3,S2,S1
	DSUM	R1,R0,S4,S3,S2
	DSUM	R2,R1,R0,S4,S3
	DSUM	R3,R2,R1,R0,S4
	DSUM	R4,R3,R2,R1,R0

	; carry chain: c = d >> 26, h = d & M26, next d += c
	move.l	a5,d3
	moveq	#26,d2
	moveq	#0,d4				; carry in
	moveq	#4,d7
	lea	H0(a6),a0
	move.l	sp,a4
.carry:
	move.l	(a4)+,d1			; hi
	move.l	(a4)+,d0			; lo
	moveq	#0,d6
	add.l	d4,d0				; + carry
	addx.l	d6,d1
	move.l	d0,d5
	and.l	d3,d5
	move.l	d5,(a0)+			; h_k
	lsr.l	d2,d0				; c = (lo >> 26) | (hi << 6)
	lsl.l	#6,d1
	or.l	d1,d0
	move.l	d0,d4
	dbra	d7,.carry
	; h0 += c * 5; c = h0 >> 26; h0 &= M26; h1 += c
	move.l	d4,d0
	lsl.l	#2,d0
	add.l	d4,d0
	add.l	H0(a6),d0
	move.l	d0,d1
	lsr.l	d2,d1
	and.l	d3,d0
	move.l	d0,H0(a6)
	add.l	d1,H1(a6)
	subq.l	#1,a3
; loop test at the bottom, entered from the top for n == 0
.test:
	cmpa.l	#0,a3
	bne	.block

	; done: drop the sum area, write h back, restore, return
	lea	40(sp),sp
	move.l	A_H(sp),a0
	movem.l	H0(sp),d0-d4
	movem.l	d0-d4,(a0)
	lea	LOCALS(sp),sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
