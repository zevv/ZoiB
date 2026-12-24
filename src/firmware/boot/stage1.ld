/* Host-only link. Stage0 sees neither this ELF nor its symbols/relocations. */
#include "stage1.h"
OUTPUT_FORMAT("elf32-bfin")
OUTPUT_ARCH(bfin)
ENTRY(_zoib_stage1_start)

INCLUDE fwsyms.ld
INCLUDE zoib-resident.ld
_zoib_load_base = ZOIB_LOAD_MIN;

SECTIONS
{
    . = ZOIB_BASE + ZOIB_HEADER;
    .text : { *(.text.zoib_stage1_start) *(.text .text.*) *(.rodata .rodata.*) }
    .data ALIGN(4) : { _zoib_mutable = .; KEEP(*(.data.zoib_exports)) *(.data .data.*) }
    .bss : { *(.bss .bss.* COMMON) }
    .zhooks 0 (INFO) : { KEEP(*(.zhooks)) }
    /* Retain host-only DWARF-4 for the built-in provider's type evidence. */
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

ASSERT(SIZEOF(.bss) == 0, "zoib stage1: missing initialized bytes")
ASSERT(SIZEOF(.zhooks) == 0, "zoib stage1: only ZPK may declare a MIDI hook")
ASSERT(ADDR(.text) == ZOIB_BASE + ZOIB_HEADER, "zoib stage1: bad base")
ASSERT(_zoib_stage1_start == ADDR(.text), "zoib stage1: bad fixed entry")
ASSERT(ADDR(.data) + SIZEOF(.data) <= ZOIB_BASE + ZOIB_ZBX_SIZE, "zoib stage1: ZBX partition overflow")
ASSERT(_zoib_load_base >= ZOIB_LOAD_MIN && _zoib_load_base < ZOIB_BASE &&
       (_zoib_load_base & (ZOIB_LOAD_ALIGN - 1)) == 0, "zoib stage1: invalid ZPK placement")
