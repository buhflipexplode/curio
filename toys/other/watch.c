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
  long long t0, t1;
  int status, fin;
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

// Microseconds on the monotonic clock (safe in a signal handler)
static long long watch_usec(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);

  return ts.tv_sec*1000000LL+ts.tv_nsec/1000;
}

// Leave the alternate screen and the raw mode
static void watch_reset(void)
{
  set_terminal(0, 0, 0, 0);
  xputsn("\e[?25h\e[0m\e[?1049l");
}

// Exit handler: put the terminal back, as tty_sigreset() does
static void watch_sigreset(int sig)
{
  watch_reset();
  _exit(sig ? 128+sig : 0);
}

// In the child: standard error goes where standard output goes (the pipe),
// and the signal blocked while the child was started is open again. The
// shell is named "sh", as it is in its messages.
static void watch_merge(char **argv)
{
  sigset_t ss;

  if (CFG_TOYBOX_FORK) sigatexit(0);  // not the parent's terminal reset
  sigemptyset(&ss);
  sigaddset(&ss, SIGCHLD);
  sigprocmask(SIG_UNBLOCK, &ss, 0);
  dup2(1, 2);
  if (!W.x) {
    char *sh[] = {"sh", argv[1], argv[2], 0};

    execv(argv[0], sh);
  }
}

// When a child process exits, stop tracking them. Handle errors for -be
static void watch_child(int sig)
{
  int status, err = errno;
  pid_t pid;

  while ((pid = waitpid(-1, &status, WNOHANG))>0) {
    status = WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status)+128;
    if (status) {
      if (W.b) putchar('\a');
      if (W.e) {
        watch_reset();
        printf("Exit status %d\n", status);
        fflush(stdout);
        _exit(status);
      }
    }

    if (pid == TT.oldpid) TT.oldpid = 0;
    else if (pid == TT.pid) {
      TT.pid = 0;
      TT.t1 = watch_usec();
      TT.status = status;
      TT.fin = 1;
    }
  }
  errno = err;
}

// Return early for low-ascii characters with special behavior,
// discard remaining low ascii, escape other unprintable chars normally
static int watch_escape(FILE *out, int cols, int wc)
{
  if (wc==27 || (wc>=7 && wc<=13)) return -1;
  if (wc<32) return 0;

  return crunch_escape(out, cols, wc);
}

// Print the first n characters of a string
static void watch_put(char *s, int n)
{
  unsigned wc;
  int len;

  while (*s && n--) {
    if ((len = ctowc(&wc, s, 4))<1) len = 1;
    fwrite(s, len, 1, stdout);
    s += len;
  }
}

// Draw the header line, exactly width columns: "Every Ns: COMMAND" on the
// left (plen columns of "Every Ns:", then the command, cut to fit), "host:
// HH:MM:SS" on the right. Nothing is drawn if the right part does not fit.
static void watch_header(char *cmd, int plen, unsigned width)
{
  time_t t = time(0);
  char host[256], right[320], *rs = right;
  int rlen, left, avail, ell = locale_is_utf8();

  gethostname(host, sizeof(host)-1);
  host[sizeof(host)-1] = 0;
  rlen = snprintf(right, sizeof(right), "%s: ", host);
  strftime(right+rlen, sizeof(right)-rlen, "%X", localtime(&t));
  rlen = ctlen(right);
  if (width<rlen) return;
  left = ctlen(cmd);
  avail = width-rlen-1;

  if (avail<plen) printf("%*s", width-rlen, "");
  else {
    if (left<=avail) {
      fputs(cmd, stdout);
      printf("%*s", width-rlen-left, "");
    } else if (ell) {
      // The last character of a cut command is an ellipsis, but not
      // inside "Every Ns: ".
      watch_put(cmd, avail>plen+1 ? avail-1 : avail);
      if (avail>plen+1) fputs("\xe2\x80\xa6", stdout);
      putchar(' ');
    } else {
      // Bytes: a command one column too long loses one, a longer one is
      // cut one column later and takes the first column of the right part.
      watch_put(cmd, left==avail+1 ? avail : avail+1);
      putchar(' ');
      if (left>avail+1) rs++;
    }
  }
  fputs(rs, stdout);
}

// Without a terminal on standard input and with TERM=dumb, clear the screen
// of that terminal (blanks: rows*columns of them, from the terminal size,
// LINES and COLUMNS, default 24 by 80), draw the header on a tall enough
// screen and return the cursor to the start of the line.
static void watch_dumb(char *cmd, int plen)
{
  unsigned w = 80, h = 24;
  unsigned long long n;
  char *s = getenv("TERM");

  if (!s || strcmp(s, "dumb")) return;
  terminal_size(&w, &h);
  memset(toybuf, ' ', sizeof(toybuf));
  for (n = (unsigned long long)w*h; n;) {
    unsigned long long i = n>sizeof(toybuf) ? sizeof(toybuf) : n;

    fwrite(toybuf, 1, i, stdout);
    n -= i;
  }
  if (!W.t && h>=5) watch_header(cmd, plen, w);
  putchar('\r');
  fflush(stdout);
}

// Draw "in 0.123s (STATUS)" on the second row, flush right
static void watch_took(unsigned width)
{
  char buf[64];
  long long us = TT.t1-TT.t0;
  int len;

  if (us<1000) len = sprintf(buf, "in <0.001s (%d)", TT.status);
  else len = sprintf(buf, "in %.3fs (%d)", us/1000000.0, TT.status);
  if (len<=width) printf("\e[s\e[2;%uH%s\e[u", width-len+1, buf);
}

void watch_main(void)
{
  char *cmdv[] = {"/bin/sh", "-c", 0, 0}, *cmd, *ss;
  long long now, then = millitime();
  unsigned width, height, i, cmdlen, len, xx QUIET, yy QUIET, active QUIET;
  int plen, alt = 0, took = 0, fds[2] = {-1, -1}, cc, c;
  sigset_t sigs;
  struct pollfd pfd[2];
  pid_t pid = 0;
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

  // Assemble header line in cmd, cmdlen, and cmdv
  for (i = TT.n%1000, len = i ? 3 : 1; i && !(i%10); i /= 10) len--;
  plen = len = sprintf(toybuf, "Every %u.%0*us:", TT.n/1000, len, i);
  cmdlen = ++len;
  for (i = 0; toys.optargs[i]; i++) len += strlen(toys.optargs[i])+1;
  ss = stpcpy(cmd = xmalloc(len), toybuf);
  cmdv[2] = cmd+cmdlen;
  for (i = 0; toys.optargs[i]; i++) ss += sprintf(ss, " %s",toys.optargs[i]);
  cmdlen = ss-cmd;

  if (!isatty(0)) {
    // (the reference program cannot read keys without a terminal either)
    watch_dumb(cmd, plen);
    fprintf(stderr, "watch: getchar(): Inappropriate ioctl for device\n");
    toys.exitval = 1;
    return;
  }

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
      if (!alt) xputsn("\e[?1049h");
      start_redraw(&width, &height);
      if (!alt) {
        alt = 1;
        sigatexit(watch_sigreset);
      }

      // redraw the header: "Every Ns: COMMAND" on the left, "host: time" on
      // the right (the left part is cut to fit)
      xx = yy = 0;
      if (!W.t) {
        watch_header(cmd, plen, width);
        xputc('\n');
        if (height>=3) xprintf("\r\n");
        yy = 2;
      }

      // If child didn't exit, send TERM signal to current and KILL to previous
      if (TT.oldpid>0) kill(TT.oldpid, SIGKILL);
      if (TT.pid>0) kill(TT.pid, SIGTERM);
      TT.oldpid = pid;
      if (fds[0]>0) close(fds[0]);
      if (fds[1]>0) close(fds[1]);

      // Spawn child process
      // (the child may end before TT.pid is set: hold SIGCHLD back until then)
      fds[0] = fds[1] = -1;
      fflush(0);
      sigemptyset(&sigs);
      sigaddset(&sigs, SIGCHLD);
      sigprocmask(SIG_BLOCK, &sigs, 0);
      TT.t0 = watch_usec();
      TT.fin = took = 0;
      TT.pid = xpopen_setup(W.x ? toys.optargs : cmdv, fds, watch_merge);
      sigprocmask(SIG_UNBLOCK, &sigs, 0);
      pfd[1].fd = fds[1];
      active = 1;
    }

    // Fetch data from child process or keyboard, with timeout (short while
    // the pipe is closed and the end of the child not yet shown: its
    // SIGCHLD can come after the check and before the poll)
    len = 0;
    pfd[0].revents = pfd[1].revents = 0;
    if (poll(pfd, 1+active, (!active && !took && then-now>50) ? 50 : then-now)<0)
      if (errno != EINTR) perror_exit("poll");
    if (pfd[0].revents&POLLIN) {
      memset(toybuf, 0, 16);
      cc = scan_key_getsize(toybuf, 0, &width, &height);
      // TODO: ctrl-Z suspend
      // TODO if (cc == -3) redraw();
      if (cc == 3 || tolower(cc) == 'q') xexit();
    }
    if (pfd[0].revents&POLLHUP) xexit();
    if (active && pfd[1].revents&(POLLIN|POLLHUP)) {
      len = read(fds[1], toybuf, sizeof(toybuf)-1);
      if (len>0) {
        if (W.g || W.q) {
          out_buf = xrealloc(out_buf, out_len+len);
          memcpy(out_buf+out_len, toybuf, len);
          out_len += len;
        }
      } else if (len<0 && errno==EINTR) len = 0;
      else {
        // End of the output (data is read until the pipe is empty, shown
        // or not)
        len = active = 0;
        if (W.g || W.q) {
          if (last_buf && (out_len != last_len ||
                           memcmp(out_buf, last_buf, out_len))) {
            same_cycles = 0;
            if (W.g) xexit();
          } else if (last_buf && ++same_cycles >= W.q && W.q) xexit();
          free(last_buf);
          last_buf = out_buf;
          last_len = out_len;
          out_buf = 0;
          out_len = 0;
        }
      }
    }

    // The command is done (output and exit status): say how long it took
    if (!active && TT.fin && !took) {
      took = 1;
      if (!W.t && height>=3) watch_took(width);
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
      if (cc==27 || cc==13) continue; // TODO (27); the CR is dropped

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
