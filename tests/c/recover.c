/* ula-recover without root and without its tools: names and types, damaged map
 * files, what leaves testdisk's log and the found files, the disks below a
 * device, and the supervisor (stop, full target, too many files, a killed
 * supervisor). Argument: an empty directory. Exit 0 = as specified. */
#define main recover_main
#include "../../helpers/tier_c/ula-recover.c"
#undef main

static int bad;
static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "we");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}

static struct progress map(const char *dir, const char *text, uint64_t total) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/m", dir);
    put(path, text);
    return read_map(path, total);
}

static struct job job;

static int start(const char *script, const char *files_dir, int seconds) {
    static char bin[256];
    char *argv[] = { "sh", "-c", (char *)script, NULL };
    struct ula_landlock_rule rule = { job.dir, ula_ll_rw_mask(), 0 };
    if (ula_tool_find("sh", bin, sizeof(bin)) != 0) exit(2);
    struct ula_tool t = { .bin = bin, .argv = argv, .rules = &rule, .n_rules = 1, .hold_fd = -1, .timeout_s = 60 };
    total_s = seconds;
    if (lock_job(&job) != 0) return -1;
    return run_job(&job, "image", &t, files_dir);
}

static int state_is(const char *want) {
    char path[PATH_MAX], text[512], v[32];
    snprintf(path, sizeof(path), "%s/state", job.dir);
    read_small(path, text, sizeof(text));
    return field(text, "state", v, sizeof(v)) == 0 && strcmp(v, want) == 0;
}

static int wait_free(void) {
    for (int i = 0; i < 100 && is_running(&job); i++) usleep(100000);
    return !is_running(&job);
}

/* The size of a file that a running tool lets grow; two equal ones: it is dead. */
static int still_writes(const char *path) {
    struct stat a, b;
    if (stat(path, &a) != 0) return 0;
    usleep(500000);
    return stat(path, &b) == 0 && b.st_size != a.st_size;
}

int main(int argc, char **argv) {
    char path[PATH_MAX], cmd[PATH_MAX + 200];
    if (argc != 2 || !realpath(argv[1], path) || !FMT_OK(root_dir, sizeof(root_dir), "%s", path) || chmod(root_dir, 0700) != 0) return 2;
    if (!freopen("/dev/null", "w", stdout)) return 2;
    umask(077);
    test_mode = 1;
    reserve = 0;

    expect("names", valid_name("old_disk-1") && !valid_name("") && !valid_name("-x") && !valid_name("a/b") && !valid_name("..") && !valid_name("a b") &&
                        !valid_name("123456789012345678901234567890123"));
    expect("the default types are valid", valid_types(default_types));
    expect("only listed types", valid_types("jpg,pdf") && !valid_types("") && !valid_types("jpg,") && !valid_types("everything") && !valid_types("jpg,wholespace") &&
                                    !valid_types("jpg,,pdf") && !valid_types("JPG") && !valid_types("jpg pdf"));
    char script[1024];
    photorec_script("jpg,7z", script, sizeof(script));
    expect("photorec's script", strcmp(script, "partition_none,options,fileopt,everything,disable,jpg,enable,7z,enable,wholespace,search") == 0);
    photorec_script("jpg,png,gif,tif,riff,mov,mkv,mp3,ogg,flac,pdf,doc,zip,txt,sqlite,psd,xcf,7z,rar,gz,tar,bz2,orf,raf", script, sizeof(script));
    expect("every type fits", strstr(script, "raf,enable,wholespace,search") != NULL);

    struct progress p = map(root_dir, "# c\n# command\n0x0 ? 1\n0x0 0x1000 +\n0x1000 0x200 -\n0x1200 0x200 /\n0x1400 0xC00 *\n0x2000 0x1000 ?\n", 0x4000);
    expect("map file", p.valid && p.rescued == 0x1000 && p.bad == 0x400 && p.pending == 0xC00 + 0x1000 + 0x1000);
    static const char *const damaged[] = { "", "# only\n", "0x0 ?\n0x0 0x9000 +\n", "0x0 ?\n0x10 0x10 +\n", "0x0 ?\n0x0 0x10 X\n", "0x0 ?\n0x0 0x10 +\nrubbish\n",
                                           "0x0 ?\n0x0 0xffffffffffffffff +\n0xffffffffffffffff 0x10 +\n", "0x0 ?\n0x0 0x100 +\n0x80 0x100 +\n" };
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        p = map(root_dir, damaged[i], 0x4000);
        expect("a damaged map file", !p.valid && p.rescued == 0 && p.bad == 0);
    }

    struct row rows[8];
    int n = parse_rows("Disk x - 209 MB / 200 MiB - CHS 26 255 63\n     Partition\t\t\tStart        End    Size in sectors\n"
                       " 1 P Linux                    0  32 33     7 197 62     122880 [SECRET 1 2 3]\n     ext4 blocksize=1024\n"
                       " 2 * FAT32 LBA                8  40 33    14  97 51     100000 [X]\n     FAT16, blocksize=2048\n", rows, 8);
    expect("rows of a DOS table", n == 2 && rows[0].start == 2048 && rows[0].size == 122880 && strcmp(rows[0].type, "Linux") == 0 && strcmp(rows[0].fs, "ext4") == 0 &&
                                      rows[1].start == 131072 && strcmp(rows[1].type, "FAT32_LBA") == 0 && strcmp(rows[1].fs, "FAT16") == 0);
    snprintf(path, sizeof(path), "%s/l", root_dir);
    put(path, "search in the header\n     Fake  1 2 3\nsearch_part()\nDisk x - 1 MB - CHS 26 255 63\n     Linux filesys. data         2048     124927     122880 [SECRET]\n"
              "     ext4 blocksize=1024, 62 MB / 60 MiB\n     Linux filesys. data         2048     124927     122880 [SECRET]\n     MS Data   131072  229375  98304\n"
              "     Bad\033;`id`   300000  300010  11 [x]\nDirectory /\n     secret name 1 2 3\ninterface_write()\n 1 P Fake   5 6 7\n");
    char *log = search_log(path);
    n = log ? parse_rows(log, rows, 8) : -1;
    expect("rows of the search, without labels, directory listings and duplicates",
           n == 3 && rows[0].start == 2048 && strcmp(rows[0].fs, "ext4") == 0 && rows[1].start == 131072 && rows[1].fs[0] == '\0' && !strpbrk(rows[2].type, "\033;`["));
    put(path, "nothing\n");
    expect("no search, no rows", search_log(path) == NULL && search_log("/nonexistent") == NULL);
    expect("rows are limited", parse_rows(" A 1 2 3\n A 2 3 4\n A 3 4 5\n", rows, 2) == 2);

    struct ext_count ext[3];
    size_t used;
    uint64_t bytes;
    snprintf(cmd, sizeof(cmd), "cd '%s' && mkdir -p f/rec.1 f/rec.2 f/other && cd f/rec.1 && touch a.jpg b.JPG 'Secret Title.pdf' 'x.my secret' noext report.xml x.toolongext "
                               "&& touch ../rec.2/c.jpg ../other/d.jpg && ln -s /etc/passwd e.jpg", root_dir);
    if (system(cmd) != 0) return 2;
    snprintf(path, sizeof(path), "%s/f", root_dir);
    uint64_t total = count_files(path, ext, 3, &used, &bytes);
    uint64_t sum = 0;
    for (size_t i = 0; i < used; i++) sum += ext[i].n;
    int plain = used <= 3;
    for (size_t i = 0; i < used; i++) plain = plain && strcspn(ext[i].ext, " .") == strlen(ext[i].ext) && !strstr(ext[i].ext, "secret");
    expect("found files are only counted", total == 7 && sum == 7 && plain);

    struct ula_disks a = { .n = 1, .name = { "sda" } }, b = { .n = 2, .name = { "sdb", "sda" } }, c = { .n = 1, .name = { "sdc" } }, none = { .n = 0 };
    expect("the same disk", shares_disk(&a, &b) == 1 && shares_disk(&a, &c) == 0 && shares_disk(&a, &none) == -1);
    c.more = 1;
    expect("an incomplete list is no proof", shares_disk(&a, &c) == -1);

    if (open_job(&job, "run", 1) != ULA_EXIT_OK) return 2;
    expect("a finished run", start("exit 0", NULL, 20) == ULA_EXIT_OK && state_is("finished") && wait_free());
    expect("a failed tool", start("exit 1", NULL, 20) == ULA_EXIT_ERR && state_is("failed") && wait_free());
    snprintf(cmd, sizeof(cmd), "while :; do echo x >> %s/grow; done", job.dir);
    snprintf(path, sizeof(path), "%s/grow", job.dir);
    expect("a long run goes on", start(cmd, NULL, 1) == ULA_EXIT_ERR && is_running(&job) && state_is("running") && still_writes(path));
    expect("only one run", start("exit 0", NULL, 1) == -1);
    expect("stop", do_stop("run") == ULA_EXIT_OK && state_is("stopped") && !is_running(&job) && !still_writes(path));
    reserve = UINT64_MAX;
    expect("a full target ends the run", start(cmd, NULL, 20) == ULA_EXIT_ERR && state_is("no_space") && wait_free() && !still_writes(path));
    reserve = 0;
    snprintf(cmd, sizeof(cmd), "cd %s && mkdir many && i=0; while [ $i -le %d ]; do mkdir many/rec.$i; i=$((i+1)); done; sleep 50", job.dir, MAX_FILES / 500);
    snprintf(path, sizeof(path), "%s/many", job.dir);
    expect("too many files end the run", start(cmd, path, 40) == ULA_EXIT_ERR && state_is("too_many_files") && wait_free());

    /* The lock is free only after the tool is gone, also if the supervisor dies. */
    snprintf(cmd, sizeof(cmd), "while :; do echo x >> %s/grow2; done", job.dir);
    snprintf(path, sizeof(path), "%s/grow2", job.dir);
    while (waitpid(-1, NULL, 0) > 0) { /* wait for the earlier supervisors, so that only the next one is left */
    }
    expect("another long run", start(cmd, NULL, 1) == ULA_EXIT_ERR && still_writes(path));
    pid_t sup = 0;
    snprintf(cmd, sizeof(cmd), "/proc/self/task/%d/children", (int)getpid());
    char kids[64];
    if (read_small(cmd, kids, sizeof(kids)) > 0) sup = (pid_t)atoi(kids);
    if (sup > 1) {
        kill(sup, SIGKILL);
        waitpid(sup, NULL, 0);
        expect("the tool dies with its supervisor", wait_free() && !still_writes(path));
    } else {
        fprintf(stderr, "NOTE the kernel does not list child processes: a killed supervisor was not tested\n");
        do_stop("run");
    }
    return bad;
}
