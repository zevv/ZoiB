#include "device.h"
#include "files.h"
#include "result.h"
#include <limits.h>
#include <stdlib.h>

static zoib_result install(struct device *d, const char *path)
{
    input_file file;
    zoib_result rc = load(path, ZOIB_PKG_FILE_LIMIT, &file);
    if (rc != ZOIB_OK) {
        d->where = nullptr;
        return rc;
    }
    d->where = path;
    struct zoib_install_item item;
    const auto blob = file.view();
    rc = zoib_pkg_install(d->session, &blob, &item);
    if (rc != ZOIB_OK) return rc;
    const char *action;
    switch (item.action) {
    case ZOIB_UNCHANGED: action = "already active"; break;
    case ZOIB_LOADED: action = "loaded"; break;
    case ZOIB_REPLACED: action = "replaced"; break;
    default: return ZOIB_EBADMSG;
    }
    const struct zoib_live_package *p = &item.package;
    if (printf("%s: %s at %08x, %u bytes\n", p->name.text, action, p->base, p->size) < 0) {
        return ZOIB_EIO;
    }
    return flush_output();
}

static zoib_result run(struct device *d, const struct invocation *cmd)
{
    for (int i = 0; i < cmd->argc; ++i) {
        zoib_result rc = install(d, cmd->argv[i]);
        if (rc != ZOIB_OK) return rc;
    }
    return ZOIB_OK;
}

extern const struct command cmd_install = {
    .name = "install",
    .summary = "install a .zpk file into RAM",
    .notes = "ZPKs are the apps of the ZoiB system; these can be put on your ZoiA \n"
	     "either by placing them on SD card in the \\zoib directory, or by using\n"
	     "the `zoib install` command. Note that installing this way only copies\n"
	     "the files on your device until the next reboot. For a permanent install\n"
	     "copy the files on SD instead.",
    .operands = (const struct operand[]){ { .name = "<file>", .repeat = INT_MAX }, {0} },
    .connected = run,
};
