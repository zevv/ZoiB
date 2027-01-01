#include "device.h"
#include "display.h"
#include <string.h>
#include <strings.h>

constexpr int MAX_KEYS = 48;
struct panel_args {
    const struct display_format *format;
    uint8_t keys[MAX_KEYS];
    int detents;
    enum zoib_bypass bypass;
};

static const char *choice(size_t i)
{
    return display_formats[i].name;
}

static void explain(FILE *f, size_t i)
{
    unsigned fps = display_formats[i].fps;
    if (fps) fprintf(f, "stream, %u fps", fps);
    else fputs("snapshot", f);
}

static int format(struct invocation *cmd, const struct option *o, const char *value)
{
    (void)o;
    auto *args = cmd->args<panel_args>();
    args->format = display_format(value);
    return args->format != nullptr;
}

static const struct option display_options[] = {
    { .name = "--format", .arg = "<fmt>",
      .alias = "-f", .choice = choice, .explain = explain, .parse = format },
    {0}
};

/* The display is optional in a state report, required for explicit output. */
static zoib_result show_display(zoib_session *s, const struct display_format *format)
{
    zoib_display *d;
    zoib_result rc = zoib_display_create(s, &d);
    if (rc != ZOIB_OK) return rc;
    if (format) {
        rc = display_render(d, format);
    } else {
        int changed;
        rc = zoib_display_poll(d, &changed);
        if (rc == ZOIB_ENOSERVICE || rc == ZOIB_ENOTSUP) rc = ZOIB_OK;
        else if (rc == ZOIB_OK) rc = display_print(d);
    }
    zoib_display_destroy(d);
    return rc;
}

static zoib_result display(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return show_display(d->session, args->format);
}

static zoib_result state(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    struct zoib_panel_state state;
    zoib_result rc = zoib_panel_snapshot(d->session, &state);
    if (rc != ZOIB_OK) return rc;
    if (printf("firmware %s, LED mode %u, handlers", state.version.text, state.mode) < 0) return ZOIB_EIO;
    for (size_t i = 0; i < sizeof state.handlers / sizeof *state.handlers; ++i) {
        if (printf(" %08x", state.handlers[i]) < 0) return ZOIB_EIO;
    }
    for (size_t i = 0; i < sizeof state.leds / sizeof *state.leds; ++i) {
        if (printf("%c%02x:%02x", i % 8 ? ' ' : '\n', state.leds[i].code, state.leds[i].level) < 0) return ZOIB_EIO;
    }
    if (puts("") < 0) return ZOIB_EIO;
    return show_display(d->session, nullptr);
}

static const char key_notes[] =
    "keys: 0..39, shift, back, page-left, page-right, encoder-push,\n"
    "      stomp-left, stomp-middle, stomp-right\n"
    "gestures: unacknowledged MIDI CC; shift precedes other keys";

static int key_code(const char *text, uint8_t *out)
{
    static const struct { const char *name; uint8_t key; } names[] = {
        {"page-left", 40}, {"page-right", 41}, {"back", 42}, {"shift", 43},
        {"encoder-push", 127}, {"encoder", 127}, {"push", 127},
        {"stomp-left", 126}, {"stomp-middle", 125}, {"stomp-right", 124}
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        if (!strcasecmp(text, names[i].name)) {
            *out = names[i].key;
            return 1;
        }
    }
    int n;
    if (!number(text, 0, 39, &n)) return 0;
    *out = (uint8_t)n;
    return 1;
}

static int key(struct invocation *cmd, int i)
{
    auto *args = cmd->args<panel_args>();
    return key_code(cmd->argv[i], &args->keys[i]) && !memchr(args->keys, args->keys[i], i);
}

static int stomp(struct invocation *cmd, int i)
{
    auto *args = cmd->args<panel_args>();
    char name[16];
    int length = snprintf(name, sizeof name, "stomp-%s", cmd->argv[i]);
    return length > 0 && (size_t)length < sizeof name && key_code(name, args->keys);
}

static int detents(struct invocation *cmd, int i)
{
    auto *args = cmd->args<panel_args>();
    return number(cmd->argv[i], -64, 63, &args->detents);
}

static int mode(struct invocation *cmd, int index)
{
    auto *args = cmd->args<panel_args>();
    static const char *const modes[] = {
        "bypass", "engage", "toggle"
    };
    for (size_t i = 0; i < sizeof modes / sizeof *modes; ++i) {
        if (!strcmp(cmd->argv[index], modes[i])) {
            args->bypass = (zoib_bypass)i;
            return 1;
        }
    }
    return 0;
}

static zoib_result press(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return zoib_panel_press(d->session, cmd->channel, args->keys, cmd->argc);
}

static zoib_result down(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return zoib_panel_key(d->session, cmd->channel, args->keys[0], 1);
}

static zoib_result up(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return zoib_panel_key(d->session, cmd->channel, args->keys[0], 0);
}

static zoib_result turn(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return zoib_panel_turn(d->session, cmd->channel, args->detents);
}

static zoib_result bypass(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<panel_args>();
    return zoib_panel_bypass(d->session, cmd->channel, args->bypass);
}

static const struct operand one_key[] = {
    { .name = "<key>", .summary = "Grid key (0..39) or named control such as shift.", .parse = key }, {0}
};
static const struct command children[] = {
    {
        .name = "display",
        .summary = "show or stream the pedal display",
        .todo = "TODO: display requirements, output and player example",
        .options = display_options,
        .connected = display,
    },
    {
        .name = "state",
        .summary = "show LEDs and handlers (requires panel.zpk)",
        .brief = "show LEDs and handlers (panel.zpk)",
        .connected = state,
    },
    {
        .name = "press",
        .summary = "press keys and release in reverse order",
        .notes = key_notes,
        .operands = (const struct operand[]){
            { .name = "<key>", .summary = "Distinct grid keys (0..39) or named controls.",
              .repeat = MAX_KEYS, .parse = key }, {0} },
        .connected = press,
    },
    {
        .name = "down",
        .summary = "hold a key until 'panel up'",
        .detail = key_notes,
        .operands = one_key,
        .connected = down,
    },
    {
        .name = "up",
        .summary = "release a key",
        .detail = key_notes,
        .operands = one_key,
        .connected = up,
    },
    {
        .name = "turn",
        .summary = "turn the encoder (-64..63)",
        .operands = (const struct operand[]){
            { .name = "<detents>", .summary = "Encoder steps. Negative turns counterclockwise.",
              .parse = detents }, {0} },
        .connected = turn,
    },
    {
        .name = "stomp",
        .summary = "press and release a footswitch",
        .operands = (const struct operand[]){
            { .name = "left|middle|right", .summary = "Choose one footswitch by position.", .parse = stomp }, {0} },
        .connected = press,
    },
    {
        .name = "bypass",
        .summary = "set or toggle bypass",
        .operands = (const struct operand[]){
            { .name = "engage|bypass|toggle", .summary = "Turn the effect on, off, or reverse its state.",
              .parse = mode }, {0} },
        .connected = bypass,
    },
    {0}
};

extern const struct command cmd_panel = {
    .name = "panel",
    .summary = "front panel",
    .detail = key_notes,
    .children = children,
    .size = sizeof(struct panel_args),
};
