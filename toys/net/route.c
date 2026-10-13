/* route.c - Display/edit network routing table.
 *
 * Copyright 2012 Ranjan Kumar <ranjankumar.bth@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2020 Eric Molitor <eric@molitor.org>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard

USE_ROUTE(NEWTOY(route, "?neA:", TOYFLAG_SBIN))

config ROUTE
  bool "route"
  default y
  help
    usage: route [-ne] [-A inet|inet6] [add|del [-net|-host] TARGET [OPTIONS]]

    Display, add or delete network routes in the kernel routing table.

    -n	Show numerical addresses (no DNS lookups)
    -e	Display netstat-format extended fields
    -A	Address family (inet or inet6, default inet)

    Available OPTIONS include:
    reject        - blocking route (force match failure)
    dev NAME      - force matching packets out this interface
    netmask MASK  - network mask (IPv4 dotted quad or prefix length)
    gw ADDR       - forward packets via gateway ADDR
    metric N      - route metric (priority)
*/

#define FOR_route
#include "toys.h"
#include <linux/rtnetlink.h>

GLOBALS(
  char *A;
)

struct route_arglist {
  char *arg;
  int action;
};

static struct route_arglist route_actions[] = {
  { "add", 1 }, { "del", 2 }, { "delete", 2 }, { NULL, 0 }
};

static struct route_arglist route_targets[] = {
  { "-net", 1 }, { "-host", 2 }, { NULL, 0 }
};

static void route_xsend(int sockfd, void *buf, size_t len)
{
  if (send(sockfd, buf, len, 0) != (ssize_t)len) perror_exit("send");
}

static int route_xrecv(int sockfd, void *buf, size_t len)
{
  int msg_len = recv(sockfd, buf, len, 0);
  if (msg_len < 0) perror_exit("recv");
  return msg_len;
}

static void route_add_attr(struct nlmsghdr *nl, size_t maxlen, void *attr,
  int type, size_t len)
{
  struct rtattr *rt;
  size_t rtlen = RTA_LENGTH(len);

  if (NLMSG_ALIGN(nl->nlmsg_len) + rtlen > maxlen)
    error_exit("netlink message overflow");
  rt = (struct rtattr *)((char *)nl + NLMSG_ALIGN(nl->nlmsg_len));
  rt->rta_type = type;
  rt->rta_len = rtlen;
  memcpy(RTA_DATA(rt), attr, len);
  nl->nlmsg_len = NLMSG_ALIGN(nl->nlmsg_len) + rtlen;
}

static void route_get_hostname(sa_family_t f, void *a, char *dst, size_t len)
{
  struct sockaddr_storage ss;
  socklen_t slen;
  char host[NI_MAXHOST];

  memset(&ss, 0, sizeof(ss));
  if (f == AF_INET) {
    struct sockaddr_in *s4 = (struct sockaddr_in *)&ss;
    s4->sin_family = AF_INET;
    memcpy(&s4->sin_addr, a, sizeof(struct in_addr));
    slen = sizeof(*s4);
  } else {
    struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)&ss;
    s6->sin6_family = AF_INET6;
    memcpy(&s6->sin6_addr, a, sizeof(struct in6_addr));
    slen = sizeof(*s6);
  }
  if (!getnameinfo((struct sockaddr *)&ss, slen, host, sizeof(host),
                   0, 0, NI_NAMEREQD))
    xstrncpy(dst, host, len);
}

static void display_routes(sa_family_t f)
{
  int fd, msg_hdr_len, done = 0;
  struct {
    struct nlmsghdr nl;
    struct rtmsg rt;
  } req;
  struct nlmsghdr buf[8192 / sizeof(struct nlmsghdr)];
  struct nlmsghdr *msg_hdr_ptr;

  fd = xsocket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);

  memset(&req, 0, sizeof(req));
  req.nl.nlmsg_len = NLMSG_LENGTH(sizeof(struct rtmsg));
  req.nl.nlmsg_type = RTM_GETROUTE;
  req.nl.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
  req.nl.nlmsg_pid = getpid();
  req.nl.nlmsg_seq = 1;
  req.rt.rtm_family = f;
  req.rt.rtm_table = RT_TABLE_MAIN;
  route_xsend(fd, &req, sizeof(req));

  if (f == AF_INET) {
    xprintf("Kernel IP routing table\n"
            "Destination     Gateway         Genmask         Flags %s Iface\n",
            FLAG(e) ? "  MSS Window  irtt" : "Metric Ref    Use");
  } else {
    xprintf("Kernel IPv6 routing table\n"
            "%-31s%-26s Flag Metric Ref Use If\n", "Destination", "Next Hop");
  }

  while (!done) {
    msg_hdr_len = route_xrecv(fd, buf, sizeof(buf));
    msg_hdr_ptr = buf;
    while (NLMSG_OK(msg_hdr_ptr, (unsigned)msg_hdr_len)) {
      if (msg_hdr_ptr->nlmsg_type == NLMSG_DONE) {
        done = 1;
        break;
      }
      if (msg_hdr_ptr->nlmsg_type == NLMSG_ERROR) {
        struct nlmsgerr *err = NLMSG_DATA(msg_hdr_ptr);
        if (err->error) {
          errno = -err->error;
          perror_exit("netlink");
        }
        done = 1;
        break;
      }

      struct rtmsg *route_entry = NLMSG_DATA(msg_hdr_ptr);
      if (route_entry->rtm_table == RT_TABLE_MAIN &&
          route_entry->rtm_family == f) {
        int route_attribute_len;
        char dest[INET6_ADDRSTRLEN], gate[INET6_ADDRSTRLEN], netmask[32],
             flags[10] = "U", if_name[IF_NAMESIZE] = "-";
        unsigned priority = 0, mss = 0, win = 0, irtt = 0, ref = 0, use = 0,
                 route_netmask;
        struct rtattr *rteattr;

        if (f == AF_INET) {
          strcpy(dest, FLAG(n) ? "0.0.0.0" : "default");
          strcpy(gate, FLAG(n) ? "0.0.0.0" : "*");
          route_netmask = route_entry->rtm_dst_len;
          struct in_addr mask_addr;
          if (route_netmask == 0) mask_addr.s_addr = 0;
          else if (route_netmask >= 32) mask_addr.s_addr = ~0U;
          else mask_addr.s_addr = htonl(~0U << (32 - route_netmask));
          inet_ntop(AF_INET, &mask_addr, netmask, sizeof(netmask));
        } else {
          strcpy(dest, "::");
          strcpy(gate, "::");
          route_netmask = route_entry->rtm_dst_len;
        }

        rteattr = RTM_RTA(route_entry);
        route_attribute_len = RTM_PAYLOAD(msg_hdr_ptr);
        while (RTA_OK(rteattr, route_attribute_len)) {
          switch (rteattr->rta_type) {
            case RTA_DST:
              inet_ntop(f, RTA_DATA(rteattr), dest, sizeof(dest));
              if (!FLAG(n))
                route_get_hostname(f, RTA_DATA(rteattr), dest, sizeof(dest));
              break;

            case RTA_GATEWAY:
              inet_ntop(f, RTA_DATA(rteattr), gate, sizeof(gate));
              if (!FLAG(n))
                route_get_hostname(f, RTA_DATA(rteattr), gate, sizeof(gate));
              strcat(flags, "G");
              break;

            case RTA_PRIORITY:
              priority = *(unsigned *)RTA_DATA(rteattr);
              break;

            case RTA_OIF:
              if (!if_indextoname(*(int *)RTA_DATA(rteattr), if_name))
                strcpy(if_name, "-");
              break;

            case RTA_METRICS: {
              int metric_len = RTA_PAYLOAD(rteattr);
              struct rtattr *metric;
              for (metric = RTA_DATA(rteattr); RTA_OK(metric, metric_len);
                   metric = RTA_NEXT(metric, metric_len)) {
                if (metric->rta_type == RTAX_ADVMSS)
                  mss = *(unsigned *)RTA_DATA(metric);
                else if (metric->rta_type == RTAX_WINDOW)
                  win = *(unsigned *)RTA_DATA(metric);
                else if (metric->rta_type == RTAX_RTT)
                  irtt = (*(unsigned *)RTA_DATA(metric)) / 8;
              }
              break;
            }

            case RTA_CACHEINFO: {
              struct rta_cacheinfo *ci = RTA_DATA(rteattr);
              ref = ci->rta_clntref;
              use = ci->rta_used;
              break;
            }
          }
          rteattr = RTA_NEXT(rteattr, route_attribute_len);
        }

        if (route_entry->rtm_type == RTN_UNREACHABLE ||
            route_entry->rtm_type == RTN_PROHIBIT ||
            route_entry->rtm_type == RTN_BLACKHOLE) flags[0] = '!';
        if (route_netmask == (f == AF_INET ? 32U : 128U)) strcat(flags, "H");
        if (route_entry->rtm_protocol == RTPROT_REDIRECT) strcat(flags, "D");

        if (f == AF_INET) {
          xprintf("%-15.15s %-15.15s %-16s%-6s", dest, gate, netmask, flags);
          if (FLAG(e)) xprintf("%5u %-5u %6u %s\n", mss, win, irtt, if_name);
          else xprintf("%-6u %-2u %7u %s\n", priority, ref, use, if_name);
        } else {
          char *dest_with_mask = xmprintf("%s/%u", dest, route_netmask);
          xprintf("%-30s %-26s %-4s %-6u %-4u %2u %-8s\n",
                  dest_with_mask, gate, flags, priority, ref, use, if_name);
          free(dest_with_mask);
        }
      }
      msg_hdr_ptr = NLMSG_NEXT(msg_hdr_ptr, msg_hdr_len);
    }
  }

  xclose(fd);
}

static int get_action(char ***argv, struct route_arglist *list)
{
  struct route_arglist *alist;

  if (!**argv) return 0;
  for (alist = list; alist->arg; alist++) {
    if (!strcmp(**argv, alist->arg)) {
      *argv += 1;
      return alist->action;
    }
  }
  return 0;
}

static void resolve_route_addr(sa_family_t f, const char *str, void *out)
{
  struct addrinfo hints, *res = 0;

  if (inet_pton(f, str, out) == 1) return;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = f;
  if (getaddrinfo(str, 0, &hints, &res) || !res)
    error_exit("invalid address '%s'", str);
  if (f == AF_INET)
    memcpy(out, &((struct sockaddr_in *)res->ai_addr)->sin_addr, 4);
  else
    memcpy(out, &((struct sockaddr_in6 *)res->ai_addr)->sin6_addr, 16);
  freeaddrinfo(res);
}

static void setroute(sa_family_t f, char **argv)
{
  char *tgtip, *slash;
  int sockfd, arg2_action, has_gw = 0, has_dev = 0, has_mask = 0;
  int action = get_action(&argv, route_actions);
  struct nlmsghdr buf[8192 / sizeof(struct nlmsghdr)];
  struct nlmsghdr *nlMsg;
  struct rtmsg *rtMsg;
  size_t addr_len = (f == AF_INET6) ? sizeof(struct in6_addr)
                                    : sizeof(struct in_addr);
  unsigned char addr[sizeof(struct in6_addr)];
  unsigned max_plen = (f == AF_INET6) ? 128 : 32;

  if (!action || !*argv) help_exit("need add|del TARGET");
  arg2_action = get_action(&argv, route_targets);
  if (!*argv) help_exit("need TARGET");
  tgtip = *argv++;

  sockfd = xsocket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
  memset(buf, 0, sizeof(buf));
  nlMsg = buf;
  rtMsg = NLMSG_DATA(nlMsg);

  nlMsg->nlmsg_len = NLMSG_LENGTH(sizeof(struct rtmsg));
  if (action == 1) {
    nlMsg->nlmsg_type = RTM_NEWROUTE;
    nlMsg->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
  } else {
    nlMsg->nlmsg_type = RTM_DELROUTE;
    nlMsg->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
  }
  nlMsg->nlmsg_pid = getpid();
  nlMsg->nlmsg_seq = 1;

  rtMsg->rtm_family = f;
  rtMsg->rtm_table = RT_TABLE_MAIN;
  rtMsg->rtm_type = RTN_UNICAST;
  rtMsg->rtm_protocol = (action == 1) ? RTPROT_BOOT : RTPROT_UNSPEC;
  rtMsg->rtm_scope = (action == 1) ? RT_SCOPE_UNIVERSE : RT_SCOPE_NOWHERE;
  rtMsg->rtm_src_len = 0;
  rtMsg->rtm_dst_len = max_plen;

  for (; *argv; argv++) {
    if (!strcmp(*argv, "mod") || !strcmp(*argv, "dyn") ||
        !strcmp(*argv, "reinstate")) continue;
    else if (!strcmp(*argv, "reject")) {
      rtMsg->rtm_type = RTN_UNREACHABLE;
      continue;
    } else if (!strcmp(*argv, "metric")) {
      if (!argv[1]) help_exit("metric needs arg");
      unsigned int priority = atolx_range(*++argv, 0, UINT_MAX);
      route_add_attr(nlMsg, sizeof(buf), &priority, RTA_PRIORITY, 4);
    } else if (!strcmp(*argv, "netmask")) {
      char *ptr;
      unsigned long plen;

      if (!argv[1]) help_exit("netmask needs arg");
      argv++;
      plen = strtoul(*argv, &ptr, 0);
      if (ptr == *argv || *ptr || plen > max_plen) {
        if (f != AF_INET) error_exit("invalid netmask '%s'", *argv);
        uint32_t naddr = 0;
        if (inet_pton(AF_INET, *argv, &naddr) != 1)
          error_exit("invalid netmask '%s'", *argv);
        uint32_t mask = ntohl(naddr), host = ~mask;
        if (host & (host + 1)) error_exit("invalid netmask '%s'", *argv);
        for (plen = 0; mask; mask <<= 1) plen++;
      }
      rtMsg->rtm_dst_len = plen;
      has_mask = 1;
    } else if (!strcmp(*argv, "gw")) {
      if (!argv[1]) help_exit("gw needs arg");
      memset(addr, 0, sizeof(addr));
      resolve_route_addr(f, *++argv, addr);
      route_add_attr(nlMsg, sizeof(buf), addr, RTA_GATEWAY, addr_len);
      has_gw = 1;
    } else if (!strcmp(*argv, "mss") || !strcmp(*argv, "window") ||
               !strcmp(*argv, "irtt")) {
      if (!argv[1]) help_exit("%s needs arg", *argv);
      argv++;
    } else if (!strcmp(*argv, "dev")) {
      if (!argv[1]) help_exit("dev needs arg");
      unsigned int if_idx = if_nametoindex(*++argv);
      if (!if_idx) perror_exit("dev '%s'", *argv);
      route_add_attr(nlMsg, sizeof(buf), &if_idx, RTA_OIF, sizeof(if_idx));
      has_dev = 1;
    } else if (!argv[1] && !has_dev) {
      unsigned int if_idx = if_nametoindex(*argv);
      if (!if_idx) help_exit("bad argument '%s'", *argv);
      route_add_attr(nlMsg, sizeof(buf), &if_idx, RTA_OIF, sizeof(if_idx));
      has_dev = 1;
    } else help_exit("bad argument '%s'", *argv);
  }

  if (action == 1 && !has_gw && has_dev && rtMsg->rtm_type == RTN_UNICAST)
    rtMsg->rtm_scope = RT_SCOPE_LINK;

  if (!strcmp(tgtip, "default")) {
    rtMsg->rtm_dst_len = 0;
  } else {
    char *copy = xstrdup(tgtip);
    slash = strchr(copy, '/');
    if (slash) {
      *slash++ = 0;
      rtMsg->rtm_dst_len = atolx_range(slash, 0, max_plen);
      has_mask = 1;
    } else if (arg2_action == 2) {
      rtMsg->rtm_dst_len = max_plen;
    } else if (arg2_action == 1 && !has_mask && f == AF_INET) {
      memset(addr, 0, sizeof(addr));
      resolve_route_addr(AF_INET, copy, addr);
      if (addr[0] == 0) rtMsg->rtm_dst_len = 0;
      else if (addr[0] < 128) rtMsg->rtm_dst_len = 8;
      else if (addr[0] < 192) rtMsg->rtm_dst_len = 16;
      else rtMsg->rtm_dst_len = 24;
    }
    memset(addr, 0, sizeof(addr));
    resolve_route_addr(f, copy, addr);
    free(copy);
    if (rtMsg->rtm_dst_len > 0)
      route_add_attr(nlMsg, sizeof(buf), addr, RTA_DST, addr_len);
  }

  route_xsend(sockfd, nlMsg, nlMsg->nlmsg_len);

  // Wait for kernel ACK / error
  int rlen = route_xrecv(sockfd, buf, sizeof(buf));
  if (NLMSG_OK(buf, (unsigned)rlen) && buf->nlmsg_type == NLMSG_ERROR) {
    struct nlmsgerr *err = NLMSG_DATA(buf);
    if (err->error) {
      errno = -err->error;
      perror_exit("SIOC%sRT", action == 1 ? "ADD" : "DEL");
    }
  }
  xclose(sockfd);
}

void route_main(void)
{
  if (!*toys.optargs) {
    if (!TT.A || !strcmp(TT.A, "inet")) display_routes(AF_INET);
    else if (!strcmp(TT.A, "inet6")) display_routes(AF_INET6);
    else help_exit("bad -A '%s'", TT.A);
  } else {
    if (!TT.A) {
      if (toys.optc > 1 && strchr(toys.optargs[1], ':')) TT.A = "inet6";
      else TT.A = "inet";
    }
    if (!strcmp(TT.A, "inet")) setroute(AF_INET, toys.optargs);
    else if (!strcmp(TT.A, "inet6")) setroute(AF_INET6, toys.optargs);
    else help_exit("bad -A '%s'", TT.A);
  }
}
