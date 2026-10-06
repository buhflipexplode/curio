/* killall.c - Send signal (default: TERM) to all processes with given names.
 *
 * Copyright 2012 Andreas Heck <aheck@gmx.de>
 * SPDX-License-Identifier: 0BSD
 *
 * http://refspecs.linuxfoundation.org/LSB_4.1.0/LSB-Core-generic/LSB-Core-generic/killall.html
 *
 * Rewritten for Phase 3: the options and messages follow the killall(1)
 * manual page of psmisc and were checked against the reference program's
 * behaviour, not its source.

USE_KILLALL(NEWTOY(killall, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config KILLALL
  bool "killall"
  default y
  help
    usage: killall [-eIgiqrvw] [-s SIGNAL|-SIGNAL] [-u USER] [-o|-y TIME]
                   [-Z REGEXP] [-n PID] [--] NAME...
           killall -l | -V

    Send a signal (default: TERM) to all processes with the given names.

    -e  Require an exact match for very long names
    -I  Ignore case when matching names
    -g  Kill the process group instead of the process
    -i  Ask for confirmation before killing
    -l  List the signal names
    -o  Only processes older than TIME (a number and one of smhdwMy)
    -q  Do not print complaints
    -r  NAME is an extended regular expression
    -s  Send this signal instead of SIGTERM (also -SIGNAL)
    -u  Only processes of this user
    -v  Report each signal sent
    -V  Show the version
    -w  Wait until the processes are dead
    -y  Only processes younger than TIME
    -Z  Only processes whose security context matches REGEXP
    -n  Only processes in the same namespaces as PID (accepted)
*/

#define FOR_killall
#include "toys.h"
#include <getopt.h>

static const char *usage_text =
"Usage: killall [OPTION]... [--] NAME...\n"
"       killall -l, --list\n"
"       killall -V, --version\n"
"\n"
"  -e,--exact          require exact match for very long names\n"
"  -I,--ignore-case    case insensitive process name match\n"
"  -g,--process-group  kill process group instead of process\n"
"  -y,--younger-than   kill processes younger than TIME\n"
"  -o,--older-than     kill processes older than TIME\n"
"  -i,--interactive    ask for confirmation before killing\n"
"  -l,--list           list all known signal names\n"
"  -q,--quiet          don't print complaints\n"
"  -r,--regexp         interpret NAME as an extended regular expression\n"
"  -s,--signal SIGNAL  send this signal instead of SIGTERM\n"
"  -u,--user USER      kill only process(es) running as USER\n"
"  -v,--verbose        report if the signal was successfully sent\n"
"  -V,--version        display version information\n"
"  -w,--wait           wait for processes to die\n"
"  -n,--ns PID         match processes that belong to the same namespaces\n"
"                      as PID\n"
"  -Z,--context REGEXP kill only process(es) having context\n"
"                      (must precede other arguments)\n"
"\n";

static struct {
  int e, I, g, i, q, r, v, w, sig, hasuser, hasctx;
  uid_t uid;
  long long older, younger;
  regex_t ctx;
} K;

static void usage(char *msg)
{
  if (msg) fprintf(stderr, "%s\n", msg);
  fputs(usage_text, stderr);
  toys.exitval = 1;
  xexit();
}

static void list_names(void)
{
  int i, col = 0;

  for (i = 1; i<32; i++) {
    char *name = i == 29 ? "POLL" : num_to_sig(i);
    int len;

    if (!name) continue;
    len = strlen(name);
    if (col && col+1+len >= 80) {
      xputc('\n');
      col = 0;
    }
    if (col) {
      xputc(' ');
      col++;
    }
    xputsn(name);
    col += len;
  }
  xputc('\n');
}

// "1h", "30m", "2d1h": a sum of number+unit pieces, in seconds
static long long parse_time(char *s)
{
  long long total = 0;

  if (!*s) usage("Invalid time format");
  while (*s) {
    char *end;
    long long n = strtoll(s, &end, 10), mult;

    if (end == s) usage("Invalid time format");
    switch (*end) {
      case 's': mult = 1; break;
      case 'm': mult = 60; break;
      case 'h': mult = 3600; break;
      case 'd': mult = 86400; break;
      case 'w': mult = 7*86400; break;
      case 'M': mult = 30*86400; break;
      case 'y': mult = 365*86400; break;
      default: usage("Invalid time format"); mult = 0;
    }
    total += n*mult;
    s = end+1;
  }

  return total;
}

struct proc {
  int pid, pgid;
  uid_t uid;
  char *name;
  long long start;
};

static int pid_cmp(const void *a, const void *b)
{
  return ((struct proc *)a)->pid - ((struct proc *)b)->pid;
}

static struct proc *read_procs(int *count)
{
  DIR *dir = opendir("/proc");
  struct dirent *de;
  struct proc *list = 0;
  int n = 0, cap = 0;

  if (!dir) perror_exit("/proc");
  while ((de = readdir(dir))) {
    char path[64], *s, *e;
    struct proc p;
    struct stat st;
    int pid = atoi(de->d_name);
    long long start;

    if (pid < 1 || strspn(de->d_name, "0123456789") != strlen(de->d_name))
      continue;
    sprintf(path, "/proc/%d/stat", pid);
    if (!(s = readfile(path, toybuf, sizeof(toybuf)))) continue;
    if (!(s = strchr(s, '(')) || !(e = strrchr(s, ')'))) continue;
    memset(&p, 0, sizeof(p));
    p.pid = pid;
    p.name = xstrndup(s+1, e-s-1);
    if (sscanf(e+2, "%*c %*d %d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %lld",
               &p.pgid, &start) != 2) {
      free(p.name);
      continue;
    }
    p.start = start;
    sprintf(path, "/proc/%d", pid);
    if (!stat(path, &st)) p.uid = st.st_uid;

    // a name cut at 15 characters: take the full one from the command line
    if (strlen(p.name) >= 15) {
      char *cmd;

      sprintf(path, "/proc/%d/cmdline", pid);
      if ((cmd = readfile(path, toybuf, sizeof(toybuf)))) {
        int k;
        char *arg = cmd;

        // argv[0], or the script name after an interpreter
        for (k = 0; k<2 && *arg; k++) {
          char *base = strrchr(arg, '/');

          base = base ? base+1 : arg;
          if (!strncmp(base, p.name, 15)) {
            free(p.name);
            p.name = xstrdup(base);
            break;
          }
          arg += strlen(arg)+1;
        }
      }
    }
    if (n == cap) list = xrealloc(list, (cap = cap ? cap*2 : 256)*sizeof(p));
    list[n++] = p;
  }
  closedir(dir);
  qsort(list, n, sizeof(*list), pid_cmp);
  *count = n;

  return list;
}

void killall_main(void)
{
  static struct option lopts[] = {
    {"exact", 0, 0, 'e'}, {"ignore-case", 0, 0, 'I'},
    {"process-group", 0, 0, 'g'}, {"younger-than", 1, 0, 'y'},
    {"older-than", 1, 0, 'o'}, {"interactive", 0, 0, 'i'},
    {"list", 0, 0, 'l'}, {"quiet", 0, 0, 'q'}, {"regexp", 0, 0, 'r'},
    {"signal", 1, 0, 's'}, {"user", 1, 0, 'u'}, {"verbose", 0, 0, 'v'},
    {"version", 0, 0, 'V'}, {"wait", 0, 0, 'w'}, {"ns", 1, 0, 'n'},
    {"context", 1, 0, 'Z'}, {"help", 0, 0, 'h'}, {0, 0, 0, 0}
  };
  char **names = 0, **argv = toys.argv;
  int argc = toys.optc+1, i, nn = 0, c, np, *found, self = getpid();
  struct proc *procs;
  struct { int pid; } *killed = 0;
  int nkilled = 0;
  regex_t *res = 0;
  long long now_ticks = 0;
  long hz = sysconf(_SC_CLK_TCK);
  double up = 0;

  K.sig = SIGTERM;
  // signals may be given as -SIGNAL anywhere; take them out before getopt
  for (i = 1; i<argc; i++) {
    char *a = argv[i];
    int j, isopt = 0;

    if (!strcmp(a, "--")) break;
    if (a[0] != '-' || !a[1] || a[1] == '-') {
      // arguments of -s -u -o -y -n -Z are skipped
      continue;
    }
    for (j = 1; a[j]; j++) if (strchr("sSuoyn", a[j]) && j == strlen(a)-1) isopt = 1;
    if (isopt) { i++; continue; }
    if (strspn(a+1, "0123456789") == strlen(a+1) ||
        (strlen(a+1) > 1 && strspn(a+1, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-") == strlen(a+1))) {
      if ((K.sig = sig_to_num(a+1)) < 0) {
        fprintf(stderr, "%s: unknown signal; killall -l lists signals.\n", a+1);
        toys.exitval = 1;
        return;
      }
      memmove(argv+i, argv+i+1, (argc-i)*sizeof(char *));
      argc--;
      i--;
    }
  }

  optind = 1;
  opterr = 0;
  while ((c = getopt_long(argc, argv, "eIgy:o:ilqrs:u:vVwn:Z:h", lopts, 0)) != -1) {
    switch (c) {
      case 'e': K.e = 1; break;
      case 'I': K.I = 1; break;
      case 'g': K.g = 1; break;
      case 'y': K.younger = parse_time(optarg); break;
      case 'o': K.older = parse_time(optarg); break;
      case 'i': K.i = 1; break;
      case 'l': list_names(); return;
      case 'q': K.q = 1; break;
      case 'r': K.r = 1; break;
      case 's':
        if ((K.sig = sig_to_num(optarg)) < 0) {
          fprintf(stderr, "%s: unknown signal; killall -l lists signals.\n",
                  optarg);
          toys.exitval = 1;
          return;
        }
        break;
      case 'u': {
        struct passwd *pw = getpwnam(optarg);

        if (!pw) {
          fprintf(stderr, "Cannot find user %s\n", optarg);
          toys.exitval = 1;
          return;
        }
        K.uid = pw->pw_uid;
        K.hasuser = 1;
        break;
      }
      case 'v': K.v = 1; break;
      case 'V':
        fputs("killall (curio)\n", stderr);
        return;
      case 'w': K.w = 1; break;
      case 'n': break;
      case 'Z':
        if (regcomp(&K.ctx, optarg, REG_EXTENDED|REG_NOSUB)) {
          fprintf(stderr, "Bad regular expression: %s\n", optarg);
          toys.exitval = 1;
          return;
        }
        K.hasctx = 1;
        break;
      default: usage(0);
    }
  }
  for (i = optind; i<argc; i++) {
    names = xrealloc(names, (nn+1)*sizeof(char *));
    names[nn++] = argv[i];
  }
  if (!nn) usage(0);

  if (K.r) {
    res = xmalloc(nn*sizeof(*res));
    for (i = 0; i<nn; i++) {
      int rc = regcomp(&res[i], names[i],
                       REG_EXTENDED|REG_NOSUB|(K.I ? REG_ICASE : 0));

      if (rc) {
        regerror(rc, &res[i], toybuf, sizeof(toybuf));
        fprintf(stderr, "killall: Bad regular expression: %s\n", names[i]);
        toys.exitval = 1;
        return;
      }
    }
  }

  procs = read_procs(&np);
  if (K.older || K.younger) {
    char *s = readfile("/proc/uptime", toybuf, sizeof(toybuf));

    if (s) up = atof(s);
    now_ticks = (long long)(up*hz);
  }
  found = xzalloc(nn*sizeof(int));
  for (i = 0; i<nn; i++) {
    int j, ok = 1, pgids_n = 0;
    int *pgids = xmalloc((np+1)*sizeof(int));
    struct stat want;
    int havestat = strchr(names[i], '/') && !stat(names[i], &want);

    for (j = 0; j<np; j++) {
      struct proc *p = procs+j;
      int match;
      long long age;

      if (p->pid == self) continue;
      if (strchr(names[i], '/')) {
        struct stat st;

        sprintf(toybuf, "/proc/%d/exe", p->pid);
        match = havestat && !stat(toybuf, &st) && st.st_dev == want.st_dev &&
          st.st_ino == want.st_ino;
      } else if (K.r) match = !regexec(&res[i], p->name, 0, 0, 0);
      else if (K.I) match = !strcasecmp(names[i], p->name);
      else match = !strcmp(names[i], p->name);
      if (!match) continue;
      if (K.hasuser && p->uid != K.uid) continue;
      if (K.hasctx) {
        char *ctx;

        sprintf(toybuf, "/proc/%d/attr/current", p->pid);
        ctx = readfile(toybuf, toybuf, sizeof(toybuf));
        if (!ctx || regexec(&K.ctx, ctx, 0, 0, 0)) continue;
      }
      if (K.older || K.younger) {
        age = (now_ticks-p->start)/hz;
        if (K.older && age < K.older) continue;
        if (K.younger && age > K.younger) continue;
      }
      if (K.g) {
        int k;

        for (k = 0; k<pgids_n; k++) if (pgids[k] == p->pgid) break;
        if (k < pgids_n) continue;
        pgids[pgids_n++] = p->pgid;
      }
      found[i] = 1;
      if (K.i) {
        char ans[16];

        if (K.g) fprintf(stderr, "Kill %s(pgid %d) ? (y/N) ", p->name, p->pgid);
        else fprintf(stderr, "Kill %s(%d) ? (y/N) ", p->name, p->pid);
        if (!fgets(ans, sizeof(ans), stdin) || (*ans != 'y' && *ans != 'Y'))
          continue;
      }
      if (kill(K.g ? -p->pgid : p->pid, K.sig)) {
        if (!K.q) {
          if (K.g) fprintf(stderr, "%s(pgid %d): %s\n", p->name, p->pgid, strerror(errno));
          else fprintf(stderr, "%s(%d): %s\n", p->name, p->pid, strerror(errno));
        }
        ok = 0;
      } else {
        if (K.v) {
          if (K.g) fprintf(stderr, "Killed %s(pgid %d) with signal %d\n", p->name, p->pgid, K.sig);
          else fprintf(stderr, "Killed %s(%d) with signal %d\n", p->name, p->pid, K.sig);
        }
        killed = xrealloc(killed, (nkilled+1)*sizeof(*killed));
        killed[nkilled++].pid = K.g ? -p->pgid : p->pid;
      }
    }
    free(pgids);
    if (!ok) toys.exitval = 1;
  }
  for (i = 0; i<nn; i++) {
    if (!found[i]) {
      toys.exitval = 1;
      if (!K.q) fprintf(stderr, "%s: no process found\n", names[i]);
    }
  }
  if (K.w) {
    for (;;) {
      int alive = 0;

      for (i = 0; i<nkilled; i++)
        if (kill(killed[i].pid, 0) != -1 || errno != ESRCH) alive++;
      if (!alive) break;
      msleep(100);
    }
  }
}
