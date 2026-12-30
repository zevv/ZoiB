/* Discover and schedule SD packages; recheck each full read against its plan. */

#include "install.h"
#include "zoib_sd.h"

ZOIB_ASSERT(ZOIB_BASE % sizeof(unsigned) == 0, zoib_plan_alignment);

volatile Stage1State zoib_stage1_status = Stage1State::Waiting;
volatile zoib_result zoib_stage1_scan_result = ZOIB_OK;
volatile unsigned zoib_stage1_discovered = 0;

struct sd_boot {
    address_t high;
    unsigned attempts;
};


/* Package discovery */

static void *plan_reserve(address_t *high, unsigned bytes)
{
    const address_t base = (address_t)zoib_load_base;
    if (*high < base || bytes > *high - base) {
        return 0;
    }

    *high -= bytes;
    return (void *)*high;
}

static zoib_result visit_file(void *context, const struct zoib_sd_file *file)
{
    struct sd_boot *boot = (struct sd_boot *)context;
    struct zgraph_node *node = (struct zgraph_node *)plan_reserve(&boot->high, sizeof *node);
    if (!node) {
        return ZOIB_ENOMEM;
    }

    node->file = *file;
    node->back = node->span = node->ndeps = node->mark = node->next = 0;
    node->attempt = node->destination = 0;
    node->result = GraphResult::Unresolved;
    node->error_stage = ErrorStage::None;
    node->detail = ZOIB_OK;
    return ZOIB_OK;
}

static int equal_bytes(const void *p, const void *q, unsigned size)
{
    const uint8_t *a = (const uint8_t *)p;
    const uint8_t *b = (const uint8_t *)q;

    for (unsigned i = 0; i < size; ++i) {
        if (a[i] != b[i]) {
            return 0;
        }
    }

    return 1;
}

/* Store only checked metadata. Short files still report an SD error first
 * if the reader cannot supply their bytes. */
static zoib_result plan_package(struct sd_boot *boot, struct zgraph_node *node)
{
    const struct zoib_sd_file *file = &node->file;
    uint8_t header[ZPK_HEADER];
    unsigned len = file->size < sizeof header ? file->size : sizeof header;
    ErrorStage stage = ErrorStage::Prefix;
    unsigned bytes;
    address_t high = boot->high;
    uint8_t *prefix;
    zoib_result result = len ? zoib_sd_read_prefix(file, header, len) : ZOIB_EBADMSG;
    if (result != ZOIB_OK) {
        goto reject;
    }

    stage = ErrorStage::Metadata;
    /* Geometry doesn't take an actual size. Reject a mismatch before its
     * build check, in the same order as metadata parsing. */
    if (len != sizeof header || zpk_word(header + ZPK_SIZE_OFFSET) != file->size) {
        result = ZOIB_EBADMSG;
        goto reject;
    }

    struct zpk_geometry geometry;
    result = zpk_parse_geometry(header, sizeof header, zoib_info.build_id, &geometry);
    if (result != ZOIB_OK) {
        goto reject;
    }

    /* The prefix and slot counts are derived from u16 declarations, so
     * their sum fits unsigned. Commit the reservation only for a valid prefix.
     * The requires count is the high half of the word at the provides count. */
    bytes = geometry.records_offset + 4 * (zpk_word(header + ZPK_PROVIDES_OFFSET) >> 16);
    prefix = (uint8_t *)plan_reserve(&high, bytes);
    if (!prefix) {
        return ZOIB_ENOMEM;
    }

    result = zoib_sd_read_prefix(file, prefix, geometry.records_offset);
    if (result != ZOIB_OK) {
        stage = ErrorStage::Prefix;
        goto reject;
    }
    if (!equal_bytes(header, prefix, sizeof header)) {
        stage = ErrorStage::Recheck;
        result = ZOIB_ESTALE;
        goto reject;
    }
    result = zpk_parse_metadata(prefix, geometry.records_offset, file->size, zoib_info.build_id, 0);
    if (result != ZOIB_OK) {
        goto reject;
    }
    if (!zpk_same_name(&file->name, zpk_name_at(prefix + ZPK_NAME_OFFSET))) {
        result = ZOIB_EBADMSG;
        goto reject;
    }

    boot->high = high;
    node->back = (address_t)node - high;
    node->span = geometry.records_offset;
    return ZOIB_OK;

reject:
    node->result = GraphResult::Malformed;
    node->error_stage = stage;
    node->detail = result;
    return ZOIB_OK;
}


/* Plan verification and loading */

static zoib_result load_package(void *context, struct zgraph_node *node)
{
    struct sd_boot *boot = (struct sd_boot *)context;
    const struct zoib_sd_file *file = &node->file;
    const uint8_t *prefix = zgraph_prefix(node);
    const uint32_t high = (uint32_t)boot->high;
    uint8_t *target;
    struct zoib_package pkg;

    node->attempt = ++boot->attempts;

    /* Only the checked discovery header can authorize the provisional span. */
    zoib_result result = zoib_install_target(prefix, &target, high);
    if (result != ZOIB_OK) {
        node->error_stage = ErrorStage::Load;
        return result;
    }

    result = zoib_sd_read_package(file, target, file->size);
    if (result != ZOIB_OK) {
        node->error_stage = ErrorStage::Read;
        return result;
    }

    /* Reparse first to preserve malformed metadata errors, then compare the
     * exact header and the entire contract (including declaration order). */
    result = zoib_package_open(&pkg, target, file->size);
    if (result == ZOIB_OK && !equal_bytes(target, prefix, node->span)) {
        result = ZOIB_ESTALE;
    }
    if (result != ZOIB_OK) {
        node->error_stage = ErrorStage::Recheck;
        return result;
    }

    ErrorStage stage;
    result = zoib_install(&pkg, 0, high, &node->destination, &stage);
    if (result != ZOIB_OK) {
        node->error_stage = stage;
    }
    return result;
}


/* Boot sequence */

constexpr int BOOT_TEXT_BYTES = 32, BOOT_TEXT_VISIBLE = 20;

/* Decimal without division or a formatter dependency. */
static char *append_count(char *dst, uint32_t count)
{
    static const uint32_t places[] = {
        1000000000, 100000000, 10000000, 1000000, 100000,
        10000, 1000, 100, 10, 1,
    };
    unsigned i = 0;

    while (places[i] > 1 && count < places[i]) {
        ++i;
    }

    for (; i < sizeof places / sizeof *places; ++i) {
        char digit = '0';

        while (count >= places[i]) {
            count -= places[i];
            ++digit;
        }
        *dst++ = digit;
    }
    return dst;
}

static const char summary_prefix[] = "ZoiB: ";

/* Both full uint32_t counts fit the packet before the visible-width check. */
ZOIB_ASSERT(sizeof summary_prefix + 10 + 1 + 10 <= BOOT_TEXT_BYTES, zoib_count_text_capacity);

static const char *package_summary(char packet[BOOT_TEXT_BYTES], uint32_t loaded,
                                   uint32_t discovered)
{
    static const char suffix[] = " loaded";
    static const char count_error[BOOT_TEXT_BYTES] = "ZoiB: count error";

    memcpy(packet, summary_prefix, sizeof summary_prefix - 1);
    char *end = append_count(packet + sizeof summary_prefix - 1, loaded);
    *end++ = '/';
    end = append_count(end, discovered);

    if (end > packet + BOOT_TEXT_VISIBLE) {
        return count_error;
    }
    if (end + sizeof suffix - 1 <= packet + BOOT_TEXT_VISIBLE) {
        memcpy(end, suffix, sizeof suffix);
    } else {
        *end = '\0';
    }
    return packet;
}

static void stage1_finish(Stage1State state, const char *packet)
{
    /* Stock boot text packet (0x80a). The stock startup owns the clear. */
    fw_display_send(0x11, BOOT_TEXT_BYTES, packet, 0);
    zoib_stage1_status = state;
}

void zoib_stage1_start(void)
{
    /* Packet storage outlives the boot stack. This entry never rewrites it. */
    static char summary[BOOT_TEXT_BYTES] = { 0 };
    static const char scan_error[BOOT_TEXT_BYTES] = "ZoiB: SD scan error";
    static const char graph_error[BOOT_TEXT_BYTES] = "ZoiB: graph error";
    struct sd_boot boot = { .high = ZOIB_BASE };

    /* Stage0 also calls only once. Never reload a potentially live target. */
    if (zoib_stage1_status != Stage1State::Waiting) {
        return;
    }
    zoib_stage1_status = Stage1State::Reading;

    unsigned count;
    zgraph_node *nodes;
    zoib_result result = zoib_sd_discover(visit_file, &boot, &count);
    if (result != ZOIB_OK) {
        goto scan_failed;
    }

    /* Downward discovery leaves the first directory entry at count - 1. */
    nodes = (zgraph_node *)boot.high;
    if (count != 0) {
        zgraph_index(nodes, count);
    }

    for (unsigned i = count; i != 0; --i) {
        struct zgraph_node *node = &nodes[i - 1];
        if (node->result == GraphResult::Unresolved) {
            result = plan_package(&boot, node);
            if (result != ZOIB_OK) {
                goto scan_failed;
            }
        }
    }

    zoib_stage1_discovered = count;
    if (count == 0) {
        stage1_finish(Stage1State::Empty, package_summary(summary, 0, 0));
        return;
    }

    for (unsigned i = count; i != 0; --i) {
        struct zgraph_node *node = &nodes[i - 1];
        if (node->back) {
            result = zoib_resolve(nodes, count, i - 1);
            if (result != ZOIB_OK) {
                node->error_stage = ErrorStage::Resolve;
                node->detail = result;
                node->result = GraphResult::InterfaceError;
            } else {
                node->result = GraphResult::Pending;
            }
        }
    }

    zoib_install_start();
    unsigned loaded;
    result = zgraph_run(nodes, count, load_package, &boot, &loaded);
    if (result != ZOIB_OK) {
        stage1_finish(Stage1State::GraphError, graph_error);
        return;
    }

    stage1_finish(loaded ? Stage1State::Active : Stage1State::AllFailed,
                  package_summary(summary, loaded, count));
    return;

scan_failed:
    zoib_stage1_scan_result = result;
    stage1_finish(Stage1State::ScanFailed, scan_error);
}
