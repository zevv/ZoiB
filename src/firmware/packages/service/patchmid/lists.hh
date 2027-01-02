#pragma once
#include "live.h"

// A borrowed stock list. Null jack slots are significant and must be visited.
template<class T>
struct items {
    zlist_t *head;
    struct iterator {
        zlist_t *node;
        T *operator*() const { return (T *)node->item; }
        void operator++() { node = node->next; }
        bool operator!=(iterator other) const { return node != other.node; }
    };
    iterator begin() const { return {head}; }
    iterator end() const { return {nullptr}; }
};

// The live cables, walked in place: destinations, then the sources of each.
// Stock fw_connections (2d3d4) masks interrupts while it allocates a node for
// each cable; that delays the audio ISR. Stock walks the same lists unmasked
// in the main loop (2d568). Do not keep an iterator across a graph tick.
struct connections {
    struct group {
        void *dest;
        zlist_t *sources; /* +4 */
    };
    struct iterator {
        zlist_t *dest, *wire;
        void settle() {
            while (dest && !wire) {
                dest = dest->next;
                wire = dest ? ((group *)dest->item)->sources : nullptr;
            }
        }
        cable *operator*() const { return (cable *)wire->item; }
        void operator++() { wire = wire->next; settle(); }
        bool operator!=(iterator other) const { return wire != other.wire; }
    };
    iterator begin() const {
        zlist_t *dest = fw_cable_groups ? *fw_cable_groups : nullptr;
        iterator i{dest, dest ? ((group *)dest->item)->sources : nullptr};
        i.settle();
        return i;
    }
    iterator end() const { return {nullptr, nullptr}; }
};
