/* RubyGPU: Linux-only dev_t helpers, unused on iOS (no DRM render node). */
#ifndef _RUBYGPU_SYS_SYSMACROS_H
#define _RUBYGPU_SYS_SYSMACROS_H
#define major(dev) 0
#define minor(dev) 0
#define makedev(ma, mi) 0
#endif