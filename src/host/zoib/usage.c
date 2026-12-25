/* Shared rendering for command help, the complete listing and the manual. */
#include "usage.h"
#include <ctype.h>
#include <string.h>

void synopsis(FILE *f, const struct command *c)
{
    const struct option *o = c->options;
    if (o && o->name) {
        if (o[1].name) fputs(" [<options>]", f);
        else {
            fprintf(f, " [%s", o->name);
            if (o->arg) fprintf(f, " %s", o->arg);
            fputc(']', f);
        }
    }
    if (!executable(c)) fputs(" <command> [<args>]", f);
    for (const struct operand *a = c->operands; a && a->name; ++a) {
        fprintf(f, " %s%s%s%s", a->optional ? "[" : "", a->name,
                a->repeat ? "..." : "", a->optional ? "]" : "");
    }
}

/* Ronn treats bare pipes as table separators, even in a list item. */
static void prose(FILE *f, enum layout layout, const char *text)
{
    for (; *text; ++text) {
        if (layout == MARKDOWN && strchr("|`*[]<>\\", *text)) fputc('\\', f);
        fputc(*text, f);
    }
}

void section(const char *title)
{
    fputs("\n## ", stdout);
    for (; *title; ++title) putchar(toupper((unsigned char)*title));
    putchar('\n');
}

void option_help(FILE *f, const struct command *c, enum layout layout)
{
    const char *bullet = c == &cmd_zoib ? "* `" : "  * `";
    for (const struct option *o = c->options; o && o->name; ++o) {
        if (o == c->options) fputc('\n', f);
        if (o->choice) {
            const char *name;
            for (size_t i = 0; (name = o->choice(i)); ++i) {
                if (layout == MARKDOWN) fprintf(f, "%s%s %s`: ", bullet, o->name, name);
                else fprintf(f, "   %-12s ", name);
                o->explain(f, i);
                if (!i) fputs(" (default)", f);
                fputc('\n', f);
            }
            continue;
        }
        int width = fprintf(f, "%s", layout == MARKDOWN ? bullet : "    ");
        if (o->alias) width += fprintf(f, "%s, ", o->alias);
        width += fprintf(f, "%s", o->name);
        if (o->arg) width += fprintf(f, " %s", o->arg);
        if (layout == MARKDOWN) fputs("`: ", f);
        else fprintf(f, "%*s", width < 25 ? 25 - width : 1, "");
        prose(f, layout, o->summary);
        if (o->scale) fprintf(f, ", %g..%g", (double)o->lo / o->scale, (double)o->hi / o->scale);
        else if (o->hi) fprintf(f, ", %d..%d", o->lo, o->hi);
        if (o->fallback) fprintf(f, " (default: %s)", o->fallback);
        if (o->repeat) fputs(" (repeatable)", f);
        fputc('\n', f);
    }
}

static void command_path(FILE *f, const struct path *path)
{
    fprintf(f, "%s ", cmd_zoib.name);
    if (path->parent) fprintf(f, "%s ", path->parent->name);
    fputs(path->command->name, f);
}

void usage(FILE *f, const struct path *path, enum layout layout)
{
    const struct command *c = path->command;
    fputs(layout == MARKDOWN ? "\n* `" : "usage: ", f);
    command_path(f, path);
    synopsis(f, c);
    if (layout == MARKDOWN) {
        fputc('`', f);
        if (c->summary) {
            fputs(": ", f);
            prose(f, layout, c->summary);
        }
    }
    fputc('\n', f);
}

static void reference(const struct path *path, enum layout layout)
{
    const struct command *c = path->command;
    if (layout == MARKDOWN && c->children) {
        fputs("\n### ", stdout);
        command_path(stdout, path);
        putchar('\n');
    }
    if (executable(c)) usage(stdout, path, layout);
    if (layout == MARKDOWN) {
        option_help(stdout, c, layout);
        if (!executable(c) && c->summary) {
            putchar('\n');
            prose(stdout, layout, c->summary);
            putchar('\n');
        }
        if (c->notes) {
            putchar('\n');
            prose(stdout, layout, c->notes);
            putchar('\n');
        }
        if (c->todo) printf("\n<!-- %s -->\n", c->todo);
    }
    const struct command *sub;
    for (size_t i = 0; (sub = child_at(c, i)); ++i)
        if (sub->audience != HIDDEN) reference(&(struct path){ c, sub }, layout);
}

void all_commands(enum layout layout)
{
    static const char *const titles[] = { [REGULAR] = "Commands", [DEVELOPER] = "Developer commands" };
    for (enum audience audience = REGULAR; audience <= DEVELOPER; ++audience) {
        if (layout == MARKDOWN) section(titles[audience]);
        else printf("%s%s:\n", audience == REGULAR ? "" : "\n", titles[audience]);
        for (const struct command *const *p = commands; *p; ++p)
            if ((*p)->audience == audience) reference(&(struct path){ NULL, *p }, layout);
    }
}
