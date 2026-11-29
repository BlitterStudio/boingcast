; montsqr_68k.s - Montgomery square and product by columns, for the SRP bignum.
;
; The squaring that montmul_68k.s leaves on the table: four of five steps of
; the exponentiation square a number, and there half of the products come
; in equal pairs. Same results as bc_mont_mul_c (bc_bignum.h):
;   void bc_mont_sqr_XXX(uint32_t *out, const uint32_t *a,
;                        const uint32_t *m, uint32_t m0inv, size_t nw)
;   void bc_mont_mulc_XXX(uint32_t *out, const uint32_t *a, const uint32_t *b,
;                         const uint32_t *m, uint32_t m0inv, size_t nw)
; out may alias a or b. The columns of a*b and of q*m are summed up together
; in registers (finely integrated product scanning), nothing is written but
; one limb per column. Constant flow, the last subtraction included.
;
; _020: 64-bit mulu.l (68020/030/040; traps on a 68060, where the
;       dispatcher never calls it)
; _060: 16-bit digits with mulu.w

	machine	68020
	section	"CODE",code
	xdef	_bc_mont_sqr_020
	xdef	_bc_mont_mulc_020
	xdef	_bc_mont_sqr_060
	xdef	_bc_mont_mulc_060

SAVED	equ	44				; d2-d7/a2-a6

; locals, below the saved registers
L_N	equ	0				; limbs (digits in _060)
L_M0	equ	4
L_A	equ	8
L_M	equ	12				; _020: the caller's m, _060: digits of m
L_C1	equ	16				; squaring: upper carry word
L_OUT	equ	20
L_MM	equ	24				; the caller's m
L_Q	equ	28				; q[], later the result

; ---- d0 products onto d6:d5:d4: a0 upwards, a1 downwards; d7 = 0.
; Uses d0-d3. Eight to a round, the odd ones first: fits a 256-byte cache
; with room for the column around it.
col:	moveq	#7,d1
	and.l	d0,d1
	lsr.l	#3,d0
	move.l	d1,d2
	add.l	d1,d1
	add.l	d2,d1				; 12 bytes a product
	neg.l	d1
	jmp	(.tail,pc,d1.l*4)
.loop:	rept	8
	move.l	(a0)+,d2
	mulu.l	-(a1),d3:d2
	add.l	d2,d4
	addx.l	d3,d5
	addx.l	d7,d6
	endr
.tail:	dbra	d0,.loop
	rts

; column of q*m done: make q[i] so that the lowest long becomes 0, shift.
; a0 = &q[i], a1 = &m[1]
QSTEP	macro
	move.l	d4,d2
	mulu.l	L_M0(sp),d2
	move.l	d2,(a0)
	mulu.l	-(a1),d3:d2
	add.l	d2,d4
	addx.l	d3,d5
	addx.l	d7,d6
	endm

; frame: \1 = argument offset of m (12 for sqr, 16 for mul); the saved
; registers follow q[]
ENTER	macro
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	sp,a6
	move.l	SAVED+\1+8(a6),d0		; nw
	move.l	d0,d1
	lsl.l	#2,d1
	add.l	#L_Q,d1
	suba.l	d1,sp
	move.l	d0,L_N(sp)
	move.l	SAVED+4(a6),L_OUT(sp)
	move.l	SAVED+8(a6),L_A(sp)
	move.l	SAVED+\1(a6),L_M(sp)
	move.l	SAVED+\1(a6),L_MM(sp)
	move.l	SAVED+\1+4(a6),L_M0(sp)
	endm

; the lowest limb is done: the column moves down
SHIFT	macro
	move.l	d5,d4
	move.l	d6,d5
	moveq	#0,d6
	endm

_bc_mont_mulc_020:
	ENTER	16
	move.l	SAVED+12(a6),a4			; b
	move.l	L_A(sp),a3
	move.l	L_M(sp),a5
	moveq	#0,d7
	moveq	#0,d4
	moveq	#0,d5
	moveq	#0,d6
	suba.l	a6,a6				; a6 = column i
.lo:	addq.l	#4,a4
	addq.l	#4,a5
	move.l	a3,a0				; a[0..i] * b[i..0]
	move.l	a4,a1
	move.l	a6,d0
	addq.l	#1,d0
	bsr	col
	lea	L_Q(sp),a0			; q[0..i-1] * m[i..1]
	move.l	a5,a1
	move.l	a6,d0
	bsr	col
	QSTEP
	SHIFT
	addq.l	#1,a6
	cmpa.l	L_N(sp),a6
	bne	.lo
	lea	L_Q(sp),a2			; result over q, behind the reader
.hi:	subq.l	#1,a6				; products left in this column
	addq.l	#4,a3
	move.l	a6,d0
	beq	.last
	move.l	a3,a0
	move.l	a4,a1
	bsr	col
	lea	4(a2),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	col
	move.l	d4,(a2)+
	SHIFT
	bra	.hi
.last:	move.l	d4,(a2)
	bra	finish				; d5 = the top bit

_bc_mont_sqr_020:
	ENTER	12
	move.l	L_A(sp),a3
	move.l	L_M(sp),a5
	move.l	a3,a2				; a2 = &a[i + 1], moving
	moveq	#0,d7
	suba.l	a4,a4				; carry of the columns: a4, L_C1
	clr.l	L_C1(sp)
	suba.l	a6,a6
.lo:	addq.l	#4,a2
	addq.l	#4,a5
	moveq	#0,d4
	moveq	#0,d5
	moveq	#0,d6
	move.l	a3,a0				; the pairs of a[0..i] * a[i..0]
	move.l	a2,a1
	move.l	a6,d0
	addq.l	#1,d0
	bsr	sqcol
	lea	L_Q(sp),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	col
	QSTEP
	move.l	d5,a4
	move.l	d6,L_C1(sp)
	addq.l	#1,a6
	cmpa.l	L_N(sp),a6
	bne	.lo
	; a2 = &a[n] stays, the low end a3 moves up now; the result pointer
	; takes a register from there on: d-registers are all in use
	move.l	a2,L_A(sp)
	lea	L_Q(sp),a2
.hi:	subq.l	#1,a6
	addq.l	#4,a3
	move.l	a6,d0
	beq	.last
	moveq	#0,d4
	moveq	#0,d5
	moveq	#0,d6
	move.l	a3,a0
	move.l	L_A(sp),a1
	bsr	sqcol
	lea	4(a2),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	col
	move.l	d4,(a2)+
	move.l	d5,a4
	move.l	d6,L_C1(sp)
	bra	.hi
.last:	move.l	a4,(a2)
	move.l	L_C1(sp),d5
	bra	finish

; a whole squaring column with d0 products: the pairs doubled, the one in
; the middle (odd d0) once, plus the carry from before. The stack holds one
; return address here, so L_C1 sits 4 higher.
sqcol:	move.l	d0,-(sp)
	lsr.l	#1,d0
	bsr	col
	add.l	d4,d4
	addx.l	d5,d5
	addx.l	d6,d6
	move.l	(sp)+,d0
	lsr.l	#1,d0
	bcc.s	.even				; the column number is public
	move.l	(a0),d2
	mulu.l	d2,d3:d2
	add.l	d2,d4
	addx.l	d3,d5
	addx.l	d7,d6
.even:	move.l	L_C1+4(sp),d2
	add.l	a4,d4
	addx.l	d2,d5
	addx.l	d7,d6
	rts

; t = L_Q(sp) with the top bit in d5, below 2 m: out = t - m, or t if that
; went below 0. Both are computed, a mask picks.
finish:	move.l	L_N(sp),d1
	subq.l	#1,d1
	lea	L_Q(sp),a0
	move.l	L_MM(sp),a1
	move.l	L_OUT(sp),a2
	move.l	d1,d0
	add.l	d7,d7				; X = 0
.sub:	move.l	(a0)+,d2
	move.l	(a1)+,d3
	subx.l	d3,d2
	move.l	d2,(a2)+
	dbra	d0,.sub
	subx.l	d7,d5				; -1 if t < m, else 0
	lea	L_Q(sp),a0
	move.l	L_OUT(sp),a2
.pick:	move.l	(a2),d2
	move.l	(a0)+,d3
	eor.l	d2,d3
	and.l	d5,d3
	eor.l	d3,d2
	move.l	d2,(a2)+
	dbra	d1,.pick
	move.l	a0,sp				; behind q: the saved registers
	movem.l	(sp)+,d2-d7/a2-a6
	rts

; ---- 68060: the same over 16-bit digits, lowest first. A column is d5:d4
; (at most 4 nw products, 41 bits). a and m are copied as digits (halves of
; every long swapped); L_N counts digits, d6 is free.

W_N	equ	0				; digits
W_M0	equ	4				; .w, at offset 6 as a long's low half
W_A	equ	8				; digits of a
W_B	equ	12				; digits of b (product only)
W_M	equ	16				; digits of m
W_OUT	equ	20
W_MM	equ	24
W_C	equ	28				; squaring: carry of the columns
W_NW	equ	32				; longs
W_FP	equ	36				; the saved registers
W_Q	equ	40				; q[] digits, then the copies

colw:	moveq	#15,d1
	and.l	d0,d1
	lsr.l	#4,d0
	neg.l	d1				; 8 bytes a product
	jmp	(.tail,pc,d1.l*8)
.loop:	rept	16
	move.w	(a0)+,d2
	mulu.w	-(a1),d2
	add.l	d2,d4
	addx.l	d7,d5
	endr
.tail:	dbra	d0,.loop
	rts

; a0 = &q[i], a1 = &m[1] as in QSTEP, then the column moves down 16 bits
QSTEPW	macro
	move.w	d4,d2
	mulu.w	W_M0+2(sp),d2
	move.w	d2,(a0)
	mulu.w	-(a1),d2
	add.l	d2,d4
	addx.l	d7,d5
	endm
SHIFTW	macro
	move.w	d5,d4
	swap	d4
	moveq	#0,d5
	endm

; longs at a0 to digits at a1, d1 + 1 longs
digits:	move.l	(a0)+,d0
	swap	d0
	move.l	d0,(a1)+
	dbra	d1,digits
	rts

; \1 = argument offset of m, \2 = number of copies (a, m or a, b, m)
ENTERW	macro
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	sp,a6
	move.l	SAVED+\1+8(a6),d3		; nw
	move.l	d3,d1
	lsl.l	#2,d1
	move.l	d1,d4				; bytes of a number
	move.l	d1,d2
	rept	\2
	add.l	d4,d1
	endr
	add.l	#W_Q,d1
	suba.l	d1,sp
	move.l	a6,W_FP(sp)
	move.l	d3,W_NW(sp)
	move.l	d3,d1
	add.l	d1,d1
	move.l	d1,W_N(sp)
	move.l	SAVED+4(a6),W_OUT(sp)
	move.l	SAVED+\1(a6),W_MM(sp)
	move.l	SAVED+\1+4(a6),W_M0(sp)
	lea	W_Q(sp),a1
	adda.l	d4,a1				; behind q
	subq.l	#1,d3
	move.l	a1,W_A(sp)
	move.l	SAVED+8(a6),a0
	move.l	d3,d1
	bsr	digits
	move.l	a1,W_M(sp)
	move.l	SAVED+\1(a6),a0
	move.l	d3,d1
	bsr	digits
	endm

_bc_mont_mulc_060:
	ENTERW	16,3
	move.l	a1,W_B(sp)
	move.l	SAVED+12(a6),a0
	move.l	d3,d1
	bsr	digits
	move.l	W_A(sp),a3
	move.l	W_B(sp),a4
	move.l	W_M(sp),a5
	moveq	#0,d7
	moveq	#0,d4
	moveq	#0,d5
	suba.l	a6,a6
.lo:	addq.l	#2,a4
	addq.l	#2,a5
	move.l	a3,a0
	move.l	a4,a1
	move.l	a6,d0
	addq.l	#1,d0
	bsr	colw
	lea	W_Q(sp),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	colw
	QSTEPW
	SHIFTW
	addq.l	#1,a6
	cmpa.l	W_N(sp),a6
	bne	.lo
	lea	W_Q(sp),a2
.hi:	subq.l	#1,a6
	addq.l	#2,a3
	move.l	a6,d0
	beq	.last
	move.l	a3,a0
	move.l	a4,a1
	bsr	colw
	lea	2(a2),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	colw
	move.w	d4,(a2)+
	SHIFTW
	bra	.hi
.last:	move.w	d4,(a2)
	clr.w	d4
	swap	d4				; the top bit
	bra	finw

_bc_mont_sqr_060:
	ENTERW	12,2
	move.l	W_A(sp),a3
	move.l	a3,a4				; a4 = &a[i + 1], moving
	move.l	W_M(sp),a5
	moveq	#0,d7
	clr.l	W_C(sp)
	suba.l	a6,a6
.lo:	addq.l	#2,a4
	addq.l	#2,a5
	move.l	a3,a0
	move.l	a4,a1
	move.l	a6,d6
	addq.l	#1,d6				; products in the column
	bsr	sqcolw
	lea	W_Q(sp),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	colw
	QSTEPW
	SHIFTW
	move.l	d4,W_C(sp)
	addq.l	#1,a6
	cmpa.l	W_N(sp),a6
	bne	.lo
	lea	W_Q(sp),a2
.hi:	subq.l	#1,a6
	addq.l	#2,a3
	move.l	a6,d6
	beq	.last
	move.l	a3,a0
	move.l	a4,a1
	bsr	sqcolw
	lea	2(a2),a0
	move.l	a5,a1
	move.l	a6,d0
	bsr	colw
	move.w	d4,(a2)+
	SHIFTW
	move.l	d4,W_C(sp)
	bra	.hi
.last:	move.l	W_C(sp),d4
	move.w	d4,(a2)
	clr.w	d4
	swap	d4
	bra	finw

; as sqcol, d6 products (W_C sits 4 higher here)
sqcolw:	moveq	#0,d4
	moveq	#0,d5
	move.l	d6,d0
	lsr.l	#1,d0
	bsr	colw
	add.l	d4,d4
	addx.l	d5,d5
	btst	#0,d6
	beq.s	.even
	move.w	(a0),d2
	mulu.w	d2,d2
	add.l	d2,d4
	addx.l	d7,d5
.even:	add.l	W_C+4(sp),d4
	addx.l	d7,d5
	rts

; as finish, the top bit in d4, digits put together to longs on the way
finw:	move.l	W_NW(sp),d1
	subq.l	#1,d1
	lea	W_Q(sp),a0
	move.l	W_MM(sp),a1
	move.l	W_OUT(sp),a2
	move.l	d1,d0
	add.l	d7,d7				; X = 0
.sub:	move.l	(a0)+,d2
	swap	d2
	move.l	(a1)+,d3
	subx.l	d3,d2
	move.l	d2,(a2)+
	dbra	d0,.sub
	subx.l	d7,d4
	lea	W_Q(sp),a0
	move.l	W_OUT(sp),a2
.pick:	move.l	(a2),d2
	move.l	(a0)+,d3
	swap	d3
	eor.l	d2,d3
	and.l	d4,d3
	eor.l	d3,d2
	move.l	d2,(a2)+
	dbra	d1,.pick
	move.l	W_FP(sp),sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
