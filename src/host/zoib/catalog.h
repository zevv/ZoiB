#ifndef ZOIB_CLI_CATALOG_H
#define ZOIB_CLI_CATALOG_H
#include "graph.h"
#include "zoibpatch.h"

void print_layout(const zoibpatch_layout &);

enum class Color {
    Panel, Blue, Green, Red, Yellow, Aqua, Magenta, White, Orange,
    Lime, Surf, Sky, Purple, Pink, Peach, Mango
};
Color class_color(const zoibpatch_type *);
const char *color_name(unsigned color);

int knob_value(const zoibpatch_module *, const zoib_type *, const zoib_parameter *,
               const char *, uint32_t *);
#endif
