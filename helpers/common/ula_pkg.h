#ifndef ULA_PKG_H
#define ULA_PKG_H

#include <stddef.h>
#include <sys/types.h>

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

/* Staging of AI-supplied files (ula-pkg-local, ula-fw-install). */
struct ula_stage_req {
    const char *const *roots; /* NULL-terminated allowed source directories */
    uid_t owner_uid;          /* the source must be owned by this uid ... */
    uid_t alt_owner_uid;      /* ... or by this one, if has_alt_owner */
    int has_alt_owner;
    const char *stage_dir;    /* created 0711 if missing */
    int stage_must_be_root;   /* stage_dir must be owned by root */
    const char *ext;          /* appended to the staged name */
    long long max_bytes;
};

/* Copies src into stage_dir as <sha256><ext> (mode 0644) and returns the
 * SHA-256 in sha and a sanitized source file name in base. src's realpath
 * must lie under one of roots; it is opened O_PATH|O_NOFOLLOW and must be a
 * regular, single-link file owned by owner_uid, 1 byte..max_bytes, before
 * it is opened for reading (via /proc/self/fd), so a FIFO or device is never
 * opened. Returns a ULA exit code: 2 bad source, 4 unsafe stage_dir or no
 * sha256sum, 1 I/O error. */
int ula_stage_copy(const struct ula_stage_req *rq, const char *src, char *staged, size_t staged_sz, char sha[65],
                   char *base, size_t base_sz);

/* Returns 1 if an apt/pacman plan text removes an essential package. */
int ula_pkg_plan_removes_essential(const char *plan_text);

#endif
