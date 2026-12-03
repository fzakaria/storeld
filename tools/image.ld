/*
 * Linker script for a storeld shared library ELF (ET_DYN, no PT_INTERP).
 *
 * Produces a standard Linux ELF64 shared object with:
 *   - PT_LOAD (R-X): ELF headers, .storeld metadata, .relr.dyn, stubs, .text, .rodata
 *   - PT_LOAD (RW- -> R--): .data.rel.ro + .storeld.slots (omitted when both empty)
 *   - PT_LOAD (RW-): .data and .bss (omitted when empty)
 *   - PT_STORELD (0x6574534c): points directly to .storeld
 *   - PT_GNU_STACK (RW-): non-executable stack
 *   - Zero .dynamic, .dynsym, .rela.plt, .got, or .plt sections.
 */
PAGE_SIZE = 4096;

PHDRS
{
  phdr    PT_PHDR      PHDRS;
  ro      PT_LOAD      FILEHDR PHDRS FLAGS(5);
  relro   PT_LOAD      FLAGS(6);
  rw      PT_LOAD      FLAGS(6);
  storeld 0x6574534c   FLAGS(4);
  stack   PT_GNU_STACK FLAGS(6);
}

SECTIONS
{
  . = SIZEOF_HEADERS;

  .storeld : ALIGN(8) { KEEP(*(.storeld)) } :ro :storeld

  . = ALIGN(8);
  __storeld_relr_start = .;
  .relr.dyn : ALIGN(8) { *(.relr.dyn) } :ro
  __storeld_relr_end = .;

  .text : ALIGN(16) {
    *(.text.storeld.imports)
    *(.text .text.*)
  } :ro

  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } :ro

  . = ALIGN(PAGE_SIZE);

  .data.rel.ro : ALIGN(PAGE_SIZE) {
    __storeld_relro_start = .;
    *(.data.rel.ro .data.rel.ro.*)
  } :relro

  .storeld.slots (NOLOAD) : {
    . = ALIGN(8);
    __storeld_slots_start = .;
    KEEP(*(.storeld.slots))
    __storeld_slots_end = .;
    . = ALIGN(PAGE_SIZE);
    __storeld_relro_end = .;
  } :relro

  . = ALIGN(PAGE_SIZE);

  .data : ALIGN(PAGE_SIZE) { *(.data .data.* .sdata .sdata.*) } :rw

  .bss (NOLOAD) : {
    *(.bss .bss.* .sbss .sbss.* COMMON)
  } :rw

  __storeld_relr_size = __storeld_relr_end - __storeld_relr_start;
  __storeld_relr_off = (__storeld_relr_size > 0) ? __storeld_relr_start : __storeld_header;
  __storeld_slots_bytes = __storeld_slots_end - __storeld_slots_start;
  __storeld_slots_off = (__storeld_slots_bytes > 0) ? __storeld_slots_start : __storeld_header;
  __storeld_relro_size = __storeld_relro_end - __storeld_relro_start;
  __storeld_relro_off = (__storeld_relro_size > 0) ? __storeld_relro_start : __storeld_header;

  /DISCARD/ : {
    *(.dynamic) *(.dynsym) *(.dynstr) *(.gnu.hash) *(.hash) *(.rela.*)
    *(.comment)
    *(.eh_frame*)
    *(.note.*)
    *(.ARM.attributes)
    *(.riscv.attributes)
  }
}
