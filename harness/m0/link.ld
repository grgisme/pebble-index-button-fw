ENTRY(t_init)
MEMORY { RAM (rwx) : ORIGIN = 0x07FC0000, LENGTH = 0x10000 }
SECTIONS {
  .text : { *(.text*) *(.rodata*) } > RAM
  .data : { *(.data*) } > RAM
  .bss  : { *(.bss*) *(COMMON) } > RAM
}
