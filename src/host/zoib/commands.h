#ifndef ZOIB_CLI_COMMANDS_H
#define ZOIB_CLI_COMMANDS_H
#include "../records.hh"
#include <stddef.h>
#include <stdio.h>

struct invocation;
struct device;

/* --help-all selects the listing without enabling the help command's flags. */
enum class HelpMode { Execute = 0, Help = 1, HelpAll = 2 };

static inline bool has_help(HelpMode mode, HelpMode flag)
{
    return (int)mode & (int)flag;
}

struct option {
    const char *name, *arg, *summary, *fallback, *alias, *env;
    int repeat;
    HelpMode help;
    int lo, hi, scale;
    /* The first choice is the default. */
    const char *(*choice)(size_t index);
    void (*explain)(FILE *, size_t index);
    int (*parse)(struct invocation *, const struct option *, const char *value);
};

/* One required operand unless optional or repeated. A repeated operand is
 * last; repeat is the maximum count. nullptr parse accepts nonempty text.
 * Omitted optional operands call parse with index == argc for defaulting. */
struct operand {
    const char *name, *summary;
    int optional, repeat;
    int (*parse)(struct invocation *, int index);
};

enum class Audience { Regular, Developer, Hidden };
enum class Service { Session, SdCard, LivePatch };
struct command {
    const char *name, *summary, *brief; /* Optional shorter summary for command lists. */
    /* Namespace notes apply to each child. Detail is local to terminal help. */
    const char *notes, *detail, *todo;
    Audience audience;
    const struct option *options;
    const struct operand *operands;
    const struct command *children; /* Local tables terminate with a nullptr name. */
    int (*topic)(int argc, char **argv);
    /* The top-level command owns invocation-local storage and service policy.
     * Reserve extra space per input token for variable-length typed arrays. */
    size_t size, per_token;
    Service service;
    int (*check)(const struct invocation *);
    /* Neither callback for a namespace. Only connected opens a transport. */
    int (*run)(const struct invocation *);
    zoib_result (*connected)(struct device *, const struct invocation *);
};

struct path {
    const struct command *parent; /* nullptr for a one-word command. */
    const struct command *command;
    const struct command *family() const { return parent ? parent : command; }
};

struct invocation {
    struct path path;
    HelpMode help;
    const char *device;
    unsigned channel, attempts, timeout;
    int verbose;
    int argc;
    char **argv; /* Operands only, in command-line order. */
    zoib::storage<std::byte> local; /* Zeroed, private to the selected command family. */

    template<class T> T *args() {
        static_assert(std::is_trivial_v<T> && alignof(T) <= alignof(std::max_align_t));
        return (T *)local.get();
    }
    template<class T> const T *args() const { return (const T *)local.get(); }
};

extern const struct command cmd_zoib, cmd_help;
extern const struct command *const commands[];
const struct command *child_at(const struct command *, size_t index);
static inline int executable(const struct command *c) { return c->run || c->connected; }
int dispatch(int argc, char **argv);
int number(const char *text, int lo, int hi, int *out);
int check_commands(void);
#endif
