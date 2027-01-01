/* PATCHMID v3 over Z2.
 * Requests are [version, op, args...]; integers are little-endian.
 * Only EDIT, COMMIT and STATUS replies use [DONE] or [PENDING, ticket:u32].
 * Other success replies are raw data; failures use the shared Z2 error.
 * TYPES takes the previous page ticket (0 initially) and adds a more byte
 * (0 or 1) to the snapshot header for each page of complete records. */
#ifndef ZPM_PROTOCOL_H
#define ZPM_PROTOCOL_H
#include "zchunk.h"
#include "zint.h"
#define ZPM_SERVICE 0x32
#define ZPM_PROTO 3
#define ZPM_DONE 0
#define ZPM_PENDING 1
#define ZPM_IMAGE_BYTES 32768u
#define ZPM_MIN_BYTES 32u
#define FRAGMENT ZTRANSFER_FRAGMENT

enum class PatchOp : unsigned {
    Snapshot, Read, Fetch, Begin, Data, Block, Commit, Status,
    Params, Inspect, Set, CompareSet, Types, Graph, Revision, Edit,
    Observe = 17, GuardedSet, Features, SampleCv
};
#define ZPM_OBSERVE_DSP 1 /* optional request byte: append meter u16 and block cycles u32 */

/* OBSERVE fingerprints in PARAMS traversal order, before host sorting.
 * Knobs are u16le, cable strengths u32le (even though PARAMS sends u16). */
constexpr uint32_t ZPM_VALUES_SEED = 2166136261u;
constexpr uint32_t zpm_hash_value(uint32_t hash, uint32_t value, bool cable)
{
    for (unsigned i = 0; i < (cable ? 4u : 2u); ++i) {
        hash = (hash ^ (value & 255u)) * 16777619u;
        value >>= 8;
    }
    return hash;
}

/* Type codes are u16le; sizes below exclude labels and optional fields. */
#define ZPM_TYPE_SIZE 3u
#define ZPM_OPTIONS 8u /* option bytes in node and EDIT records */
#define ZPM_NODE_SIZE 18u /* includes node tag */
#define ZPM_EDIT_CODE_OFFSET 11u /* relative to arguments after the EDIT opcode */
#define ZPM_EDIT_SIZE 22u /* optional trailing colour u8 or CONNECT strength u16 */
#define ZPM_FEATURE_COLOR 1u
#define ZPM_FEATURE_STRENGTH 2u
#define ZPM_FEATURE_CV 4u
#define ZPM_NODE 1
#define ZPM_JACK 2
#define ZPM_WIRE 3
#define ZPM_INSERT 0
#define ZPM_DELETE 1
#define ZPM_MOVE 2
#define ZPM_CONFIGURE 3
#define ZPM_CONNECT 4
#define ZPM_DISCONNECT 5
#endif
