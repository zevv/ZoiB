/* Synchronous pedal control. No OS handles or wire records cross this
 * interface. The caller serializes access to each MIDI stream. Operations
 * return ZOIB_OK or a positive result code. Output values are valid only on
 * success except for documented progress counts. Visitor records are borrowed
 * for the callback only. No callbacks may reenter the same stream. */
#ifndef ZOIB_CONTROL_H
#define ZOIB_CONTROL_H
#include <stddef.h>
#include <stdint.h>
#include "zoib_result.h"

#ifdef __cplusplus
extern "C" {
#endif
#define ZOIB_API __attribute__((visibility("default")))

/* Host C ABI, independent of the pedal protocol. Check before passing records. */
#define ZOIB_ABI_VERSION 4u
ZOIB_API unsigned zoib_abi_version(void);

/* Record text is inline, NUL terminated, never truncated by the client.
 * Copying a record copies its strings. Wire fields retain their own limits. */
typedef struct { char text[64]; } zoib_string;

typedef struct zoib_session zoib_session;
/* Services borrow a session. Destroy services before the session.
 * Recreate them after a reboot or reconnect. */
typedef struct zoib_sd zoib_sd;
typedef struct zoib_patch zoib_patch;

/* send: return ZOIB_OK only after accepting the entire buffer.
 * receive: on ZOIB_OK, write a count of 1..capacity to received. Return
 * ZOIB_ETIMEDOUT if no bytes arrive before timeout_ms, or ZOIB_EIO on EOF
 * or disconnection. Arbitrary byte boundaries and interleaved MIDI are fine.
 * The library copies this table, borrows context until destroy, and never
 * closes the stream. Callbacks run inline and must not reenter the session. */
struct zoib_io {
    void *context;
    zoib_result (*send)(void *, const uint8_t *, size_t);
    zoib_result (*receive)(void *, uint8_t *, size_t capacity, unsigned timeout_ms,
                           size_t *received);
};

/* timeout_ms is per reply attempt; attempts includes the first send. A local
 * receive timeout may retry the identical frame. Failed sends and service
 * errors are not retried. After a timeout or I/O failure the operation may
 * have taken effect. Never blindly repeat a mutation. */
ZOIB_API zoib_result zoib_create(const struct zoib_io *, unsigned timeout_ms, unsigned attempts,
                                 zoib_session **out);
ZOIB_API void zoib_destroy(zoib_session *);
ZOIB_API const char *zoib_strerror(zoib_result error);
ZOIB_API zoib_result zoib_ping(zoib_session *);

struct zoib_package_info {
    zoib_string name, kind;
    uint8_t build_id[16];
    uint32_t size, image_size, checksum, crc, fixups, hooks;
};
struct zoib_live_package {
    zoib_string name, kind;
    uint32_t base, size;
    uint32_t checksum, crc; /* original ZPK fingerprints, not live RAM checksums */
};
struct zoib_status {
    zoib_string version;
    uint8_t build_id[16], base_sha256[32];
    uint32_t runtime_checksum, arena_start, arena_end, frames, errors, drops;
};
ZOIB_API zoib_result zoib_status(zoib_session *, struct zoib_status *);

/* Visit fully validated records in active order. The first visitor error
 * stops enumeration and is returned unchanged. */
typedef zoib_result (*zoib_package_fn)(void *, const struct zoib_live_package *);
ZOIB_API zoib_result zoib_packages(zoib_session *, zoib_package_fn, void *);

/* Physical file and image limit; not a measure of available arena space. */
#define ZOIB_PKG_FILE_LIMIT (1024u * 1024u)
/* Trusted ZPK bytes borrowed for the call. Inspection is offline. Install
 * operates on a single package and returns its confirmed active record. */
struct zoib_blob { const uint8_t *bytes; size_t size; };
enum zoib_action { ZOIB_UNCHANGED, ZOIB_LOADED, ZOIB_REPLACED };
struct zoib_install_item { enum zoib_action action; struct zoib_live_package package; };
ZOIB_API zoib_result zoib_pkg_info(const struct zoib_blob *, struct zoib_package_info *);
ZOIB_API zoib_result zoib_pkg_install(zoib_session *, const struct zoib_blob *,
                                      struct zoib_install_item *out);

/* SD operations include OPEN and CLOSE. On failure received counts the
 * verified prefix; acknowledged counts committed chunks, not durability.
 * PUT with replace=0 creates exclusively; replace=1 truncates before writing.
 * Only a confirmed BUSY before CLOSE acceptance permits a fresh CLOSE.
 * Persistent refusal requires reboot (EREBOOT unless an earlier error wins). */
#define ZOIB_SD_LIMIT (16u * 1024 * 1024)
struct zoib_file { zoib_string name; uint32_t size; };
typedef zoib_result (*zoib_file_fn)(void *, const struct zoib_file *); /* nonzero stops listing */
ZOIB_API zoib_result zoib_sd_create(zoib_session *, zoib_sd **out); /* timeout_ms <= 500 */
ZOIB_API void zoib_sd_destroy(zoib_sd *);
ZOIB_API zoib_result zoib_sd_list(zoib_sd *, zoib_file_fn, void *);
ZOIB_API zoib_result zoib_sd_stat(zoib_sd *, const char *name, struct zoib_file *);
ZOIB_API zoib_result zoib_sd_get(zoib_sd *, const char *name, void *buffer, size_t capacity,
                                 size_t *received);
ZOIB_API zoib_result zoib_sd_put(zoib_sd *, const char *name, const void *buffer, size_t size,
                                 int replace, size_t *acknowledged);

/* PATCHMID. A knob uses first only. Cable strength is centidB + 10000.
 * Passing expected to set requests a single conditional update on the box. */
#define ZOIB_PATCH_SIZE 32768u
struct zoib_port { uint8_t page, key, jack; };
struct zoib_address { struct zoib_port first, second; uint8_t cable; };
struct zoib_parameter {
    struct zoib_address address;
    uint16_t value;
    zoib_string module, jack, target_module, target_jack, display;
};
ZOIB_API zoib_result zoib_patch_create(zoib_session *, zoib_patch **out);
ZOIB_API void zoib_patch_destroy(zoib_patch *);
ZOIB_API zoib_result zoib_patch_read(zoib_patch *, const struct zoib_address *,
                                     struct zoib_parameter *);
ZOIB_API zoib_result zoib_patch_set(zoib_patch *, const struct zoib_address *, uint16_t value,
                                    const uint16_t *expected, struct zoib_parameter *);
/* PATCH v4: conditional on both topology and current value in one main-loop call.
 * Like set, the reply confirms raw value only. Read back display text separately. */
ZOIB_API zoib_result zoib_patch_set_at(zoib_patch *, const struct zoib_address *, uint16_t value,
                                       uint16_t expected, uint32_t revision);
enum zoib_dsp_source { ZOIB_DSP_UNKNOWN, ZOIB_DSP_METER, ZOIB_DSP_BLOCK };
struct zoib_observation {
    uint32_t revision, values, slot; /* values is a fingerprint, not a counter */
    uint8_t page, selected;
    struct zoib_port focus; /* valid only when selected */
    uint8_t dsp_source; /* enum zoib_dsp_source; occupies former tail padding */
    uint16_t dsp_tenths; /* 1000 = 100.0%; unavailable if source is UNKNOWN */
};
ZOIB_API zoib_result zoib_patch_observe(zoib_patch *, struct zoib_observation *);
typedef zoib_result (*zoib_param_fn)(void *, const struct zoib_parameter *);
ZOIB_API zoib_result zoib_patch_params(zoib_patch *, zoib_param_fn, void *);
/* Borrowed snapshots. Module type codes are stock IDs (0..255, excluding
 * the hidden proxy) or ZOIB_CUSTOM_TYPE | raw FID (FID 0..255).
 * Options are in menu order. Only named options have choices[0..count).
 * Numeric options may have up to 256 values and no labels. */
#define ZOIB_CUSTOM_TYPE 0x100u
struct zoib_option { zoib_string name; unsigned count; int named; zoib_string choices[16]; };
struct zoib_type {
    zoib_string name;
    uint16_t code;
    uint8_t count;
    struct zoib_option options[8];
};
typedef zoib_result (*zoib_type_fn)(void *, const struct zoib_type *);
ZOIB_API zoib_result zoib_patch_types(zoib_patch *, zoib_type_fn, void *);

struct zoib_node {
    zoib_string name;
    uint32_t id; /* instance lifetime only */
    uint16_t code;
    uint8_t page, key, color, options[8];
};
struct zoib_jack {
    zoib_string name;
    struct zoib_port port;
    uint8_t input, audio; /* 0 = output, CV respectively */
};
struct zoib_wire { struct zoib_port source, target; uint16_t strength; };
struct zoib_graph {
    uint32_t revision;
    size_t node_count, jack_count, wire_count;
    const struct zoib_node *nodes;
    const struct zoib_jack *jacks;
    const struct zoib_wire *wires;
};
/* One callback with the complete validated snapshot, even for an empty patch. */
typedef zoib_result (*zoib_graph_fn)(void *, const struct zoib_graph *);
ZOIB_API zoib_result zoib_patch_graph(zoib_patch *, zoib_graph_fn, void *);
ZOIB_API zoib_result zoib_patch_revision(zoib_patch *, uint32_t *out);

enum zoib_patch_feature { ZOIB_PATCH_COLOR = 1u, ZOIB_PATCH_STRENGTH = 2u, ZOIB_PATCH_CV = 4u };
ZOIB_API zoib_result zoib_patch_features(zoib_patch *, uint32_t *out);

enum zoib_operation {
    ZOIB_INSERT, ZOIB_DELETE, ZOIB_MOVE, ZOIB_CONFIGURE, ZOIB_CONNECT, ZOIB_DISCONNECT
};
/* Start zeroed. Module operations use page/key only. For MOVE, second is
 * the destination. For INSERT/CONFIGURE, mask selects the option indices.
 * Supply the observed revision. A stale edit is refused, never rebased. */
struct zoib_edit {
    uint32_t revision;
    int operation;
    struct zoib_port first, second;
    uint16_t code; /* INSERT only */
    uint8_t mask, options[8];
    uint8_t color; /* INSERT/CONFIGURE: 1..15, zero keeps panel/current colour */
};
ZOIB_API zoib_result zoib_patch_edit(zoib_patch *, const struct zoib_edit *);
/* PATCH v7: publish a new cable with its initial strength, never connect then set. */
ZOIB_API zoib_result zoib_patch_connect_at(zoib_patch *, const struct zoib_wire *, uint32_t revision);
struct zoib_cv {
    int32_t signal; /* signed Q31: incoming sum before bias, or output */
    uint16_t knob; /* raw base, zero for outputs */
    uint8_t input;
};
ZOIB_API zoib_result zoib_patch_cv(zoib_patch *, const struct zoib_port *, uint32_t revision,
                                   struct zoib_cv *);

/* Native SD images. PUT replaces the live graph (including unsaved edits),
 * resets DSP and Undo, and does NOT save to the card. Trusted 5.41 files only. */
ZOIB_API zoib_result zoib_patch_get(zoib_patch *, void *image, size_t capacity);
ZOIB_API zoib_result zoib_patch_put(zoib_patch *, const void *image, size_t size);

/* Requires the optional PANEL service. A snapshot is not atomic or the
 * physical OLED. Output is unchanged on failure. */
struct zoib_panel_state {
    zoib_string version;
    uint16_t mode;
    struct { uint8_t code, level; } leds[44];
    uint32_t handlers[4];
};
ZOIB_API zoib_result zoib_panel_snapshot(zoib_session *, struct zoib_panel_state *);

/* Vendor CCs only. Keys are MIDI key numbers; channel is 1..16. Success
 * means sent, not acknowledged. Press releases in reverse, also on error. */
ZOIB_API zoib_result zoib_panel_key(zoib_session *, unsigned channel, unsigned key, int down);
ZOIB_API zoib_result zoib_panel_press(zoib_session *, unsigned channel, const uint8_t *keys,
                                      size_t count);
ZOIB_API zoib_result zoib_panel_turn(zoib_session *, unsigned channel, int detents);
enum zoib_bypass { ZOIB_BYPASS, ZOIB_ENGAGE, ZOIB_TOGGLE };
ZOIB_API zoib_result zoib_panel_bypass(zoib_session *, unsigned channel, int mode);

#ifdef __cplusplus
}
#endif
#endif
