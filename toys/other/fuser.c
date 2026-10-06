/* fuser.c - identify processes using files or sockets
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Written from the fuser(1) manual page and proc(5); the output layout was
 * matched by running the reference program, not by reading its source.

USE_FUSER(NEWTOY(fuser, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config FUSER
  bool "fuser"
  default y
  help
    usage: fuser [-fIMuvw] [-a|-s] [-4|-6] [-c|-m|-n SPACE] [-k [-i] [-SIGNAL]] NAME...
           fuser -l
           fuser -V

    Show which processes use the named files, sockets or filesystems. The
    process ids go to stdout, the names and access letters to stderr.

    -a  Show unused files too           -s  Silent (only the exit status)
    -c  Same as -m                      -m  Show all processes using the
                                            filesystem of NAME
    -M  Only if NAME is a mount point   -n SPACE  Name space: file, tcp, udp
    -k  Kill the processes (with -SIGNAL, default KILL); -i asks first
    -w  With -k, kill only writers      -u  Show the user of each process
    -v  Verbose table                   -l  List the signal names
    -4/-6  IPv4 or IPv6 sockets only    -V  Version

    A name like 80/tcp or 53/udp selects sockets: [local_port][,rmt_host]
    [,rmt_port]. Access letters: c cwd, e executable, f open file, F open
    for writing, r root, m mapped.
*/

#define FOR_fuser
#include "toys.h"
#include <getopt.h>
#include <mntent.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/sysmacros.h>

#define A_FILE 1
#define A_WRITE 2
#define A_ROOT 4
#define A_CWD 8
#define A_EXE 16
#define A_MAP 32

struct hit {
  int pid, acc;
};

static struct {
  int a, i, k, m, M, s, u, v, w, sig, four, six, verbose_started;
  char *space;
} F;

static const char *usage_text =
"Usage: fuser [-fIMuvw] [-a|-s] [-4|-6] [-c|-m|-n SPACE]\n"
"             [-k [-i] [-SIGNAL]] NAME...\n"
"       fuser -l\n"
"       fuser -V\n"
"Show which processes use the named files, sockets, or filesystems.\n"
"\n"
"  -a,--all              display unused files too\n"
"  -i,--interactive      ask before killing (ignored without -k)\n"
"  -I,--inode            use always inodes to compare files\n"
"  -k,--kill             kill processes accessing the named file\n"
"  -l,--list-signals     list available signal names\n"
"  -m,--mount            show all processes using the named filesystems or\n"
"                        block device\n"
"  -M,--ismountpoint     fulfill request only if NAME is a mount point\n"
"  -n,--namespace SPACE  search in this name space (file, udp, or tcp)\n"
"  -s,--silent           silent operation\n"
"  -SIGNAL               send this signal instead of SIGKILL\n"
"  -u,--user             display user IDs\n"
"  -v,--verbose          verbose output\n"
"  -w,--writeonly        kill only processes with write access\n"
"  -V,--version          display version information\n"
"  -4,--ipv4             search IPv4 sockets only\n"
"  -6,--ipv6             search IPv6 sockets only\n"
"  udp/tcp names: [local_port][,[rmt_host][,[rmt_port]]]\n"
"\n";

static void usage(char *msg)
{
  if (msg) fprintf(stderr, "%s\n", msg);
  fputs(usage_text, stderr);
  fflush(stderr);
  toys.exitval = 1;
  xexit();
}

static void out(char *fmt, ...)
{
  va_list va;

  va_start(va, fmt);
  vfprintf(stdout, fmt, va);
  va_end(va);
  fflush(stdout);
}

static void err(char *fmt, ...)
{
  va_list va;

  va_start(va, fmt);
  vfprintf(stderr, fmt, va);
  va_end(va);
  fflush(stderr);
}

static int int_cmp(const void *a, const void *b)
{
  return *(int *)a - *(int *)b;
}

static int *all_pids(int *count)
{
  DIR *dir = opendir("/proc");
  struct dirent *de;
  int *pids = 0, n = 0, cap = 0;

  if (!dir) perror_exit("/proc");
  while ((de = readdir(dir))) {
    int pid = atoi(de->d_name);

    if (pid < 1 || strspn(de->d_name, "0123456789") != strlen(de->d_name))
      continue;
    if (n == cap) pids = xrealloc(pids, (cap = cap ? cap*2 : 256)*sizeof(int));
    pids[n++] = pid;
  }
  closedir(dir);
  qsort(pids, n, sizeof(int), int_cmp);
  *count = n;

  return pids;
}

// is the file at "path" the target?  (-m: same device only)
static int match(char *path, struct stat *want, int dev_only)
{
  struct stat st;

  if (stat(path, &st)) return 0;
  if (st.st_dev != want->st_dev) return 0;

  return dev_only || st.st_ino == want->st_ino;
}

static int fd_writable(int pid, char *fd)
{
  char path[96];
  char *s;
  long fl;

  sprintf(path, "/proc/%d/fdinfo/%s", pid, fd);
  if (!(s = readfile(path, toybuf, 512))) return 0;
  if (!(s = strstr(s, "flags:"))) return 0;
  fl = strtol(s+6, 0, 8);

  return (fl&O_ACCMODE) != O_RDONLY;
}

// file name space: find processes using the file described by want
static int file_hits(struct stat *want, int dev_only, struct hit **hits)
{
  int n, i, count = 0, self = getpid();
  int *pids = all_pids(&n);
  struct hit *h = xmalloc((n+1)*sizeof(*h));

  for (i = 0; i<n; i++) {
    char path[96];
    int acc = 0;
    DIR *dir;
    FILE *fp;

    if (pids[i] == self) continue;
    sprintf(path, "/proc/%d/root", pids[i]);
    if (match(path, want, dev_only)) acc |= A_ROOT;
    sprintf(path, "/proc/%d/cwd", pids[i]);
    if (match(path, want, dev_only)) acc |= A_CWD;
    sprintf(path, "/proc/%d/exe", pids[i]);
    if (match(path, want, dev_only)) acc |= A_EXE;
    sprintf(path, "/proc/%d/fd", pids[i]);
    if ((dir = opendir(path))) {
      struct dirent *de;

      while ((de = readdir(dir))) {
        char fp2[320];

        if (de->d_name[0] == '.') continue;
        snprintf(fp2, sizeof(fp2), "/proc/%d/fd/%s", pids[i], de->d_name);
        if (!match(fp2, want, dev_only)) continue;
        acc |= fd_writable(pids[i], de->d_name) ? A_WRITE : A_FILE;
      }
      closedir(dir);
    }
    sprintf(path, "/proc/%d/maps", pids[i]);
    if (!dev_only && !(acc&A_EXE) && (fp = fopen(path, "r"))) {
      char line[1024];

      while (fgets(line, sizeof(line), fp)) {
        unsigned maj, min;
        unsigned long long ino;
        char *s = line;
        int k;

        // address perms offset dev inode
        for (k = 0; k<3 && s; k++) {
          s = strchr(s, ' ');
          if (s) s++;
        }
        if (!s || sscanf(s, "%x:%x %llu", &maj, &min, &ino) != 3) continue;
        if (!ino) continue;
        if (makedev(maj, min) != want->st_dev) continue;
        if (ino == want->st_ino) {
          acc |= A_MAP;
          break;
        }
      }
      fclose(fp);
    }
    if (acc) {
      h[count].pid = pids[i];
      h[count++].acc = acc;
    }
  }
  free(pids);
  *hits = h;

  return count;
}

struct sockspec {
  int lport, rport;       // -1 when not given
  int haverem;
  struct in6_addr rem;
};

static int parse_port(char *s, char *what, char *proto)
{
  struct addrinfo hints = {0}, *ai;
  int rc, port;

  if (!*s) return -1;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = !strcmp(proto, "udp") ? SOCK_DGRAM : SOCK_STREAM;
  if ((rc = getaddrinfo(0, s, &hints, &ai))) {
    err("Cannot resolve %s port %s: %s\n", what, s, gai_strerror(rc));
    return -2;
  }
  port = ai->ai_family == AF_INET6 ?
    ntohs(((struct sockaddr_in6 *)ai->ai_addr)->sin6_port) :
    ntohs(((struct sockaddr_in *)ai->ai_addr)->sin_port);
  freeaddrinfo(ai);

  return port ? port : -1;
}

static int parse_spec(char *spec, char *proto, struct sockspec *ss)
{
  char *copy = xstrdup(spec), *rh, *rp;

  ss->lport = ss->rport = -1;
  ss->haverem = 0;
  rh = strchr(copy, ',');
  if (rh) *rh++ = 0;
  rp = rh ? strchr(rh, ',') : 0;
  if (rp) *rp++ = 0;
  if ((ss->lport = parse_port(copy, "local", proto)) == -2) goto bad;
  if (rp && (ss->rport = parse_port(rp, "remote", proto)) == -2) goto bad;
  if (rh && *rh) {
    struct addrinfo hints = {0}, *ai;
    int rc;

    hints.ai_family = AF_UNSPEC;
    if ((rc = getaddrinfo(rh, 0, &hints, &ai))) {
      err("Cannot resolve remote host %s: %s\n", rh, gai_strerror(rc));
      goto bad;
    }
    if (ai->ai_family == AF_INET6)
      ss->rem = ((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
    else {
      struct in_addr a = ((struct sockaddr_in *)ai->ai_addr)->sin_addr;

      memset(&ss->rem, 0, sizeof(ss->rem));
      ss->rem.s6_addr[10] = ss->rem.s6_addr[11] = 0xff;
      memcpy(ss->rem.s6_addr+12, &a, 4);
    }
    ss->haverem = 1;
    freeaddrinfo(ai);
  }
  free(copy);

  return 0;
bad:
  free(copy);

  return 1;
}

// collect the inodes of the sockets that match the spec
static int sock_inodes(char *proto, struct sockspec *ss, unsigned long **inodes)
{
  char *files[2] = {xmprintf("/proc/net/%s", proto),
                    xmprintf("/proc/net/%s6", proto)};
  unsigned long *list = 0;
  int n = 0, v;

  for (v = 0; v<2; v++) {
    FILE *fp;
    char line[512];

    if ((v == 0 && F.six) || (v == 1 && F.four)) continue;
    if (!(fp = fopen(files[v], "r"))) continue;
    if (!fgets(line, sizeof(line), fp)) {
      fclose(fp);
      continue;
    }
    while (fgets(line, sizeof(line), fp)) {
      char la[64], ra[64];
      unsigned lp, rp;
      unsigned long ino;
      int k;
      struct in6_addr rem;

      if (sscanf(line, " %*d: %63[0-9A-Fa-f]:%x %63[0-9A-Fa-f]:%x %*x %*s %*s %*s %*d %*d %lu",
                 la, &lp, ra, &rp, &ino) != 5) continue;
      if (!ino) continue;
      if (ss->lport >= 0 && (int)lp != ss->lport) continue;
      if (ss->rport >= 0 && (int)rp != ss->rport) continue;
      if (ss->haverem) {
        memset(&rem, 0, sizeof(rem));
        if (v == 0) {
          unsigned long a = strtoul(ra, 0, 16);

          rem.s6_addr[10] = rem.s6_addr[11] = 0xff;
          memcpy(rem.s6_addr+12, &a, 4);
        } else for (k = 0; k<4; k++) {
          char word[9];
          unsigned long w;

          memcpy(word, ra+k*8, 8);
          word[8] = 0;
          w = strtoul(word, 0, 16);
          memcpy(rem.s6_addr+k*4, &w, 4);
        }
        if (memcmp(&rem, &ss->rem, sizeof(rem))) continue;
      }
      list = xrealloc(list, (n+1)*sizeof(*list));
      list[n++] = ino;
    }
    fclose(fp);
  }
  free(files[0]);
  free(files[1]);
  *inodes = list;

  return n;
}

static int sock_hits(char *proto, struct sockspec *ss, struct hit **hits)
{
  unsigned long *inodes;
  int ni = sock_inodes(proto, ss, &inodes), n, i, count = 0, self = getpid();
  int *pids = all_pids(&n);
  struct hit *h = xmalloc((n+1)*sizeof(*h));

  for (i = 0; ni && i<n; i++) {
    char path[96];
    DIR *dir;
    int found = 0;

    if (pids[i] == self) continue;
    sprintf(path, "/proc/%d/fd", pids[i]);
    if (!(dir = opendir(path))) continue;
    for (;;) {
      struct dirent *de = readdir(dir);
      char fp2[320], link[64];
      unsigned long ino;
      int k, len;

      if (!de) break;
      if (de->d_name[0] == '.') continue;
      snprintf(fp2, sizeof(fp2), "/proc/%d/fd/%s", pids[i], de->d_name);
      if ((len = readlink(fp2, link, sizeof(link)-1)) < 1) continue;
      link[len] = 0;
      if (sscanf(link, "socket:[%lu]", &ino) != 1) continue;
      for (k = 0; k<ni; k++) if (inodes[k] == ino) break;
      if (k < ni) {
        found = 1;
        break;
      }
    }
    closedir(dir);
    if (found) {
      h[count].pid = pids[i];
      h[count++].acc = A_WRITE;
    }
  }
  free(pids);
  free(inodes);
  *hits = h;

  return count;
}

static char *proc_user(int pid)
{
  char path[64];
  struct stat st;
  struct passwd *pw;

  sprintf(path, "/proc/%d", pid);
  if (stat(path, &st)) return xstrdup("?");
  pw = getpwuid(st.st_uid);

  return pw ? xstrdup(pw->pw_name) : xmprintf("%u", st.st_uid);
}

static char *proc_comm(int pid)
{
  char path[64], *s, *e;

  sprintf(path, "/proc/%d/stat", pid);
  if (!(s = readfile(path, toybuf, sizeof(toybuf)))) return xstrdup("?");
  if (!(s = strchr(s, '(')) || !(e = strrchr(s, ')'))) return xstrdup("?");

  return xstrndup(s+1, e-s-1);
}

static void header(void)
{
  if (F.v && !F.verbose_started) {
    err("                     USER        PID ACCESS COMMAND\n");
    F.verbose_started = 1;
  }
}

static char *access_str(int acc)
{
  static char buf[8];

  buf[0] = acc&A_WRITE ? 'F' : acc&A_FILE ? 'f' : '.';
  buf[1] = acc&A_ROOT ? 'r' : '.';
  buf[2] = acc&A_CWD ? 'c' : '.';
  buf[3] = acc&A_EXE ? 'e' : '.';
  buf[4] = acc&A_MAP ? 'm' : '.';
  buf[5] = 0;

  return buf;
}

// kernel mount rows for verbose output; returns the number found
static int mount_rows(char *name, struct stat *st, int by_dev, char ***mps)
{
  FILE *fp = setmntent("/proc/mounts", "r");
  struct mntent *me;
  int n = 0;

  *mps = 0;
  if (!fp) return 0;
  while ((me = getmntent(fp))) {
    struct stat ms;
    int hit = 0;

    if (by_dev) hit = !stat(me->mnt_dir, &ms) && ms.st_dev == st->st_dev;
    else hit = !strcmp(me->mnt_dir, name);
    if (!hit) continue;
    *mps = xrealloc(*mps, (n+1)*sizeof(char *));
    (*mps)[n++] = xstrdup(me->mnt_dir);
  }
  endmntent(fp);

  return n;
}

static void report(char *name, struct hit *h, int nh, char **mps, int nmp)
{
  int i, row = 0, width = F.v ? 21 : 20, len = strlen(name)+1;

  if (F.s) return;
  if (!nh && !nmp) {
    if (F.a) {
      header();
      err("%s:\n", name);
    }
    return;
  }
  header();
  err("%s:", name);
  if (len <= 20) err("%*s", width-len, "");
  else if (F.v) err("\n%21s", "");
  if (F.v) {
    for (i = 0; i<nmp; i++) {
      if (row++) err("%21s", "");
      err("%-8s ", "root");
      out("%6s", "kernel");
      err(" mount %s\n", mps[i]);
    }
    for (i = 0; i<nh; i++) {
      char *user = proc_user(h[i].pid), *comm = proc_comm(h[i].pid);

      if (row++) err("%21s", "");
      err("%-8s ", user);
      out("%6d", h[i].pid);
      err(" %s %s%s%s%s\n", access_str(h[i].acc), F.u ? "(" : "",
          F.u ? user : "", F.u ? ")" : "", comm);
      free(user);
      free(comm);
    }
  } else {
    for (i = 0; i<nh; i++) {
      char letters[8], *l = letters;

      out("%6d", h[i].pid);
      if (h[i].acc&A_ROOT) *l++ = 'r';
      if (h[i].acc&A_CWD) *l++ = 'c';
      if (h[i].acc&A_EXE) *l++ = 'e';
      if (h[i].acc&A_MAP) *l++ = 'm';
      *l = 0;
      err("%s", letters);
      if (F.u) {
        char *user = proc_user(h[i].pid);

        err("(%s)", user);
        free(user);
      }
    }
    err("\n");
  }
}

static int killed;

static void kill_hits(struct hit *h, int nh)
{
  int i;

  for (i = 0; i<nh; i++) {
    if (F.w && !(h[i].acc&A_WRITE)) continue;
    if (F.i) {
      char ans[16];

      err("Kill process %d ? (y/N) ", h[i].pid);
      if (!fgets(ans, sizeof(ans), stdin) || (*ans != 'y' && *ans != 'Y'))
        continue;
    }
    if (!kill(h[i].pid, F.sig)) killed = 1;
    else err("Could not kill process %d: %s\n", h[i].pid, strerror(errno));
  }
}

static void fuser_list_signals(void)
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

void fuser_main(void)
{
  static struct option lopts[] = {
    {"all", 0, 0, 'a'}, {"interactive", 0, 0, 'i'}, {"inode", 0, 0, 'I'},
    {"kill", 0, 0, 'k'}, {"list-signals", 0, 0, 'l'}, {"mount", 0, 0, 'm'},
    {"ismountpoint", 0, 0, 'M'}, {"namespace", 1, 0, 'n'},
    {"silent", 0, 0, 's'}, {"user", 0, 0, 'u'}, {"verbose", 0, 0, 'v'},
    {"writeonly", 0, 0, 'w'}, {"version", 0, 0, 'V'}, {"ipv4", 0, 0, '4'},
    {"ipv6", 0, 0, '6'}, {0, 0, 0, 0}
  };
  char shortopt[4], **args = toys.argv+1, **names = 0, *space = "file";
  int nnames = 0, i, found = 0, optsdone = 0, sig, list = 0;
  (void)optsdone;

  F.sig = SIGKILL;
  for (; *args; args++) {
    char *a = *args;

    if (optsdone || a[0] != '-' || !a[1]) {
      names = xrealloc(names, (nnames+1)*sizeof(char *));
      names[nnames++] = a;
      continue;
    }
    if (!strcmp(a, "--")) break;
    if (a[1] == '-') {
      char *eq = strchr(a+2, '=');
      int len = eq ? eq-(a+2) : strlen(a+2);
      struct option *o;

      for (o = lopts; o->name; o++)
        if (strlen(o->name) == len && !strncmp(o->name, a+2, len)) break;
      if (!o->name) {
        char *m = xmprintf("fuser: Invalid option %s", a);

        usage(m);
      }
      if (o->val == 'n') {
        if (eq) space = eq+1;
        else if (args[1]) space = *++args;
        else usage("fuser: Invalid option --namespace");
        continue;
      }
      shortopt[0] = '-';
      shortopt[1] = o->val;
      shortopt[2] = 0;
      a = shortopt;
    } else if (strspn(a+1, "0123456789") == strlen(a+1) &&
               strcmp(a, "-4") && strcmp(a, "-6")) {
      F.sig = atoi(a+1);
      continue;
    } else if (strlen(a+1) > 1 && strspn(a+1, "ABCDEFGHIJKLMNOPQRSTUVWXYZ+-0123456789")
               == strlen(a+1) && (sig = sig_to_num(a+1)) > 0) {
      F.sig = sig;
      continue;
    }
    for (i = 1; a[i]; i++) {
      switch (a[i]) {
        case 'a': F.a = 1; break;
        case 'i': F.i = 1; break;
        case 'I': case 'f': break;
        case 'k': F.k = 1; break;
        case 'l': list = 1; break;
        case 'm': case 'c': F.m = 1; break;
        case 'M': F.M = 1; break;
        case 'n':
          if (a[i+1]) space = a+i+1;
          else if (args[1]) space = *++args;
          else usage("fuser: Invalid option n");
          i = strlen(a)-1;
          break;
        case 's': F.s = 1; break;
        case 'u': F.u = 1; break;
        case 'v': F.v = 1; break;
        case 'w': F.w = 1; break;
        case 'V':
          fputs("fuser (curio)\n", stderr);
          return;
        case '4': F.four = 1; break;
        case '6': F.six = 1; break;
        default: {
          char *m = xmprintf("fuser: Invalid option %c", a[i]);

          usage(m);
        }
      }
    }
  }
  if (list) {
    fuser_list_signals();
    return;
  }
  if (F.a && F.s) usage("all option cannot be used with silent option.");
  if (!nnames) usage("No process specification given");
  if (strcmp(space, "file") && strcmp(space, "tcp") && strcmp(space, "udp"))
    usage("Invalid namespace name");
  if (F.m) space = "file";

  // resolve all the names first (errors come before any output)
  {
    char **rname = xmalloc(nnames*sizeof(char *));
    struct stat *sts = xmalloc(nnames*sizeof(struct stat));
    char **proto = xmalloc(nnames*sizeof(char *));
    char **sspec = xmalloc(nnames*sizeof(char *));
    struct sockspec *specs = xzalloc(nnames*sizeof(*specs));
    int *ok = xzalloc(nnames*sizeof(int));

    for (i = 0; i<nnames; i++) {
      char *n = names[i], *slash = strrchr(n, '/');
      char *pr = 0;

      proto[i] = 0;
      if (!strcmp(space, "tcp") || !strcmp(space, "udp")) pr = space;
      else if (!F.m && slash && (!strcmp(slash, "/tcp") || !strcmp(slash, "/udp"))
               && access(n, F_OK)) pr = slash+1;
      if (pr) {
        proto[i] = pr;
        if (slash && !strcmp(slash+1, pr)) {
          sspec[i] = xstrndup(n, slash-n);
          rname[i] = n;
        } else {
          sspec[i] = n;
          rname[i] = xmprintf("%s/%s", n, pr);
        }
        ok[i] = !parse_spec(sspec[i], pr, &specs[i]);
        continue;
      }
      if (!(rname[i] = realpath(n, 0)) || stat(rname[i], &sts[i])) {
        err("Specified filename %s does not exist.\n", n);
        rname[i] = n;
        ok[i] = 0;
        continue;
      }
      if (F.M) {
        char **mps;

        if (!mount_rows(rname[i], &sts[i], 0, &mps)) {
          err("Specified filename %s is not a mountpoint.\n", rname[i]);
          ok[i] = 0;
          continue;
        }
      }
      ok[i] = 1;
    }
    for (i = 0; i<nnames; i++) {
      struct hit *h = 0;
      int nh = 0, nmp = 0;
      char **mps = 0;

      if (!ok[i]) {
        // the reference prints unused names with -a even when missing
        if (F.a && !F.s && strcmp(rname[i], names[i]) == 0) {
          header();
          err("%s:\n", names[i]);
        }
        continue;
      }
      if (proto[i]) {
        nh = sock_hits(proto[i], &specs[i], &h);
      } else {
        struct stat *st = &sts[i];

        if (F.m && S_ISBLK(st->st_mode)) st->st_dev = st->st_rdev;
        nh = file_hits(st, F.m, &h);
        if (F.v) nmp = mount_rows(rname[i], st, F.m, &mps);
      }
      if (nh || nmp) found = 1;
      report(rname[i], h, nh, mps, nmp);
      if (F.k && nh) kill_hits(h, nh);
      free(h);
    }
  }
  toys.exitval = !(F.k && F.i ? killed : found);
}
