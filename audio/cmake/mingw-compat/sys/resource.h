#pragma once

/* LiquidDSP's process timer expects the POSIX getrusage call on MinGW. */
#include <errno.h>
#include <sys/time.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#define RUSAGE_SELF 0

struct rusage {
    struct timeval ru_utime;
    struct timeval ru_stime;
};

static inline struct timeval kmaudio_filetime_duration(FILETIME time)
{
    ULARGE_INTEGER value;
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    const struct timeval result = {
        (long)(value.QuadPart / 10000000),
        (long)((value.QuadPart % 10000000) / 10)
    };
    return result;
}

static inline int getrusage(int who, struct rusage* usage)
{
    FILETIME creation, exit, kernel, user;
    if (who != RUSAGE_SELF || usage == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
        errno = EIO;
        return -1;
    }

    usage->ru_utime = kmaudio_filetime_duration(user);
    usage->ru_stime = kmaudio_filetime_duration(kernel);
    return 0;
}
