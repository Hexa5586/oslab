/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_SYS_STAT_H
#define OSLAB_MGBA_SYS_STAT_H
#include <sys/types.h>
struct stat {
  unsigned long st_dev, st_ino;
  mode_t st_mode;
  unsigned long st_nlink;
  unsigned int st_uid, st_gid;
  unsigned long st_rdev;
  off_t st_size;
  long st_blksize, st_blocks;
  long st_atime, st_mtime, st_ctime;
};
int stat(const char *path, struct stat *result);
int fstat(int fd, struct stat *result);
int mkdir(const char *path, mode_t mode);
int chmod(const char *path, mode_t mode);
int fchmod(int fd, mode_t mode);
#define S_IFMT 00170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_ISDIR(mode) (((mode) & S_IFMT) == S_IFDIR)
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)
#endif
