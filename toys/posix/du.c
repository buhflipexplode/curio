/* du.c - disk usage program.
 *
 * Copyright 2012 Ashwini Kumar <ak.ashwini@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/du.html
 *
 * Phase 3: rewritten with the GNU options (-B -S -t -0 --apparent-size --si
 * --exclude --time --files0-from --inodes ...), checked against the
 * reference program's output.

USE_DU(NEWTOY(du, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config DU
  bool "du"
  default y
  help
    usage: du [-0abcHhKkLlmSsx] [-B SIZE] [-d N] [-t SIZE] [-X FILE] [FILE...]
           du [OPTION]... --files0-from=FILE

    Show disk usage, space consumed by files and directories.

    Size in:
    -b	Apparent bytes (like --apparent-size -B1)
    -B	Block size SIZE (a number with an optional K M G ... suffix)
    -h	Human readable (e.g., 1K 243M 2G); --si uses powers of 1000
    -k	1024 byte blocks (default)
    -K	512 byte blocks (posix)
    -m	Megabytes
    --apparent-size	Sizes of the contents, not the space used
    --inodes	Count inodes instead of sizes

    What to show:
    -0	End lines with NUL
    -a	All files, not just directories
    -c	Cumulative total
    -d N	Only depth < N (--max-depth)
    -H	Follow symlinks on cmdline
    -L	Follow all symlinks
    -l	Disable hardlink filter
    -S	Directory sizes without their subdirectories
    -s	Only total size of each argument
    -t SIZE	Only entries at least SIZE (at most -SIZE if negative)
    -x	Don't leave this filesystem
    --exclude=PATTERN, -X FILE	Skip files matching a pattern (or listed in FILE)
    --files0-from=FILE	Take NUL separated names from FILE (- is stdin)
    --time[=WORD]	Also show the latest time (mtime atime ctime)
    --time-style=STYLE	full-iso long-iso iso or +FORMAT
*/

#define FOR_du
#include "toys.h"
#include <getopt.h>
#include <fnmatch.h>

static struct {
  int a, b, c, h, k, K, m, s, S, x, nul, l, L, H, si, apparent, inodes;
  long long unit, thresh;
  int havethresh, maxdepth, bsuffix, showtime;
  char *time_word, *time_style;
  struct arg_list *exclude;
  dev_t topdev;
  int err;
  long long total;
  struct timespec newest;
  struct seen { struct seen *next; dev_t dev; ino_t ino; } *seen;
} D;

static const char *usage_text =
"Usage: du [OPTION]... [FILE]...\n"
"  or:  du [OPTION]... --files0-from=F\n";

static void try_help(void)
{
  fprintf(stderr, "Try 'du --help' for more information.\n");
  toys.exitval = 1;
  xexit();
}

// GNU style human sizes: tenths of a unit, rounded up
static int du_human(char *s, unsigned long long n, int si)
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

// -B and -t sizes: number with optional K M G... suffix (B: powers of 1000)
static long long parse_size(char *arg, char *what, int *suffix)
{
  char *end, *suffixes = "KMGTPEZY";
  unsigned long long n;
  int base = 1024, i;

  n = strtoull(arg, &end, 10);
  if (end == arg) {
    if (!*arg || !strchr(suffixes, toupper(*arg))) {
      fprintf(stderr, "du: invalid %s argument '%s'\n", what, arg);
      toys.exitval = 1;
      xexit();
    }
    n = 1;
    if (suffix) *suffix = 1;
  }
  if (*end) {
    char *p = strchr(suffixes, toupper(*end));

    if (!p || (end[1] && strcmp(end+1, "B") && strcmp(end+1, "iB"))) {
      fprintf(stderr, "du: invalid suffix in %s argument '%s'\n", what, arg);
      toys.exitval = 1;
      xexit();
    }
    if (end[1] == 'B') base = 1000;
    for (i = 0; i<=p-suffixes; i++) n *= base;
  }

  return n;
}

static char *unit_name(long long unit)
{
  static char buf[32];
  char *k = "KMGTPE", *k1000 = "kMGTPE";
  int i;

  for (i = 5; i>=0; i--) {
    unsigned long long p = 1, q = 1;
    int j;

    for (j = 0; j<=i; j++) {
      p *= 1024;
      q *= 1000;
    }
    if (unit == p) {
      sprintf(buf, "%c", k[i]);
      return buf;
    }
    if (unit == q) {
      sprintf(buf, "%cB", k1000[i]);
      return buf;
    }
  }
  *buf = 0;

  return buf;
}

static int excluded(char *path)
{
  struct arg_list *al;
  char *s;

  for (al = D.exclude; al; al = al->next) {
    if (!fnmatch(al->arg, path, 0)) return 1;
    for (s = path; *s; s++)
      if (*s == '/' && s[1] && !fnmatch(al->arg, s+1, 0)) return 1;
  }

  return 0;
}

static int seen_before(struct stat *st, int dir)
{
  struct seen *sp;

  if (D.l) return 0;
  if (!dir && st->st_nlink < 2) return 0;
  for (sp = D.seen; sp; sp = sp->next)
    if (sp->dev == st->st_dev && sp->ino == st->st_ino) return 1;
  sp = xmalloc(sizeof(*sp));
  sp->dev = st->st_dev;
  sp->ino = st->st_ino;
  sp->next = D.seen;
  D.seen = sp;

  return 0;
}

static void print_entry(long long value, char *name, time_t when,
                        struct timespec *ts)
{
  char buf[64];
  int term = D.nul ? 0 : '\n';

  if (D.havethresh) {
    if (D.thresh >= 0 && value < D.thresh) return;
    if (D.thresh < 0 && value > -D.thresh) return;
  }
  if (D.inodes) sprintf(buf, "%lld", value);
  else if (D.h) du_human(buf, value, D.si);
  else {
    sprintf(buf, "%lld", (value+D.unit-1)/D.unit);
    if (D.bsuffix) strcat(buf, unit_name(D.unit));
  }
  printf("%s\t", buf);
  if (D.showtime) {
    char tbuf[128], *style = D.time_style ? : "long-iso";
    struct tm *tm = localtime(&when);

    if (!strncmp(style, "posix-", 6)) style += 6;
    if (!strcmp(style, "full-iso")) {
      char *s = tbuf+strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", tm);

      s += sprintf(s, ".%09d ", (int)ts->tv_nsec);
      strftime(s, sizeof(tbuf)-(s-tbuf), "%z", tm);
    } else if (!strcmp(style, "iso")) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d", tm);
    else if (*style == '+') strftime(tbuf, sizeof(tbuf), style+1, tm);
    else strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M", tm);
    printf("%s\t", tbuf);
  }
  printf("%s%c", name, term);
}

static struct timespec *pick_time(struct stat *st)
{
  if (!D.time_word) return &st->st_mtim;
  if (!strcmp(D.time_word, "atime") || !strcmp(D.time_word, "access") ||
      !strcmp(D.time_word, "use")) return &st->st_atim;
  if (!strcmp(D.time_word, "ctime") || !strcmp(D.time_word, "status") ||
      !strcmp(D.time_word, "birth") || !strcmp(D.time_word, "creation"))
    return &st->st_ctim;

  return &st->st_mtim;
}

// Returns the size of this entry and everything below it; the newest time
// below it is stored in *newest.
static long long walk(char *path, int depth, struct stat *st, int is_arg,
                      struct timespec *newest)
{
  long long size, below = 0;
  int isdir = S_ISDIR(st->st_mode);
  struct timespec latest = *pick_time(st);

  if (!is_arg && excluded(path)) return -1;
  if (seen_before(st, isdir)) return -1;

  if (D.inodes) size = 1;
  else if (D.apparent) size = isdir ? 0 : st->st_size;
  else size = (long long)st->st_blocks*512;

  if (isdir) {
    DIR *dir = opendir(path);
    struct dirent *de;
    long long sub = 0;

    if (!dir) {
      fprintf(stderr, "du: cannot read directory '%s': %s\n", path,
              strerror(errno));
      D.err = 1;
    } else {
      size_t len = strlen(path);

      while ((de = readdir(dir))) {
        char *child;
        struct stat cst;
        struct timespec ct;
        long long cs;
        int ccdir;

        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        child = xmprintf("%s%s%s", path, len && path[len-1] == '/' ? "" : "/",
                         de->d_name);
        if (D.L ? stat(child, &cst) : lstat(child, &cst)) {
          if (D.L && !lstat(child, &cst)) {
            // dangling link: count the link itself
          } else {
            fprintf(stderr, "du: cannot access '%s': %s\n", child,
                    strerror(errno));
            D.err = 1;
            free(child);
            continue;
          }
        }
        ccdir = S_ISDIR(cst.st_mode);
        if (D.x && ccdir && cst.st_dev != D.topdev) {
          free(child);
          continue;
        }
        if (D.L && ccdir) {
          // do not loop on a directory that is already being listed
          struct stat here;

          if (!stat(path, &here) && here.st_dev == cst.st_dev &&
              here.st_ino == cst.st_ino) {
            free(child);
            continue;
          }
        }
        memset(&ct, 0, sizeof(ct));
        cs = walk(child, depth+1, &cst, 0, &ct);
        free(child);
        if (cs < 0) continue;
        if (ct.tv_sec > latest.tv_sec ||
            (ct.tv_sec == latest.tv_sec && ct.tv_nsec > latest.tv_nsec))
          latest = ct;
        if (D.S && ccdir) sub += 0;
        else below += cs;
      }
      closedir(dir);
    }
    size += below;
  }
  *newest = latest;

  if (latest.tv_sec > D.newest.tv_sec) D.newest = latest;
  if (is_arg || ((D.maxdepth < 0 || depth <= D.maxdepth) && (isdir || D.a)))
    print_entry(size, path, latest.tv_sec, &latest);

  return size;
}

static void process(char *name)
{
  struct stat st;
  struct timespec ts;
  long long sz;
  int deref = D.L || D.H;

  memset(&ts, 0, sizeof(ts));
  if (deref ? stat(name, &st) : lstat(name, &st)) {
    fprintf(stderr, "du: cannot access '%s': %s\n", name, strerror(errno));
    D.err = 1;
    return;
  }
  D.topdev = st.st_dev;
  sz = walk(name, 0, &st, 1, &ts);
  if (sz > 0) D.total += sz;
}

void du_main(void)
{
  static struct option lopts[] = {
    {"all", 0, 0, 'a'}, {"apparent-size", 0, 0, 1}, {"block-size", 1, 0, 'B'},
    {"bytes", 0, 0, 'b'}, {"total", 0, 0, 'c'}, {"dereference-args", 0, 0, 'D'},
    {"max-depth", 1, 0, 'd'}, {"human-readable", 0, 0, 'h'},
    {"inodes", 0, 0, 2}, {"count-links", 0, 0, 'l'}, {"dereference", 0, 0, 'L'},
    {"no-dereference", 0, 0, 'P'}, {"separate-dirs", 0, 0, 'S'},
    {"summarize", 0, 0, 's'}, {"si", 0, 0, 3}, {"threshold", 1, 0, 't'},
    {"time", 2, 0, 4}, {"time-style", 1, 0, 5}, {"one-file-system", 0, 0, 'x'},
    {"exclude", 1, 0, 6}, {"exclude-from", 1, 0, 'X'}, {"null", 0, 0, '0'},
    {"files0-from", 1, 0, 7}, {"help", 0, 0, 8}, {"version", 0, 0, 9},
    {"kilobytes", 0, 0, 'k'}, {"megabytes", 0, 0, 'm'}, {0, 0, 0, 0}
  };
  int c, i, nargs;
  char **args, *files0 = 0;

  D.maxdepth = -1;
  D.unit = 1024;
  optind = 1;
  opterr = 0;
  while ((c = getopt_long(toys.optc+1, toys.argv, "0abB:cd:DHhkKlLmPsSt:xX:",
                          lopts, 0)) != -1) {
    switch (c) {
      case '0': D.nul = 1; break;
      case 'a': D.a = 1; break;
      case 'b': D.apparent = 1; D.unit = 1; D.h = 0; D.bsuffix = 0; break;
      case 'B':
        D.unit = parse_size(optarg, "-B", 0);
        if (!D.unit) {
          fprintf(stderr, "du: invalid -B argument '%s'\n", optarg);
          toys.exitval = 1;
          return;
        }
        D.h = 0;
        D.bsuffix = !isdigit(*optarg);
        break;
      case 'c': D.c = 1; break;
      case 'd': {
        char *e;
        long v = strtol(optarg, &e, 10);

        if (*e || e == optarg || v < 0) {
          fprintf(stderr, "du: invalid maximum depth '%s'\n", optarg);
          try_help();
        }
        D.maxdepth = v;
        break;
      }
      case 'D': case 'H': D.H = 1; break;
      case 'h': D.h = 1; break;
      case 'k': D.unit = 1024; D.h = 0; D.bsuffix = 0; break;
      case 'K': D.unit = 512; D.h = 0; D.bsuffix = 0; break;
      case 'l': D.l = 1; break;
      case 'L': D.L = 1; break;
      case 'm': D.unit = 1024*1024; D.h = 0; D.bsuffix = 0; break;
      case 'P': D.L = 0; D.H = 0; break;
      case 's': D.s = 1; D.maxdepth = 0; break;
      case 'S': D.S = 1; break;
      case 't': D.thresh = parse_size(optarg, "-t", 0);
                if (*optarg == '-') D.thresh = -parse_size(optarg+1, "-t", 0);
                D.havethresh = 1;
                break;
      case 'x': D.x = 1; break;
      case 'X': {
        FILE *fp = fopen(optarg, "r");
        char *line = 0;
        size_t cap = 0;

        if (!fp) {
          fprintf(stderr, "du: %s: %s\n", optarg, strerror(errno));
          toys.exitval = 1;
          return;
        }
        while (getline(&line, &cap, fp) > 0) {
          struct arg_list *al = xzalloc(sizeof(*al));
          int len = strlen(line);

          while (len && (line[len-1] == '\n' || line[len-1] == '\r')) line[--len] = 0;
          if (!len) continue;
          al->arg = xstrdup(line);
          al->next = D.exclude;
          D.exclude = al;
        }
        fclose(fp);
        free(line);
        break;
      }
      case 1: D.apparent = 1; break;
      case 2: D.inodes = 1; break;
      case 3: D.si = 1; D.h = 1; break;
      case 4: D.showtime = 1; D.time_word = optarg; break;
      case 5: D.time_style = optarg; break;
      case 6: {
        struct arg_list *al = xzalloc(sizeof(*al));

        al->arg = optarg;
        al->next = D.exclude;
        D.exclude = al;
        break;
      }
      case 7: files0 = optarg; break;
      case 8: fputs(usage_text, stdout); return;
      case 9: xputs("du (curio)"); return;
      default:
        if (c == '?') {
          if (optopt) fprintf(stderr, "du: invalid option -- '%c'\n", optopt);
          else fprintf(stderr, "du: unrecognized option '%s'\n",
                       toys.argv[optind-1]);
          try_help();
        }
    }
  }
  if (D.h && D.si) D.unit = 1000;
  if (D.time_word && strcmp(D.time_word, "atime") && strcmp(D.time_word, "access") &&
      strcmp(D.time_word, "use") && strcmp(D.time_word, "ctime") &&
      strcmp(D.time_word, "status") && strcmp(D.time_word, "mtime") &&
      strcmp(D.time_word, "birth") && strcmp(D.time_word, "creation")) {
    fprintf(stderr, "du: invalid argument '%s' for '--time'\nValid arguments are:\n"
      "  - 'atime', 'access', 'use'\n  - 'ctime', 'status'\n", D.time_word);
    try_help();
  }
  if (D.time_style) {
    char *st = D.time_style;

    if (!strncmp(st, "posix-", 6)) st += 6;
    if (*st != '+' && strcmp(st, "full-iso") && strcmp(st, "long-iso") &&
        strcmp(st, "iso")) {
      fprintf(stderr, "du: invalid argument '%s' for 'time style'\nValid arguments are:\n"
        "  - 'full-iso'\n  - 'long-iso'\n  - 'iso'\n", D.time_style);
      try_help();
    }
  }

  args = toys.argv+optind;
  nargs = toys.optc+1-optind;
  if (files0) {
    FILE *fp = !strcmp(files0, "-") ? stdin : fopen(files0, "r");
    char *name = 0;
    size_t cap = 0;
    ssize_t len;
    int n = 0;

    if (nargs > 0) {
      fprintf(stderr, "du: extra operand '%s'\nfile operands cannot be combined with --files0-from\n", *args);
      try_help();
    }
    if (!fp) {
      fprintf(stderr, "du: cannot open '%s' for reading: %s\n", files0,
              strerror(errno));
      toys.exitval = 1;
      return;
    }
    while ((len = getdelim(&name, &cap, 0, fp)) > 0) {
      n++;
      if (name[len-1] == 0) len--;
      if (!len) {
        fprintf(stderr, "du: %s:%d: invalid zero-length file name\n", files0, n);
        D.err = 1;
        continue;
      }
      process(name);
    }
    free(name);
  } else {
    char *dot[] = {".", 0};

    if (!nargs) args = dot, nargs = 1;
    for (i = 0; i<nargs; i++) process(args[i]);
  }

  if (D.c) print_entry(D.total, "total", D.newest.tv_sec, &D.newest);
  toys.exitval = D.err;
  (void)c;
}
