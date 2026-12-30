#define _POSIX_C_SOURCE 200809L
#include "asset.h"
#include "zname.h"
#include "result.h"
#include "files.h"
#include "platform.h"
#include <stdlib.h>
#include <string.h>

int asset_filename(enum zoib_asset asset, const char *example, struct invocation *cmd, int index)
{
    const struct zoib_asset_kind *kind = zoib_asset_kind(asset);
    const char *name = local_name(cmd->argv[index]);
    char suffix[8];
    unsigned n = zname_length(name);
    snprintf(suffix, sizeof suffix, ".%s", kind->extension);
    /* The pedal lists and reads the name (zname.h). zname_ok refuses a
     * leading dot, so the stem before the suffix is not empty. */
    if (!zname_ok(name, n) || !zname_suffix(name, n, suffix)) {
        fprintf(stderr, "%s: expected a filename such as %s, at most 63 ASCII characters\n", kind->name, example);
        return 0;
    }
    return 1;
}

/* Print each log line after the first skip lines, with an optional prefix. */
static void lines(FILE *f, const char *log, unsigned skip, const char *prefix)
{
    for (unsigned n = 0; *log; ++n) {
        size_t length = strcspn(log, "\n");
        if (n >= skip) fprintf(f, "%s%s%.*s\n", prefix ? prefix : "", prefix ? ": " : "",
                               (int)length, log);
        log += length + (log[length] == '\n');
    }
}

int asset_compile(enum zoib_asset asset, const struct invocation *cmd)
{
    const struct zoib_asset_kind *kind = zoib_asset_kind(asset);
    const char *input = cmd->argv[0], *output = cmd->argv[1];
    input_file file;
    zoib_result rc = load(input, kind->input_limit, &file);
    if (rc != ZOIB_OK) return exit_code(rc);
    const auto src = file.view();
    std::unique_ptr<zoib_compiled, decltype(&zoib_compiled_free)> r(
        zoib_compile(asset, &src, nullptr, 0), zoib_compiled_free);
    rc = r ? r->status : ZOIB_ENOMEM;
    if (rc == ZOIB_OK) rc = save(output, r->output.bytes, r->output.size, 1);
    else if (r && r->errors) lines(stderr, r->log, 0, kind->name);
    else diagnose(input, rc);
    if (rc == ZOIB_OK) {
        printf("%s: %zu bytes, %.*s\n", output, r->output.size, (int)strcspn(r->log, "\n"), r->log);
        lines(stderr, r->log, 1, nullptr);
    }
    return exit_code(rc);
}
