/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_STDLIB_H
#define OSLAB_MGBA_STDLIB_H
#include <stddef.h>
typedef struct { int quot; int rem; } div_t;
div_t div(int numerator, int denominator);
void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *pointer, size_t size);
void free(void *pointer);
char *getenv(const char *name);
_Noreturn void abort(void);
long strtol(const char *text, char **end, int base);
unsigned long strtoul(const char *text, char **end, int base);
long long strtoll(const char *text, char **end, int base);
unsigned long long strtoull(const char *text, char **end, int base);
float strtof(const char *text, char **end);
double strtod(const char *text, char **end);
double atof(const char *text);
int atoi(const char *text);
long atol(const char *text);
int abs(int value);
long labs(long value);
long long llabs(long long value);
void qsort(void *base, size_t count, size_t size,
           int (*compare)(const void *, const void *));
#endif
