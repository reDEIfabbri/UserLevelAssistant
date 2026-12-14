#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-uinput move <dx> <dy> [--dry-run]\n"
        "  ula-uinput curve-move <dx> <dy> [--target-width <W>] [--dry-run]\n"
        "  ula-uinput click <left|middle|right> [--dry-run]\n"
        "  ula-uinput scroll <steps> [--dry-run]\n"
        "Pointer only: keyboard input (type/key) is refused because uinput key\n"
        "events reach the kernel VT console (other ttys, SysRq, Ctrl+Alt+Del)\n"
        "regardless of ID_SEAT/LIBINPUT_IGNORE_DEVICE. Use ula-gui type/key (XTest on :99).\n");
}

static void emit_ev(int fd, uint16_t type, uint16_t code, int32_t val) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = val;
    if (write(fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) {
        perror("ula-uinput: write event");
    }
}

static void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    int dry_run = 0;
    int target_w = 40;

    for (int i = 1; i < argc; i++) {
        if (strstr(argv[i], "/dev/input/") != NULL) {
            fprintf(stderr, "SECURITY_DENY: ula-uinput never accesses /dev/input/event* devices\n");
            return ULA_EXIT_POLICY;
        }
        if (strcmp(argv[i], "--dry-run") == 0) dry_run = 1;
        if (strcmp(argv[i], "--target-width") == 0 && i + 1 < argc) {
            target_w = atoi(argv[++i]);
        }
    }

    const char *sub = argv[1];

    /* Pointer-only device: never register or emit EV_KEY keyboard codes. */
    if (strcmp(sub, "type") == 0 || strcmp(sub, "key") == 0) {
        fprintf(stderr, "POLICY_DENY: ula-uinput is pointer-only; keyboard events would reach the "
                        "kernel VT console. Use 'ula-gui %s' (XTest on :99) instead.\n", sub);
        return ULA_EXIT_POLICY;
    }

    struct ula_landlock_rule rules[] = {
        { "/dev/uinput", ula_ll_rw_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, 1) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL) != 0) {
        return ULA_EXIT_ERR;
    }

    if (strcmp(sub, "curve-move") == 0 || strcmp(sub, "move") == 0) {
        if (argc < 4) return ULA_EXIT_USAGE;
        int dx = atoi(argv[2]);
        int dy = atoi(argv[3]);

        struct ula_curve_point pts[128];
        int total_ms = 0;
        double max_dev = 0.0;
        size_t n = ula_generate_human_curve(
            0, 0, dx, dy, target_w, (uint32_t)(getpid() ^ dx ^ dy),
            pts, 128, &total_ms, &max_dev);
        if (n == 0) return ULA_EXIT_ERR;

        if (!dry_run) {
            int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                fprintf(stderr, "UNAVAILABLE: cannot open /dev/uinput: %s\n", strerror(errno));
                return ULA_EXIT_UNAVAIL;
            }
            (void)ioctl(fd, UI_SET_EVBIT, EV_SYN);
            (void)ioctl(fd, UI_SET_EVBIT, EV_KEY);
            (void)ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
            (void)ioctl(fd, UI_SET_EVBIT, EV_REL);
            (void)ioctl(fd, UI_SET_RELBIT, REL_X);
            (void)ioctl(fd, UI_SET_RELBIT, REL_Y);

            struct uinput_setup usetup;
            memset(&usetup, 0, sizeof(usetup));
            usetup.id.bustype = BUS_VIRTUAL;
            /* Hardcoded seat-ula IDs matching /etc/udev/rules.d/90-ula.rules */
            usetup.id.vendor  = 0xffff;
            usetup.id.product = 0x0099;
            snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "ula-virtual-seat-pointer");
            (void)ioctl(fd, UI_DEV_SETUP, &usetup);
            (void)ioctl(fd, UI_DEV_CREATE);

            int px = 0, py = 0;
            for (size_t i = 0; i < n; i++) {
                int rdx = pts[i].x - px;
                int rdy = pts[i].y - py;
                px = pts[i].x;
                py = pts[i].y;
                if (rdx != 0) emit_ev(fd, EV_REL, REL_X, rdx);
                if (rdy != 0) emit_ev(fd, EV_REL, REL_Y, rdy);
                emit_ev(fd, EV_SYN, SYN_REPORT, 0);
                sleep_ms(pts[i].dt_ms);
            }
            (void)ioctl(fd, UI_DEV_DESTROY);
            close(fd);
        }

        printf("%s action=%s dx=%d dy=%d points=%zu duration_ms=%d max_perp_dev=%.2f vendor=0xffff product=0x0099 seat=seat-ula\n",
               dry_run ? "UINPUT_DRYRUN" : "UINPUT_OK", sub, dx, dy, n, total_ms, max_dev);
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "click") == 0 || strcmp(sub, "scroll") == 0) {
        if (dry_run) {
            printf("UINPUT_DRYRUN action=%s arg=\"%s\"\n", sub, argv[2]);
            return ULA_EXIT_OK;
        }
        /* No button or wheel events are emitted yet: do not report success. */
        fprintf(stderr, "UNAVAILABLE: '%s' is not implemented yet\n", sub);
        return ULA_EXIT_UNAVAIL;
    }

    print_usage();
    return ULA_EXIT_USAGE;
}
