/* Slot flash holds all code. PSRAM holds initialised data followed by zeroed state. */
MEMORY
{
    SLOT(rx) : ORIGIN = APP_SLOT_XIP, LENGTH = 1M
    RAM(rwx) : ORIGIN = APP_RAM_BASE, LENGTH = APP_RAM_SIZE
}

SECTIONS
{
    .text : {
        KEEP(*(.app_header))
        *(.text*)
        *(.time_critical*)
        *(.rodata*)
        . = ALIGN(4);
    } > SLOT
    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > SLOT
    .data : {
        *(.data*)
        . = ALIGN(16);
    } > RAM AT > SLOT
    __app_data_load = LOADADDR(.data);
    __app_data_size = SIZEOF(.data);
    .bss (NOLOAD) : {
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
    } > RAM
    ASSERT(ADDR(.bss) == ADDR(.data) + SIZEOF(.data), "unexpected RAM gap")
    __app_bss_size = SIZEOF(.bss);
    __app_end = LOADADDR(.data) + SIZEOF(.data);
    __app_ram_base = ORIGIN(RAM);
    /DISCARD/ : { *(.init) *(.fini) *(.init_array*) *(.fini_array*) *(.preinit_array*) *(.comment) }
}
