/* standalone.c - runs a harness without a fuzzing engine (rehosted builds).
 *
 *   harness FILE|DIR...            run these inputs once (reproduce, regression)
 *   harness -runs=N [DIR|FILE...]  then N random mutations of them
 *   -artifact_prefix=P             where the input that crashed is written
 *
 * The options match libFuzzer's. There is no coverage feedback: use libFuzzer
 * or AFL++ for real campaigns. */
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_LEN 4096
#define MAX_SEEDS 256

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
__attribute__((weak)) int LLVMFuzzerInitialize(int *argc, char ***argv);

static uint8_t current[MAX_LEN];
static size_t current_len;
static char artifact[1024] = "crash-input";
static uint8_t *seeds[MAX_SEEDS];
static size_t seed_len[MAX_SEEDS];
static unsigned n_seeds;

static void save_on_crash(int sig)
{
    int fd = open(artifact, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        if (write(fd, current, current_len) == (ssize_t)current_len) {
            static const char msg[] = "crashing input saved\n";
            (void)!write(2, msg, sizeof msg - 1);
        }
        close(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

/* A copy of exactly the right size, so that reading past it is caught. */
static void run_one(const uint8_t *data, size_t len)
{
    uint8_t *exact = malloc(len ? len : 1);
    if (!exact) {
        exit(2);
    }
    memcpy(exact, data, len);
    memcpy(current, data, len);
    current_len = len;
    (void)LLVMFuzzerTestOneInput(exact, len);
    free(exact);
}

static void load(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;
        while (d && (e = readdir(d)) != NULL) {
            if (e->d_name[0] != '.') {
                char child[1024];
                snprintf(child, sizeof child, "%s/%s", path, e->d_name);
                load(child);
            }
        }
        if (d) {
            closedir(d);
        }
        return;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    uint8_t buf[MAX_LEN];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    run_one(buf, n);
    if (n_seeds < MAX_SEEDS && (seeds[n_seeds] = malloc(n ? n : 1)) != NULL) {
        memcpy(seeds[n_seeds], buf, n);
        seed_len[n_seeds++] = n;
    }
}

static uint32_t rnd(uint32_t below)
{
    static uint64_t x = 0x9E3779B97F4A7C15u;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return (uint32_t)(x % below);
}

static size_t mutate(uint8_t *buf)
{
    size_t n = 0;
    if (n_seeds && rnd(4)) {
        unsigned s = rnd(n_seeds);
        n = seed_len[s];
        memcpy(buf, seeds[s], n);
    }
    for (unsigned changes = 1 + rnd(8); changes; changes--) {
        static const uint8_t edge[] = {0, 1, 0x7F, 0x80, 0xFF, '\n', '\r', ' ', '0', 'A'};
        switch (rnd(5)) {
        case 0: /* append */
            for (unsigned k = 1 + rnd(32); k && n < MAX_LEN; k--) {
                buf[n++] = (uint8_t)rnd(256);
            }
            break;
        case 1: /* cut */
            if (n) {
                n = rnd((uint32_t)n);
            }
            break;
        case 2: /* flip a bit */
            if (n) {
                buf[rnd((uint32_t)n)] ^= (uint8_t)(1u << rnd(8));
            }
            break;
        default: /* boundary value */
            if (n) {
                buf[rnd((uint32_t)n)] = edge[rnd(sizeof edge)];
            }
            break;
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    unsigned long runs = 0;

    signal(SIGABRT, save_on_crash);
    signal(SIGSEGV, save_on_crash);
    signal(SIGBUS, save_on_crash);
    signal(SIGFPE, save_on_crash);
    signal(SIGILL, save_on_crash);
    if (LLVMFuzzerInitialize) {
        (void)LLVMFuzzerInitialize(&argc, &argv);
    }
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "-artifact_prefix=", 17) == 0) {
            snprintf(artifact, sizeof artifact, "%scrash-input", argv[i] + 17);
        }
    }
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "-runs=", 6) == 0) {
            runs = strtoul(argv[i] + 6, NULL, 10);
        } else if (argv[i][0] != '-') {
            load(argv[i]);
        }
    }
    for (unsigned long r = 0; r < runs; r++) {
        uint8_t buf[MAX_LEN];
        size_t n = mutate(buf);
        run_one(buf, n);
    }
    printf("%lu random runs, %u seed inputs: no crash\n", runs, n_seeds);
    return 0;
}
