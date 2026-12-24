/* zoib linker script.
 * Pass 1 measures live sections; pass 2 assigns each to a fixed range.
 * No additional blocks or implicit zero-initialized storage are allowed. */
OUTPUT_FORMAT("elf32-bfin")
OUTPUT_ARCH(bfin)
ENTRY(_zoib_info)

INCLUDE fwsyms.ld
INCLUDE place.ld

ASSERT(__zoib_syms_version == __zoib_fw_version, "zoib: symbol file firmware version mismatch")
ASSERT(__zoib_conf_version == __zoib_fw_version, "zoib: placement firmware version mismatch")
ASSERT(SIZEOF(.bss) == 0, "zoib: .bss must be empty; take state from the firmware heaps")
