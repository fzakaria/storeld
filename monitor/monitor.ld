/* The monitor runs from the bottom of RAM on QEMU's virt machine. */
OUTPUT_ARCH(riscv)
ENTRY(_start)

MONITOR_BASE = 0x80000000;
MONITOR_STACK_SIZE = 0x4000;

SECTIONS
{
  . = MONITOR_BASE;

  .text : {
    *(.text.boot)
    *(.text .text.*)
  }

  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }
  .data : { *(.data .data.* .sdata .sdata.*) }

  . = ALIGN(8);
  __bss_start = .;
  .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
  . = ALIGN(8);
  __bss_end = .;

  . += MONITOR_STACK_SIZE;
  . = ALIGN(16);
  __monitor_stack_top = .;

  /DISCARD/ : { *(.comment) *(.riscv.attributes) *(.eh_frame*) *(.note.*) }
}
