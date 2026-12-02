/*
 * The layout of one store path's image.
 *
 * The image is linked at address 0, so every symbol's value is its
 * offset in the image. The header comes first, then everything that
 * is read and executed, then a page boundary, then data.
 */
OUTPUT_ARCH(riscv)

PAGE_SIZE = 4096;

SECTIONS
{
  . = 0;

  .xnix.header : { KEEP(*(.xnix.header)) }

  .text : {
    *(.text.xnix.exports)
    *(.text.xnix.imports)
    *(.text .text.*)
  }

  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }

  . = ALIGN(PAGE_SIZE);
  __xnix_ro_end = .;

  .data : { *(.data .data.* .sdata .sdata.*) }
  __xnix_file_end = .;

  .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
  __xnix_mem_end = .;

  /DISCARD/ : { *(.comment) *(.riscv.attributes) *(.eh_frame*) *(.note.*) }
}
