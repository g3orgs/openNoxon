ENTRY(_start)

MEMORY {
    IMAGE (rx) : ORIGIN = probe_image_base, LENGTH = 128K
    WORK (rw)  : ORIGIN = 0x60028000, LENGTH = 32K
    STACK (rw) : ORIGIN = 0x60030000, LENGTH = 8K
}

PHDRS {
    code PT_LOAD FLAGS(5);
    work PT_LOAD FLAGS(6);
}

SECTIONS {
    .text : {
        KEEP(*(.entry))
        *(.text .text.* .rodata .rodata.*)
        . = ALIGN(4);
    } > IMAGE :code

    .data : {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(4);
        __data_end = .;
    } > WORK AT> IMAGE :work
    __data_load = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > WORK :work

    __stack_bottom = ORIGIN(STACK);
    __stack_top = ORIGIN(STACK) + LENGTH(STACK);

    /DISCARD/ : { *(.ARM.exidx .ARM.exidx.* .ARM.extab .ARM.extab.* .comment) }
}

ASSERT(_start == ORIGIN(IMAGE), "ARM entry offset must be zero")
ASSERT(ORIGIN(WORK) + LENGTH(WORK) == ORIGIN(STACK), "work memory must end at the stack boundary")
ASSERT((__stack_top & 7) == 0, "stack must meet ARM EABI alignment")
ASSERT(__data_load + SIZEOF(.data) <= ORIGIN(IMAGE) + LENGTH(IMAGE), "image too large")
