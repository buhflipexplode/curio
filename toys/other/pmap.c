/* pmap.c - Reports the memory map of a process or processes.
 *
 * Copyright 2013 Ranjan Kumar <ranjankumar.bth@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: the formats (default, -x, -X, -XX, -d, -q, -p, -A) follow the
 * procps-ng pmap(1) manual page and were checked against the reference
 * program's output, not its source.

USE_PMAP(NEWTOY(pmap, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config PMAP
  bool "pmap"
  default y
  help
    usage: pmap [-xXdqp] [-A LOW[,HIGH]] PID...

    Report the memory map of a process or processes.

    -x  Extended format (RSS and dirty pages)
    -X  Even more details from /proc/PID/smaps; -XX everything
    -d  Device format
    -q  No header or footer
    -p  Show full paths
    -A  Only mappings in the address range LOW,HIGH (hex)
*/

#define FOR_pmap
#include "toys.h"
#include <getopt.h>

static const char *usage_text =
"\n"
"Usage:\n"
" pmap [options] PID [PID ...]\n"
"\n"
"Options:\n"
" -x, --extended              show details\n"
" -X                          show even more details\n"
"            WARNING: format changes according to /proc/PID/smaps\n"
" -XX                         show everything the kernel provides\n"
" -c, --read-rc               read the default rc\n"
" -C, --read-rc-from=<file>   read the rc from file\n"
" -n, --create-rc             create new default rc\n"
" -N, --create-rc-to=<file>   create new rc to file\n"
"            NOTE: pid arguments are not allowed with -n, -N\n"
" -d, --device                show the device format\n"
" -q, --quiet                 do not display header and footer\n"
" -p, --show-path             show path in the mapping\n"
" -A, --range=<low>[,<high>]  limit results to the given range\n"
"\n"
" -h, --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see pmap(1).\n";

// one mapping from /proc/PID/smaps (or maps)
struct map {
  unsigned long long start, end, off, inode;
  unsigned dmaj, dmin;
  char perm[8], *path;
  int nkeys;
  long long *vals;
  char *flags;
};

static struct {
  int x, X, d, q, p, range;
  unsigned long long lo, hi;
} P;

static void usage(int rc)
{
  fputs(usage_text, rc ? stderr : stdout);
  toys.exitval = rc;
  xexit();
}

static char *display_name(struct map *m, int raw)
{
  char *name = m->path;

  if (raw) {
    if (!name || !*name) return "";
    if (*name == '[' || P.p) return name;
    return strrchr(name, '/') ? strrchr(name, '/')+1 : name;
  }
  if (!name || !*name || *name == '[') {
    if (name && (!strcmp(name, "[stack]") || !strncmp(name, "[stack:", 7)))
      return "  [ stack ]";
    return "  [ anon ]";
  }
  if (P.p) return name;
  if (strrchr(name, '/')) return strrchr(name, '/')+1;

  return name;
}

static int cmp_key(char **keys, int nk, char *key)
{
  int i;

  for (i = 0; i<nk; i++) if (!strcmp(keys[i], key)) return i;

  return -1;
}

static void run_pid(int pid)
{
  char path[64], *line = 0, *cmd;
  size_t cap = 0;
  FILE *fp;
  struct map *maps = 0;
  int nmaps = 0, i, k, nk = 0, smaps = P.x || P.X;
  char *keys[64];
  int fd, len;

  sprintf(path, "/proc/%d/cmdline", pid);
  if ((fd = open(path, O_RDONLY)) < 0) {
    toys.exitval = 42;
    return;
  }
  len = read(fd, toybuf, sizeof(toybuf)-1);
  close(fd);
  if (len > 0) {
    toybuf[len] = 0;
    for (i = 0; i<len-1; i++) if (!toybuf[i]) toybuf[i] = ' ';
    cmd = toybuf;
  } else {
    char *s, *e;

    sprintf(path, "/proc/%d/stat", pid);
    s = readfile(path, toybuf+2048, 2000);
    if (s && (s = strchr(s, '(')) && (e = strrchr(s, ')'))) {
      sprintf(toybuf, "[%.*s]", (int)(e-s-1), s+1);
    } else strcpy(toybuf, "");
    cmd = toybuf;
  }
  sprintf(path, "/proc/%d/%s", pid, smaps ? "smaps" : "maps");
  if (!(fp = fopen(path, "r"))) {
    toys.exitval = 42;
    return;
  }
  xprintf("%d:   %s\n", pid, cmd);
  (void)cmd;

  while (getline(&line, &cap, fp) > 0) {
    unsigned long long s, e, off, ino;
    unsigned maj, min;
    char perm[8];
    int pos = 0;

    if (sscanf(line, "%llx-%llx %7s %llx %x:%x %llu %n", &s, &e, perm, &off,
               &maj, &min, &ino, &pos) >= 7) {
      char *name = line+pos;
      int l = strlen(name);

      while (l && (name[l-1] == '\n' || name[l-1] == ' ')) name[--l] = 0;
      maps = xrealloc(maps, (nmaps+1)*sizeof(*maps));
      memset(maps+nmaps, 0, sizeof(*maps));
      maps[nmaps].start = s;
      maps[nmaps].end = e;
      maps[nmaps].off = off;
      maps[nmaps].inode = ino;
      maps[nmaps].dmaj = maj;
      maps[nmaps].dmin = min;
      strcpy(maps[nmaps].perm, perm);
      maps[nmaps].path = xstrdup(name);
      nmaps++;
    } else if (nmaps && smaps) {
      struct map *m = maps+nmaps-1;
      char *colon = strchr(line, ':');

      if (!colon) continue;
      *colon = 0;
      if (!strcmp(line, "VmFlags")) {
        char *f = colon+1;

        while (*f == ' ') f++;
        i = strlen(f);
        while (i && (f[i-1] == '\n' || f[i-1] == ' ')) f[--i] = 0;
        m->flags = xstrdup(f);
        continue;
      }
      k = cmp_key(keys, nk, line);
      if (k < 0 && nk < 64) {
        keys[nk] = xstrdup(line);
        k = nk++;
      }
      if (k < 0) continue;
      if (m->nkeys <= k) {
        m->vals = xrealloc(m->vals, (k+1)*sizeof(long long));
        for (i = m->nkeys; i<=k; i++) m->vals[i] = 0;
        m->nkeys = k+1;
      }
      m->vals[k] = strtoll(colon+1, 0, 10);
    }
  }
  fclose(fp);
  free(line);

  // totals used by several formats
  {
    long long total = 0, rss = 0, dirty = 0, writeable = 0, shared = 0;
    int krss = cmp_key(keys, nk, "Rss"), kpd = cmp_key(keys, nk, "Private_Dirty"),
        ksd = cmp_key(keys, nk, "Shared_Dirty");
    int shown = 0;

#define VAL(m, k) ((k) >= 0 && (k) < (m)->nkeys ? (m)->vals[k] : 0)

    if (P.X) {
      // -X / -XX: the smaps columns, sized to their contents
      static char *skip[] = {"KernelPageSize", "MMUPageSize", "Shared_Clean",
        "Shared_Dirty", "Private_Clean", "Private_Dirty", "AnonHugePages"};
      int cols[64], nc = 0, w[64], widths[8], j;
      long long sums[64];
      int wad = 16, wperm = 4, woff = 8, wdev = P.q ? 5 : 6, wino = P.q ? 1 : 5,
          wflags = P.q ? 1 : 7;
      char buf[64];

      for (k = 0; k<nk; k++) {
        int skipit = 0;

        if (!P.X) break;
        for (j = 0; j<ARRAY_LEN(skip); j++)
          if (P.X == 1 && !strcmp(keys[k], skip[j])) skipit = 1;
        if (!skipit) cols[nc++] = k;
      }
      for (j = 0; j<nc; j++) {
        w[j] = P.q ? 1 : strlen(keys[cols[j]]);
        sums[j] = 0;
      }
      (void)widths;
      for (i = 0; i<nmaps; i++) {
        struct map *m = maps+i;

        if (P.range && (m->end <= P.lo || m->start > P.hi)) continue;
        sprintf(buf, "%llu", m->inode);
        if (strlen(buf) > wino) wino = strlen(buf);
        sprintf(buf, "%llx", m->off);
        if (strlen(buf) > woff) woff = strlen(buf);
        if (P.X == 2 && m->flags && strlen(m->flags) > wflags)
          wflags = strlen(m->flags);
        for (j = 0; j<nc; j++) {
          sprintf(buf, "%lld", VAL(m, cols[j]));
          if (strlen(buf) > w[j]) w[j] = strlen(buf);
          sums[j] += VAL(m, cols[j]);
        }
      }
      for (j = 0; j<nc && !P.q; j++) {
        sprintf(buf, "%lld", sums[j]);
        if (strlen(buf) > w[j]) w[j] = strlen(buf);
      }
      if (!P.q) {
        printf("%*s %-*s %*s %*s %*s", wad, "Address", wperm, "Perm", woff,
               "Offset", wdev, "Device", wino, "Inode");
        for (j = 0; j<nc; j++) printf(" %*s", w[j], keys[cols[j]]);
        if (P.X == 2) printf(" %*s", wflags, "VmFlags");
        printf(" Mapping\n");
      }
      for (i = 0; i<nmaps; i++) {
        struct map *m = maps+i;
        char perm[8], dev[16];

        if (P.range && (m->end <= P.lo || m->start > P.hi)) continue;
        snprintf(perm, sizeof(perm), "%s", m->perm);
        snprintf(dev, sizeof(dev), "%02x:%02x", m->dmaj, m->dmin);
        printf("%*llx %-*s %0*llx %*s %*llu", wad, m->start, wperm, perm, woff,
               m->off, wdev, dev, wino, m->inode);
        for (j = 0; j<nc; j++) printf(" %*lld", w[j], VAL(m, cols[j]));
        if (P.X == 2) printf(" %*s", wflags, m->flags ? m->flags : "");
        printf(" %s\n", display_name(m, 1));
      }
      if (!P.q) {
        int pad = wad+1+wperm+1+woff+1+wdev+1+wino+1;

        printf("%*s", pad, "");
        for (j = 0; j<nc; j++) {
          printf("%.*s ", w[j], "================================================");
        }
        if (P.X == 2) printf("\n");
        else printf("\n");
        printf("%*s", pad, "");
        for (j = 0; j<nc; j++) printf("%*lld ", w[j], sums[j]);
        printf("KB \n");
      }
      goto done;
    }

    if (!P.q && P.x) printf("Address           Kbytes     RSS   Dirty Mode  Mapping\n");
    if (!P.q && P.d) printf("Address           Kbytes Mode  Offset           Device    Mapping\n");
    for (i = 0; i<nmaps; i++) {
      struct map *m = maps+i;
      long long kb = (m->end-m->start)/1024;
      char mode[8];
      int inrange = !(P.range && (m->end <= P.lo || m->start > P.hi));

      if (smaps) {
        rss += VAL(m, krss);
        dirty += VAL(m, kpd)+VAL(m, ksd);
      }
      snprintf(mode, sizeof(mode), "%s", m->perm);
      if (mode[3] == 'p') mode[3] = '-';
      mode[4] = '-';
      mode[5] = 0;
      if (!inrange) continue;
      if (m->perm[3] == 'p' && m->perm[1] == 'w') writeable += kb;
      if (m->perm[3] == 's') shared += kb;
      total += kb;
      shown += kb;
      if (P.x) {
        printf("%016llx %7lld %7lld %7lld %s %s\n", m->start, kb, VAL(m, krss),
               VAL(m, kpd)+VAL(m, ksd), mode, display_name(m, 0));
      } else if (P.d) {
        printf("%016llx %7lld %s %016llx %03x:%05x %s\n", m->start, kb, mode,
               m->off, m->dmaj, m->dmin, display_name(m, 0));
      } else printf("%016llx %6lldK %s %s\n", m->start, kb, mode,
                    display_name(m, 0));
    }
    if (!P.q) {
      if (P.x) {
        printf("---------------- ------- ------- ------- \n");
        printf("total kB %15lld %7lld %7lld\n", (long long)shown, rss, dirty);
      } else if (P.d) {
        printf("mapped: %lldK    writeable/private: %lldK    shared: %lldK\n",
               total, writeable, shared);
      } else printf(" total %16lldK\n", (long long)shown);
    }
  }
done:
  for (i = 0; i<nmaps; i++) {
    free(maps[i].path);
    free(maps[i].vals);
    free(maps[i].flags);
  }
  free(maps);
  for (k = 0; k<nk; k++) free(keys[k]);
}

static unsigned long long parse_hex(char *s, int *bad)
{
  char *e;
  unsigned long long v;

  if (!*s) return 0;
  v = strtoull(s, &e, 16);
  if (*e || e == s) *bad = 1;

  return v;
}

void pmap_main(void)
{
  static struct option lopts[] = {
    {"extended", 0, 0, 'x'}, {"device", 0, 0, 'd'}, {"quiet", 0, 0, 'q'},
    {"show-path", 0, 0, 'p'}, {"range", 1, 0, 'A'}, {"read-rc", 0, 0, 'c'},
    {"read-rc-from", 1, 0, 'C'}, {"create-rc", 0, 0, 'n'},
    {"create-rc-to", 1, 0, 'N'}, {"help", 0, 0, 'h'},
    {"version", 0, 0, 'V'}, {0, 0, 0, 0}
  };
  int c, i, modes = 0, rc = 0;

  optind = 1;
  P.hi = ~0ULL;
  while ((c = getopt_long(toys.optc+1, toys.argv, "xXdqpA:cC:nN:hV", lopts, 0)) != -1) {
    switch (c) {
      case 'x': P.x = 1; modes++; break;
      case 'X': P.X++; if (P.X == 1) modes++; break;
      case 'd': P.d = 1; modes++; break;
      case 'q': P.q = 1; break;
      case 'p': P.p = 1; break;
      case 'A': {
        char *comma = strchr(optarg, ',');
        int bad = 0;
        char *lo = xstrdup(optarg), *hi = 0;

        if (comma) {
          lo[comma-optarg] = 0;
          hi = lo+(comma-optarg)+1;
          if (strchr(hi, ',')) bad = 1;
        }
        P.lo = parse_hex(lo, &bad);
        P.hi = hi && *hi ? parse_hex(hi, &bad) : ~0ULL;
        if (bad) {
          fprintf(stderr, "%s: failed to parse argument: '%s'\n",
                  toys.which->name, optarg);
          toys.exitval = 1;
          return;
        }
        P.range = 1;
        break;
      }
      case 'c': case 'C': case 'n': case 'N': modes++; rc = c; break;
      case 'h': usage(0); break;
      case 'V': xputs("pmap from curio"); return;
      default: usage(1);
    }
  }
  if (P.X > 2) P.X = 2;
  if (modes > 1) {
    fprintf(stderr, "%s: options -c, -C, -d, -n, -N, -x, -X are mutually exclusive\n",
            toys.which->name);
    toys.exitval = 1;
    return;
  }
  if (rc) {
    fprintf(stderr, "%s: couldn't read ~/.pmaprc\n", toys.which->name);
    toys.exitval = 1;
    return;
  }
  if (optind >= toys.optc+1) usage(1);
  for (i = optind; i<toys.optc+1; i++) {
    char *e;
    long pid = strtol(toys.argv[i], &e, 10);

    if (*e || e == toys.argv[i] || pid < 1) usage(1);
  }
  for (i = optind; i<toys.optc+1; i++) run_pid(atoi(toys.argv[i]));
}
