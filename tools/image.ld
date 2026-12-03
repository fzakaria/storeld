/*
 * Architecture-neutral linker script for one storeld store-path image.
 *
 * Linked at address 0 so every symbol's value equals its byte offset in
 * the image. Three page-aligned regions keep code 100% shared and linkage
 * strictly read-only after load:
 *
 *   [0, __storeld_ro_end)         R-X  header, stubs, .text, .rodata
 *   [__storeld_slots_start, ...)  R--  __storeld_slot_bases[nrefs] (mprotect'd RO)
 *   [__storeld_rw_start, ...)     RW-  .data and .bss
 */
PAGE_SIZE = 4096;

SECTIONS
{
  . = 0;

  .storeld.header : { KEEP(*(.storeld.header)) }

  .text : {
    *(.text.storeld.imports)
    *(.text .text.*)
  }

  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }

  . = ALIGN(PAGE_SIZE);
  __storeld_ro_end = .;

  .storeld.slots (NOLOAD) : {
    __storeld_slots_start = .;
    KEEP(*(.storeld.slots))
    . = ALIGN(PAGE_SIZE);
    __storeld_slots_end = .;
  }

  . = ALIGN(PAGE_SIZE);
  __storeld_rw_start = .;

  .data : { *(.data .data.* .sdata .sdata.*) }
  __storeld_data_end = .;

  .bss (NOLOAD) : {
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(PAGE_SIZE);
  }
  __storeld_mem_end = .;

  __storeld_slots_size = __storeld_slots_end - __storeld_slots_start;
  __storeld_slots_off = (__storeld_slots_size > 0) ? __storeld_slots_start : 0;
  __storeld_file_end = (__storeld_data_end > __storeld_rw_start) ? __storeld_data_end : __storeld_ro_end;

  /DISCARD/ : {
    *(.comment)
    *(.eh_frame*)
    *(.note.*)
    *(.ARM.attributes)
    *(.riscv.attributes)
  }
}
