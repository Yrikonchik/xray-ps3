/*
 * PS3-STUB: POSIX entry points that the ppu newlib declares but does not
 * implement (verified with ppu-nm over $PS3DEV/ppu/lib: none of clock_gettime,
 * sysconf, symlink, geteuid or getpwuid is defined there).
 *
 * They are needed at link time by xrCore and must not lie about what they do:
 *   clock_gettime  real: CLOCK_MONOTONIC from the PowerPC timebase,
 *                       CLOCK_REALTIME from sysGetCurrentTime()
 *   sysconf        real page size / PPU hardware thread count, -1 otherwise
 *   lstat          falls back to stat: the PS3 XMB filesystem has no symlinks
 *   symlink/readlink  always fail: the PS3 XMB filesystem has no symlinks
 *   execvp/waitpid there is no process execution on the PS3
 *   geteuid/pwuid  there are no user accounts on the PS3; report a single
 *                  fixed user so xrCore's log banner has something to print
 */
#include <errno.h>
#include <pwd.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/stat.h>
#include <sys/systime.h>
#include <sys/wait.h>

/* The Cell PPU page size and the number of PPU hardware threads user code can
 * use; both are fixed by the hardware. */
#define PS3_PAGE_SIZE 4096
#define PS3_HW_THREADS 2

int clock_gettime(clockid_t clock_id, struct timespec* tp)
{
    if (tp == NULL)
    {
        errno = EINVAL;
        return -1;
    }

    if (clock_id == CLOCK_MONOTONIC)
    {
        /* Read the counter once so seconds and nanoseconds belong together. */
        static u64 frequency = 0;
        if (frequency == 0)
        {
            frequency = sysGetTimebaseFrequency();
            if (frequency == 0)
                frequency = 1;
        }

        const u64 timebase = __builtin_ppc_get_timebase();
        tp->tv_sec = (time_t)(timebase / frequency);
        tp->tv_nsec = (long)(((timebase % frequency) * 1000000000ull) / frequency);
        return 0;
    }

    if (clock_id == CLOCK_REALTIME)
    {
        u64 seconds = 0;
        u64 nanoseconds = 0;
        if (sysGetCurrentTime(&seconds, &nanoseconds) != 0)
        {
            errno = EINVAL;
            return -1;
        }

        tp->tv_sec = (time_t)seconds;
        tp->tv_nsec = (long)nanoseconds;
        return 0;
    }

    /* Everything else (CLOCK_PROCESS_CPUTIME_ID, CLOCK_THREAD_CPUTIME_ID, ...)
     * is not available; fall back to the wall clock rather than failing, since
     * callers only use these for rough timing. */
    u64 seconds = 0;
    u64 nanoseconds = 0;
    if (sysGetCurrentTime(&seconds, &nanoseconds) != 0)
    {
        errno = EINVAL;
        return -1;
    }

    tp->tv_sec = (time_t)seconds;
    tp->tv_nsec = (long)nanoseconds;
    return 0;
}

long sysconf(int name)
{
    switch (name)
    {
    case _SC_PAGESIZE: /* newlib defines _SC_PAGE_SIZE as an alias of this */
        return PS3_PAGE_SIZE;

    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return PS3_HW_THREADS;

    case _SC_OPEN_MAX:
        return 64;

    default:
        errno = EINVAL;
        return -1;
    }
}

int symlink(const char* target, const char* link_path)
{
    (void)target;
    (void)link_path;

    /* PS3-STUB: no symlink support on the PS3 filesystem. */
    errno = EPERM;
    return -1;
}

int lstat(const char* path, struct stat* buf)
{
    /* PS3: no symlinks exist on the console filesystem. */
    return stat(path, buf);
}

ssize_t readlink(const char* path, char* buf, size_t buflen)
{
    (void)path;
    (void)buf;
    (void)buflen;

    /* PS3-STUB: no symlink support on the PS3 filesystem. */
    errno = EPERM;
    return -1;
}

int execvp(const char* file, char* const argv[])
{
    (void)file;
    (void)argv;

    /* PS3-STUB: there is no process execution on the PS3. */
    errno = EPERM;
    return -1;
}

pid_t waitpid(pid_t pid, int* status, int options)
{
    (void)pid;
    (void)status;
    (void)options;

    /* PS3-STUB: there are no child processes to wait for. */
    errno = ECHILD;
    return -1;
}

uid_t geteuid(void)
{
    return 0;
}

gid_t getegid(void)
{
    return 0;
}

struct passwd* getpwuid(uid_t uid)
{
    (void)uid;

    static char name[] = "ps3";
    static char gecos[] = "PlayStation 3 user";
    static char dir[] = "/dev_hdd0";
    static char shell[] = "/";
    static struct passwd entry;

    entry.pw_name = name;
    entry.pw_passwd = name;
    entry.pw_uid = 0;
    entry.pw_gid = 0;
    entry.pw_comment = name;
    entry.pw_gecos = gecos;
    entry.pw_dir = dir;
    entry.pw_shell = shell;
    return &entry;
}
