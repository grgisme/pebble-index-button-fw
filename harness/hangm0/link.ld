MEMORY { RAM (rwx) : ORIGIN = 0x07FC0000, LENGTH = 0x4000 }
SECTIONS { .text : { *(.text*) *(.rodata*) } > RAM }
