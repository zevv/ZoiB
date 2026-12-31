#pragma once
#include "../records.hh"
#include <optional>
#include "catalog.h"
#include "meter.h"
#include "display.h"
#ifdef ZOIB_JACK
#include "capture/capture.h"
#endif

using catalogue = zoib::records<zoib_type, TYPE_CODE_LIMIT>;
struct editor {
    zoib_patch *patch;
    zoibpatch_model *model;
    const zoibpatch_view *view;
    uint32_t features;
    dsp_meter meter;
    display_watch watch;
    std::optional<catalogue> types;
    bool busy;
    struct zoib_capture *capture;

    auto modules() const { return std::span(view->modules, view->module_count); }
    auto params() const { return std::span(view->params, view->param_count); }
    const zoibpatch_module *find(uint32_t id) const {
        for (auto &m : modules()) if (m.node.id == id) return &m;
        return nullptr;
    }
    const zoibpatch_module *owner(zoib_port p) const {
        for (auto &m : modules()) if (m.node.page == p.page && m.node.key == p.key) return &m;
        return nullptr;
    }
};

#define INVALID(msg) do { *problem = (msg); return ZOIB_EINVAL; } while (0)
int patch_number(const char *s, uint32_t max, uint32_t *n);
zoib_result audio_command(editor *, int, char **, const char **problem);
void print_parameter(const zoib_parameter *);
void print_snapshot(const editor *);
zoib_result patch_command(editor *, int, char **, const char **problem);
