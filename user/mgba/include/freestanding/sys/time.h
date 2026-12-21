/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_SYS_TIME_H
#define OSLAB_MGBA_SYS_TIME_H
#include <sys/types.h>
struct timeval { long tv_sec; long tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };
int gettimeofday(struct timeval *value, void *timezone);
int futimes(int fd, const struct timeval times[2]);
#endif
