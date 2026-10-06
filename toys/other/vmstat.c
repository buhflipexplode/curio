/* vmstat.c - Report virtual memory statistics.
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: options (-a -d -D -f -m -n -p -s -S -t -w -y) and the output
 * layout follow the procps-ng vmstat(8) manual page and were checked against
 * the reference program's output, not its source.

USE_VMSTAT(NEWTOY(vmstat, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_LINEBUF|TOYFLAG_NOHELP))

config VMSTAT
  bool "vmstat"
  default y
  help
    usage: vmstat [-adDfmnstwy] [-p DEV] [-S UNIT] [DELAY [COUNT]]

    Print virtual memory statistics, repeating each DELAY seconds, COUNT times.
    (With no DELAY, prints one line. With no COUNT, repeats until killed.)

    Show processes running and blocked, memory swapped, free, buffered, and
    cached, swapped in and out per second, blocks input and output per
    second, interrupts and context switches per second, percent of CPU time
    spent running user code, system code, idle, waiting for I/O, stolen and
    in guests. First line is since system started, later lines are since the
    last line.

    -a  Show active and inactive memory instead of buffers and cache
    -d  Disk statistics            -D  Disk totals
    -f  Forks since boot           -m  Slab info
    -n  Display the header only once
    -p  Statistics of one partition or disk
    -s  Event counter statistics   -S  Unit: k (1000) K (1024) m M
    -t  Add a timestamp            -w  Wide output
    -y  Skip the line of averages since boot
*/

#define FOR_vmstat
#include "toys.h"
#include <getopt.h>

static const char *usage_text =
"\n"
"Usage:\n"
" vmstat [options] [delay [count]]\n"
"\n"
"Options:\n"
" -a, --active           active/inactive memory\n"
" -f, --forks            number of forks since boot\n"
" -m, --slabs            slabinfo\n"
" -n, --one-header       do not redisplay header\n"
" -s, --stats            event counter statistics\n"
" -d, --disk             disk statistics\n"
" -D, --disk-sum         summarize disk statistics\n"
" -p, --partition <dev>  partition specific statistics\n"
" -S, --unit <char>      define display unit\n"
" -w, --wide             wide output\n"
" -t, --timestamp        show timestamp\n"
" -y, --no-first         skips first line of output\n"
"\n"
" -h, --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see vmstat(8).\n";

static struct {
  int a, d, D, f, m, n, s, t, w, y;
  char *p;
  long long unit;
  char unitc;
} V;

// system counters
struct snap {
  unsigned long long user, nice, sys, idle, iow, irq, sirq, steal, guest, gnice;
  unsigned long long intr, ctxt, forks, running, blocked;
  unsigned long long pgin, pgout, swin, swout;
  double up;
};

static unsigned long long field(char *text, char *key)
{
  char *s = text;
  size_t len = strlen(key);

  while ((s = strstr(s, key))) {
    if ((s == text || s[-1] == '\n') && (s[len] == ' ' || s[len] == ':'))
      return strtoull(s+len+1, 0, 10);
    s += len;
  }

  return 0;
}

static char *slurp(char *path)
{
  char *s = readfile(path, 0, 0);

  return s ? s : xstrdup("");
}

static void take(struct snap *sn)
{
  char *stat = slurp("/proc/stat"), *vm = slurp("/proc/vmstat"), *up;
  char *line;

  memset(sn, 0, sizeof(*sn));
  if ((line = strstr(stat, "cpu "))) {
    sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
           &sn->user, &sn->nice, &sn->sys, &sn->idle, &sn->iow, &sn->irq,
           &sn->sirq, &sn->steal, &sn->guest, &sn->gnice);
  }
  if ((line = strstr(stat, "\nintr "))) sn->intr = strtoull(line+6, 0, 10);
  sn->ctxt = field(stat, "ctxt");
  sn->forks = field(stat, "processes");
  sn->running = field(stat, "procs_running");
  sn->blocked = field(stat, "procs_blocked");
  sn->pgin = field(vm, "pgpgin");
  sn->pgout = field(vm, "pgpgout");
  sn->swin = field(vm, "pswpin");
  sn->swout = field(vm, "pswpout");
  up = slurp("/proc/uptime");
  sn->up = atof(up);
  free(up);
  free(stat);
  free(vm);
}

static unsigned long long meminfo(char *text, char *key)
{
  char *s = text;
  size_t len = strlen(key);

  while ((s = strstr(s, key))) {
    if ((s == text || s[-1] == '\n') && s[len] == ':')
      return strtoull(s+len+1, 0, 10);
    s += len;
  }

  return 0;
}

// print one value right-aligned to the column ending at target, using what
// the previous overflowing columns left over (so a long value borrows from
// the padding of the columns after it)
static void cell(int *pos, int target, char *val)
{
  int len = strlen(val), pad = target-(*pos+1)-len;

  if (pad < 0) pad = 0;
  printf(" %*s%s", pad, "", val);
  *pos += 1+pad+len;
}

static void header(void)
{
  char *tzn = 0;

  if (V.w) {
    printf("--procs-- -----------------------memory---------------------- ---swap-- -----io---- -system-- ----------cpu----------");
  } else {
    printf("procs -----------memory---------- ---swap-- -----io---- -system-- -------cpu-------");
  }
  if (V.t) printf(" -----timestamp-----");
  printf("\n");
  if (V.t) {
    time_t now = time(0);

    tzn = localtime(&now)->tm_zone;
  }
  if (V.w) {
    printf("%4s %4s %12s %12s %12s %12s %4s %4s %5s %5s %4s %4s %3s %3s %3s %3s %3s %3s",
           "r", "b", "swpd", "free", V.a ? "inact" : "buff",
           V.a ? "active" : "cache", "si", "so", "bi", "bo", "in", "cs", "us",
           "sy", "id", "wa", "st", "gu");
  } else {
    printf("%2s %2s %6s %6s %6s %6s %4s %4s %5s %5s %4s %4s %2s %2s %2s %2s %2s %2s",
           "r", "b", "swpd", "free", V.a ? "inact" : "buff",
           V.a ? "active" : "cache", "si", "so", "bi", "bo", "in", "cs", "us",
           "sy", "id", "wa", "st", "gu");
  }
  if (V.t) printf(" %19s", tzn ? tzn : "UTC");
  printf("\n");
}

static void sample(struct snap *prev, struct snap *cur, int first)
{
  char *mem = slurp("/proc/meminfo");
  unsigned long long swpd, fre, c1, c2, total, dt, du, di, ds, dw, dst, dg, tot;
  double secs;
  static int wide_w[18] = {4, 4, 12, 12, 12, 12, 4, 4, 5, 5, 4, 4, 3, 3, 3, 3, 3, 3};
  static int norm_w[18] = {2, 2, 6, 6, 6, 6, 4, 4, 5, 5, 4, 4, 2, 2, 2, 2, 2, 2};
  int *w = V.w ? wide_w : norm_w, pos = 0, i;
  char buf[32];
  long long vals[18];

  swpd = meminfo(mem, "SwapTotal")-meminfo(mem, "SwapFree");
  fre = meminfo(mem, "MemFree");
  if (V.a) {
    c1 = meminfo(mem, "Inactive");
    c2 = meminfo(mem, "Active");
  } else {
    c1 = meminfo(mem, "Buffers");
    c2 = meminfo(mem, "Cached");
  }
  free(mem);

  if (first) {
    secs = cur->up ? cur->up : 1;
    memset(prev, 0, sizeof(*prev));
  } else secs = cur->up-prev->up;
  if (secs <= 0) secs = 1;
  du = (cur->user-prev->user)+(cur->nice-prev->nice);
  ds = (cur->sys-prev->sys)+(cur->irq-prev->irq)+(cur->sirq-prev->sirq);
  di = cur->idle-prev->idle;
  dw = cur->iow-prev->iow;
  dst = cur->steal-prev->steal;
  dg = (cur->guest-prev->guest)+(cur->gnice-prev->gnice);
  // guest time is already part of user time
  if (du >= dg) du -= dg;
  tot = du+ds+di+dw+dst+dg;
  if (!tot) tot = 1;
  (void)total;
  (void)dt;

  vals[0] = cur->running ? cur->running-1 : 0;
  vals[1] = cur->blocked;
  vals[2] = swpd*1024/V.unit;
  vals[3] = fre*1024/V.unit;
  vals[4] = c1*1024/V.unit;
  vals[5] = c2*1024/V.unit;
  vals[6] = (cur->swin-prev->swin)*(sysconf(_SC_PAGESIZE)/1024)/secs;
  vals[7] = (cur->swout-prev->swout)*(sysconf(_SC_PAGESIZE)/1024)/secs;
  vals[6] = vals[6]*1024/V.unit;
  vals[7] = vals[7]*1024/V.unit;
  vals[8] = (cur->pgin-prev->pgin)/secs;
  vals[9] = (cur->pgout-prev->pgout)/secs;
  vals[10] = (cur->intr-prev->intr)/secs;
  vals[11] = (cur->ctxt-prev->ctxt)/secs;
  vals[12] = (100*du+tot/2)/tot;
  vals[13] = (100*ds+tot/2)/tot;
  vals[14] = (100*di+tot/2)/tot;
  vals[15] = (100*dw+tot/2)/tot;
  vals[16] = (100*dst+tot/2)/tot;
  vals[17] = (100*dg+tot/2)/tot;

  for (i = 0; i<18; i++) {
    sprintf(buf, "%lld", vals[i]);
    if (!i) {
      printf("%*s", w[0], buf);
      pos = w[0] > (int)strlen(buf) ? w[0] : strlen(buf);
      continue;
    }
    {
      int target = 0, k;

      for (k = 0; k<=i; k++) target += w[k]+(k ? 1 : 0);
      cell(&pos, target, buf);
    }
  }
  if (V.t) {
    time_t now = time(0);

    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", localtime(&now));
    printf(" %s", buf);
  }
  printf("\n");
}

static void stats(void)
{
  struct snap sn;
  char *mem = slurp("/proc/meminfo"), *vm = slurp("/proc/vmstat");
  unsigned long long total = meminfo(mem, "MemTotal");

  take(&sn);
  printf("%13llu K total memory\n", total);
  printf("%13llu K used memory\n", total-meminfo(mem, "MemAvailable"));
  printf("%13llu K active memory\n", meminfo(mem, "Active"));
  printf("%13llu K inactive memory\n", meminfo(mem, "Inactive"));
  printf("%13llu K free memory\n", meminfo(mem, "MemFree"));
  printf("%13llu K buffer memory\n", meminfo(mem, "Buffers"));
  printf("%13llu K swap cache\n", meminfo(mem, "Cached"));
  printf("%13llu K total swap\n", meminfo(mem, "SwapTotal"));
  printf("%13llu K used swap\n", meminfo(mem, "SwapTotal")-meminfo(mem, "SwapFree"));
  printf("%13llu K free swap\n", meminfo(mem, "SwapFree"));
  printf("%13llu non-nice user cpu ticks\n", sn.user);
  printf("%13llu nice user cpu ticks\n", sn.nice);
  printf("%13llu system cpu ticks\n", sn.sys);
  printf("%13llu idle cpu ticks\n", sn.idle);
  printf("%13llu IO-wait cpu ticks\n", sn.iow);
  printf("%13llu IRQ cpu ticks\n", sn.irq);
  printf("%13llu softirq cpu ticks\n", sn.sirq);
  printf("%13llu stolen cpu ticks\n", sn.steal);
  printf("%13llu non-nice guest cpu ticks\n", sn.guest);
  printf("%13llu nice guest cpu ticks\n", sn.gnice);
  printf("%13llu K paged in\n", sn.pgin);
  printf("%13llu K paged out\n", sn.pgout);
  printf("%13llu pages swapped in\n", sn.swin);
  printf("%13llu pages swapped out\n", sn.swout);
  printf("%13llu pages alloc in dma\n", field(vm, "pgalloc_dma"));
  printf("%13llu pages alloc in dma32\n", field(vm, "pgalloc_dma32"));
  printf("%13llu pages alloc in high\n", field(vm, "pgalloc_high"));
  printf("%13llu pages alloc in movable\n", field(vm, "pgalloc_movable"));
  printf("%13llu pages alloc in normal\n", field(vm, "pgalloc_normal"));
  printf("%13llu pages free\n", field(vm, "pgfree"));
  printf("%13llu interrupts\n", sn.intr);
  printf("%13llu CPU context switches\n", sn.ctxt);
  printf("%13llu boot time\n", field(slurp("/proc/stat"), "btime"));
  printf("%13llu forks\n", sn.forks);
  free(mem);
  free(vm);
}

struct disk {
  char name[64];
  unsigned long long v[11];
};

static int read_disks(struct disk **out, int partitions)
{
  FILE *fp = fopen("/proc/diskstats", "r");
  char line[512];
  struct disk *list = 0;
  int n = 0;

  if (!fp) return 0;
  while (fgets(line, sizeof(line), fp)) {
    struct disk d;
    int maj, min, got;
    char path[96];

    memset(&d, 0, sizeof(d));
    got = sscanf(line, "%d %d %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
                 &maj, &min, d.name, d.v, d.v+1, d.v+2, d.v+3, d.v+4, d.v+5,
                 d.v+6, d.v+7, d.v+8, d.v+9, d.v+10);
    if (got < 14) continue;
    sprintf(path, "/sys/block/%s", d.name);
    if (partitions == 0 && access(path, F_OK)) continue;
    if (partitions == 0 && !d.v[0] && !d.v[4]) continue;
    list = xrealloc(list, (n+1)*sizeof(*list));
    list[n++] = d;
  }
  fclose(fp);
  *out = list;

  return n;
}

static void disk_table(void)
{
  struct disk *d;
  int n = read_disks(&d, 0), i;

  if (V.w) {
    printf("disk- -------------------reads------------------- -------------------writes------------------ ------IO-------\n");
    printf("          total    merged     sectors          ms     total    merged     sectors          ms     cur     sec\n");
  } else {
    printf("disk- ------------reads------------ ------------writes----------- -----IO------\n");
    printf("       total merged sectors      ms  total merged sectors      ms    cur    sec\n");
  }
  for (i = 0; i<n; i++) {
    if (V.w) printf("%-5s %9llu %9llu %11llu %11llu %9llu %9llu %11llu %11llu %7llu %7llu\n",
                    d[i].name, d[i].v[0], d[i].v[1], d[i].v[2], d[i].v[3],
                    d[i].v[4], d[i].v[5], d[i].v[6], d[i].v[7], d[i].v[8],
                    d[i].v[9]/1000);
    else printf("%-5s %6llu %6llu %7llu %7llu %6llu %6llu %7llu %7llu %6llu %6llu\n",
                d[i].name, d[i].v[0], d[i].v[1], d[i].v[2], d[i].v[3],
                d[i].v[4], d[i].v[5], d[i].v[6], d[i].v[7], d[i].v[8],
                d[i].v[9]/1000);
  }
  free(d);
}

static void disk_sum(void)
{
  struct disk *all, *d;
  int nall = read_disks(&all, 1), nd = read_disks(&d, 0), i;
  unsigned long long t[11] = {0};

  for (i = 0; i<nd; i++) {
    int k;

    for (k = 0; k<11; k++) t[k] += d[i].v[k];
  }
  printf("%13d disks\n%13d partitions\n", nd, nall-nd);
  printf("%13llu total reads\n%13llu merged reads\n", t[0], t[1]);
  printf("%13llu read sectors\n%13llu milli reading\n", t[2], t[3]);
  printf("%13llu writes\n%13llu merged writes\n", t[4], t[5]);
  printf("%13llu written sectors\n%13llu milli writing\n", t[6], t[7]);
  printf("%13llu inprogress IO\n%13llu milli spent IO\n", t[8], t[9]/1000);
  printf("%13llu milli weighted IO\n", t[10]/1000);
  free(d);
  free(all);
}

static void partition(char *dev, int delay, int count)
{
  struct disk *d;
  int n = read_disks(&d, 1), i, k;
  char *name = strrchr(dev, '/') ? strrchr(dev, '/')+1 : dev;

  for (i = 0; i<n; i++) if (!strcmp(d[i].name, name)) break;
  if (i == n) {
    fprintf(stderr, "vmstat: Disk/Partition %s not found\n", name);
    toys.exitval = 1;
    xexit();
  }
  free(d);
  printf("%-16sreads      read sectors      writes  requested writes\n", name);
  for (k = 0; k<count; k++) {
    if (k) sleep(delay);
    n = read_disks(&d, 1);
    for (i = 0; i<n; i++) if (!strcmp(d[i].name, name)) break;
    if (i == n) break;
    printf("%21llu%18llu%12llu%18llu\n", d[i].v[0], d[i].v[2], d[i].v[4],
           d[i].v[6]);
    free(d);
  }
}

static void slabs(void)
{
  FILE *fp = fopen("/proc/slabinfo", "r");
  char line[512], name[64];
  unsigned long active, num, size, per;

  if (!fp) {
    fprintf(stderr, "vmstat: Unable to create slabinfo structure: %s\n",
            strerror(errno));
    toys.exitval = 1;
    xexit();
  }
  printf("%-24s %6s %6s %6s %6s\n", "Cache", "Num", "Total", "Size", "Pages");
  while (fgets(line, sizeof(line), fp)) {
    if (sscanf(line, "%63s %lu %lu %lu %lu", name, &active, &num, &size,
               &per) == 5)
      printf("%-24s %6lu %6lu %6lu %6lu\n", name, active, num, size, per);
  }
  fclose(fp);
}

void vmstat_main(void)
{
  static struct option lopts[] = {
    {"active", 0, 0, 'a'}, {"forks", 0, 0, 'f'}, {"slabs", 0, 0, 'm'},
    {"one-header", 0, 0, 'n'}, {"stats", 0, 0, 's'}, {"disk", 0, 0, 'd'},
    {"disk-sum", 0, 0, 'D'}, {"partition", 1, 0, 'p'}, {"unit", 1, 0, 'S'},
    {"wide", 0, 0, 'w'}, {"timestamp", 0, 0, 't'}, {"no-first", 0, 0, 'y'},
    {"help", 0, 0, 'h'}, {"version", 0, 0, 'V'}, {0, 0, 0, 0}
  };
  int c, delay = 0, count = -1, i;
  struct snap prev, cur;

  V.unit = 1024;
  V.unitc = 'K';
  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "afmnsdDp:S:wtyhV", lopts, 0)) != -1) {
    switch (c) {
      case 'a': V.a = 1; break;
      case 'f': V.f = 1; break;
      case 'm': V.m = 1; break;
      case 'n': V.n = 1; break;
      case 's': V.s = 1; break;
      case 'd': V.d = 1; break;
      case 'D': V.D = 1; break;
      case 'p': V.p = optarg; break;
      case 'S':
        if (optarg[1] || !strchr("kKmM", *optarg)) {
          fprintf(stderr, "vmstat: -S requires k, K, m or M (default is KiB)\n");
          toys.exitval = 1;
          return;
        }
        V.unitc = *optarg;
        V.unit = *optarg == 'k' ? 1000 : *optarg == 'K' ? 1024 :
                 *optarg == 'm' ? 1000*1000 : 1024*1024;
        break;
      case 'w': V.w = 1; break;
      case 't': V.t = 1; break;
      case 'y': V.y = 1; break;
      case 'h': fputs(usage_text, stdout); return;
      case 'V': xputs("vmstat from curio"); return;
      default:
        fputs(usage_text, stderr);
        toys.exitval = 1;
        return;
    }
  }
  for (i = optind; i<toys.optc+1; i++) {
    char *e, *a = toys.argv[i];
    long v = strtol(a, &e, 10);

    if (*e || e == a) {
      fprintf(stderr, "vmstat: failed to parse argument: '%s'\n", a);
      toys.exitval = 1;
      return;
    }
    if (v < 1 && !(i == optind+1 && !v)) {
      fprintf(stderr, i == optind ? "vmstat: delay must be positive integer\n" :
              "vmstat: count must be positive integer\n");
      toys.exitval = 1;
      return;
    }
    if (i == optind) delay = v;
    else if (i == optind+1) count = v;
    else {
      fputs(usage_text, stderr);
      toys.exitval = 1;
      return;
    }
  }
  if (delay && count < 0) count = 0x7fffffff;
  if (!count) count = 1;
  if (!delay) count = 1;

  if (V.m) {
    slabs();
    return;
  }
  if (V.f) {
    struct snap s;

    take(&s);
    printf("%13llu forks\n", s.forks);
    return;
  }
  if (V.s) {
    stats();
    return;
  }
  if (V.D) {
    disk_sum();
    return;
  }
  if (V.p) {
    partition(V.p, delay, count);
    return;
  }
  if (V.d) {
    for (i = 0; i<count; i++) {
      if (i) sleep(delay);
      disk_table();
    }
    return;
  }

  take(&prev);
  header();
  for (i = 0; i<count; i++) {
    if (i || (V.y && delay)) {
      sleep(delay);
      take(&cur);
      sample(&prev, &cur, 0);
      prev = cur;
    } else {
      struct snap zero;

      memset(&zero, 0, sizeof(zero));
      sample(&zero, &prev, 1);
    }
  }
}
