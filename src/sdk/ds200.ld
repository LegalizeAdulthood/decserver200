/*
**
**  ds200.ld - linker script for programs loaded by the DECserver 200 boot ROM
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The program starts at 0x1600, where the boot ROM starts PR0801ENG.SYS;
** mksys (src/tools/mksys.c) puts the 512-byte image header in front of it, which is
** loaded at 0x1400.  Below 0x1400 are the exception vectors and the boot
** ROM's variables.  The stack ends at 0x3b000, below the ROM's buffers
** and its parameter block at the top of the smallest RAM (256 KB), which
** are kept so that the ROM can restart, dump and load again.
**
*/

OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(_start)

__stack_top = 0x3b000;
__stack_size = 0x2000;

MEMORY
{
  ram (rwx) : ORIGIN = 0x1600, LENGTH = 0x3b000 - 0x1600
}

SECTIONS
{
  .text :
  {
    KEEP(*(.text.start))
    *(.text .text.*)
  } > ram

  .rodata :
  {
    *(.rodata .rodata.*)
  } > ram

  .data :
  {
    *(.data .data.*)
    . = ALIGN(4);
  } > ram

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    __bss_start = .;
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(4);
    __bss_end = .;
  } > ram

  /DISCARD/ :
  {
    *(.comment)
    *(.eh_frame)
    *(.note.*)
  }
}

ASSERT(__bss_end <= __stack_top - __stack_size, "the program is too large")
