/* ss.c - Display socket statistics.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>

USE_SS(NEWTOY(ss, "tuwxlanp46Hs", TOYFLAG_USR|TOYFLAG_BIN))

config SS
  bool "ss"
  default y
  help
    usage: ss [-tuwxlanp46Hs]

    Display socket statistics from /proc/net.

    -t	Display TCP sockets
    -u	Display UDP sockets
    -w	Display RAW sockets
    -x	Display UNIX domain sockets
    -l	Display listening sockets
    -a	Display both listening and non-listening sockets
    -n	Do not resolve service names
    -p	Show process using socket
    -4	Display only IPv4 sockets
    -6	Display only IPv6 sockets
    -H	Suppress header line
    -s	Print summary statistics
*/

#define FOR_ss
#include "toys.h"

struct ss_proc {
  struct ss_proc *next;
  unsigned long inode;
  char info[128];
};

GLOBALS(
  struct ss_proc *procs;
  int header_printed;
)

static void ss_add_proc(unsigned long inode, const char *comm, int pid, int fd)
{
  struct ss_proc *p;
  char entry[64];

  snprintf(entry, sizeof(entry), "(\"%s\",pid=%d,fd=%d)", comm, pid, fd);
  for (p = TT.procs; p; p = p->next) {
    if (p->inode == inode) {
      if (strlen(p->info) + strlen(entry) + 2 < sizeof(p->info)) {
        strcat(p->info, ",");
        strcat(p->info, entry);
      }
      return;
    }
  }
  p = xzalloc(sizeof(*p));
  p->inode = inode;
  xstrncpy(p->info, entry, sizeof(p->info));
  p->next = TT.procs;
  TT.procs = p;
}

static const char *ss_find_proc(unsigned long inode)
{
  struct ss_proc *p;

  for (p = TT.procs; p; p = p->next)
    if (p->inode == inode) return p->info;
  return 0;
}

static void ss_scan_procs(void)
{
  DIR *dp = opendir("/proc");
  struct dirent *de;

  if (!dp) return;
  while ((de = readdir(dp))) {
    char *end, path[128], comm[64];
    long pid;
    DIR *fdp;
    struct dirent *fde;
    FILE *fp;

    if (!isdigit((unsigned char)de->d_name[0])) continue;
    pid = strtol(de->d_name, &end, 10);
    if (*end || pid <= 0) continue;

    snprintf(path, sizeof(path), "/proc/%ld/comm", pid);
    strcpy(comm, "?");
    if ((fp = fopen(path, "r"))) {
      if (fgets(comm, sizeof(comm), fp)) chomp(comm);
      fclose(fp);
    }

    snprintf(path, sizeof(path), "/proc/%ld/fd", pid);
    if (!(fdp = opendir(path))) continue;
    while ((fde = readdir(fdp))) {
      char linkpath[160], target[128];
      ssize_t n;

      if (!isdigit((unsigned char)fde->d_name[0])) continue;
      snprintf(linkpath, sizeof(linkpath), "%s/%s", path, fde->d_name);
      n = readlink(linkpath, target, sizeof(target) - 1);
      if (n <= 0) continue;
      target[n] = 0;
      if (!strncmp(target, "socket:[", 8)) {
        unsigned long ino = strtoul(target + 8, 0, 10);
        if (ino) ss_add_proc(ino, comm, (int)pid, atoi(fde->d_name));
      }
    }
    closedir(fdp);
  }
  closedir(dp);
}

static void ss_print_header(void)
{
  if (FLAG(H) || TT.header_printed) return;
  TT.header_printed = 1;
  printf("%-6s %-10s %-6s %-6s %-32s %-32s%s\n",
         "Netid", "State", "Recv-Q", "Send-Q",
         "Local Address:Port", "Peer Address:Port",
         FLAG(p) ? " Process" : "");
}

static void ss_format_addr(int af, void *addr, unsigned port, const char *proto,
  char *out, size_t outsz)
{
  char ip[INET6_ADDRSTRLEN], pbuf[32];
  int is_any = 0;

  if (!inet_ntop(af, addr, ip, sizeof(ip))) strcpy(ip, "?");
  if (af == AF_INET && !strcmp(ip, "0.0.0.0")) is_any = 1;
  else if (af == AF_INET6 && !strcmp(ip, "::")) is_any = 1;

  if (!port) {
    strcpy(pbuf, "*");
  } else if (!FLAG(n)) {
    struct servent *se = getservbyport(htons((uint16_t)port), proto);
    if (se) xstrncpy(pbuf, se->s_name, sizeof(pbuf));
    else snprintf(pbuf, sizeof(pbuf), "%u", port);
  } else {
    snprintf(pbuf, sizeof(pbuf), "%u", port);
  }

  if (af == AF_INET6) {
    if (is_any && !FLAG(n)) snprintf(out, outsz, "*:%s", pbuf);
    else snprintf(out, outsz, "[%s]:%s", ip, pbuf);
  } else {
    if (is_any && !FLAG(n)) snprintf(out, outsz, "*:%s", pbuf);
    else snprintf(out, outsz, "%s:%s", ip, pbuf);
  }
}

static void ss_show_inet(const char *path, const char *netid,
  const char *serv_proto, int af)
{
  static const char *tcp_states[] = {
    "UNKNOWN", "ESTAB", "SYN-SENT", "SYN-RECV", "FIN-WAIT-1", "FIN-WAIT-2",
    "TIME-WAIT", "UNCONN", "CLOSE-WAIT", "LAST-ACK", "LISTEN", "CLOSING"
  };
  FILE *fp = fopen(path, "r");
  int is_tcp = !strcmp(netid, "tcp");

  if (!fp) return;
  (void)fgets(toybuf, sizeof(toybuf), fp); // header

  while (fgets(toybuf, sizeof(toybuf), fp)) {
    union {
      uint32_t v4;
      uint32_t v6[4];
    } laddr, raddr;
    unsigned lport, rport, state, txq, rxq, uid;
    unsigned long inode;
    int is_listen;
    const char *st;
    char lbuf[80], rbuf[80];

    if (af == AF_INET6) {
      if (sscanf(toybuf,
          " %*d: %8x%8x%8x%8x:%x %8x%8x%8x%8x:%x %x %x:%x %*X:%*X %*X %u %*d %lu",
          &laddr.v6[0], &laddr.v6[1], &laddr.v6[2], &laddr.v6[3], &lport,
          &raddr.v6[0], &raddr.v6[1], &raddr.v6[2], &raddr.v6[3], &rport,
          &state, &txq, &rxq, &uid, &inode) != 15) continue;
    } else {
      if (sscanf(toybuf,
          " %*d: %x:%x %x:%x %x %x:%x %*X:%*X %*X %u %*d %lu",
          &laddr.v4, &lport, &raddr.v4, &rport, &state, &txq, &rxq,
          &uid, &inode) != 9) continue;
    }

    is_listen = is_tcp ? (state == 10) : (rport == 0);
    if (!FLAG(a)) {
      if (FLAG(l) && !is_listen) continue;
      if (!FLAG(l) && is_listen) continue;
    }

    if (is_tcp) {
      st = (state < ARRAY_LEN(tcp_states)) ? tcp_states[state] : "UNKNOWN";
    } else {
      st = (state == 1) ? "ESTAB" : "UNCONN";
    }

    ss_format_addr(af, &laddr, lport, serv_proto, lbuf, sizeof(lbuf));
    ss_format_addr(af, &raddr, rport, serv_proto, rbuf, sizeof(rbuf));

    ss_print_header();
    printf("%-6s %-10s %-6u %-6u %-32s %-32s",
           netid, st, rxq, txq, lbuf, rbuf);
    if (FLAG(p)) {
      const char *proc = ss_find_proc(inode);
      if (proc) printf(" users:(%s)", proc);
    }
    putchar('\n');
  }
  fclose(fp);
}

static void ss_show_unix(void)
{
  FILE *fp = fopen("/proc/net/unix", "r");

  if (!fp) return;
  (void)fgets(toybuf, sizeof(toybuf), fp); // header

  while (fgets(toybuf, sizeof(toybuf), fp)) {
    char *line = chomp(toybuf), *path = 0;
    unsigned long refcnt, flags, type, state, inode;
    int pos = 0, is_listen;
    const char *netid, *st;

    if (sscanf(line, "%*x: %lX %*X %lX %lX %lX %lu%n",
               &refcnt, &flags, &type, &state, &inode, &pos) < 5) continue;
    if (pos > 0) {
      path = line + pos;
      while (*path == ' ' || *path == '\t') path++;
      if (!*path) path = 0;
    }

    if (type == 1) netid = "u_str";
    else if (type == 2) netid = "u_dgr";
    else if (type == 5) netid = "u_seq";
    else if (type == 3) netid = "u_raw";
    else netid = "u_unk";

    if (state == 1 && (flags & (1UL << 16))) st = "LISTEN";
    else if (state == 1) st = "UNCONN";
    else if (state == 2) st = "SYN-SENT";
    else if (state == 3) st = "ESTAB";
    else if (state == 4) st = "DISCONN";
    else st = "UNKNOWN";

    is_listen = !strcmp(st, "LISTEN") || (!strcmp(st, "UNCONN") && path);
    if (!FLAG(a)) {
      if (FLAG(l) && !is_listen) continue;
      if (!FLAG(l) && strcmp(st, "ESTAB")) continue;
    }

    ss_print_header();
    printf("%-6s %-10s %-6u %-6u %-32s %-32s",
           netid, st, 0U, 0U, path ? path : "*", "*");
    if (FLAG(p)) {
      const char *proc = ss_find_proc(inode);
      if (proc) printf(" users:(%s)", proc);
    }
    putchar('\n');
  }
  fclose(fp);
}

static int read_sockstat_val(const char *path, const char *section,
  const char *key)
{
  FILE *fp = fopen(path, "r");
  int val = 0;
  size_t slen = strlen(section), klen = strlen(key);

  if (!fp) return 0;
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    if (!strncmp(toybuf, section, slen) && toybuf[slen] == ':') {
      char *p = toybuf + slen + 1;
      while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!strncmp(p, key, klen) && isspace((unsigned char)p[klen])) {
          val = atoi(p + klen + 1);
          fclose(fp);
          return val;
        }
        while (*p && !isspace((unsigned char)*p)) p++;
      }
    }
  }
  fclose(fp);
  return val;
}

static void ss_show_summary(void)
{
  int total = read_sockstat_val("/proc/net/sockstat", "sockets", "used");
  int tcp_inuse = read_sockstat_val("/proc/net/sockstat", "TCP", "inuse");
  int tcp_orphan = read_sockstat_val("/proc/net/sockstat", "TCP", "orphan");
  int tcp_tw = read_sockstat_val("/proc/net/sockstat", "TCP", "tw");
  int tcp_alloc = read_sockstat_val("/proc/net/sockstat", "TCP", "alloc");
  int udp_inuse = read_sockstat_val("/proc/net/sockstat", "UDP", "inuse");
  int raw_inuse = read_sockstat_val("/proc/net/sockstat", "RAW", "inuse");
  int frag_inuse = read_sockstat_val("/proc/net/sockstat", "FRAG", "inuse");

  int tcp6_inuse = read_sockstat_val("/proc/net/sockstat6", "TCP6", "inuse");
  int udp6_inuse = read_sockstat_val("/proc/net/sockstat6", "UDP6", "inuse");
  int raw6_inuse = read_sockstat_val("/proc/net/sockstat6", "RAW6", "inuse");
  int frag6_inuse = read_sockstat_val("/proc/net/sockstat6", "FRAG6", "inuse");

  int tcp_total = tcp_inuse + tcp6_inuse;
  int udp_total = udp_inuse + udp6_inuse;
  int raw_total = raw_inuse + raw6_inuse;
  int frag_total = frag_inuse + frag6_inuse;
  int inet4 = raw_inuse + udp_inuse + tcp_inuse;
  int inet6 = raw6_inuse + udp6_inuse + tcp6_inuse;
  int tcp_estab = 0;

  // Count established TCP sockets from /proc/net/tcp{,6}
  {
    const char *files[] = {"/proc/net/tcp", "/proc/net/tcp6"};
    int i;
    for (i = 0; i < 2; i++) {
      FILE *fp = fopen(files[i], "r");
      if (!fp) continue;
      (void)fgets(toybuf, sizeof(toybuf), fp);
      while (fgets(toybuf, sizeof(toybuf), fp)) {
        unsigned st = 0;
        if (sscanf(toybuf, " %*d: %*s %*s %x", &st) == 1 && st == 1)
          tcp_estab++;
      }
      fclose(fp);
    }
  }

  printf("Total: %d\n", total);
  printf("TCP:   %d (estab %d, closed %d, orphaned %d, timewait %d)\n\n",
         tcp_alloc + tcp_tw, tcp_estab,
         tcp_alloc > tcp_inuse ? tcp_alloc - tcp_inuse : 0,
         tcp_orphan, tcp_tw);
  printf("Transport Total     IP        IPv6\n");
  printf("RAW       %-9d %-9d %-9d\n", raw_total, raw_inuse, raw6_inuse);
  printf("UDP       %-9d %-9d %-9d\n", udp_total, udp_inuse, udp6_inuse);
  printf("TCP       %-9d %-9d %-9d\n", tcp_total, tcp_inuse, tcp6_inuse);
  printf("INET      %-9d %-9d %-9d\n", inet4 + inet6, inet4, inet6);
  printf("FRAG      %-9d %-9d %-9d\n", frag_total, frag_inuse, frag6_inuse);
}

void ss_main(void)
{
  int want_t = FLAG(t), want_u = FLAG(u), want_w = FLAG(w), want_x = FLAG(x);
  int want_4 = FLAG(4), want_6 = FLAG(6);
  struct ss_proc *p, *pn;

  if (FLAG(s)) {
    ss_show_summary();
    return;
  }

  if (!want_t && !want_u && !want_w && !want_x) {
    want_t = want_u = 1;
    if (!want_4 && !want_6) want_x = 1;
    else want_w = 1;
  }
  if (!want_4 && !want_6) want_4 = want_6 = 1;

  if (FLAG(p)) ss_scan_procs();

  ss_print_header();
  if (want_x) ss_show_unix();
  if (want_w) {
    if (want_4) ss_show_inet("/proc/net/raw", "raw", "ip", AF_INET);
    if (want_6) ss_show_inet("/proc/net/raw6", "raw", "ip", AF_INET6);
  }
  if (want_u) {
    if (want_4) ss_show_inet("/proc/net/udp", "udp", "udp", AF_INET);
    if (want_6) ss_show_inet("/proc/net/udp6", "udp", "udp", AF_INET6);
  }
  if (want_t) {
    if (want_4) ss_show_inet("/proc/net/tcp", "tcp", "tcp", AF_INET);
    if (want_6) ss_show_inet("/proc/net/tcp6", "tcp", "tcp", AF_INET6);
  }

  for (p = TT.procs; p; p = pn) {
    pn = p->next;
    free(p);
  }
}
