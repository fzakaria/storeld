/*
 * The kernel's image, carried inside the monitor.
 *
 * The image has no code. The monitor measures the image at boot, and
 * a store path that references that measurement is referencing the
 * system call interface of this monitor.
 */
    .section .rodata
    .balign 8
    .globl kernel_image
kernel_image:
    .incbin KERNEL_IMAGE
    .globl kernel_image_end
kernel_image_end:
