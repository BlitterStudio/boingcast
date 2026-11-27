; bc_ahi_regs.s - AHIsub_Disable and AHIsub_Enable for boingcast.audio.
;
; ahi_sub.doc: these calls must preserve all registers and they nest. The
; stubs save everything and call the C side (a2 = AHIAudioCtrlDrv), which
; only counts and signals the slave, so they never block (as filesave.audio).

	section	"CODE",code
	xdef	_bc_ahisub_disable
	xdef	_bc_ahisub_enable
	xref	_bc_disable_c
	xref	_bc_enable_c

_bc_ahisub_disable:
	movem.l	d0-d1/a0-a1/a6,-(sp)
	jsr	_bc_disable_c
	movem.l	(sp)+,d0-d1/a0-a1/a6
	rts

_bc_ahisub_enable:
	movem.l	d0-d1/a0-a1/a6,-(sp)
	jsr	_bc_enable_c
	movem.l	(sp)+,d0-d1/a0-a1/a6
	rts
