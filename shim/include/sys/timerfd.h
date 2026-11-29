#ifndef _RUBYGPU_SYS_TIMERFD_H
#define _RUBYGPU_SYS_TIMERFD_H

#include <errno.h>
#include <time.h>

#ifndef __itimerspec_defined
struct itimerspec {
    struct timespec it_interval;
    struct timespec it_value;
};
#define __itimerspec_defined 1
#endif

#define TFD_CLOEXEC 02000000
#define TFD_NONBLOCK 00004000
#define TFD_TIMER_ABSTIME 1
#define TFD_TIMER_CANCEL_ON_SET 2

#ifdef RUBY_HOST_BUILD
/* Native pregen only: the Linux DRM backend is compiled but never run. */
static inline int timerfd_create(int clockid, int flags)
{
    (void)clockid;
    (void)flags;
    errno = ENOSYS;
    return -1;
}

static inline int timerfd_settime(int fd, int flags,
                                  const struct itimerspec *new_value,
                                  struct itimerspec *old_value)
{
    (void)fd;
    (void)flags;
    (void)new_value;
    (void)old_value;
    errno = ENOSYS;
    return -1;
}

static inline int timerfd_gettime(int fd, struct itimerspec *curr_value)
{
    (void)fd;
    (void)curr_value;
    errno = ENOSYS;
    return -1;
}
#else
int timerfd_create(int clockid, int flags);
int timerfd_settime(int fd, int flags,
                    const struct itimerspec *new_value,
                    struct itimerspec *old_value);
int timerfd_gettime(int fd, struct itimerspec *curr_value);
#endif

#endif /* _RUBYGPU_SYS_TIMERFD_H */