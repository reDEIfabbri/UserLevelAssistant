/* ula-kmod: load, unload or reload one installed kernel module.
 *
 * Tier C (0700 root:root): started by ula-tierc-broker for ulad only, and the
 * operator approves every call. CAP_SYS_MODULE is the only capability left.
 *
 *   ula-kmod load|unload|reload [--dry-run] <module> [param[=value] ...]
 *
 * - Module files come from /lib/modules/<running kernel> through modules.dep:
 *   every directory and the file must be root:root, not writable by others,
 *   and no symlink is followed.
 * - The kernel's own checks (signature, version) are never switched off, and a
 *   module in use is never removed by force: seccomp refuses those flags.
 * - What modprobe would add (options in modprobe.d and on the kernel command
 *   line) is added here too; a module that the administrator replaced with an
 *   "install" line is refused.
 * - A module is not unloaded while a disk, keyboard, mouse or power button
 *   hangs from a device it drives, whatever its use count says.
 * - reload opens every file it will need before it unloads anything, puts the
 *   driver back without the new parameters if they are refused, and is not
 *   interrupted when its caller goes away.
 */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#define COMPRESSED_FILE 4 /* MODULE_INIT_COMPRESSED_FILE, Linux 5.17 */
#define NAME_LEN 65
#define MAX_MODS 64
#define MAX_PARAMS 16
#define PARAMS_LEN 4096
#define MAX_WALK 50000

/* Replaced by tests/c/kmod.c, which includes this file. */
static const char *sys_root = "";
static uid_t trusted_uid = 0;
static gid_t trusted_gid = 0;
static long sys_finit(int fd, const char *params, int flags) { return syscall(SYS_finit_module, fd, params, flags); }
static long sys_delete(const char *name) { return syscall(SYS_delete_module, name, O_NONBLOCK); }
static long (*do_finit)(int, const char *, int) = sys_finit;
static long (*do_delete)(const char *) = sys_delete;

struct module {
    char name[NAME_LEN]; /* with '_', as the kernel writes it */
    char file[512];      /* relative to /lib/modules/<release> */
    int  fd, flags;
    char params[PARAMS_LEN]; /* from the system's configuration */
};

static char release_dir[PATH_MAX];
static struct module plan_load[MAX_MODS]; /* missing dependencies, then the module */
static size_t n_load;
static struct module plan_unload[MAX_MODS]; /* in the order of removal */
static size_t n_unload;
static char notes[8192];

static __attribute__((format(printf, 1, 2))) void note(const char *fmt, ...) {
    size_t len = strlen(notes);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(notes + len, sizeof(notes) - len, fmt, ap);
    va_end(ap);
}

static __attribute__((format(printf, 2, 3))) int refuse(int rc, const char *fmt, ...) {
    va_list ap;
    if (rc == ULA_EXIT_POLICY) fputs("SECURITY_DENY: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    return rc;
}

/* ---- names and parameters ---- */

static int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n >= NAME_LEN || s[0] == '-') return 0;
    for (; *s; s++)
        if (!isascii((unsigned char)*s) || (!isalnum((unsigned char)*s) && *s != '_' && *s != '-')) return 0;
    return 1;
}

/* [A-Za-z0-9_=-]{1,64}: no spaces, quotes, commas or paths. */
static int valid_param(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n > 64 || (!isalnum((unsigned char)s[0]) && s[0] != '_')) return 0;
    for (; *s; s++)
        if (!isascii((unsigned char)*s) || (!isalnum((unsigned char)*s) && !strchr("_=-", *s))) return 0;
    return 1;
}

/* The kernel treats '-' and '_' in names as the same character. */
static void canon(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && i + 1 < NAME_LEN && src[i]; i++) dst[i] = src[i] == '-' ? '_' : src[i];
    dst[i] = '\0';
}

static int same_name(const char *s, size_t n, const char *name) {
    if (n >= NAME_LEN) return 0;
    char c[NAME_LEN];
    canon(c, s, n);
    return strcmp(c, name) == 0;
}

/* "kernel/net/wireless/cfg80211.ko.xz" -> "cfg80211" */
static void name_of_file(const char *file, size_t len, char *name) {
    const char *base = file;
    for (size_t i = 0; i < len; i++)
        if (file[i] == '/') base = file + i + 1;
    size_t n = 0, max = len - (size_t)(base - file);
    while (n < max && base[n] != '.') n++;
    canon(name, base, n);
}

/* ---- files ---- */

static void sys_path(char *out, size_t n, const char *path) { snprintf(out, n, "%s%s", sys_root, path); }

static FILE *open_sys(const char *path) {
    char p[2 * PATH_MAX];
    sys_path(p, sizeof(p), path);
    return fopen(p, "re");
}

static int read_line(const char *path, char *buf, size_t n) {
    buf[0] = '\0';
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    if (!fgets(buf, (int)n, f)) buf[0] = '\0';
    fclose(f);
    buf[strcspn(buf, "\n")] = '\0';
    return 0;
}

static int trusted(int fd, int want_dir) {
    struct stat st;
    return fstat(fd, &st) == 0 && (want_dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) &&
           st.st_uid == trusted_uid && st.st_gid == trusted_gid && (st.st_mode & 0022) == 0;
}

/* Open a file below /lib/modules/<release>, one component at a time.
 * -1: errno says why; EPERM means that something on the way is not trusted. */
static int open_module_file(const char *rel) {
    char part[256];
    int dir = open(release_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0) return -1;
    if (rel[0] == '/' || rel[0] == '\0') { close(dir); errno = EPERM; return -1; }
    for (;;) {
        size_t n = strcspn(rel, "/");
        int last = rel[n] == '\0', fd = -1;
        if (!trusted(dir, 1) || n == 0 || n >= sizeof(part)) { close(dir); errno = EPERM; return -1; }
        memcpy(part, rel, n);
        part[n] = '\0';
        if (strcmp(part, "..") == 0 || strcmp(part, ".") == 0) { close(dir); errno = EPERM; return -1; }
        fd = openat(dir, part, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (last ? 0 : O_DIRECTORY));
        int e = errno;
        close(dir);
        if (fd < 0) { errno = e == ELOOP || e == ENOTDIR ? EPERM : e; return -1; }
        if (last) {
            if (trusted(fd, 0)) return fd;
            close(fd);
            errno = EPERM;
            return -1;
        }
        dir = fd;
        rel += n + 1;
    }
}

/* ---- modprobe configuration ---- */

static int add_params(char *dst, const char *s, size_t n) {
    size_t len = strlen(dst);
    if (n == 0) return 0;
    if (len + n + 2 > PARAMS_LEN) return -1;
    if (len) dst[len++] = ' ';
    memcpy(dst + len, s, n);
    dst[len + n] = '\0';
    return 0;
}

static const char *const conf_dirs[] = {"/etc/modprobe.d", "/run/modprobe.d", "/usr/local/lib/modprobe.d",
                                        "/usr/lib/modprobe.d", "/lib/modprobe.d"};
#define N_CONF (sizeof(conf_dirs) / sizeof(conf_dirs[0]))
struct conf { char name[256]; size_t dir; };

static int conf_cmp(const void *a, const void *b) {
    return strcmp(((const struct conf *)a)->name, ((const struct conf *)b)->name);
}

static int conf_line(char *line, const char *file, struct module *m) {
    char *save = NULL, *verb = strtok_r(line, " \t", &save), *name = verb ? strtok_r(NULL, " \t", &save) : NULL;
    if (!name || verb[0] == '#' || !same_name(name, strlen(name), m->name)) return ULA_EXIT_OK;
    if (strcmp(verb, "install") == 0)
        return refuse(ULA_EXIT_POLICY, "%s replaces the loading of %s with a command (\"install\"): "
                      "the administrator turned this module off or handles it specially", file, m->name);
    if (strcmp(verb, "blacklist") == 0) note("NOTE %s is blacklisted in %s\n", m->name, file);
    if (strcmp(verb, "options") == 0 && save) {
        save += strspn(save, " \t");
        size_t n = strlen(save);
        while (n && isspace((unsigned char)save[n - 1])) n--;
        if (add_params(m->params, save, n) != 0) return refuse(ULA_EXIT_ERR, "KMOD_ERR: too many options for %s", m->name);
        if (n) note("NOTE %s also gets the options in %s\n", m->name, file);
    }
    return ULA_EXIT_OK;
}

/* Options, blacklist and install lines for one module, in modprobe's order. */
static int read_config(struct module *m) {
    static struct conf conf[512];
    size_t n = 0;
    for (size_t d = 0; d < N_CONF; d++) {
        char dir[PATH_MAX];
        sys_path(dir, sizeof(dir), conf_dirs[d]);
        DIR *dp = opendir(dir);
        if (!dp) {
            if (errno == ENOENT) continue;
            return refuse(ULA_EXIT_ERR, "KMOD_ERR: cannot read %s: %s", conf_dirs[d], strerror(errno));
        }
        for (struct dirent *e; (e = readdir(dp));) {
            size_t len = strlen(e->d_name), i = 0;
            if (len < 6 || strcmp(e->d_name + len - 5, ".conf") != 0) continue;
            while (i < n && strcmp(conf[i].name, e->d_name) != 0) i++;
            if (i < n) continue; /* an earlier directory wins */
            if (n == sizeof(conf) / sizeof(conf[0])) {
                closedir(dp);
                return refuse(ULA_EXIT_ERR, "KMOD_ERR: too many files in modprobe.d");
            }
            snprintf(conf[n].name, sizeof(conf[n].name), "%s", e->d_name);
            conf[n++].dir = d;
        }
        closedir(dp);
    }
    qsort(conf, n, sizeof(conf[0]), conf_cmp);

    int rc = ULA_EXIT_OK;
    for (size_t i = 0; i < n && rc == ULA_EXIT_OK; i++) {
        char shown[512], path[PATH_MAX], target[16];
        snprintf(shown, sizeof(shown), "%.200s/%.255s", conf_dirs[conf[i].dir], conf[i].name);
        sys_path(path, sizeof(path), shown);
        ssize_t tl = readlink(path, target, sizeof(target));
        if (tl == 9 && memcmp(target, "/dev/null", 9) == 0) continue; /* masked */
        int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0 || !trusted(fd, 0)) {
            if (fd >= 0) close(fd);
            return refuse(ULA_EXIT_POLICY, "%s cannot be read or is not owned by root alone; "
                          "it may say how this module must be loaded", shown);
        }
        FILE *f = fdopen(fd, "r");
        if (!f) { close(fd); return refuse(ULA_EXIT_ERR, "KMOD_ERR: %s", strerror(errno)); }
        char *line = NULL, *full = NULL;
        size_t cap = 0, flen = 0;
        ssize_t len;
        while (rc == ULA_EXIT_OK && (len = getline(&line, &cap, f)) >= 0) {
            while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
            int more = len > 0 && line[len - 1] == '\\';
            if (more) line[--len] = ' ';
            char *g = realloc(full, flen + (size_t)len + 2);
            if (!g) { rc = refuse(ULA_EXIT_ERR, "KMOD_ERR: out of memory"); break; }
            full = g;
            memcpy(full + flen, line, (size_t)len);
            flen += (size_t)len + (more ? 1 : 0);
            if (more) full[flen - 1] = ' ';
            full[flen] = '\0';
            if (more) continue;
            rc = conf_line(full, shown, m);
            flen = 0;
        }
        if (rc == ULA_EXIT_OK && flen) rc = conf_line(full, shown, m);
        free(line);
        free(full);
        fclose(f);
    }
    return rc;
}

/* "module.param=value" on the kernel command line. */
static int read_cmdline(struct module *m) {
    char buf[8192];
    FILE *f = open_sys("/proc/cmdline");
    if (!f) return refuse(ULA_EXIT_ERR, "KMOD_ERR: cannot read /proc/cmdline: %s", strerror(errno));
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    int noted = 0;
    for (char *p = buf; *p;) {
        while (isspace((unsigned char)*p)) p++;
        char *start = p;
        for (int quoted = 0; *p && (quoted || !isspace((unsigned char)*p)); p++)
            if (*p == '"') quoted = !quoted;
        size_t len = (size_t)(p - start), key = strcspn(start, ".= \t\n\"");
        if (key >= len || start[key] != '.' || !same_name(start, key, m->name)) continue;
        if (add_params(m->params, start + key + 1, len - key - 1) != 0)
            return refuse(ULA_EXIT_ERR, "KMOD_ERR: too many options for %s", m->name);
        if (!noted++) note("NOTE %s also gets its parameters from the kernel command line\n", m->name);
    }
    return ULA_EXIT_OK;
}

/* ---- what is loaded ---- */

struct loaded { char name[NAME_LEN]; long users; char holders[4096]; int permanent, live; };

/* 1: loaded, 0: not loaded, -1: /proc/modules cannot be read. */
static int find_loaded(const char *name, struct loaded *out) {
    FILE *f = open_sys("/proc/modules");
    if (!f) return -1;
    char *line = NULL;
    size_t cap = 0;
    int found = 0;
    while (!found && getline(&line, &cap, f) > 0) {
        char *save = NULL, *n = strtok_r(line, " \n", &save);
        if (!n || strcmp(n, name) != 0) continue;
        (void)strtok_r(NULL, " \n", &save);
        char *users = strtok_r(NULL, " \n", &save), *holders = strtok_r(NULL, " \n", &save), *state = strtok_r(NULL, " \n", &save);
        if (!users || !holders || !state) break;
        found = 1;
        if (!out) break;
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "%s", name);
        out->users = isdigit((unsigned char)users[0]) ? strtol(users, NULL, 10) : -1;
        out->live = strcmp(state, "Live") == 0;
        char *s2 = NULL;
        for (char *h = strtok_r(holders, ",", &s2); h; h = strtok_r(NULL, ",", &s2)) {
            if (strcmp(h, "-") == 0) continue;
            if (h[0] == '[') { out->permanent = 1; continue; }
            size_t l = strlen(out->holders);
            snprintf(out->holders + l, sizeof(out->holders) - l, "%s%s", l ? "," : "", h);
        }
    }
    free(line);
    fclose(f);
    return found;
}

/* ---- modules.dep ---- */

static int add_load(const char *file, size_t len) {
    if (n_load == MAX_MODS || len >= sizeof(plan_load[0].file)) return -1;
    struct module *m = &plan_load[n_load++];
    memset(m, 0, sizeof(*m));
    memcpy(m->file, file, len);
    m->file[len] = '\0';
    m->fd = -1;
    name_of_file(file, len, m->name);
    return 0;
}

/* Fill plan_load with the dependencies of `name`, first one first, then the
 * module itself. 1: found, 0: not in modules.dep, below 0: error (reported),
 * the exit code with a minus sign. */
static int read_deps(const char *name) {
    n_load = 0;
    int fd = open_module_file("modules.dep");
    FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
    if (!f) {
        int e = errno;
        if (fd >= 0) close(fd);
        return -refuse(e == EPERM ? ULA_EXIT_POLICY : ULA_EXIT_ERR, "%s/modules.dep: %s", release_dir,
                       e == EPERM ? "not owned by root alone" : strerror(e));
    }
    char *line = NULL;
    size_t cap = 0;
    int found = 0;
    while (!found && getline(&line, &cap, f) > 0) {
        char *colon = strchr(line, ':'), self[NAME_LEN];
        if (!colon) continue;
        name_of_file(line, (size_t)(colon - line), self);
        if (strcmp(self, name) != 0) continue;
        found = 1;
        /* The last dependency on the line has to be loaded first. */
        char *end = colon + 1 + strlen(colon + 1);
        while (found == 1) {
            while (end > colon + 1 && isspace((unsigned char)end[-1])) end--;
            if (end == colon + 1) break;
            char *start = end;
            while (start > colon + 1 && !isspace((unsigned char)start[-1])) start--;
            if (add_load(start, (size_t)(end - start)) != 0) found = -1;
            end = start;
        }
        if (found == 1 && add_load(line, (size_t)(colon - line)) != 0) found = -1;
        if (found == -1) (void)refuse(ULA_EXIT_ERR, "KMOD_ERR: %s has too many dependencies", name);
    }
    free(line);
    fclose(f);
    return found;
}

static int is_builtin(const char *name) {
    int fd = open_module_file("modules.builtin"), found = 0;
    FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
    if (!f) { if (fd >= 0) close(fd); return 0; }
    char line[1024], n[NAME_LEN];
    while (!found && fgets(line, sizeof(line), f)) {
        name_of_file(line, strcspn(line, "\n"), n);
        found = strcmp(n, name) == 0;
    }
    fclose(f);
    return found;
}

/* Modules that must never be loaded for the AI, even with approval: they log
 * key presses to the kernel log (which the AI may read), crash the kernel or
 * fake hardware errors on purpose, or send the kernel log over the network. */
static int is_forbidden(const char *name) {
    static const char *const list[] = {"evbug", "lkdtm", "mce_inject", "netconsole"};
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++)
        if (strcmp(list[i], name) == 0) return 1;
    return 0;
}

/* Open the file, find out how it is compressed, collect its configuration. */
static int prepare(struct module *m) {
    if (is_forbidden(m->name)) return refuse(ULA_EXIT_POLICY, "%s is never loaded by ULA", m->name);
    const char *ext = strstr(m->file, ".ko");
    if (!ext) return refuse(ULA_EXIT_POLICY, "%s is not a kernel module file", m->file);
    if (ext[3] != '\0') {
        char path[PATH_MAX], have[32];
        const char *want = strcmp(ext, ".ko.xz") == 0 ? "xz" : strcmp(ext, ".ko.zst") == 0 ? "zstd" :
                           strcmp(ext, ".ko.gz") == 0 ? "gzip" : "";
        sys_path(path, sizeof(path), "/sys/module/compression");
        if (!*want || read_line(path, have, sizeof(have)) != 0 || strcmp(have, want) != 0)
            return refuse(ULA_EXIT_UNAVAIL, "KMOD_UNAVAIL: this kernel cannot unpack %s itself", m->file);
        m->flags = COMPRESSED_FILE;
    }
    m->fd = open_module_file(m->file);
    if (m->fd < 0)
        return errno == EPERM
                   ? refuse(ULA_EXIT_POLICY, "%s/%s: a symlink, or not owned by root:root alone", release_dir, m->file)
                   : refuse(ULA_EXIT_ERR, "KMOD_ERR: %s/%s: %s", release_dir, m->file, strerror(errno));
    if (strncmp(m->file, "kernel/", 7) != 0)
        note("NOTE %s is not part of the distribution's kernel package (%s)\n", m->name, m->file);
    int rc = read_config(m);
    return rc != ULA_EXIT_OK ? rc : read_cmdline(m);
}

/* ---- what hangs from a module ---- */

static int is_storage(const char *file) {
    static const char *const dirs[] = {"kernel/fs/", "kernel/block/", "kernel/drivers/ata/", "kernel/drivers/block/",
                                       "kernel/drivers/md/", "kernel/drivers/mmc/", "kernel/drivers/nvdimm/",
                                       "kernel/drivers/nvme/", "kernel/drivers/scsi/", "kernel/drivers/ufs/"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
        if (strncmp(file, dirs[i], strlen(dirs[i])) == 0) return 1;
    return 0;
}

/* capabilities/key: hexadecimal words, the lowest bits in the last one. */
static int has_key(const char *words, unsigned key) {
    const char *end = words + strlen(words);
    for (unsigned word = 0; end > words; word++) {
        const char *start = end;
        while (start > words && start[-1] != ' ') start--;
        if (word == key / 64) return (int)(strtoull(start, NULL, 16) >> (key % 64) & 1);
        end = start > words ? start - 1 : words;
    }
    return 0;
}

/* A keyboard, mouse, touchpad or power button; not the jack sensor of a sound
 * card or the button of a webcam. Unreadable counts as one. */
static int is_operator_input(const char *dir) {
    static const unsigned keys[] = {28 /* ENTER */, 30 /* A */, 116 /* POWER */, 272 /* BTN_LEFT */, 330 /* BTN_TOUCH */};
    char path[PATH_MAX + 32], text[1024];
    snprintf(path, sizeof(path), "%s/capabilities/key", dir);
    if (read_line(path, text, sizeof(text)) != 0) return 1;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (has_key(text, keys[i])) return 1;
    return 0;
}

/* A Bluetooth LE keyboard is not below its adapter in sysfs (uhid), so while
 * one is connected, everything that belongs to Bluetooth stays loaded. */
static int carries_bluetooth_input(const char *mod, const char *file) {
    if (strncmp(file, "kernel/drivers/bluetooth/", 25) != 0 && strncmp(file, "kernel/net/bluetooth/", 21) != 0 &&
        strcmp(mod, "uhid") != 0 && strcmp(mod, "btusb") != 0) return 0;
    char dir[PATH_MAX];
    sys_path(dir, sizeof(dir), "/sys/bus/hid/devices");
    DIR *d = opendir(dir);
    if (!d) return errno != ENOENT;
    int found = 0;
    for (struct dirent *e; !found && (e = readdir(d));) found = strncmp(e->d_name, "0005:", 5) == 0;
    closedir(d);
    return found;
}

static int walked;

/* Look at everything below one device. rc as for the program. */
static int walk(const char *dir, const char *parent, const char *mod, int depth) {
    if (depth > 40 || ++walked > MAX_WALK)
        return refuse(ULA_EXIT_POLICY, "%s: too many devices to check", mod);
    DIR *d = opendir(dir);
    if (!d) return errno == ENOENT ? ULA_EXIT_OK : refuse(ULA_EXIT_POLICY, "%s: cannot check %s", mod, dir);
    int rc = ULA_EXIT_OK;
    for (struct dirent *e; rc == ULA_EXIT_OK && (e = readdir(d));) {
        char path[PATH_MAX];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISDIR(st.st_mode)) continue;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path)) {
            rc = refuse(ULA_EXIT_POLICY, "%s: cannot check its devices", mod);
            break;
        }
        if (strcmp(parent, "block") == 0) {
            rc = refuse(ULA_EXIT_POLICY, "%s drives the disk %s; unloading it would cut the disk off", mod, e->d_name);
        } else if (strcmp(parent, "input") == 0 && strncmp(e->d_name, "input", 5) == 0 && is_operator_input(path)) {
            rc = refuse(ULA_EXIT_POLICY, "%s drives a keyboard, mouse or power button (%s)", mod, e->d_name);
        } else if (strcmp(parent, "net") == 0) {
            char file[PATH_MAX + 16], state[32];
            snprintf(file, sizeof(file), "%s/operstate", path);
            (void)read_line(file, state, sizeof(state));
            note("WARN %s drives the network interface %s (%s): its connections drop\n", mod, e->d_name, state);
        } else {
            if (strcmp(parent, "drm") == 0 && strncmp(e->d_name, "card", 4) == 0 && !strchr(e->d_name, '-'))
                note("WARN %s drives a graphics card (%s): the screen may go dark\n", mod, e->d_name);
            rc = walk(path, e->d_name, mod, depth + 1);
        }
    }
    closedir(d);
    return rc;
}

static int check_devices(const char *mod) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s/sys/module/%s/drivers", sys_root, mod);
    DIR *drivers = opendir(dir);
    if (!drivers && errno != ENOENT) return refuse(ULA_EXIT_POLICY, "%s: cannot check what it drives", mod);
    int rc = ULA_EXIT_OK;
    for (struct dirent *e; drivers && rc == ULA_EXIT_OK && (e = readdir(drivers));) {
        char drv[PATH_MAX + 300];
        if (e->d_name[0] == '.') continue;
        snprintf(drv, sizeof(drv), "%s/%s", dir, e->d_name);
        DIR *devs = opendir(drv);
        if (!devs) { rc = refuse(ULA_EXIT_POLICY, "%s: cannot check what it drives", mod); break; }
        for (struct dirent *v; rc == ULA_EXIT_OK && (v = readdir(devs));) {
            char link[2 * PATH_MAX], real[PATH_MAX];
            struct stat st;
            if (v->d_name[0] == '.' || strcmp(v->d_name, "module") == 0) continue;
            if (fstatat(dirfd(devs), v->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISLNK(st.st_mode)) continue;
            snprintf(link, sizeof(link), "%s/%s", drv, v->d_name);
            if (!realpath(link, real)) { rc = refuse(ULA_EXIT_POLICY, "%s: cannot check %s", mod, v->d_name); break; }
            rc = walk(real, "", mod, 0);
        }
        closedir(devs);
    }
    if (drivers) closedir(drivers);
    if (rc != ULA_EXIT_OK) return rc;

    /* Tunnels, bridges and the like: use count 0, and gone with the module. */
    snprintf(dir, sizeof(dir), "%s/sys/class/net", sys_root);
    DIR *net = opendir(dir);
    for (struct dirent *e; net && (e = readdir(net));) {
        char path[PATH_MAX + 300], line[256];
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s/uevent", dir, e->d_name);
        FILE *f = fopen(path, "re");
        while (f && fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\n")] = '\0';
            if (strncmp(line, "DEVTYPE=", 8) != 0) continue;
            const char *t = line + 8;
            if (strcmp(t, "bond") == 0) t = "bonding";
            else if (strcmp(t, "vlan") == 0) t = "8021q";
            if (strcmp(t, mod) == 0) note("WARN %s: the interface %s is removed with it\n", mod, e->d_name);
        }
        if (f) fclose(f);
    }
    if (net) closedir(net);
    return ULA_EXIT_OK;
}

/* Plan the removal of a module, and with `holders` of the modules that use it. */
static int plan_removal(const char *name, int holders, int depth) {
    for (size_t i = 0; i < n_unload; i++)
        if (strcmp(plan_unload[i].name, name) == 0) return ULA_EXIT_OK;
    struct loaded *l = malloc(sizeof(*l));
    if (!l) return refuse(ULA_EXIT_ERR, "KMOD_ERR: out of memory");
    int rc = ULA_EXIT_OK, have = find_loaded(name, l);
    if (have != 1) rc = refuse(ULA_EXIT_ERR, "KMOD_ERR: cannot read the state of %s", name);
    else if (depth > 16) rc = refuse(ULA_EXIT_ERR, "KMOD_ERR: too many modules depend on %s", name);
    if (rc != ULA_EXIT_OK) { free(l); return rc; }

    n_load = 0;
    int in_dep = read_deps(name);
    if (in_dep < 0) { free(l); return -in_dep; }
    const char *file = in_dep ? plan_load[n_load - 1].file : "";
    int bluetooth = carries_bluetooth_input(name, file), graphics = strncmp(file, "kernel/drivers/gpu/", 19) == 0;
    int busy = is_storage(file) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    long n_holders = 0;
    for (const char *p = l->holders; *p; p++)
        if (p == l->holders || p[-1] == ',') n_holders++;
    if (l->permanent || l->users < 0 || !l->live)
        rc = refuse(busy, "KMOD_IN_USE: %s cannot be unloaded (%s)", name, l->live ? "permanent" : "it is just being loaded or unloaded");
    else if (l->users > n_holders)
        rc = refuse(busy, "KMOD_IN_USE: %s is in use (use count %ld%s%s)%s", name, l->users, *l->holders ? ", by modules " : "",
                    l->holders, busy == ULA_EXIT_POLICY ? "; it is part of the storage in use" : "");
    else if (n_holders && !holders)
        rc = refuse(busy, "KMOD_IN_USE: %s is used by the modules %s; unload them first, or use reload", name, l->holders);
    char *save = NULL;
    for (char *h = rc == ULA_EXIT_OK ? strtok_r(l->holders, ",", &save) : NULL; h && rc == ULA_EXIT_OK; h = strtok_r(NULL, ",", &save))
        rc = plan_removal(h, holders, depth + 1);
    free(l);
    if (rc == ULA_EXIT_OK && bluetooth)
        rc = refuse(ULA_EXIT_POLICY, "%s: a Bluetooth keyboard, mouse or controller is connected", name);
    if (rc == ULA_EXIT_OK) rc = check_devices(name);
    /* Some graphics cards hang from the parent of the device they drive. */
    if (rc == ULA_EXIT_OK && graphics && !strstr(notes, "graphics card"))
        note("WARN %s is a graphics driver: the screen may go dark\n", name);
    if (rc != ULA_EXIT_OK) return rc;
    if (n_unload == MAX_MODS) return refuse(ULA_EXIT_ERR, "KMOD_ERR: too many modules depend on it");
    memset(&plan_unload[n_unload], 0, sizeof(plan_unload[0]));
    plan_unload[n_unload].fd = -1;
    snprintf(plan_unload[n_unload++].name, NAME_LEN, "%s", name);
    return ULA_EXIT_OK;
}

/* ---- doing it ---- */

static const char *why(int e) {
    switch (e) {
        case ENOENT: return "it needs a symbol that no loaded module provides";
        case EINVAL: return "a parameter value or the module file is not accepted";
        case ENOEXEC: return "it was built for another kernel";
        case ENODEV: return "no matching device";
        case EKEYREJECTED: return "it is not signed with a key this kernel trusts";
        case EPERM: return "the kernel forbids it (lockdown, or module loading is switched off)";
        case EAGAIN: return "it is in use";
        case EBUSY: return "it is just being loaded or unloaded, or it is in use";
        default: return strerror(e);
    }
}

/* 0, or an errno. */
static int load_one(const struct module *m, const char *extra) {
    char params[PARAMS_LEN + MAX_PARAMS * 66];
    snprintf(params, sizeof(params), "%s%s%s", m->params, *m->params && *extra ? " " : "", extra);
    if (do_finit(m->fd, params, m->flags) == 0 || errno == EEXIST) return 0;
    return errno;
}

/* Load the module after its missing dependencies. */
static int load_all(const char *extra) {
    for (size_t i = 0; i < n_load; i++) {
        int target = i + 1 == n_load, e = load_one(&plan_load[i], target ? extra : "");
        if (e) {
            printf("KMOD_FAILED load %s: %s\n", plan_load[i].name, why(e));
            return -1;
        }
    }
    return 0;
}

/* The modules that were unloaded with it, last one first. */
static int load_holders(size_t from) {
    int failed = 0;
    for (size_t i = from; i-- > 0;) {
        int e = load_one(&plan_unload[i], "");
        if (e) {
            printf("KMOD_FAILED load %s: %s\n", plan_unload[i].name, why(e));
            failed = -1;
        }
    }
    return failed;
}

static int unload_all(void) {
    for (size_t i = 0; i < n_unload; i++) {
        if (do_delete(plan_unload[i].name) == 0 || errno == ENOENT) continue;
        printf("KMOD_FAILED unload %s: %s\n", plan_unload[i].name, why(errno));
        if (i > 0) printf("KMOD_RESTORED %s\n", load_holders(i) == 0 ? "yes" : "no");
        return -1;
    }
    return 0;
}

static int do_reload(const char *extra) {
    if (unload_all() != 0) return ULA_EXIT_ERR;
    size_t holders = n_unload ? n_unload - 1 : 0; /* the module itself is last */
    if (load_all(extra) != 0) {
        int back = load_all("") == 0 && load_holders(holders) == 0;
        printf("KMOD_RESTORED %s\n", back ? "yes, without the new parameters" : "no: the driver is not loaded now");
        return ULA_EXIT_ERR;
    }
    return load_holders(holders) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

static int run_reload(const char *extra) {
    /* The broker kills its child when the task is cancelled or the time is up.
     * Between unload and load that would leave the machine without a driver,
     * so a child in its own session does the work. */
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) return refuse(ULA_EXIT_ERR, "KMOD_ERR: fork: %s", strerror(errno));
    if (pid == 0) {
        (void)setsid();
        (void)signal(SIGTERM, SIG_IGN);
        (void)signal(SIGHUP, SIG_IGN);
        (void)signal(SIGPIPE, SIG_IGN);
        int rc = do_reload(extra);
        fflush(stdout);
        _exit(rc);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR) return ULA_EXIT_ERR;
    return WIFEXITED(st) ? WEXITSTATUS(st) : ULA_EXIT_ERR;
}

/* The kernel ignores parameters it does not know, so show what took effect. */
static void show_params(const char *name, char *const *params, int n) {
    for (int i = 0; i < n; i++) {
        char path[PATH_MAX], value[256];
        int key = (int)strcspn(params[i], "=");
        snprintf(path, sizeof(path), "%s/sys/module/%s/parameters/%.*s", sys_root, name, key, params[i]);
        for (char *p = path + strlen(path) - key; *p; p++)
            if (*p == '-') *p = '_';
        if (read_line(path, value, sizeof(value)) != 0) {
            printf("PARAM %.*s not visible: unknown to the module, or hidden; ula-dmesg shows \"unknown parameter\"\n", key, params[i]);
            continue;
        }
        for (char *p = value; *p; p++)
            if (!isprint((unsigned char)*p)) *p = '?';
        printf("PARAM %.*s now=%s\n", key, params[i], value);
    }
}

static int confine(void) {
    struct ula_landlock_rule rules[] = {
        {release_dir, ula_ll_ro_mask(), 0},
        {"/proc/modules", ula_ll_ro_mask(), 0},
        {"/proc/cmdline", ula_ll_ro_mask(), 0},
        {"/proc/sys/kernel/modules_disabled", ula_ll_ro_mask(), 1},
        {"/sys/module", ula_ll_ro_mask(), 0},
        {"/sys/bus", ula_ll_ro_mask(), 0},
        {"/sys/class/net", ula_ll_ro_mask(), 1},
        {"/sys/devices", ula_ll_ro_mask(), 0},
        {conf_dirs[0], ula_ll_ro_mask(), 1},
        {conf_dirs[1], ula_ll_ro_mask(), 1},
        {conf_dirs[2], ula_ll_ro_mask(), 1},
        {conf_dirs[3], ula_ll_ro_mask(), 1},
        {conf_dirs[4], ula_ll_ro_mask(), 1},
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) return -1;
    /* Only finit_module(fd, params, 0 or COMPRESSED_FILE) and only
     * delete_module(name, O_NONBLOCK): no forced load or removal, and no
     * module from memory. The other half of each argument is not used by the
     * kernel (int / unsigned int). */
    const struct sock_filter prog[] = {
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_finit_module, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 6, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, COMPRESSED_FILE, 5, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_delete_module, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, O_NONBLOCK, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_init_module, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    if (ula_sandbox_files_read_only() != 0) return -1;
    if (ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0])) != 0) return -1;
    return ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE);
}

static void print_names(const char *label, const struct module *m, size_t n) {
    if (n == 0) return;
    printf("%s", label);
    for (size_t i = 0; i < n; i++) printf(" %s", m[i].name);
    printf("\n");
}

/* Everything after the arguments are known to be well-formed and the process
 * is confined. */
static int run(const char *action, const char *name, int dry_run, char *const *params, int n_params) {
    int load = strcmp(action, "load") == 0, unload = strcmp(action, "unload") == 0;
    char extra[MAX_PARAMS * 66] = "", path[PATH_MAX], text[32];
    for (int i = 0; i < n_params; i++) {
        size_t l = strlen(extra);
        snprintf(extra + l, sizeof(extra) - l, "%s%s", l ? " " : "", params[i]);
    }
    sys_path(path, sizeof(path), "/proc/sys/kernel/modules_disabled");
    if (read_line(path, text, sizeof(text)) == 0 && strcmp(text, "1") == 0)
        return refuse(ULA_EXIT_UNAVAIL, "KMOD_UNAVAIL: loading and unloading modules is switched off until the next boot (kernel.modules_disabled)");

    int loaded = find_loaded(name, NULL);
    if (loaded < 0) return refuse(ULA_EXIT_UNAVAIL, "KMOD_UNAVAIL: cannot read /proc/modules: %s", strerror(errno));
    if (!loaded && is_builtin(name))
        return refuse(ULA_EXIT_ERR, "KMOD_BUILTIN: %s is built into the kernel; its parameters are set on the kernel command line", name);
    if (load && loaded) {
        if (n_params) return refuse(ULA_EXIT_ERR, "KMOD_ERR: %s is already loaded; use reload to change its parameters", name);
        printf("KMOD_OK action=load module=%s note=already_loaded\n", name);
        return ULA_EXIT_OK;
    }
    if (unload && !loaded) {
        printf("KMOD_OK action=unload module=%s note=not_loaded\n", name);
        return ULA_EXIT_OK;
    }

    int rc = ULA_EXIT_OK;
    if (loaded && (rc = plan_removal(name, !unload, 0)) != ULA_EXIT_OK) return rc;
    if (!unload) {
        /* The modules that go with it come back too: open their files now. */
        for (size_t i = 0; i + 1 < n_unload; i++) {
            int have = read_deps(plan_unload[i].name);
            if (have < 0) return -have;
            if (have == 0) return refuse(ULA_EXIT_ERR, "KMOD_ERR: %s could not be loaded again (not in modules.dep)", plan_unload[i].name);
            plan_unload[i] = plan_load[n_load - 1];
            if ((rc = prepare(&plan_unload[i])) != ULA_EXIT_OK) return rc;
        }
        int have = read_deps(name);
        if (have < 0) return -have;
        if (have == 0) return refuse(ULA_EXIT_ERR, "KMOD_NOT_FOUND: no module %s for this kernel", name);
        size_t kept = 0;
        for (size_t i = 0; i < n_load; i++) {
            if (i + 1 < n_load && find_loaded(plan_load[i].name, NULL) == 1) continue;
            if (kept != i) plan_load[kept] = plan_load[i];
            if ((rc = prepare(&plan_load[kept++])) != ULA_EXIT_OK) return rc;
        }
        n_load = kept;
    } else {
        n_load = 0;
    }

    if (dry_run) {
        printf("KMOD_PLAN action=%s module=%s loaded=%s%s%s%s\n", action, name, loaded ? "yes" : "no",
               *extra ? " params=\"" : "", extra, *extra ? "\"" : "");
        print_names("UNLOAD", plan_unload, n_unload);
        print_names("LOAD", plan_load, n_load);
        if (n_load && n_unload > 1) {
            printf("LOAD AGAIN");
            for (size_t i = n_unload - 1; i-- > 0;) printf(" %s", plan_unload[i].name);
            printf("\n");
        }
        if (n_load) printf("FILE %s/%s\n", release_dir, plan_load[n_load - 1].file);
        fputs(notes, stdout);
        printf("UNTIL the next boot; nothing is written to the disk\n");
        return ULA_EXIT_OK;
    }
    rc = load ? (load_all(extra) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR)
         : unload ? (unload_all() == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR)
                  : run_reload(extra);
    if (rc != ULA_EXIT_OK) return rc;
    printf("KMOD_OK action=%s module=%s%s%s%s\n", action, name, *extra ? " params=\"" : "", extra, *extra ? "\"" : "");
    if (!unload) show_params(name, params, n_params);
    fputs(notes, stdout);
    return ULA_EXIT_OK;
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-kmod load|reload [--dry-run] <module> [param[=value] ...]\n"
                    "       ula-kmod unload [--dry-run] <module>\n");
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    const uint64_t cap = 1ULL << CAP_SYS_MODULE;
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(cap) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot drop privileges\n");
        return ULA_EXIT_POLICY;
    }
    int i = 1, dry_run = 0;
    const char *action = argc > i ? argv[i++] : "";
    if (strcmp(action, "load") != 0 && strcmp(action, "unload") != 0 && strcmp(action, "reload") != 0) return usage();
    if (argc > i && strcmp(argv[i], "--dry-run") == 0) { dry_run = 1; i++; }
    if (argc <= i) return usage();
    if (strchr(argv[i], '/')) return refuse(ULA_EXIT_POLICY, "give the name of an installed module, not a file");
    if (!valid_name(argv[i])) return usage();
    char name[NAME_LEN];
    canon(name, argv[i], strlen(argv[i]));
    i++;
    if (argc - i > MAX_PARAMS || (argc > i && strcmp(action, "unload") == 0)) return usage();
    for (int p = i; p < argc; p++)
        if (!valid_param(argv[p])) return usage();

    struct __user_cap_header_struct hdr = {.version = _LINUX_CAPABILITY_VERSION_3};
    struct __user_cap_data_struct data[2] = {{0}};
    if (geteuid() != 0 || syscall(SYS_capget, &hdr, data) != 0 || !(data[0].effective & cap))
        return refuse(ULA_EXIT_UNAVAIL, "KMOD_UNAVAIL: needs root with CAP_SYS_MODULE (run by ula-tierc-broker)");
    struct utsname u;
    if (uname(&u) != 0 || strchr(u.release, '/') || strcmp(u.release, "..") == 0) return ULA_EXIT_ERR;
    snprintf(release_dir, sizeof(release_dir), "/lib/modules/%s", u.release);
    if (access(release_dir, F_OK) != 0)
        return refuse(ULA_EXIT_UNAVAIL, "KMOD_UNAVAIL: %s does not exist: after a kernel update, restart first", release_dir);
    if (confine() != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the process\n");
        return ULA_EXIT_POLICY;
    }
    return run(action, name, dry_run, argv + i, argc - i);
}
