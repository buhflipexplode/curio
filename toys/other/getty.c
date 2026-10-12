/* SPDX-License-Identifier: 0BSD */
/* getty.c - Open tty line, display issue, prompt for login name, invoke login.
 *
 * Copyright 2012 Sandeep Sharma <sandeep.jack2756@gamil.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard.

USE_GETTY(NEWTOY(getty, "(noclear)(show-issue)t#<0H:I:l:f:iwnmLh", TOYFLAG_SBIN))

config GETTY
  bool "getty"
  default y
  help
    usage: getty [OPTIONS] BAUD_RATE[,BAUD_RATE]... TTY [TERMTYPE]
           getty [OPTIONS] TTY BAUD_RATE[,BAUD_RATE]... [TERMTYPE]
           getty --show-issue [-f ISSUE_FILE]

    Open a terminal line, set modes and baud rate, and invoke login.

    -h    Enable hardware RTS/CTS flow control
    -L    Set CLOCAL (ignore Carrier Detect state)
    -m    Get baud rate from modem CONNECT status message
    -n    Do not prompt for a login name
    -w    Wait for CR or LF before sending /etc/issue
    -i    Do not display /etc/issue
    -f FILE        Display FILE instead of /etc/issue
    --show-issue   Display issue file and exit
    --noclear      Do not clear the terminal before prompting
    -l LOGIN       Invoke LOGIN instead of /bin/login
    -t SEC         Terminate after SEC seconds if no login name is read
    -I INITSTR     Send INITSTR before anything else
    -H HOST        Record HOST in utmp as the remote hostname
*/

#define FOR_getty
#include "toys.h"

GLOBALS(
  char *f, *l, *I, *H;
  long t;

  char *tty_name, buff[128];
  int speeds[20], sc;
  struct termios termios;
  struct utsname uts;
)

#define CTL(x) ((x) ^ 0100)

static char *tty_short(char *s)
{
  if (!s || !*s) return "unknown";
  if (!strncmp(s, "/dev/", 5) && s[5]) return s + 5;
  return (*s == '/') ? getbasename(s) : s;
}

static void parse_speeds(char *sp)
{
  char *copy = xstrdup(sp), *cur = copy, *ptr;

  TT.sc = 0;
  while ((ptr = strsep(&cur, ","))) {
    TT.speeds[TT.sc] = atolx_range(ptr, 0, INT_MAX);
    if (++TT.sc > 10) error_exit("too many speeds, max is 10");
  }
  free(copy);
}

static void chown_tty(char *path)
{
  struct group *gr;

  if (geteuid() != 0 || !path) return;
  gr = getgrnam("tty");
  if (gr) {
    chown(path, 0, gr->gr_gid);
    chmod(path, 0620);
  } else {
    chown(path, 0, 0);
    chmod(path, 0600);
  }
}

// Acquire controlling terminal, perform vhangup when root, and bind fds 0/1/2
static void open_tty(void)
{
  struct sigaction sa, oldsa;
  int fd;

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = SIG_IGN;
  sigaction(SIGHUP, &sa, &oldsa);

  if (strcmp(TT.tty_name, "-")) {
    if (TT.tty_name[0] != '/') TT.tty_name = xmprintf("/dev/%s", TT.tty_name);

    chown_tty(TT.tty_name);
    if (isatty(0)) ioctl(0, TIOCNOTTY, 0);
    setsid();

    fd = open(TT.tty_name, O_RDWR | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) perror_exit("%s", TT.tty_name);
    if (!isatty(fd)) error_exit("%s: not a tty", TT.tty_name);
    ioctl(fd, TIOCSCTTY, 1);

    if (geteuid() == 0 && vhangup() == 0) {
      int nfd = open(TT.tty_name, O_RDWR | O_NONBLOCK | O_NOCTTY);

      if (nfd < 0) perror_exit("%s", TT.tty_name);
      close(fd);
      fd = nfd;
      setsid();
      ioctl(fd, TIOCSCTTY, 1);
    }

    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    if (fd != 0) {
      if (dup2(fd, 0) < 0) perror_exit("dup2");
      close(fd);
    }
    if (dup2(0, 1) < 0 || dup2(0, 2) < 0) perror_exit("dup2");
  } else {
    char *tn;

    if (!isatty(0)) error_exit("stdin: not a tty");
    if ((fcntl(0, F_GETFL) & O_ACCMODE) != O_RDWR)
      error_exit("stdin: not open read/write");
    tn = ttyname(0);
    if (tn) tn = xstrdup(tn);
    chown_tty(tn);
    setsid();
    ioctl(0, TIOCSCTTY, 1);
    if (geteuid() == 0 && tn && vhangup() == 0) {
      fd = open(tn, O_RDWR | O_NONBLOCK | O_NOCTTY);
      if (fd < 0) perror_exit("%s", tn);
      fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
      if (fd != 0) {
        if (dup2(fd, 0) < 0) perror_exit("dup2");
        close(fd);
      }
      setsid();
      ioctl(0, TIOCSCTTY, 1);
    }
    free(tn);
    if (dup2(0, 1) < 0 || dup2(0, 2) < 0) perror_exit("dup2");
  }

  sa.sa_handler = SIG_DFL;
  sigaction(SIGHUP, &sa, NULL);
}

static void termios_init(void)
{
  tcflag_t keep = CSTOPB | PARENB | PARODD;
  speed_t ispeed, ospeed;

  if (tcgetattr(0, &TT.termios) < 0) perror_exit("tcgetattr");
  ispeed = cfgetispeed(&TT.termios);
  ospeed = cfgetospeed(&TT.termios);
  tcflush(0, TCIOFLUSH);

#ifdef CBAUD
  keep |= CBAUD;
#endif
#ifdef CBAUDEX
  keep |= CBAUDEX;
#endif
#ifdef CIBAUD
  keep |= CIBAUD;
#endif
  TT.termios.c_cflag &= keep;
#ifdef CRTSCTS
  if (FLAG(h)) TT.termios.c_cflag |= CRTSCTS;
#endif
  if (FLAG(L)) TT.termios.c_cflag |= CLOCAL;
  TT.termios.c_cflag |= CS8 | CREAD | HUPCL;

  TT.termios.c_cc[VTIME] = 0;
  TT.termios.c_cc[VMIN] = 1;
  TT.termios.c_oflag = OPOST | ONLCR;
  TT.termios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOKE;
  TT.termios.c_cc[VINTR] = CTL('C');
  TT.termios.c_cc[VQUIT] = CTL('\\');
  TT.termios.c_cc[VEOF] = CTL('D');
  TT.termios.c_cc[VEOL] = '\n';
  TT.termios.c_cc[VKILL] = CTL('U');
  TT.termios.c_cc[VERASE] = 127;
  TT.termios.c_iflag = ICRNL | IXON | IXOFF;

  if (TT.speeds[0] != 0) {
    xsetspeed(&TT.termios, TT.speeds[0]);
  } else {
    cfsetispeed(&TT.termios, ispeed);
    cfsetospeed(&TT.termios, ospeed);
  }
  if (tcsetattr(0, TCSANOW, &TT.termios) < 0) perror_exit("tcsetattr");
}

// Parse baud rate from modem CONNECT status line
static void sense_baud(void)
{
  int vmin, speed;
  ssize_t size;
  char *ptr;

  vmin = TT.termios.c_cc[VMIN];
  TT.termios.c_cc[VMIN] = 0;
  if (tcsetattr(0, TCSANOW, &TT.termios) < 0) perror_exit("tcsetattr");
  size = read(0, TT.buff, sizeof(TT.buff) - 1);
  if (size > 0) {
    TT.buff[size] = '\0';
    for (ptr = TT.buff; ptr < TT.buff + size; ptr++) {
      if (isdigit((unsigned char)*ptr)) {
        char *end;
        long val = strtol(ptr, &end, 10);

        if (val > 0 && val <= INT_MAX) {
          speed = (int)val;
          if (bps2cfspeed(speed)) xsetspeed(&TT.termios, speed);
        }
        break;
      }
    }
  }
  TT.termios.c_cc[VMIN] = vmin;
  if (tcsetattr(0, TCSANOW, &TT.termios) < 0) perror_exit("tcsetattr");
}

// Display /etc/issue with escape expansion
static void print_issue(void)
{
  FILE *fp = fopen(TT.f, "r");
  char *tn = ttyname(0);
  char *line = tty_short(tn ? tn : TT.tty_name);
  int ch;

  if (!fp) return;
  while ((ch = fgetc(fp)) != EOF) {
    if (ch == '\\' || ch == '%') {
      ch = fgetc(fp);
      if (ch == EOF) break;
      if (ch == 's') xputsn(TT.uts.sysname);
      else if (ch == 'n' || ch == 'h') xputsn(TT.uts.nodename);
      else if (ch == 'r') xputsn(TT.uts.release);
      else if (ch == 'v') xputsn(TT.uts.version);
      else if (ch == 'm') xputsn(TT.uts.machine);
      else if (ch == 'l') xputsn(line);
      else if (ch == 'd' || ch == 't') {
        time_t now = time(NULL);
        struct tm *tm = localtime(&now);
        char tbuf[64];

        if (tm && strftime(tbuf, sizeof(tbuf),
            (ch == 'd') ? "%a %b %d %Y" : "%H:%M:%S", tm))
          xputsn(tbuf);
      } else if (ch == 'b') {
        unsigned bps = cfspeed2bps(cfgetispeed(&TT.termios));

        if (!bps && TT.sc > 0) bps = TT.speeds[0];
        printf("%u", bps);
      } else if (ch == '\\' || ch == '%') xputc(ch);
      else xputc(ch);
    } else xputc(ch);
  }
  fclose(fp);
}

// Prompt and read login name; returns 0 on NUL/BREAK baud switch, 1 on valid name
static int read_login_name(void)
{
  tcflush(0, TCIFLUSH);
  for (;;) {
    size_t i = 0;
    int ch, bad = 0;

    if (!FLAG(i)) print_issue();

    printf("%s login: ", TT.uts.nodename);
    fflush(stdout);

    for (;;) {
      ch = getchar();
      if (ch == EOF) exit(0);
      if (ch == 0 && i == 0 && TT.sc > 1) return 0;
      if (ch == '\n' || ch == '\r') break;
      if (ch < 0x20 || ch == 0x7f) bad = 1;
      if (i < sizeof(TT.buff) - 1) TT.buff[i++] = (char)ch;
      else bad = 1;
    }
    TT.buff[i] = '\0';

    while (TT.buff[0] == ' ') {
      memmove(TT.buff, TT.buff + 1, i);
      i--;
    }
    if (!i) continue;

    if (bad || TT.buff[0] == '-') {
      fprintf(stderr, "invalid login name\n");
      continue;
    }
    return 1;
  }
}

static void utmp_entry(void)
{
  struct utmpx entry = {.ut_pid = getpid()}, *ep;
  char *tn = ttyname(0);
  char *line = tty_short(tn ? tn : TT.tty_name);
  size_t llen = strlen(line);
  int fd;

  if (access(_PATH_UTMP, F_OK) && (fd = open(_PATH_UTMP, O_CREAT, 0664)) != -1)
    close(fd);

  setutxent();
  while ((ep = getutxent()))
    if (ep->ut_pid == entry.ut_pid && ep->ut_type >= INIT_PROCESS) break;
  if (ep) entry = *ep;
  else {
    entry.ut_type = LOGIN_PROCESS;
    memcpy(entry.ut_id,
      llen > sizeof(entry.ut_id) ? line + llen - sizeof(entry.ut_id) : line,
      llen > sizeof(entry.ut_id) ? sizeof(entry.ut_id) : llen);
  }

  entry.ut_tv.tv_sec = time(0);
  snprintf(entry.ut_user, sizeof(entry.ut_user), "%s", "LOGIN");
  snprintf(entry.ut_line, sizeof(entry.ut_line), "%s", line);
  if (FLAG(H)) snprintf(entry.ut_host, sizeof(entry.ut_host), "%s", TT.H);

  pututxline(&entry);
  endutxent();
}

void getty_main(void)
{
  char ch, *cmd[4] = {TT.l ? TT.l : "/bin/login", NULL, NULL, NULL};

  if (!FLAG(f)) TT.f = "/etc/issue";
  uname(&TT.uts);

  if (FLAG(show_issue)) {
    TT.tty_name = ttyname(0);
    if (!TT.tty_name) TT.tty_name = "unknown";
    print_issue();
    fflush(stdout);
    return;
  }

  if (toys.optc < 2) help_exit("BAUD_RATE TTY");

  if (isdigit((unsigned char)toys.optargs[0][0])) {
    parse_speeds(toys.optargs[0]);
    TT.tty_name = xstrdup(toys.optargs[1]);
  } else {
    TT.tty_name = xstrdup(toys.optargs[0]);
    parse_speeds(toys.optargs[1]);
  }
  if (toys.optargs[2]) setenv("TERM", toys.optargs[2], 1);

  open_tty();
  termios_init();
  tcsetpgrp(0, getpid());
  utmp_entry();
  if (FLAG(I)) {
    xputsn(TT.I);
    fflush(stdout);
  }
  if (FLAG(m)) sense_baud();
  if (FLAG(t) && TT.t > 0) alarm(TT.t);
  if (FLAG(w)) {
    for (;;) {
      ssize_t n = read(0, &ch, 1);

      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) exit(0);
      if (ch == '\n' || ch == '\r') break;
    }
  }
  if (!FLAG(noclear)) {
    xputsn("\033[H\033[2J");
    fflush(stdout);
  }
  if (!FLAG(n)) {
    int index = 1;

    for (;;) {
      if (read_login_name()) break;
      index %= TT.sc;
      if (TT.speeds[index] != 0) xsetspeed(&TT.termios, TT.speeds[index]);
      index++;
      if (tcsetattr(0, TCSANOW, &TT.termios) < 0) perror_exit("tcsetattr");
    }
    cmd[1] = "--";
    cmd[2] = TT.buff;
  }
  xexec(cmd);
}
