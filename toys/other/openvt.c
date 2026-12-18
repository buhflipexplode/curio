/* openvt.c - Run a program on a new VT
 *
 * Copyright 2008 David Anders <danders@amltd.com>
 * Copyright 2014 Vivek Kumar Bhagat <vivek.bhagat89@gmail.com>
 *
 * No Standard

USE_OPENVT(NEWTOY(openvt, "^<1c#<1>63sw", TOYFLAG_BIN|TOYFLAG_NEEDROOT))
USE_CHVT(NEWTOY(chvt, "<1>1", TOYFLAG_USR|TOYFLAG_BIN))
USE_DEALLOCVT(NEWTOY(deallocvt, ">1", TOYFLAG_USR|TOYFLAG_BIN))
USE_FGCONSOLE(NEWTOY(fgconsole, ">0", TOYFLAG_USR|TOYFLAG_BIN))

config OPENVT
  bool "openvt"
  default y
  help
    usage: openvt [-c NUM] [-sw] COMMAND...

    Run COMMAND on a new virtual terminal.

    -c NUM  Use VT NUM
    -s    Switch to the new VT
    -w    Wait for command to exit (with -s, deallocates VT on exit)

config CHVT
  bool "chvt"
  default y
  help
    usage: chvt NUM

    Change foreground virtual terminal to /dev/ttyNUM (1..63) and wait until
    the switch completes.

config DEALLOCVT
  bool "deallocvt"
  default y
  help
    usage: deallocvt [NUM]

    Deallocate unused virtual terminals, either a specific /dev/ttyNUM, or all.

config FGCONSOLE
  bool "fgconsole"
  default y
  help
    usage: fgconsole

    Print the number of the currently active Linux virtual terminal.
*/

#define FOR_openvt
#include "toys.h"
#include <linux/vt.h>
#include <linux/kd.h>

GLOBALS(
  long c;
)

static int is_vt_fd(int fd)
{
  struct vt_stat vstate;
  char arg = 0;

  return !ioctl(fd, VT_GETSTATE, &vstate) || !ioctl(fd, KDGKBTYPE, &arg);
}

static int try_open_console(void)
{
  char *console_name[] = {"/dev/tty0", "/dev/tty", "/dev/tty1", "/dev/console"};
  int modes[] = {O_RDWR | O_NOCTTY, O_RDONLY | O_NOCTTY};
  int i, m, fd;

  for (i = 0; i < ARRAY_LEN(console_name); i++) {
    for (m = 0; m < ARRAY_LEN(modes); m++) {
      if (0 > (fd = open(console_name[i], modes[m]))) continue;
      if (is_vt_fd(fd)) return fd;
      close(fd);
    }
  }
  for (fd = 0; fd < 3; fd++) if (is_vt_fd(fd)) return fd;
  return -1;
}

static int open_console(void)
{
  int fd = try_open_console();

  if (fd < 0) perror_exit("can't open console");
  return fd;
}

static int activate(int fd, int cc)
{
  if (ioctl(fd, VT_ACTIVATE, cc)) return -1;
  while (ioctl(fd, VT_WAITACTIVE, cc)) {
    if (errno != EINTR) return -1;
  }
  return 0;
}

void openvt_main(void)
{
  struct vt_stat vstate;
  int fd, cc = (int)TT.c;
  pid_t pid;

  // find current console
  if (-1 == (ioctl(fd = open_console(), VT_GETSTATE, &vstate)) ||
      (!cc && 0>=(cc = xioctl(fd, VT_OPENQRY, &fd))))
    perror_exit("can't find open VT");

  sprintf(toybuf, "/dev/tty%d", cc);
  if (!(pid = XVFORK())) {
    close(0);  //new vt becomes stdin
    dup2(dup2(xopen_stdio(toybuf, O_RDWR), 1), 2);
    if (FLAG(s)) activate(0, cc);
    setsid();
    ioctl(0, TIOCSCTTY, 0);
    if (fd>2) close(fd);
    xexec(toys.optargs);
  }
  if (FLAG(w)) {
    while (-1 == waitpid(pid, NULL, 0) && errno == EINTR) errno = 0;
    if (FLAG(s)) {
      activate(fd, vstate.v_active);
      dprintf(2, "%d\n", ioctl(fd, VT_DISALLOCATE, cc));
    }
  }
}

void chvt_main(void)
{
  int vt = (int)atolx_range(*toys.optargs, 1, 63);
  int fd = open_console();

  if (activate(fd, vt)) perror_exit("%d", vt);
  if (fd > 2) close(fd);
}

void deallocvt_main(void)
{
  int vt_num = *toys.optargs ? (int)atolx_range(*toys.optargs, 1, 63) : 0;
  int fd = open_console();

  if (-1 == ioctl(fd, VT_DISALLOCATE, vt_num)) perror_exit("%d", vt_num);
  if (fd > 2) close(fd);
}

void fgconsole_main(void)
{
  struct vt_stat vstate;
  int fd = try_open_console();

  if (fd >= 0) {
    int rc = ioctl(fd, VT_GETSTATE, &vstate);
    int saved_errno = errno;
    if (fd > 2) close(fd);
    if (!rc && vstate.v_active >= 1) {
      xprintf("%u\n", (unsigned)vstate.v_active);
      return;
    }
    errno = saved_errno;
  } else {
    int saved_errno = errno;
    int sfd = open("/sys/class/tty/tty0/active", O_RDONLY);
    if (sfd >= 0) {
      ssize_t n = read(sfd, toybuf, sizeof(toybuf) - 1);
      close(sfd);
      if (n > 0) {
        char *p = toybuf, *end = NULL;
        unsigned long v;
        toybuf[n] = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!strncmp(p, "tty", 3)) p += 3;
        v = strtoul(p, &end, 10);
        if (end > p && (*end == 0 || *end == '\n' || *end == '\r') && v >= 1 && v <= 63) {
          xprintf("%lu\n", v);
          return;
        }
      }
    }
    errno = saved_errno;
  }
  perror_exit("VT_GETSTATE");
}
