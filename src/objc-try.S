/*
 * Objective-C exception catch boundary for C runtime modules, without
 * __DATA,__objc_imageinfo (which pins an image against dyld unloading) and
 * without linking libc++. Callers compile with -fexceptions so Cocoa throws
 * unwind through C frames. Each converted module links a private copy via
 * ld -r, and .linker_option "-lobjc" supplies the Objective-C catch helpers.
 */
	.linker_option "-lobjc"
	.section	__TEXT,__text,regular,pure_instructions
	.private_extern	_mak4_try
	.globl	_mak4_try
	.p2align	2
_mak4_try:
Lfunc_begin0:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception0
	pacibsp
	stp	x29, x30, [sp, #-16]!
	mov	x29, sp
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	mov	x8, x0
Ltmp0:
	mov	x0, x1
	blraaz	x8
Ltmp1:
	mov	w0, #0
	ldp	x29, x30, [sp], #16
	retab
Ltmp2:
	bl	_objc_begin_catch
	bl	_objc_end_catch
	mov	w0, #1
	ldp	x29, x30, [sp], #16
	retab
Lfunc_end0:
	.cfi_endproc

	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
Lexception0:
	.byte	255
	.byte	155
	.uleb128 Lttbase0-Lttbaseref0
Lttbaseref0:
	.byte	1
	.uleb128 Lcst_end0-Lcst_begin0
Lcst_begin0:
	.uleb128 Ltmp0-Lfunc_begin0
	.uleb128 Ltmp1-Ltmp0
	.uleb128 Ltmp2-Lfunc_begin0
	.byte	1
	.uleb128 Ltmp1-Lfunc_begin0
	.uleb128 Lfunc_end0-Ltmp1
	.byte	0
	.byte	0
Lcst_end0:
	.byte	1
	.byte	0
	.p2align	2, 0x0
	.long	0
Lttbase0:
	.p2align	2, 0x0

.subsections_via_symbols
