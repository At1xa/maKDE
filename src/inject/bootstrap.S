// Position-independent remote code; offsets checked by inject.c static_asserts.
.text
.p2align 2
.globl _mak4_bootstrap, _mak4_worker, _mak4_bootstrap_end
_mak4_bootstrap:
    mov x19, x0
    add x0, x19, #40
    mov x1, #0
    ldr x2, [x19, #8]
    paciza x2 // Sign with the target process key, never the injector key.
    mov x3, x19
    ldr x16, [x19]
    blr x16
    str w0, [x19, #48]
    mov w1, #1
    add x2, x19, #52
    stlr w1, [x2]
1:  wfe
    b 1b
_mak4_worker:
    stp x29, x30, [sp, #-48]!
    mov x29, sp
    stp x19, x20, [sp, #16]
    mov x19, x0
    ldr x16, [x19, #72]
    blr x16
    mov x20, x0
    ldr x16, [x19, #144]
    blr x16
    str w0, [x19, #160]
    mov x0, x20
    ldr x16, [x19, #64]
    blr x16
    ldr x0, [x19, #24]
    mov x1, #18 // RTLD_NOW | RTLD_NOLOAD: avoid accumulating dlopen references.
    ldr x16, [x19, #16]
    blr x16
    cbz x0, 4f
    mov w1, #1
    str w1, [x19, #172]
    b 5f
4:  ldr w1, [x19, #168]
    cbnz w1, 7f
    // Extensions are needed only on first load; retain exactly one of each.
    ldr x0, [x19, #112]
    cbz x0, 2f
    ldr x16, [x19, #104]
    blr x16
    tbnz x0, #63, 8f
2:  ldr x0, [x19, #120]
    cbz x0, 3f
    ldr x16, [x19, #104]
    blr x16
    tbnz x0, #63, 8f
3:  ldr x0, [x19, #24]
    mov x1, #2
    ldr x16, [x19, #16]
    blr x16
5:  str x0, [x19, #32]
    cbz x0, 12f
    ldr x1, [x19, #88]
    cbz x1, 6f
    ldr x1, [x19, #128]
    ldr x16, [x19, #80]
    blr x16
    cbz x0, 9f
    mov x16, x0
    xpaci x16
    ldr x0, [x19, #88]
    ldr x1, [x19, #96]
    blr x16
    cbz x0, 9f
    add x1, x19, #208
    mov x2, #4095
10: ldrb w3, [x0], #1
    strb w3, [x1], #1
    cbz w3, 6f
    subs x2, x2, #1
    b.ne 10b
    strb wzr, [x1]
6:  ldr w1, [x19, #172]
    cbz w1, 7f
    ldr x0, [x19, #32]
    ldr x16, [x19, #136]
    blr x16
7:  add x2, x19, #52
11: ldar w1, [x2]
    cbz w1, 11b
    mov w1, #1
    add x2, x19, #56
    stlr w1, [x2]
    add x0, x19, #176
    ldr x16, [x19, #152]
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #48
    br x16
8:  mov w1, #1 // sandbox extension rejected
    str w1, [x19, #164]
    b 7b
9:  mov w1, #2 // exported command missing
    str w1, [x19, #164]
    b 6b
12: ldr x16, [x19, #200]
    cbz x16, 7b
    blr x16
    cbz x0, 7b
    add x1, x19, #208
    mov x2, #4095
13: ldrb w3, [x0], #1
    strb w3, [x1], #1
    cbz w3, 7b
    subs x2, x2, #1
    b.ne 13b
    strb wzr, [x1]
    b 7b
_mak4_bootstrap_end:
