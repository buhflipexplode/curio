/* arp.c - manipulate the system ARP cache
 *
 * Copyright 2014 Sandeep Sharma <sandeep.jack2756@gmail.com>
 * Copyright 2014 Kyungwan Han <asura321@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard

USE_ARP(NEWTOY(arp, "vi:nDsdap:A:H:[+Ap][!sd]", TOYFLAG_USR|TOYFLAG_SBIN))

config ARP
  bool "arp"
  default y
  help
    usage: arp [-vn] [-H HWTYPE] [-i IF] [-a [HOSTNAME]]
           arp [-v] [-i IF] -d HOSTNAME [pub]
           arp [-v] [-H HWTYPE] [-i IF] -s HOSTNAME HWADDR [temp] [pub]
           arp [-v] [-H HWTYPE] [-i IF] -Ds HOSTNAME IFACE [netmask MASK] pub

    Manipulate or display the kernel ARP cache.

    -a	Display entries in BSD style
    -s	Set a static ARP entry
    -d	Delete an ARP entry
    -v	Verbose
    -n	Show numerical addresses
    -i IFACE	Restrict to network interface IFACE
    -D	Read hardware address from given device
    -A,-p AF	Protocol family (inet)
    -H HWTYPE	Hardware address type (ether)
*/

#define FOR_arp
#include "toys.h"
#include <net/if_arp.h>

GLOBALS(
  char *hw_type;
  char *af_type_A;
  char *af_type_p;
  char *interface;

  int sockfd;
  char *device;
)

static struct arpreq arp_req;

struct arp_type {
  char *name;
  int val;
};

static struct arp_type arp_hwtypes[] = {
  {"ether", ARPHRD_ETHER},
  {"loop", ARPHRD_LOOPBACK},
  {"ppp", ARPHRD_PPP},
  {"infiniband", ARPHRD_INFINIBAND},
  {NULL, -1},
};

static struct arp_type arp_aftypes[] = {
  {"inet", AF_INET},
  {"inet6", AF_INET6},
  {"unspec", AF_UNSPEC},
  {NULL, -1},
};

static struct arp_type arp_flags[] = {
  {"PERM", ATF_PERM},
  {"PUB", ATF_PUBL},
  {"DONTPUB", ATF_DONTPUB},
  {"TRAIL", ATF_USETRAILERS},
  {NULL, -1},
};

static int arp_get_index(struct arp_type arr[], char *name)
{
  int i;

  for (i = 0; arr[i].name; i++)
    if (!strcmp(arr[i].name, name)) return arr[i].val;
  return -1;
}

static void arp_resolve_host(char *host, struct sockaddr *sa)
{
  struct addrinfo *ai = xgetaddrinfo(host, NULL, AF_INET, SOCK_DGRAM, 0, 0);

  memcpy(sa, ai->ai_addr, ai->ai_addrlen);
  freeaddrinfo(ai);
}

static void arp_check_flags(int *flagp, char **argv)
{
  struct sockaddr sa;
  int flag = *flagp, j;
  struct {
    char *name;
    int set, bits;
  } f[] = {
    {"pub", 1, ATF_PUBL},
    {"priv", 0, ~ATF_PUBL},
    {"trail", 1, ATF_USETRAILERS},
    {"temp", 0, ~ATF_PERM},
    {"dontpub", 1, ATF_DONTPUB},
  };

  for (; *argv; argv++) {
    for (j = 0; j < ARRAY_LEN(f); j++) {
      if (!strcmp(*argv, f[j].name)) {
        if (f[j].set) flag |= f[j].bits;
        else flag &= f[j].bits;
        break;
      }
    }
    if (j < ARRAY_LEN(f)) continue;
    if (!strcmp(*argv, "netmask")) {
      if (!*++argv) error_exit("missing netmask");
      if (strcmp(*argv, "255.255.255.255")) {
        memset(&sa, 0, sizeof(sa));
        arp_resolve_host(*argv, &sa);
        memcpy(&arp_req.arp_netmask, &sa, sizeof(sa));
        flag |= ATF_NETMASK;
      }
    } else if (!strcmp(*argv, "dev")) {
      if (!*++argv) error_exit("missing dev");
      TT.device = *argv;
    } else error_exit("invalid argument '%s'", *argv);
  }
  *flagp = flag;
}

static int arp_set_entry(void)
{
  int flags = ATF_PERM | ATF_COM;

  if (!toys.optargs[1]) error_exit("missing hardware address");

  if (!FLAG(D)) {
    char *hw_addr = toys.optargs[1];
    unsigned char *ptr = (unsigned char *)arp_req.arp_ha.sa_data, *p = ptr;

    while (*hw_addr && (p - ptr) < 6) {
      unsigned int val = 0;
      int len = 0;

      if (*hw_addr == ':') hw_addr++;
      if (sscanf(hw_addr, "%2x%n", &val, &len) != 1 || len < 1 || len > 2)
        break;
      hw_addr += len;
      *p++ = (unsigned char)val;
    }
    if ((p - ptr) != 6 || *hw_addr)
      error_exit("bad hw addr '%s'", toys.optargs[1]);
  } else {
    struct ifreq ifre;

    memset(&ifre, 0, sizeof(ifre));
    xstrncpy(ifre.ifr_name, toys.optargs[1], IFNAMSIZ);
    xioctl(TT.sockfd, SIOCGIFHWADDR, &ifre);
    if (FLAG(H) && ifre.ifr_hwaddr.sa_family != ARPHRD_ETHER)
      error_exit("protocol type mismatch");
    memcpy(&arp_req.arp_ha, &ifre.ifr_hwaddr, sizeof(arp_req.arp_ha));
  }

  if (toys.optargs[2]) arp_check_flags(&flags, toys.optargs + 2);
  arp_req.arp_flags = flags;
  xstrncpy(arp_req.arp_dev, TT.device, sizeof(arp_req.arp_dev));
  xioctl(TT.sockfd, SIOCSARP, &arp_req);

  if (FLAG(v)) xprintf("Entry set for %s\n", toys.optargs[0]);
  return 0;
}

static int arp_ip_to_host(struct sockaddr *sa, int flag)
{
  char hbuf[NI_MAXHOST];

  *toybuf = 0;
  if (!getnameinfo(sa, sizeof(struct sockaddr_in), hbuf, sizeof(hbuf),
                   NULL, 0, flag)) {
    xstrncpy(toybuf, hbuf, sizeof(toybuf));
    return 0;
  }
  return 1;
}

static int arp_delete_entry(void)
{
  int flags = ATF_PERM;

  if (toys.optargs[1]) arp_check_flags(&flags, toys.optargs + 1);
  arp_req.arp_flags = flags;
  xstrncpy(arp_req.arp_dev, TT.device, sizeof(arp_req.arp_dev));
  xioctl(TT.sockfd, SIOCDARP, &arp_req);

  if (FLAG(v)) xprintf("Delete entry for %s\n", toys.optargs[0]);
  return 0;
}

void arp_main(void)
{
  struct sockaddr sa;
  char ip[32], hw_addr[32], mask[32], dev[32], *host_ip = NULL;
  FILE *fp;
  int h_type, type, flag, i, entries = 0, disp = 0;

  memset(&arp_req, 0, sizeof(arp_req));
  memset(&sa, 0, sizeof(sa));
  TT.device = TT.interface ? TT.interface : "";
  TT.sockfd = xsocket(AF_INET, SOCK_DGRAM, 0);

  if (FLAG(A) || FLAG(p)) {
    type = arp_get_index(arp_aftypes,
      TT.af_type_A ? TT.af_type_A : TT.af_type_p);
    if (type != AF_INET)
      error_exit(type != -1 ? "only inet supported by kernel"
                            : "unknown family");
  }

  arp_req.arp_ha.sa_family = ARPHRD_ETHER;
  if (FLAG(H)) {
    type = arp_get_index(arp_hwtypes, TT.hw_type);
    if (type != ARPHRD_ETHER)
      error_exit(type != -1 ? "h/w type not supported" : "unknown h/w type");
    arp_req.arp_ha.sa_family = type;
  }

  if (FLAG(s) || FLAG(d)) {
    if (!toys.optargs[0])
      error_exit("-%c needs a host name", FLAG(d) ? 'd' : 's');
    arp_resolve_host(toys.optargs[0], &sa);
    memcpy(&arp_req.arp_pa, &sa, sizeof(struct sockaddr));

    if (FLAG(s)) arp_set_entry();
    else arp_delete_entry();
    xclose(TT.sockfd);
    return;
  }

  // Show ARP cache.
  if (toys.optargs[0]) {
    arp_resolve_host(toys.optargs[0], &sa);
    arp_ip_to_host(&sa, NI_NUMERICHOST);
    host_ip = xstrdup(toybuf);
  }

  fp = xfopen("/proc/net/arp", "r");
  (void)fgets(toybuf, sizeof(toybuf), fp); // Skip header.

  while (fscanf(fp, "%31s 0x%x 0x%x %31s %31s %31s",
                ip, &h_type, &flag, hw_addr, mask, dev) == 6) {
    char *host_name = "?", hwname[16];

    entries++;
    if ((FLAG(H) && arp_get_index(arp_hwtypes, TT.hw_type) != h_type) ||
        (FLAG(i) && strcmp(TT.interface, dev)) ||
        (host_ip && strcmp(host_ip, ip)))
      continue;

    if (!FLAG(n)) {
      arp_resolve_host(ip, &sa);
      if (!arp_ip_to_host(&sa, NI_NAMEREQD)) host_name = toybuf;
    }

    for (i = 0; arp_hwtypes[i].name; i++)
      if (arp_hwtypes[i].val == h_type) break;
    if (arp_hwtypes[i].name) xstrncpy(hwname, arp_hwtypes[i].name, sizeof(hwname));
    else snprintf(hwname, sizeof(hwname), "0x%x", h_type);

    if (FLAG(a)) {
      disp++;
      printf("%s (%s) at", host_name, ip);
      if (!(flag & ATF_COM)) {
        if (flag & ATF_PUBL) printf(" *");
        else printf(" <incomplete>");
      } else printf(" %s [%s]", hw_addr, hwname);

      if (flag & ATF_NETMASK) printf(" netmask %s", mask);
      for (i = 0; arp_flags[i].name; i++)
        if (arp_flags[i].val & flag) printf(" %s", arp_flags[i].name);
      printf(" on %s\n", dev);
    } else {
      char fbuf[8];
      int fi = 0;

      if (!disp)
        printf("%-23s %-8s %-17s %-5s %-15s %s\n",
               "Address", "HWtype", "HWaddress", "Flags", "Mask", "Iface");
      disp++;
      if (flag & ATF_COM) fbuf[fi++] = 'C';
      if (flag & ATF_PERM) fbuf[fi++] = 'M';
      if (flag & ATF_PUBL) fbuf[fi++] = 'P';
      fbuf[fi] = 0;

      printf("%-23s %-8s %-17s %-5s %-15s %s\n",
             (!FLAG(n) && strcmp(host_name, "?")) ? host_name : ip,
             (flag & ATF_COM) ? hwname : "",
             (flag & ATF_COM) ? hw_addr : "(incomplete)",
             fbuf, mask, dev);
    }
  }

  if (FLAG(v))
    xprintf("Entries: %d\tSkipped: %d\tFound: %d\n",
            entries, entries - disp, disp);
  if (host_ip && !disp)
    xprintf("%s (%s) -- no entry\n", toys.optargs[0], host_ip);

  free(host_ip);
  fclose(fp);
  xclose(TT.sockfd);
}
