/* pidof.c - Print the Process IDs of all processes with the given names.
 *
 * Copyright 2012 Andreas Heck <aheck@gmx.de>
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 *
 * http://refspecs.linuxfoundation.org/LSB_4.1.0/LSB-Core-generic/LSB-Core-generic/pidof.html

USE_PIDOF(NEWTOY(pidof, "so:xS:qcwt", TOYFLAG_BIN))

config PIDOF
  bool "pidof"
  default y
  help
    usage: pidof [-cqsx] [-o omitpid[,omitpid...]] [-S SEP] [NAME...]

    Print the PIDs of all processes with the given names, highest PID first.
    A NAME without a slash is compared with the command name (argv[0] without
    its directory) and the name of the executable; a NAME with a slash with
    the path of the executable, or with an argv[0] equal to it or to its last
    component.

    -c	Skip processes with a different root directory
    -o	Omit PID(s) (%PPID is the parent of pidof)
    -q	Quiet: no output, only the exit status
    -S	Separate the PIDs with SEP instead of a space
    -s	Single shot, only return one pid
    -t	Accepted and ignored (threads are not listed)
    -w	Accepted and ignored (kernel threads are not listed)
    -x	Match shell scripts too (the process whose name is the script)
*/

#define FOR_pidof
#include "toys.h"

GLOBALS(
  char *S, *o;
)

struct proc {
  int pid;
  char *argv0, *argv1, *comm, *exe;
};

static int pidcmp(const void *a, const void *b)
{
  return ((struct proc *)b)->pid - ((struct proc *)a)->pid;
}

// Is an argument of the process (argv[0] or the script name) the NAME
static int arg_is(char *name, char *arg)
{
  char *base = getbasename(name);

  if (base == name) return !strcmp(getbasename(arg), name);

  return !strcmp(arg, name) || (!strchr(arg, '/') && !strcmp(arg, base));
}

static int match(struct proc *p, char *name)
{
  struct stat st1, st2;
  char *base = getbasename(name), *s;

  if (arg_is(name, p->argv0)) return 1;
  if (p->exe) {
    if (base == name) {
      if (!strcmp(getbasename(p->exe), name)) return 1;
    } else if (!strcmp(p->exe, name)) return 1;
  }
  // A path to an existing file also matches the process running that file
  if (base != name && !stat(name, &st1)) {
    sprintf(toybuf, "/proc/%d/exe", p->pid);
    if (!stat(toybuf, &st2) && same_file(&st1, &st2)) return 1;
  }
  // -x: a script is run by its interpreter, the kernel names the process
  // after the script (comm), and the script is argv[1]
  if (FLAG(x) && p->argv1 && p->comm) {
    int len = strlen(p->comm);

    s = getbasename(p->argv1);
    if ((len<15 ? !strcmp(p->comm, s) : !strncmp(p->comm, s, 15))
        && arg_is(name, p->argv1)) return 1;
  }

  return 0;
}

static int omitted(int pid)
{
  char *list, *tok, *sp;
  int hit = 0;

  if (!TT.o) return 0;
  list = xstrdup(TT.o);
  for (tok = strtok_r(list, ",", &sp); tok && !hit; tok = strtok_r(0, ",", &sp))
    hit = !strcmp(tok, "%PPID") ? pid == getppid() : atoi(tok) == pid;
  free(list);

  return hit;
}

void pidof_main(void)
{
  struct proc *procs = 0;
  struct dirent *entry;
  struct stat root;
  char **name;
  char *sep = TT.S ? : " ";
  int i, n = 0, found = 0;
  DIR *dp;

  if (!(dp = opendir("/proc"))) perror_exit("no /proc");
  if (FLAG(c)) stat("/proc/self/root", &root);
  while ((entry = readdir(dp))) {
    struct proc *p;
    struct stat st;
    off_t len = sizeof(toybuf);
    char *cmd, path[64], buf[64], exe[1024];
    int pid = atoi(entry->d_name);

    if (pid<1) continue;
    sprintf(path, "/proc/%d/cmdline", pid);
    if (!(cmd = readfileat(AT_FDCWD, path, toybuf, &len)) || !len) continue;
    // Skip the processes in another root (stat fails: not ours to compare)
    if (FLAG(c)) {
      sprintf(path, "/proc/%d/root", pid);
      if (stat(path, &st) || !same_file(&st, &root)) continue;
    }
    if (!(n&63)) procs = xrealloc(procs, (n+64)*sizeof(*procs));
    p = procs+n++;
    memset(p, 0, sizeof(*p));
    p->pid = pid;
    p->argv0 = xstrdup(cmd);
    if (strlen(cmd)+1 < len) p->argv1 = xstrdup(cmd+strlen(cmd)+1);

    len = sizeof(buf);
    sprintf(path, "/proc/%d/comm", pid);
    if ((cmd = readfileat(AT_FDCWD, path, buf, &len))) {
      if (len && cmd[len-1]=='\n') cmd[--len] = 0;
      p->comm = xstrdup(cmd);
    }
    sprintf(path, "/proc/%d/exe", pid);
    if (0<(i = readlink(path, exe, sizeof(exe)-1))) {
      exe[i] = 0;
      p->exe = xstrdup(exe);
    }
  }
  closedir(dp);
  qsort(procs, n, sizeof(*procs), pidcmp);

  for (name = toys.optargs; *name && !(FLAG(s) && found); name++) {
    for (i = 0; i<n; i++) {
      if (!match(procs+i, *name) || omitted(procs[i].pid)) continue;
      if (!FLAG(q)) xprintf("%s%d", found ? sep : "", procs[i].pid);
      found++;
      if (FLAG(s)) break;
    }
  }
  if (found && !FLAG(q)) xputc('\n');
  toys.exitval = !found;
}
