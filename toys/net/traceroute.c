/* traceroute.c - trace the route to "host".
 *
 * Copyright 2012 Madhur Verma <mad.flexi@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2013 Bilal Qureshi <bilal.jmi@gmail.com>
 * Copyright 2013 Ashwini Kumar <ak.ashwini1981@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard

USE_TRACEROUTE(NEWTOY(traceroute, "<1>2i:f#<1>255=1z#<0>86400=0g*w#<0>86400=3t#<0>255=0s:q#<1>255=3p#<1>65535=33434m#<1>255=30rvndlIUF64", TOYFLAG_STAYROOT|TOYFLAG_USR|TOYFLAG_BIN))
USE_TRACEROUTE(OLDTOY(traceroute6, traceroute, TOYFLAG_STAYROOT|TOYFLAG_USR|TOYFLAG_BIN))

config TRACEROUTE
  bool "traceroute"
  default y
  help
    usage: traceroute [-46FUIldnvr] [-f 1ST_TTL] [-m MAXTTL] [-p PORT]
           [-q PROBES] [-s SRC_IP] [-t TOS] [-w WAIT_SEC] [-g GATEWAY]
           [-i IFACE] [-z PAUSE_MSEC] HOST [BYTES]

    Trace the route to HOST.

    -4,-6	Force IPv4 or IPv6
    -F	Set don't-fragment bit (IPv4)
    -U	Use UDP datagrams
    -I	Use ICMP ECHO probes (default for IPv4)
    -l	Display TTL of returned packet (IPv4)
    -d	Set SO_DEBUG on sockets
    -n	Print numeric addresses
    -v	Verbose
    -r	Bypass routing tables (SO_DONTROUTE)
    -m	Max time-to-live (default 30)
    -p	Base UDP port (default 33434)
    -q	Number of probes per TTL (default 3)
    -s	Source IP address
    -t	Type-of-service / traffic class
    -w	Seconds to wait for response (default 3)
    -g	Loose source route gateway (up to 8, IPv4)
    -z	Pause between probes in ms (default 0)
    -f	First TTL (default 1)
    -i	Bind to network interface
*/

#define FOR_traceroute
#include "toys.h"
#include <netinet/udp.h>
#include <netinet/ip_icmp.h>
#include <netinet/ip6.h>
#include <netinet/icmp6.h>

GLOBALS(
  long max_ttl;
  long port;
  long ttl_probes;
  char *src_ip;
  long tos;
  long wait_time;
  struct arg_list *loose_source;
  long pause_time;
  long first_ttl;
  char *iface;

  uint32_t gw_list[9];
  int recv_sock;
  int snd_sock;
  unsigned msg_len;
  char *packet;
  uint32_t ident;
  int istraceroute6;
)

#ifndef SOL_IPV6
# define SOL_IPV6 IPPROTO_IPV6
#endif

#define TR_ICMP_HD_SIZE4 8
#define TR_USEC          1000000ULL

struct tr_payload {
  uint32_t seq;
  uint32_t ident;
};

static char tr_addr_str[INET6_ADDRSTRLEN];
static struct sockaddr_storage tr_dest;

static uint16_t tr_cksum(uint16_t *p, unsigned len)
{
  uint32_t sum = 0;
  unsigned nwords = len >> 1;

  while (nwords--) sum += *p++;
  if (len & 1) {
    union {
      uint16_t w;
      uint8_t c[2];
    } u;
    u.c[0] = *(uint8_t *)p;
    u.c[1] = 0;
    sum += u.w;
  }
  sum = (sum >> 16) + (sum & 0xffff);
  sum += (sum >> 16);
  return (uint16_t)(~sum);
}

static void send_probe4(int seq, int ttl)
{
  void *out;
  struct tr_payload *send_data4 = (struct tr_payload *)TT.packet;
  struct icmp *send_icmp4 = (struct icmp *)TT.packet;

  if (toys.optflags & FLAG_U) {
    send_data4->seq = htonl(seq);
    send_data4->ident = htonl(TT.ident);
    ((struct sockaddr_in *)&tr_dest)->sin_port = htons((uint16_t)(TT.port + seq));
    out = send_data4;
  } else {
    send_icmp4->icmp_type = ICMP_ECHO;
    send_icmp4->icmp_code = 0;
    send_icmp4->icmp_id = htons((uint16_t)TT.ident);
    send_icmp4->icmp_seq = htons((uint16_t)seq);
    send_icmp4->icmp_cksum = 0;
    send_icmp4->icmp_cksum = tr_cksum((uint16_t *)send_icmp4, TT.msg_len);
    if (!send_icmp4->icmp_cksum) send_icmp4->icmp_cksum = 0xffff;
    out = send_icmp4;
  }

  if (setsockopt(TT.snd_sock, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl)) < 0)
    perror_exit("setsockopt ttl %d", ttl);

  if (sendto(TT.snd_sock, out, TT.msg_len, 0, (struct sockaddr *)&tr_dest,
             sizeof(struct sockaddr_in)) != (ssize_t)TT.msg_len)
    perror_exit("sendto");
}

static void send_probe6(int seq, int ttl)
{
  struct tr_payload *send_data6 = (struct tr_payload *)TT.packet;

  send_data6->seq = htonl(seq);
  send_data6->ident = htonl(TT.ident);
  ((struct sockaddr_in6 *)&tr_dest)->sin6_port = htons((uint16_t)(TT.port + seq));

  if (setsockopt(TT.snd_sock, SOL_IPV6, IPV6_UNICAST_HOPS, &ttl,
                 sizeof(ttl)) < 0)
    perror_exit("setsockopt hops %d", ttl);

  if (sendto(TT.snd_sock, send_data6, TT.msg_len, 0, (struct sockaddr *)&tr_dest,
             sizeof(struct sockaddr_in6)) < 0)
    perror_exit("sendto");
}

static void set_flag_dr(int sock)
{
  int set = 1;

  if ((toys.optflags & FLAG_d) &&
      setsockopt(sock, SOL_SOCKET, SO_DEBUG, &set, sizeof(set)) < 0)
    perror_exit("SO_DEBUG");
  if ((toys.optflags & FLAG_r) &&
      setsockopt(sock, SOL_SOCKET, SO_DONTROUTE, &set, sizeof(set)) < 0)
    perror_exit("SO_DONTROUTE");
}

static void bind_to_interface(int sock)
{
  struct ifreq ifr;

  memset(&ifr, 0, sizeof(ifr));
  xstrncpy(ifr.ifr_name, TT.iface, IFNAMSIZ);
  if (setsockopt(sock, SOL_SOCKET, SO_BINDTODEVICE, &ifr, sizeof(ifr)))
    perror_msg("can't bind to interface %s", TT.iface);
}

static void resolve_addr(char *host, int family, int type, int proto, void *sock)
{
  struct addrinfo *info = 0, hint;

  memset(&hint, 0, sizeof(hint));
  hint.ai_family = family;
  hint.ai_socktype = type;
  hint.ai_protocol = proto;

  if (getaddrinfo(host, NULL, &hint, &info) || !info)
    error_exit("bad address '%s'", host);
  memcpy(sock, info->ai_addr, info->ai_addrlen);
  freeaddrinfo(info);
}

static void do_trace(void)
{
  int seq = 0, fexit, ttl, tv = TT.wait_time * 1000;
  struct pollfd pfd[1];
  struct sockaddr_storage from;

  memset(&from, 0, sizeof(from));
  pfd[0].fd = TT.recv_sock;
  pfd[0].events = POLLIN;

  for (ttl = TT.first_ttl; ttl <= TT.max_ttl; ++ttl) {
    int probe, dest_reach = 0, print_verbose = 1;
    struct timeval t1, t2;
    struct sockaddr_storage last_addr;

    memset(&last_addr, 0, sizeof(last_addr));
    fexit = 0;
    xprintf("%2d", ttl);

    for (probe = 0; probe < TT.ttl_probes; ++probe) {
      int res = 0, tleft;

      fflush(NULL);
      if (!TT.istraceroute6 && probe && (toys.optflags & FLAG_z))
        msleep(TT.pause_time);

      ++seq;
      if (!TT.istraceroute6) send_probe4(seq, ttl);
      else send_probe6(seq, ttl);
      gettimeofday(&t1, NULL);
      t2 = t1;

      while ((tleft = (int)(tv - ((unsigned long long)(t2.tv_sec * 1000ULL
                  + t2.tv_usec / 1000) - (unsigned long long)(t1.tv_sec * 1000ULL
                  + t1.tv_usec / 1000)))) >= 0) {
        unsigned delta;

        res = poll(pfd, 1, tleft);
        if (res == 0) {
          xprintf("  *");
          break;
        }
        gettimeofday(&t2, NULL);
        if (res < 0) {
          if (errno != EINTR) perror_exit("poll");
          continue;
        }
        delta = (unsigned)((t2.tv_sec * TR_USEC + t2.tv_usec)
                  - (t1.tv_sec * TR_USEC + t1.tv_usec));

        if (pfd[0].revents) {
          socklen_t addrlen = sizeof(struct sockaddr_storage);
          int rcv_len, got_reply = 0, icmp_res = 0;

          rcv_len = recvfrom(TT.recv_sock, toybuf, sizeof(toybuf),
                             MSG_DONTWAIT, (struct sockaddr *)&from, &addrlen);
          if (rcv_len <= 0) continue;

          if (!TT.istraceroute6) {
            int pmtu = 0;
            struct ip *rcv_pkt = (struct ip *)toybuf;
            int iphlen = rcv_pkt->ip_hl << 2;
            struct icmp *ricmp;

            if (rcv_len < iphlen + TR_ICMP_HD_SIZE4) continue;
            ricmp = (struct icmp *)(toybuf + iphlen);
            if (ricmp->icmp_code == ICMP_UNREACH_NEEDFRAG)
              pmtu = ntohs(ricmp->icmp_nextmtu);

            if ((ricmp->icmp_type == ICMP_TIMXCEED &&
                 ricmp->icmp_code == ICMP_TIMXCEED_INTRANS) ||
                ricmp->icmp_type == ICMP_UNREACH ||
                ricmp->icmp_type == ICMP_ECHOREPLY) {
              struct ip *hip = &ricmp->icmp_ip;
              int hlen = hip->ip_hl << 2;

              if (toys.optflags & FLAG_U) {
                if (ricmp->icmp_type != ICMP_ECHOREPLY &&
                    rcv_len >= iphlen + 8 + hlen + (int)sizeof(struct udphdr) &&
                    hip->ip_p == IPPROTO_UDP) {
                  struct udphdr *hudp = (struct udphdr *)((char *)hip + hlen);
                  if (hudp->uh_dport == htons((uint16_t)(TT.port + seq))) {
                    got_reply = 1;
                    icmp_res = (ricmp->icmp_type == ICMP_TIMXCEED) ? -1
                                                                   : ricmp->icmp_code;
                  }
                }
              } else {
                if (ricmp->icmp_type == ICMP_ECHOREPLY &&
                    ricmp->icmp_id == htons((uint16_t)TT.ident) &&
                    ricmp->icmp_seq == htons((uint16_t)seq)) {
                  got_reply = 1;
                  icmp_res = ICMP_UNREACH_PORT;
                } else if (ricmp->icmp_type != ICMP_ECHOREPLY &&
                           rcv_len >= iphlen + 8 + hlen + TR_ICMP_HD_SIZE4 &&
                           hip->ip_p == IPPROTO_ICMP) {
                  struct icmp *hicmp = (struct icmp *)((char *)hip + hlen);
                  if (hicmp->icmp_id == htons((uint16_t)TT.ident) &&
                      hicmp->icmp_seq == htons((uint16_t)seq)) {
                    got_reply = 1;
                    icmp_res = (ricmp->icmp_type == ICMP_TIMXCEED) ? -1
                                                                   : ricmp->icmp_code;
                  }
                }
              }
            }
            if (!got_reply) continue;

            if (addrlen > 0) {
              struct in_addr from_in = ((struct sockaddr_in *)&from)->sin_addr;
              if (memcmp(&((struct sockaddr_in *)&last_addr)->sin_addr,
                         &from_in, sizeof(struct in_addr))) {
                const char *ipstr = inet_ntoa(from_in);
                if (toys.optflags & FLAG_n) {
                  xprintf("  %s", ipstr);
                } else {
                  char host[NI_MAXHOST];
                  if (!getnameinfo((struct sockaddr *)&from,
                                   sizeof(struct sockaddr_in), host, sizeof(host),
                                   NULL, 0, 0))
                    xprintf("  %s (%s)", host, ipstr);
                  else xprintf("  %s (%s)", ipstr, ipstr);
                }
                memcpy(&last_addr, &from, sizeof(from));
              }
              xprintf("  %u.%03u ms", delta / 1000, delta % 1000);
              if (toys.optflags & FLAG_l) xprintf(" (%d)", rcv_pkt->ip_ttl);
              if (toys.optflags & FLAG_v) {
                xprintf(" %d bytes from %s : icmp type %d code %d",
                        rcv_len, inet_ntoa(((struct sockaddr_in *)&from)->sin_addr),
                        ricmp->icmp_type, ricmp->icmp_code);
              }
            } else xprintf("\t!H");

            switch (icmp_res) {
              case ICMP_UNREACH_PORT:
                dest_reach = 1;
                break;
              case ICMP_UNREACH_NET:
                xprintf(" !N");
                ++fexit;
                break;
              case ICMP_UNREACH_HOST:
                xprintf(" !H");
                ++fexit;
                break;
              case ICMP_UNREACH_PROTOCOL:
                xprintf(" !P");
                dest_reach = 1;
                break;
              case ICMP_UNREACH_NEEDFRAG:
                xprintf(" !F-%d", pmtu);
                ++fexit;
                break;
              case ICMP_UNREACH_SRCFAIL:
                xprintf(" !S");
                ++fexit;
                break;
              case ICMP_UNREACH_FILTER_PROHIB:
              case ICMP_UNREACH_NET_PROHIB:
                xprintf(" !A");
                ++fexit;
                break;
              case ICMP_UNREACH_HOST_PROHIB:
                xprintf(" !C");
                ++fexit;
                break;
              case ICMP_UNREACH_HOST_PRECEDENCE:
                xprintf(" !V");
                ++fexit;
                break;
              case ICMP_UNREACH_PRECEDENCE_CUTOFF:
                xprintf(" !C");
                ++fexit;
                break;
              case ICMP_UNREACH_NET_UNKNOWN:
              case ICMP_UNREACH_HOST_UNKNOWN:
                xprintf(" !U");
                ++fexit;
                break;
              case ICMP_UNREACH_ISOLATED:
                xprintf(" !I");
                ++fexit;
                break;
              case ICMP_UNREACH_TOSNET:
              case ICMP_UNREACH_TOSHOST:
                xprintf(" !T");
                ++fexit;
                break;
              default:
                break;
            }
            break;
          } else {
            struct icmp6_hdr *ricmp = (struct icmp6_hdr *)toybuf;

            if (rcv_len < (int)(sizeof(*ricmp) + sizeof(struct ip6_hdr) +
                                sizeof(struct udphdr))) continue;

            if ((ricmp->icmp6_type == ICMP6_TIME_EXCEEDED &&
                 ricmp->icmp6_code == ICMP6_TIME_EXCEED_TRANSIT) ||
                ricmp->icmp6_type == ICMP6_DST_UNREACH) {
              struct ip6_hdr *hip = (struct ip6_hdr *)(ricmp + 1);
              struct udphdr *hudp = (struct udphdr *)(hip + 1);
              int hdr_next = hip->ip6_nxt;

              if (hdr_next == IPPROTO_FRAGMENT) {
                hdr_next = *(unsigned char *)hudp;
                hudp++;
              }
              if (hdr_next == IPPROTO_UDP &&
                  hudp->uh_dport == htons((uint16_t)(TT.port + seq))) {
                got_reply = 1;
                icmp_res = (ricmp->icmp6_type == ICMP6_TIME_EXCEEDED) ? -1
                                                                      : ricmp->icmp6_code;
              }
            }

            if (!got_reply) continue;
            if (addrlen > 0) {
              struct in6_addr *f6 = &((struct sockaddr_in6 *)&from)->sin6_addr;
              if (memcmp(&((struct sockaddr_in6 *)&last_addr)->sin6_addr,
                         f6, sizeof(struct in6_addr))) {
                inet_ntop(AF_INET6, f6, tr_addr_str, sizeof(tr_addr_str));
                if (toys.optflags & FLAG_n) {
                  xprintf("  %s", tr_addr_str);
                } else {
                  char host[NI_MAXHOST];
                  if (!getnameinfo((struct sockaddr *)&from,
                                   sizeof(struct sockaddr_in6), host, sizeof(host),
                                   NULL, 0, 0))
                    xprintf("  %s (%s)", host, tr_addr_str);
                  else xprintf("  %s (%s)", tr_addr_str, tr_addr_str);
                }
                memcpy(&last_addr, &from, sizeof(from));
              }

              if ((toys.optflags & FLAG_v) && print_verbose) {
                inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&from)->sin6_addr,
                          tr_addr_str, sizeof(tr_addr_str));
                xprintf(" %d bytes from %s", rcv_len, tr_addr_str);
              }
              xprintf("  %u.%03u ms", delta / 1000, delta % 1000);
            } else xprintf("\t!H");

            switch (icmp_res) {
              case ICMP6_DST_UNREACH_NOPORT:
                ++fexit;
                dest_reach = 1;
                break;
              case ICMP6_DST_UNREACH_NOROUTE:
                xprintf(" !N");
                ++fexit;
                break;
              case ICMP6_DST_UNREACH_ADDR:
                xprintf(" !H");
                ++fexit;
                break;
              case ICMP6_DST_UNREACH_ADMIN:
                xprintf(" !S");
                ++fexit;
                break;
              default:
                break;
            }
            break;
          }
        }
      }
      print_verbose = 0;
    }
    xputc('\n');
    if (!TT.istraceroute6) {
      if (!memcmp(&((struct sockaddr_in *)&from)->sin_addr,
                  &((struct sockaddr_in *)&tr_dest)->sin_addr,
                  sizeof(struct in_addr)) ||
          dest_reach || (fexit && fexit >= TT.ttl_probes - 1))
        break;
    } else if (dest_reach || (fexit > 0 && fexit >= TT.ttl_probes - 1)) break;
  }
}

void traceroute_main(void)
{
  int lsrr = 0, set = 1, tos_val;
  struct in6_addr tmp6;

  memset(&tr_dest, 0, sizeof(tr_dest));
  if (!(toys.optflags & FLAG_4) && inet_pton(AF_INET6, toys.optargs[0], &tmp6))
    toys.optflags |= FLAG_6;

  if (toys.optflags & FLAG_6) TT.istraceroute6 = 1;
  else TT.istraceroute6 = (toys.which->name[10] == '6');

  if (!TT.istraceroute6 && (toys.optflags & FLAG_g)) {
    struct arg_list *node;

    for (node = TT.loose_source; node; node = node->next, lsrr++) {
      struct sockaddr_in sin;

      memset(&sin, 0, sizeof(sin));
      if (lsrr >= 8) error_exit("no more than 8 gateways");
      resolve_addr(node->arg, AF_INET, SOCK_DGRAM, 0, &sin);
      TT.gw_list[lsrr] = sin.sin_addr.s_addr;
    }
  }

  TT.msg_len = TR_ICMP_HD_SIZE4;
  if (toys.optargs[1])
    TT.msg_len = atolx_range(toys.optargs[1], TR_ICMP_HD_SIZE4, 32768);

  TT.recv_sock = xsocket(TT.istraceroute6 ? AF_INET6 : AF_INET, SOCK_RAW,
                         TT.istraceroute6 ? IPPROTO_ICMPV6 : IPPROTO_ICMP);

  if (TT.istraceroute6) {
#ifdef IPV6_RECVPKTINFO
    setsockopt(TT.recv_sock, SOL_IPV6, IPV6_RECVPKTINFO, &set, sizeof(set));
#elif defined(IPV6_PKTINFO)
    setsockopt(TT.recv_sock, SOL_IPV6, IPV6_PKTINFO, &set, sizeof(set));
#endif
  }

  set_flag_dr(TT.recv_sock);

  if (!TT.istraceroute6) {
    if (toys.optflags & FLAG_U)
      TT.snd_sock = xsocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    else
      TT.snd_sock = xsocket(AF_INET, SOCK_RAW, IPPROTO_ICMP);

    if (toys.optflags & FLAG_i) bind_to_interface(TT.snd_sock);

    resolve_addr(toys.optargs[0], AF_INET,
                 (toys.optflags & FLAG_U) ? SOCK_DGRAM : SOCK_RAW,
                 (toys.optflags & FLAG_U) ? IPPROTO_UDP : IPPROTO_ICMP,
                 &tr_dest);
    if (lsrr > 0) {
      unsigned char optlist[MAX_IPOPTLEN];
      unsigned size;

      TT.gw_list[lsrr] = ((struct sockaddr_in *)&tr_dest)->sin_addr.s_addr;
      ++lsrr;

      optlist[0] = IPOPT_NOP;
      optlist[1] = IPOPT_LSRR;
      size = lsrr * sizeof(TT.gw_list[0]);
      optlist[2] = size + 3;
      optlist[3] = IPOPT_MINOFF;
      memcpy(optlist + 4, TT.gw_list, size);

      if (setsockopt(TT.snd_sock, IPPROTO_IP, IP_OPTIONS,
                     optlist, size + 4) < 0)
        perror_exit("LSRR IP_OPTIONS");
    }
  } else {
    TT.snd_sock = xsocket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  }

  tos_val = (int)TT.tos;
  if (!TT.istraceroute6) {
    if ((toys.optflags & FLAG_t) &&
        setsockopt(TT.snd_sock, IPPROTO_IP, IP_TOS, &tos_val, sizeof(tos_val)) < 0)
      perror_exit("IP_TOS %d", tos_val);
#ifdef IP_MTU_DISCOVER
    if (toys.optflags & FLAG_F) {
      int pmtu = IP_PMTUDISC_DO;
      if (setsockopt(TT.snd_sock, IPPROTO_IP, IP_MTU_DISCOVER, &pmtu, sizeof(pmtu)) < 0)
        perror_exit("IP_MTU_DISCOVER");
    }
#endif
  } else if ((toys.optflags & FLAG_t) &&
             setsockopt(TT.snd_sock, IPPROTO_IPV6, IPV6_TCLASS,
                        &tos_val, sizeof(tos_val)) < 0) {
    perror_exit("IPV6_TCLASS %d", tos_val);
  }

  set_flag_dr(TT.snd_sock);
  TT.packet = xzalloc(TT.msg_len);
  TT.ident = (getpid() & 0xffff) | 0x8000;

  if (!TT.istraceroute6) {
    if (toys.optflags & FLAG_s) {
      struct sockaddr_in source;

      memset(&source, 0, sizeof(source));
      source.sin_family = AF_INET;
      if (!inet_aton(TT.src_ip, &source.sin_addr))
        error_exit("bad address '%s'", TT.src_ip);
      xbind(TT.snd_sock, (struct sockaddr *)&source, sizeof(source));
    }

    if (TT.first_ttl > TT.max_ttl)
      error_exit("first ttl %ld > max ttl %ld", TT.first_ttl, TT.max_ttl);

    xprintf("traceroute to %s (%s)", toys.optargs[0],
            inet_ntoa(((struct sockaddr_in *)&tr_dest)->sin_addr));
  } else {
    if (toys.optflags & FLAG_i) bind_to_interface(TT.snd_sock);
    resolve_addr(toys.optargs[0], AF_INET6, SOCK_DGRAM, IPPROTO_UDP, &tr_dest);

    if (toys.optflags & FLAG_s) {
      struct sockaddr_in6 source;

      memset(&source, 0, sizeof(source));
      source.sin6_family = AF_INET6;
      if (inet_pton(AF_INET6, TT.src_ip, &source.sin6_addr) <= 0)
        error_exit("bad address '%s'", TT.src_ip);
      xbind(TT.snd_sock, (struct sockaddr *)&source, sizeof(source));
    } else {
      struct sockaddr_in6 prb;
      socklen_t len = sizeof(prb);
      int p_fd = xsocket(AF_INET6, SOCK_DGRAM, 0);

      if (toys.optflags & FLAG_i) bind_to_interface(p_fd);
      ((struct sockaddr_in6 *)&tr_dest)->sin6_port = htons(1025);
      xconnect(p_fd, (struct sockaddr *)&tr_dest, sizeof(struct sockaddr_in6));
      if (getsockname(p_fd, (struct sockaddr *)&prb, &len))
        error_exit("probe addr failed");
      close(p_fd);
      prb.sin6_port = 0;
      xbind(TT.snd_sock, (struct sockaddr *)&prb, sizeof(prb));
      xbind(TT.recv_sock, (struct sockaddr *)&prb, sizeof(prb));
    }

    inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&tr_dest)->sin6_addr,
              tr_addr_str, sizeof(tr_addr_str));
    xprintf("traceroute6 to %s (%s)", toys.optargs[0], tr_addr_str);
  }

  if (toys.optflags & FLAG_s) xprintf(" from %s", TT.src_ip);
  xprintf(", %ld hops max, %u byte packets\n", TT.max_ttl, TT.msg_len);

  do_trace();
  free(TT.packet);
  xclose(TT.snd_sock);
  xclose(TT.recv_sock);
}
