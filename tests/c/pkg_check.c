/* ula-pkg-install check: apt plans, sizes, and sources that apt trusts
 * without a signature. Argument: a scratch file. Exit 0 = as specified. */
#define main ula_pkg_install_main
#include "../../helpers/tier_c/ula-pkg-install.c"
#undef main

static int bad;
static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}

static int trusts(const char *file, const char *sources, const char *policy) {
    FILE *f = fopen(file, "w");
    if (!f) exit(2);
    fputs(sources, f);
    fclose(f);
    char uris[2048] = "";
    trusted_uris(file, uris, sizeof(uris));
    return names_trusted_uri(policy, uris);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    static struct plan p;
    char sim[] = "Reading package lists...\nRemv oldtool [1.0]\nInst libinih1 (59-1 Debian:13.8/stable [amd64])\n"
                 "Inst xfsprogs [6.12] (6.13.0-2+deb13u1 Debian:13.8/stable [amd64]) []\nConf xfsprogs (6.13.0 Debian [amd64])\n";
    parse_apt_plan(sim, &p);
    expect("apt plan counts", p.count == 2 && p.fresh == 1 && p.upgraded == 1 && p.removed == 1);
    expect("apt plan names", strcmp(p.name[1], "xfsprogs=6.13.0-2+deb13u1") == 0 && strcmp(p.removed_names, " oldtool") == 0);
    const char show[] = "Package: a\nInstalled-Size: 4223\nSize: 1167884\n\nPackage: b\nInstalled-Size: 100\nSize: 16\n";
    expect("apt sizes", sum_field(show, "Size: ", 1) == 1167900 && sum_field(show, "Installed-Size: ", 1024) == 4323 * 1024);
    long long sz = sum_pacman_size("Download Size   : 1.50 KiB\nInstalled Size  : 2.00 MiB\nDownload Size   : 512.00 B\n", "Download Size");
    expect("pacman sizes", sz == 2048);
    expect("nothing outdated", count_outdated("") == 0);
    expect("outdated, without held packages", count_outdated("a 1-1 -> 1-2\nlinux 6.1-1 -> 6.2-1 [ignored]\nb 2-1 -> 3-1") == 2);
    char v[64];
    expect("policy field", field("x:\n  Installed: (none)\n  Candidate: 1.2-3\n", "Candidate", v, sizeof(v)) && strcmp(v, "1.2-3") == 0);

    const char policy[] = "x:\n  Version table:\n     1 500\n        500 http://repo.example/deb stable/main amd64 Packages\n";
    expect("signed one-line", !trusts(argv[1], "deb [signed-by=/k.gpg] http://repo.example/deb stable main\n", policy));
    expect("trusted one-line", trusts(argv[1], "deb [arch=amd64 trusted=yes] http://repo.example/deb/ stable main\n", policy));
    expect("commented out", !trusts(argv[1], "# deb [trusted=yes] http://repo.example/deb stable main\n", policy));
    expect("another source", !trusts(argv[1], "deb [trusted=yes] http://other.example/ x main\ndeb http://repo.example/deb s m\n", policy));
    expect("trusted deb822", trusts(argv[1], "Types: deb\nURIs: http://a.example/ http://repo.example/deb\nSuites: s\nTrusted: yes\n", policy));
    expect("other deb822 stanza", !trusts(argv[1], "URIs: http://a.example/\nTrusted: yes\n\nURIs: http://repo.example/deb\nSigned-By: /k\n", policy));
    return bad;
}
