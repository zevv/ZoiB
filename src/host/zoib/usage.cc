/* Shared rendering for command help, the complete listing and the manual. */
#include "usage.h"
#include <ctype.h>
#include <string.h>

static void command_path(FILE *f, const struct path &path)
{
    if (path.parent) fprintf(f, "%s ", path.parent->name);
    fputs(path.command->name, f);
}

static void synopsis(FILE *f, const struct command *c)
{
    if (!executable(c)) {
        fputs(" <command> [options] [args]", f);
        return;
    }
    fputs(" [options]", f);
    for (const struct operand *a = c->operands; a && a->name; ++a) {
        fprintf(f, " %s%s%s%s", a->optional ? "[" : "", a->name,
                a->repeat ? "..." : "", a->optional ? "]" : "");
    }
}

/* Ronn treats bare pipes as table separators, even in a list item. */
static void markdown(FILE *f, const char *text)
{
    for (; *text; ++text) {
        if (*text == ' ' && (text[1] == '\n' || !text[1])) continue;
        if (strchr("|`*[]<>\\", *text)) fputc('\\', f);
        fputc(*text, f);
    }
}

void section(const char *title)
{
    fputs("\n## ", stdout);
    for (; *title; ++title) putchar(toupper((unsigned char)*title));
    putchar('\n');
}

constexpr int DESCRIPTION = 29;

static void option_name(FILE *f, Layout layout, const struct option *o, const char *arg, int nested)
{
    if (layout == Layout::Markdown) {
        fputs(nested ? "  * `" : "* `", f);
        if (o->alias) fprintf(f, "%s, ", o->alias);
        fputs(o->name, f);
        if (arg) fprintf(f, " %s", arg);
        fputs("`: ", f);
    } else {
        if (o->alias) fprintf(f, "  %s,  ", o->alias);
        else fputs("       ", f);
        int width = 7 + fprintf(f, "%s", o->name);
        if (arg) width += fprintf(f, "=%s", arg);
        fprintf(f, "%*s", width < DESCRIPTION ? DESCRIPTION - width : 1, "");
    }
}

static void option_summary(FILE *f, Layout layout, const char *text)
{
    if (layout == Layout::Markdown) {
        markdown(f, text);
        return;
    }
    size_t column = DESCRIPTION;
    while (*text) {
        size_t length = strcspn(text, " ");
        if (column > DESCRIPTION) {
            if (column + 1 + length > 80) {
                fprintf(f, "\n%*s", DESCRIPTION, "");
                column = DESCRIPTION;
            } else {
                fputc(' ', f);
                ++column;
            }
        }
        fwrite(text, 1, length, f);
        column += length;
        text += length;
        text += strspn(text, " ");
    }
}

void option_help(FILE *f, const struct path &path, Layout layout)
{
    const struct command *c = path.command;
    if (!c->options || !c->options->name) return;
    fputc('\n', f);
    if (layout == Layout::Terminal) {
        if (c == &cmd_zoib) fprintf(f, "%s:\n", global_title);
        else {
            fputs("Options for the command '", f);
            command_path(f, path);
            fputs("':\n", f);
        }
    }
    for (const struct option *o = c->options; o->name; ++o) {
        if (o->choice) {
            const char *name;
            for (size_t i = 0; (name = o->choice(i)); ++i) {
                if (layout == Layout::Markdown) option_name(f, layout, o, name, 1);
                else {
                    if (!i) option_name(f, layout, o, o->arg, 1);
                    else fprintf(f, "%*s", DESCRIPTION, "");
                    fprintf(f, "%-10s ", name);
                }
                o->explain(f, i);
                if (!i) fputs(" (default)", f);
                fputc('\n', f);
            }
            continue;
        }
        option_name(f, layout, o, o->arg, c != &cmd_zoib && c != &cmd_help);
        option_summary(f, layout, o->summary);
        if (o->scale) fprintf(f, ", %g..%g", (double)o->lo / o->scale, (double)o->hi / o->scale);
        else if (o->hi) fprintf(f, ", %d..%d", o->lo, o->hi);
        if (o->fallback) fprintf(f, " (default: %s)", o->fallback);
        if (o->repeat) fputs(" (repeatable)", f);
        fputc('\n', f);
    }
}

void usage(FILE *f, const struct path &path, Layout layout)
{
    const struct command *c = path.command;
    fprintf(f, "%s%s ", layout == Layout::Markdown ? "\n* `" : "usage: ", cmd_zoib.name);
    command_path(f, path);
    synopsis(f, c);
    if (layout == Layout::Markdown) {
        fputc('`', f);
        if (c->summary) {
            fputs(": ", f);
            markdown(f, c->summary);
        }
    }
    fputc('\n', f);
}

static void reference(const struct path &path, Layout layout)
{
    const struct command *c = path.command;
    if (layout == Layout::Markdown && c->children) {
        fprintf(stdout, "\n### %s ", cmd_zoib.name);
        command_path(stdout, path);
        putchar('\n');
    }
    if (executable(c)) {
        if (layout == Layout::Terminal) putchar('\n');
        usage(stdout, path, layout);
    }
    option_help(stdout, path, layout);
    if (layout == Layout::Markdown) {
        if (!executable(c) && c->summary) {
            putchar('\n');
            markdown(stdout, c->summary);
            putchar('\n');
        }
        if (c->notes) {
            putchar('\n');
            markdown(stdout, c->notes);
            putchar('\n');
        }
        if (c->todo) printf("\n<!-- %s -->\n", c->todo);
    }
    const struct command *sub;
    for (size_t i = 0; (sub = child_at(c, i)); ++i)
        if (sub->audience != Audience::Hidden) reference({ c, sub }, layout);
}

void all_commands(Layout layout)
{
    static constexpr const char *titles[] = {
        [(int)Audience::Regular] = "Commands",
        [(int)Audience::Developer] = "Developer commands",
    };
    for (unsigned i = 0; i < sizeof titles / sizeof *titles; ++i) {
        auto audience = (Audience)i;
        if (layout == Layout::Markdown) section(titles[i]);
        else printf("%s%s:\n", audience == Audience::Regular ? "" : "\n", titles[i]);
        for (const struct command *const *p = commands; *p; ++p)
            if ((*p)->audience == audience) reference({ nullptr, *p }, layout);
    }
}
