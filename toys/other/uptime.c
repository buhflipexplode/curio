/* uptime.c - Tell how long the system has been running.
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: options and output follow the procps-ng uptime(1) manual page
 * (-c -p -r -s -V and the long names); checked against the reference
 * program's output, not its source.

USE_UPTIME(NEWTOY(uptime, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config UPTIME
  bool "uptime"
  default y
  help
    usage: uptime [-cprsV]

    Tell the current time, how long the system has been running, the number
    of users, and the system load averages for the past 1, 5 and 15 minutes.

    -c  Container uptime (time since the init process started)
    -p  Pretty (human readable) uptime
    -r  Raw values: time, uptime seconds, users, load averages
    -s  Since when has the system been up?
    -V  Version
*/

#define FOR_uptime
#include "toys.h"
#include <getopt.h>

static const char *usage_text =
"\n"
"Usage:\n"
" uptime [options]\n"
"\n"
"Options:\n"
" -c, --container show container uptime\n"
" -p, --pretty   show uptime in pretty format\n"
" -r, --raw      show uptime values in raw format\n"
" -s, --since    system up since\n"
"\n"
" -h, --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see uptime(1).\n";

static int count_users(void)
{
  struct utmpx *entry;
  int users = 0;

  setutxent();
  while ((entry = getutxent())) if (entry->ut_type == USER_PROCESS) users++;
  endutxent();

  return users;
}

void uptime_main(void)
{
  static struct option lopts[] = {
    {"container", 0, 0, 'c'}, {"pretty", 0, 0, 'p'}, {"raw", 0, 0, 'r'},
    {"since", 0, 0, 's'}, {"help", 0, 0, 'h'}, {"version", 0, 0, 'V'},
    {0, 0, 0, 0}
  };
  int c, cont = 0, pretty = 0, raw = 0, since = 0, users;
  double up = 0, loads[3] = {0, 0, 0};
  time_t now;
  struct tm *tm;
  char *s;

  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "cprshV", lopts, 0)) != -1) {
    if (c == 'c') cont = 1;
    else if (c == 'p') pretty = 1;
    else if (c == 'r') raw = 1;
    else if (c == 's') since = 1;
    else if (c == 'h') {
      fputs(usage_text, stdout);
      return;
    } else if (c == 'V') {
      xputs("uptime from curio");
      return;
    } else {
      fputs(usage_text, stderr);
      toys.exitval = 1;
      return;
    }
  }
  if (optind < toys.optc+1) {
    fputs(usage_text, stderr);
    toys.exitval = 1;
    return;
  }

  if ((s = readfile("/proc/uptime", toybuf, sizeof(toybuf)))) up = atof(s);
  if (cont) {
    // time since the init process started
    if ((s = readfile("/proc/1/stat", toybuf, sizeof(toybuf))) &&
        (s = strrchr(s, ')'))) {
      long long start = 0;

      if (sscanf(s+2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %lld", &start) == 1)
        up -= (double)start/sysconf(_SC_CLK_TCK);
      if (up < 0) up = 0;
    }
  }
  if ((s = readfile("/proc/loadavg", toybuf, sizeof(toybuf))))
    sscanf(s, "%lf %lf %lf", loads, loads+1, loads+2);
  time(&now);
  users = count_users();

  if (raw) {
    xprintf("%ld %f %d %.2f %.2f %.2f\n", (long)now, up, users, loads[0],
            loads[1], loads[2]);
    return;
  }
  if (since) {
    time_t t = now-(time_t)up;

    tm = localtime(&t);
    strftime(toybuf, sizeof(toybuf), "%Y-%m-%d %H:%M:%S", tm);
    xputs(toybuf);
    return;
  }

  {
    long secs = up, mins = secs/60, hours = mins/60, days = hours/24;

    mins %= 60;
    hours %= 24;
    if (pretty) {
      long weeks = days/7;
      int first = 1;
      struct { long n; char *unit; } parts[] = {
        {weeks, "week"}, {days%7, "day"}, {hours, "hour"}, {mins, "minute"}
      };
      int i, any = weeks || days || hours;

      xprintf("up ");
      for (i = 0; i<4; i++) {
        if (!parts[i].n && (i != 3 || any)) continue;
        xprintf("%s%ld %s%s", first ? "" : ", ", parts[i].n, parts[i].unit,
                parts[i].n > 1 ? "s" : "");
        first = 0;
      }
      xputc('\n');
      return;
    }
    tm = localtime(&now);
    xprintf(" %02d:%02d:%02d up ", tm->tm_hour, tm->tm_min, tm->tm_sec);
    if (days) xprintf("%ld day%s, ", days, days != 1 ? "s" : "");
    if (hours) xprintf("%2ld:%02ld", hours, mins);
    else xprintf("%ld min", mins);
    xprintf(",  %d user%s,  load average: %.2f, %.2f, %.2f\n", users,
            users != 1 ? "s" : "", loads[0], loads[1], loads[2]);
  }
}
