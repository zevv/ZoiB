// 5.41 experiment: compile the destination list, never the module graph.
#include "bfin.hh"
#include "zoia.h"
#include "zfix.h"
#include "zpackage.h"

ZOIB_QUALITY(Quality::Ugly);

struct Group { zjack_t *dst; zlist_t *sources; };
struct Wire { zjack_t *src, *dst; int32_t target; volatile int32_t current; };

// One destination followed by its sources, in stock saturation order.
union Step {
    struct { zjack_t *dst; uint16_t count, type; } out;
    struct { zjack_t *src; int32_t gain; } in;
};
static_assert(sizeof(Step) == 8);
static Step plan[1024];
static constexpr unsigned capacity = sizeof plan / sizeof *plan;
static constexpr unsigned bypass = ~0u, building = bypass - 1;
// Zero means dirty. Bypass stays on stock until an edit. Any invalidation
// during a build wins: publication requires the building mark to survive.
extern "C" { volatile unsigned plan_size; }
ZMETRIC_VAR(steps, plan_size);

static unsigned compile(zlist_t *head)
{
    unsigned n = 0;
    bool spill = false;
    for (; head; head = head->next) {
        auto *g = (Group *)head->item;
        if (n == capacity || !g || !g->dst || !g->sources || g->dst->type > ZJACK_AUDIO)
            return bypass;
        plan[n].out = {g->dst, 0, g->dst->type};
        auto &out = plan[n++].out;
        for (auto *p = g->sources; p; p = p->next) {
            auto *w = (Wire *)p->item;
            if (n == capacity || !w || !w->src || w->dst != g->dst || w->src->type != out.type)
                return bypass;
            // Zero target means pending deletion. Only stock advances ramps.
            if (!w->target || w->current != w->target) return 0;
            spill |= (unsigned)w < 0x04000000;
            plan[n++].in = {w->src, w->target};
            ++out.count;
        }
    }
    return spill ? n : bypass;
}

static inline int32_t scale(int32_t x, int32_t gain)
{
    return __builtin_bfin_mult_fr1x32x32(x, gain);
}

static void audio(zjack_t *dst, const Step *p, const Step *end)
{
    auto *y = dst->buf;
    bool first = true;
    for (; p != end; ++p) {
        auto [src, gain] = p->in;
        if (!src->u04 || !dst->u04) continue;
        const auto *x = src->buf;
        if (first && p + 1 == end) {
            if (gain == 0x20000000) {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = x[i] & ~3;
            } else {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_shl(scale(x[i], gain), 2);
            }
            return;
        }
        if (gain == 0x20000000) {
            if (first) {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = x[i] >> 2;
            } else {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_add(y[i], x[i] >> 2);
            }
        } else if (first) {
            for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = scale(x[i], gain);
        } else {
            for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_add(y[i], scale(x[i], gain));
        }
        first = false;
    }
    if (first) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = 0;
    } else {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_shl(y[i], 2);
    }
}

extern "C" void mix(zlist_t **groups);
ZHOOK_ENTRY(fw_cable_pass, mix);
void mix(zlist_t **groups)
{
    unsigned n = plan_size;
    if (!n || n > capacity) return fw_cable_pass_orig(groups);
    for (const Step *p = plan; p != plan + n;) {
        auto [dst, count, type] = (p++)->out;
        const Step *end = p + count;
        if (type == ZJACK_AUDIO) {
            audio(dst, p, end);
        } else {
            int32_t sum = 0;
            if (dst->u04) {
                for (; p != end; ++p) {
                    auto [src, gain] = p->in;
                    if (src->u04) sum = zf_add(sum, scale(src->cv, gain));
                }
            }
            dst->cv = zf_shl(sum, 2);
        }
        p = end;
    }
}

// Called inside fw_graph_tick, not instead of PATCHMID's hook on its entry.
extern "C" int maintain(zlist_t **groups);
ZHOOK_ENTRY(fw_cable_maintain, maintain);
int maintain(zlist_t **groups)
{
    int removed = fw_cable_maintain_orig(groups);
    if (removed) plan_size = 0;
    // Retry at most once per ~40 ms while stock drains edits or ramps.
    static unsigned last;
    if (!plan_size && bfin::cycles() - last >= 16000000u) {
        last = bfin::cycles();
        if (!fw_load_state && !fw_graph_busy() && !fw_edit_active()) {
            plan_size = building;
            unsigned n = compile(*groups);
            bfin::barrier();
            bfin::irq_guard lock;
            if (plan_size == building) plan_size = n;
        }
    }
    return removed;
}

// Invalidate before publication, ramp initiation or reclamation, never by polling.
extern "C" void insert(void *w);
ZHOOK_ENTRY(fw_insert_wire, insert);
void insert(void *w) { plan_size = 0; fw_insert_wire_orig(w); }

extern "C" void strength(void *w, unsigned value);
ZHOOK_ENTRY(fw_set_strength, strength);
void strength(void *w, unsigned value) { plan_size = 0; fw_set_strength_orig(w, value); }

extern "C" void erase(zjack_t *j);
ZHOOK_ENTRY(fw_jack_delete, erase);
void erase(zjack_t *j) { plan_size = 0; fw_jack_delete_orig(j); }

extern "C" void clear(void (*done)());
ZHOOK_ENTRY(fw_clear_graph, clear);
void clear(void (*done)()) { plan_size = 0; fw_clear_graph_orig(done); }

// fw_disconnect has a parallel load at +8, not the standard ENTRY prologue.
// R0 is the only argument. Stock overwrites R1 and P2 before reading them.
extern char disconnect_entry[];
__asm__(R"(
    .text
    .align 4
    .global _disconnect_entry
_disconnect_entry:
    P1.L = _plan_size; P1.H = _plan_size;
    R1 = 0; [P1] = R1;
    P2.L = _fw_disconnect + 4; P2.H = _fw_disconnect + 4;
    P1.L = _fw_stack_limit; JUMP (P2);
)");
ZHOOK_JUMP(fw_disconnect, disconnect_entry);
