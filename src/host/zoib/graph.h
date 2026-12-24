#ifndef ZOIB_CLI_GRAPH_H
#define ZOIB_CLI_GRAPH_H
#include "meter.h"
#include "display.h"

enum { TYPE_CODE_LIMIT = 2 * ZOIB_CUSTOM_TYPE };

struct topology {
    struct zoib_node *nodes;
    struct zoib_jack *jacks;
    size_t count, ports;
    uint32_t revision;
};

/* The parameter list also owns cable strengths. Never cache a second copy. */
struct parameters {
    struct zoib_parameter *items;
    size_t count, capacity;
};

struct editor {
    zoib_patch *patch;
    uint32_t features;
    struct zoib_capture *capture;
    struct zoib_observation observed;
    struct dsp_meter meter;
    struct display_watch display;
    struct topology graph;
    struct parameters params;
    struct zoib_type *types;
    size_t type_count;
    int types_ready, busy, resample;
};

#define INVALID(msg) do { *problem = (msg); return ZOIB_EINVAL; } while (0)
int patch_number(const char *s, uint32_t max, uint32_t *n);
zoib_result audio_command(struct editor *, int, char **, const char **problem);
struct patch_verb { const char *name, *args, *text; };
void patch_help(void);
void patch_commands(int details);
const struct patch_verb *patch_verb(const char *name);
const char *patch_topic(const char *name);
zoib_result patch_guide(const struct editor *, int, char **, const char **problem);
zoib_result patch_session(zoib_patch *patch, zoib_session *session);
zoib_result patch_command(struct editor *, int, char **, const char **problem);
void print_parameter(const struct zoib_parameter *);
void print_label(const char *);
void print_snapshot(const struct editor *);
#endif
