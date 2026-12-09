ENTRY(_start)
PHDRS {
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x8000000000;
    .text : {
        *(.text .text.* .ltext .ltext.*)
        *(.rodata .rodata.* .lrodata .lrodata.*)
    } :text
    . = ALIGN(4096);
    .data : { *(.data .data.* .ldata .ldata.*) } :data
    .bss (NOLOAD) : { *(.bss .bss.* .lbss .lbss.*) *(COMMON) } :data
    ASSERT(SIZEOF(.bss) > 0, "User probe requires writable private state")
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
