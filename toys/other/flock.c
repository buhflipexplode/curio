/* flock.c - manage advisory file locks
 *
 * Copyright 2015 The Android Open Source Project

USE_FLOCK(NEWTOY(flock, "^<1c:nsux[-sux]", TOYFLAG_USR|TOYFLAG_BIN))

config FLOCK
  bool "flock"
  default y
  help
    usage: flock [-sxun] FD | FILE [-c CMD | CMD [ARGS...]]

    Manage advisory file locks.

    -c CMD	Run command via sh -c while holding lock
    -s	Shared lock
    -x	Exclusive lock (default)
    -u	Unlock
    -n	Non-blocking: fail rather than wait for the lock
*/

#define FOR_flock
#include "toys.h"

#include <sys/file.h>

GLOBALS(
  char *c;
)

void flock_main(void)
{
  int fd, op;

  if (FLAG(u)) op = LOCK_UN;
  else op = FLAG(s) ? LOCK_SH : LOCK_EX;
  if (FLAG(n)) op |= LOCK_NB;

  if (toys.optc == 1 && !FLAG(c)) {
    fd = xstrtol(*toys.optargs, NULL, 10);
    if (flock(fd, op)) {
      if ((op & LOCK_NB) && errno == EAGAIN) toys.exitval = 1;
      else perror_exit("flock");
    }
    return;
  }

  fd = open(*toys.optargs, O_RDONLY|O_CREAT, 0666);
  if (fd == -1 && (errno == EISDIR || errno == EACCES))
    fd = open(*toys.optargs, O_RDONLY);
  if (fd == -1) perror_exit("cannot open '%s'", *toys.optargs);

  if (flock(fd, op)) {
    if ((op & LOCK_NB) && errno == EAGAIN) {
      toys.exitval = 1;
      return;
    }
    perror_exit("flock");
  }

  if (FLAG(c)) {
    char *shargs[] = {"/bin/sh", "-c", TT.c, 0};
    toys.exitval = xrun(shargs);
  } else if (toys.optc == 3 && !strcmp(toys.optargs[1], "-c")) {
    char *shargs[] = {"/bin/sh", "-c", toys.optargs[2], 0};
    toys.exitval = xrun(shargs);
  } else {
    toys.exitval = xrun(toys.optargs + 1);
  }
}
