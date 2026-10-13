/* ipmaddr.c - Inspect or manage multicast addresses.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>

USE_IPMADDR(NEWTOY(ipmaddr, NULL, TOYFLAG_USR|TOYFLAG_SBIN))

config IPMADDR
  bool "ipmaddr"
  default y
  help
    usage: ipmaddr [show [dev IFACE]]
           ipmaddr add|del LLADDR dev IFACE

    Display or modify link-layer and IP multicast addresses.
*/

#define FOR_ipmaddr
#include "toys.h"

struct maddr_item {
  struct maddr_item *next;
  char proto[8];
  char addr[64];
  int users;
  int st;
};

struct maddr_dev {
  struct maddr_dev *next;
  int index;
  char name[IFNAMSIZ];
  struct maddr_item *items;
  struct maddr_item **tail;
};

static struct maddr_dev *find_or_add_dev(struct maddr_dev **head, int idx,
  const char *name)
{
  struct maddr_dev **pp = head, *d;

  while (*pp) {
    if (!strcmp((*pp)->name, name)) {
      if (idx > 0 && !(*pp)->index) (*pp)->index = idx;
      return *pp;
    }
    pp = &(*pp)->next;
  }
  d = xzalloc(sizeof(*d));
  d->index = idx ? idx : (int)if_nametoindex(name);
  xstrncpy(d->name, name, sizeof(d->name));
  d->tail = &d->items;
  *pp = d;
  return d;
}

static void add_maddr_item(struct maddr_dev *d, const char *proto,
  const char *addr, int users, int st)
{
  struct maddr_item *it = xzalloc(sizeof(*it));

  xstrncpy(it->proto, proto, sizeof(it->proto));
  xstrncpy(it->addr, addr, sizeof(it->addr));
  it->users = users;
  it->st = st;
  *d->tail = it;
  d->tail = &it->next;
}

static void read_dev_mcast(struct maddr_dev **devs)
{
  FILE *fp = fopen("/proc/net/dev_mcast", "r");
  int idx, users, gusers;
  char name[IFNAMSIZ], hex[128];

  if (!fp) return;
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    if (sscanf(toybuf, "%d %15s %d %d %127s",
               &idx, name, &users, &gusers, hex) == 5) {
      char formatted[192];
      size_t len = strlen(hex), i, out = 0;

      for (i = 0; i + 1 < len && out + 3 < sizeof(formatted); i += 2) {
        if (i) formatted[out++] = ':';
        formatted[out++] = tolower((unsigned char)hex[i]);
        formatted[out++] = tolower((unsigned char)hex[i + 1]);
      }
      formatted[out] = 0;
      add_maddr_item(find_or_add_dev(devs, idx, name), "link", formatted,
                     users, gusers);
    }
  }
  fclose(fp);
}

static void read_igmp(struct maddr_dev **devs)
{
  FILE *fp = fopen("/proc/net/igmp", "r");
  struct maddr_dev *cur = 0;

  if (!fp) return;
  (void)fgets(toybuf, sizeof(toybuf), fp); // header
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    if (!isspace((unsigned char)toybuf[0])) {
      int idx = 0;
      char name[IFNAMSIZ];
      if (sscanf(toybuf, "%d %15s", &idx, name) == 2) {
        char *colon = strchr(name, ':');
        if (colon) *colon = 0;
        cur = find_or_add_dev(devs, idx, name);
      }
    } else if (cur) {
      unsigned int hexip = 0;
      int users = 1;
      if (sscanf(toybuf, " %x %d", &hexip, &users) >= 1) {
        struct in_addr in;
        char abuf[INET_ADDRSTRLEN];

        in.s_addr = hexip;
        if (inet_ntop(AF_INET, &in, abuf, sizeof(abuf)))
          add_maddr_item(cur, "inet", abuf, users, 0);
      }
    }
  }
  fclose(fp);
}

static void read_igmp6(struct maddr_dev **devs)
{
  FILE *fp = fopen("/proc/net/igmp6", "r");
  int idx, users;
  char name[IFNAMSIZ], hex[64];

  if (!fp) return;
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    if (sscanf(toybuf, "%d %15s %63s %d", &idx, name, hex, &users) == 4 &&
        strlen(hex) == 32) {
      struct in6_addr in6;
      char abuf[INET6_ADDRSTRLEN];
      int i, ok = 1;

      for (i = 0; i < 16; i++) {
        unsigned int b = 0;
        if (sscanf(hex + i * 2, "%2x", &b) != 1) {
          ok = 0;
          break;
        }
        in6.s6_addr[i] = (uint8_t)b;
      }
      if (ok && inet_ntop(AF_INET6, &in6, abuf, sizeof(abuf)))
        add_maddr_item(find_or_add_dev(devs, idx, name), "inet6", abuf,
                       users, 0);
    }
  }
  fclose(fp);
}

static void read_proc_devs(struct maddr_dev **devs)
{
  FILE *fp = fopen("/proc/net/dev", "r");
  int line_no = 0;

  if (!fp) return;
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    char *p = toybuf, *colon;

    if (line_no++ < 2) continue;
    while (*p && isspace((unsigned char)*p)) p++;
    colon = strchr(p, ':');
    if (!colon) continue;
    *colon = 0;
    find_or_add_dev(devs, 0, p);
  }
  fclose(fp);
}

static void ipmaddr_show(const char *filter_dev)
{
  struct maddr_dev *devs = 0, *d, *dn;

  read_proc_devs(&devs);
  read_dev_mcast(&devs);
  read_igmp(&devs);
  read_igmp6(&devs);

  for (d = devs; d; d = d->next) {
    struct maddr_item *it;

    if (filter_dev && strcmp(filter_dev, d->name)) continue;
    printf("%d:\t%s\n", d->index, d->name);
    for (it = d->items; it; it = it->next) {
      printf("\t%-5s %s", it->proto, it->addr);
      if (it->users > 1) printf(" users %d", it->users);
      if (it->st) printf(" static");
      putchar('\n');
    }
  }

  for (d = devs; d; d = dn) {
    struct maddr_item *it, *itn;
    dn = d->next;
    for (it = d->items; it; it = itn) {
      itn = it->next;
      free(it);
    }
    free(d);
  }
}

static void ipmaddr_modify(int add, char **argv)
{
  char *lladdr = 0, *dev = 0;
  struct ifreq ifr;
  int sock, i;
  const char *s;

  for (; *argv; argv++) {
    if (!strcmp(*argv, "dev")) {
      if (!*++argv) error_exit("dev requires an interface name");
      dev = *argv;
    } else if (!strcmp(*argv, "address") || !strcmp(*argv, "addr")) {
      if (!*++argv) error_exit("address requires a link-layer address");
      lladdr = *argv;
    } else if (!lladdr) {
      lladdr = *argv;
    } else if (!dev) {
      dev = *argv;
    } else error_exit("unexpected argument '%s'", *argv);
  }

  if (!lladdr || !dev)
    error_exit("usage: ipmaddr %s LLADDR dev IFACE", add ? "add" : "del");

  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, dev, IFNAMSIZ);
  ifr.ifr_hwaddr.sa_family = AF_UNSPEC;

  s = lladdr;
  for (i = 0; i < 6; i++) {
    unsigned int v = 0;
    int len = 0;

    if (i > 0) {
      if (*s != ':') error_exit("invalid link address '%s'", lladdr);
      s++;
    }
    if (sscanf(s, "%2x%n", &v, &len) != 1 || len < 1 || len > 2 || v > 255)
      error_exit("invalid link address '%s'", lladdr);
    ifr.ifr_hwaddr.sa_data[i] = (char)v;
    s += len;
  }
  if (*s) error_exit("invalid link address '%s'", lladdr);

  sock = xsocket(AF_INET, SOCK_DGRAM, 0);
  xioctl(sock, add ? SIOCADDMULTI : SIOCDELMULTI, &ifr);
  close(sock);
}

void ipmaddr_main(void)
{
  char **argv = toys.optargs;

  if (!*argv) {
    ipmaddr_show(0);
    return;
  }
  if (!strcmp(*argv, "help") || !strcmp(*argv, "-h") ||
      !strcmp(*argv, "--help")) {
    show_help(1);
    return;
  }
  if (!strcmp(*argv, "show") || !strcmp(*argv, "list") ||
      !strcmp(*argv, "lst")) {
    const char *dev = 0;
    argv++;
    if (*argv) {
      if (!strcmp(*argv, "dev")) {
        if (!*++argv) error_exit("dev requires an interface name");
      }
      dev = *argv;
    }
    ipmaddr_show(dev);
  } else if (!strcmp(*argv, "add")) {
    ipmaddr_modify(1, argv + 1);
  } else if (!strcmp(*argv, "del") || !strcmp(*argv, "delete")) {
    ipmaddr_modify(0, argv + 1);
  } else {
    error_exit("unknown command '%s'", *argv);
  }
}
