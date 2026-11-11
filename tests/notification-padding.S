.text
.p2align 2
.globl _mak4_test_notification_padding
_mak4_test_notification_padding:
	pacibsp
	stp x29, x30, [sp, #-64]!
	stp x19, x23, [sp, #16]
	stp d8, d9, [sp, #32]
	stp d10, d11, [sp, #48]
	mov x29, sp
	mov x23, x0
	mov x19, x1
	mov x0, x19
	bl thickness
.globl _mak4_test_padding_sequence
_mak4_test_padding_sequence:
	mov.16b v11, v0
	mov x0, x19
	bl release
	mov x0, x23
	bl revealed
	mov.16b v9, v0
	fsub d0, d0, d11
	fmov d1, #0.5
	fmul d0, d0, d1
	frintp d0, d0
	fadd d0, d11, d0
	fmov d1, #-16.0
	fadd d1, d9, d1
	fmov d2, #6.0
	fadd d1, d1, d2
	fcmp d0, d1
	fcsel d11, d1, d0, ls
	fmov d0, d11
	ldp d10, d11, [sp, #48]
	ldp d8, d9, [sp, #32]
	ldp x19, x23, [sp, #16]
	ldp x29, x30, [sp], #64
	retab
thickness:
	adrp x1, _mak4_test_thickness_selector@PAGE
	ldr x1, [x1, _mak4_test_thickness_selector@PAGEOFF]
	b _objc_msgSend
revealed:
	adrp x1, _mak4_test_revealed_selector@PAGE
	ldr x1, [x1, _mak4_test_revealed_selector@PAGEOFF]
	b _objc_msgSend
release:
	ret
