/* Read all declarations, including pedal-only modules. No DSP or package code. */
#include <cstdio>
#include "zmod.h"
#include "modules.inc"

static void text(const char *s)
{
    putchar('"');
    if (s) for (; *s; ++s) {
        unsigned char c = *s;
        if (c < 32 || c == '"' || c == '\\') printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}

static bool emit(const zmod_spec &m)
{
    if ((unsigned)m.fid > ZMOD_MAX_FID || m.options.count > ZMOD_MAX_OPTS || m.jacks.count > 128) return false;
    bool seen[128]{};
    for (unsigned i = 0; i < m.knobs.count; ++i) {
        auto k = m.knobs.items[i];
        if (k.jack >= m.jacks.count || seen[k.jack] || k.curve >= PatchCurve::Count ||
            k.curve == PatchCurve::Choice || k.curve == PatchCurve::DelayLine) return false;
        const auto &j = m.jacks.items[k.jack];
        if (j.dir != ZJACK_IN || j.type != ZJACK_CV) return false;
        seen[k.jack] = true;
    }
    printf("[%u,%u,%u,", (unsigned)m.fid, (unsigned)m.category, (unsigned)m.group);
    text(m.name); putchar(','); text(m.help);
    printf(",[");
    for (unsigned i = 0; i < m.options.count; ++i) {
        const auto &o = m.options.items[i];
        if (o.def >= o.nvalues || o.nvalues > ZMOD_MAX_VALUES) return false;
        if (i) putchar(',');
        putchar('['); text(o.name); putchar(','); text(o.help);
        printf(",%u,[", o.def);
        for (unsigned j = 0; j < o.nvalues; ++j) {
            if (j) putchar(',');
            text(o.values[j]);
        }
        printf("]]");
    }
    printf("],[");
    for (unsigned i = 0; i < m.jacks.count; ++i) {
        const auto &j = m.jacks.items[i];
        if (j.dir > 1 || j.type > 1 || (!j.mask && j.when) ||
            (j.mask && (j.when >= m.options.count || j.mask >> m.options.items[j.when].nvalues))) return false;
        if (i) putchar(',');
        putchar('['); text(j.name); putchar(','); text(j.help);
        auto k = m.knob(i);
        printf(",%u,%u,%u,%u,%u,%u]", j.dir, j.type, j.when, j.mask, k.initial, (unsigned)k.curve);
    }
    puts("]]");
    return true;
}

int main()
{
    for (auto *m : modules) {
        if (!emit(*m)) {
            fprintf(stderr, "invalid module declaration: FID %u\n", (unsigned)m->fid);
            return 1;
        }
    }
    return fflush(stdout) || ferror(stdout);
}
