#pragma once
#include <span>
#include "catalog.h"
#include "meter.h"
#include "display.h"
#ifdef ZOIB_JACK
#include "capture/capture.h"
#endif

struct editor {
    zoib_patch *patch;
    zoibpatch_model *model;
    const zoibpatch_view *view;
    uint32_t features;
    dsp_meter meter;
    display_watch watch;
    bool busy;
    struct zoib_capture *capture;

    auto modules() const { return std::span(view->modules, view->module_count); }
    auto params() const { return std::span(view->params, view->param_count); }
};

#define INVALID(msg) do { *problem = (msg); return ZOIB_EINVAL; } while (0)
int patch_number(const char *s, uint32_t max, uint32_t *n);
zoib_result audio_command(editor *, int, char **, const char **problem);
void print_parameter(const zoib_parameter *);
void print_snapshot(const editor *);
zoib_result patch_command(editor *, int, char **, const char **problem);
