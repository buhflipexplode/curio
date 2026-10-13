/* nameif.c - Rename network interfaces based on MAC addresses.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>

USE_NAMEIF(NEWTOY(nameif, "sc:", TOYFLAG_USR|TOYFLAG_SBIN))

config NAMEIF
  bool "nameif"
  default y
  help
    usage: nameif [-s] [-c CONFIG] [IFNAME MAC ...]

    Rename network interfaces based on MAC addresses.

    -c FILE	Read interface/MAC mappings from FILE (default /etc/mactab)
    -s	Log errors to syslog instead of stderr
*/

#define FOR_nameif
#include "toys.h"
#include <net/if_arp.h>

GLOBALS(
  char *c;
)

struct nameif_entry {
  struct nameif_entry *next;
  char name[IFNAMSIZ];
  unsigned char mac[6];
  int matched;
};

static void nameif_err(const char *fmt, ...)
{
  va_list ap;
  char msg[256];

  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);

  if (FLAG(s)) syslog(LOG_LOCAL0 | LOG_ERR, "%s", msg);
  else fprintf(stderr, "nameif: %s\n", msg);
  toys.exitval = 1;
}

static int parse_mac(const char *s, unsigned char out[6])
{
  int i;

  for (i = 0; i < 6; i++) {
    unsigned int val = 0;
    int len = 0;

    if (i > 0) {
      if (*s != ':' && *s != '-') return -1;
      s++;
    }
    if (sscanf(s, "%2x%n", &val, &len) != 1 || len < 1 || len > 2 || val > 255)
      return -1;
    out[i] = (unsigned char)val;
    s += len;
  }
  return *s ? -1 : 0;
}

static void add_rule(struct nameif_entry **list, const char *name,
  const char *macstr)
{
  struct nameif_entry *e;
  unsigned char mac[6];

  if (strlen(name) >= IFNAMSIZ) {
    nameif_err("interface name too long: '%s'", name);
    return;
  }
  if (parse_mac(macstr, mac) < 0) {
    nameif_err("invalid MAC address '%s' for '%s'", macstr, name);
    return;
  }
  e = xzalloc(sizeof(*e));
  xstrncpy(e->name, name, sizeof(e->name));
  memcpy(e->mac, mac, 6);
  e->next = *list;
  *list = e;
}

static void read_mactab(struct nameif_entry **list, const char *path)
{
  FILE *fp = fopen(path, "r");
  char *line = 0;
  size_t cap = 0;
  int lineno = 0;

  if (!fp) {
    nameif_err("cannot open '%s': %s", path, strerror(errno));
    return;
  }
  while (getline(&line, &cap, fp) > 0) {
    char *p = line, *name, *mac;

    lineno++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p || *p == '#') continue;
    name = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (!*p) {
      nameif_err("%s:%d: missing MAC address", path, lineno);
      continue;
    }
    *p++ = 0;
    while (*p && isspace((unsigned char)*p)) p++;
    mac = p;
    while (*p && !isspace((unsigned char)*p) && *p != '#') p++;
    *p = 0;
    if (!*mac) {
      nameif_err("%s:%d: missing MAC address", path, lineno);
      continue;
    }
    add_rule(list, name, mac);
  }
  free(line);
  fclose(fp);
}

void nameif_main(void)
{
  struct nameif_entry *rules = 0, *r;
  FILE *fp;
  int sock, line_no = 0;

  if (FLAG(s)) openlog("nameif", LOG_PID, LOG_LOCAL0);

  if (toys.optc > 0) {
    int i;
    if (toys.optc & 1) {
      nameif_err("arguments must be IFNAME MAC pairs");
      goto out;
    }
    for (i = 0; i < toys.optc; i += 2)
      add_rule(&rules, toys.optargs[i], toys.optargs[i + 1]);
  } else {
    read_mactab(&rules, TT.c ? TT.c : "/etc/mactab");
  }

  if (!rules) goto out;

  sock = xsocket(AF_INET, SOCK_DGRAM, 0);
  fp = xfopen("/proc/net/dev", "r");

  while (fgets(toybuf, sizeof(toybuf), fp)) {
    char *p = toybuf, *cur, *colon;
    struct ifreq ifr;

    if (line_no++ < 2) continue;
    while (*p && isspace((unsigned char)*p)) p++;
    colon = strchr(p, ':');
    if (!colon) continue;
    *colon = 0;
    cur = p;

    memset(&ifr, 0, sizeof(ifr));
    xstrncpy(ifr.ifr_name, cur, IFNAMSIZ);
    if (ioctl(sock, SIOCGIFHWADDR, &ifr) < 0) continue;
    if (ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER) continue;

    for (r = rules; r; r = r->next) {
      if (r->matched) continue;
      if (!memcmp(r->mac, ifr.ifr_hwaddr.sa_data, 6)) {
        r->matched = 1;
        if (strcmp(cur, r->name)) {
          memset(&ifr, 0, sizeof(ifr));
          xstrncpy(ifr.ifr_name, cur, IFNAMSIZ);
          xstrncpy(ifr.ifr_newname, r->name, IFNAMSIZ);
          if (ioctl(sock, SIOCSIFNAME, &ifr) < 0)
            nameif_err("cannot rename '%s' to '%s': %s",
                       cur, r->name, strerror(errno));
        }
        break;
      }
    }
  }

  fclose(fp);
  close(sock);

out:
  while (rules) {
    r = rules->next;
    free(rules);
    rules = r;
  }
  if (FLAG(s)) closelog();
}
