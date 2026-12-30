#ifndef ZOIB_CLI_CATALOG_H
#define ZOIB_CLI_CATALOG_H
#include "graph.h"

struct option_spec {
    const char *name;
    unsigned initial, count;
    const char *const *labels;
};

struct port_spec {
    const char *name;
    unsigned index, input, audio, knob;
    uint64_t when[ZOIB_OPTIONS]; /* zero: independent; otherwise allowed option values */
};

struct module_spec {
    const char *name;
    unsigned count;
    struct option_spec options[ZOIB_OPTIONS];
    const struct port_spec *ports;
    const char *help; /* native modules only */
};

const struct module_spec *known_spec(unsigned code);

/* The live catalogue decides what exists. Only enrich matching descriptors. */
const struct module_spec *module_spec(const struct zoib_type *);
unsigned preview(const struct module_spec *, const struct zoib_edit *, int print);

enum class Color {
    Panel, Blue, Green, Red, Yellow, Aqua, Magenta, White, Orange,
    Lime, Surf, Sky, Purple, Pink, Peach, Mango
};
Color class_color(const struct zoib_type *);
const char *color_name(unsigned color);

int knob_value(const struct zoib_node *, const struct zoib_type *, const struct zoib_parameter *,
               const char *, uint32_t *);
#endif
