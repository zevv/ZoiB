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

// fw_connections allocates new nodes, but the live cables still belong to stock.
struct connections {
    items<cable> list;
    connections() : list{fw_connections()} {}
    connections(const connections &) = delete;
    connections &operator=(const connections &) = delete;
    ~connections() { fw_free_nodes(&list.head); }
    items<cable>::iterator begin() const { return list.begin(); }
    items<cable>::iterator end() const { return list.end(); }
};
