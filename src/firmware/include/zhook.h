/* Hook declarations for fixed firmware sites. The builder verifies the
 * linked .zhooks records; the loader checks live guards before publication. */
#ifndef ZHOOK_H
#define ZHOOK_H

#define ZHOOK_K_CALL    1
#define ZHOOK_K_ENTRY   3
#define ZHOOK_K_JUMP    4
#define ZHOOK_K_POINTER 5
#define ZHOOK_K_WORD32  6
#define ZHOOK_K_WORD16  7
#define ZHOOK_K_TRY16   8
#define ZHOOK_K_JUMP_IF 9

/* One record in .zhooks: 6 words, read by build/hooks.py. */
struct zhook {
    unsigned kind;
    const void *site;
    const void *expect;     /* stock target, literal, or 0 for a firmware-defined guard */
    const void *ours;       /* handler or replacement literal */
    const void *stub;       /* zstub_<ours>, or 0 */
    const void *orig;       /* ENTRY trampoline, JUMP_IF predicate, or 0 */
};

#define ZHOOK_CAT_(a, b) a##b
#define ZHOOK_CAT(a, b) ZHOOK_CAT_(a, b)
#define ZHOOK_SAME_TYPE(a, b) \
    static_assert(__is_same(decltype(&(a)), decltype(&(b))), #a " and " #b " must have identical signatures")

#define ZHOOK_REC(kind, site, expect, ours, stub, orig) \
    static const struct zhook ZHOOK_CAT(zhook_rec_, __LINE__) \
        __attribute__((section(".zhooks"), used, aligned(4))) = \
        { kind, (const void *)(site), (const void *)(expect), (const void *)(ours), \
          (const void *)(stub), (const void *)(orig) }

/* The far-jump stub of a target, in its own COMDAT section. */
#define ZHOOK_STUB(ours) \
    extern char zstub_##ours[]; \
    __asm__(".section .text.zstub." #ours ",\"axG\",@progbits,_zstub_" #ours ",comdat\n" \
            "\t.align 2\n\t.weak _zstub_" #ours "\n\t.type _zstub_" #ours ",STT_FUNC\n" \
            "_zstub_" #ours ":\n" \
            "\tP1.L = _" #ours ";\n\tP1.H = _" #ours ";\n\tJUMP (P1);\n" \
            "\t.size _zstub_" #ours ", 10\n\t.previous\n")

#define ZHOOK_CALL(site, vendor_fn, ours) \
    ZHOOK_SAME_TYPE(vendor_fn, ours); \
    ZHOOK_STUB(ours); \
    ZHOOK_REC(ZHOOK_K_CALL, site, &vendor_fn, &ours, zstub_##ours, 0)

/* A bridge, not a C call. The firmware definition pins the displaced word. */
#define ZHOOK_JUMP(site, bridge) ZHOOK_REC(ZHOOK_K_JUMP, site, 0, bridge, 0, 0)

/* The bounded, infallible predicate runs with IRQs masked after the final
 * guard check. False skips this jump, not the package. No reentry, blocking,
 * or changes to hook records/sites. Ordinary initializers remain unlocked. */
#define ZHOOK_JUMP_IF(site, bridge, commit) \
    static_assert(__is_same(decltype(&(commit)), bool (*)() noexcept)); \
    ZHOOK_REC(ZHOOK_K_JUMP_IF, site, 0, bridge, 0, &commit)

#define ZHOOK_POINTER(slot, stock, ours) \
    ZHOOK_SAME_TYPE(stock, ours); \
    static_assert(__is_same(decltype(+(slot)), decltype(&(ours)))); \
    ZHOOK_REC(ZHOOK_K_POINTER, &(slot), &(stock), &(ours), 0, 0)

#define ZHOOK_WORD(site, old, value) \
    static_assert(sizeof(*(site)) == 2 || sizeof(*(site)) == 4); \
    ZHOOK_REC(sizeof(*(site)) == 2 ? ZHOOK_K_WORD16 : ZHOOK_K_WORD32, site, old, value, 0, 0)

/* Best effort: a mismatched instruction is left untouched. */
#define ZHOOK_TRY16(site, old, value) \
    static_assert(sizeof(*(site)) == 2); \
    ZHOOK_REC(ZHOOK_K_TRY16, site, old, value, 0, 0)

/* The trampoline: the overwritten "P1.L = lo(fw_stack_limit)", the
 * "P1.H" at vendor_fn + 4 too (it is cheaper than a jump back to + 4),
 * then a jump to vendor_fn + 8 through P2. The tool verifies that P2 is
 * written at vendor_fn + 10 before any read. */
#define ZHOOK_ENTRY(vendor_fn, ours) \
    ZHOOK_SAME_TYPE(vendor_fn, ours); \
    extern "C" decltype(vendor_fn) vendor_fn##_orig; \
    __asm__(".section .text.zorig." #vendor_fn ",\"ax\",@progbits\n" \
            "\t.align 2\n\t.global _" #vendor_fn "_orig\n\t.type _" #vendor_fn "_orig,STT_FUNC\n" \
            "_" #vendor_fn "_orig:\n" \
            "\tP2.L = _" #vendor_fn " + 8;\n\tP2.H = _" #vendor_fn " + 8;\n" \
            "\tP1.L = _fw_stack_limit;\n\tP1.H = _fw_stack_limit;\n\tJUMP (P2);\n" \
            "\t.size _" #vendor_fn "_orig, 18\n\t.previous\n"); \
    ZHOOK_STUB(ours); \
    ZHOOK_REC(ZHOOK_K_ENTRY, &vendor_fn, &vendor_fn, &ours, zstub_##ours, &vendor_fn##_orig)

#endif
