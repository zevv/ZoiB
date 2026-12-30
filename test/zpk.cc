/* ZPK packages, for those who change the loader: discovery (zpk.cc), load
 * and relocation (load.cc), hook preflight (zpk_hooks.cc, hooks.cc), and
 * interface resolution and binding (interfaces.cc). Packages come from
 * build(): the layout that build/zpk.py links, made by hand because make
 * test has no Blackfin toolchain. Tests damage them. The resident is
 * fake/resident.h. Installation (install.cc) keeps 32-bit pedal addresses
 * and has no host test. */
#include <assert.h>
#include "wire/zbytes.h"
#include "test.h"
#include "fake/resident.h"

/* Stock code for hook guards: address A is at stock_code[A / 4]. */
static uint32_t stock_code[ZPK_CODE_END / 4];

/* Packages */

constexpr unsigned TEXT = 64, BASE = 0x00f00000, CALL_SITE = 0x1000, CALLEE = 0x2000, HANDLER = 16;
constexpr unsigned ENTRY_SITE = 0x3000, ENTRY_GUARD = 0x6802ac09, TRAMPOLINE = 32;

struct iface {
    const char *name;
    unsigned version, slots;
};
struct spec {
    const char *name;
    struct iface provides[2], imports[2];
    uint32_t hooks[2][4];       /* site, original call or guard, handler, trampoline */
    unsigned nhook;
};

/* TEXT has a P0 = DATA load (LUIMM16 at 4, HUIMM16 at 8). DATA starts at
 * TEXT with the export tables, then eight data bytes: a pointer to TEXT
 * (ABS32, the last relocation) and four bytes, then the import words,
 * which are not in the file. */
struct pkg {
    uint8_t b[1024];
    unsigned size, image, body;     /* file and image sizes, body offset */
    unsigned blocks, fixups, hooks; /* record offsets */
    unsigned data;                  /* the data bytes after the export tables */
};

static void put32(uint8_t *p, uint32_t v) { zput_le(p, v, 4); }
static uint32_t get32(const uint8_t *p) { return zget_le(p, 4); }

static void seal(struct pkg *p)
{
    put32(p->b + ZPK_SUM_OFFSET, 0);
    uint32_t sum = adler32(1, p->b, ZPK_SUM_OFFSET);
    put32(p->b + ZPK_SUM_OFFSET, adler32(sum, p->b + ZPK_SUM_OFFSET + 4, p->size - ZPK_SUM_OFFSET - 4));
}

/* Replace the word at offset and seal again. */
static void rewrite(struct pkg *p, unsigned offset, uint32_t value)
{
    put32(p->b + offset, value);
    seal(p);
}

static uint8_t *record(uint8_t *r, uint32_t a, uint32_t b, uint32_t c)
{
    put32(r, a);
    put32(r + 4, b);
    put32(r + 8, c);
    return r + ZPK_RECORD;
}

static uint8_t *declare(uint8_t *r, const struct iface *id)
{
    memcpy(r, id->name, strlen(id->name));
    zput_le(r + ZPK_NAME_SIZE, id->version, 2);
    zput_le(r + ZPK_NAME_SIZE + 2, id->slots, 2);
    return r + ZPK_INTERFACE_SIZE;
}

static void build(struct pkg *p, const struct spec *s)
{
    unsigned np = 0, nr = 0, slots = 0;
    while (np < 2 && s->provides[np].name) slots += s->provides[np++].slots;
    while (nr < 2 && s->imports[nr].name) ++nr;

    memset(p, 0, sizeof *p);
    uint8_t *h = p->b;
    put32(h + ZPK_MAGIC_OFFSET, ZPK_MAGIC);
    put32(h + ZPK_VERSION_OFFSET, ZPK_VERSION);
    memcpy(h + ZPK_BUILD_OFFSET, zoib_info.build_id, ZPK_BUILD_SIZE);
    put32(h + ZPK_NBLOCK_OFFSET, 2);
    memcpy(h + ZPK_NAME_OFFSET, s->name, strlen(s->name));
    put32(h + ZPK_ABI_OFFSET, ZPK_INTERFACES_ABI);
    zput_le(h + ZPK_PROVIDES_OFFSET, np, 2);
    zput_le(h + ZPK_REQUIRES_OFFSET, nr, 2);
    memcpy(h + ZPK_KIND_OFFSET, "test", 4);
    put32(h + ZPK_INIT_OFFSET, ~0u);
    put32(h + ZPK_RETIRE_OFFSET, ~0u);

    uint8_t *r = h + ZPK_CONTRACT_HEADER;
    for (unsigned i = 0; i < np; ++i) r = declare(r, &s->provides[i]);
    for (unsigned i = 0; i < nr; ++i) r = declare(r, &s->imports[i]);

    unsigned backed = 4 * slots + 8;
    p->data = TEXT + 4 * slots;
    p->image = TEXT + backed + 4 * nr;
    p->blocks = r - h;
    r = record(r, ZPK_TEXT, 0, TEXT);
    r = record(r, ZPK_DATA, TEXT, p->image - TEXT);
    p->fixups = r - h;
    r = record(r, ZPK_LUIMM16, 4, p->data);
    r = record(r, ZPK_HUIMM16, 8, p->data);
    for (unsigned k = 0; k < slots; ++k) r = record(r, ZPK_ABS32, TEXT + 4 * k, 2 * k);
    r = record(r, ZPK_ABS32, p->data, 0);
    p->hooks = r - h;
    for (unsigned i = 0; i < s->nhook; ++i, r += ZPK_HOOK_SIZE)
        for (unsigned j = 0; j < 4; ++j) put32(r + 4 * j, s->hooks[i][j]);
    p->body = r - h;
    p->size = p->body + TEXT + backed;
    put32(h + ZPK_SIZE_OFFSET, p->size);
    put32(h + ZPK_IMAGE_SIZE_OFFSET, p->image);
    put32(h + ZPK_NFIX_OFFSET, (p->hooks - p->fixups) / ZPK_RECORD);
    put32(h + ZPK_NHOOK_OFFSET, s->nhook);

    for (unsigned i = 10; i < TEXT; ++i) r[i] = (uint8_t)(0x80 + i);
    zput_le(r + 2, 0xe100, 2);
    zput_le(r + 6, 0xe140, 2);
    for (unsigned i = 4; i < 8; ++i) r[p->data + i] = (uint8_t)(0xd0 + i);
    seal(p);
}

/* The trampoline of an ENTRY hook at site: P2 = site + 8, the two stock
 * stack-limit loads, JUMP (P2). */
static void trampoline(struct pkg *p, unsigned at, uint32_t site)
{
    uint8_t *t = p->b + p->body + at;
    put32(t, (site + 8) << 16 | 0xe10a);
    put32(t + 4, ((site + 8) & 0xffff0000) | 0xe14a);
    put32(t + 8, ZPK_ENTRY_OLD0);
    put32(t + 12, ZPK_ENTRY_OLD1);
    t[16] = 0x52;
    t[17] = 0;
    seal(p);
}

static const struct spec plain = { .name = "PLAIN", .provides = { { "FOO", 1, 1 } } };
static const struct spec with_call = {
    .name = "HOOKED", .hooks = { { CALL_SITE, CALLEE, HANDLER, ZPK_NO_TRAMP } }, .nhook = 1 };
static const struct spec with_entry = {
    .name = "HOOKED", .hooks = { { ENTRY_SITE, ENTRY_GUARD, HANDLER, TRAMPOLINE } }, .nhook = 1 };

static struct pkg pkg;
static uint8_t image[1024];
static struct zpk_layout layout;

static void setup(void *udata)
{
    (void)udata;
    fake_resident_reset();
    memset(stock_code, 0, sizeof stock_code);
    memset(image, 0xa5, sizeof image);
    memset(&layout, 0, sizeof layout);
    build(&pkg, &plain);
}

static zoib_result parse(unsigned available, unsigned total)
{
    return zpk_parse_metadata(pkg.b, available, total, zoib_info.build_id, nullptr);
}

static zoib_result load(const struct pkg *p)
{
    return zpk_load(p->b, p->size, zoib_info.build_id, image, sizeof image, BASE,
                    &zoib_package_platform, &layout);
}

/* Names */

TEST names_are_upper_case_digits_and_marks(void)
{
    ASSERT(valid_field(zpk_valid_name, "A"));
    ASSERT(valid_field(zpk_valid_name, "ZOIB_1-X"));
    ASSERT_FALSE(valid_field(zpk_valid_name, ""));
    ASSERT_FALSE(valid_field(zpk_valid_name, "a"));
    ASSERT_FALSE(valid_field(zpk_valid_name, "A B"));
    ASSERT_FALSE(valid_field(zpk_valid_name, "A\0B"));
    ASSERT_FALSE(valid_field(zpk_valid_name, "A.B"));
    PASS();
}

TEST kinds_are_printable_and_zero_padded(void)
{
    ASSERT(valid_field(zpk_valid_kind, "module"));
    ASSERT(valid_field(zpk_valid_kind, "a b~!@#$"));
    ASSERT_FALSE(valid_field(zpk_valid_kind, ""));
    ASSERT_FALSE(valid_field(zpk_valid_kind, "a\0b"));
    ASSERT_FALSE(valid_field(zpk_valid_kind, "a\x7f"));
    ASSERT_FALSE(valid_field(zpk_valid_kind, "a\n"));
    PASS();
}

/* Discovery */

TEST built_package_parses(void)
{
    struct zpk_metadata m;
    ASSERT_RC(ZOIB_OK, zpk_parse_metadata(pkg.b, pkg.size, pkg.size, zoib_info.build_id, &m));
    ASSERT_EQ(pkg.size, m.size);
    ASSERT_EQ(pkg.image, m.image_size);
    ASSERT_EQ(get32(pkg.b + ZPK_SUM_OFFSET), m.checksum);
    ASSERT_EQ(2u, m.nblock);
    ASSERT_EQ(4u, m.nfix);
    ASSERT_EQ(0u, m.nhook);
    ASSERT_MEM_EQ("PLAIN\0\0\0", m.name.text, ZPK_NAME_SIZE);
    ASSERT_MEM_EQ("test\0\0\0\0", m.contract.kind.text, ZPK_KIND_SIZE);
    ASSERT_EQ(~0u, m.contract.init);
    ASSERT_EQ(1, m.contract.provides);
    ASSERT_EQ(0, m.contract.imports);
    ASSERT_EQ(pkg.b + ZPK_CONTRACT_HEADER, m.contract.interfaces);
    PASS();
}

TEST other_magic_or_version_is_bad_message(void)
{
    rewrite(&pkg, ZPK_MAGIC_OFFSET, ZPK_MAGIC + 1);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    build(&pkg, &plain);
    rewrite(&pkg, ZPK_VERSION_OFFSET, ZPK_VERSION - 1);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    PASS();
}

/* Keep the version word at the v3 offset so old loaders reject v4 too. */
ZOIB_ASSERT(ZPK_VERSION_OFFSET == 4 && ZPK_VERSION == 4, zpk_version_word);
TEST v3_package_is_bad_message(void)
{
    struct zpk_geometry g;
    rewrite(&pkg, ZPK_VERSION_OFFSET, 3);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    ASSERT_RC(ZOIB_EBADMSG, zpk_parse_geometry(pkg.b, ZPK_HEADER, zoib_info.build_id, &g));
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST metric_table_outside_the_image_is_bad_message(void)
{
    const uint32_t bad[][2] = { { TEXT + 2, 1 }, { 4, 0 }, { pkg.image - 12, 1 }, { TEXT, 0x10000000 } };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        build(&pkg, &plain);
        put32(pkg.b + ZPK_METRICS_OFFSET, bad[i][0]);
        rewrite(&pkg, ZPK_NMETRIC_OFFSET, bad[i][1]);
        ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    }
    PASS();
}

TEST other_resident_is_wrong_resident(void)
{
    struct zpk_geometry g;
    pkg.b[ZPK_BUILD_OFFSET + ZPK_BUILD_SIZE - 1] ^= 1;
    seal(&pkg);
    ASSERT_RC(ZOIB_ERESIDENT, parse(pkg.size, pkg.size));
    ASSERT_RC(ZOIB_ERESIDENT, zpk_parse_geometry(pkg.b, ZPK_HEADER, zoib_info.build_id, &g));
    PASS();
}

TEST size_other_than_the_file_is_bad_message(void)
{
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size - 1, pkg.size - 1));
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size + 1, pkg.size + 1));
    PASS();
}

TEST prefix_shorter_than_header_or_contract_is_bad_message(void)
{
    struct zpk_geometry g;
    ASSERT_RC(ZOIB_EBADMSG, zpk_parse_geometry(pkg.b, ZPK_HEADER - 1, zoib_info.build_id, &g));
    ASSERT_RC(ZOIB_OK, zpk_parse_geometry(pkg.b, ZPK_HEADER, zoib_info.build_id, &g));
    ASSERT_EQ(pkg.blocks, g.records_offset);
    ASSERT_EQ(pkg.body, g.body_offset);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.blocks - 1, pkg.size));
    ASSERT_RC(ZOIB_OK, parse(pkg.blocks, pkg.size));
    PASS();
}

TEST block_count_other_than_one_or_two_is_bad_message(void)
{
    rewrite(&pkg, ZPK_NBLOCK_OFFSET, 0);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    rewrite(&pkg, ZPK_NBLOCK_OFFSET, 3);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    PASS();
}

/* Counts whose record extents wrap a 32-bit size. */
TEST counts_beyond_the_file_are_bad_message(void)
{
    static const struct { unsigned offset; uint32_t value; } counts[] = {
        { ZPK_NFIX_OFFSET, 0x55555556 }, { ZPK_NHOOK_OFFSET, 0x10000000 },
        { ZPK_PROVIDES_OFFSET, 0xffffffff },
    };
    for (unsigned i = 0; i < sizeof counts / sizeof counts[0]; ++i) {
        build(&pkg, &plain);
        rewrite(&pkg, counts[i].offset, counts[i].value);
        ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    }
    struct zpk_geometry g;
    build(&pkg, &plain);
    rewrite(&pkg, ZPK_IMAGE_SIZE_OFFSET, 0xffffffff);
    rewrite(&pkg, ZPK_PROVIDES_OFFSET, 0xffffffff);
    ASSERT_RC(ZOIB_EBADMSG, zpk_parse_geometry(pkg.b, ZPK_HEADER, zoib_info.build_id, &g));
    PASS();
}

TEST body_larger_than_the_image_is_bad_message(void)
{
    rewrite(&pkg, ZPK_IMAGE_SIZE_OFFSET, pkg.size - pkg.body - 1);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    rewrite(&pkg, ZPK_IMAGE_SIZE_OFFSET, 0);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    PASS();
}

TEST other_interface_abi_or_bad_name_is_bad_message(void)
{
    rewrite(&pkg, ZPK_ABI_OFFSET, ZPK_INTERFACES_ABI - 1);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    build(&pkg, &plain);
    pkg.b[ZPK_NAME_OFFSET] = 'p';
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    PASS();
}

TEST bad_contract_is_bad_message(void)
{
    static const struct spec twice = { .name = "TWICE", .provides = { { "FOO", 1, 1 } },
                                       .imports = { { "FOO", 1, 1 } } };
    static const struct spec bad[] = {
        { .name = "V", .provides = { { "FOO", 0, 1 } } },
        { .name = "S", .imports = { { "FOO", 1, 0 } } },
        { .name = "N", .imports = { { "foo", 1, 1 } } },
    };
    build(&pkg, &twice);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        build(&pkg, &bad[i]);
        ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    }
    build(&pkg, &plain);
    pkg.b[ZPK_KIND_OFFSET] = 0;
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, parse(pkg.size, pkg.size));
    PASS();
}

/* Load and relocation */

TEST load_copies_and_relocates(void)
{
    ASSERT_RC(ZOIB_OK, load(&pkg));
    ASSERT_EQ(pkg.image, layout.size);
    ASSERT_EQ(TEXT, layout.text_size);
    ASSERT_EQ(TEXT, layout.data_offset);
    ASSERT_EQ(0u, layout.hooks.count);
    uint32_t data = BASE + pkg.data;
    ASSERT_EQ(data & 0xffff, zget_le(image + 4, 2));
    ASSERT_EQ(data >> 16, zget_le(image + 8, 2));
    ASSERT_EQ(BASE + 0, get32(image + TEXT));
    ASSERT_MEM_EQ(pkg.b + pkg.body + 10, image + 10, TEXT - 10);
    ASSERT_EQ(BASE + 0, get32(image + pkg.data));
    ASSERT_MEM_EQ(pkg.b + pkg.body + pkg.data + 4, image + pkg.data + 4, 4);
    ASSERT_EQ(0xa5, image[pkg.image]);
    ASSERT_EQ(1u, fake_resident.syncs);
    ASSERT_EQ(BASE, fake_resident.synced[0]);
    ASSERT_EQ(pkg.image, fake_resident.synced[1]);
    PASS();
}

TEST load_zero_fills_the_imports(void)
{
    static const struct spec consumer = { .name = "USER", .imports = { { "FOO", 1, 1 }, { "BAR", 1, 2 } } };
    build(&pkg, &consumer);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    ASSERT_EQ(0u, get32(image + pkg.image - 8));
    ASSERT_EQ(0u, get32(image + pkg.image - 4));
    PASS();
}

TEST load_in_place_at_the_body(void)
{
    uint8_t *body = pkg.b + pkg.body;
    ASSERT_RC(ZOIB_OK, zpk_load(pkg.b, pkg.size, zoib_info.build_id, body, pkg.image, BASE,
                                &zoib_package_platform, &layout));
    ASSERT_EQ((BASE + pkg.data) & 0xffff, zget_le(body + 4, 2));
    PASS();
}

TEST checksum_mismatch_is_integrity_and_writes_nothing(void)
{
    pkg.b[pkg.body + 20] ^= 1;
    ASSERT_RC(ZOIB_EINTEGRITY, load(&pkg));
    ASSERT_EQ(0xa5, image[0]);
    ASSERT_EQ(0u, fake_resident.syncs);
    PASS();
}

TEST destination_outside_the_rules_is_no_memory(void)
{
    const struct zpk_platform *ops = &zoib_package_platform;
    const uint8_t *id = zoib_info.build_id;
    ASSERT_RC(ZOIB_ENOMEM, zpk_load(pkg.b, pkg.size, id, image, pkg.image - 1, BASE, ops, &layout));
    ASSERT_RC(ZOIB_ENOMEM, zpk_load(pkg.b, pkg.size, id, image, sizeof image, BASE + 2, ops, &layout));
    ASSERT_RC(ZOIB_ENOMEM, zpk_load(pkg.b, pkg.size, id, nullptr, sizeof image, BASE, ops, &layout));
    ASSERT_RC(ZOIB_ENOMEM, zpk_load(pkg.b, pkg.size, id, pkg.b + 4, pkg.image, BASE, ops, &layout));
    ASSERT_EQ(0u, fake_resident.syncs);
    PASS();
}

TEST relocation_outside_the_image_is_bad_message(void)
{
    unsigned last = pkg.hooks - ZPK_RECORD;
    rewrite(&pkg, last + 8, pkg.image);         /* target */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, last + 4, pkg.image);         /* site past the file */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, last + 4, 12);                /* word site in TEXT */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST relocation_site_needs_zero_and_its_opcode(void)
{
    pkg.b[pkg.body + pkg.data] = 1;
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    pkg.b[pkg.body + 3] = 0xe3;
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    pkg.b[pkg.body + 5] = 1;
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST relocations_out_of_order_or_unknown_are_bad_message(void)
{
    rewrite(&pkg, pkg.fixups, ZPK_HUIMM16);
    rewrite(&pkg, pkg.fixups + 4, 8);
    rewrite(&pkg, pkg.fixups + ZPK_RECORD, ZPK_LUIMM16);
    rewrite(&pkg, pkg.fixups + ZPK_RECORD + 4, 4);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, pkg.hooks - ZPK_RECORD, ZPK_HUIMM16 + 1);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

/* Shorten TEXT to n; the bytes after it become padding before DATA. */
static void short_text(unsigned n, uint8_t padding)
{
    memset(pkg.b + pkg.body + n, padding, TEXT - n);
    rewrite(&pkg, pkg.blocks + 8, n);
}

TEST block_layout_outside_the_rules_is_bad_message(void)
{
    short_text(TEXT - 1, 0);                               /* odd TEXT */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    short_text(TEXT - 32, 0);                              /* DATA past the next boundary */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, pkg.blocks + ZPK_RECORD + 8, pkg.image - TEXT - 4); /* short of the image */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, pkg.blocks, ZPK_DATA);                   /* DATA first */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST padding_before_data_is_zero(void)
{
    short_text(TEXT - 30, 0);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    build(&pkg, &plain);
    short_text(TEXT - 30, 0);
    pkg.b[pkg.body + TEXT - 1] = 1;
    seal(&pkg);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST export_slots_need_a_relocation_each(void)
{
    rewrite(&pkg, ZPK_CONTRACT_HEADER + ZPK_NAME_SIZE, 1 | 3 << 16); /* the third word has none */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    rewrite(&pkg, ZPK_CONTRACT_HEADER + ZPK_NAME_SIZE, 1 | 4 << 16); /* past the export capacity */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, pkg.fixups + 2 * ZPK_RECORD + 8, 1);   /* odd entry */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    build(&pkg, &plain);
    rewrite(&pkg, pkg.fixups + 2 * ZPK_RECORD + 8, pkg.data); /* entry in DATA */
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST imports_inside_the_file_are_bad_message(void)
{
    static const struct spec consumer = { .name = "USER", .imports = { { "FOO", 1, 1 } } };
    build(&pkg, &consumer);
    rewrite(&pkg, ZPK_IMAGE_SIZE_OFFSET, pkg.image - 4);
    rewrite(&pkg, pkg.blocks + ZPK_RECORD + 8, pkg.image - 4 - TEXT);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST entries_outside_text_are_bad_message(void)
{
    rewrite(&pkg, ZPK_INIT_OFFSET, 0);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    rewrite(&pkg, ZPK_INIT_OFFSET, 3);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    rewrite(&pkg, ZPK_INIT_OFFSET, TEXT);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    rewrite(&pkg, ZPK_INIT_OFFSET, ~0u);
    rewrite(&pkg, ZPK_RETIRE_OFFSET, TEXT - 1);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

/* A 16-byte record fits at just two aligned offsets in 20 bytes of DATA. */
TEST metric_table_is_file_backed_data(void)
{
    static const struct spec wide = { .name = "METRIC", .provides = { { "FOO", 1, 3 } } };
    const uint32_t good[] = { TEXT, TEXT + 4 }, bad[] = { 0, TEXT - 16, TEXT + 8 };
    for (unsigned i = 0; i < 2; ++i) {
        build(&pkg, &wide);
        put32(pkg.b + ZPK_METRICS_OFFSET, good[i]);
        rewrite(&pkg, ZPK_NMETRIC_OFFSET, 1);
        ASSERT_RC(ZOIB_OK, load(&pkg));
        struct zpk_retained view;
        zpk_read_retained(pkg.b, &view);
        ASSERT_EQ(good[i], view.metrics);
        ASSERT_EQ(1u, view.nmetric);
        ASSERT_EQ(TEXT, view.text_size);
    }
    for (unsigned i = 0; i < 3; ++i) {
        build(&pkg, &wide);
        put32(pkg.b + ZPK_METRICS_OFFSET, bad[i]);
        rewrite(&pkg, ZPK_NMETRIC_OFFSET, 1);
        ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    }
    PASS();
}

/* Hooks */

static struct zoib_hooks hooked(void)
{
    struct zoib_hooks h = layout.hooks;
    h.host_code = stock_code;
    return h;
}

TEST call_hook_replaces_the_stock_call(void)
{
    build(&pkg, &with_call);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    ASSERT_EQ(1u, layout.hooks.count);
    struct zoib_hooks h = hooked();
    stock_code[CALL_SITE / 4] = zoib_branch(Branch::Call, CALL_SITE, CALLEE);
    ASSERT(stock_code[CALL_SITE / 4]);
    ASSERT_RC(ZOIB_OK, zoib_hooks_check(&h));
    fake_resident.syncs = 0;
    ASSERT_RC(ZOIB_OK, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(zoib_branch(Branch::Call, CALL_SITE, BASE + HANDLER), stock_code[CALL_SITE / 4]);
    ASSERT_EQ(1u, fake_resident.syncs);
    ASSERT_EQ(CALL_SITE, fake_resident.synced[0]);
    ASSERT_RC(ZOIB_EGUARD, zoib_hooks_check(&h));
    PASS();
}

TEST hook_guard_mismatch_writes_nothing(void)
{
    build(&pkg, &with_call);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    struct zoib_hooks h = hooked();
    stock_code[CALL_SITE / 4] = zoib_branch(Branch::Call, CALL_SITE, CALLEE + 2);
    fake_resident.syncs = 0;
    ASSERT_RC(ZOIB_EGUARD, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(zoib_branch(Branch::Call, CALL_SITE, CALLEE + 2), stock_code[CALL_SITE / 4]);
    ASSERT_EQ(0u, fake_resident.syncs);
    PASS();
}

TEST hook_records_outside_the_rules_are_bad_message(void)
{
    static const uint32_t bad[][4] = {
        { ZPK_CODE_END, CALLEE, HANDLER, ZPK_NO_TRAMP },     /* site past stock code */
        { CALL_SITE + 2, CALLEE, HANDLER, ZPK_NO_TRAMP },    /* unaligned site */
        { CALL_SITE, ZPK_CODE_END, HANDLER, ZPK_NO_TRAMP },  /* callee past stock code */
        { CALL_SITE, CALLEE, TEXT, ZPK_NO_TRAMP },           /* handler past TEXT */
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        struct spec s = with_call;
        memcpy(s.hooks[0], bad[i], sizeof bad[i]);
        build(&pkg, &s);
        ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    }
    struct spec twice = with_call;
    memcpy(twice.hooks[1], twice.hooks[0], sizeof twice.hooks[0]);
    twice.nhook = 2;
    build(&pkg, &twice);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

TEST jump_and_pointer_share_one_guard_and_only_code_is_synced(void)
{
    const spec pair = { .name = "PAIR", .hooks = {
        { CALL_SITE, 0x1234, HANDLER, ZPK_JUMP },
        { FW_CALLBACK_SLOT, FW_CALLBACK_ORIG, HANDLER + 2, ZPK_POINTER } }, .nhook = 2 };
    build(&pkg, &pair);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    auto h = hooked();
    uint32_t slot = FW_CALLBACK_ORIG + 2;
    h.host_callback = &slot;
    stock_code[CALL_SITE / 4] = 0x1234;
    fake_resident.syncs = 0;
    ASSERT_RC(ZOIB_EGUARD, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(0u, fake_resident.syncs);
    ASSERT_EQ(0x1234u, stock_code[CALL_SITE / 4]);
    ASSERT_EQ(FW_CALLBACK_ORIG + 2u, slot);
    slot = FW_CALLBACK_ORIG;
    ASSERT_RC(ZOIB_OK, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(zoib_branch(Branch::Jump, CALL_SITE, BASE + HANDLER), stock_code[CALL_SITE / 4]);
    ASSERT_EQ(BASE + HANDLER + 2u, slot);
    ASSERT_EQ(1u, fake_resident.syncs);
    ASSERT_EQ(CALL_SITE, fake_resident.synced[0]);
    ASSERT_EQ(4u, fake_resident.synced[1]);
    PASS();
}

TEST instruction_width_and_optional_guards(void)
{
    spec words = { .name = "WORDS", .hooks = {
        { CALL_SITE, 1, 0x87654321, ZPK_WORD32 },
        { ENTRY_SITE + 2, 0x6010, 0x6008, ZPK_WORD16 } }, .nhook = 2 };
    build(&pkg, &words);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    auto h = hooked();
    stock_code[CALL_SITE / 4] = 1;
    stock_code[ENTRY_SITE / 4] = 0x6011abcd;
    ASSERT_RC(ZOIB_EGUARD, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(1u, stock_code[CALL_SITE / 4]);
    stock_code[ENTRY_SITE / 4] = 0x6010abcd;
    ASSERT_RC(ZOIB_OK, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(0x87654321u, stock_code[CALL_SITE / 4]);
    ASSERT_EQ(0x6008abcdu, stock_code[ENTRY_SITE / 4]);
    ASSERT_EQ(ENTRY_SITE + 2u, fake_resident.synced[0]);
    ASSERT_EQ(2u, fake_resident.synced[1]);
    words.hooks[1][3] = ZPK_TRY16;
    build(&pkg, &words);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    h = hooked();
    stock_code[CALL_SITE / 4] = 1;
    stock_code[ENTRY_SITE / 4] = 0x6011abcd;
    fake_resident.syncs = 0;
    ASSERT_RC(ZOIB_OK, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(0x87654321u, stock_code[CALL_SITE / 4]);
    ASSERT_EQ(0x6011abcdu, stock_code[ENTRY_SITE / 4]);
    ASSERT_EQ(1u, fake_resident.syncs);
    PASS();
}

TEST invalid_hook_extensions_are_rejected_before_copy(void)
{
    const uint32_t bad[][4] = {
        { CALL_SITE, 1, TEXT, ZPK_JUMP }, { CALL_SITE, 1, 1, ZPK_JUMP },
        { CALL_SITE, 1, HANDLER, ZPK_JUMP_IF + 1 }, { CALL_SITE, 1, HANDLER, ZPK_JUMP_IF + TEXT },
        { CALL_SITE, 1, HANDLER, ZPK_TRY16 - 1 }, { CALL_SITE + 1, 1, 2, ZPK_WORD16 },
        { CALL_SITE, 1, 0x10000, ZPK_TRY16 }, { CALL_SITE, 0x10000, 2, ZPK_WORD16 },
        { CALL_SITE + 2, 1, 2, ZPK_WORD32 }, { CALL_SITE, 1, 1, ZPK_WORD32 },
        { FW_CALLBACK_SLOT + 4, FW_CALLBACK_ORIG, HANDLER, ZPK_POINTER },
        { FW_CALLBACK_SLOT, FW_CALLBACK_ORIG + 2, HANDLER, ZPK_POINTER },
        { FW_CALLBACK_SLOT, FW_CALLBACK_ORIG, TEXT, ZPK_POINTER },
        { FW_CALLBACK_SLOT, 1, 2, ZPK_WORD32 }, { CALL_SITE, FW_CALLBACK_ORIG, HANDLER, ZPK_POINTER },
    };
    auto s = with_call;
    for (auto &row : bad) {
        memcpy(s.hooks[0], row, sizeof row);
        build(&pkg, &s);
        ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    }
    s = with_entry;
    s.nhook = 2;
    s.hooks[1][0] = ENTRY_SITE + 12;
    s.hooks[1][1] = 1;
    s.hooks[1][2] = HANDLER;
    s.hooks[1][3] = ZPK_JUMP_IF + TRAMPOLINE + 2;
    build(&pkg, &s);
    trampoline(&pkg, TRAMPOLINE, ENTRY_SITE);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    ASSERT_EQ(0u, fake_resident.syncs);
    PASS();
}

TEST entry_hook_jumps_through_a_checked_trampoline(void)
{
    build(&pkg, &with_entry);
    trampoline(&pkg, TRAMPOLINE, ENTRY_SITE);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    struct zoib_hooks h = hooked();
    uint32_t *site = stock_code + ENTRY_SITE / 4;
    site[0] = ZPK_ENTRY_OLD0;
    site[1] = ZPK_ENTRY_OLD1;
    site[2] = ENTRY_GUARD;
    ASSERT_RC(ZOIB_OK, zoib_hooks_apply_locked(&h, fake_sync));
    ASSERT_EQ(zoib_branch(Branch::Jump, ENTRY_SITE, BASE + HANDLER), site[0]);
    ASSERT_EQ(ZPK_ENTRY_OLD1, site[1]);
    PASS();
}

TEST entry_hook_without_its_trampoline_is_bad_message(void)
{
    build(&pkg, &with_entry);
    trampoline(&pkg, TRAMPOLINE, ENTRY_SITE + 4);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    struct spec inside = with_entry;
    inside.hooks[0][2] = TRAMPOLINE + 2;    /* handler inside the trampoline */
    build(&pkg, &inside);
    trampoline(&pkg, TRAMPOLINE, ENTRY_SITE);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    PASS();
}

/* At this site the trampoline starts with a valid LUIMM16 site: P2.L = 0. */
TEST relocation_inside_a_trampoline_is_bad_message(void)
{
    struct spec s = with_entry;
    s.hooks[0][0] = 0xfff8;
    build(&pkg, &s);
    trampoline(&pkg, TRAMPOLINE, 0xfff8);
    rewrite(&pkg, pkg.fixups + ZPK_RECORD, ZPK_LUIMM16);
    rewrite(&pkg, pkg.fixups + ZPK_RECORD + 4, TRAMPOLINE + 2);
    ASSERT_RC(ZOIB_EBADMSG, load(&pkg));
    rewrite(&pkg, pkg.fixups + ZPK_RECORD + 4, 8);
    rewrite(&pkg, pkg.fixups + ZPK_RECORD, ZPK_HUIMM16);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    PASS();
}

/* Resolution on the boot plan: prefixes lie below the node array. */

static struct {
    uint8_t prefix[3][512];
    struct zgraph_node nodes[3];
} plan;

static void plan_node(unsigned i, const struct spec *s)
{
    struct pkg p;
    build(&p, s);
    memcpy(plan.prefix[i], p.b, p.blocks);
    plan.nodes[i] = {
        .back = (unsigned)((uintptr_t)&plan.nodes[i] - (uintptr_t)plan.prefix[i]), .span = p.blocks };
}

static const struct spec user = { .name = "USER", .imports = { { "FOO", 1, 1 } } };

TEST builtin_import_needs_no_edge(void)
{
    static const struct spec fs = { .name = "FS", .imports = { { "SDFS", 2, 6 } } };
    plan_node(0, &fs);
    ASSERT_RC(ZOIB_OK, zoib_resolve(plan.nodes, 1, 0));
    ASSERT_EQ(0u, plan.nodes[0].ndeps);
    PASS();
}

TEST builtin_import_with_other_abi_is_abi_error(void)
{
    static const struct spec old = { .name = "FS", .imports = { { "SDFS", 1, 6 } } };
    static const struct spec narrow = { .name = "FS", .imports = { { "SDFS", 2, 5 } } };
    plan_node(0, &old);
    ASSERT_RC(ZOIB_EABI, zoib_resolve(plan.nodes, 1, 0));
    plan_node(0, &narrow);
    ASSERT_RC(ZOIB_EABI, zoib_resolve(plan.nodes, 1, 0));
    PASS();
}

TEST export_of_a_builtin_name_competes(void)
{
    static const struct spec sched = { .name = "SCHED2", .provides = { { "SCHED", 1, 3 } } };
    plan_node(0, &sched);
    ASSERT_RC(ZOIB_EPROVIDER, zoib_resolve(plan.nodes, 1, 0));
    PASS();
}

TEST package_import_records_its_provider(void)
{
    plan_node(0, &user);
    plan_node(1, &plain);
    ASSERT_RC(ZOIB_OK, zoib_resolve(plan.nodes, 2, 1));
    ASSERT_EQ(0u, plan.nodes[1].ndeps);
    ASSERT_RC(ZOIB_OK, zoib_resolve(plan.nodes, 2, 0));
    ASSERT_EQ(1u, plan.nodes[0].ndeps);
    ASSERT_EQ(1u, zgraph_edges(&plan.nodes[0])[0]);
    PASS();
}

TEST import_without_a_valid_provider_is_missing(void)
{
    plan_node(0, &user);
    ASSERT_RC(ZOIB_EMISSING, zoib_resolve(plan.nodes, 1, 0));
    plan_node(1, &plain);
    plan.nodes[1].back = 0;    /* metadata refused */
    ASSERT_RC(ZOIB_EMISSING, zoib_resolve(plan.nodes, 2, 0));
    PASS();
}

TEST two_providers_compete_at_any_version(void)
{
    static const struct spec other = { .name = "OTHER", .provides = { { "FOO", 2, 1 } } };
    plan_node(0, &user);
    plan_node(1, &plain);
    plan_node(2, &other);
    ASSERT_RC(ZOIB_EPROVIDER, zoib_resolve(plan.nodes, 3, 0));
    PASS();
}

TEST provider_with_other_abi_is_abi_error(void)
{
    static const struct spec newer = { .name = "NEWER", .provides = { { "FOO", 2, 1 } } };
    plan_node(0, &user);
    plan_node(1, &newer);
    ASSERT_RC(ZOIB_EABI, zoib_resolve(plan.nodes, 2, 0));
    PASS();
}

/* Binding: imports bind to active providers. A refusal runs no package
 * code, writes no hook and publishes nothing. */

static int inits;
static zoib_result init_result;
static zoib_result init(const void *previous)
{
    assert(!previous && !fake_resident.masks);
    ++inits;
    return init_result;
}

static void *imports[2];
static const uint32_t foo_table[1]{};

static enum greatest_test_res bound(zoib_result want, int want_inits)
{
    const struct zoib_publication publication = { .id = 7 };
    struct zpk_contract c;
    zpk_read_contract(pkg.b, &c);
    struct zoib_hooks h = hooked();
    ASSERT_RC(want, zoib_bind(&publication, &c, imports, init, &h, nullptr));
    ASSERT_EQ(want_inits, inits);
    ASSERT_EQ(want == ZOIB_OK ? 7u : 0u, fake_resident.published);
    ASSERT_EQ(0u, fake_resident.masks);
    PASS();
}

/* A loaded consumer of FOO with one call hook, its guard in place. */
static void setup_bind(void *udata)
{
    static const struct spec consumer = {
        .name = "USER", .imports = { { "FOO", 1, 1 } },
        .hooks = { { CALL_SITE, CALLEE, HANDLER, ZPK_NO_TRAMP } }, .nhook = 1 };
    setup(udata);
    inits = 0;
    init_result = ZOIB_OK;
    memset(imports, 0, sizeof imports);
    build(&pkg, &consumer);
    assert(load(&pkg) == ZOIB_OK);
    stock_code[CALL_SITE / 4] = zoib_branch(Branch::Call, CALL_SITE, CALLEE);
}

TEST bind_fills_imports_runs_init_then_patches_and_publishes(void)
{
    fake_resident_provide("FOO", 1, 1, foo_table);
    CHECK_CALL(bound(ZOIB_OK, 1));
    ASSERT_EQ((void *)foo_table, imports[0]);
    ASSERT_EQ(zoib_branch(Branch::Call, CALL_SITE, BASE + HANDLER), stock_code[CALL_SITE / 4]);
    PASS();
}

TEST bind_without_its_provider_is_missing(void)
{
    CHECK_CALL(bound(ZOIB_EMISSING, 0));
    PASS();
}

TEST bind_to_provider_with_other_abi_is_abi_error(void)
{
    fake_resident_provide("FOO", 2, 1, foo_table);
    CHECK_CALL(bound(ZOIB_EABI, 0));
    PASS();
}

TEST bind_of_an_active_export_is_refused(void)
{
    fake_resident_provide("FOO", 1, 1, foo_table);
    build(&pkg, &plain);
    CHECK_CALL(bound(ZOIB_EPROVIDER, 0));
    PASS();
}

TEST guard_refusal_comes_before_init(void)
{
    fake_resident_provide("FOO", 1, 1, foo_table);
    stock_code[CALL_SITE / 4] = 0;
    CHECK_CALL(bound(ZOIB_EGUARD, 0));
    PASS();
}

static unsigned commits;
static bool enable_jump;
static bool commit_jump() noexcept
{
    assert(fake_resident.masks == 1 && !fake_resident.published);
    ++commits;
    return enable_jump;
}

static zoib_result invalidate_guard(const void *)
{
    assert(!fake_resident.masks);
    stock_code[ENTRY_SITE / 4] = 2;
    return ZOIB_OK;
}

TEST conditional_commit_is_after_the_last_refusal(void)
{
    const spec s = { .name = "HEAP", .hooks = {
        { CALL_SITE, 1, HANDLER, ZPK_JUMP_IF + HANDLER + 2 },
        { ENTRY_SITE, 1, 3, ZPK_WORD32 } }, .nhook = 2 };
    build(&pkg, &s);
    ASSERT_RC(ZOIB_OK, load(&pkg));
    auto h = hooked();
    h.host_commit = commit_jump;
    zpk_contract c;
    zpk_read_contract(pkg.b, &c);
    const zoib_publication publication = { .id = 7 };
    commits = 0;
    stock_code[CALL_SITE / 4] = stock_code[ENTRY_SITE / 4] = 1;
    ASSERT_RC(ZOIB_EGUARD, zoib_bind(&publication, &c, nullptr, invalidate_guard, &h, nullptr));
    ASSERT_EQ(0u, fake_resident.masks);
    ASSERT_EQ(0u, fake_resident.published);
    ASSERT_EQ(0u, commits);
    ASSERT_EQ(1u, stock_code[CALL_SITE / 4]);
    for (unsigned i = 0; i < 2; ++i) {
        enable_jump = i;
        fake_resident.published = 0;
        stock_code[ENTRY_SITE / 4] = 1;
        ASSERT_RC(ZOIB_OK, zoib_bind(&publication, &c, nullptr, nullptr, &h, nullptr));
        ASSERT_EQ(i + 1, commits);
        ASSERT_EQ(7u, fake_resident.published);
        ASSERT_EQ(0u, fake_resident.masks);
        ASSERT_EQ(i ? zoib_branch(Branch::Jump, CALL_SITE, BASE + HANDLER) : 1u, stock_code[CALL_SITE / 4]);
        ASSERT_EQ(3u, stock_code[ENTRY_SITE / 4]);
    }
    PASS();
}

static unsigned registrations;
static zoib_result register_service()
{
    assert(fake_resident.masks == 1 && !fake_resident.published);
    assert(stock_code[CALL_SITE / 4] == zoib_branch(Branch::Call, CALL_SITE, CALLEE));
    ++registrations;
    return init_result;
}

static zoib_result defer_service(const void *)
{
    assert(!fake_resident.masks);
    assert(zoib_defer(nullptr) == ZOIB_EINVAL);
    zoib_result rv = zoib_defer(register_service);
    assert(zoib_defer(register_service) == ZOIB_EBUSY);
    return rv;
}

static zoib_result invalidate_after_defer(const void *previous)
{
    zoib_result rv = defer_service(previous);
    stock_code[CALL_SITE / 4] = 0;
    return rv;
}

TEST guarded_service_registration_is_atomic(void)
{
    fake_resident_provide("FOO", 1, 1, foo_table);
    auto h = hooked();
    zpk_contract c;
    zpk_read_contract(pkg.b, &c);
    const zoib_publication publication = { .id = 7 };
    registrations = 0;
    ASSERT_RC(ZOIB_EGUARD, zoib_bind(&publication, &c, imports, invalidate_after_defer, &h, nullptr));
    ASSERT_EQ(0u, registrations);
    ASSERT_EQ(0u, fake_resident.published);
    ASSERT_RC(ZOIB_EBUSY, zoib_defer(register_service));

    const unsigned stock = zoib_branch(Branch::Call, CALL_SITE, CALLEE);
    stock_code[CALL_SITE / 4] = stock;
    init_result = ZOIB_EBUSY;
    ASSERT_RC(ZOIB_EBUSY, zoib_bind(&publication, &c, imports, defer_service, &h, nullptr));
    ASSERT_EQ(1u, registrations);
    ASSERT_EQ(stock, stock_code[CALL_SITE / 4]);
    ASSERT_EQ(0u, fake_resident.published);
    ASSERT_EQ(0u, fake_resident.masks);

    init_result = ZOIB_OK;
    ASSERT_RC(ZOIB_OK, zoib_bind(&publication, &c, imports, defer_service, &h, nullptr));
    ASSERT_EQ(2u, registrations);
    ASSERT_EQ(zoib_branch(Branch::Call, CALL_SITE, BASE + HANDLER), stock_code[CALL_SITE / 4]);
    ASSERT_EQ(7u, fake_resident.published);
    ASSERT_EQ(0u, fake_resident.masks);
    PASS();
}

TEST init_refusal_keeps_its_result_or_is_invalid(void)
{
    fake_resident_provide("FOO", 1, 1, foo_table);
    init_result = ZOIB_EBUSY;
    CHECK_CALL(bound(ZOIB_EBUSY, 1));
    init_result = (zoib_result)(ZOIB_RESULT_LAST + 1);
    CHECK_CALL(bound(ZOIB_EINVAL, 2));
    ASSERT_EQ(zoib_branch(Branch::Call, CALL_SITE, CALLEE), stock_code[CALL_SITE / 4]);
    PASS();
}

SUITE(names)
{
    RUN_TEST(names_are_upper_case_digits_and_marks);
    RUN_TEST(kinds_are_printable_and_zero_padded);
}

SUITE(discovery)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(built_package_parses);
    RUN_TEST(other_magic_or_version_is_bad_message);
    RUN_TEST(v3_package_is_bad_message);
    RUN_TEST(metric_table_outside_the_image_is_bad_message);
    RUN_TEST(other_resident_is_wrong_resident);
    RUN_TEST(size_other_than_the_file_is_bad_message);
    RUN_TEST(prefix_shorter_than_header_or_contract_is_bad_message);
    RUN_TEST(block_count_other_than_one_or_two_is_bad_message);
    RUN_TEST(counts_beyond_the_file_are_bad_message);
    RUN_TEST(body_larger_than_the_image_is_bad_message);
    RUN_TEST(other_interface_abi_or_bad_name_is_bad_message);
    RUN_TEST(bad_contract_is_bad_message);
}

SUITE(loading)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(load_copies_and_relocates);
    RUN_TEST(load_zero_fills_the_imports);
    RUN_TEST(load_in_place_at_the_body);
    RUN_TEST(checksum_mismatch_is_integrity_and_writes_nothing);
    RUN_TEST(destination_outside_the_rules_is_no_memory);
    RUN_TEST(relocation_outside_the_image_is_bad_message);
    RUN_TEST(relocation_site_needs_zero_and_its_opcode);
    RUN_TEST(relocations_out_of_order_or_unknown_are_bad_message);
    RUN_TEST(block_layout_outside_the_rules_is_bad_message);
    RUN_TEST(padding_before_data_is_zero);
    RUN_TEST(export_slots_need_a_relocation_each);
    RUN_TEST(imports_inside_the_file_are_bad_message);
    RUN_TEST(entries_outside_text_are_bad_message);
    RUN_TEST(metric_table_is_file_backed_data);
}

SUITE(hooks)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(call_hook_replaces_the_stock_call);
    RUN_TEST(hook_guard_mismatch_writes_nothing);
    RUN_TEST(hook_records_outside_the_rules_are_bad_message);
    RUN_TEST(jump_and_pointer_share_one_guard_and_only_code_is_synced);
    RUN_TEST(instruction_width_and_optional_guards);
    RUN_TEST(invalid_hook_extensions_are_rejected_before_copy);
    RUN_TEST(entry_hook_jumps_through_a_checked_trampoline);
    RUN_TEST(entry_hook_without_its_trampoline_is_bad_message);
    RUN_TEST(relocation_inside_a_trampoline_is_bad_message);
}

SUITE(resolution)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(builtin_import_needs_no_edge);
    RUN_TEST(builtin_import_with_other_abi_is_abi_error);
    RUN_TEST(export_of_a_builtin_name_competes);
    RUN_TEST(package_import_records_its_provider);
    RUN_TEST(import_without_a_valid_provider_is_missing);
    RUN_TEST(two_providers_compete_at_any_version);
    RUN_TEST(provider_with_other_abi_is_abi_error);
}

SUITE(binding)
{
    SET_SETUP(setup_bind, nullptr);
    RUN_TEST(bind_fills_imports_runs_init_then_patches_and_publishes);
    RUN_TEST(bind_without_its_provider_is_missing);
    RUN_TEST(bind_to_provider_with_other_abi_is_abi_error);
    RUN_TEST(bind_of_an_active_export_is_refused);
    RUN_TEST(guard_refusal_comes_before_init);
    RUN_TEST(conditional_commit_is_after_the_last_refusal);
    RUN_TEST(guarded_service_registration_is_atomic);
    RUN_TEST(init_refusal_keeps_its_result_or_is_invalid);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(names);
    RUN_SUITE(discovery);
    RUN_SUITE(loading);
    RUN_SUITE(hooks);
    RUN_SUITE(resolution);
    RUN_SUITE(binding);
    GREATEST_MAIN_END();
}
