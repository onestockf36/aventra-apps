/* Process entry for QNX 6.5 ARM. The loader enters with the argument block at sp and a cleanup function in
 * r0. libc needs argc, argv, envp and the auxiliary vector, with that function as the fifth argument. */
    .syntax unified
    .arm
    .section .note, "a", %note
    .align 2
    .word 4, 8, 3           /* name size, data size, type 3: stack */
    .ascii "QNX\0"
    .word 0, 0x1000

    .text
    .align 2
    .global _start
    .type _start, %function
_start:
    mov   r7, r0
    ldr   r4, [sp]          /* argc */
    add   r5, sp, #4        /* argv */
    add   r6, r5, r4, lsl #2
    add   r6, r6, #4        /* envp */
    mov   r3, r6
1:  ldr   r2, [r3], #4      /* the auxiliary vector follows envp's terminator */
    cmp   r2, #0
    bne   1b
    mov   r0, r4
    mov   r1, r5
    mov   r2, r6
    sub   sp, sp, #8        /* calls need sp aligned to 8; the fifth argument is at sp */
    bic   sp, sp, #7
    str   r7, [sp]
    bl    _init_libc
    mov   r0, r4
    mov   r1, r5
    mov   r2, r6
    bl    main
    bl    _exit
2:  b     2b
    .size _start, . - _start
