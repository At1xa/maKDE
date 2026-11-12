/*
 * Objective-C exception catch boundary for C runtime modules, without
 * __DATA,__objc_imageinfo (which pins an image against dyld unloading) and
 * without linking libc++. Callers compile with -fexceptions so Cocoa throws
 * unwind through C frames. Each dylib or test binary links build/objc-try.o
 * once with .private_extern visibility, and .linker_option "-lobjc" supplies
 * the Objective-C catch helpers.
 */
	.linker_option "-lobjc"
	.section	__TEXT,__text,regular,pure_instructions
	.private_extern	_mkd_try
	.globl	_mkd_try
	.p2align	2
_mkd_try:
	mov	x2, #0
	b	_mkd_try_catch

	.private_extern	_mkd_try_catch
	.globl	_mkd_try_catch
	.p2align	2
_mkd_try_catch:
Lfunc_begin1:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception1
	pacibsp
	stp	x20, x19, [sp, #-32]!
	stp	x29, x30, [sp, #16]
	add	x29, sp, #16
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	.cfi_offset w19, -24
	.cfi_offset w20, -32
	mov	x19, x1
	mov	x20, x2
	mov	x8, x0
Ltmp3:
	mov	x0, x1
	blraaz	x8
Ltmp4:
	mov	w0, #0
	ldp	x29, x30, [sp, #16]
	ldp	x20, x19, [sp], #32
	retab
Ltmp5:
	bl	_objc_begin_catch
	cbz	x20, Ldone1
	mov	x1, x19
	blraaz	x20
Ldone1:
	bl	_objc_end_catch
	mov	w0, #1
	ldp	x29, x30, [sp, #16]
	ldp	x20, x19, [sp], #32
	retab
Lfunc_end1:
	.cfi_endproc

	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
Lexception1:
	.byte	255
	.byte	155
	.uleb128 Lttbase1-Lttbaseref1
Lttbaseref1:
	.byte	1
	.uleb128 Lcst_end1-Lcst_begin1
Lcst_begin1:
	.uleb128 Ltmp3-Lfunc_begin1
	.uleb128 Ltmp4-Ltmp3
	.uleb128 Ltmp5-Lfunc_begin1
	.byte	1
	.uleb128 Ltmp4-Lfunc_begin1
	.uleb128 Lfunc_end1-Ltmp4
	.byte	0
	.byte	0
Lcst_end1:
	.byte	1
	.byte	0
	.p2align	2, 0x0
Lttype1:
	.long	_OBJC_EHTYPE_id@GOT-Lttype1
Lttbase1:
	.p2align	2, 0x0

.subsections_via_symbols
