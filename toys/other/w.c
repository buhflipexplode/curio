/* w.c - show who is logged on and what they are doing
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: written from the procps-ng w(1) manual page and the reference
 * program's observable output (checked against it in a container).

USE_W(NEWTOY(w, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config W
  bool "w"
  default y
  help
    usage: w [-chusfoip] [USER]

    Show who is logged on and what they are doing.

    -c  Container uptime in the header
    -h  No header
    -u  Ignore the current process username (list every login)
    -s  Short format (no login time, JCPU or PCPU)
    -f  Show the remote host field
    -o  Old style output
    -i  Show the IP address instead of the host name
    -p  Show the PIDs in WHAT
*/

#define FOR_w
#include "toys.h"
#include <getopt.h>
#include <arpa/inet.h>
#include <sys/sysmacros.h>

static const char *usage_text =
"\n"
"Usage:\n"
" w [options] [user]\n"
"\n"
"Options:\n"
" -c, --container     show container uptime\n"
" -h, --no-header     do not print header\n"
" -u, --no-current    ignore current process username\n"
" -s, --short         short format\n"
" -f, --from          show remote hostname field\n"
" -o, --old-style     old style output\n"
" -i, --ip-addr       display IP address instead of hostname (if possible)\n"
" -p, --pids          show the PID(s) of processes in WHAT\n"
"\n"
"     --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see w(1).\n";

static struct {
  int c, h, u, s, f, o, i, p;
} W;

static long hz;

// "%5.2fs", "mm:ss ", "hh:mmm" or "Ndays" in six columns
static void fmt_idle(char *out, long sec, int old)
{
  if (sec < 60) sprintf(out, "%5.2fs", (double)sec);
  else if (sec < 3600) sprintf(out, old ? "%2ld:%02ldm" : "%2ld:%02ld ", sec/60, sec%60);
  else if (sec < 2*86400) sprintf(out, old ? "%2ld:%02ld " : "%2ld:%02ldm", sec/3600, sec/60%60);
  else sprintf(out, "%ldday%s", sec/86400, sec/86400 > 1 ? "s" : "");
}

static void fmt_cpu(char *out, long ticks)
{
  long sec = ticks/hz;

  if (sec < 60) sprintf(out, "%.2fs", (double)ticks/hz);
  else if (sec < 3600) sprintf(out, "%ld:%02ld", sec/60, sec%60);
  else sprintf(out, "%ldm", sec/60);
}

struct pinfo {
  int pid, tty, tpgid, pgrp;
  long cpu, own;
  char *cmd;
};

static char *cmdline(int pid, char *comm)
{
  char path[64], *s;
  int fd, len, i;

  sprintf(path, "/proc/%d/cmdline", pid);
  if ((fd = open(path, O_RDONLY)) < 0) return xstrdup(comm);
  len = read(fd, toybuf, sizeof(toybuf)-1);
  close(fd);
  if (len < 1) return xstrdup(comm);
  toybuf[len] = 0;
  for (i = 0; i<len-1; i++) if (!toybuf[i]) toybuf[i] = ' ';
  s = xstrdup(toybuf);

  return s;
}

static int read_stat(int pid, struct pinfo *pi, char *comm)
{
  char path[64], *s, *e;

  sprintf(path, "/proc/%d/stat", pid);
  if (!(s = readfile(path, toybuf, sizeof(toybuf)))) return 0;
  if (!(s = strchr(s, '(')) || !(e = strrchr(s, ')'))) return 0;
  snprintf(comm, 32, "%.*s", (int)(e-s-1), s+1);
  {
    long ut, st, cut, cst;
    int pgrp, sess, tty, tpgid;

    if (sscanf(e+2, "%*c %*d %d %d %d %d %*u %*u %*u %*u %*u %ld %ld %ld %ld",
               &pgrp, &sess, &tty, &tpgid, &ut, &st, &cut, &cst) != 8) return 0;
    pi->pid = pid;
    pi->pgrp = pgrp;
    pi->tty = tty;
    pi->tpgid = tpgid;
    pi->own = ut+st;
    pi->cpu = ut+st+cut+cst;
  }

  return 1;
}

void w_main(void)
{
  static struct option lopts[] = {
    {"container", 0, 0, 'c'}, {"no-header", 0, 0, 'h'},
    {"no-current", 0, 0, 'u'}, {"short", 0, 0, 's'}, {"from", 0, 0, 'f'},
    {"old-style", 0, 0, 'o'}, {"ip-addr", 0, 0, 'i'}, {"pids", 0, 0, 'p'},
    {"help", 0, 0, 1}, {"version", 0, 0, 'V'}, {0, 0, 0, 0}
  };
  int c, users = 0, nproc = 0, i;
  struct utmpx *x;
  struct pinfo *procs = 0;
  char *want = 0, comm[32], *s;
  time_t now;
  struct tm *tm;
  double up = 0, loads[3] = {0, 0, 0};

  hz = sysconf(_SC_CLK_TCK);
  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "chusfoipV", lopts, 0)) != -1) {
    if (c == 'c') W.c = 1;
    else if (c == 'h') W.h = 1;
    else if (c == 'u') W.u = 1;
    else if (c == 's') W.s = 1;
    else if (c == 'f') W.f = 1;
    else if (c == 'o') W.o = 1;
    else if (c == 'i') W.i = W.f = 1;
    else if (c == 'p') W.p = 1;
    else if (c == 1) {
      fputs(usage_text, stdout);
      return;
    } else if (c == 'V') {
      xputs("w from curio");
      return;
    } else {
      fputs(usage_text, stderr);
      toys.exitval = 1;
      return;
    }
  }
  if (optind < toys.optc+1) want = toys.argv[optind];

  // all processes with a controlling terminal
  {
    DIR *dir = opendir("/proc");
    struct dirent *de;
    int cap = 0;

    if (dir) {
      while ((de = readdir(dir))) {
        struct pinfo pi;
        int pid = atoi(de->d_name);

        if (pid < 1 || strspn(de->d_name, "0123456789") != strlen(de->d_name))
          continue;
        if (!read_stat(pid, &pi, comm)) continue;
        pi.cmd = 0;
        if (nproc == cap) procs = xrealloc(procs, (cap = cap ? cap*2 : 128)*sizeof(pi));
        procs[nproc++] = pi;
      }
      closedir(dir);
    }
  }

  time(&now);
  if (!W.h) {
    long secs, mins, hours, days;

    setutxent();
    while ((x = getutxent())) if (x->ut_type == USER_PROCESS) users++;
    endutxent();
    if ((s = readfile("/proc/uptime", toybuf, sizeof(toybuf)))) up = atof(s);
    if (W.c && (s = readfile("/proc/1/stat", toybuf, sizeof(toybuf))) &&
        (s = strrchr(s, ')'))) {
      long long start = 0;

      if (sscanf(s+2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %lld", &start) == 1)
        up -= (double)start/hz;
      if (up < 0) up = 0;
    }
    if ((s = readfile("/proc/loadavg", toybuf, sizeof(toybuf))))
      sscanf(s, "%lf %lf %lf", loads, loads+1, loads+2);
    secs = up;
    mins = secs/60;
    hours = mins/60;
    days = hours/24;
    mins %= 60;
    hours %= 24;
    tm = localtime(&now);
    xprintf(" %02d:%02d:%02d up ", tm->tm_hour, tm->tm_min, tm->tm_sec);
    if (days) xprintf("%ld day%s, ", days, days != 1 ? "s" : "");
    if (hours) xprintf("%2ld:%02ld", hours, mins);
    else xprintf("%ld min", mins);
    xprintf(",  %d user%s,  load average: %.2f, %.2f, %.2f\n", users,
            users != 1 ? "s" : "", loads[0], loads[1], loads[2]);
    if (W.s) xprintf("USER     TTY      %sIDLE WHAT\n",
                     W.f ? "FROM               " : "   ");
    else if (W.f) xprintf("USER     TTY      FROM             LOGIN@   IDLE   JCPU   PCPU  WHAT\n");
    else xprintf("USER     TTY       LOGIN@   IDLE   JCPU   PCPU  WHAT\n");
  }

  setutxent();
  while ((x = getutxent())) {
    char line[40], user[40], host[300], login[16], idle[16], jcpu[16], pcpu[16];
    char path[96], *what = 0, comm2[32], wpid[40] = "";
    struct stat st;
    struct pinfo me;
    int have_tty, ttydev = 0;
    time_t lt;
    long idlesec = 0, jc = 0;

    if (x->ut_type != USER_PROCESS) continue;
    snprintf(user, sizeof(user), "%.*s", (int)sizeof(x->ut_user), x->ut_user);
    snprintf(line, sizeof(line), "%.*s", (int)sizeof(x->ut_line), x->ut_line);
    snprintf(host, sizeof(host), "%.*s", (int)sizeof(x->ut_host), x->ut_host);
    if (want && strcmp(want, user)) continue;
    snprintf(path, sizeof(path), "/dev/%s", line);
    have_tty = !stat(path, &st);
    if (!have_tty && !W.u) continue;
    if (have_tty) {
      idlesec = now-st.st_atime;
      if (idlesec < 0) idlesec = 0;
      ttydev = st.st_rdev;
    }

    // login time
    lt = x->ut_tv.tv_sec;
    {
      struct tm lt_tm, now_tm;

      lt_tm = *localtime(&lt);
      now_tm = *localtime(&now);
      if (lt_tm.tm_yday == now_tm.tm_yday && lt_tm.tm_year == now_tm.tm_year)
        strftime(login, sizeof(login), "%H:%M", &lt_tm);
      else if (now-lt < 6*86400) strftime(login, sizeof(login), "%a%H", &lt_tm);
      else strftime(login, sizeof(login), "%d%b%y", &lt_tm);
    }

    // what is running: the foreground process of the tty, else the login's
    memset(&me, 0, sizeof(me));
    for (i = 0; have_tty && i<nproc; i++) {
      if (procs[i].tty == ttydev && ttydev) {
        jc += procs[i].cpu;
        if (procs[i].pgrp == procs[i].tpgid && (!me.pid || procs[i].pid > me.pid))
          me = procs[i];
      }
    }
    if (!me.pid && x->ut_pid > 0) read_stat(x->ut_pid, &me, comm2);
    if (me.pid) {
      sprintf(comm, "?");
      read_stat(me.pid, &me, comm);
      what = cmdline(me.pid, comm);
    } else what = xstrdup("-");

    fmt_idle(idle, idlesec, W.o);
    fmt_cpu(jcpu, jc);
    if (me.pid && me.own) fmt_cpu(pcpu, me.own);
    else strcpy(pcpu, "?");

    if (W.i && x->ut_addr_v6[0]) {
      char buf[64];

      if (x->ut_addr_v6[1] || x->ut_addr_v6[2] || x->ut_addr_v6[3])
        inet_ntop(AF_INET6, x->ut_addr_v6, buf, sizeof(buf));
      else inet_ntop(AF_INET, x->ut_addr_v6, buf, sizeof(buf));
      snprintf(host, sizeof(host), "%s", buf);
    }
    if (!*host) strcpy(host, "-");

    xprintf("%-8.8s %-8.8s ", user, line);
    if (W.f) xprintf("%-16.16s ", host);
    else xprintf(" ");
    if (W.p && me.pid) sprintf(wpid, "%d/%d ", me.pid, me.pgrp);
    if (W.s) xprintf("%6s %s%s\n", idle, wpid, what);
    else {
      xprintf("%-8s%6s  ", login, idle);
      if (W.o) xprintf("     ");
      else xprintf("%5s", jcpu);
      if (!strcmp(pcpu, "?")) xprintf("   ?    ");
      else xprintf("  %5s ", pcpu);
      xprintf("%s%s\n", wpid, what);
    }
    free(what);
  }
  endutxent();
}
