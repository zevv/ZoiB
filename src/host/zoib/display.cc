#include "display.h"
#include <stdio.h>

static zoib_result print_text(void *context, const struct zoib_text *item)
{
    static constexpr const char *roles[] = {
        [ZOIB_TEXT_ROLE_TITLE] = "title", [ZOIB_TEXT_ROLE_LABEL] = "label",
        [ZOIB_TEXT_ROLE_VALUE] = "value", [ZOIB_TEXT_ROLE_ITEM] = "item",
        [ZOIB_TEXT_ROLE_SELECTED] = "selected", [ZOIB_TEXT_ROLE_MESSAGE] = "message"
    };
    int *printed = (int *)context;
    *printed = 1;
    printf(" %s \"", roles[item->role]);
    for (const char *p = item->text; *p; ++p) {
        unsigned c = (unsigned char)*p;
        if (c < 32 || c >= 127) printf("\\x%02x", c);
        else {
            if (c == '"' || c == '\\') putchar('\\');
            putchar(c);
        }
    }
    return putchar('"') == EOF ? ZOIB_EIO : ZOIB_OK;
}

zoib_result display_print(zoib_display *d)
{
    int printed = 0;
    printf("display");
    zoib_result rc = zoib_display_text(d, print_text, &printed);
    if (rc == ZOIB_ESTALE) printf(" unsynced");
    else if (rc == ZOIB_ENOTSUP) printf(" unknown");
    else if (rc != ZOIB_OK) return rc;
    else if (!printed) printf(" blank");
    return puts("") < 0 || ferror(stdout) ? ZOIB_EIO : ZOIB_OK;
}

/* The editor retries overruns, but a broken observer must never block edits. */
zoib_result display_poll(struct display_watch *w)
{
    if (!w->display) return ZOIB_OK;
    int changed;
    zoib_result rc = zoib_display_poll(w->display, &changed);
    if (rc == ZOIB_EBUSY) return ZOIB_OK;
    if (rc == ZOIB_OK) {
        w->active = 1;
        return changed ? display_print(w->display) : ZOIB_OK;
    }
    zoib_display_destroy(w->display);
    w->display = nullptr;
    if (!w->active && (rc == ZOIB_ENOSERVICE || rc == ZOIB_ENOTSUP)) return ZOIB_OK;
    return rc;
}
