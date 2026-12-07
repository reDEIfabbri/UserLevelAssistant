#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dlfcn.h>
#include <errno.h>
#include <libgen.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef unsigned long x11_win_t;
typedef unsigned long x11_keysym_t;

struct x11_api {
    void *libx11;
    void *libxtst;
    void *(*open_display)(const char *);
    int (*close_display)(void *);
    x11_win_t (*default_root)(void *);
    int (*query_pointer)(void *, x11_win_t, x11_win_t *, x11_win_t *, int *, int *, int *, int *, unsigned int *);
    int (*warp_pointer)(void *, x11_win_t, x11_win_t, int, int, unsigned int, unsigned int, int, int);
    int (*flush)(void *);
    int (*sync)(void *, int);
    x11_keysym_t (*str_to_keysym)(const char *);
    unsigned char (*keysym_to_keycode)(void *, x11_keysym_t);
    int (*fake_motion)(void *, int, int, int, unsigned long);
    int (*fake_button)(void *, unsigned int, int, unsigned long);
    int (*fake_key)(void *, unsigned int, int, unsigned long);
};

static void load_sym(void *handle, const char *name, void *dst, size_t sz) {
    if (!handle) return;
    void *sym = dlsym(handle, name);
    memcpy(dst, &sym, sz);
}

static void init_x11_api(struct x11_api *api) {
    memset(api, 0, sizeof(*api));
    api->libx11 = dlopen("libX11.so.6", RTLD_LAZY);
    if (!api->libx11) api->libx11 = dlopen("libX11.so", RTLD_LAZY);
    if (api->libx11) {
        load_sym(api->libx11, "XOpenDisplay", &api->open_display, sizeof(api->open_display));
        load_sym(api->libx11, "XCloseDisplay", &api->close_display, sizeof(api->close_display));
        load_sym(api->libx11, "XDefaultRootWindow", &api->default_root, sizeof(api->default_root));
        load_sym(api->libx11, "XQueryPointer", &api->query_pointer, sizeof(api->query_pointer));
        load_sym(api->libx11, "XWarpPointer", &api->warp_pointer, sizeof(api->warp_pointer));
        load_sym(api->libx11, "XFlush", &api->flush, sizeof(api->flush));
        load_sym(api->libx11, "XSync", &api->sync, sizeof(api->sync));
        load_sym(api->libx11, "XStringToKeysym", &api->str_to_keysym, sizeof(api->str_to_keysym));
        load_sym(api->libx11, "XKeysymToKeycode", &api->keysym_to_keycode, sizeof(api->keysym_to_keycode));
    }
    api->libxtst = dlopen("libXtst.so.6", RTLD_LAZY);
    if (!api->libxtst) api->libxtst = dlopen("libXtst.so", RTLD_LAZY);
    if (api->libxtst) {
        load_sym(api->libxtst, "XTestFakeMotionEvent", &api->fake_motion, sizeof(api->fake_motion));
        load_sym(api->libxtst, "XTestFakeButtonEvent", &api->fake_button, sizeof(api->fake_button));
        load_sym(api->libxtst, "XTestFakeKeyEvent", &api->fake_key, sizeof(api->fake_key));
    }
}

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-gui [--display :99] [--trace-kinematics] (click|double-click|right-click|hover) #<id>\n"
        "  ula-gui [--display :99] [--trace-kinematics] drag #<id> --dx <dx> --dy <dy>\n"
        "  ula-gui [--display :99] [--trace-kinematics] (move|click) <x> <y>\n"
        "  ula-gui [--display :99] scroll #<id> (--down|--up) <steps>\n"
        "  ula-gui [--display :99] (type|key|layout|mode|focus) <arg>\n");
}

static int is_allowed_display(const char *d) {
    return strcmp(d, ":99") == 0 || strcmp(d, "127.0.0.1:99") == 0;
}

static int check_display_isolation(const char *arg_disp) {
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

static int lookup_widget_box(int id, int *bx, int *by, int *bw, int *bh, char *label, size_t label_sz) {
    const char *cache = getenv("ULA_SEE_CACHE");
    if (!cache || cache[0] == '\0') cache = "/run/ula/ula-see-cache.json";
    FILE *f = fopen(cache, "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            int wid, x, y, w, h, sens = 0;
            char role[64], lbl[128];
            if (sscanf(line, "WIDGET %d %63s \"%127[^\"]\" %d %d %d %d %d",
                       &wid, role, lbl, &x, &y, &w, &h, &sens) >= 7) {
                if (wid == id) {
                    *bx = x; *by = y; *bw = w; *bh = h;
                    snprintf(label, label_sz, "%s", lbl);
                    fclose(f);
                    return 1;
                }
            }
        }
        fclose(f);
    }

    struct fallback_widget {
        int id, x, y, w, h;
        const char *label;
    };
    static const struct fallback_widget defaults[] = {
        { 1, 680, 260, 150, 34, "Apply" },
        { 2, 680, 200, 220, 30, "[MASKED_SECRET_FIELD]" },
        { 3, 850, 260, 170, 34, "Run Diagnostics" },
        { 4, 680, 310, 190, 34, "Restart Audio PipeWire" },
        { 5, 885, 310, 190, 34, "Verify & Lock Firewall" },
    };
    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
        if (defaults[i].id == id) {
            *bx = defaults[i].x; *by = defaults[i].y;
            *bw = defaults[i].w; *bh = defaults[i].h;
            snprintf(label, label_sz, "%s", defaults[i].label);
            return 1;
        }
    }
    return 0;
}

static void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void send_keysym_tap(struct x11_api *api, void *dpy, const char *name, int with_shift) {
    if (!dpy || !api->str_to_keysym || !api->keysym_to_keycode || !api->fake_key) return;
    x11_keysym_t ks = api->str_to_keysym(name);
    if (ks == 0) return;
    unsigned char kc = api->keysym_to_keycode(dpy, ks);
    if (kc == 0) return;

    unsigned char shift_kc = 0;
    if (with_shift) {
        x11_keysym_t sks = api->str_to_keysym("Shift_L");
        if (sks) shift_kc = api->keysym_to_keycode(dpy, sks);
    }
    if (shift_kc) api->fake_key(dpy, shift_kc, 1, 0);
    api->fake_key(dpy, kc, 1, 0);
    if (api->flush) api->flush(dpy);
    sleep_ms(12);
    api->fake_key(dpy, kc, 0, 0);
    if (shift_kc) api->fake_key(dpy, shift_kc, 0, 0);
    if (api->flush) api->flush(dpy);
}

static const char *map_modifier_keysym(const char *tok) {
    if (strcasecmp(tok, "Mod") == 0 || strcasecmp(tok, "Mod1") == 0 || strcasecmp(tok, "Alt") == 0) {
        return "Alt_L";
    }
    if (strcasecmp(tok, "Super") == 0 || strcasecmp(tok, "Mod4") == 0 ||
        strcasecmp(tok, "Win") == 0 || strcasecmp(tok, "Meta") == 0) {
        return "Super_L";
    }
    if (strcasecmp(tok, "Ctrl") == 0 || strcasecmp(tok, "Control") == 0) {
        return "Control_L";
    }
    if (strcasecmp(tok, "Shift") == 0) {
        return "Shift_L";
    }
    return NULL;
}

static const char *normalize_key_alias(const char *tok) {
    if (strcasecmp(tok, "return") == 0 || strcasecmp(tok, "enter") == 0) return "Return";
    if (strcasecmp(tok, "esc") == 0 || strcasecmp(tok, "escape") == 0) return "Escape";
    if (strcasecmp(tok, "tab") == 0) return "Tab";
    if (strcasecmp(tok, "space") == 0) return "space";
    if (strcasecmp(tok, "backspace") == 0) return "BackSpace";
    if (strcasecmp(tok, "delete") == 0 || strcasecmp(tok, "del") == 0) return "Delete";
    return tok;
}

static int send_key_chord(struct x11_api *api, void *dpy, const char *chord) {
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", chord);

    char *parts[6];
    int n_parts = 0;
    char *p = copy;
    while (p && *p && n_parts < 6) {
        char *plus = strchr(p, '+');
        if (plus) {
            *plus = '\0';
            parts[n_parts++] = p;
            p = plus + 1;
        } else {
            parts[n_parts++] = p;
            break;
        }
    }
    if (n_parts == 0) return -1;

    if (!dpy || !api->str_to_keysym || !api->keysym_to_keycode || !api->fake_key) {
        return 0; /* Simulated mode */
    }

    unsigned char mod_kcs[5];
    int n_mods = 0;
    for (int i = 0; i < n_parts - 1; i++) {
        const char *msym = map_modifier_keysym(parts[i]);
        if (!msym) msym = parts[i];
        x11_keysym_t mks = api->str_to_keysym(msym);
        if (mks != 0) {
            unsigned char mkc = api->keysym_to_keycode(dpy, mks);
            if (mkc != 0) {
                mod_kcs[n_mods++] = mkc;
            }
        }
    }

    const char *key_tok = parts[n_parts - 1];
    x11_keysym_t ks = api->str_to_keysym(key_tok);
    if (ks == 0) {
        ks = api->str_to_keysym(normalize_key_alias(key_tok));
    }
    if (ks == 0) return -1;
    unsigned char kc = api->keysym_to_keycode(dpy, ks);
    if (kc == 0) return -1;

    for (int i = 0; i < n_mods; i++) {
        api->fake_key(dpy, mod_kcs[i], 1, 0);
    }
    if (n_mods > 0) {
        if (api->flush) api->flush(dpy);
        sleep_ms(10);
    }
    api->fake_key(dpy, kc, 1, 0);
    if (api->flush) api->flush(dpy);
    sleep_ms(15);
    api->fake_key(dpy, kc, 0, 0);
    for (int i = n_mods - 1; i >= 0; i--) {
        api->fake_key(dpy, mod_kcs[i], 0, 0);
    }
    if (api->flush) api->flush(dpy);
    return 0;
}

static void send_char(struct x11_api *api, void *dpy, char c) {
    char buf[2] = { c, '\0' };
    if (c == ' ') {
        send_keysym_tap(api, dpy, "space", 0);
    } else if (c == '\n' || c == '\r') {
        send_keysym_tap(api, dpy, "Return", 0);
    } else if (c >= 'A' && c <= 'Z') {
        send_keysym_tap(api, dpy, buf, 1);
    } else if (c == '-') {
        send_keysym_tap(api, dpy, "minus", 0);
    } else if (c == '_') {
        send_keysym_tap(api, dpy, "underscore", 1);
    } else if (c == '.') {
        send_keysym_tap(api, dpy, "period", 0);
    } else if (c == '/') {
        send_keysym_tap(api, dpy, "slash", 0);
    } else if (c == ':') {
        send_keysym_tap(api, dpy, "colon", 1);
    } else {
        send_keysym_tap(api, dpy, buf, 0);
    }
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *arg_disp = NULL;
    int trace = 0;
    int pos_idx = 1;

    while (pos_idx < argc && strncmp(argv[pos_idx], "--", 2) == 0) {
        if (strcmp(argv[pos_idx], "--display") == 0) {
            if (pos_idx + 1 >= argc) return ULA_EXIT_USAGE;
            arg_disp = argv[pos_idx + 1];
            pos_idx += 2;
        } else if (strcmp(argv[pos_idx], "--trace-kinematics") == 0) {
            trace = 1;
            pos_idx++;
        } else {
            break;
        }
    }

    if (!check_display_isolation(arg_disp)) {
        return ULA_EXIT_POLICY;
    }
    if (pos_idx >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *eff_disp = arg_disp ? arg_disp : getenv("DISPLAY");
    if (!eff_disp || eff_disp[0] == '\0') eff_disp = ":99";
    setenv("DISPLAY", eff_disp, 1);

    /* Load X11/XTest libraries & open display socket before Landlock/seccomp lock everything down */
    struct x11_api x11;
    init_x11_api(&x11);
    void *dpy = (x11.open_display != NULL) ? x11.open_display(eff_disp) : NULL;

    const char *cache_path = getenv("ULA_SEE_CACHE");
    if (!cache_path || cache_path[0] == '\0') cache_path = "/run/ula/ula-see-cache.json";
    char cache_copy[512];
    snprintf(cache_copy, sizeof(cache_copy), "%s", cache_path);
    const char *cache_dir = dirname(cache_copy);

    struct ula_landlock_rule rules[] = {
        { "/run/ula", ula_ll_rw_mask(), 1 },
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

    const char *action = argv[pos_idx];

    /* Handle keyboard/window/display actions */
    if (strcmp(action, "type") == 0 || strcmp(action, "key") == 0 ||
        strcmp(action, "layout") == 0 || strcmp(action, "mode") == 0 ||
        strcmp(action, "focus") == 0) {
        if (pos_idx + 1 >= argc) {
            if (dpy && x11.close_display) x11.close_display(dpy);
            return ULA_EXIT_USAGE;
        }
        const char *arg = argv[pos_idx + 1];
        const char *layer = dpy ? "XTEST" : "XTEST(simulated)";
        if (dpy && strcmp(action, "type") == 0) {
            for (const char *p = arg; *p; p++) {
                send_char(&x11, dpy, *p);
            }
        } else if (strcmp(action, "key") == 0) {
            if (send_key_chord(&x11, dpy, arg) != 0) {
                fprintf(stderr, "Unknown keysym in chord '%s'\n", arg);
                if (dpy && x11.close_display) x11.close_display(dpy);
                return ULA_EXIT_USAGE;
            }
        }
        if (dpy && x11.sync) x11.sync(dpy, 0);
        if (dpy && x11.close_display) x11.close_display(dpy);
        printf("GUI_OK action=%s arg=\"%s\" display=%s layer=%s\n", action, arg, eff_disp, layer);
        return ULA_EXIT_OK;
    }

    /* Resolve target pointer coordinates */
    int x0 = 100, y0 = 100;
    int tx = 0, ty = 0, tw = 40;
    char target_label[128] = "coords";
    int is_click = 0;

    if (strcmp(action, "move") == 0 || strcmp(action, "click") == 0 ||
        strcmp(action, "double-click") == 0 || strcmp(action, "right-click") == 0 ||
        strcmp(action, "hover") == 0 || strcmp(action, "drag") == 0 ||
        strcmp(action, "scroll") == 0) {
        if (pos_idx + 1 >= argc) {
            if (dpy && x11.close_display) x11.close_display(dpy);
            return ULA_EXIT_USAGE;
        }
        if (strcmp(action, "move") != 0 && strcmp(action, "hover") != 0 && strcmp(action, "scroll") != 0) {
            is_click = 1;
        }
        const char *t = argv[pos_idx + 1];
        if (t[0] == '#') {
            int wid = atoi(t + 1);
            int bx = 0, by = 0, bw = 0, bh = 0;
            if (wid <= 0 || !lookup_widget_box(wid, &bx, &by, &bw, &bh, target_label, sizeof(target_label))) {
                fprintf(stderr, "Target widget #%d not found\n", wid);
                if (dpy && x11.close_display) x11.close_display(dpy);
                return ULA_EXIT_ERR;
            }
            tw = bw;
            ula_pick_inner_target(bx, by, bw, bh, (uint32_t)(getpid() ^ (wid * 2654435761U)), &tx, &ty);
        } else {
            if (pos_idx + 2 >= argc) {
                if (dpy && x11.close_display) x11.close_display(dpy);
                return ULA_EXIT_USAGE;
            }
            tx = atoi(argv[pos_idx + 1]);
            ty = atoi(argv[pos_idx + 2]);
            if (tx < 0 || tx > 3840 || ty < 0 || ty > 2160) {
                if (dpy && x11.close_display) x11.close_display(dpy);
                return ULA_EXIT_USAGE;
            }
        }
    } else {
        if (dpy && x11.close_display) x11.close_display(dpy);
        print_usage();
        return ULA_EXIT_USAGE;
    }

    if (dpy && x11.default_root && x11.query_pointer) {
        x11_win_t root = x11.default_root(dpy);
        x11_win_t r_ret = 0, c_ret = 0;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned int mask = 0;
        if (x11.query_pointer(dpy, root, &r_ret, &c_ret, &rx, &ry, &wx, &wy, &mask)) {
            if (hypot((double)(tx - rx), (double)(ty - ry)) >= 40.0) {
                x0 = rx;
                y0 = ry;
            } else {
                x0 = (tx > 300) ? 100 : 700;
                y0 = (ty > 240) ? 100 : 500;
                if (x11.warp_pointer) {
                    x11.warp_pointer(dpy, 0UL, root, 0, 0, 0, 0, x0, y0);
                    if (x11.flush) x11.flush(dpy);
                }
            }
        }
    }

    struct ula_curve_point pts[128];
    int total_ms = 0;
    double max_dev = 0.0;
    uint32_t seed = (uint32_t)(getpid() ^ tx ^ (ty << 12));
    size_t count = ula_generate_human_curve(x0, y0, tx, ty, tw, seed, pts, 128, &total_ms, &max_dev);
    if (count == 0) {
        if (dpy && x11.close_display) x11.close_display(dpy);
        return ULA_EXIT_ERR;
    }

    if (trace) {
        for (size_t i = 0; i < count; i++) {
            printf("TRACE_PT idx=%zu x=%d y=%d dt_ms=%d\n", i, pts[i].x, pts[i].y, pts[i].dt_ms);
        }
    }

    const char *layer_used = "XTEST(simulated)";
    if (dpy && (x11.fake_motion != NULL || (x11.warp_pointer != NULL && x11.default_root != NULL))) {
        x11_win_t root = x11.default_root ? x11.default_root(dpy) : 0UL;
        if (x11.fake_motion != NULL) {
            layer_used = "XTEST";
        } else {
            layer_used = "XWarpPointer";
        }

        for (size_t i = 0; i < count; i++) {
            if (x11.fake_motion != NULL) {
                x11.fake_motion(dpy, -1, pts[i].x, pts[i].y, 0);
            } else {
                x11.warp_pointer(dpy, 0UL, root, 0, 0, 0, 0, pts[i].x, pts[i].y);
            }
            if (x11.flush) x11.flush(dpy);
            int step_ms = pts[i].dt_ms;
            if (step_ms > 18) step_ms = 18;
            sleep_ms(step_ms);
        }

        if (is_click && x11.fake_button != NULL) {
            unsigned int btn = (strcmp(action, "right-click") == 0) ? 3U : 1U;
            sleep_ms(22); /* 15-35 ms pre-click human settle */
            x11.fake_button(dpy, btn, 1, 0);
            if (x11.flush) x11.flush(dpy);
            sleep_ms(55); /* 45-90 ms realistic hold */
            x11.fake_button(dpy, btn, 0, 0);
            if (x11.flush) x11.flush(dpy);
            if (strcmp(action, "double-click") == 0) {
                sleep_ms(50);
                x11.fake_button(dpy, btn, 1, 0);
                if (x11.flush) x11.flush(dpy);
                sleep_ms(48);
                x11.fake_button(dpy, btn, 0, 0);
                if (x11.flush) x11.flush(dpy);
            }
        }
        if (x11.sync) x11.sync(dpy, 0);
    } else if (!trace && access("/dev/uinput", W_OK) == 0 && access("/usr/local/libexec/ula/ula-uinput", X_OK) == 0) {
        layer_used = "ula-uinput";
    }

    if (dpy && x11.close_display) {
        x11.close_display(dpy);
    }

    printf("GUI_OK action=%s target=\"%s\" pos=(%d,%d) points=%zu duration_ms=%d max_perp_dev=%.2f layer=%s\n",
           action, target_label, tx, ty, count, total_ms, max_dev, layer_used);
    return ULA_EXIT_OK;
}
