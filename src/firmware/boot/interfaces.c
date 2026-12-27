/* Declared providers order the graph. Only published providers satisfy imports. */

#include "install.h"

const struct zoib_provider zoib_builtins[] = {
    {
        .id = { .name = "INSTALL", .version = 4,
                .slots = sizeof zoib_exports.install / sizeof(void (*)(void)) },
        .table = &zoib_exports.install,
    },
    {
        .id = { .name = "SCHED", .version = 1,
                .slots = sizeof zoib_exports.sched / sizeof(void (*)(void)) },
        .table = &zoib_exports.sched,
    },
    {
        .id = { .name = "SDFS", .version = 1,
                .slots = sizeof zoib_exports.fs / sizeof(void (*)(void)) },
        .table = &zoib_exports.fs,
    },
};

#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct zoib_provider) == 16 &&
            __builtin_offsetof(struct zoib_provider, table) == 12, builtin_provider_layout);
#endif

static int same_name(const char a[ZPK_NAME_SIZE], const char b[ZPK_NAME_SIZE])
{
    for (unsigned i = 0; i < ZPK_NAME_SIZE; ++i) {
        if (a[i] != b[i]) {
            return 0;
        }
    }

    return 1;
}

zoib_result zoib_find_builtin(const char name[8], struct zoib_provider *out)
{
    for (unsigned i = 0; i < sizeof zoib_builtins / sizeof zoib_builtins[0]; ++i) {
        if (same_name(name, zoib_builtins[i].id.name)) {
            *out = zoib_builtins[i];
            return ZOIB_OK;
        }
    }
    return ZOIB_ENOENT;
}

static int compatible(const struct zpk_interface *a, const struct zpk_interface *b)
{
    return a->version == b->version && a->slots == b->slots;
}

zoib_result zoib_resolve(struct zgraph_node *nodes, unsigned count, unsigned index)
{
    struct zgraph_node *node = &nodes[index];
    struct zpk_contract pkg;

    zpk_read_contract(zgraph_prefix(node), &pkg);
    node->ndeps = 0;

    for (unsigned i = 0; i < pkg.provides + pkg.requires; ++i) {
        struct zpk_interface id;
        struct zoib_provider builtin;
        unsigned provider = count;
        int abi_matches = 0;

        zpk_interface_at(pkg.interfaces, i, &id);
        zoib_result rv = zoib_find_builtin(id.name, &builtin);
        if (rv == ZOIB_OK) {
            if (i < pkg.provides) {
                return ZOIB_EPROVIDER;
            }
            if (!compatible(&id, &builtin.id)) {
                return ZOIB_EABI;
            }

            continue;
        }
        if (rv != ZOIB_ENOENT) {
            return rv;
        }

        for (unsigned j = 0; j < count; ++j) {
            struct zpk_contract other;

            /* Refused providers still compete if their metadata was valid. */
            if (!nodes[j].back) {
                continue;
            }
            zpk_read_contract(zgraph_prefix(&nodes[j]), &other);
            for (unsigned k = 0; k < other.provides; ++k) {
                struct zpk_interface offer;

                zpk_interface_at(other.interfaces, k, &offer);
                if (!same_name(id.name, offer.name)) {
                    continue;
                }
                /* Reject all competing declarations, irrespective of version. */
                if (provider != count) {
                    return ZOIB_EPROVIDER;
                }

                provider = j;
                abi_matches = compatible(&id, &offer);
            }
        }

        if (i < pkg.provides) {
            continue;
        }
        if (provider == count) {
            return ZOIB_EMISSING;
        }
        if (!abi_matches) {
            return ZOIB_EABI;
        }

        unsigned *edges = zgraph_edges(node);
        unsigned j = 0;

        while (j < node->ndeps && edges[j] != provider) {
            ++j;
        }
        if (j == node->ndeps) {
            edges[node->ndeps++] = provider;
        }
    }

    return ZOIB_OK;
}

zoib_result zoib_bind(const struct zoib_publication *publication, const struct zpk_contract *pkg,
                      void *imports, zoib_initializer *init, const struct zoib_hooks *hooks,
                      const void *previous)
{
    unsigned ninterface = pkg->provides + pkg->requires;
    int has_hooks = hooks && hooks->count;
    struct zoib_provider provider;

    for (unsigned i = 0; i < ninterface; ++i) {
        struct zpk_interface id;

        zpk_interface_at(pkg->interfaces, i, &id);
        zoib_result rv = zoib_find_provider(id.name, &provider);

        if (rv != ZOIB_OK && rv != ZOIB_ENOENT) {
            return rv;
        }
        if (i < pkg->provides) {
            if (rv == ZOIB_OK) {
                return ZOIB_EPROVIDER;
            }
            continue;
        }
        if (rv == ZOIB_ENOENT) {
            return ZOIB_EMISSING;
        }
        if (!compatible(&id, &provider.id)) {
            return ZOIB_EABI;
        }
    }

    if (has_hooks) {
        zoib_result rv = zoib_hooks_check(hooks);
        if (rv != ZOIB_OK) {
            return rv;
        }
    }
    if (pkg->requires && !imports) {
        return ZOIB_EINVAL;
    }

    /* No writes until every binding and early hook guard has passed. The
     * foreground installer keeps providers stable through both passes. Copy
     * pointer representations without aliasing the consumer's typed fields. */
    uint8_t *slot = imports;
    for (unsigned i = pkg->provides; i < ninterface; ++i) {
        struct zpk_interface id;

        zpk_interface_at(pkg->interfaces, i, &id);
        zoib_result rv = zoib_find_provider(id.name, &provider);

        if (rv != ZOIB_OK) {
            return rv == ZOIB_ENOENT ? ZOIB_EMISSING : rv;
        }
        __builtin_memcpy(slot, &provider.table, sizeof provider.table);
        slot += sizeof provider.table;
    }

    if (init) {
        zoib_result rv = init(previous);

        if (rv != ZOIB_OK) {
            return (unsigned)rv <= ZOIB_RESULT_LAST ? rv : ZOIB_EINVAL;
        }
    }

    /* No package code under the mask. Recheck after init; once the first
     * hook is written, runtime publication must be infallible. */
    const struct zpk_platform *ops = &zoib_package_platform;
    uint32_t mask = 0;

    if (has_hooks) {
        mask = ops->irq_save();
        zoib_result rv = zoib_hooks_apply_locked(hooks, ops->sync_code);
        if (rv != ZOIB_OK) {
            ops->irq_restore(mask);
            return rv;
        }
    }

    zoib_publish(publication);
    if (has_hooks) {
        ops->irq_restore(mask);
    }

    return ZOIB_OK;
}

void zoib_package_retire(zoib_retirement *retire)
{
    retire();
}
