MEMORY {
  FLASH (rx)  : ORIGIN = 0x0801E000, LENGTH = 4K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 15K
}
SECTIONS {
  .text : { KEEP(*(.entry)) *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
  .data : { *(.data*) } > RAM AT > FLASH
  .bss (NOLOAD) : { . = ALIGN(4); __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > RAM
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
ASSERT(SIZEOF(.data) == 0, "bootloader must not use .data")
ASSERT(bl_entry == 0x0801E000, "entry must be first")
