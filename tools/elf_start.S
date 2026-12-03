/*
 * Minimal Linux ELF entry point for the ELF-vs-storeld benchmark binaries.
 * Ensures the ELF benchmark links ONLY the exact same benchmark libraries
 * and demo/libc as storeld, with zero glibc startup noise.
 */
.text
.globl _start
.type _start, @function
_start:
#if defined(__x86_64__)
    xorl %ebp, %ebp
    movq (%rsp), %rdi
    leaq 8(%rsp), %rsi
    andq $-16, %rsp
    call main
    movl %eax, %edi
    movl $231, %eax
    syscall
    hlt
#elif defined(__aarch64__)
    mov x29, #0
    mov x30, #0
    ldr x0, [sp]
    add x1, sp, #8
    mov x2, sp
    and x2, x2, #-16
    mov sp, x2
    bl main
    mov x8, #94
    svc #0
    brk #0
#endif
