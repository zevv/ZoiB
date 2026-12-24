/* Hook declarations for the fixed 5.41 sites. The builder checks the
 * relocated .zhooks records against the expected CALL or ENTRY before
 * changing any bytes. ENTRY provides vendor_fn_orig via a trampoline. */
#ifndef ZHOOK_H
#define ZHOOK_H

#define ZHOOK_K_CALL    1
#define ZHOOK_K_ENTRY   3

/* One record in .zhooks: 6 words, read by build/hooks.py. */
struct zhook {
    unsigned kind;
    const void *site;
    const void *expect;     /* the vendor target at the site */
    const void *ours;
    const void *stub;       /* zstub_<ours>, or 0 */
    const void *orig;       /* <vendor_fn>_orig of an ENTRY hook, or 0 */
};

#define ZHOOK_CAT_(a, b) a##b
#define ZHOOK_CAT(a, b) ZHOOK_CAT_(a, b)
#define ZHOOK_SAME_TYPE(a, b) \
    typedef char ZHOOK_CAT(zhook_type_check_, __LINE__) \
        [__builtin_types_compatible_p(__typeof__(a), __typeof__(b)) ? 1 : -1]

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

/* The trampoline: the overwritten "P1.L = lo(fw_stack_limit)", the
 * "P1.H" at vendor_fn + 4 too (it is cheaper than a jump back to + 4),
 * then a jump to vendor_fn + 8 through P2. The tool verifies that P2 is
 * written at vendor_fn + 10 before any read. */
#define ZHOOK_ENTRY(vendor_fn, ours) \
    ZHOOK_SAME_TYPE(vendor_fn, ours); \
    extern __typeof__(vendor_fn) vendor_fn##_orig; \
    __asm__(".section .text.zorig." #vendor_fn ",\"ax\",@progbits\n" \
            "\t.align 2\n\t.global _" #vendor_fn "_orig\n\t.type _" #vendor_fn "_orig,STT_FUNC\n" \
            "_" #vendor_fn "_orig:\n" \
            "\tP2.L = _" #vendor_fn " + 8;\n\tP2.H = _" #vendor_fn " + 8;\n" \
            "\tP1.L = _fw_stack_limit;\n\tP1.H = _fw_stack_limit;\n\tJUMP (P2);\n" \
            "\t.size _" #vendor_fn "_orig, 18\n\t.previous\n"); \
    ZHOOK_STUB(ours); \
    ZHOOK_REC(ZHOOK_K_ENTRY, &vendor_fn, &vendor_fn, &ours, zstub_##ours, &vendor_fn##_orig)

#endif
