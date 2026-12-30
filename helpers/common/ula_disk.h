#ifndef ULA_DISK_H
#define ULA_DISK_H

/* Which disks a block device is made of, and what they say about their health.
 * Shared by ula-fsck and ula-recover. */

#include "ula_pkg.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ULA_SMART_DIAG "/usr/local/libexec/ula/ula-smart-diag"
#define ULA_DISKS_MAX 32

struct ula_disks {
    char name[ULA_DISKS_MAX][64];
    int n;
    int more; /* 1: there are others that are not listed */
};

/* Adds every whole disk below kname (partition, LVM, RAID, LUKS). */
static inline void ula_disks_below(const char *kname, struct ula_disks *out, int depth) {
    char path[PATH_MAX], sys[PATH_MAX];
    if (kname[0] == '\0') return;
    if (depth > 8) {
        out->more = 1;
        return;
    }
    snprintf(path, sizeof(path), "/sys/class/block/%.60s", kname);
    if (!realpath(path, sys)) return;
    snprintf(path, sizeof(path), "/sys/class/block/%.60s/partition", kname);
    if (access(path, F_OK) == 0) { /* its disk can again have layers below, e.g. a partitioned RAID array */
        *strrchr(sys, '/') = '\0';
        ula_disks_below(strrchr(sys, '/') + 1, out, depth + 1);
        return;
    }
    snprintf(path, sizeof(path), "/sys/class/block/%.60s/slaves", kname);
    DIR *d = opendir(path);
    int below = 0;
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (e->d_name[0] == '.') continue;
        below = 1;
        ula_disks_below(e->d_name, out, depth + 1);
    }
    if (d) closedir(d);
    if (below) return;
    const char *disk = strrchr(sys, '/') + 1;
    for (int i = 0; i < out->n; i++) {
        if (strcmp(out->name[i], disk) == 0) return;
    }
    if (out->n == ULA_DISKS_MAX) out->more = 1;
    else snprintf(out->name[out->n++], sizeof(out->name[0]), "%.60s", disk);
}

/* Asks ula-smart-diag about every disk under kname; the worst answer counts.
 * out holds at least 16 bytes. */
static inline void ula_disk_health(const char *kname, char *out) {
    struct ula_disks disks = { .n = 0 };
    strcpy(out, "unknown");
    ula_disks_below(kname, &disks, 0);
    for (int i = 0; i < disks.n; i++) {
        char dev[96], text[4096];
        /* Only SATA and NVMe disks have an answer. */
        if (strncmp(disks.name[i], "sd", 2) != 0 && strncmp(disks.name[i], "nvme", 4) != 0) continue;
        snprintf(dev, sizeof(dev), "/dev/%s", disks.name[i]);
        char *argv[] = { ULA_SMART_DIAG, "--device", dev, "--health", NULL };
        if (access(ULA_SMART_DIAG, X_OK) != 0 || ula_exec_capture(ULA_SMART_DIAG, argv, text, sizeof(text), -1) < 0) continue;
        if (strstr(text, " health=FAILED")) strcpy(out, "FAILED");
        else if (strstr(text, " health=PASSED") && strcmp(out, "FAILED") != 0) strcpy(out, "PASSED");
    }
}

#endif
