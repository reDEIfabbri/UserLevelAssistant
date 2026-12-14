#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dlfcn.h>
#include <libgen.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef unsigned long x11_win_t;

struct x11_see_api {
    void *libx11;
    void *(*open_display)(const char *);
    int (*close_display)(void *);
    x11_win_t (*default_root)(void *);
    int (*query_tree)(void *, x11_win_t, x11_win_t *, x11_win_t *, x11_win_t **, unsigned int *);
    int (*fetch_name)(void *, x11_win_t, char **);
    int (*get_geometry)(void *, x11_win_t, x11_win_t *, int *, int *, unsigned int *, unsigned int *, unsigned int *, unsigned int *);
    int (*translate_coords)(void *, x11_win_t, x11_win_t, int, int, int *, int *, x11_win_t *);
    int (*free_mem)(void *);
};

static void load_sym(void *handle, const char *name, void *dst, size_t sz) {
    if (!handle) return;
    void *sym = dlsym(handle, name);
    memcpy(dst, &sym, sz);
}

static void init_x11_see(struct x11_see_api *api) {
    memset(api, 0, sizeof(*api));
    api->libx11 = dlopen("libX11.so.6", RTLD_LAZY);
    if (!api->libx11) api->libx11 = dlopen("libX11.so", RTLD_LAZY);
    if (!api->libx11) return;

    load_sym(api->libx11, "XOpenDisplay", &api->open_display, sizeof(api->open_display));
    load_sym(api->libx11, "XCloseDisplay", &api->close_display, sizeof(api->close_display));
    load_sym(api->libx11, "XDefaultRootWindow", &api->default_root, sizeof(api->default_root));
    load_sym(api->libx11, "XQueryTree", &api->query_tree, sizeof(api->query_tree));
    load_sym(api->libx11, "XFetchName", &api->fetch_name, sizeof(api->fetch_name));
    load_sym(api->libx11, "XGetGeometry", &api->get_geometry, sizeof(api->get_geometry));
    load_sym(api->libx11, "XTranslateCoordinates", &api->translate_coords, sizeof(api->translate_coords));
    load_sym(api->libx11, "XFree", &api->free_mem, sizeof(api->free_mem));
}

static void print_usage(void) {
    fprintf(stderr,
        "Usage: ula-see [--display :99] (--tree | --widgets | --pane | --ocr | --som | --diff)\n");
}

static int is_allowed_display(const char *d) {
    return strcmp(d, ":99") == 0 || strcmp(d, "127.0.0.1:99") == 0;
}

static int validate_display_env_or_arg(const char *arg_disp) {
    const char *env_disp = getenv("DISPLAY");
    if (arg_disp && !is_allowed_display(arg_disp)) {
        fprintf(stderr, "SECURITY_DENY: display '%s' blocked (only :99 or 127.0.0.1:99 allowed)\n", arg_disp);
        return 0;
    }
    if (env_disp && env_disp[0] != '\0' && !is_allowed_display(env_disp)) {
        fprintf(stderr, "SECURITY_DENY: DISPLAY='%s' blocked (only :99 or 127.0.0.1:99 allowed)\n", env_disp);
        return 0;
    }
    return 1;
}

static const char *get_cache_path(void) {
    const char *p = getenv("ULA_SEE_CACHE");
    if (p && p[0] != '\0') return p;
    return "/run/ula/ula-see-cache.json";
}

static const char *get_pane_path(void) {
    const char *p = getenv("ULA_TMUX_PANE_FILE");
    if (p && p[0] != '\0') return p;
    return "/run/ula/tmux-pane.txt";
}

static const char *get_events_path(void) {
    const char *p = getenv("ULA_PANEL_EVENTS");
    if (p && p[0] != '\0') return p;
    return "/run/ula/panel-events.log";
}

/* Mask password fields from widget descriptions before output */
static void format_widget(char *dst, size_t sz, int id, const char *role, const char *label,
                          int x, int y, int w, int h, int sensitive) {
    if (sensitive ||
        strcasestr(role, "PASSWORD") != NULL ||
        strcasestr(label, "password") != NULL ||
        strcasestr(label, "passphrase") != NULL) {
        snprintf(dst, sz, "[#%d %s \"[MASKED_SECRET_FIELD]\" (%d,%d %dx%d) sensitive]", id, role, x, y, w, h);
    } else {
        snprintf(dst, sz, "[#%d %s \"%s\" (%d,%d %dx%d) clickable]", id, role, label, x, y, w, h);
    }
}

/* Real data is not available: say why and exit 4. Never invent a result,
 * the assistant acts on what this helper prints. */
__attribute__((format(printf, 1, 2)))
static int unavailable(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("UNAVAILABLE: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return ULA_EXIT_UNAVAIL;
}

static int dump_x11_tree(struct x11_see_api *api, void *dpy, const char *eff_disp) {
    if (!dpy || !api->default_root || !api->query_tree) return 0;

    x11_win_t root = api->default_root(dpy);
    x11_win_t r_ret = 0, p_ret = 0, *children = NULL;
    unsigned int nchild = 0;
    if (!api->query_tree(dpy, root, &r_ret, &p_ret, &children, &nchild) || !children) {
        return 0;
    }

    char lines[64][256];
    size_t count = 0;
    for (unsigned int i = 0; i < nchild && count < 64; i++) {
        x11_win_t w = children[i];
        x11_win_t gr = 0, dummy = 0;
        int lx = 0, ly = 0, ax = 0, ay = 0;
        unsigned int gw = 0, gh = 0, bw = 0, depth = 0;
        if (api->get_geometry && api->get_geometry(dpy, w, &gr, &lx, &ly, &gw, &gh, &bw, &depth)) {
            if (gw < 80 || gh < 40) continue;
            ax = lx; ay = ly;
            if (api->translate_coords) {
                (void)api->translate_coords(dpy, w, root, 0, 0, &ax, &ay, &dummy);
            }
            char *name = NULL;
            if (api->fetch_name) (void)api->fetch_name(dpy, w, &name);
            /* Inspect first-level child client windows (useful inside i3wm reparented frames) */
            if ((!name || name[0] == '\0') && api->query_tree) {
                x11_win_t *sub = NULL;
                unsigned int nsub = 0;
                if (api->query_tree(dpy, w, &r_ret, &p_ret, &sub, &nsub) && sub) {
                    for (unsigned int j = 0; j < nsub; j++) {
                        char *sname = NULL;
                        if (api->fetch_name) (void)api->fetch_name(dpy, sub[j], &sname);
                        if (sname && sname[0] != '\0') {
                            snprintf(lines[count], sizeof(lines[count]),
                                     "[win=0x%lx title=\"%s\" geom=(%d,%d %ux%u)]",
                                     sub[j], sname, ax, ay, gw, gh);
                            count++;
                            if (api->free_mem) api->free_mem(sname);
                            break;
                        }
                        if (sname && api->free_mem) api->free_mem(sname);
                    }
                    if (api->free_mem) api->free_mem(sub);
                    continue;
                }
            }
            snprintf(lines[count], sizeof(lines[count]),
                     "[win=0x%lx title=\"%s\" geom=(%d,%d %ux%u)]",
                     w, (name && name[0] != '\0') ? name : "(unnamed)", ax, ay, gw, gh);
            count++;
            if (name && api->free_mem) api->free_mem(name);
        }
    }
    if (api->free_mem) api->free_mem(children);

    if (count == 0) return 0;
    printf("TREE display=%s windows=%zu\n", eff_disp, count);
    for (size_t i = 0; i < count; i++) {
        printf("%s\n", lines[i]);
    }
    return 1;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *mode = NULL;
    const char *arg_disp = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--display") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            arg_disp = argv[++i];
        } else if (strcmp(argv[i], "--tree") == 0 ||
                   strcmp(argv[i], "--widgets") == 0 ||
                   strcmp(argv[i], "--pane") == 0 ||
                   strcmp(argv[i], "--ocr") == 0 ||
                   strcmp(argv[i], "--som") == 0 ||
                   strcmp(argv[i], "--diff") == 0) {
            mode = argv[i];
        } else if (strcmp(argv[i], "--json") == 0 || strcmp(argv[i], "--win") == 0 ||
                   strcmp(argv[i], "--lines") == 0 || strcmp(argv[i], "--lang") == 0 ||
                   strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "--since") == 0 ||
                   strcmp(argv[i], "--max-nodes") == 0) {
            if (strcmp(argv[i], "--json") != 0 && i + 1 < argc) i++;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (!validate_display_env_or_arg(arg_disp)) {
        return ULA_EXIT_POLICY;
    }
    if (!mode) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *eff_disp = arg_disp ? arg_disp : getenv("DISPLAY");
    if (!eff_disp || eff_disp[0] == '\0') eff_disp = ":99";
    setenv("DISPLAY", eff_disp, 1);

    struct x11_see_api x11;
    init_x11_see(&x11);
    void *dpy = (strcmp(mode, "--tree") == 0 && x11.open_display != NULL) ? x11.open_display(eff_disp) : NULL;

    const char *cache_path = get_cache_path();
    char cache_copy[512];
    snprintf(cache_copy, sizeof(cache_copy), "%s", cache_path);
    const char *cache_dir = dirname(cache_copy);
    struct ula_landlock_rule rules[] = {
        { "/run/ula", ula_ll_ro_mask(), 1 },
        { "/tmp", ula_ll_ro_mask(), 1 },
        { "/tmp/.X11-unix", ula_ll_rw_mask(), 1 },
        { cache_dir, ula_ll_ro_mask(), 1 },
        { cache_path, ula_ll_ro_mask(), 1 },
        { "/etc", ula_ll_ro_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        if (dpy && x11.close_display) x11.close_display(dpy);
        return ULA_EXIT_ERR;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_ALLOW_UNIX) != 0) {
        if (dpy && x11.close_display) x11.close_display(dpy);
        return ULA_EXIT_ERR;
    }

    if (strcmp(mode, "--tree") == 0) {
        if (!dpy) {
            return unavailable("cannot open X display %s (is the worker desktop running?)", eff_disp);
        }
        int printed = dump_x11_tree(&x11, dpy, eff_disp);
        if (x11.close_display) x11.close_display(dpy);
        if (!printed) printf("TREE display=%s windows=0\n", eff_disp);
        return ULA_EXIT_OK;
    }

    if (strcmp(mode, "--widgets") == 0) {
        /* Widgets come only from apps that publish their real positions into
         * the cache (today: the demo control panel). There is no generic
         * source until AT-SPI support exists (Phase 3). */
        FILE *f = fopen(cache_path, "r");
        if (!f) {
            return unavailable("no widget list at %s: only apps that publish one (the demo control panel) are supported; "
                               "use --tree and click by coordinates", cache_path);
        }
        struct stat st;
        long age = -1;
        if (fstat(fileno(f), &st) == 0) age = (long)(time(NULL) - st.st_mtime);
        char line[512];
        char out[64][256];
        int n = 0;
        while (fgets(line, sizeof(line), f) && n < 64) {
            char role[64], label[128];
            int idx, x, y, w, h, sens = 0;
            if (sscanf(line, "WIDGET %d %63s \"%127[^\"]\" %d %d %d %d %d",
                       &idx, role, label, &x, &y, &w, &h, &sens) >= 7) {
                format_widget(out[n++], sizeof(out[0]), idx, role, label, x, y, w, h, sens);
            }
        }
        fclose(f);
        if (n == 0) {
            return unavailable("widget list %s is empty", cache_path);
        }
        printf("WIDGETS source=%s age_s=%ld count=%d\n", cache_path, age, n);
        for (int k = 0; k < n; k++) printf("%s\n", out[k]);
        return ULA_EXIT_OK;
    }

    if (strcmp(mode, "--pane") == 0) {
        const char *pane_path = get_pane_path();
        FILE *pf = fopen(pane_path, "r");
        if (!pf) {
            return unavailable("no terminal capture at %s (it is written after each worker step)", pane_path);
        }
        char buf[256];
        int lines = 0;
        char captured[4096] = "";
        size_t used = 0;
        while (fgets(buf, sizeof(buf), pf) && used + strlen(buf) + 1 < sizeof(captured)) {
            memcpy(captured + used, buf, strlen(buf));
            used += strlen(buf);
            captured[used] = '\0';
            lines++;
        }
        fclose(pf);
        printf("PANE source=%s lines=%d\n%s", pane_path, lines, captured);
        return ULA_EXIT_OK;
    }

    if (strcmp(mode, "--ocr") == 0 || strcmp(mode, "--som") == 0) {
        return unavailable("%s is not implemented yet (planned for Phase 3); use --tree, --widgets or --pane", mode);
    }

    if (strcmp(mode, "--diff") == 0) {
        /* Only the demo control panel logs events today. */
        const char *events = get_events_path();
        FILE *ef = fopen(events, "r");
        char line[256], last[256] = "";
        if (ef) {
            while (fgets(line, sizeof(line), ef)) {
                size_t l = strlen(line);
                while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
                if (l > 0) snprintf(last, sizeof(last), "%s", line);
            }
            fclose(ef);
        }
        if (last[0] == '\0') {
            return unavailable("no change log at %s: only the demo control panel records events; compare two --tree outputs instead", events);
        }
        printf("DIFF source=%s last_event=\"%s\"\n", events, last);
        return ULA_EXIT_OK;
    }

    return ULA_EXIT_USAGE;
}
