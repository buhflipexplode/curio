/* SPDX-License-Identifier: 0BSD */
/* klogd.c - Kernel log daemon.
 *
 * Copyright 2013 Sandeep Sharma <sandeep.jack2756@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard.

USE_KLOGD(NEWTOY(klogd, "c#<1>8ns", TOYFLAG_SBIN))

config KLOGD
  bool "klogd"
  default y
  help
    usage: klogd [-ns] [-c PRIORITY]

    Forward messages from the kernel ring buffer to syslogd.

    -c PRIORITY  Set console log level to PRIORITY (1-8)
    -n           Run in foreground
    -s           Use klogctl(2) system call instead of /proc/kmsg
*/

#define FOR_klogd
#include "toys.h"
#include <sys/klog.h>

GLOBALS(
  long level;

  int fd;
)

static volatile sig_atomic_t klogd_stop;

static void set_log_level(int level, int quiet_err)
{
  if (FLAG(s)) {
    if (klogctl(8, 0, level) < 0 && !quiet_err) perror_msg("klogctl");
  } else {
    FILE *fptr = fopen("/proc/sys/kernel/printk", "w");

    if (!fptr) {
      if (!quiet_err) perror_exit("/proc/sys/kernel/printk");
      return;
    }
    fprintf(fptr, "%u\n", (unsigned)level);
    fclose(fptr);
  }
}

static void handle_signal(int sig)
{
  (void)sig;
  klogd_stop = 1;
}

static void log_kernel_line(char *line_start)
{
  int prio = LOG_KERN | LOG_INFO;

  if (*line_start == '<' && isdigit((unsigned char)line_start[1])) {
    char *end;
    unsigned long val = strtoul(line_start + 1, &end, 10);

    if (*end == '>') {
      int fac = LOG_FAC(val);

      if (fac < 0 || fac >= LOG_NFACILITIES) fac = LOG_FAC(LOG_KERN);
      prio = (fac << 3) | (int)(val & LOG_PRIMASK);
      line_start = end + 1;
    }
  }
  if (*line_start) syslog(prio, "%s", line_start);
}

void klogd_main(void)
{
  struct sigaction sa;
  int size, used = 0;
  char *start, *line_start;

  TT.fd = -1;
  if (!FLAG(n)) xvdaemon();

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = handle_signal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0; // Do not set SA_RESTART so read/klogctl returns EINTR
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGQUIT, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);

  if (FLAG(c)) set_log_level((int)TT.level, 0);
  if (!FLAG(s)) {
    TT.fd = open("/proc/kmsg", O_RDONLY);
    if (TT.fd < 0) perror_exit("/proc/kmsg");
  }

  openlog("kernel", 0, LOG_KERN);
  syslog(LOG_NOTICE, "klogd: started with %s as log source",
         FLAG(s) ? "kernel ring buffer" : "/proc/kmsg");

  while (!klogd_stop) {
    start = toybuf + used;
    size = (int)sizeof(toybuf) - used - 1;
    if (FLAG(s)) size = klogctl(2, start, size);
    else size = (int)read(TT.fd, start, size);

    if (size < 0) {
      if (errno == EINTR) continue;
      perror_exit("read");
    }
    if (size == 0) break;

    start[size] = '\0';
    if (used) start = toybuf;
    while (start) {
      if ((line_start = strsep(&start, "\n")) && start) {
        used = 0;
      } else {
        size_t rem = strlen(line_start);

        if (line_start != toybuf) memmove(toybuf, line_start, rem + 1);
        used = (int)rem;
        if (used < (int)(sizeof(toybuf) - 1)) break;
        used = 0;
      }
      log_kernel_line(line_start);
    }
  }

  if (used > 0) {
    toybuf[used] = '\0';
    log_kernel_line(toybuf);
  }

  syslog(LOG_NOTICE, "klogd: exiting");
  closelog();

  if (FLAG(c)) set_log_level(7, 1);
  if (!FLAG(s) && TT.fd >= 0) close(TT.fd);
  toys.exitval = 0;
}
