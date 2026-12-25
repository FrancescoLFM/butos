/*
 * touch [-acm] [-d date | -r file | -t [[CC]YY]MMDDhhmm[.SS]] file...
 * Sets the access and modification times (default: now), creating missing
 * files unless -c. -a/-m change only one of the two times.
 */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#include "cu.h"

#define USAGE "touch [-acm] [-d date | -r file | -t [[CC]YY]MMDDhhmm[.SS]] file..."

int main(int argc, char *argv[])
{
    int c, no_create = 0, only_a = 0, only_m = 0, status = 0, have_time = 0;
    time_t when = 0;
    struct stat ref;

    while ((c = getopt(argc, argv, "acd:fmr:t:")) != -1) {
        switch (c) {
        case 'a': only_a = 1; break;
        case 'c': no_create = 1; break;
        case 'f': break;
        case 'm': only_m = 1; break;
        case 'd':
            if (cu_parse_date(optarg, &when) < 0)
                errx(1, "invalid date format '%s'", optarg);
            have_time = 1;
            break;
        case 't':
            if (cu_parse_stamp(optarg, &when) < 0)
                errx(1, "invalid date format '%s'", optarg);
            have_time = 1;
            break;
        case 'r':
            if (stat(optarg, &ref) < 0)
                err(1, "%s", optarg);
            when = ref.st_mtime;
            have_time = 2;
            break;
        default: cu_usage(1, USAGE);
        }
    }
    if (optind >= argc)
        cu_usage(1, USAGE);
    if (!only_a && !only_m)
        only_a = only_m = 1;
    if (!have_time)
        when = time(NULL);

    for (int i = optind; i < argc; i++) {
        const char *path = argv[i];
        struct stat st;
        struct utimbuf ut;

        if (stat(path, &st) < 0) {
            int fd;
            if (errno != ENOENT || no_create) {
                if (errno != ENOENT)
                    warn("%s", path);
                status = errno != ENOENT;
                continue;
            }
            fd = open(path, O_WRONLY | O_CREAT, 0666);
            if (fd < 0) {
                warn("%s", path);
                status = 1;
                continue;
            }
            close(fd);
            if (!have_time)
                continue;
            if (stat(path, &st) < 0) {
                warn("%s", path);
                status = 1;
                continue;
            }
        }
        ut.actime = only_a ? when : st.st_atime;
        ut.modtime = only_m ? when : st.st_mtime;
        if (have_time == 2 && only_a)
            ut.actime = ref.st_atime;
        if (utime(path, (!have_time && only_a && only_m) ? NULL : &ut) < 0) {
            warn("%s", path);
            status = 1;
        }
    }
    return cu_finish(status);
}
