/*
 * Linker script for a storeld shared library ELF (ET_DYN, no PT_INTERP).
 *
 * Produces a standard Linux ELF64 shared object with:
 *   - PT_LOAD (R-X): ELF headers, .storeld metadata, import stubs, .text, .rodata
 *   - PT_LOAD (RW-, p_filesz=0): .storeld.slots (omitted when nrefs == 0)
 *   - PT_LOAD (RW-): .data and .bss (omitted when empty)
 *   - PT_STORELD (0x6574534c): points directly to .storeld
 *   - PT_GNU_STACK (RW-): non-executable stack
 *   - Zero .dynamic, .dynsym, .rela.*, .got, or .plt sections.
 */
PAGE_SIZE = 4096;

PHDRS
{
  phdr    PT_PHDR      PHDRS;
  ro      PT_LOAD      FILEHDR PHDRS FLAGS(5);
  slots   PT_LOAD      FLAGS(6);
  rw      PT_LOAD      FLAGS(6);
  storeld 0x6574534c   FLAGS(4);
  stack   PT_GNU_STACK FLAGS(6);
}

SECTIONS
{
  . = SIZEOF_HEADERS;

  .storeld : ALIGN(8) { KEEP(*(.storeld)) } :ro :storeld

  .text : ALIGN(16) {
    *(.text.storeld.imports)
    *(.text .text.*)
  } :ro

  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } :ro

  . = ALIGN(PAGE_SIZE);

  .storeld.slots (NOLOAD) : ALIGN(PAGE_SIZE) {
    __storeld_slots_start = .;
    KEEP(*(.storeld.slots))
    . = ALIGN(PAGE_SIZE);
    __storeld_slots_end = .;
  } :slots

  . = ALIGN(PAGE_SIZE);

  .data : ALIGN(PAGE_SIZE) { *(.data .data.* .sdata .sdata.*) } :rw

  .bss (NOLOAD) : {
    *(.bss .bss.* .sbss .sbss.* COMMON)
  } :rw

  __storeld_slots_size = __storeld_slots_end - __storeld_slots_start;
  __storeld_slots_off = (__storeld_slots_size > 0) ? __storeld_slots_start : __storeld_header;

  /DISCARD/ : {
    *(.dynamic) *(.dynsym) *(.dynstr) *(.gnu.hash) *(.hash) *(.rela.*)
    *(.comment)
    *(.eh_frame*)
    *(.note.*)
    *(.ARM.attributes)
    *(.riscv.attributes)
  }
}
