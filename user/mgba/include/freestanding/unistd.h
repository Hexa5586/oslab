/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_UNISTD_H
#define OSLAB_MGBA_UNISTD_H
#include <sys/types.h>
ssize_t read(int fd, void *buffer, size_t count);
ssize_t write(int fd, const void *buffer, size_t count);
int close(int fd);
char *getcwd(char *buffer, size_t size);
int unlink(const char *path);
long lseek(int fd, long offset, int whence);
int usleep(unsigned int microseconds);
unsigned int sleep(unsigned int seconds);
#endif
