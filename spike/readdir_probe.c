/* SPDX-License-Identifier: Apache-2.0 */
/* M0 spike: show how readdir() behaves on a path (open flags, raw read size, entries). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const char *p = (argc > 1) ? argv[1] : "/dev";
    int fd = open(p, O_RDONLY);
    if (fd < 0) {
        printf("open: %s\n", strerror(errno));
        return 1;
    }
    char buf[4096];
    ssize_t n = read(fd, buf, sizeof(buf));
    printf("raw read on dir fd: %zd (%s)\n", n, n < 0 ? strerror(errno) : "ok");
    (void)close(fd);
    DIR *d = opendir(p);
    if (d == NULL) {
        printf("opendir: %s\n", strerror(errno));
        return 1;
    }
    int count = 0;
    struct dirent *e;
    errno = 0;
    while ((e = readdir(d)) != NULL) {
        if (count < 5) {
            printf("  %s\n", e->d_name);
        }
        count++;
    }
    printf("entries=%d errno=%d (%s)\n", count, errno, strerror(errno));
    (void)closedir(d);
    return 0;
}
