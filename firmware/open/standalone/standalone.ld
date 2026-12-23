ENTRY(_start)

MEMORY {
    /* S71 and S72 are reserved for the standalone settings journal. */
    NOR   (rx)  : ORIGIN = 0x40140080, LENGTH = 0x32ff80
    RAM   (rwx) : ORIGIN = 0x60008000, LENGTH = 0x1d8000
    /* Leave room for the AAC/SBR work arrays and the audio service calls. */
    STACK (rw)  : ORIGIN = 0x601e0000, LENGTH = 128K
    AUDIO (rw)  : ORIGIN = 0x60200000, LENGTH = 1M
}

PHDRS {
    early PT_LOAD FLAGS(5);
    runtime PT_LOAD FLAGS(7);
}

SECTIONS {
    .entry : {
        KEEP(*(.entry))
        KEEP(*(.entry.sdram))
        /* Calibration executes from NOR, including its constants. */
        *training.o(.text .text.* .rodata .rodata.*)
        . = ALIGN(32);
    } > NOR :early

    .runtime : ALIGN(32) {
        __runtime_start = .;
        *(.text .text.* .rodata .rodata.* .data .data.*)
        . = ALIGN(32);
        __runtime_end = .;
    } > RAM AT> NOR :runtime
    __runtime_load = LOADADDR(.runtime);

    .bss (NOLOAD) : ALIGN(32) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(32);
        __bss_end = .;
    } > RAM :runtime

    __stack_bottom = ORIGIN(STACK);
    __stack_top = __stack_bottom + LENGTH(STACK);
    /* Packet storage is separate from the CPU stack and the decoder. */
    .av_buffers (NOLOAD) : ALIGN(32) {
        __av_start = .;
        *(.av_buffers .av_buffers.*)
        __av_end = .;
    } > AUDIO :NONE
    /* Compressed network reserve for CPU use, with explicit initialization. */
    .stream_buffer (NOLOAD) : ALIGN(32) {
        *(.stream_buffer)
    } > AUDIO :NONE
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment) }
}

ASSERT(_start == ORIGIN(NOR), "Unexpected NOXON loader entry")
ASSERT(__bss_end <= __stack_bottom, "Runtime memory overlaps the stack")
ASSERT(__runtime_load + SIZEOF(.runtime) <= ORIGIN(NOR) + LENGTH(NOR), "Application exceeds NOR partition")
