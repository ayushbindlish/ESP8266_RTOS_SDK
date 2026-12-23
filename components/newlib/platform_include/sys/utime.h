#ifndef _SYS_UTIME_H
#define _SYS_UTIME_H

/* Replaces the header of the toolchain, which does not declare utime() */

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

struct utimbuf {
    time_t actime;   /* access time */
    time_t modtime;  /* modification time */
};

int utime(const char *path, const struct utimbuf *times);

#ifdef __cplusplus
}
#endif

#endif /* _SYS_UTIME_H */
