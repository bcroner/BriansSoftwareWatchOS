ENTRY(_start)

SECTIONS {
    . = 0x40080000;

    .text : {
        KEEP(*(.text.boot))
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    .data : {
        *(.data*)
    }

    .bss : ALIGN(16) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }

    . = ALIGN(16);
    . += 0x10000;
    _stack_top = .;

    /* ramfb scans out from here (see kernel/ramfb.c) */
    ASSERT(_stack_top <= 0x42000000, "kernel image overlaps the framebuffer")

    /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
