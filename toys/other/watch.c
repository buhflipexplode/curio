/* watch.c - Show bounded output of a periodically executed command.
 *
 * Copyright 2013 Sandeep Sharma <sandeep.jack2756@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * No standard. See http://man7.org/linux/man-pages/man1/watch.1.html
 *
 * TODO: trailing combining characters

USE_WATCH(NEWTOY(watch, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config WATCH
  bool "watch"
  default y
  help
    usage: watch [-bcCdegprtwx] [-n SEC] [-q CYCLES] COMMAND...

    Run COMMAND every -n seconds, showing output that fits terminal, q to quit.

    -n	Number of seconds between repeats (default 2.0)
    -t	Don't print header
    -e	Exit on error
    -g	Exit when the output changes
    -q	Exit when the output has not changed for CYCLES runs
    -b	Beep on command error
    -x	Exec command directly (without "sh -c")
    -c -C -d -p -r -s -w	Accepted and ignored (no colors, differences,
		precise timing, screenshots, wrapping or rerun on resize)
*/

#define FOR_watch
#include "toys.h"
#include <getopt.h>

GLOBALS(
  int n;

  pid_t pid, oldpid;
)

static struct {
  int b, c, C, d, e, g, p, r, t, w, x, q;
  char *s;
} W;

static const char *usage_text =
"\nUsage:\n"
" watch [options] command\n"
"\n"
"Options:\n"
"  -b, --beep             beep if command has a non-zero exit\n"
"  -c, --color            interpret ANSI color and style sequences\n"
"  -C, --no-color         do not interpret ANSI color and style sequences\n"
"  -d, --differences[=<permanent>]\n"
"                         highlight changes between updates\n"
"  -e, --errexit          exit if command has a non-zero exit\n"
"  -g, --chgexit          exit when output from command changes\n"
"  -q, --equexit <cycles>\n"
"                         exit when output from command does not change\n"
"  -n, --interval <secs>  seconds to wait between updates\n"
"  -p, --precise          -n includes command running time\n"
"  -r, --no-rerun         do not rerun program on window resize\n"
"  -s, --shotsdir         directory to store screenshots\n"
"  -t, --no-title         turn off header\n"
"  -w, --no-wrap          turn off line wrapping\n"
"  -x, --exec             pass command to exec instead of \"sh -c\"\n"
"\n"
" -h, --help     display this help and exit\n"
" -v, --version  output version information and exit\n"
"\n"
"-c, -C, -d, -p, -r, -s and -w are accepted and ignored.\n"
"For more details see watch(1).\n";

static char *out_buf, *last_buf;
static size_t out_len, last_len;
static int same_cycles;

// When a child process exits, stop tracking them. Handle errors for -be
static void watch_child(int sig)
{
  int status;
  pid_t pid = wait(&status);

  status = WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status)+127;
  if (status) {
    if (W.b) putchar('\a');
    if (W.e) {
      printf("Exit status %d\r\n", status);
      tty_reset();
      _exit(status);
    }
  }

  if (pid == TT.oldpid) TT.oldpid = 0;
  else if (pid == TT.pid) TT.pid = 0;
}

// Return early for low-ascii characters with special behavior,
// discard remaining low ascii, escape other unprintable chars normally
static int watch_escape(FILE *out, int cols, int wc)
{
  if (wc==27 || (wc>=7 && wc<=13)) return -1;
  if (wc<32) return 0;

  return crunch_escape(out, cols, wc);
}

// Number of characters (not bytes) in a UTF-8 string
static int watch_chars(char *s)
{
  int n = 0;

  for (; *s; s++) if ((*s&0xc0)!=0x80) n++;

  return n;
}

// Print the first n characters of a UTF-8 string
static void watch_put(char *s, int n)
{
  for (; *s; s++) {
    if ((*s&0xc0)!=0x80 && !n--) break;
    putchar(*s);
  }
}

void watch_main(void)
{
  char *cmdv[] = {"/bin/sh", "-c", 0, 0}, *cmd, *ss;
  long long now, then = millitime();
  unsigned width, height, i, cmdlen, len, xx QUIET, yy QUIET, active QUIET;
  struct pollfd pfd[2];
  pid_t pid = 0;
  int fds[2], cc, c;
  char **args;
  static struct option lopts[] = {
    {"beep", 0, 0, 'b'}, {"color", 0, 0, 'c'}, {"no-color", 0, 0, 'C'},
    {"differences", 2, 0, 'd'}, {"errexit", 0, 0, 'e'}, {"chgexit", 0, 0, 'g'},
    {"equexit", 1, 0, 'q'}, {"interval", 1, 0, 'n'}, {"precise", 0, 0, 'p'},
    {"no-rerun", 0, 0, 'r'}, {"shotsdir", 1, 0, 's'}, {"no-title", 0, 0, 't'},
    {"no-wrap", 0, 0, 'w'}, {"exec", 0, 0, 'x'}, {"help", 0, 0, 'h'},
    {"version", 0, 0, 'v'}, {0, 0, 0, 0}
  };

  TT.n = 2000;
  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "+bcCd::egq:n:prs:twxhv",
                          lopts, 0)) != -1) {
    switch (c) {
      case 'b': W.b = 1; break;
      case 'c': W.c = 1; break;
      case 'C': W.C = 1; break;
      case 'd': W.d = 1; break;
      case 'e': W.e = 1; break;
      case 'g': W.g = 1; break;
      case 'p': W.p = 1; break;
      case 'r': W.r = 1; break;
      case 's': W.s = optarg; break;
      case 't': W.t = 1; break;
      case 'w': W.w = 1; break;
      case 'x': W.x = 1; break;
      case 'q': case 'n': {
        char *e;
        double v = strtod(optarg, &e);

        if (*e || e == optarg || v < 0) {
          fprintf(stderr, "watch: failed to parse argument: '%s': Invalid argument\n", optarg);
          toys.exitval = 1;
          return;
        }
        if (c == 'q') W.q = v;
        else {
          TT.n = v*1000;
          if (TT.n < 100) TT.n = 100;
        }
        break;
      }
      case 'h': fputs(usage_text, stdout); return;
      case 'v': show_version(); return;
      default:
        fputs(usage_text, stderr);
        toys.exitval = 1;
        return;
    }
  }
  args = toys.argv+optind;
  if (!*args) {
    fputs(usage_text, stderr);
    toys.exitval = 1;
    return;
  }
  toys.optargs = args;
  if (!isatty(0)) {
    // (the reference program cannot read keys without a terminal either)
    fprintf(stderr, "watch: getchar(): Inappropriate ioctl for device\n");
    toys.exitval = 1;
    return;
  }

  // Assemble header line in cmd, cmdlen, and cmdv
  for (i = TT.n%1000, len = i ? 3 : 1; i && !(i%10); i /= 10) len--;
  len = sprintf(toybuf, "Every %u.%0*us:", TT.n/1000, len, i)+1;
  cmdlen = len;
  for (i = 0; toys.optargs[i]; i++) len += strlen(toys.optargs[i])+1;
  ss = stpcpy(cmd = xmalloc(len), toybuf);
  cmdv[2] = cmd+cmdlen;
  for (i = 0; toys.optargs[i]; i++) ss += sprintf(ss, " %s",toys.optargs[i]);
  cmdlen = ss-cmd;

  // Need to poll on process output and stdin
  memset(pfd, 0, sizeof(pfd));
  pfd[0].events = pfd[1].events = POLLIN;

  xsignal_flags(SIGCHLD, watch_child, SA_RESTART|SA_NOCLDSTOP);

  for (;;) {
    fflush(0);

    // Time for a new period?
    if ((now = millitime())>=then) {
      // Incrementing then instead of adding offset to now avoids drift,
      // loop in case we got suspend/resumed and need to skip periods
      while ((then += TT.n)<=now);
      start_redraw(&width, &height);

      // redraw the header: "Every Ns: COMMAND" on the left, "host: time" on
      // the right (the left part is cut to fit)
      if (!W.t) {
        time_t t = time(0);
        char host[256], right[320];
        int rlen, left, avail, ell = 0;

        gethostname(host, sizeof(host)-1);
        host[sizeof(host)-1] = 0;
        rlen = snprintf(right, sizeof(right), "%s: ", host);
        strftime(right+rlen, sizeof(right)-rlen, "%X", localtime(&t));
        rlen = watch_chars(right);
        left = watch_chars(cmd);

        // In a UTF-8 locale the last character of a cut command is "…"
        ell = locale_is_utf8();
        avail = width-rlen-1;
        if (avail>0) {
          if (left<=avail) {
            fputs(cmd, stdout);
            printf("%*s", width-rlen-left, "");
          } else {
            watch_put(cmd, avail-ell);
            if (ell) fputs("\xe2\x80\xa6", stdout);
            putchar(' ');
          }
          fputs(right, stdout);
        }
        xputc('\n');
        if (height>=3) xprintf("\r\n");
        xx = 0;
        yy = 2;
      }

      // If child didn't exit, send TERM signal to current and KILL to previous
      if (TT.oldpid>0) kill(TT.oldpid, SIGKILL);
      if (TT.pid>0) kill(TT.pid, SIGTERM);
      TT.oldpid = pid;
      if (fds[0]>0) close(fds[0]);
      if (fds[1]>0) close(fds[1]);

      // Spawn child process
      fds[0] = fds[1] = -1;
      TT.pid = xpopen_both(W.x ? toys.optargs : cmdv, fds);
      pfd[1].fd = fds[1];
      active = 1;
    }

    // Fetch data from child process or keyboard, with timeout
    len = 0;
    xpoll(pfd, 1+(active && yy<height), then-now);
    if (pfd[0].revents&POLLIN) {
      memset(toybuf, 0, 16);
      cc = scan_key_getsize(toybuf, 0, &width, &height);
      // TODO: ctrl-Z suspend
      // TODO if (cc == -3) redraw();
      if (cc == 3 || tolower(cc) == 'q') xexit();
    }
    if (pfd[0].revents&POLLHUP) xexit();
    if (active) {
      if (pfd[1].revents&POLLIN) {
        len = read(fds[1], toybuf, sizeof(toybuf)-1);
        if (len>0 && (W.g || W.q)) {
          out_buf = xrealloc(out_buf, out_len+len);
          memcpy(out_buf+out_len, toybuf, len);
          out_len += len;
        }
      }
      if (pfd[1].revents&POLLHUP) {
        active = 0;
        if (W.g || W.q) {
          if (last_buf && (out_len != last_len ||
                           memcmp(out_buf, last_buf, out_len))) {
            same_cycles = 0;
            if (W.g) {
              tty_reset();
              xexit();
            }
          } else if (last_buf && ++same_cycles >= W.q && W.q) {
            tty_reset();
            xexit();
          }
          free(last_buf);
          last_buf = out_buf;
          last_len = out_len;
          out_buf = 0;
          out_len = 0;
        }
      }
    }

    // Measure output, trim to available display area. Escape low ascii so
    // we don't have to try to parse ansi escapes. TODO: parse ansi escapes.
    if (len<1) continue;
    ss = toybuf;
    toybuf[len] = 0;
    while (yy<height) {
      if (xx==width) {
        xx = 0;
        if (++yy>=height) break;
      }
      xx += crunch_str(&ss, width-xx, stdout, 0, watch_escape);
      if (xx==width) {
        xx = 0;
        if (++yy>=height) break;
        continue;
      }

      if (ss-toybuf==len || *ss>27) break;
      cc = *ss++;
      if (cc==27) continue; // TODO

      // Handle BEL BS HT LF VT FF CR
      if (cc>=10 && cc<=12) {
        if (++yy>=height) break;
        if (cc=='\n') putchar('\r'), xx = 0;
      }
      putchar(cc);
      if (cc=='\b' && xx) xx--;
      else if (cc=='\t') {
        xx = (xx|7)+1;
        if (xx>width-1) xx = width-1;
      }
    }
  }

  if (CFG_TOYBOX_FREE) free(cmd);
}
