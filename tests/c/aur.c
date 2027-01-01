/* ula-aur without makepkg: what it reads from .SRCINFO, which sources it
 * accepts, and that a build leaves no process behind. */
#define main ula_aur_main
#include "../../helpers/tier_a/ula-aur.c"
#undef main

static int bad;
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); bad++; } } while (0)

static enum kind kind_of(const char *src, const char *want) {
    char name[256];
    const char *url;
    enum kind k = source_kind(src, name, sizeof(name), &url);
    if (want && strcmp(name, want) != 0) printf("%s: name %s\n", src, name), bad++;
    return k;
}

int main(void) {
    static struct srcinfo s;
    char text[] = "pkgbase = a\n\tarch = x86_64\n\tarch = aarch64\n\tdepends = glibc>=2\n\tmakedepends = go\n"
                  "\tcheckdepends = no\n\toptdepends = no: x\n\tdepends_aarch64 = no\n\tsource = a.patch\n"
                  "\tsource_x86_64 = b::https://h/x\n\tsource_aarch64 = no\n\tsha256sums = SKIP\n"
                  "\tsha256sums_x86_64 = SKIP\n\tsha256sums_aarch64 = SKIP\n\tb2sums = 12\npkgname = a\n\tdepends = zlib\n";
    parse_srcinfo(text, "x86_64", &s);
    CHECK(s.arch_ok && s.n_source == 2 && s.n_dep == 3 && s.unchecked == 2 && !s.too_many);
    CHECK(strcmp(s.source[1], "b::https://h/x") == 0 && strcmp(s.dep[2], "zlib") == 0);
    char other[] = "\tarch = armv7h\n";
    parse_srcinfo(other, "x86_64", &s);
    CHECK(!s.arch_ok);

    CHECK(kind_of("fix.patch", "fix.patch") == LOCAL);
    CHECK(kind_of("https://h/d/x-1.tar.gz", "x-1.tar.gz") == FETCH);
    CHECK(kind_of("x.tgz::https://h/d/v1", "x.tgz") == FETCH);
    static const char *const no[] = { "git+https://h/x.git", "x::git+https://h/x#tag=1", "git://h/x", "file:///etc/passwd", "ftp://h/x",
                                      "../x", "/etc/passwd", "a/b", ".hidden", "", "a::b", "../x::https://h/x", "-x::https://h/x",
                                      "a/b::https://h/x", "https://h/", "https://h/a b", "https://h/x?a=1", "x::https://h/`id`", NULL };
    for (int i = 0; no[i]; i++) {
        if (kind_of(no[i], NULL) != UNSUPPORTED) printf("accepted: %s\n", no[i]), bad++;
    }

    /* A grandchild in its own session, as a daemon would be. */
    CHECK(prctl(PR_SET_CHILD_SUBREAPER, 1) == 0);
    int p[2];
    CHECK(pipe(p) == 0);
    if (fork() == 0) {
        setsid();
        if (fork() == 0) pause();
        _exit(0);
    }
    close(p[1]);
    usleep(200000);
    end_children();
    char c;
    CHECK(read(p[0], &c, 1) == 0); /* nobody holds the pipe any more */
    return bad != 0;
}
