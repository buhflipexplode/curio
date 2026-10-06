/* df.c - report free disk space.
 *
 * Copyright 2006 Rob Landley <rob@landley.net>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/df.html
 *
 * Phase 3: -T -B --total --output -l -x and GNU-style column widths and
 * messages, checked against the reference program's output.

USE_DF(NEWTOY(df, "(sync)(no-sync)(total)(output):;H(si)P(portability)k(kilobytes)h(human-readable)i(inodes)T(print-type)l(local)a(all)mB:(block-size)t*(type)x*(exclude-type)[-HPh]", TOYFLAG_BIN))

config DF
  bool "df"
  default y
  help
    usage: df [-aHhiklPT] [-B SIZE] [-t TYPE] [-x TYPE] [--total] [--output[=FIELDS]] [FILE...]

    The "disk free" command shows total/used/available disk space for
    each filesystem listed on the command line, or all currently mounted
    filesystems.

    -a	Show all (including /proc and friends)
    -B	Block size: a number with an optional K M G T P E Z Y suffix (1024
        based; add B for 1000 based, as in kB MB)
    -H	Human readable (k=1000)
    -h	Human readable (K=1024)
    -i	Show inodes instead of blocks
    -k	Sets units back to 1024 bytes (the default); -m 1M blocks
    -l	Only local filesystems
    -P	The SUSv3 "Pedantic" option (Capacity instead of Use%)
    -T	Show the filesystem type
    -t TYPE	Display only filesystems of this type
    -x TYPE	Do not display filesystems of this type
    --total	Add a line with the sums
    --output[=FIELDS]	Choose columns from source fstype itotal iused iavail
        ipcent size used avail pcent file target
*/

#define FOR_df
#include "toys.h"

GLOBALS(
  struct arg_list *x, *t;
  char *B, *output;

  long long unit;
  int nrows, cap, human, bsuffix;
  struct row {
    char *src, *type, *file, *target;
    unsigned long long itotal, iused, iavail, size, used, avail;
    int ipc, pc, nostat;
  } *rows;
)

#define FLD_SOURCE 0
#define FLD_FSTYPE 1
#define FLD_ITOTAL 2
#define FLD_IUSED 3
#define FLD_IAVAIL 4
#define FLD_IPCENT 5
#define FLD_SIZE 6
#define FLD_USED 7
#define FLD_AVAIL 8
#define FLD_PCENT 9
#define FLD_FILE 10
#define FLD_TARGET 11

static char *field_names[] = {"source", "fstype", "itotal", "iused", "iavail",
  "ipcent", "size", "used", "avail", "pcent", "file", "target"};

// GNU style size scaling: tenths of a unit, rounded up
static int df_human(char *s, unsigned long long n, int si)
{
  unsigned long long base = si ? 1000 : 1024, d = base;
  char *units = si ? "kMGTPEZY" : "KMGTPEZY";
  int u;

  if (n < base) return sprintf(s, "%llu", n);
  for (u = 0; u<7; u++, d *= base) {
    unsigned long long whole = n/d, rem = n%d, tenths;

    tenths = whole*10+(rem*10+d-1)/d;
    if (tenths < 100) return sprintf(s, "%llu.%llu%c", tenths/10, tenths%10,
                                     units[u]);
    if ((tenths+9)/10 < base) return sprintf(s, "%llu%c", (tenths+9)/10, units[u]);
  }

  return sprintf(s, "%llu%c", n/(d/base), units[6]);
}

// Parse -B SIZE into bytes
static long long parse_block(char *arg)
{
  char *end;
  unsigned long long n;
  int i, base = 1024;
  char *suffixes = "KMGTPEZY";

  n = strtoull(arg, &end, 10);
  if (end == arg) {
    if (!*arg || !strchr(suffixes, toupper(*arg))) {
      error_msg("invalid -B argument '%s'", arg);
      xexit();
    }
    n = 1;
  }
  if (*end) {
    char *p = strchr(suffixes, toupper(*end));

    if (!p) {
      error_msg("invalid suffix in -B argument '%s'", arg);
      xexit();
    }
    if (!strcmp(end+1, "B") || !strcmp(end+1, "iB")) {
      if (end[1] == 'B') base = 1000;
    } else if (end[1]) {
      error_msg("invalid suffix in -B argument '%s'", arg);
      xexit();
    }
    for (i = 0; i<=p-suffixes; i++) n *= base;
  }
  if (!n) {
    error_msg("invalid -B argument '%s'", arg);
    xexit();
  }

  return n;
}

static char *unit_name(long long unit)
{
  static char buf[32];
  char *k = "KMGTPEZY", *k1000 = "kMGTPEZY";
  int i;

  for (i = 5; i>=0; i--) {
    unsigned long long p = 1, q = 1;
    int j;

    for (j = 0; j<=i; j++) {
      p *= 1024;
      q *= 1000;
    }
    if (!(unit%p)) {
      if (unit == p) sprintf(buf, "1%c", k[i]);
      else sprintf(buf, "%lld%c", unit/(long long)p, k[i]);
      return buf;
    }
    if (!(unit%q)) {
      if (unit == q) sprintf(buf, "1%cB", k1000[i]);
      else sprintf(buf, "%lld%cB", unit/(long long)q, k1000[i]);
      return buf;
    }
  }
  sprintf(buf, "%lldB", unit);

  return buf;
}

static int is_remote(struct mtab_list *mt)
{
  char *t = mt->type, *d = mt->device;

  if (strchr(d, ':') && *d != '/') return 1;
  if (d[0] == '/' && d[1] == '/') return 1;
  if (!strcmp(t, "nfs") || !strcmp(t, "nfs4") || !strcmp(t, "cifs") ||
      !strcmp(t, "smbfs") || !strcmp(t, "smb3") || !strcmp(t, "afs") ||
      !strcmp(t, "coda") || !strcmp(t, "ncpfs") || !strcmp(t, "9p") ||
      !strcmp(t, "ceph") || !strncmp(t, "fuse.sshfs", 10)) return 1;

  return 0;
}

static void add_row(struct mtab_list *mt, char *file)
{
  struct row *r;
  unsigned long long frsize = maxof(mt->statvfs.f_frsize, 1), used, avail;

  if (TT.nrows == TT.cap)
    TT.rows = xrealloc(TT.rows, (TT.cap = TT.cap ? TT.cap*2 : 32)*sizeof(*r));
  r = TT.rows+TT.nrows++;
  memset(r, 0, sizeof(*r));
  r->src = *mt->device == '/' ? xabspath(mt->device, 0) : 0;
  if (!r->src) r->src = xstrdup(mt->device);
  r->type = xstrdup(mt->type);
  r->file = xstrdup(file ? : "-");
  r->target = xstrdup(mt->dir);
  if (!mt->stat.st_dev) {
    r->nostat = 1;
    return;
  }
  r->itotal = mt->statvfs.f_files;
  r->iavail = mt->statvfs.f_ffree;
  r->iused = mt->statvfs.f_files-mt->statvfs.f_ffree;
  r->size = mt->statvfs.f_blocks*frsize;
  used = (mt->statvfs.f_blocks-mt->statvfs.f_bfree)*frsize;
  avail = mt->statvfs.f_bavail*frsize;
  r->used = used;
  r->avail = avail;
}

// percentage rounded up, -1 when not computable
static int percent(unsigned long long part, unsigned long long whole)
{
  if (!whole) return -1;

  return (part*100+whole-1)/whole > 100 ? 100 : (part*100+whole-1)/whole;
}

static void finish_row(struct row *r)
{
  r->pc = percent(r->used, r->used+r->avail);
  r->ipc = percent(r->iused, r->itotal);
}

static char *cell(struct row *r, int field, char *buf)
{
  unsigned long long v = 0;
  int si = FLAG(H);

  switch (field) {
    case FLD_SOURCE: return r->src;
    case FLD_FSTYPE: return r->type;
    case FLD_FILE: return r->file;
    case FLD_TARGET: return r->target;
    case FLD_IPCENT: case FLD_PCENT: {
      int pc = field == FLD_PCENT ? r->pc : r->ipc;

      if (pc < 0 || r->nostat) strcpy(buf, "-");
      else sprintf(buf, "%d%%", pc);
      return buf;
    }
    case FLD_ITOTAL: v = r->itotal; break;
    case FLD_IUSED: v = r->iused; break;
    case FLD_IAVAIL: v = r->iavail; break;
    case FLD_SIZE: v = r->size; break;
    case FLD_USED: v = r->used; break;
    case FLD_AVAIL: v = r->avail; break;
  }
  if (r->nostat) return "-";
  if (field >= FLD_SIZE && field <= FLD_AVAIL) {
    if (TT.human) df_human(buf, v, si);
    else {
      sprintf(buf, "%llu", (v+TT.unit-1)/TT.unit);
      if (TT.bsuffix) strcat(buf, unit_name(TT.unit)+1);
    }
  } else if (TT.human && field >= FLD_ITOTAL && field <= FLD_IAVAIL)
    df_human(buf, v, si);
  else sprintf(buf, "%llu", v);

  return buf;
}

static char *title(int field, int outmode)
{
  static char buf[64];

  switch (field) {
    case FLD_SOURCE: return "Filesystem";
    case FLD_FSTYPE: return "Type";
    case FLD_ITOTAL: return "Inodes";
    case FLD_IUSED: return "IUsed";
    case FLD_IAVAIL: return "IFree";
    case FLD_IPCENT: return "IUse%";
    case FLD_SIZE:
      if (TT.human) return "Size";
      if (FLAG(P) && !TT.B) return getenv("POSIXLY_CORRECT") ? "512-blocks" : "1024-blocks";
      sprintf(buf, "%s-blocks", unit_name(TT.unit));
      return buf;
    case FLD_USED: return "Used";
    case FLD_AVAIL: return outmode || TT.human ? "Avail" : "Available";
    case FLD_PCENT: return FLAG(P) && !outmode ? "Capacity" : "Use%";
    case FLD_FILE: return "File";
  }

  return "Mounted on";
}

static void print_table(int *fields, int nf, int outmode)
{
  int i, f, w[16];
  char buf[64];

  for (f = 0; f<nf; f++) {
    w[f] = strlen(title(fields[f], outmode));
    if (fields[f] == FLD_SOURCE) w[f] = maxof(w[f], 14);
    if (fields[f] >= FLD_SIZE && fields[f] <= FLD_AVAIL) w[f] = maxof(w[f], 5);
    for (i = 0; i<TT.nrows; i++)
      w[f] = maxof(w[f], strlen(cell(TT.rows+i, fields[f], buf)));
  }
  for (f = 0; f<nf; f++) {
    int left = fields[f] <= FLD_FSTYPE || fields[f] >= FLD_FILE;

    if (f) putchar(' ');
    if (f == nf-1 && left) printf("%s", title(fields[f], outmode));
    else printf("%*s", left ? -w[f] : w[f], title(fields[f], outmode));
  }
  xputc('\n');
  for (i = 0; i<TT.nrows; i++) {
    for (f = 0; f<nf; f++) {
      int left = fields[f] <= FLD_FSTYPE || fields[f] >= FLD_FILE;
      char *c = cell(TT.rows+i, fields[f], buf);

      if (f) putchar(' ');
      if (f == nf-1 && left) printf("%s", c);
      else printf("%*s", left ? -w[f] : w[f], c);
    }
    xputc('\n');
  }
}

static int in_list(struct arg_list *al, char *type)
{
  for (; al; al = al->next) if (!strcmp(al->arg, type)) return 1;

  return 0;
}

static void consider(struct mtab_list *mt, char *file)
{
  if (!mt) return;
  // If we don't have -a, skip overmounted and synthetic filesystems.
  if (!file && !FLAG(a) && (!mt->stat.st_dev || !mt->statvfs.f_blocks)) return;
  if (!file && !mt->stat.st_dev && !FLAG(a)) return;
  if (TT.t && !in_list(TT.t, mt->type)) return;
  if (TT.x && in_list(TT.x, mt->type)) return;
  if (FLAG(l) && is_remote(mt)) return;
  add_row(mt, file);
}

void df_main(void)
{
  struct mtab_list *mt, *mtstart, *mtend, *mt2, *mt3;
  char **next;
  int fields[16], nf = 0, outmode = 0, i, shown_args = 0;
  struct arg_list *al;

  // -t and -x with the same type is an error
  for (al = TT.t; al; al = al->next)
    if (in_list(TT.x, al->arg)) {
      error_msg("file system type '%s' both selected and excluded", al->arg);
      toys.exitval = 1;
      return;
    }

  // unit
  TT.human = FLAG(H)||FLAG(h);
  if (TT.B) {
    TT.unit = parse_block(TT.B);
    TT.bsuffix = !isdigit(*TT.B);
  }
  else TT.unit = getenv("POSIXLY_CORRECT") && !FLAG(k) && !FLAG(P) ? 512 : 1024;
  if (FLAG(k)) TT.unit = 1024;
  if (FLAG(m)) TT.unit = 1024*1024;
  if (FLAG(P) && !TT.B && !FLAG(k)) TT.unit = getenv("POSIXLY_CORRECT") ? 512 : 1024;
  if (TT.B && FLAG(P)) TT.unit = parse_block(TT.B);

  // columns
  if (TT.output && *TT.output) {
    char *copy = xstrdup(TT.output), *tok, *save = 0;

    outmode = 1;
    for (tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(0, ",", &save)) {
      for (i = 0; i<12; i++) if (!strcmp(tok, field_names[i])) break;
      if (i == 12) {
        error_msg("option --output: field '%s' unknown\nTry 'df --help' for more information.", tok);
        toys.exitval = 1;
        return;
      }
      {
        int j;

        for (j = 0; j<nf; j++) if (fields[j] == i) {
          error_msg("option --output: field '%s' used more than once\nTry 'df --help' for more information.", tok);
          toys.exitval = 1;
          return;
        }
      }
      fields[nf++] = i;
    }
  } else if (FLAG(output)) {
    outmode = 1;
    for (i = 0; i<12; i++) fields[nf++] = i;
  } else {
    fields[nf++] = FLD_SOURCE;
    if (FLAG(T)) fields[nf++] = FLD_FSTYPE;
    if (FLAG(i)) {
      fields[nf++] = FLD_ITOTAL;
      fields[nf++] = FLD_IUSED;
      fields[nf++] = FLD_IAVAIL;
      fields[nf++] = FLD_IPCENT;
    } else {
      fields[nf++] = FLD_SIZE;
      fields[nf++] = FLD_USED;
      fields[nf++] = FLD_AVAIL;
      fields[nf++] = FLD_PCENT;
    }
    fields[nf++] = FLD_TARGET;
  }

  if (!(mtstart = xgetmountlist(0))) return;
  mtend = dlist_terminate(mtstart);

  // If we have a list of filesystems on the command line, loop through them.
  if (*toys.optargs) {
    for (next = toys.optargs; *next; next++) {
      struct stat st;

      // Stat it (complain if we can't).
      if (stat(*next, &st)) {
        error_msg("%s: %s", *next, strerror(errno));
        toys.exitval = 1;
        continue;
      }
      // Find and display this filesystem.  Use _last_ hit in case of
      // overmounts (which is first hit in the reversed list).
      for (mt = mtend, mt2 = 0; mt; mt = mt->prev) {
        if (!mt2 && st.st_dev == mt->stat.st_dev) mt2 = mt;
        if (st.st_rdev && (st.st_rdev == mt->stat.st_dev)) break;
      }
      mt = mt ? : mt2;
      if (mt && !st.st_rdev) {
        // several mounts of one device: the one the file is below
        char *path = xabspath(*next, 0);
        struct mtab_list *best = 0;
        size_t bl = 0;

        for (mt2 = mtend; path && mt2; mt2 = mt2->prev) {
          size_t l = strlen(mt2->dir);

          if (mt2->stat.st_dev != st.st_dev) continue;
          if (strncmp(path, mt2->dir, l)) continue;
          if (path[l] && l > 1 && path[l] != '/') continue;
          if (l >= bl) {
            best = mt2;
            bl = l;
          }
        }
        if (best) mt = best;
        free(path);
      }
      if (mt) {
        int before = TT.nrows;

        consider(mt, *next);
        if (TT.nrows > before) shown_args++;
      }
    }
    if (!shown_args && !toys.exitval) {
      error_msg("no file systems processed");
      toys.exitval = 1;
    }
  } else {
    // Loop through mount list to filter out overmounts.
    for (mt = mtend; !FLAG(a) && mt; mt = mt->prev) {
      for (mt3 = mt, mt2 = mt->prev; mt2; mt2 = mt2->prev) {
        if (mt->stat.st_dev == mt2->stat.st_dev) {
          // For --bind mounts, show the one with the shortest mount point
          if (!strcmp(mt->device, mt2->device)) {
            if (strlen(mt3->dir) >= strlen(mt2->dir)) {
              mt3->stat.st_dev = 0;
              mt3 = mt2;
            } else mt2->stat.st_dev = 0;
          } else mt2->stat.st_dev = 0;
        }
      }
    }
    // (in filesystem creation order)
    for (mt = mtstart; mt; mt = mt->next) consider(mt, 0);
    if (!TT.nrows && (TT.t || TT.x)) {
      error_msg("no file systems processed");
      toys.exitval = 1;
    }
  }

  for (i = 0; i<TT.nrows; i++) finish_row(TT.rows+i);

  if (FLAG(total) && TT.nrows) {
    struct row t, *r;

    memset(&t, 0, sizeof(t));
    t.src = "total";
    t.type = "-";
    t.file = "-";
    t.target = "-";
    for (i = 0; i<TT.nrows; i++) {
      r = TT.rows+i;
      t.itotal += r->itotal;
      t.iused += r->iused;
      t.iavail += r->iavail;
      t.size += r->size;
      t.used += r->used;
      t.avail += r->avail;
    }
    finish_row(&t);
    TT.rows = xrealloc(TT.rows, (TT.nrows+1)*sizeof(*r));
    TT.rows[TT.nrows++] = t;
  }

  if (TT.nrows) print_table(fields, nf, outmode);

  if (CFG_TOYBOX_FREE) llist_traverse(mtstart, free);
}
