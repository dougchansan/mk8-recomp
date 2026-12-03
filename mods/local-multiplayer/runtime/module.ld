/* SPDX-License-Identifier: MIT */
ENTRY(_start)
SECTIONS
{
  . = 0;
  .text : { KEEP(*(.text.start)) *(.text .text.*) }
  . = ALIGN(0x1000);
  __rodata_start = .;
  .rodata : {
    *(.rodata .rodata.*)
    . = ALIGN(8);
    dynamic_table = .;
    /* rtld uses module-relative addresses in dynamic entries. */
    QUAD(4) QUAD(hash_table)
    QUAD(5) QUAD(dynstr_table)
    QUAD(6) QUAD(dynsym_table)
    QUAD(10) QUAD(dynstr_end - dynstr_table)
    QUAD(11) QUAD(24)
    QUAD(0) QUAD(0)
    . = ALIGN(8);
    hash_table = .;
    LONG(1) LONG(1) LONG(0) LONG(0)
    . = ALIGN(8);
    dynsym_table = .;
    QUAD(0) QUAD(0) QUAD(0)
    dynstr_table = .;
    BYTE(0)
    dynstr_end = .;
  }
  . = ALIGN(0x1000);
  __data_start = .;
  .data : { *(.data .data.*) __data_end = .; }
  . = ALIGN(16);
  __bss_start = .;
  .bss (NOLOAD) : {
    *(.bss .bss.* COMMON)
    . = ALIGN(16);
    module_object = .;
    . += 0x200;
  }
  __bss_end = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.interp) *(.gnu*) }
}
