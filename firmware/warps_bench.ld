/*
Linker script for the Warps benchmark firmware.

Copy of stmlib/linker_scripts/stm32f4xx_flash_application_large.ld with one
change: an .ARM.exidx output section after .text, with _etext and _sidata
moved after it. Newer newlib builds give memcpy an unwind-table entry; the
stock script does not place it, and the linker then puts it at _sidata, on top
of the .data initialization image. The stock DISCARD section is dropped: it
names an ordinary output section rather than /DISCARD/, and the sections
before it take every input section it names. Its one effect is to put libc,
libm and libgcc on the link, which the g++ driver does here.
*/

ENTRY(Reset_Handler)

_estack = 0x20020000;

_Min_Heap_Size = 0;
_Min_Stack_Size = 0x400;


MEMORY
{
  RAM (xrw)        : ORIGIN = 0x20000000, LENGTH = 128K
  CCMRAM (xrw)     : ORIGIN = 0x10000000, LENGTH = 64K
  FLASH (rx)       : ORIGIN = 0x08008000, LENGTH = 1M-32K
}

SECTIONS
{
  .isr_vector :
  {
    . = ALIGN(16);
    KEEP(*(.isr_vector))            /* Startup code */
    . = ALIGN(16);
  } >FLASH

  .flashtext :
  {
    . = ALIGN(16);
    *(.flashtext)            /* Startup code */
    . = ALIGN(16);
  } >FLASH

  .text :
  {
    . = ALIGN(16);
    *(.text)                   /* remaining code */
    *(.text.*)                 /* remaining code */
    *(.rodata)                 /* read-only data (constants) */
    *(.rodata*)
    *(.glue_7)
    *(.glue_7t)
    KEEP (*(.init))
    KEEP (*(.fini))
    . = ALIGN(16);
  } >FLASH

  .ARM.exidx :
  {
    *(.ARM.exidx*)
    . = ALIGN(16);
  } >FLASH
  _etext = .;
  _sidata = _etext;

  .data : AT ( _sidata )
  {
    . = ALIGN(16);
    _sdata = . ;
    *(.ramtext*)
    . = ALIGN(16);
    *(.data*)
    *(.data.*)
    . = ALIGN(16);
     _edata = . ;
  } >RAM

  .bss :
  {
    . = ALIGN(16);
    _sbss = .;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(16);
   _ebss = . ;
  } >RAM

  PROVIDE ( end = _ebss );
  PROVIDE ( _end = _ebss );

  ._user_heap_stack :
  {
    . = ALIGN(16);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(16);
  } >RAM

  /* CCM section, vars must be located here explicitly */
  /* Example: int foo __attribute__ ((section (".ccmdata"))); */
  .ccmdata (NOLOAD) :
  {
    . = ALIGN(16);
    *(.ccmdata)
    . = ALIGN(16);
  } >CCMRAM
}
