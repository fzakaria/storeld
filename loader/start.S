/*
 * Linux userspace entry point for storeld-run (x86_64 and aarch64).
 * Reads argc and argv from the kernel-prepared stack, calls storeld_loader_main,
 * and exits via exit_group.
 */
.text
.globl _start
.type _start, @function
_start:
#if defined(__x86_64__)
    xorl %ebp, %ebp
    movq (%rsp), %rdi       /* argc */
    leaq 8(%rsp), %rsi      /* argv */
    andq $-16, %rsp         /* 16-byte stack alignment before call */
    call storeld_loader_main
    movl %eax, %edi
    movl $231, %eax         /* SYS_exit_group */
    syscall
    hlt
#elif defined(__aarch64__)
    mov x29, #0
    mov x30, #0
    ldr x0, [sp]            /* argc */
    add x1, sp, #8          /* argv */
    mov x2, sp
    and x2, x2, #-16
    mov sp, x2
    bl storeld_loader_main
    mov x8, #94             /* SYS_exit_group */
    svc #0
    brk #0
#else
#error "Unsupported architecture"
#endif
