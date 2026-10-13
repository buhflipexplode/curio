/* lsblk.c - list block devices
 *
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 * SPDX-License-Identifier: 0BSD

USE_LSBLK(NEWTOY(lsblk, "o(output):f(fs)p(paths)n(noheadings)r(raw)b(bytes)d(nodeps)i(ascii)a(all)", TOYFLAG_BIN))

config LSBLK
  bool "lsblk"
  default y
  help
    usage: lsblk [-abfdi npr] [-o COLUMNS] [DEVICE...]

    List block devices and their partitions in a tree view.

    -a	Include empty devices
    -b	Print sizes in bytes
    -d	Do not print child partitions
    -f	Show filesystem info (FSTYPE, LABEL, UUID, FSAVAIL, FSUSE%, MOUNTPOINTS)
    -i	Use ASCII characters for tree formatting
    -n	Do not print header line
    -o	Comma-separated output columns (NAME,KNAME,PATH,MAJ:MIN,RM,SIZE,RO,TYPE,FSTYPE,LABEL,UUID,FSAVAIL,FSUSE%,MOUNTPOINT,MOUNTPOINTS,PARTUUID,PARTLABEL,MODEL)
    -p	Print full /dev/ device paths
    -r	Use raw whitespace-separated output without tree characters
*/

#define FOR_lsblk
#include "toys.h"
#include <sys/statvfs.h>
#include <sys/sysmacros.h>

GLOBALS(
  char *o;
)

struct lsblk_mnt {
  char *dev;
  char *target;
  unsigned maj, min;
};

struct lsblk_row {
  char *kname;
  char *path;
  char *majmin;
  char *rm;
  char *size;
  char *ro;
  char *type;
  char *fstype;
  char *label;
  char *uuid;
  char *fsavail;
  char *fsuse;
  char *mountpoint;
  char *partuuid;
  char *partlabel;
  char *model;
  int is_child;
  int is_last;
};

static struct lsblk_mnt *g_mnts;
static int g_nmnts;
static struct lsblk_row *g_rows;
static int g_nrows;
static int g_caprows;

static void unescape_octal(char *dst, const char *src, size_t dsz)
{
  size_t o = 0;

  while (*src && o + 1 < dsz) {
    if (src[0] == '\\' && src[1] >= '0' && src[1] <= '7' &&
        src[2] >= '0' && src[2] <= '7' && src[3] >= '0' && src[3] <= '7') {
      dst[o++] = (char)(((src[1]-'0')<<6) | ((src[2]-'0')<<3) | (src[3]-'0'));
      src += 4;
    } else dst[o++] = *src++;
  }
  dst[o] = 0;
}

static void add_mnt(const char *dev, const char *tgt, unsigned maj, unsigned min)
{
  g_mnts = xrealloc(g_mnts, (g_nmnts + 1) * sizeof(*g_mnts));
  g_mnts[g_nmnts].dev = xstrdup(dev ? dev : "");
  g_mnts[g_nmnts].target = xstrdup(tgt ? tgt : "");
  g_mnts[g_nmnts].maj = maj;
  g_mnts[g_nmnts].min = min;
  g_nmnts++;
}

static void load_mounts(void)
{
  FILE *fp;
  char line[2048];

  if ((fp = fopen("/proc/self/mountinfo", "r"))) {
    while (fgets(line, sizeof(line), fp)) {
      unsigned id, pid, maj, min;
      char mroot[512], mpt[512], opts[512], *sep, *p;
      char un_mpt[512], fstype[128], src[512], un_src[512];

      if (sscanf(line, "%u %u %u:%u %511s %511s %511s",
                 &id, &pid, &maj, &min, mroot, mpt, opts) != 7) continue;
      if (!(sep = strstr(line, " - "))) continue;
      p = sep + 3;
      if (sscanf(p, "%127s %511s", fstype, src) != 2) continue;
      unescape_octal(un_mpt, mpt, sizeof(un_mpt));
      unescape_octal(un_src, src, sizeof(un_src));
      if (!strncmp(un_src, "/dev/", 5)) {
        struct stat st;
        unsigned smaj = maj, smin = min;
        if (!stat(un_src, &st) && S_ISBLK(st.st_mode)) {
          smaj = major(st.st_rdev);
          smin = minor(st.st_rdev);
        }
        add_mnt(un_src, un_mpt, smaj, smin);
      }
    }
    fclose(fp);
  }
  if ((fp = fopen("/proc/swaps", "r"))) {
    int first = 1;
    while (fgets(line, sizeof(line), fp)) {
      char dev[512], type[64];
      if (first) { first = 0; continue; }
      if (sscanf(line, "%511s %63s", dev, type) == 2 && !strncmp(dev, "/dev/", 5)) {
        struct stat st;
        unsigned smaj = 0, smin = 0;
        if (!stat(dev, &st) && S_ISBLK(st.st_mode)) {
          smaj = major(st.st_rdev);
          smin = minor(st.st_rdev);
        }
        add_mnt(dev, "[SWAP]", smaj, smin);
      }
    }
    fclose(fp);
  }
}

static char *read_sysfs_str(const char *dir, const char *file)
{
  char path[512], buf[256];
  int fd;
  ssize_t n;

  snprintf(path, sizeof(path), "%s/%s", dir, file);
  if ((fd = open(path, O_RDONLY)) < 0) return xstrdup("");
  n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n <= 0) return xstrdup("");
  buf[n] = 0;
  while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r' || buf[n-1] == ' '))
    buf[--n] = 0;
  return xstrdup(buf);
}

static unsigned long long read_sysfs_ull(const char *dir, const char *file)
{
  char *s = read_sysfs_str(dir, file);
  unsigned long long v = *s ? strtoull(s, NULL, 10) : 0;
  free(s);
  return v;
}

static char *fmt_bytes(unsigned long long bytes)
{
  static const char *units = "BKMGTPE";
  char buf[64];
  int u = 0;
  double v = (double)bytes;

  if (FLAG(b)) {
    snprintf(buf, sizeof(buf), "%llu", bytes);
    return xstrdup(buf);
  }
  while (v >= 1024.0 && units[u + 1]) {
    v /= 1024.0;
    u++;
  }
  if (u == 0) snprintf(buf, sizeof(buf), "%lluB", bytes);
  else if (v >= 100.0 || (v - (long long)v) < 0.05)
    snprintf(buf, sizeof(buf), "%.0f%c", v, units[u]);
  else snprintf(buf, sizeof(buf), "%.1f%c", v, units[u]);
  return xstrdup(buf);
}

static void probe_blkid(struct lsblk_row *r)
{
  char *out, *line, *save = NULL;

  if (access(r->path, R_OK)) return;
  fflush(stdout);
  out = xrunread((char *[]){"blkid", "-o", "export", r->path, 0}, 0);
  if (!out) return;
  for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    char *val = NULL;
    if (!strncmp(line, "TYPE=", 5)) val = line + 5;
    else if (!strncmp(line, "LABEL=", 6)) val = line + 6;
    else if (!strncmp(line, "UUID=", 5)) val = line + 5;
    if (!val) continue;
    size_t vl = strlen(val);
    if (vl >= 2 && val[0] == '"' && val[vl - 1] == '"') {
      val[vl - 1] = 0;
      val++;
    }
    if (line[0] == 'T') { free(r->fstype); r->fstype = xstrdup(val); }
    else if (line[0] == 'L') { free(r->label); r->label = xstrdup(val); }
    else if (line[0] == 'U') { free(r->uuid); r->uuid = xstrdup(val); }
  }
  free(out);
}

static void read_uevent_part(const char *sysdir, struct lsblk_row *r)
{
  char path[512], line[512];
  FILE *fp;

  snprintf(path, sizeof(path), "%s/uevent", sysdir);
  if (!(fp = fopen(path, "r"))) return;
  while (fgets(line, sizeof(line), fp)) {
    size_t l = strlen(line);
    while (l > 0 && (line[l-1] == '\n' || line[l-1] == '\r')) line[--l] = 0;
    if (!strncmp(line, "PARTNAME=", 9)) {
      free(r->partlabel);
      r->partlabel = xstrdup(line + 9);
    } else if (!strncmp(line, "PARTUUID=", 9)) {
      free(r->partuuid);
      r->partuuid = xstrdup(line + 9);
    }
  }
  fclose(fp);
}

static int cmp_strptr(const void *a, const void *b)
{
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void add_block_row(const char *kname, const char *sysdir, const char *type,
                          int is_child, int is_last, int need_blkid)
{
  struct lsblk_row *r;
  unsigned long long sectors;
  unsigned maj = 0, min = 0;
  int i;

  if (g_nrows == g_caprows) {
    g_caprows = g_caprows ? g_caprows * 2 : 32;
    g_rows = xrealloc(g_rows, g_caprows * sizeof(*g_rows));
  }
  r = &g_rows[g_nrows++];
  memset(r, 0, sizeof(*r));

  r->kname = xstrdup(kname);
  r->path = xmprintf("/dev/%s", kname);
  r->majmin = read_sysfs_str(sysdir, "dev");
  sscanf(r->majmin, "%u:%u", &maj, &min);
  r->rm = read_sysfs_str(sysdir, "removable");
  if (!*r->rm) { free(r->rm); r->rm = xstrdup("0"); }
  r->ro = read_sysfs_str(sysdir, "ro");
  if (!*r->ro) { free(r->ro); r->ro = xstrdup("0"); }
  sectors = read_sysfs_ull(sysdir, "size");
  r->size = fmt_bytes(sectors * 512ULL);
  r->type = xstrdup(type);
  r->fstype = xstrdup("");
  r->label = xstrdup("");
  r->uuid = xstrdup("");
  r->fsavail = xstrdup("");
  r->fsuse = xstrdup("");
  r->mountpoint = xstrdup("");
  r->partuuid = xstrdup("");
  r->partlabel = xstrdup("");
  r->model = is_child ? xstrdup("") : read_sysfs_str(sysdir, "device/model");
  r->is_child = is_child;
  r->is_last = is_last;

  read_uevent_part(sysdir, r);

  // Match mountpoint(s) by maj:min or device path
  for (i = 0; i < g_nmnts; i++) {
    if ((maj && g_mnts[i].maj == maj && g_mnts[i].min == min) ||
        !strcmp(g_mnts[i].dev, r->path)) {
      if (!*r->mountpoint) {
        free(r->mountpoint);
        r->mountpoint = xstrdup(g_mnts[i].target);
        if (strcmp(g_mnts[i].target, "[SWAP]")) {
          struct statvfs sv;
          if (!statvfs(g_mnts[i].target, &sv) && sv.f_blocks > 0) {
            unsigned long long avail = (unsigned long long)sv.f_bavail * sv.f_frsize;
            unsigned long long total = (unsigned long long)sv.f_blocks * sv.f_frsize;
            unsigned long long used = (unsigned long long)(sv.f_blocks - sv.f_bfree) * sv.f_frsize;
            unsigned pct = total ? (unsigned)((used * 100ULL + total/2) / total) : 0;
            if (pct > 100) pct = 100;
            free(r->fsavail);
            r->fsavail = fmt_bytes(avail);
            free(r->fsuse);
            r->fsuse = xmprintf("%u%%", pct);
          }
        }
      } else {
        char *joined = xmprintf("%s,%s", r->mountpoint, g_mnts[i].target);
        free(r->mountpoint);
        r->mountpoint = joined;
      }
    }
  }

  if (need_blkid && sectors > 0) probe_blkid(r);
}

static const char *disk_type_for(const char *name, const char *sysdir)
{
  if (!strncmp(name, "loop", 4)) return "loop";
  if (!strncmp(name, "sr", 2)) return "rom";
  if (!strncmp(name, "dm-", 3)) return "dm";
  if (!strncmp(name, "md", 2)) return "raid";
  (void)sysdir;
  return "disk";
}

static void scan_disk(const char *name, int need_blkid)
{
  char sysdir[512], partchk[512];
  DIR *dp;
  struct dirent *de;
  char **parts = NULL;
  int nparts = 0, i;
  unsigned long long sz;

  snprintf(sysdir, sizeof(sysdir), "/sys/block/%s", name);
  if (access(sysdir, F_OK)) return;
  sz = read_sysfs_ull(sysdir, "size");
  if (!FLAG(a) && sz == 0 && (!strncmp(name, "loop", 4) || !strncmp(name, "ram", 3)))
    return;

  add_block_row(name, sysdir, disk_type_for(name, sysdir), 0, 1, need_blkid);
  if (FLAG(d)) return;

  if ((dp = opendir(sysdir))) {
    while ((de = readdir(dp))) {
      if (de->d_name[0] == '.') continue;
      snprintf(partchk, sizeof(partchk), "%s/%s/partition", sysdir, de->d_name);
      if (!access(partchk, F_OK)) {
        parts = xrealloc(parts, (nparts + 1) * sizeof(*parts));
        parts[nparts++] = xstrdup(de->d_name);
      }
    }
    closedir(dp);
  }
  if (nparts > 1) qsort(parts, nparts, sizeof(*parts), cmp_strptr);
  for (i = 0; i < nparts; i++) {
    char pdir[512];
    snprintf(pdir, sizeof(pdir), "%s/%s", sysdir, parts[i]);
    add_block_row(parts[i], pdir, "part", 1, i == nparts - 1, need_blkid);
    free(parts[i]);
  }
  free(parts);
}

static void scan_arg(const char *arg, int need_blkid)
{
  const char *base = strrchr(arg, '/');
  char sysdir[512];

  base = base ? base + 1 : arg;
  snprintf(sysdir, sizeof(sysdir), "/sys/block/%s", base);
  if (!access(sysdir, F_OK)) {
    scan_disk(base, need_blkid);
    return;
  }
  snprintf(sysdir, sizeof(sysdir), "/sys/class/block/%s", base);
  if (!access(sysdir, F_OK)) {
    char partchk[512];
    snprintf(partchk, sizeof(partchk), "%s/partition", sysdir);
    add_block_row(base, sysdir, access(partchk, F_OK) ? "disk" : "part",
                  0, 1, need_blkid);
    return;
  }
  error_exit("%s: not a block device", arg);
}

static char *row_col(const struct lsblk_row *r, const char *col)
{
  if (!strcasecmp(col, "NAME")) {
    const char *base = FLAG(p) ? r->path : r->kname;
    if (!r->is_child || FLAG(r)) return xstrdup(base);
    if (FLAG(i)) return xmprintf("%s%s", r->is_last ? "`-" : "|-", base);
    return xmprintf("%s%s", r->is_last ? "\xe2\x94\x94\xe2\x94\x80" : "\xe2\x94\x9c\xe2\x94\x80", base);
  }
  if (!strcasecmp(col, "KNAME")) return xstrdup(r->kname);
  if (!strcasecmp(col, "PATH")) return xstrdup(r->path);
  if (!strcasecmp(col, "MAJ:MIN")) return xstrdup(r->majmin);
  if (!strcasecmp(col, "RM")) return xstrdup(r->rm);
  if (!strcasecmp(col, "SIZE")) return xstrdup(r->size);
  if (!strcasecmp(col, "RO")) return xstrdup(r->ro);
  if (!strcasecmp(col, "TYPE")) return xstrdup(r->type);
  if (!strcasecmp(col, "FSTYPE")) return xstrdup(r->fstype);
  if (!strcasecmp(col, "LABEL")) return xstrdup(r->label);
  if (!strcasecmp(col, "UUID")) return xstrdup(r->uuid);
  if (!strcasecmp(col, "FSAVAIL")) return xstrdup(r->fsavail);
  if (!strcasecmp(col, "FSUSE%")) return xstrdup(r->fsuse);
  if (!strcasecmp(col, "MOUNTPOINT") || !strcasecmp(col, "MOUNTPOINTS"))
    return xstrdup(r->mountpoint);
  if (!strcasecmp(col, "PARTUUID")) return xstrdup(r->partuuid);
  if (!strcasecmp(col, "PARTLABEL")) return xstrdup(r->partlabel);
  if (!strcasecmp(col, "MODEL")) return xstrdup(r->model);
  return xstrdup("");
}

static int col_right_align(const char *col)
{
  return !strcasecmp(col, "SIZE") || !strcasecmp(col, "RM") ||
         !strcasecmp(col, "RO") || !strcasecmp(col, "FSAVAIL") ||
         !strcasecmp(col, "FSUSE%");
}

static size_t disp_width(const char *s)
{
  size_t w = 0;
  const unsigned char *p = (const unsigned char *)s;

  while (*p) {
    if ((*p & 0xc0) != 0x80) w++;
    p++;
  }
  return w;
}

void lsblk_main(void)
{
  char *cols[32], *spec, *tok, *save = NULL;
  int ncols = 0, need_blkid = 0, i, j;

  if (TT.o) spec = xstrdup(TT.o);
  else if (FLAG(f)) spec = xstrdup("NAME,FSTYPE,LABEL,UUID,FSAVAIL,FSUSE%,MOUNTPOINTS");
  else spec = xstrdup("NAME,MAJ:MIN,RM,SIZE,RO,TYPE,MOUNTPOINTS");

  for (tok = strtok_r(spec, ",", &save); tok && ncols < 32;
       tok = strtok_r(NULL, ",", &save)) {
    cols[ncols++] = tok;
    if (!strcasecmp(tok, "FSTYPE") || !strcasecmp(tok, "LABEL") ||
        !strcasecmp(tok, "UUID")) need_blkid = 1;
  }

  load_mounts();

  if (toys.optc > 0) {
    for (i = 0; i < toys.optc; i++) scan_arg(toys.optargs[i], need_blkid);
  } else {
    DIR *dp = opendir("/sys/block");
    struct dirent *de;
    char **devs = NULL;
    int ndevs = 0;

    if (!dp) perror_exit("opendir /sys/block");
    while ((de = readdir(dp))) {
      if (de->d_name[0] == '.') continue;
      if (!FLAG(a) && !strncmp(de->d_name, "ram", 3)) continue;
      devs = xrealloc(devs, (ndevs + 1) * sizeof(*devs));
      devs[ndevs++] = xstrdup(de->d_name);
    }
    closedir(dp);
    if (ndevs > 1) qsort(devs, ndevs, sizeof(*devs), cmp_strptr);
    for (i = 0; i < ndevs; i++) {
      scan_disk(devs[i], need_blkid);
      free(devs[i]);
    }
    free(devs);
  }

  if (FLAG(r)) {
    if (!FLAG(n)) {
      for (j = 0; j < ncols; j++)
        printf("%s%s", j ? " " : "", cols[j]);
      putchar('\n');
    }
    for (i = 0; i < g_nrows; i++) {
      for (j = 0; j < ncols; j++) {
        char *v = row_col(&g_rows[i], cols[j]);
        printf("%s%s", j ? " " : "", v);
        free(v);
      }
      putchar('\n');
    }
  } else {
    size_t widths[32];
    char **grid = xmalloc((size_t)g_nrows * ncols * sizeof(char *));

    for (j = 0; j < ncols; j++) widths[j] = strlen(cols[j]);
    for (i = 0; i < g_nrows; i++) {
      for (j = 0; j < ncols; j++) {
        char *v = row_col(&g_rows[i], cols[j]);
        size_t w = disp_width(v);
        grid[i * ncols + j] = v;
        if (w > widths[j]) widths[j] = w;
      }
    }
    if (!FLAG(n)) {
      for (j = 0; j < ncols; j++) {
        size_t pad = widths[j] - strlen(cols[j]);
        if (j) putchar(' ');
        if (j < ncols - 1 && col_right_align(cols[j])) {
          while (pad--) putchar(' ');
          fputs(cols[j], stdout);
        } else {
          fputs(cols[j], stdout);
          if (j < ncols - 1) while (pad--) putchar(' ');
        }
      }
      putchar('\n');
    }
    for (i = 0; i < g_nrows; i++) {
      for (j = 0; j < ncols; j++) {
        char *v = grid[i * ncols + j];
        size_t w = disp_width(v);
        size_t pad = widths[j] > w ? widths[j] - w : 0;
        if (j) putchar(' ');
        if (col_right_align(cols[j])) {
          while (pad--) putchar(' ');
          fputs(v, stdout);
        } else {
          fputs(v, stdout);
          if (j < ncols - 1) while (pad--) putchar(' ');
        }
        free(v);
      }
      putchar('\n');
    }
    free(grid);
  }
  free(spec);
}
