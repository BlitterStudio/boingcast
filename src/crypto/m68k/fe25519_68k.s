; fe25519_68k.s - the field GF(2^255 - 19) for X25519 and Ed25519.
;
; Where the curve code spends its life: one X25519 is about 2500 of these
; multiplies and squarings. Numbers are eight longwords, least significant
; first; any value below 2^256 goes in and comes out (2^256 = 38 mod p).
; Prototypes and results as the C twins in bc_fe25519.c:
;   void mul(uint32_t *h, const uint32_t *f, const uint32_t *g)
;   void sq(uint32_t *h, const uint32_t *f)
;   void mul121666(uint32_t *h, const uint32_t *f)
;   void add(h, f, g), void sub(h, f, g)
; Outputs may alias inputs. Constant flow: no branch depends on a value.
;
; _020: products by columns with the 64-bit mulu.l (68020/030/040; traps on
;       a 68060, where the dispatcher never calls them)
; _060: the same columns over sixteen 16-bit digits with mulu.w
; add and sub multiply nothing and run everywhere.

	machine	68020
	section	"CODE",code
	xdef	_bc_fe_mul_020
	xdef	_bc_fe_sq_020
	xdef	_bc_fe_mul121666_020
	xdef	_bc_fe_mul_060
	xdef	_bc_fe_sq_060
	xdef	_bc_fe_mul121666_060
	xdef	_bc_fe_add
	xdef	_bc_fe_sub

SAVED	equ	40				; d2-d7/a2-a5

; one product onto the column (\1 low, \2 middle, \3 high), f upwards and g
; downwards or the other way round; d7 = 0
UP	macro
	move.l	(a0)+,d2
	mulu.l	-(a1),d3:d2
	add.l	d2,\1
	addx.l	d3,\2
	addx.l	d7,\3
	endm
DOWN	macro
	move.l	-(a0),d2
	mulu.l	(a1)+,d3:d2
	add.l	d2,\1
	addx.l	d3,\2
	addx.l	d7,\3
	endm
; column done: store its longword, the register starts the next top
COLEND	macro
	move.l	\1,(a2)+
	moveq	#0,\1
	endm
; a whole column of \4 products
COLUP	macro
	rept	\4
	UP	\1,\2,\3
	endr
	COLEND	\1
	endm
COLDN	macro
	rept	\4
	DOWN	\1,\2,\3
	endr
	COLEND	\1
	endm

; h = f * g. The columns run zigzag, so the two pointers never need a reset.
_bc_fe_mul_020:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+8(sp),a0			; f
	move.l	SAVED+12(sp),a1			; g
	lea	-64(sp),sp			; t[16]
	move.l	sp,a2
	moveq	#0,d7
	moveq	#0,d6
	move.l	(a0)+,d4			; column 0: one product, nothing below
	mulu.l	(a1)+,d5:d4
	move.l	d4,(a2)+
	moveq	#0,d4
	addq.l	#4,a0				; column 1: f[1] g[0] + f[0] g[1]
	subq.l	#4,a1
	COLDN	d5,d6,d4,2
	addq.l	#4,a1				; column 2: f[0] g[2] ...
	COLUP	d6,d4,d5,3
	addq.l	#4,a0
	COLDN	d4,d5,d6,4
	addq.l	#4,a1
	COLUP	d5,d6,d4,5
	addq.l	#4,a0
	COLDN	d6,d4,d5,6
	addq.l	#4,a1
	COLUP	d4,d5,d6,7
	addq.l	#4,a0
	COLDN	d5,d6,d4,8			; column 7, the widest
	addq.l	#4,a0				; now the low ends move up
	COLUP	d6,d4,d5,7
	addq.l	#4,a1
	COLDN	d4,d5,d6,6
	addq.l	#4,a0
	COLUP	d5,d6,d4,5
	addq.l	#4,a1
	COLDN	d6,d4,d5,4
	addq.l	#4,a0
	COLUP	d4,d5,d6,3
	addq.l	#4,a1
	COLDN	d5,d6,d4,2
	addq.l	#4,a0
	UP	d6,d4,d5			; column 14
	move.l	d6,(a2)+
	move.l	d4,(a2)				; column 15

; t[16] on the stack to h: low half + 38 * high half, then the carry (at
; most 38) folded the same way
reduce:
	move.l	sp,a0				; low half
	lea	32(sp),a1			; high half
	move.l	64+SAVED+4(sp),a2		; h
	moveq	#38,d6
	moveq	#0,d4
	rept	4
	move.l	(a1)+,d2
	mulu.l	d6,d3:d2
	add.l	(a0)+,d2
	addx.l	d7,d3
	add.l	d4,d2
	addx.l	d7,d3
	move.l	d2,(a2)+
	move.l	(a1)+,d2
	mulu.l	d6,d4:d2
	add.l	(a0)+,d2
	addx.l	d7,d4
	add.l	d3,d2
	addx.l	d7,d4
	move.l	d2,(a2)+
	endr
	mulu.w	d6,d4
	lea	64(sp),sp
; h[8] ends at a2, d4 = amount to add at the bottom, d7 = 0, d6 = 38
ripple:
	lea	-32(a2),a2
	add.l	d4,(a2)+
	rept	7
	move.l	(a2),d2
	addx.l	d7,d2
	move.l	d2,(a2)+
	endr
	subx.l	d0,d0				; carry out once more: limb 0 is
	and.l	d6,d0				; tiny then, 38 fits
	add.l	d0,-32(a2)
	movem.l	(sp)+,d2-d7/a2-a5
	rts

; h = f * f: the products off the diagonal once, doubled, plus the diagonal.
; \1..\3 column of doubled products, \4 \5 carry from the column before
PAIR1	macro					; first product: \1 * \2 into a fresh column
	move.l	\1*4(a0),\3
	mulu.l	\2*4(a0),\4:\3
	moveq	#0,\5
	endm
PAIR	macro					; one more
	move.l	\1*4(a0),d2
	mulu.l	\2*4(a0),d3:d2
	add.l	d2,\3
	addx.l	d3,\4
	addx.l	d7,\5
	endm
TWICE	macro
	add.l	\1,\1
	addx.l	\2,\2
	addx.l	\3,\3
	endm
DIAG	macro					; \1 squared onto the column
	move.l	\1*4(a0),d2
	mulu.l	d2,d3:d2
	add.l	d2,\2
	addx.l	d3,\3
	addx.l	d7,\4
	endm
SQEND	macro					; carry in, store; \2 \3 are the next carry
	add.l	\4,\1
	addx.l	\5,\2
	addx.l	d7,\3
	move.l	\1,(a2)+
	endm

_bc_fe_sq_020:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+8(sp),a0			; f
	lea	-64(sp),sp
	move.l	sp,a2
	moveq	#0,d7
	move.l	(a0),d0				; column 0
	mulu.l	d0,d1:d0
	move.l	d0,(a2)+
	moveq	#0,d0				; carry d1, d0
	PAIR1	0,1,d4,d5,d6			; 1
	TWICE	d4,d5,d6
	SQEND	d4,d5,d6,d1,d0			; carry d5, d6
	PAIR1	0,2,d0,d1,d4			; 2
	TWICE	d0,d1,d4
	DIAG	1,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	0,3,d0,d5,d6			; 3
	PAIR	1,2,d0,d5,d6
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	PAIR1	0,4,d0,d1,d4			; 4
	PAIR	1,3,d0,d1,d4
	TWICE	d0,d1,d4
	DIAG	2,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	0,5,d0,d5,d6			; 5
	PAIR	1,4,d0,d5,d6
	PAIR	2,3,d0,d5,d6
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	PAIR1	0,6,d0,d1,d4			; 6
	PAIR	1,5,d0,d1,d4
	PAIR	2,4,d0,d1,d4
	TWICE	d0,d1,d4
	DIAG	3,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	0,7,d0,d5,d6			; 7
	PAIR	1,6,d0,d5,d6
	PAIR	2,5,d0,d5,d6
	PAIR	3,4,d0,d5,d6
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	PAIR1	1,7,d0,d1,d4			; 8
	PAIR	2,6,d0,d1,d4
	PAIR	3,5,d0,d1,d4
	TWICE	d0,d1,d4
	DIAG	4,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	2,7,d0,d5,d6			; 9
	PAIR	3,6,d0,d5,d6
	PAIR	4,5,d0,d5,d6
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	PAIR1	3,7,d0,d1,d4			; 10
	PAIR	4,6,d0,d1,d4
	TWICE	d0,d1,d4
	DIAG	5,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	4,7,d0,d5,d6			; 11
	PAIR	5,6,d0,d5,d6
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	PAIR1	5,7,d0,d1,d4			; 12
	TWICE	d0,d1,d4
	DIAG	6,d0,d1,d4
	SQEND	d0,d1,d4,d5,d6			; carry d1, d4
	PAIR1	6,7,d0,d5,d6			; 13
	TWICE	d0,d5,d6
	SQEND	d0,d5,d6,d1,d4			; carry d5, d6
	move.l	7*4(a0),d2			; 14
	mulu.l	d2,d3:d2
	add.l	d5,d2
	addx.l	d6,d3
	move.l	d2,(a2)+
	move.l	d3,(a2)				; 15
	bra	reduce

; h = f * 121666 (the ladder's (A + 2) / 4)
_bc_fe_mul121666_020:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+4(sp),a2
	move.l	SAVED+8(sp),a0
	move.l	#121666,d5
	moveq	#0,d7
	moveq	#0,d4
	rept	4
	move.l	(a0)+,d2
	mulu.l	d5,d3:d2
	add.l	d4,d2
	addx.l	d7,d3
	move.l	d2,(a2)+
	move.l	(a0)+,d2
	mulu.l	d5,d4:d2
	add.l	d3,d2
	addx.l	d7,d4
	move.l	d2,(a2)+
	endr
	moveq	#38,d6
	mulu.l	d6,d4				; carry below 2^17: 32 bits are enough
	bra	ripple

; ---- 68060: 16-bit digits. a0 and a1 walk digit arrays with the lowest
; digit first; a column is d5:d4 (at most 16 products, 36 bits), d7 = 0.

; eight longwords to sixteen digits: only the halves change places
DIGITS	macro
	rept	8
	move.l	(\1)+,d0
	swap	d0
	move.l	d0,(\2)+
	endr
	endm
UPW	macro
	move.w	(a0)+,d2
	mulu.w	-(a1),d2
	add.l	d2,d4
	addx.l	d7,d5
	endm
DOWNW	macro
	move.w	-(a0),d2
	mulu.w	(a1)+,d2
	add.l	d2,d4
	addx.l	d7,d5
	endm
; store the digit, shift the column down by 16
COLENDW	macro
	move.w	d4,(a2)+
	move.w	d5,d4
	swap	d4
	moveq	#0,d5
	endm
COLUPW	macro
	rept	\1
	UPW
	endr
	COLENDW
	endm
COLDNW	macro
	rept	\1
	DOWNW
	endr
	COLENDW
	endm

_bc_fe_mul_060:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+8(sp),a0
	move.l	SAVED+12(sp),a1
	lea	-128(sp),sp			; t 64 bytes, f 32, g 32
	lea	64(sp),a2
	DIGITS	a0,a2
	DIGITS	a1,a2
	lea	64(sp),a0
	lea	96(sp),a1
	move.l	sp,a2
	moveq	#0,d7
	moveq	#0,d5
	moveq	#0,d4
	addq.l	#2,a1				; column 0 as UP: g one past its digit
	COLUPW	1
	addq.l	#2,a0
	COLDNW	2
	addq.l	#2,a1
	COLUPW	3
	addq.l	#2,a0
	COLDNW	4
	addq.l	#2,a1
	COLUPW	5
	addq.l	#2,a0
	COLDNW	6
	addq.l	#2,a1
	COLUPW	7
	addq.l	#2,a0
	COLDNW	8
	addq.l	#2,a1
	COLUPW	9
	addq.l	#2,a0
	COLDNW	10
	addq.l	#2,a1
	COLUPW	11
	addq.l	#2,a0
	COLDNW	12
	addq.l	#2,a1
	COLUPW	13
	addq.l	#2,a0
	COLDNW	14
	addq.l	#2,a1
	COLUPW	15
	addq.l	#2,a0
	COLDNW	16				; column 15, the widest
	addq.l	#2,a0
	COLUPW	15
	addq.l	#2,a1
	COLDNW	14
	addq.l	#2,a0
	COLUPW	13
	addq.l	#2,a1
	COLDNW	12
	addq.l	#2,a0
	COLUPW	11
	addq.l	#2,a1
	COLDNW	10
	addq.l	#2,a0
	COLUPW	9
	addq.l	#2,a1
	COLDNW	8
	addq.l	#2,a0
	COLUPW	7
	addq.l	#2,a1
	COLDNW	6
	addq.l	#2,a0
	COLUPW	5
	addq.l	#2,a1
	COLDNW	4
	addq.l	#2,a0
	COLUPW	3
	addq.l	#2,a1
	COLDNW	2
	addq.l	#2,a0
	COLUPW	1
	move.w	d4,(a2)				; column 31
	bra	redw

; h = f * f over digits, f doubled off the diagonal
PAIRW	macro
	move.w	2*(\1)(a0),d2
	mulu.w	2*(\2)(a0),d2
	add.l	d2,d4
	addx.l	d7,d5
	endm
DIAGW	macro
	move.w	2*(\1)(a0),d2
	mulu.w	d2,d2
	add.l	d2,d4
	addx.l	d7,d5
	endm
; column \1: pairs (\2 + k, \1 - \2 - k) for k < \3, doubled; carry in d6:d3
SQCOL	macro
	moveq	#0,d4
	moveq	#0,d5
K	set	0
	rept	\3
	PAIRW	\2+K,\1-\2-K
K	set	K+1
	endr
	add.l	d4,d4
	addx.l	d5,d5
	ifeq	\1&1
	DIAGW	\1/2
	endc
	add.l	d3,d4
	addx.l	d7,d5
	move.w	d4,(a2)+
	move.w	d5,d4
	swap	d4
	move.l	d4,d3
	endm

_bc_fe_sq_060:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+8(sp),a1
	lea	-128(sp),sp
	lea	64(sp),a2
	DIGITS	a1,a2
	lea	64(sp),a0
	move.l	sp,a2
	moveq	#0,d7
	move.w	(a0),d3				; column 0
	mulu.w	d3,d3
	move.w	d3,(a2)+
	clr.w	d3
	swap	d3
	SQCOL	1,0,1
	SQCOL	2,0,1
	SQCOL	3,0,2
	SQCOL	4,0,2
	SQCOL	5,0,3
	SQCOL	6,0,3
	SQCOL	7,0,4
	SQCOL	8,0,4
	SQCOL	9,0,5
	SQCOL	10,0,5
	SQCOL	11,0,6
	SQCOL	12,0,6
	SQCOL	13,0,7
	SQCOL	14,0,7
	SQCOL	15,0,8
	SQCOL	16,1,7
	SQCOL	17,2,7
	SQCOL	18,3,6
	SQCOL	19,4,6
	SQCOL	20,5,5
	SQCOL	21,6,5
	SQCOL	22,7,4
	SQCOL	23,8,4
	SQCOL	24,9,3
	SQCOL	25,10,3
	SQCOL	26,11,2
	SQCOL	27,12,2
	SQCOL	28,13,1
	SQCOL	29,14,1
	SQCOL	30,15,0
	move.w	d3,(a2)				; column 31

; t[32 digits] on the stack to h, as reduce: two digits make a longword
redw:	move.l	sp,a0
	lea	32(sp),a1
	move.l	128+SAVED+4(sp),a2
	moveq	#38,d6
	moveq	#0,d4				; carry
	moveq	#0,d0
	rept	8
	move.w	(a1)+,d2
	mulu.w	d6,d2
	move.w	(a0)+,d0
	add.l	d0,d2
	add.l	d4,d2				; low word: the lower digit
	move.w	(a1)+,d3
	mulu.w	d6,d3
	move.w	(a0)+,d0
	add.l	d0,d3
	move.w	d2,d5
	clr.w	d2
	swap	d2
	add.l	d2,d3				; low word: the upper digit
	move.l	d3,d4
	clr.w	d4
	swap	d4
	swap	d3
	move.w	d5,d3
	move.l	d3,(a2)+
	endr
	mulu.w	d6,d4
	lea	128(sp),sp
	bra	ripple

; h = f * 121666 = f * 65536 + f * 56130, digit by digit
_bc_fe_mul121666_060:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	SAVED+4(sp),a2
	move.l	SAVED+8(sp),a0
	move.w	#56130,d5
	moveq	#0,d7
	moveq	#0,d4				; carry
	moveq	#0,d6				; the digit below
	rept	8
	move.l	(a0)+,d1
	move.w	d1,d2				; lower digit
	mulu.w	d5,d2
	add.l	d4,d2
	add.l	d6,d2
	moveq	#0,d6
	move.w	d1,d6
	move.w	d2,d0
	clr.w	d2
	swap	d2				; carry between the digits
	swap	d1				; upper digit
	move.w	d1,d3
	mulu.w	d5,d3
	add.l	d2,d3
	add.l	d6,d3
	moveq	#0,d6
	move.w	d1,d6
	move.l	d3,d4
	clr.w	d4
	swap	d4
	swap	d3
	move.w	d0,d3
	move.l	d3,(a2)+
	endr
	add.l	d6,d4				; below 2^17
	moveq	#38,d6
	mulu.l	d6,d4				; 32x32->32: no trap on a 68060
	bra	ripple

; ---- h = f + g; a carry out is worth 38, the second one cannot ripple
_bc_fe_add:
	move.l	a2,-(sp)
	move.l	8(sp),a2
	move.l	12(sp),a0
	move.l	16(sp),a1
	move.l	(a0)+,d0
	move.l	(a1)+,d1
	add.l	d1,d0
	move.l	d0,(a2)+
	rept	7
	move.l	(a0)+,d0
	move.l	(a1)+,d1
	addx.l	d1,d0
	move.l	d0,(a2)+
	endr
	subx.l	d0,d0
	moveq	#38,d1
	and.l	d1,d0
	lea	-32(a2),a2
	moveq	#0,d1
	add.l	d0,(a2)+
	rept	7
	move.l	(a2),d0
	addx.l	d1,d0
	move.l	d0,(a2)+
	endr
	subx.l	d0,d0
	moveq	#38,d1
	and.l	d1,d0
	add.l	d0,-32(a2)
	move.l	(sp)+,a2
	rts

; ---- h = f - g; a borrow takes 38 off
_bc_fe_sub:
	move.l	a2,-(sp)
	move.l	8(sp),a2
	move.l	12(sp),a0
	move.l	16(sp),a1
	move.l	(a0)+,d0
	move.l	(a1)+,d1
	sub.l	d1,d0
	move.l	d0,(a2)+
	rept	7
	move.l	(a0)+,d0
	move.l	(a1)+,d1
	subx.l	d1,d0
	move.l	d0,(a2)+
	endr
	subx.l	d0,d0
	moveq	#38,d1
	and.l	d1,d0
	lea	-32(a2),a2
	moveq	#0,d1
	sub.l	d0,(a2)+
	rept	7
	move.l	(a2),d0
	subx.l	d1,d0
	move.l	d0,(a2)+
	endr
	subx.l	d0,d0
	moveq	#38,d1
	and.l	d1,d0
	sub.l	d0,-32(a2)
	move.l	(sp)+,a2
	rts
