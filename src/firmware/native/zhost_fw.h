/* Included by zoia.h for ZOIB_HOST only. Unsupported firmware API is
 * deliberately not declared here. */
#ifndef ZHOST_FW_H
#define ZHOST_FW_H
#include <string.h>
#include "zhost_mod.h"

extern const char *const fw_str_audio_in;
extern const char *const fw_str_audio_out;
extern const char *const fw_str_option_err;
zjack_t *fw_jack_new(zinst_t *inst, int dir, int type, const char *name, zjack_fmt_fn fmt,
                     zjack_level_fn level, int arg6);
zlist_t *fw_list_append(zlist_t **head, void *item);
int fw_list_count(const zlist_t *head);
void fw_free(void *p);
void fw_jack_free(zjack_t *jack);
/* Native builds do not install device hooks. */
#define ZHOOK_PTR(site, a, b) typedef int zhook_unused_##b
#define ZHOOK_CALL(site, a, b) typedef int zhook_unused_##b
#define ZHOOK_ENTRY(a, b) typedef int zhook_unused_##b
#endif
