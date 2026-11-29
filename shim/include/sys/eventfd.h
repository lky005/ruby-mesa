#ifndef _SYS_EVENTFD_H_
#define _SYS_EVENTFD_H_

#include <errno.h>

typedef unsigned long long eventfd_t;

#define EFD_SEMAPHORE 1
#define EFD_CLOEXEC 02000000
#define EFD_NONBLOCK 00004000

#ifdef RUBY_HOST_BUILD
/* Native pregen only: the Linux DRM backend is compiled but never run. */
static inline int eventfd(unsigned int initval, int flags)
{
    (void)initval;
    (void)flags;
    errno = ENOSYS;
    return -1;
}

static inline int eventfd_write(int fd, eventfd_t value)
{
    (void)fd;
    (void)value;
    errno = ENOSYS;
    return -1;
}

static inline int eventfd_read(int fd, eventfd_t *value)
{
    (void)fd;
    (void)value;
    errno = ENOSYS;
    return -1;
}
#else
/* iOS trees provide their own definitions in rubygpu_drm_stub.c. */
int eventfd(unsigned int initval, int flags);
int eventfd_write(int fd, eventfd_t value);
int eventfd_read(int fd, eventfd_t *value);
#endif

#endif /* _SYS_EVENTFD_H_ */