; chacha20_68k.s - ChaCha20 block function for 68020+ (vasm, Motorola syntax).
;
; Hand-rolled ARX for the real thing: add, eor, and rotations the 68k does
; in one or two instructions each. No tables of S-boxes, no multiplies,
; just registers spinning like a copper bar.
;
; Same prototype and output as bc_chacha20_blocks_c (bc_crypto_ref.h):
;   void f(uint8_t *out, const uint32_t key[8], const uint8_t nonce[12],
;          uint32_t counter, size_t n)
; vbcc passes the arguments on the stack; d0/d1/a0/a1 are scratch.
;
; Two variants:
;   _bc_chacha20_blocks_020  the eight quarter-rounds run from a table, so
;                            the round loop fits the 256-byte instruction
;                            cache of the 68020/68030
;   _bc_chacha20_blocks_040  a double round fully unrolled (68040/68060:
;                            4 KB / 8 KB caches)
; Rotations: <<<16 = swap, <<<12 = swap + ror #4, <<<8 = rol #8, <<<7 = rol #7.
; The state lives in a 64-byte stack frame; output is little-endian.
; (One frame of in[] plus one of x[], see FRAME below.)

	machine	68020
	section	"CODE",code

	xdef	_bc_chacha20_blocks_020
	xdef	_bc_chacha20_blocks_040

; frame: in[16] at 0, x[16] at 64; saved registers above
FRAME	equ	128
SAVED	equ	44				; d2-d7/a2-a6
ARGS	equ	FRAME+SAVED+4
A_OUT	equ	ARGS
A_KEY	equ	ARGS+4
A_NONCE	equ	ARGS+8
A_CTR	equ	ARGS+12
A_N	equ	ARGS+16

; one quarter-round on x[\1..\4] (byte offsets from a0): load four, mix,
; store four. d0..d3 = a, b, c, d of RFC 8439.
QR	macro
	move.l	\1(a0),d0
	move.l	\2(a0),d1
	move.l	\3(a0),d2
	move.l	\4(a0),d3
	add.l	d1,d0
	eor.l	d0,d3
	swap	d3
	add.l	d3,d2
	eor.l	d2,d1
	swap	d1
	ror.l	#4,d1
	add.l	d1,d0
	eor.l	d0,d3
	rol.l	#8,d3
	add.l	d3,d2
	eor.l	d2,d1
	rol.l	#7,d1
	move.l	d0,\1(a0)
	move.l	d1,\2(a0)
	move.l	d2,\3(a0)
	move.l	d3,\4(a0)
	endm

; set up in[] from the arguments (shared by both variants): constants
; "expand 32-byte k", key, counter, then the nonce as three little-endian
; words; a2 = out on exit
SETUP	macro
	movem.l	d2-d7/a2-a6,-(sp)
	lea	-FRAME(sp),sp
	move.l	#$61707865,(sp)
	move.l	#$3320646e,4(sp)
	move.l	#$79622d32,8(sp)
	move.l	#$6b206574,12(sp)
	move.l	A_KEY(sp),a1
	movem.l	(a1),d0-d7
	movem.l	d0-d7,16(sp)
	move.l	A_CTR(sp),48(sp)
	move.l	A_NONCE(sp),a1
	moveq	#2,d7
	lea	52(sp),a2
.nonce\@:
	move.b	3(a1),d0			; little-endian word, built byte by byte
	lsl.l	#8,d0
	move.b	2(a1),d0
	lsl.l	#8,d0
	move.b	1(a1),d0
	lsl.l	#8,d0
	move.b	(a1),d0
	addq.l	#4,a1
	move.l	d0,(a2)+
	dbra	d7,.nonce\@
	move.l	A_OUT(sp),a2
	endm

; copy in[] to x[] (a0 = x afterwards): four movem.l, 64 bytes, gone
COPYIN	macro
	movem.l	(sp),d0-d7
	movem.l	d0-d7,64(sp)
	movem.l	32(sp),d0-d7
	movem.l	d0-d7,96(sp)
	lea	64(sp),a0
	endm

; x[] + in[] to out, little-endian; a2 advances; next counter
FINISH	macro
	lea	64(sp),a0
	move.l	sp,a1
	moveq	#15,d7
.out\@:
	move.l	(a0)+,d0
	add.l	(a1)+,d0
	move.b	d0,(a2)				; little-endian, byte stores:
	lsr.l	#8,d0				; out may be unaligned
	move.b	d0,1(a2)
	lsr.l	#8,d0
	move.b	d0,2(a2)
	lsr.l	#8,d0
	move.b	d0,3(a2)
	addq.l	#4,a2
	dbra	d7,.out\@
	addq.l	#1,48(sp)
	endm

; drop the frame, restore the registers, home
DONE	macro
	lea	FRAME(sp),sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
	endm

;---------------------------------------------------------------- 68020/030
; The table-driven variant: one quarter-round body, eight times per
; double round, operands from qrtab. Small enough to live in the 256-byte
; I-cache, so the loop runs without touching the bus for code.

_bc_chacha20_blocks_020:
	SETUP
.block:
	tst.l	A_N(sp)
	beq	.done
	COPYIN
	moveq	#9,d6				; ten double rounds
.round:
	lea	qrtab(pc),a3			; back to the first column
	moveq	#7,d5				; eight quarter-rounds
.qr:
	move.w	(a3)+,d4			; four byte offsets for this QR
	move.w	(a3)+,a4
	move.w	(a3)+,a5
	move.w	(a3)+,a6
	move.l	(a0,d4.w),d0
	move.l	(a0,a4.w),d1
	move.l	(a0,a5.w),d2
	move.l	(a0,a6.w),d3
	add.l	d1,d0
	eor.l	d0,d3
	swap	d3
	add.l	d3,d2
	eor.l	d2,d1
	swap	d1
	ror.l	#4,d1
	add.l	d1,d0
	eor.l	d0,d3
	rol.l	#8,d3
	add.l	d3,d2
	eor.l	d2,d1
	rol.l	#7,d1
	move.l	d0,(a0,d4.w)
	move.l	d1,(a0,a4.w)
	move.l	d2,(a0,a5.w)
	move.l	d3,(a0,a6.w)
	dbra	d5,.qr
	dbra	d6,.round
	FINISH
	subq.l	#1,A_N(sp)
	bra	.block
.done:
	DONE

; byte offsets of a, b, c, d for each quarter-round: four columns, then
; four diagonals
	cnop	0,4
qrtab:	dc.w	0,16,32,48, 4,20,36,52, 8,24,40,56, 12,28,44,60
	dc.w	0,20,40,60, 4,24,44,48, 8,28,32,52, 12,16,36,56

;---------------------------------------------------------------- 68040/060
; The unrolled variant: the big caches swallow a whole double round, so
; the offsets become immediates and the table lookups vanish.

_bc_chacha20_blocks_040:
	SETUP
.block:
	tst.l	A_N(sp)
	beq	.done
	COPYIN
	moveq	#9,d6				; ten double rounds
.round:
	QR	0,16,32,48			; columns
	QR	4,20,36,52
	QR	8,24,40,56
	QR	12,28,44,60
	QR	0,20,40,60			; diagonals
	QR	4,24,44,48
	QR	8,28,32,52
	QR	12,16,36,56
	dbra	d6,.round
	FINISH
	subq.l	#1,A_N(sp)
	bra	.block
.done:
	DONE
