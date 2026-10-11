/* SPDX-License-Identifier: 0BSD */
/* syslogd.c - System logging daemon.
 *
 * Copyright 2013 Madhur Verma <mad.flexi@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard.

USE_SYSLOGD(NEWTOY(syslogd,">0l#<1>8=8R:b#<0>99=1s#<0=200m#<0>71582787=20O:p:f:a*nSKLD", TOYFLAG_SBIN|TOYFLAG_STAYROOT))

config SYSLOGD
  bool "syslogd"
  default y
  help
    usage: syslogd [-nSLKD] [-a SOCKET] [-O FILE] [-f CONFIG] [-m MINS]
                   [-p SOCKET] [-s SIZE] [-b N] [-R HOST[:PORT]] [-l N]

    System logging daemon.

    -a SOCKET  Extra UNIX domain socket(s) to listen on (colon-separated or repeated)
    -O FILE    Default log file (default: /var/log/messages, '-' for stdout)
    -f FILE    Configuration file (default: /etc/syslog.conf)
    -p SOCKET  Primary UNIX domain socket (default: /dev/log)
    -n         Run in foreground
    -S         Smaller log output format
    -m MINS    Interval between MARK messages in minutes (default: 20, 0=off)
    -R HOST    Forward messages to remote HOST[:PORT] over UDP (default port 514)
    -L         Log locally as well as remotely when -R is given
    -s SIZE    Max size in KiB before rotating log file (default: 200, 0=off)
    -b N       Number of rotated backup logs to keep (default: 1, max: 99, 0=purge)
    -K         Log to kernel printk buffer (/dev/kmsg)
    -l N       Log only messages with priority < N (1..8, default: 8)
    -D         Suppress duplicate consecutive messages
*/

#define FOR_syslogd
#define SYSLOG_NAMES
#include "toys.h"

struct unsocks {
  struct unsocks *next;
  char *path;
  struct sockaddr_un sdu;
  int sd;
};

struct logfile {
  struct logfile *next;
  char *filename;
  uint8_t mask[LOG_NFACILITIES];
  int logfd;
  int is_stdout;
  int no_sync;
  struct sockaddr_in saddr;
};

GLOBALS(
  struct arg_list *sockets;
  char *config_file;
  char *unix_socket;
  char *logfile;
  long interval;
  long rot_size;
  long rot_count;
  char *remote_log;
  long log_prio;

  struct unsocks *lsocks;
  struct logfile *lfiles;
  int sigfd[2];
  int wrote_pidfile;
  int using_stdout;
)

// Lookup numerical code from facilitynames (where=0) or prioritynames (where=1)
int logger_lookup(int where, char *key)
{
  CODE *w = ((CODE *[]){facilitynames, prioritynames})[where];

  for (; w->c_name; w++)
    if (!strcasecmp(key, w->c_name)) return w->c_val;

  return -1;
}

static char *dec(int val, CODE *clist, char *buf)
{
  for (; clist->c_name; clist++)
    if (val == clist->c_val) return clist->c_name;
  snprintf(buf, 12, "%u", (unsigned)val);
  return buf;
}

// Parse selector string (e.g. "*.*;auth,authpriv.none") and OR positive mask into file->mask.
static int resolve_config(struct logfile *file, char *config)
{
  uint8_t line_mask[LOG_NFACILITIES];
  uint32_t eq_seen = 0;
  char *cur = config, *clause;
  int f;

  memset(line_mask, 0, sizeof(line_mask));

  while ((clause = strsep(&cur, ";"))) {
    char *fac_str, *lvl, *dot, *fcur, *ftok;
    uint32_t fac_bits = 0;
    int neg = 0, eq = 0;

    while (*clause == ' ' || *clause == '\t') clause++;
    if (!*clause) continue;

    dot = strchr(clause, '.');
    if (!dot) return -1;
    *dot = '\0';
    fac_str = clause;
    lvl = dot + 1;

    fcur = fac_str;
    while ((ftok = strsep(&fcur, ","))) {
      if (!*ftok) return -1;
      if (!strcmp(ftok, "*")) {
        fac_bits = (1u << LOG_NFACILITIES) - 1u;
      } else {
        int val = logger_lookup(0, ftok);
        if (val < 0) return -1;
        f = LOG_FAC(val);
        if (f < 0 || f >= LOG_NFACILITIES) {
          // Ignore pseudo-facility "mark" safely without OOB access
          if (!strcasecmp(ftok, "mark")) continue;
          return -1;
        }
        fac_bits |= (1u << f);
      }
    }

    while (*lvl == '!' || *lvl == '=') {
      if (*lvl == '!') neg = !neg;
      else eq = 1;
      lvl++;
    }
    if (!*lvl) return -1;

    if (!strcasecmp(lvl, "none")) {
      for (f = 0; f < LOG_NFACILITIES; f++) {
        if (fac_bits & (1u << f)) {
          line_mask[f] = neg ? 0xFF : 0x00;
          eq_seen &= ~(1u << f);
        }
      }
    } else if (!strcmp(lvl, "*")) {
      for (f = 0; f < LOG_NFACILITIES; f++) {
        if (fac_bits & (1u << f)) {
          line_mask[f] = neg ? 0x00 : 0xFF;
          eq_seen &= ~(1u << f);
        }
      }
    } else {
      int p = logger_lookup(1, lvl);
      uint8_t pbits;

      if (p < 0 || p > 7) return -1;
      pbits = eq ? (uint8_t)(1u << p) : (uint8_t)((1u << (p + 1)) - 1u);

      for (f = 0; f < LOG_NFACILITIES; f++) {
        if (!(fac_bits & (1u << f))) continue;
        if (neg) {
          line_mask[f] = line_mask[f] ? (uint8_t)(line_mask[f] & ~pbits)
                                      : (uint8_t)((~pbits) & 0xFF);
        } else if (eq) {
          if (eq_seen & (1u << f)) line_mask[f] |= pbits;
          else {
            line_mask[f] = pbits;
            eq_seen |= (1u << f);
          }
        } else {
          line_mask[f] = pbits;
          eq_seen &= ~(1u << f);
        }
      }
    }
  }

  for (f = 0; f < LOG_NFACILITIES; f++)
    file->mask[f] |= line_mask[f];

  return 0;
}

static struct logfile *add_default_logfile(const char *path)
{
  struct logfile *file = xzalloc(sizeof(*file));

  file->filename = xstrdup((char *)path);
  file->logfd = -1;
  if (!strcmp(path, "-")) {
    file->is_stdout = 1;
    TT.using_stdout = 1;
  }
  memset(file->mask, 0xFF, sizeof(file->mask));
  file->next = TT.lfiles;
  TT.lfiles = file;
  return file;
}

static int parse_config_file(void)
{
  struct logfile *file, **tail;
  FILE *fp;
  char *rawline = NULL;
  size_t cap = 0;
  ssize_t len;
  int lineno = 0;

  TT.using_stdout = 0;

  if (FLAG(K)) {
    add_default_logfile("/dev/kmsg");
    return 0;
  }

  if (FLAG(R)) {
    char *rem = xmprintf("@%s", TT.remote_log);
    add_default_logfile(rem);
    free(rem);
    if (!FLAG(L)) return 0;
  }

  // If -O FILE is explicitly passed without -f CONFIG, log *.* directly to -O FILE
  if (FLAG(O) && !FLAG(f)) {
    add_default_logfile(TT.logfile);
    return 0;
  }

  fp = fopen(TT.config_file, "r");
  if (!fp && FLAG(f)) perror_exit("can't open '%s'", TT.config_file);

  if (!fp) {
    add_default_logfile(FLAG(O) ? TT.logfile : "/var/log/messages");
    return 0;
  }

  while ((len = getline(&rawline, &cap, fp)) > 0) {
    char *p = rawline, *sel, *act;
    int no_sync = 0;
    size_t alen;

    lineno++;
    while (len > 0 && (rawline[len - 1] == '\n' || rawline[len - 1] == '\r'))
      rawline[--len] = '\0';

    while (*p == ' ' || *p == '\t') p++;
    if (!*p || *p == '#') continue;

    // Skip BSD / troglobit block headers (!prog, +host)
    if (*p == '!' || *p == '+') continue;

    sel = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (!strchr(sel, '.')) {
      // Non-selector directive (e.g. troglobit directive); skip cleanly
      continue;
    }
    if (!*p) {
      error_msg("error in '%s' at line %d", TT.config_file, lineno);
      free(rawline);
      fclose(fp);
      return -1;
    }
    *p++ = '\0';

    while (*p == ' ' || *p == '\t') p++;
    act = p;
    // Strip trailing inline comment and trailing whitespace on action
    for (; *p; p++) {
      if (*p == '#' && (p == act || p[-1] == ' ' || p[-1] == '\t')) {
        *p = '\0';
        break;
      }
    }
    alen = strlen(act);
    while (alen > 0 && (act[alen - 1] == ' ' || act[alen - 1] == '\t'))
      act[--alen] = '\0';

    if (!*act) {
      error_msg("error in '%s' at line %d", TT.config_file, lineno);
      free(rawline);
      fclose(fp);
      return -1;
    }

    // '*' wall action: validate selector syntax without opening a file named '*'
    if (!strcmp(act, "*")) {
      struct logfile dummy;
      memset(&dummy, 0, sizeof(dummy));
      if (resolve_config(&dummy, sel) < 0) {
        error_msg("error in '%s' at line %d", TT.config_file, lineno);
        free(rawline);
        fclose(fp);
        return -1;
      }
      continue;
    }

    // Leading '-' before path means omit fsync after each write
    if (act[0] == '-' && act[1] != '\0') {
      no_sync = 1;
      act++;
    }

    for (file = TT.lfiles; file; file = file->next)
      if (!strcmp(file->filename, act)) break;

    if (!file) {
      file = xzalloc(sizeof(*file));
      file->filename = xstrdup(act);
      file->logfd = -1;
      file->no_sync = no_sync;
      if (!strcmp(act, "-")) {
        file->is_stdout = 1;
        TT.using_stdout = 1;
      }
      for (tail = &TT.lfiles; *tail; tail = &(*tail)->next);
      *tail = file;
    } else if (!no_sync) {
      file->no_sync = 0;
    }

    if (resolve_config(file, sel) < 0) {
      error_msg("error in '%s' at line %d", TT.config_file, lineno);
      free(rawline);
      fclose(fp);
      return -1;
    }
  }

  free(rawline);
  fclose(fp);
  return 0;
}

static void open_logfiles(void)
{
  struct logfile *tfd;

  for (tfd = TT.lfiles; tfd; tfd = tfd->next) {
    char *p, *tmpfile;
    long port = 514;

    if (tfd->is_stdout) {
      tfd->logfd = 1;
      continue;
    }

    if (*tfd->filename == '@') {
      struct addrinfo *info = NULL, rp;

      tmpfile = xstrdup(tfd->filename + 1);
      if ((p = strchr(tmpfile, ':'))) {
        char *endptr;

        *p = '\0';
        port = strtol(++p, &endptr, 10);
        if (*endptr || endptr == p || port < 0 || port > 65535)
          error_exit("bad port in %s", tfd->filename);
      }
      memset(&rp, 0, sizeof(rp));
      rp.ai_family = AF_INET;
      rp.ai_socktype = SOCK_DGRAM;
      rp.ai_protocol = IPPROTO_UDP;

      if (getaddrinfo(tmpfile, NULL, &rp, &info) || !info)
        perror_exit("BAD ADDRESS: can't find : %s", tmpfile);
      ((struct sockaddr_in *)info->ai_addr)->sin_port = htons((uint16_t)port);
      memcpy(&tfd->saddr, info->ai_addr, sizeof(tfd->saddr));
      freeaddrinfo(info);

      tfd->logfd = xsocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
      free(tmpfile);
    } else {
      tfd->logfd = open(tfd->filename,
                        O_CREAT | O_WRONLY | O_APPEND | O_NOCTTY | O_CLOEXEC,
                        0666);
    }

    if (tfd->logfd < 0) {
      free(tfd->filename);
      tfd->filename = xstrdup("/dev/console");
      tfd->logfd = open(tfd->filename,
                        O_WRONLY | O_APPEND | O_NOCTTY | O_CLOEXEC);
    }
  }
}

static int write_rotate(struct logfile *tf, int len)
{
  struct stat statf;
  int isreg;
  off_t size = 0;

  if (tf->is_stdout) return write(1, toybuf, len);

  isreg = (!fstat(tf->logfd, &statf) && S_ISREG(statf.st_mode));
  if (isreg) size = statf.st_size;

  if (TT.rot_size > 0 && isreg && (size + len) > (off_t)TT.rot_size * 1024) {
    if (TT.rot_count > 0) {
      size_t bufsz = strlen(tf->filename) + 16;
      char *old_file = xmalloc(bufsz);
      char *new_file = xmalloc(bufsz);
      long i = TT.rot_count - 1;

      for (;;) {
        snprintf(new_file, bufsz, "%s.%ld", tf->filename, i);
        if (!i) break;
        i--;
        snprintf(old_file, bufsz, "%s.%ld", tf->filename, i);
        rename(old_file, new_file);
      }
      rename(tf->filename, new_file);
      unlink(tf->filename);
      free(old_file);
      free(new_file);
      close(tf->logfd);
      tf->logfd = open(tf->filename,
                       O_CREAT | O_WRONLY | O_APPEND | O_NOCTTY | O_CLOEXEC,
                       0666);
      if (tf->logfd < 0) {
        perror_msg("can't open %s", tf->filename);
        return -1;
      }
    } else {
      if (ftruncate(tf->logfd, 0) < 0) perror_msg("ftruncate");
    }
  }
  return write(tf->logfd, toybuf, len);
}

static void logmsg(char *msg, int len)
{
  time_t now;
  char *p, *lvlstr, *facstr;
  char tsbuf[16];
  struct utsname uts;
  int pri = LOG_USER | LOG_NOTICE, fac, lvl, outlen;
  struct logfile *tf;
  char *omsg = msg;
  int olen = len;

  if (len > 0 && *msg == '<' && isdigit((unsigned char)msg[1])) {
    unsigned long v = strtoul(msg + 1, &p, 10);
    if (*p == '>') {
      len -= (int)((p + 1) - msg);
      msg = p + 1;
      if (LOG_FAC(v) >= 0 && LOG_FAC(v) < LOG_NFACILITIES) pri = (int)v;
      else pri = LOG_USER | LOG_PRI(v);
    }
  }

  /* "Jan 18 00:11:22 " -> 16 bytes */
  if (len < 16 || msg[3] != ' ' || msg[6] != ' ' || msg[9] != ':'
      || msg[12] != ':' || msg[15] != ' ') {
    time(&now);
    memcpy(tsbuf, ctime(&now) + 4, 15);
    tsbuf[15] = '\0';
  } else {
    memcpy(tsbuf, msg, 15);
    tsbuf[15] = '\0';
    msg += 16;
    len -= 16;
  }

  fac = LOG_FAC(pri);
  lvl = LOG_PRI(pri);
  if (fac < 0 || fac >= LOG_NFACILITIES) fac = LOG_FAC(LOG_USER);
  if (lvl >= TT.log_prio) return;

  if (FLAG(K)) {
    outlen = snprintf(toybuf, 2048, "<%d> %s", pri, msg);
  } else {
    char facbuf[12], pribuf[12];

    facstr = dec(pri & LOG_FACMASK, facilitynames, facbuf);
    lvlstr = dec(lvl, prioritynames, pribuf);

    p = "local";
    if (!uname(&uts)) p = uts.nodename;
    if (FLAG(S)) outlen = snprintf(toybuf, 2048, "%s %s", tsbuf, msg);
    else outlen = snprintf(toybuf, 2048, "%s %s %s.%s %s",
                           tsbuf, p, facstr, lvlstr, msg);
  }

  if (outlen < 0) return;
  if (outlen >= 2048) {
    outlen = 2047;
    toybuf[2046] = '\n';
    toybuf[2047] = '\0';
  }

  for (tf = TT.lfiles; tf; tf = tf->next) {
    if (tf->logfd < 0) continue;
    if (tf->mask[fac] & (1u << lvl)) {
      int wlen, is_net = (*tf->filename == '@');
      if (is_net)
        wlen = sendto(tf->logfd, omsg, olen, 0,
                      (struct sockaddr *)&tf->saddr, sizeof(tf->saddr));
      else
        wlen = write_rotate(tf, outlen);
      if (wlen < 0)
        perror_msg("write failed file : %s", tf->filename + is_net);
    }
  }
}

static void log_internal(const char *text)
{
  char buf[128];
  int n = snprintf(buf, sizeof(buf), "<46>%s", text);

  if (n > 0 && n < (int)sizeof(buf)) logmsg(buf, n);
}

static void cleanup_logfiles(void)
{
  while (TT.lfiles) {
    struct logfile *fnode = TT.lfiles;

    free(fnode->filename);
    if (fnode->logfd >= 0 && !fnode->is_stdout) close(fnode->logfd);
    TT.lfiles = fnode->next;
    free(fnode);
  }
}

static void cleanup_all(void)
{
  cleanup_logfiles();

  while (TT.lsocks) {
    struct unsocks *fnode = TT.lsocks;

    if (fnode->sd >= 0) {
      close(fnode->sd);
      unlink(fnode->path);
    }
    free(fnode->path);
    TT.lsocks = fnode->next;
    free(fnode);
  }

  if (TT.sigfd[0] >= 0) {
    close(TT.sigfd[0]);
    TT.sigfd[0] = -1;
  }
  if (TT.sigfd[1] >= 0) {
    close(TT.sigfd[1]);
    TT.sigfd[1] = -1;
  }
  if (TT.wrote_pidfile) {
    unlink("/var/run/syslogd.pid");
    TT.wrote_pidfile = 0;
  }
}

static void signal_handler(int sig)
{
  unsigned char ch = (unsigned char)sig;
  int saved = errno;
  ssize_t r = write(TT.sigfd[1], &ch, 1);

  (void)r;
  errno = saved;
}

static void add_listen_sock(const char *path)
{
  struct unsocks *tsd;

  if (!path || !*path) return;
  if (strlen(path) >= sizeof(tsd->sdu.sun_path))
    error_exit("socket path too long: %s", path);

  tsd = xzalloc(sizeof(*tsd));
  tsd->path = xstrdup((char *)path);
  tsd->sd = -1;
  tsd->next = TT.lsocks;
  TT.lsocks = tsd;
}

static void write_pidfile(void)
{
  int fd = open("/var/run/syslogd.pid", O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC,
                0644);

  if (fd >= 0) {
    char spid[32];
    int n = snprintf(spid, sizeof(spid), "%ld\n", (long)getpid());
    writeall(fd, spid, n);
    close(fd);
    TT.wrote_pidfile = 1;
  } else if (!FLAG(n) && geteuid() == 0) {
    perror_msg("can't write /var/run/syslogd.pid");
  }
}

void syslogd_main(void)
{
  struct unsocks *tsd;
  struct arg_list *al;
  int nfds, retval, last_len = 0;
  struct timeval tv;
  fd_set rfds;
  char *buffer = toybuf + 2048, *last_buf = toybuf + 3072;

  TT.sigfd[0] = TT.sigfd[1] = -1;
  TT.config_file = FLAG(f) ? TT.config_file : "/etc/syslog.conf";

  add_listen_sock(FLAG(p) ? TT.unix_socket : "/dev/log");
  for (al = TT.sockets; al; al = al->next) {
    char *copy = xstrdup(al->arg), *cur = copy, *tok;
    while ((tok = strsep(&cur, ":"))) {
      if (*tok) add_listen_sock(tok);
    }
    free(copy);
  }

  nfds = 0;
  for (tsd = TT.lsocks; tsd; tsd = tsd->next) {
    tsd->sdu.sun_family = AF_UNIX;
    strcpy(tsd->sdu.sun_path, tsd->path);
    tsd->sd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (tsd->sd < 0) {
      perror_msg("socket");
      continue;
    }
    fcntl(tsd->sd, F_SETFD, FD_CLOEXEC);
    unlink(tsd->sdu.sun_path);
    if (bind(tsd->sd, (struct sockaddr *)&tsd->sdu, sizeof(tsd->sdu))) {
      perror_msg("bind %s", tsd->sdu.sun_path);
      close(tsd->sd);
      tsd->sd = -1;
      continue;
    }
    chmod(tsd->path, 0666);
    nfds++;
  }
  if (!nfds) {
    error_msg("can't open any socket for listening");
    cleanup_all();
    toys.exitval = 1;
    return;
  }

  // Create self-pipe for signals once (never recreated on SIGHUP)
  xpipe(TT.sigfd);
  fcntl(TT.sigfd[0], F_SETFD, FD_CLOEXEC);
  fcntl(TT.sigfd[1], F_SETFD, FD_CLOEXEC);
  fcntl(TT.sigfd[1], F_SETFL, fcntl(TT.sigfd[1], F_GETFL) | O_NONBLOCK);
  xsignal(SIGHUP, signal_handler);
  xsignal(SIGTERM, signal_handler);
  xsignal(SIGINT, signal_handler);
  xsignal(SIGQUIT, signal_handler);

  if (parse_config_file() == -1) {
    cleanup_all();
    toys.exitval = 1;
    return;
  }
  open_logfiles();

  if (!FLAG(n)) {
    if (daemon(0, TT.using_stdout ? 1 : 0) < 0) perror_exit("daemon");
    toys.optflags |= FLAG_n;
  }
  write_pidfile();

  log_internal("syslogd: started\n");

  for (;;) {
    int maxfd = TT.sigfd[0];

    FD_ZERO(&rfds);
    FD_SET(TT.sigfd[0], &rfds);
    for (tsd = TT.lsocks; tsd; tsd = tsd->next) {
      if (tsd->sd >= 0) {
        FD_SET(tsd->sd, &rfds);
        if (tsd->sd > maxfd) maxfd = tsd->sd;
      }
    }
    tv.tv_usec = 0;
    tv.tv_sec = TT.interval * 60;

    retval = select(maxfd + 1, &rfds, NULL, NULL, TT.interval ? &tv : NULL);
    if (retval < 0) {
      if (errno != EINTR) perror_msg("select");
      continue;
    }
    if (!retval) {
      log_internal("-- MARK --\n");
      continue;
    }
    if (FD_ISSET(TT.sigfd[0], &rfds)) {
      unsigned char sig;

      if (read(TT.sigfd[0], &sig, 1) != 1) continue;
      switch (sig) {
        case SIGTERM:
        case SIGINT:
        case SIGQUIT:
          log_internal("syslogd: exiting\n");
          cleanup_all();
          return;
        case SIGHUP:
          cleanup_logfiles();
          last_len = 0;
          if (parse_config_file() == 0) {
            open_logfiles();
            log_internal("syslogd: started\n");
          }
          break;
        default:
          break;
      }
      continue;
    }

    for (tsd = TT.lsocks; tsd; tsd = tsd->next) {
      int sd = tsd->sd;
      if (sd >= 0 && FD_ISSET(sd, &rfds)) {
        int len = read(sd, buffer, 1022);

        while (len > 0 && (buffer[len - 1] == '\n' || buffer[len - 1] == '\0'))
          len--;

        if (len > 0) {
          buffer[len++] = '\n';
          buffer[len] = '\0';
          if (FLAG(D) && len == last_len && !memcmp(last_buf, buffer, len))
            break;

          memcpy(last_buf, buffer, len);
          last_len = len;
          logmsg(buffer, len);
        }
        break;
      }
    }
  }
}
