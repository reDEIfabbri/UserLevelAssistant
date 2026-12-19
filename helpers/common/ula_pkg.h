#ifndef ULA_PKG_H
#define ULA_PKG_H

#include <stddef.h>

/* Process helpers shared by the Tier C package helpers (ula-pkg-install,
 * ula-pkg-local). */

/* Removes every proxy variable from the environment. */
void ula_drop_proxy_env(void);

/* Runs bin with argv and returns its exit status (-1 on fork/wait error). */
int ula_exec_status(const char *bin, char *const argv[]);

/* Like ula_exec_status, but the child has no proxy variables and runs in a
 * new, empty network namespace (only a down loopback), so package scripts
 * cannot reach the fetch proxy or anything else. Returns 126 if the
 * namespace cannot be created (the caller must refuse to install). */
int ula_exec_offline(const char *bin, char *const argv[]);

/* Runs bin and captures up to buf_sz-1 bytes of stdout (NUL-terminated).
 * If drop_uid is >= 0 (and we are root), the child switches to that
 * uid/gid and drops supplementary groups before exec: used to parse
 * untrusted archives without root. */
int ula_exec_capture(const char *bin, char *const argv[], char *buf, size_t buf_sz, long drop_uid);

/* Returns 1 if an apt/pacman plan text removes an essential package. */
int ula_pkg_plan_removes_essential(const char *plan_text);

#endif
