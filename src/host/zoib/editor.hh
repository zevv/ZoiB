#pragma once
#include "../records.hh"
#include <optional>
#include "catalog.h"
#include "meter.h"
#include "display.h"
#ifdef ZOIB_JACK
#include "capture/capture.h"
#endif

struct topology {
    zoib::records<zoib_node> nodes;
    zoib::records<zoib_jack> jacks;
    uint32_t revision = 0;

    const zoib_node *find(uint32_t id) const {
        for (const auto &node : nodes.view()) if (node.id == id) return &node;
        return nullptr;
    }
    const zoib_node *owner(zoib_port p) const {
        for (const auto &node : nodes.view())
            if (node.page == p.page && node.key == p.key) return &node;
        return nullptr;
    }
};

// Parameters own cable strengths. Do not retain a second copy from GRAPH.
using parameters = zoib::records<zoib_parameter>;
using catalogue = zoib::records<zoib_type, TYPE_CODE_LIMIT>;
struct editor {
    zoib_patch *patch;
    uint32_t features;
    struct zoib_capture *capture;
    zoib_observation observed;
    dsp_meter meter;
    display_watch watch;
    topology graph;
    parameters params;
    std::optional<catalogue> types;
    bool busy, resample;
};

#define INVALID(msg) do { *problem = (msg); return ZOIB_EINVAL; } while (0)
int patch_number(const char *s, uint32_t max, uint32_t *n);
zoib_result audio_command(editor *, int, char **, const char **problem);
zoib_result patch_command(editor *, int, char **, const char **problem);
void print_parameter(const zoib_parameter *);
void print_snapshot(const editor *);
