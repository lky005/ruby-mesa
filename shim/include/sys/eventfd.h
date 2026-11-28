#ifndef _SYS_EVENTFD_H_
#define _SYS_EVENTFD_H_

/* Build-only shim: the Linux DRM backend is compiled but never used on XNU. */
int eventfd(unsigned int initval, int flags);

#endif /* _SYS_EVENTFD_H_ */