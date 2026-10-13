/* mii_tool.c - View or manipulate Ethernet MII/link status.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>

USE_MII_TOOL(NEWTOY(mii_tool, "vVwlrR", 0))
USE_MII_TOOL(OLDTOY(mii-tool, mii_tool, TOYFLAG_USR|TOYFLAG_SBIN))

config MII_TOOL
  bool "mii-tool"
  default y
  help
    usage: mii-tool [-vVwlrR] [INTERFACE ...]

    Inspect or configure Ethernet media-independent interface (MII) link state,
    speed, duplex, and autonegotiation. Falls back to sysfs link attributes on
    modern NICs that do not expose legacy MII ioctls.

    -v	Verbose output
    -V	Display version
    -w	Watch interface(s) for link status changes
    -l	Log changes with timestamps (with -w)
    -r	Restart autonegotiation
    -R	Reset MII PHY to default state
*/

#define FOR_mii_tool
#include "toys.h"
#include <linux/mii.h>
#include <linux/sockios.h>
#include <net/if_arp.h>

static int mii_read_reg(int sock, const char *ifname, uint16_t phy,
  uint16_t reg, uint16_t *val)
{
  struct ifreq ifr;
  struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;

  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, ifname, IFNAMSIZ);
  mii->phy_id = phy;
  mii->reg_num = reg;
  if (ioctl(sock, SIOCGMIIREG, &ifr) < 0) return -1;
  *val = mii->val_out;
  return 0;
}

static int mii_write_reg(int sock, const char *ifname, uint16_t phy,
  uint16_t reg, uint16_t val)
{
  struct ifreq ifr;
  struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;

  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, ifname, IFNAMSIZ);
  mii->phy_id = phy;
  mii->reg_num = reg;
  mii->val_in = val;
  return ioctl(sock, SIOCSMIIREG, &ifr);
}

static int read_sysfs_str(const char *ifname, const char *attr, char *buf,
  size_t sz)
{
  char path[128];
  FILE *fp;

  snprintf(path, sizeof(path), "/sys/class/net/%s/%s", ifname, attr);
  if (!(fp = fopen(path, "r"))) return -1;
  if (!fgets(buf, sz, fp)) {
    fclose(fp);
    return -1;
  }
  fclose(fp);
  chomp(buf);
  return 0;
}

static int read_sysfs_int(const char *ifname, const char *attr, int *out)
{
  char buf[64], *end;
  long v;

  if (read_sysfs_str(ifname, attr, buf, sizeof(buf)) < 0) return -1;
  v = strtol(buf, &end, 10);
  if (end == buf) return -1;
  *out = (int)v;
  return 0;
}

static void format_speed_duplex(int speed, const char *duplex, char *out,
  size_t sz)
{
  const char *d = "";

  if (!strcmp(duplex, "full")) d = "-FD";
  else if (!strcmp(duplex, "half")) d = "-HD";

  if (speed > 0) snprintf(out, sz, "%dbaseT%s", speed, d);
  else snprintf(out, sz, "unknown");
}

static int show_mii_iface(int sock, const char *ifname, char *summary,
  size_t sumsz)
{
  struct ifreq ifr;
  struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
  short ifflags = 0;
  int have_mii = 0;
  uint16_t phy = 0, bmcr = 0, bmsr = 0, advert = 0, lkpar = 0;
  uint16_t ctrl1000 = 0, stat1000 = 0, id1 = 0, id2 = 0;
  int sys_carrier = -1, sys_speed = -1;
  char sys_duplex[32] = "", sys_oper[32] = "";

  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, ifname, IFNAMSIZ);
  if (ioctl(sock, SIOCGIFFLAGS, &ifr) < 0) {
    perror_msg("SIOCGIFFLAGS on '%s'", ifname);
    toys.exitval = 1;
    return -1;
  }
  ifflags = ifr.ifr_flags;

  // Read sysfs link state for modern NICs and fallback.
  read_sysfs_int(ifname, "carrier", &sys_carrier);
  read_sysfs_int(ifname, "speed", &sys_speed);
  read_sysfs_str(ifname, "duplex", sys_duplex, sizeof(sys_duplex));
  read_sysfs_str(ifname, "operstate", sys_oper, sizeof(sys_oper));

  // Query MII PHY registers if supported.
  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, ifname, IFNAMSIZ);
  if (ioctl(sock, SIOCGMIIPHY, &ifr) >= 0) {
    phy = mii->phy_id;
    if (FLAG(R)) {
      if (mii_write_reg(sock, ifname, phy, MII_BMCR, BMCR_RESET) < 0)
        perror_msg("SIOCSMIIREG reset on '%s'", ifname);
    }
    if (mii_read_reg(sock, ifname, phy, MII_BMCR, &bmcr) == 0 &&
        mii_read_reg(sock, ifname, phy, MII_BMSR, &bmsr) == 0 &&
        mii_read_reg(sock, ifname, phy, MII_BMSR, &bmsr) == 0) {
      if (!(bmcr == 0xffff && bmsr == 0xffff) && bmsr != 0) {
        have_mii = 1;
        if (FLAG(r)) {
          if (mii_write_reg(sock, ifname, phy, MII_BMCR,
                            bmcr | BMCR_ANENABLE | BMCR_ANRESTART) < 0)
            perror_msg("SIOCSMIIREG restart on '%s'", ifname);
          mii_read_reg(sock, ifname, phy, MII_BMCR, &bmcr);
          mii_read_reg(sock, ifname, phy, MII_BMSR, &bmsr);
        }
        mii_read_reg(sock, ifname, phy, MII_PHYSID1, &id1);
        mii_read_reg(sock, ifname, phy, MII_PHYSID2, &id2);
        mii_read_reg(sock, ifname, phy, MII_ADVERTISE, &advert);
        mii_read_reg(sock, ifname, phy, MII_LPA, &lkpar);
        if (bmsr & BMSR_ESTATEN) {
          mii_read_reg(sock, ifname, phy, MII_CTRL1000, &ctrl1000);
          mii_read_reg(sock, ifname, phy, MII_STAT1000, &stat1000);
        }
      }
    }
  }

  if (have_mii && !(sys_speed > 1000)) {
    int link = (bmsr & BMSR_LSTATUS) != 0;
    const char *media = "unknown";
    char mbuf[32];

    if (bmcr & BMCR_ANENABLE) {
      if (bmsr & BMSR_ANEGCOMPLETE) {
        if ((ctrl1000 & ADVERTISE_1000FULL) && (stat1000 & LPA_1000FULL))
          media = "1000baseT-FD";
        else if ((ctrl1000 & ADVERTISE_1000HALF) && (stat1000 & LPA_1000HALF))
          media = "1000baseT-HD";
        else if ((advert & lkpar) & ADVERTISE_100FULL)
          media = "100baseTx-FD";
        else if ((advert & lkpar) & ADVERTISE_100HALF)
          media = "100baseTx-HD";
        else if ((advert & lkpar) & ADVERTISE_10FULL)
          media = "10baseT-FD";
        else if ((advert & lkpar) & ADVERTISE_10HALF)
          media = "10baseT-HD";
        else if (sys_speed > 0) {
          format_speed_duplex(sys_speed, sys_duplex, mbuf, sizeof(mbuf));
          media = mbuf;
        }
        snprintf(summary, sumsz, "%s: negotiated %s, %s",
                 ifname, media, link ? "link ok" : "no link");
      } else {
        snprintf(summary, sumsz, "%s: %s",
                 ifname, link ? "link ok" : "no link");
      }
    } else {
      int sp = (bmcr & BMCR_SPEED1000) ? 1000
             : (bmcr & BMCR_SPEED100) ? 100 : 10;
      snprintf(mbuf, sizeof(mbuf), "%dbaseT%s-%s",
               sp, sp == 100 ? "x" : "",
               (bmcr & BMCR_FULLDPLX) ? "FD" : "HD");
      snprintf(summary, sumsz, "%s: %s, %s",
               ifname, mbuf, link ? "link ok" : "no link");
    }

    if (!FLAG(w)) {
      printf("%s\n", summary);
      if (FLAG(v)) {
        printf("  product info: vendor %02x:%02x:%02x, model %u rev %u\n",
               (id1 >> 10) & 0x3f, (id1 >> 2) & 0xff,
               ((id1 & 0x3) << 6) | ((id2 >> 10) & 0x3f),
               (id2 >> 4) & 0x3f, id2 & 0xf);
        printf("  basic mode:   %s\n",
               (bmcr & BMCR_ANENABLE) ? "autonegotiation enabled"
                                      : "autonegotiation disabled");
        printf("  basic status: %s%s\n",
               (bmsr & BMSR_ANEGCOMPLETE) ? "autonegotiation complete, " : "",
               link ? "link ok" : "no link");
        printf("  registers:    phy=%u bmcr=0x%04x bmsr=0x%04x "
               "adv=0x%04x lpa=0x%04x\n", phy, bmcr, bmsr, advert, lkpar);
      }
    }
    return 0;
  }

  // Sysfs / IFF_RUNNING fallback (virtio_net, r8169 >1G, veth, non-MII NICs)
  {
    int link = (sys_carrier >= 0) ? (sys_carrier != 0)
             : ((ifflags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING));
    char mbuf[32];

    if (link && sys_speed > 0) {
      format_speed_duplex(sys_speed, sys_duplex, mbuf, sizeof(mbuf));
      snprintf(summary, sumsz, "%s: %s, link ok", ifname, mbuf);
    } else {
      snprintf(summary, sumsz, "%s: %s", ifname, link ? "link ok" : "no link");
    }

    if (!FLAG(w)) {
      printf("%s\n", summary);
      if (FLAG(v)) {
        printf("  sysfs status: operstate=%s carrier=%d speed=%d duplex=%s\n",
               *sys_oper ? sys_oper : "unknown",
               sys_carrier, sys_speed,
               *sys_duplex ? sys_duplex : "unknown");
      }
    }
  }
  return 0;
}

static int collect_default_ifaces(int sock, char ***out_list)
{
  FILE *fp = fopen("/proc/net/dev", "r");
  char **list = 0;
  int count = 0, line_no = 0;

  if (!fp) return 0;
  while (fgets(toybuf, sizeof(toybuf), fp)) {
    char *p = toybuf, *colon;
    struct ifreq ifr;

    if (line_no++ < 2) continue;
    while (*p && isspace((unsigned char)*p)) p++;
    colon = strchr(p, ':');
    if (!colon) continue;
    *colon = 0;

    memset(&ifr, 0, sizeof(ifr));
    xstrncpy(ifr.ifr_name, p, IFNAMSIZ);
    if (ioctl(sock, SIOCGIFHWADDR, &ifr) < 0) continue;
    if (ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER) continue;

    list = xrealloc(list, (count + 1) * sizeof(char *));
    list[count++] = xstrdup(p);
  }
  fclose(fp);
  *out_list = list;
  return count;
}

void mii_tool_main(void)
{
  int sock, count = 0, i, own_list = 0;
  char **ifaces = 0, summary[256];

  if (FLAG(V)) {
    printf("mii-tool (curio) %s\n", TOYBOX_VERSION);
    return;
  }

  sock = xsocket(AF_INET, SOCK_DGRAM, 0);
  if (toys.optc > 0) {
    ifaces = toys.optargs;
    count = toys.optc;
  } else {
    count = collect_default_ifaces(sock, &ifaces);
    own_list = 1;
  }

  if (!FLAG(w)) {
    for (i = 0; i < count; i++)
      show_mii_iface(sock, ifaces[i], summary, sizeof(summary));
  } else if (count > 0) {
    char **prev = xzalloc(count * sizeof(char *));

    for (;;) {
      for (i = 0; i < count; i++) {
        if (show_mii_iface(sock, ifaces[i], summary, sizeof(summary)) == 0) {
          if (!prev[i] || strcmp(prev[i], summary)) {
            if (FLAG(l)) {
              time_t now = time(0);
              char tbuf[32];
              strftime(tbuf, sizeof(tbuf), "%H:%M:%S", localtime(&now));
              printf("%s ", tbuf);
            }
            printf("%s\n", summary);
            fflush(stdout);
            free(prev[i]);
            prev[i] = xstrdup(summary);
          }
        }
      }
      sleep(1);
    }
  }

  if (own_list) {
    for (i = 0; i < count; i++) free(ifaces[i]);
    free(ifaces);
  }
  close(sock);
}
