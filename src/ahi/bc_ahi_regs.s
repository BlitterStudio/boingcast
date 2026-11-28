; bc_ahi_regs.s - AHIsub_Disable and AHIsub_Enable for boingcast.audio.
;
; Eight instructions of pure discipline. ahi_sub.doc: these calls must
; preserve all registers and they nest. The stubs save everything the C
; side may trash, call it (a2 = AHIAudioCtrlDrv) and restore. The C side
; only counts and signals the slave, so they never block (as filesave.audio
; does it).

	section	"CODE",code
	xdef	_bc_ahisub_disable
	xdef	_bc_ahisub_enable
	xref	_bc_disable_c
	xref	_bc_enable_c

; AHIsub_Disable: stash the scratch set plus a6, count one level deeper
_bc_ahisub_disable:
	movem.l	d0-d1/a0-a1/a6,-(sp)
	jsr	_bc_disable_c
	movem.l	(sp)+,d0-d1/a0-a1/a6
	rts

; AHIsub_Enable: same wrapping, one level back up (wakes the slave at zero)
_bc_ahisub_enable:
	movem.l	d0-d1/a0-a1/a6,-(sp)
	jsr	_bc_enable_c
	movem.l	(sp)+,d0-d1/a0-a1/a6
	rts
