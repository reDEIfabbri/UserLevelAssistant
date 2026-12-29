/* ula-pkg-verify: what the lines of dpkg --verify and pacman -Qkk mean.
 * Samples from Debian 13 and Arch. Exit 0 = as specified. */
#define main ula_pkg_verify_main
#include "../../helpers/tier_a/ula-pkg-verify.c"
#undef main

static int bad;
static void run(void (*f)(const char *, const char *), const char *text, const int want[KINDS], const char *first) {
    memset(count, 0, sizeof(count));
    for (const char *s = text; *s;) {
        const char *e = strchrnul(s, '\n');
        f(s, e);
        s = *e ? e + 1 : e;
    }
    for (int k = 0; k < KINDS; k++) {
        if (count[k] == want[k]) continue;
        fprintf(stderr, "FAIL: %s=%d, expected %d\n", kind_name[k], count[k], want[k]);
        bad = 1;
    }
    if (found[CHANGED][0].len != (int)strlen(first) || memcmp(found[CHANGED][0].path, first, strlen(first)) != 0) {
        fprintf(stderr, "FAIL: path %.*s\n", found[CHANGED][0].len, found[CHANGED][0].path);
        bad = 1;
    }
}

int main(void) {
    run(dpkg_line, "??5??????   /usr/bin/a b\n??5?????? c /etc/x.conf\nmissing     /usr/share/m\nmissing   c /etc/sudoers.d/README (Permission denied)\n"
                   "????????? c /etc/sudoers\ndpkg: warning: /x\n", (int[]){ 1, 1, 1, 0, 2 }, "/usr/bin/a b");
    run(pacman_line, "warning: p: /usr/lib/a (Modification time mismatch)\nwarning: p: /usr/lib/a (Size mismatch)\n"
                     "warning: p: /usr/lib/a (SHA256 checksum mismatch)\nwarning: p: /usr/lib/t (Modification time mismatch)\n"
                     "warning: p: /usr/lib/gone (No such file or directory)\nbackup file: p: /etc/fstab (Modification time mismatch)\n"
                     "backup file: p: /etc/fstab (Size mismatch)\nwarning: q: /opt (GID mismatch)\n"
                     "warning: q: /etc/s (failed to calculate SHA256 checksum)\np: 30 total files, 1 altered file\n",
        (int[]){ 1, 1, 1, 1, 1 }, "/usr/lib/a");
    char many[8192] = "";
    for (int i = 0; i < 100; i++) sprintf(many + strlen(many), "??5?????? c /etc/%02d\n", i);
    strcat(many, "??5??????   /usr/bin/last\n");
    run(dpkg_line, many, (int[]){ 1, 0, 100, 0, 0 }, "/usr/bin/last"); /* not hidden by the config files */
    return bad;
}
