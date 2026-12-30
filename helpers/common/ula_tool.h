#ifndef ULA_TOOL_H
#define ULA_TOOL_H

#include "ula_sandbox.h"

#include <stddef.h>

/* Runs a stock tool of the distribution (e2fsck, ...) for a Tier C helper:
 * fixed program path, fixed environment, no capability, no network, and
 * Landlock access to the listed paths only. The confinement survives exec. */

#define ULA_TOOL_KEEP 131072 /* bytes of output kept from each end */

struct ula_tool {
    const char *bin;                      /* from ula_tool_find() */
    char *const *argv;
    const struct ula_landlock_rule *rules; /* besides the system's programs and libraries */
    size_t n_rules;                        /* at most ULA_TOOL_MAX_RULES */
    int hold_fd;                           /* the device: stays open in the tool (a lock), is flushed for it; or -1 */
    const char *cwd;                       /* NULL: "/" */
    int timeout_s;
    int must_finish;                       /* 1: never killed, also not when this helper dies */
};
#define ULA_TOOL_MAX_RULES 8

struct ula_tool_result {
    int status;   /* exit status; -1: not started, ended by a signal, or above 125 */
    int running;  /* 1: timeout; the tool was killed, or still runs if must_finish */
    size_t total; /* bytes of output */
    char head[ULA_TOOL_KEEP + 1];
    char tail[ULA_TOOL_KEEP + 1]; /* what follows head, at most its last part */
};

/* Finds name in the system directories. Only a root-owned file that nobody
 * else can write counts. Returns 0 and the path, or -1. */
int ula_tool_find(const char *name, char *out, size_t sz);
int ula_tool_run(const struct ula_tool *t, struct ula_tool_result *r);
/* Prints at most `lines` lines from each end, printable characters only. */
void ula_tool_print(const struct ula_tool_result *r, const char *prefix, int lines);

#endif
