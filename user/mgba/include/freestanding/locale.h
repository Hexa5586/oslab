/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_LOCALE_H
#define OSLAB_MGBA_LOCALE_H
typedef const char *locale_t;
struct lconv;
struct lconv *localeconv(void);
locale_t setlocale(int category, const char *locale);
#define LC_ALL 0
#define LC_CTYPE 1
#define LC_NUMERIC 2
#define LC_TIME 3
#define LC_COLLATE 4
#define LC_MONETARY 5
#endif
