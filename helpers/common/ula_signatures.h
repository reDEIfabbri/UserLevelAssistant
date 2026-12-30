/* Which formats a disk claims to have, from its first bytes (256 KiB for all).
 *
 * Formatting does not always erase what was there before: a ZFS pool on a former
 * ext4 disk still has a valid ext4 superblock. Whoever stops at the first match
 * reports, or worse repairs, the wrong one. So this returns every match. */
#ifndef ULA_SIGNATURES_H
#define ULA_SIGNATURES_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ULA_SIG_BYTES (256 * 1024)

enum {
    /* Containers: what is inside is not for file system tools. */
    ULA_SIG_LUKS = 1 << 0,
    ULA_SIG_LVM = 1 << 1,
    ULA_SIG_BITLOCKER = 1 << 2,
    ULA_SIG_ZFS = 1 << 3,
    ULA_SIG_CONTAINERS = (1 << 4) - 1,
    ULA_SIG_EXT = 1 << 4,
    ULA_SIG_XFS = 1 << 5,
    ULA_SIG_BTRFS = 1 << 6,
    ULA_SIG_F2FS = 1 << 7,
    ULA_SIG_SWAP = 1 << 8,
    ULA_SIG_ISO = 1 << 9,
    ULA_SIG_UDF = 1 << 10,
    ULA_SIG_SQUASHFS = 1 << 11,
    ULA_SIG_EROFS = 1 << 12,
    ULA_SIG_NILFS2 = 1 << 13,
    ULA_SIG_JFS = 1 << 14,
    ULA_SIG_NTFS = 1 << 15,
    ULA_SIG_EXFAT = 1 << 16,
    ULA_SIG_FAT = 1 << 17,
};

static inline int ula_sig_at(const uint8_t *b, size_t n, size_t off, const char *magic, size_t len) {
    return off <= n && len <= n - off && memcmp(b + off, magic, len) == 0;
}

/* A drive encrypted with "BitLocker To Go" looks like FAT32 to everyone who
 * does not know this GUID (4967d63b-2e29-4ad8-8399-f6a339e3d001). */
static inline int ula_sig_bitlocker(const uint8_t *b, size_t n) {
    return ula_sig_at(b, n, 3, "-FVE-FS-", 8) || ula_sig_at(b, n, 0x1A8, "\x3b\xd6\x67\x49\x29\x2e\xd8\x4a\x83\x99\xf6\xa3\x39\xe3\xd0\x01", 16);
}
static inline int ula_sig_zfs(const uint8_t *b, size_t n) {
    for (size_t off = 128 * 1024; off < 256 * 1024; off += 1024) /* the uberblocks of the first label */
        if (ula_sig_at(b, n, off, "\x0c\xb1\xba\0\0\0\0\0", 8) || ula_sig_at(b, n, off, "\0\0\0\0\0\xba\xb1\x0c", 8)) return 1;
    return 0;
}
static inline int ula_sig_udf(const uint8_t *b, size_t n) {
    for (size_t off = 32768; off < 32768 + 16 * 2048; off += 2048)
        if (ula_sig_at(b, n, off + 1, "NSR02", 5) || ula_sig_at(b, n, off + 1, "NSR03", 5)) return 1;
    return 0;
}

static inline uint32_t ula_signatures(const uint8_t *b, size_t n) {
    uint32_t s = 0;
    const uint8_t *k = n >= 2048 ? b + 1024 : NULL;
    if (ula_sig_at(b, n, 0, "LUKS\xba\xbe", 6)) s |= ULA_SIG_LUKS;
    for (size_t i = 0; i < 4; i++)
        if (ula_sig_at(b, n, 512 * i, "LABELONE", 8) && ula_sig_at(b, n, 512 * i + 24, "LVM2 001", 8)) s |= ULA_SIG_LVM;
    if (ula_sig_bitlocker(b, n)) s |= ULA_SIG_BITLOCKER;
    if (ula_sig_zfs(b, n)) s |= ULA_SIG_ZFS;
    /* Two bytes match by chance; the block size (1 to 64 KiB) has to make sense. */
    if (k && k[0x38] == 0x53 && k[0x39] == 0xEF && k[0x18] <= 6 && !k[0x19] && !k[0x1A] && !k[0x1B]) s |= ULA_SIG_EXT;
    if (ula_sig_at(b, n, 0, "XFSB", 4)) s |= ULA_SIG_XFS;
    if (ula_sig_at(b, n, 65536 + 64, "_BHRfS_M", 8)) s |= ULA_SIG_BTRFS;
    if (ula_sig_at(b, n, 1024, "\x10\x20\xf5\xf2", 4)) s |= ULA_SIG_F2FS;
    if (ula_sig_at(b, n, 4086, "SWAPSPACE2", 10)) s |= ULA_SIG_SWAP;
    if (ula_sig_at(b, n, 32769, "CD001", 5)) s |= ULA_SIG_ISO;
    if (ula_sig_udf(b, n)) s |= ULA_SIG_UDF;
    if (ula_sig_at(b, n, 0, "hsqs", 4)) s |= ULA_SIG_SQUASHFS;
    if (ula_sig_at(b, n, 1024, "\xe2\xe1\xf5\xe0", 4)) s |= ULA_SIG_EROFS;
    if (k && k[6] == 0x34 && k[7] == 0x34 && memcmp(k, "\2\0\0\0", 4) == 0 && k[9] <= 4) s |= ULA_SIG_NILFS2;
    if (ula_sig_at(b, n, 32768, "JFS1", 4)) s |= ULA_SIG_JFS;
    if (ula_sig_at(b, n, 3, "NTFS    ", 8)) s |= ULA_SIG_NTFS;
    if (ula_sig_at(b, n, 3, "EXFAT   ", 8)) s |= ULA_SIG_EXFAT;
    if (ula_sig_at(b, n, 510, "\x55\xaa", 2) && (ula_sig_at(b, n, 82, "FAT32", 5) || ula_sig_at(b, n, 54, "FAT1", 4))) s |= ULA_SIG_FAT;
    /* These belong together: the FAT face of BitLocker, and a disc with both. */
    if (s & ULA_SIG_BITLOCKER) s &= ~(uint32_t)ULA_SIG_FAT;
    if (s & ULA_SIG_ISO) s &= ~(uint32_t)ULA_SIG_UDF;
    return s;
}

static inline int ula_sig_count(uint32_t s) {
    return __builtin_popcount(s);
}
/* "ext,zfs_member" */
static inline const char *ula_sig_names(uint32_t s, char *out, size_t size) {
    static const char *const names[] = {"luks", "lvm2_physical_volume", "bitlocker", "zfs_member", "ext", "xfs", "btrfs", "f2fs", "swap",
                                        "iso9660", "udf", "squashfs", "erofs", "nilfs2", "jfs", "ntfs", "exfat", "vfat"};
    size_t k = 0;
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if ((s >> i & 1) && k < size) k += (size_t)snprintf(out + k, size - k, "%s%s", k ? "," : "", names[i]);
    return out;
}
#endif
