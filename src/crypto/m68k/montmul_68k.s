; montmul_68k.s - Montgomery product for the SRP bignum, 68020/030/040.
;
; The engine room of the pairing: a 3072-bit modexp is thousands of these,
; so every instruction in the two inner loops counts. mulu.l with a 64-bit
; result does in one go what C has to fake with library calls.
;
; Same prototype and result as bc_mont_mul_c (bc_bignum.h):
;   void f(uint32_t *out, const uint32_t *a, const uint32_t *b,
;          const uint32_t *m, uint32_t m0inv, size_t nw)
; out = a * b / 2^(32 nw) mod m, limbs little-endian (index 0 lowest);
; out may alias a or b. CIOS with the 64-bit mulu.l (not on a 68060, where
; it traps; the dispatcher keeps the 060 on C).
;
; Register map: a0 = t, a2 = b[i], a4 = a[] or m[], a5 = t walker,
; a6 = argument base, d5 = nw, d6 = b[i] or q, d4 = carry, d7 = 0.

	machine	68020
	section	"CODE",code
	xdef	_bc_mont_mul_020

SAVED	equ	44				; d2-d7/a2-a6
ARGS	equ	SAVED+4
A_OUT	equ	ARGS
A_A	equ	ARGS+4
A_B	equ	ARGS+8
A_M	equ	ARGS+12
A_M0	equ	ARGS+16
A_NW	equ	ARGS+20

; entry: carve t[] out of the stack, clear it, start the outer loop
_bc_mont_mul_020:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	sp,a6				; a6: arguments base (sp moves below)
	move.l	A_NW(a6),d5			; nw
	move.l	d5,d0
	addq.l	#2,d0
	lsl.l	#2,d0
	suba.l	d0,sp				; t[nw + 2] on the stack
	move.l	sp,a0				; a0 = t
	move.l	d5,d1
	addq.l	#1,d1				; clear nw + 2 longs
.clr:	clr.l	(a0)+
	dbra	d1,.clr
	move.l	sp,a0
	moveq	#0,d7				; zero for addx
	move.l	A_B(a6),a2			; b[i]
	move.l	d5,-(sp)			; outer counter (nw) at (sp); t moves to 4(sp)
	lea	4(sp),a0

.outer:
	; t += a * b[i]  (64-bit products, carry chained through d4)
	move.l	(a2)+,d6
	move.l	A_A(a6),a4
	move.l	a0,a5
	moveq	#0,d4
	move.l	d5,d1
	subq.l	#1,d1
.l1:	move.l	(a4)+,d2
	mulu.l	d6,d3:d2
	add.l	d4,d2
	addx.l	d7,d3
	add.l	(a5),d2
	addx.l	d7,d3
	move.l	d2,(a5)+
	move.l	d3,d4
	dbra	d1,.l1
	move.l	(a5),d2				; (C, t[nw]) = t[nw] + C
	add.l	d4,d2
	moveq	#0,d3
	addx.l	d7,d3
	move.l	d2,(a5)+
	move.l	d3,(a5)				; t[nw + 1] = C

	; q = t[0] * m0inv;  t = (t + q m) / 2^32
	; (the low word becomes zero by design, so the shift is free:
	;  every store simply lands one long lower)
	move.l	(a0),d6
	mulu.l	A_M0(a6),d6
	move.l	A_M(a6),a4
	move.l	a0,a5
	move.l	(a4)+,d2			; t[0] + q m[0]: only the carry is kept
	mulu.l	d6,d3:d2
	add.l	(a5)+,d2
	addx.l	d7,d3
	move.l	d3,d4
	move.l	d5,d1
	subq.l	#2,d1
	bmi.s	.l2done				; nw == 1
.l2:	move.l	(a4)+,d2
	mulu.l	d6,d3:d2
	add.l	d4,d2
	addx.l	d7,d3
	add.l	(a5)+,d2
	addx.l	d7,d3
	move.l	d2,-8(a5)			; t[j - 1]
	move.l	d3,d4
	dbra	d1,.l2
.l2done:
	move.l	(a5),d2				; (C, t[nw - 1]) = t[nw] + C
	add.l	d4,d2
	moveq	#0,d3
	addx.l	d7,d3
	move.l	d2,-4(a5)
	move.l	4(a5),d2			; t[nw] = t[nw + 1] + C
	add.l	d3,d2
	move.l	d2,(a5)
	subq.l	#1,(sp)
	bne	.outer

	; if t[nw] != 0 or t >= m: t -= m
	; (compare from the top limb down; equal all the way also subtracts)
	move.l	A_M(a6),a3
	move.l	d5,d0
	lsl.l	#2,d0
	tst.l	(a0,d0.l)
	bne.s	.sub
	move.l	d5,d1
	subq.l	#1,d1
.cmp:	move.l	d1,d0
	lsl.l	#2,d0
	move.l	(a0,d0.l),d2
	cmp.l	(a3,d0.l),d2
	bhi.s	.sub
	bcs.s	.copy
	dbra	d1,.cmp
.sub:	move.l	a0,a5
	move.l	d5,d1
	subq.l	#1,d1
	moveq	#0,d0
	add.l	d0,d0				; X = 0
.sloop:	move.l	(a5),d2
	move.l	(a3)+,d3
	subx.l	d3,d2
	move.l	d2,(a5)+
	dbra	d1,.sloop
; t to out, then the stack goes back in one move
.copy:	move.l	A_OUT(a6),a1
	move.l	a0,a5
	move.l	d5,d1
	subq.l	#1,d1
.cloop:	move.l	(a5)+,(a1)+
	dbra	d1,.cloop

	move.l	a6,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
