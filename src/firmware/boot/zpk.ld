/* Host only. ZPK_BASE is supplied by the linker command, not the package. */
OUTPUT_FORMAT("elf32-bfin")
OUTPUT_ARCH(bfin)
INCLUDE fwsyms.ld
INCLUDE zoib-resident.ld

SECTIONS
{
    . = ZPK_BASE;
    .text : { *(.text .text.*) *(.rodata .rodata.*) }
    /* Align even BSS-only images. Exports come first; metric pointers need DATA relocations. */
    . = ALIGN(32);
    .data : {
        *(.data.zoib_exports)
        . = ALIGN(4);
        _zpk_metrics = .;
        KEEP(*(SORT_BY_INIT_PRIORITY(.zmetrics.*)))
        _zpk_metrics_end = .;
        *(.data .data.*)
    }
    /* Keep the input type: the packer rejects initialized bytes in the tail. */
    .bss : { *(.bss .bss.* COMMON) }
    .zoib_imports ALIGN(4) : {
        _zoib_import_begin = .;
        KEEP(*(.zoib_imports))
        _zoib_import_end = .;
    }
    .zquality 0 (INFO) : { KEEP(*(.zquality)) }
    .zhooks 0 (INFO) : { KEEP(*(.zhooks)) }
    /* Retain host-only DWARF-4 without accepting arbitrary orphans. */
    .debug_frame   0 : { *(.debug_frame) }
    .debug_info    0 : { *(.debug_info) }
    .debug_abbrev  0 : { *(.debug_abbrev) }
    .debug_aranges 0 : { *(.debug_aranges) }
    .debug_loc     0 : { *(.debug_loc) }
    .debug_ranges  0 : { *(.debug_ranges) }
    .debug_line    0 : { *(.debug_line) }
    .debug_str     0 : { *(.debug_str) }
    /DISCARD/ : { *(.comment) *(.note.GNU-stack) }
}
