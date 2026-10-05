/* free.c - Display amount of free and used memory in the system.
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 *
 * Output layout as the procps free: buff/cache and available columns,
 * options -b -k -m -g -h -w -t -l -s -c and the long unit names (curio, 0BSD).

USE_FREE(NEWTOY(free, "(si)(kilo)(mega)(giga)(tera)(tebi)c#<1s:l(lohi)t(total)w(wide)h(human)b(bytes)k(kibi)m(mebi)g(gibi)", TOYFLAG_USR|TOYFLAG_BIN))

config FREE
  bool "free"
  default y
  help
    usage: free [-bkmghtwl] [-s SECONDS] [-c COUNT] [--si]

    Display the total, used and free amount of memory and swap space.

    -b, -k, -m, -g	Output units: bytes, KiB (default), MiB, GiB
    --kilo --mega --giga --tera --tebi	Units of 1000 bytes and up, and TiB
    -h	Human readable (powers of 1024, 1000 with --si)
    -l	Show Low and High memory rows
    -s	Repeat every SECONDS (fractions allowed)
    -c	Repeat COUNT times
    -t	Add a total row of memory and swap
    -w	Wide: buffers and cache in separate columns
*/

#define FOR_free
#include "toys.h"

GLOBALS(
  char *s;
  long c;

  unsigned long long unit;
)

// Value in kilobytes of a /proc/meminfo field, 0 if missing
static unsigned long long field(char *meminfo, char *name)
{
  char *s = strstr(meminfo, name);

  if (!s || s[strlen(name)] != ':') return 0;

  return strtoull(s+strlen(name)+1, 0, 10);
}

// A value in kilobytes, printed in the unit chosen
static void show(unsigned long long kb)
{
  unsigned long long bytes = kb*1024;

  if (FLAG(h)) {
    char suffix[] = " KMGTP", out[32];
    double v = bytes;
    int i = 0, base = FLAG(si) ? 1000 : 1024;

    while (v >= base && i<5) v /= base, i++;
    if (v < 10) sprintf(out, "%.1f", v);
    else sprintf(out, "%llu", (unsigned long long)v);
    if (!i) sprintf(out+strlen(out), "B");
    else sprintf(out+strlen(out), "%c%s", suffix[i], FLAG(si) ? "" : "i");
    printf(" %11s", out);
  } else printf(" %11llu", bytes/TT.unit);
}

static void row(char *label, unsigned long long *kb, int n)
{
  int i;

  printf("%-8s", label);
  for (i = 0; i<n; i++) show(kb[i]);
  xputc('\n');
}

static void free_once(void)
{
  char *mi = xreadfile("/proc/meminfo", 0, 0);
  unsigned long long total = field(mi, "MemTotal"), freemem = field(mi, "MemFree"),
    avail = field(mi, "MemAvailable"), shared = field(mi, "Shmem"),
    buffers = field(mi, "Buffers"),
    cache = field(mi, "Cached")+field(mi, "SReclaimable"),
    st = field(mi, "SwapTotal"), sf = field(mi, "SwapFree"), v[7];
  char *head[] = {"total", "used", "free", "shared", "buff/cache", "available"},
    *whead[] = {"total", "used", "free", "shared", "buffers", "cache",
      "available"};
  int i, n;

  if (!avail) avail = freemem+buffers+cache;
  if (avail > total) avail = total;

  printf("%8s", "");
  for (i = 0; i<(FLAG(w) ? 7 : 6); i++)
    printf(" %11s", (FLAG(w) ? whead : head)[i]);
  xputc('\n');

  v[0] = total;
  v[1] = total-avail;
  v[2] = freemem;
  v[3] = shared;
  if (FLAG(w)) v[4] = buffers, v[5] = cache, v[6] = avail, n = 7;
  else v[4] = buffers+cache, v[5] = avail, n = 6;
  row("Mem:", v, n);

  if (FLAG(l)) {
    v[0] = total, v[1] = total-freemem, v[2] = freemem;
    row("Low:", v, 3);
    v[0] = v[1] = v[2] = 0;
    row("High:", v, 3);
  }
  v[0] = st, v[1] = st-sf, v[2] = sf;
  row("Swap:", v, 3);
  if (FLAG(t)) {
    v[0] = total+st;
    v[1] = total-avail+st-sf;
    v[2] = freemem+sf;
    row("Total:", v, 3);
  }
  free(mi);
}

void free_main(void)
{
  long long delay = TT.s ? xparsemillitime(TT.s) : 0;
  long count = FLAG(c) ? TT.c : (delay ? -1 : 1), i;

  if (FLAG(b)) TT.unit = 1;
  else if (FLAG(si) && !FLAG(h)) TT.unit = 1000;
  else TT.unit = 1024;
  if (FLAG(kilo)) TT.unit = 1000;
  else if (FLAG(mega)) TT.unit = 1000*1000;
  else if (FLAG(giga)) TT.unit = 1000*1000*1000;
  else if (FLAG(tera)) TT.unit = 1000LL*1000*1000*1000;
  else if (FLAG(tebi)) TT.unit = 1LL<<40;
  else if (FLAG(m)) TT.unit = 1024*1024;
  else if (FLAG(g)) TT.unit = 1024*1024*1024;
  else if (FLAG(k)) TT.unit = 1024;
  if (FLAG(si) && !FLAG(h) && !FLAG(b) && !FLAG(kilo) && !FLAG(mega)
    && !FLAG(giga) && !FLAG(tera) && !FLAG(m) && !FLAG(g)) TT.unit = 1000;

  for (i = 0; count<0 || i<count; i++) {
    if (i) {
      xputc('\n');
      msleep(delay);
    }
    free_once();
  }
}
