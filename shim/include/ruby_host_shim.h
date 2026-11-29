#ifndef RUBY_HOST_SHIM_H
#define RUBY_HOST_SHIM_H

/* Native pregen compiles the Linux kmod backend but never runs it; this
 * Darwin stub satisfies the perf-session code path. */
#include <errno.h>
#include <sched.h>
#include <sys/types.h>

static inline int sched_setscheduler(pid_t pid, int policy,
                                     const struct sched_param *param)
{
    (void)pid;
    (void)policy;
    (void)param;
    errno = ENOSYS;
    return -1;
}

#endif /* RUBY_HOST_SHIM_H */