ENTRY(dihos_process_report_entry)
PHDRS { code PT_LOAD FLAGS(5); }
SECTIONS {
    . = 0;
    .text : { *(.text .text.*) *(.rodata .rodata.*) } :code
    .forbidden : { *(.data .data.* .bss .bss.* .got .got.* .plt*) } :code
    .relocations : { *(.rela*) } :code
    ASSERT(SIZEOF(.forbidden) == 0, "module must be read-only and relocation-free")
    ASSERT(SIZEOF(.relocations) == 0, "module must be relocation-free")
    ASSERT(SIZEOF(.text) <= 4096, "module code exceeds one page")
    /DISCARD/ : { *(.dynamic .dynsym .dynstr .gnu.hash .hash .eh_frame* .comment .note*) }
}
