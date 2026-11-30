#pragma once

/* Process CPU accounting for LiquidDSP's POSIX timer on MinGW. */
#include <errno.h>
#include <sys/time.h>
#include <windows.h>

#define RUSAGE_SELF 0

struct rusage {
    struct timeval ru_utime;
    struct timeval ru_stime;
};

static inline struct timeval kmkgstv_timeval(FILETIME duration)
{
    ULARGE_INTEGER ticks;
    ticks.LowPart = duration.dwLowDateTime;
    ticks.HighPart = duration.dwHighDateTime;
    struct timeval seconds;
    seconds.tv_sec = (long)(ticks.QuadPart / 10000000ULL);
    seconds.tv_usec = (long)(ticks.QuadPart / 10ULL % 1000000ULL);
    return seconds;
}

static inline int getrusage(int who, struct rusage* time)
{
    if (who != RUSAGE_SELF || !time) {
        errno = EINVAL;
        return -1;
    }
    FILETIME created, ended, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user)) {
        errno = EIO;
        return -1;
    }
    time->ru_utime = kmkgstv_timeval(user);
    time->ru_stime = kmkgstv_timeval(kernel);
    return 0;
}
