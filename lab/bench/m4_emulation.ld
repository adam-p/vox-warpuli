/* Memory layout for running bench/m4_kernels.cc in tools/m4_profile.py. Code
   at the STM32F405 flash address; data and bss in RAM. Nothing here runs on
   hardware: there is no vector table or startup code, and the harness loads
   every section at its virtual address. */

ENTRY(BenchLpcProcess)

MEMORY
{
  FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 1M
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}

SECTIONS
{
  .text : { *(.text*) *(.rodata*) *(.glue_7*) } > FLASH
  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  /* The libstdc++ unwinder (pulled in by std::vector's throw paths) needs
     these symbols even though nothing here throws. */
  .ARM.exidx : {
    __exidx_start = .;
    *(.ARM.exidx* .gnu.linkonce.armexidx.*)
    __exidx_end = .;
  } > FLASH
  .init_array : { *(.init_array*) } > FLASH
  .fini_array : { *(.fini_array*) } > FLASH
  .data : { *(.data*) } > RAM
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > RAM
  end = .;
  _end = .;
}
