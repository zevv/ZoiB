#include "device.h"
#include "files.h"
#include "result.h"
#include <limits.h>

static int info(const struct invocation *cmd)
{
    const char *path = cmd->argv[0];
    input_file file;
    if (auto rc = load(path, ZOIB_PKG_FILE_LIMIT, &file)) return exit_code(rc);
    const auto blob = file.view();
    zoib_package_info pkg;
    zoib::records<zoib_pkg_interface> interfaces;
    auto collect = [](void *ctx, const zoib_pkg_interface *id) {
        return static_cast<decltype(interfaces) *>(ctx)->append({id, 1});
    };
    if (auto rc = zoib_pkg_info_with_interfaces(&blob, &pkg, collect, &interfaces)) {
        diagnose(path, rc);
        return exit_code(rc);
    }
    printf("name      %s\nkind      %s\nfile      %u bytes\nRAM       %u bytes\n"
           "CRC32     %08x\nAdler32   %08x\nresident  ",
           pkg.name.text, pkg.kind.text, pkg.size, pkg.image_size, pkg.crc, pkg.checksum);
    for (unsigned byte : pkg.build_id) printf("%02x", byte);
    printf("\nfixups    %u\nhooks     %u\n", pkg.fixups, pkg.hooks);
    for (const auto &id : interfaces.view())
        printf("%-9s %s v%u (%u %s)\n", id.provided ? "provides" : "requires",
               id.name.text, (unsigned)id.version, (unsigned)id.slots, id.slots == 1 ? "slot" : "slots");
    return 0;
}

static zoib_result load_package(struct device *d, const char *path)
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

static zoib_result load_packages(struct device *d, const struct invocation *cmd)
{
    for (int i = 0; i < cmd->argc; ++i) {
        zoib_result rc = load_package(d, cmd->argv[i]);
        if (rc != ZOIB_OK) return rc;
    }
    return ZOIB_OK;
}

static const struct command children[] = {
    {
        .name = "info",
        .summary = "inspect a local .zpk file",
        .operands = (const struct operand[]){
            { .name = "<file>", .summary = "Path to a local .zpk file. No pedal required." }, {0} },
        .run = info,
    },
    {
        .name = "load",
        .summary = "load .zpk files into RAM",
        .notes = "Packages loaded into RAM are lost on reboot. To load them at startup,\n"
                 "copy the .zpk files to /ZOIB on the SD card.",
        .operands = (const struct operand[]){
            { .name = "<file>", .summary = "Local .zpk files in load order, dependencies first.",
              .repeat = INT_MAX }, {0} },
        .connected = load_packages,
    },
    {0}
};

extern const struct command cmd_pkg = {
    .name = "pkg",
    .summary = "ZoiB packages",
    .children = children,
};
