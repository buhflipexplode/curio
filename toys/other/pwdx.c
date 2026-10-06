/* pwdx.c - report current directory of a process.
 *
 * Copyright 2013 Lukasz Skalski <l.skalski@partner.samsung.com>
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: messages follow the procps-ng pwdx(1) manual page and the
 * reference program's observable behaviour.

USE_PWDX(NEWTOY(pwdx, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config PWDX
  bool "pwdx"
  default y
  help
    usage: pwdx [-V] PID...

    Print working directory of processes listed on command line.
*/

#define FOR_pwdx
#include "toys.h"

static const char *usage_text =
"\n"
"Usage:\n"
" pwdx [options] pid...\n"
"\n"
"Options:\n"
" -h, --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see pwdx(1).\n";

void pwdx_main(void)
{
  char **argv = toys.argv+1;
  int i, n = toys.optc, npids = 0;
  char **pids = xmalloc((n+1)*sizeof(char *));

  for (i = 0; i<n; i++) {
    char *a = argv[i];

    if (!strcmp(a, "--")) {
      for (i++; i<n; i++) pids[npids++] = argv[i];
      break;
    }
    if (a[0] == '-' && a[1]) {
      if (!strcmp(a, "-V") || !strcmp(a, "--version")) {
        xputs("pwdx from curio");
        return;
      }
      if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
        fputs(usage_text, stdout);
        return;
      }
      if (a[1] == '-') fprintf(stderr, "%s: unrecognized option '%s'\n", toys.which->name, a);
      else fprintf(stderr, "%s: invalid option -- '%c'\n", toys.which->name, a[1]);
      fputs(usage_text, stderr);
      toys.exitval = 1;
      return;
    }
    pids[npids++] = a;
  }
  if (!npids) {
    fputs(usage_text, stderr);
    toys.exitval = 1;
    return;
  }

  for (i = 0; i<npids; i++) {
    char *e, path[64];
    long pid = strtol(pids[i], &e, 10);
    int len;

    if (*e || e == pids[i] || pid < 1) {
      fprintf(stderr, "%s: invalid process id: %s\n", toys.which->name, pids[i]);
      toys.exitval = 1;
      return;
    }
    sprintf(path, "/proc/%ld/cwd", pid);
    if ((len = readlink(path, toybuf, sizeof(toybuf)-1)) < 0) {
      fprintf(stderr, "%ld: %s\n", pid, errno == ENOENT || errno == ESRCH ?
              "No such process" : strerror(errno));
      toys.exitval = 1;
      continue;
    }
    toybuf[len] = 0;
    printf("%ld: %s\n", pid, toybuf);
  }
}
