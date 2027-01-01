/* Command help, the compact index and the manual share the parser's grammar. */
#include "usage.h"
#include <ctype.h>
#include <string.h>

enum class Layout { Terminal, Markdown };
static constexpr char command_syntax[] = "<command> [options] [<argument>...]";
static constexpr char commands_title[] = "Commands";
static constexpr int DESCRIPTION = 29;

static int argument(FILE *f, const struct operand *a)
{
    return fprintf(f, "%s%s%s%s", a->optional ? "[" : "", a->name,
                   a->repeat ? "..." : "", a->optional ? "]" : "");
}

/* The index omits the common [options] marker, not the command's arguments. */
static int syntax(FILE *f, const struct path &path, bool options)
{
    int width = 0;
    if (path.parent) width += fprintf(f, "%s ", path.parent->name);
    width += fprintf(f, "%s", path.command->name);
    if (options) width += fprintf(f, " [options]");
    for (const struct operand *a = path.command->operands; a && a->name; ++a) {
        fputc(' ', f);
        width += 1 + argument(f, a);
    }
    return width;
}

static void synopsis(FILE *f, Layout layout)
{
    const char *next = layout == Layout::Markdown ? "    " : "   or: ";
    fputs(layout == Layout::Markdown ? "## SYNOPSIS\n\n    " : "usage: ", f);
    fprintf(f, "zoib %s\n%szoib help [<command>]\n%szoib help -a\n", command_syntax, next, next);
}

static void section(FILE *f, Layout layout, const char *title)
{
    if (layout == Layout::Terminal) {
        fprintf(f, "\n%s:\n", title);
        return;
    }
    fputs("\n## ", f);
    for (; *title; ++title) fputc(toupper((unsigned char)*title), f);
    fputc('\n', f);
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

static void summary(FILE *f, Layout layout, const char *text, int indent = DESCRIPTION)
{
    if (layout == Layout::Markdown) {
        markdown(f, text);
        return;
    }
    size_t column = indent;
    while (*text) {
        size_t length = strcspn(text, " ");
        if (column > (size_t)indent) {
            if (column + 1 + length > 80) {
                fprintf(f, "\n%*s", indent, "");
                column = indent;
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

static void end_label(FILE *f, Layout layout, int width)
{
    if (layout == Layout::Markdown) fputs("`: ", f);
    else fprintf(f, "%*s", width < DESCRIPTION ? DESCRIPTION - width : 1, "");
}

static void arguments(FILE *f, Layout layout, const struct command *c)
{
    if (!c->operands || !c->operands->name) return;
    if (layout == Layout::Terminal) section(f, layout, "Arguments");
    else fputc('\n', f);
    for (const struct operand *a = c->operands; a->name; ++a) {
        fputs(layout == Layout::Markdown ? "  * `" : "  ", f);
        end_label(f, layout, 2 + argument(f, a));
        summary(f, layout, a->summary);
        fputc('\n', f);
    }
}

static void option_name(FILE *f, Layout layout, const struct option *o, const char *arg, bool nested)
{
    if (layout == Layout::Markdown) fputs(nested ? "  * `" : "* `", f);
    else fputs(o->alias ? "  " : "      ", f);
    if (o->alias) fprintf(f, "%s, ", o->alias);
    int width = 6 + fprintf(f, "%s", o->name);
    if (arg) width += fprintf(f, " %s", arg);
    end_label(f, layout, width);
}

static void options(FILE *f, Layout layout, const struct command *c)
{
    if (!c->options || !c->options->name) return;
    const bool nested = c != &cmd_zoib && c != &cmd_help;
    if (c == &cmd_zoib) section(f, layout, "Global options");
    else if (c == &cmd_help) section(f, layout, "Help options");
    else if (layout == Layout::Terminal) section(f, layout, "Options");
    if (layout == Layout::Markdown) fputc('\n', f);
    for (const struct option *o = c->options; o->name; ++o) {
        if (o->choice) {
            const char *name;
            for (size_t i = 0; (name = o->choice(i)); ++i) {
                if (layout == Layout::Markdown) option_name(f, layout, o, name, nested);
                else {
                    if (!i) option_name(f, layout, o, o->arg, nested);
                    else fprintf(f, "%*s", DESCRIPTION, "");
                    fprintf(f, "%-10s ", name);
                }
                o->explain(f, i);
                if (!i) fputs(" (default)", f);
                fputc('\n', f);
            }
            continue;
        }
        option_name(f, layout, o, o->arg, nested);
        summary(f, layout, o->summary);
        if (o->scale) fprintf(f, ", %g..%g", (double)o->lo / o->scale, (double)o->hi / o->scale);
        else if (o->hi) fprintf(f, ", %d..%d", o->lo, o->hi);
        if (o->fallback) fprintf(f, " (default: %s)", o->fallback);
        if (o->repeat) fputs(" (repeatable)", f);
        fputc('\n', f);
    }
}

static void row(FILE *f, const struct path &path, bool name_only = false)
{
    const struct command *c = path.command;
    fputs("  ", f);
    int width = 2 + (name_only ? fprintf(f, "%s", c->name) : syntax(f, path, false));
    int indent = name_only ? 12 : 40;
    if (indent < width + 2) indent = width + 2;
    fprintf(f, "%*s", indent - width, "");
    summary(f, Layout::Terminal, c->brief ? c->brief : c->summary, indent);
    fputc('\n', f);
}

static void manual_entry(FILE *f, const struct path &path)
{
    const struct command *c = path.command;
    if (c->children) fprintf(f, "\n### zoib %s\n", c->name);
    fputc('\n', f);
    if (executable(c)) {
        fputs("* `zoib ", f);
        syntax(f, path, true);
        fputs("`: ", f);
    }
    markdown(f, c->summary);
    fputc('\n', f);
    arguments(f, Layout::Markdown, c);
    options(f, Layout::Markdown, c);
    if (c->notes) {
        fputc('\n', f);
        markdown(f, c->notes);
        fputc('\n', f);
    }
    if (c->todo) fprintf(f, "\n<!-- %s -->\n", c->todo);
}

static void children(FILE *f, Layout layout, const struct command *parent)
{
    const struct command *c;
    for (size_t i = 0; (c = child_at(parent, i)); ++i) {
        if (c->audience == Audience::Hidden) continue;
        if (parent == &cmd_zoib) {
            if (c->audience == Audience::Regular) row(f, { nullptr, c }, true);
        } else if (layout == Layout::Markdown) manual_entry(f, { parent, c });
        else row(f, { parent, c });
    }
}

void describe(FILE *f, const struct path &path)
{
    const auto *c = path.command;
    if (c == &cmd_zoib) synopsis(f, Layout::Terminal);
    else {
        fputs("usage: zoib ", f);
        if (executable(c)) syntax(f, path, true);
        if (c->children) {
            if (executable(c)) fputs("\n   or: zoib ", f);
            fprintf(f, "%s %s", c->name, command_syntax);
        }
        fputc('\n', f);
        if (c->summary) fprintf(f, "\n%s\n", c->summary);
    }
    if (child_at(c, 0)) {
        section(f, Layout::Terminal, commands_title);
        children(f, Layout::Terminal, c);
    }
    arguments(f, Layout::Terminal, c);
    options(f, Layout::Terminal, c == &cmd_zoib ? &cmd_help : c);
    if (path.parent && !executable(path.parent) && path.parent->notes) fprintf(f, "\n%s\n", path.parent->notes);
    if (c->notes) fprintf(f, "\n%s\n", c->notes);
    if (c->detail) fprintf(f, "\n%s\n", c->detail);
    options(f, Layout::Terminal, &cmd_zoib);
}

static void catalog_section(FILE *f, Layout layout, Audience audience, const char *title)
{
    bool first = true;
    const struct command *c;
    for (size_t i = 0; (c = child_at(&cmd_zoib, i)); ++i) {
        if (c->audience != audience) continue;
        if (first) section(f, layout, title);
        else if (layout == Layout::Terminal && c->children) fputc('\n', f);
        first = false;
        if (layout == Layout::Markdown) manual_entry(f, { nullptr, c });
        else if (executable(c)) row(f, { nullptr, c });
        children(f, layout, c);
    }
}

static void catalog(FILE *f, Layout layout)
{
    catalog_section(f, layout, Audience::Regular, commands_title);
    catalog_section(f, layout, Audience::Developer, "Developer commands");
}

void command_index(FILE *f)
{
    fputs("See 'zoib help <command>' for details, e.g. 'zoib help pkg load'.\n", f);
    catalog(f, Layout::Terminal);
}

void manual(FILE *f)
{
    synopsis(f, Layout::Markdown);
    options(f, Layout::Markdown, &cmd_help);
    options(f, Layout::Markdown, &cmd_zoib);
    catalog(f, Layout::Markdown);
}
