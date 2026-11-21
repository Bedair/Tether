/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Corpus replay driver: runs a libFuzzer target over files without libFuzzer, so the fuzz corpus
 * is checked with gcc + AddressSanitizer + UBSan on hosts without clang.
 * Usage: fuzz_x_replay FILE_OR_DIR...
 */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REPLAY_MAX_INPUT (1u << 20)

static int run_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        (void)fprintf(stderr, "replay: cannot open %s\n", path);
        return 1;
    }
    uint8_t *buf = malloc(REPLAY_MAX_INPUT);
    if (buf == NULL) {
        (void)fclose(f);
        return 1;
    }
    size_t n = fread(buf, 1, REPLAY_MAX_INPUT, f);
    (void)fclose(f);
    /* Copy into an exact-size allocation so ASan catches reads past the input. */
    uint8_t *exact = malloc(n > 0 ? n : 1);
    if (exact == NULL) {
        free(buf);
        return 1;
    }
    memcpy(exact, buf, n);
    free(buf);
    (void)LLVMFuzzerTestOneInput(exact, n);
    free(exact);
    return 0;
}

int main(int argc, char **argv)
{
    long count = 0;
    for (int i = 1; i < argc; i++) {
        struct stat st;
        if (stat(argv[i], &st) != 0) {
            (void)fprintf(stderr, "replay: %s does not exist\n", argv[i]);
            return 1;
        }
        if (!S_ISDIR(st.st_mode)) {
            if (run_file(argv[i]) != 0) {
                return 1;
            }
            count++;
            continue;
        }
        DIR *d = opendir(argv[i]);
        if (d == NULL) {
            return 1;
        }
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') {
                continue;
            }
            char p[4096];
            int k = snprintf(p, sizeof(p), "%s/%s", argv[i], e->d_name);
            if (k < 0 || (size_t)k >= sizeof(p)) {
                continue;
            }
            if (run_file(p) != 0) {
                (void)closedir(d);
                return 1;
            }
            count++;
        }
        (void)closedir(d);
    }
    (void)printf("replay: %ld input(s), no crash\n", count);
    return 0;
}
