/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_TIME_H
#define OSLAB_MGBA_TIME_H
#include <stddef.h>
typedef long time_t;
typedef long clock_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
#define CLOCKS_PER_SEC 1000000L
time_t time(time_t *result);
time_t mktime(struct tm *value);
clock_t clock(void);
struct tm *localtime(const time_t *value);
struct tm *localtime_r(const time_t *value, struct tm *result);
size_t strftime(char *buffer, size_t size, const char *format, const struct tm *time_value);
#endif
