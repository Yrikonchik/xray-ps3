/*
 * PS3-STUB: <sys/stat.h> compatibility for the ppu newlib.
 *
 * The ppu newlib only declares lstat() on SPU/RTEMS/Cygwin and does not
 * provide an implementation. The PS3 XMB filesystem has no symlinks, so
 * lstat() is implemented in terms of stat() in posix_ps3_stub.c.
 */
#ifndef PS3_COMPAT_SYS_STAT_H
#define PS3_COMPAT_SYS_STAT_H

#include_next <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

int lstat(const char* path, struct stat* buf);

#ifdef __cplusplus
}
#endif

#endif
