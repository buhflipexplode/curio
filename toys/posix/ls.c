/* ls.c - list files
 *
 * Copyright 2012 Andre Renaud <andre@bluewatersys.com>
 * Copyright 2012 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/ls.html
 *
 * Deviations from posix:
 *   add -b (as default instead of -q: -b is unambiguous without collisions)
 *   add -Z -ll --color
 *   Posix says the -l date format should vary based on how recent it is;
 *   the default style is the GNU one (locale: Mon DD HH:MM or Mon DD  YYYY)
 * Deviations from gnu: -N switches off -q (no --show-control-chars)
 *   No --quoting-style=shell-escape, mostly because no short or long opt for it

USE_LS(NEWTOY(ls, "(quoting-style):(hide)*(time):(time-style):(si)(sort):(color):;(full-time)(show-control-chars)\377(block-size)#=1024<1\241(group-directories-first)\376ZgoACFHLNRSUXabcdfhikl@mnpqrstuw#=80<0x1I*(ignore)BvQ[-Cxm1][-Cxml][-Cxmo][-Cxmg][-cu][-ftS][-HL][-Nqb][-k\377]", TOYFLAG_BIN))
USE_LS(OLDTOY(dir, ls, TOYFLAG_BIN))
USE_LS(OLDTOY(vdir, ls, TOYFLAG_BIN))

config LS
  bool "ls"
  default y
  help
    usage: ls [-1ABCFHILNQRSUXZabcdfghilmnopqrstuvwx] [--color[=auto]] [FILE...]

    List files

    what to show:
    -A  all files except . and ..      -a  all files including .hidden
    -B  skip names ending in ~         -I PATTERN  skip names matching PATTERN
    --hide=PATTERN  skip matching names (not with -a or -A)
    -b  escape nongraphic chars        -d  directory, not contents
    -F  append /dir *exe @sym |FIFO    -f  files (no sort/filter/format)
    -H  follow command line symlinks   -i  inode number
    -L  follow symlinks                -N  no escaping, even on tty
    -p  put '/' after dir names        -q  unprintable chars as '?'
    -R  recursively list in subdirs    -s  storage used (units of --block-size)
    -Q  quote names with ""            --si  -h with powers of 1000
    -Z  security context

    output formats:
    -1  list one file per line         -C  columns (sorted vertically)
    -g  like -l but no owner           -h  human readable sizes
    -k  reset --block-size to default  -l  long (show full details)
    -m  comma separated                -ll long with nanoseconds (--full-time)
    -n  long with numeric uid/gid      -o  long without group column
    -r  reverse order                  -w  set column width
    -x  columns (horizontal sort)

    sort by:  (also --sort=longname,longname... ends with alphabetical)
    -c  ctime      -r  reverse    -S  size     -t  time    -u  atime    -U  none
    -X  extension  -!  dirfirst   -~  nocase   -v  version (natural) order

    --time=WORD  show/sort atime, ctime or mtime (access use status birth)
    --time-style=full-iso|long-iso|iso|locale|+FORMAT (default locale)

    --block-size N	block size for -s (default 1024, -k resets to 1024)
    --color  =always (default)  =auto (when stdout is tty) =never
        exe=green  suid=red  suidfile=redback  stickydir=greenback
        device=yellow  symlink=turquoise/red  dir=blue  socket=purple

    Long output uses -cu for display, use -ltc/-ltu to also sort by ctime/atime.
*/

#define FOR_ls
#include "toys.h"
#include <fnmatch.h>

// test sst output (suid/sticky in ls flaglist)

// ls -lR starts .: then ./subdir:

GLOBALS(
  struct arg_list *I;
  long w, l, block_size;
  char *color, *sort;
  char *time_style, *time;
  struct arg_list *hide;
  char *quoting_style;

  struct dirtree *files, *singledir;
  unsigned screen_width;
  int nl_title;
  char *escmore;
  int qstyle;
)

static char *progname = "ls";

// error message with the name we were run as (a single applet build knows
// dir and vdir too)
static void ls_error(char *fmt, ...)
{
  va_list va;

  fprintf(stderr, "%s: ", progname);
  va_start(va, fmt);
  vfprintf(stderr, fmt, va);
  va_end(va);
  fputc('\n', stderr);
  toys.exitval = 1;
}

// Callback from crunch_str to represent unprintable chars
static int crunch_qb(FILE *out, int cols, int wc)
{
  int len = 1;
  char buf[32];

  if (FLAG(q)) *buf = '?';
  else if ((wc<32 || (wc>127 && wc<256 && !locale_is_multibyte()))
    && !FLAG(b) && !FLAG(Q))
  {
    // raw control characters, and bytes of the C locale that are no
    // character at all, take no columns
    *buf = wc;
    if (out) fwrite(buf, 1, 1, out);

    return 0;
  } else {
    // a valid character of a multibyte locale is encoded again, an invalid
    // byte (crunch_validbytes 0) or a byte of a single byte locale is itself
    if (wc<256 && (!locale_is_multibyte() || !crunch_validbytes)) *buf = wc;
    // scrute the inscrutable, eff the ineffable, print the unprintable
    else if ((len = wctoc(buf, wc)) == -1) *buf = wc, len = 1;
    if (FLAG(b)||FLAG(Q)) {
      char *to = buf, *from = buf+24;
      int i, j;

      memcpy(from, to, 8);
      for (i = 0; i<len; i++) {
        *to++ = '\\';
        if (strchr(TT.escmore, from[i])) *to++ = from[i];
        else if (-1 != (j = stridx("\\\a\b\e\f\n\r\t\v", from[i])))
          *to++ = "\\abefnrtv"[j];
        else to += sprintf(to, "%03o", from[i]);
      }
      len = to-buf;
    }
  }

  if (cols<len) len = cols;
  if (out) fwrite(buf, len, 1, out);

  return len;
}

// Returns wcwidth(utf8) version of strlen with -qb escapes
static int strwidth(char *s)
{
  if (TT.qstyle) {
    char *q = quote_name(s, TT.qstyle-1), *p = q;
    int len = 0, n;
    unsigned wc;

    // the quoted name is displayed as it is
    while (*p) {
      if ((n = ctowc(&wc, p, 4))<1) n = 1, len++;
      else len += maxof(wcwidth(wc), 0);
      p += n;
    }
    free(q);

    return len;
  }

  return crunch_str(&s, INT_MAX, 0, TT.escmore, crunch_qb);
}

static char endtype(struct stat *st)
{
  mode_t mode = st->st_mode;
  if ((FLAG(F)||FLAG(p)) && S_ISDIR(mode)) return '/';
  if (FLAG(F)) {
    if (S_ISLNK(mode)) return '@';
    if (S_ISREG(mode) && (mode&0111)) return '*';
    if (S_ISFIFO(mode)) return '|';
    if (S_ISSOCK(mode)) return '=';
  }
  return 0;
}

static int numlen(long long ll)
{
  return snprintf(0, 0, "%llu", ll);
}

// Sizes for -h and --si: tenths of a unit, rounded up
static int ls_human(char *s, unsigned long long n, int si)
{
  unsigned long long base = si ? 1000 : 1024, d = base;
  char *units = si ? "kMGTPEZY" : "KMGTPEZY";
  int u;

  if (n < base) return sprintf(s, "%llu", n);
  for (u = 0; u<7; u++, d *= base) {
    unsigned long long whole = n/d, rem = n%d, tenths;

    // tenths = ceil(10*n/d) without overflowing
    tenths = whole*10+(rem*10+d-1)/d;
    if (tenths < 100) return sprintf(s, "%llu.%llu%c", tenths/10, tenths%10,
                                     units[u]);
    if ((tenths+9)/10 < base) return sprintf(s, "%llu%c", (tenths+9)/10, units[u]);
  }

  return sprintf(s, "%llu%c", n/(d/base), units[6]);
}

static int print_with_h(char *s, long long value, int blocks)
{
  if (blocks) value = (value * 1024) / TT.block_size;
  if (FLAG(h)||FLAG(si)) return ls_human(s, value, FLAG(si));
  else return sprintf(s, "%lld", value);
}

// Figure out size of printable entry fields for display indent/wrap

static void entrylen(struct dirtree *dt, unsigned *len)
{
  struct stat *st = &(dt->st);
  char tmp[64];

  *len = strwidth(dt->name);
  if (FLAG(Q)) *len += 2;
  if (endtype(st)) ++*len;
  if (FLAG(m)) ++*len;

  len[1] = FLAG(i) ? numlen(st->st_ino) : 0;
  if (FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) {
    len[2] = numlen(st->st_nlink);
    len[3] = FLAG(n) ? numlen(st->st_uid) : strwidth(getusername(st->st_uid));
    len[4] = FLAG(n) ? numlen(st->st_gid) : strwidth(getgroupname(st->st_gid));
    if (S_ISBLK(st->st_mode) || S_ISCHR(st->st_mode)) {
      // cheating slightly here: assuming minor is always 3 digits to avoid
      // tracking another column
      len[5] = numlen(dev_major(st->st_rdev))+5;
    } else len[5] = print_with_h(tmp, st->st_size, 0);
  }

  len[6] = FLAG(s) ? print_with_h(tmp, st->st_blocks, 1) : 0;
  len[7] = FLAG(Z) ? strwidth((char *)dt->extra) : 0;
}

// Natural ("version") comparison: digit runs compare as numbers
static int vercmp(char *a, char *b)
{
  while (*a && *b) {
    if (isdigit(*a) && isdigit(*b)) {
      char *ea = a, *eb = b;
      int la, lb;

      while (*a == '0' && isdigit(a[1])) a++;
      while (*b == '0' && isdigit(b[1])) b++;
      ea = a;
      eb = b;
      while (isdigit(*ea)) ea++;
      while (isdigit(*eb)) eb++;
      la = ea-a;
      lb = eb-b;
      if (la != lb) return la < lb ? -1 : 1;
      if (memcmp(a, b, la)) return memcmp(a, b, la);
      a = ea;
      b = eb;
    } else {
      if (*a != *b) return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
      a++;
      b++;
    }
  }

  return (unsigned char)*a - (unsigned char)*b;
}

// Perform one or more comparisons on a pair of files.
// Reused FLAG_a to mean "alphabetical"
static int do_compare(struct dirtree *a, struct dirtree *b, long long flags)
{
  struct timespec *ts1 = 0, *ts2;
  char *s1, *s2;
  int ret;

// TODO -? nocase  -! dirfirst

  if (flags&FLAG_S) {
    if (a->st.st_size > b->st.st_size) return -1;
    else if (a->st.st_size < b->st.st_size) return 1;
  }
  if (flags&FLAG_t) ts1 = &a->st.st_mtim, ts2 = &b->st.st_mtim;
  if (flags&FLAG_u) ts1 = &a->st.st_atim, ts2 = &b->st.st_atim;
  if (flags&FLAG_c) ts1 = &a->st.st_ctim, ts2 = &b->st.st_ctim;
  if (ts1) {
    // Newest is first by default, so return values are backwards
    if (ts1->tv_sec > ts2->tv_sec) return -1;
    else if (ts1->tv_sec < ts2->tv_sec) return 1;
    else if (ts1->tv_nsec > ts2->tv_nsec) return -1;
    else if (ts1->tv_nsec < ts2->tv_nsec) return 1;
  }
  if (flags&FLAG_X21) // dirfirst
    if (S_ISDIR(a->st.st_mode)!=S_ISDIR(b->st.st_mode))
      return S_ISDIR(a->st.st_mode) ? -1 : 1;

  // -X is a form of alphabetical sort, without -~ do case sensitive comparison
  s1 = 0;
  if (flags&FLAG_X) {
    s1 = strrchr(a->name, '.');
    s2 = strrchr(b->name, '.');
    if (s2 && !s1) return -1;
    if (s1 && !s2) return 1;
    if (s1 && (ret = strcoll(s1, s2))) return ret;
    s1 = 0;
    if (!(flags&FLAG_X7E)) flags |= FLAG_a;
  }
  if (!s1) {
    s1 = a->name;
    s2 = b->name;
  }

  // case insensitive sort falls back to case sensitive sort when equal
  if (flags&FLAG_v) return vercmp(s1, s2);
  ret = (flags&FLAG_X7E) ? strcasecmp(s1, s2) : 0;
  if (!ret && (flags&FLAG_a)) ret = strcoll(s1, s2) ? : strcmp(s1, s2);

  return ret;
}

int comma_start(char **aa, char *b)
{
  return strstart(aa, b) && (!**aa || **aa==',');
}

// callback for qsort
static int compare(void *a, void *b)
{
  struct dirtree *dta = *(struct dirtree **)a;
  struct dirtree *dtb = *(struct dirtree **)b;
  char *ss = TT.sort;
  long long ll = 0;
  int ret = 0;
// TODO: test --sort=reverse with fallback alphabetical

  if (ss) for (;;) {
    while (*ss==',') ss++;
    if (!*ss) break;
    if (comma_start(&ss, "reverse")) toys.optflags |= FLAG_r;
    else if (comma_start(&ss, "none")) goto skip;
    else if (comma_start(&ss, "ctime")) ll = FLAG_c;
    else if (comma_start(&ss, "size")) ll = FLAG_S;
    else if (comma_start(&ss, "time")) ll = FLAG_t;
    else if (comma_start(&ss, "atime")) ll = FLAG_u;
    else if (comma_start(&ss, "nocase")) ll = FLAG_X7E;
    else if (comma_start(&ss, "extension")) ll = FLAG_X;
    else if (comma_start(&ss, "version")) ll = FLAG_v;
    else if (comma_start(&ss, "dirfirst")) ll = FLAG_X21;
    else error_exit("bad --sort %s", ss);

    if (!ret) ret = do_compare(dta, dtb, ll);
  }

  // Alpha fallback sort, and handle short opts
  if (!ret) {
    ll = toys.optflags|FLAG_a;
    // historical nonsense: -lc displays -c but doesn't sort, -ltc sorts.
    if (FLAG(o)|FLAG(l)) {
      if (!FLAG(t)) ll &= ~(FLAG_c|FLAG_u);
      else if (FLAG(c)||FLAG(u)) ll &= ~FLAG_t;
    }
    ret = do_compare(dta, dtb, ll);
  }
skip:
  if (FLAG(r)) ret *= -1;

  return ret;
}

// Directory title for -R: the command line argument exactly as typed
// (including any trailing slash), subdirectories appended with a slash.

static char *title_path(struct dirtree *node)
{
  char *parent, *path;

  if (!node->parent) return xstrdup("");
  if (!*(parent = title_path(node->parent))) return xstrdup(node->name);
  path = xmprintf("%s%s%s", parent, parent[strlen(parent)-1]=='/' ? "" : "/",
    node->name);
  free(parent);

  return path;
}

// callback from dirtree_recurse() determining how to handle this entry.

static int filter(struct dirtree *new)
{
  // Special case to handle enormous dirs without running out of memory.
  if (toys.optflags == (FLAG_1|FLAG_f)) {
    xprintf("%s\n", new->name);
    return 0;
  }

  if (FLAG(Z)) {
    if (!CFG_TOYBOX_LSM_NONE) {
      // Linux doesn't support fgetxattr(2) on O_PATH file descriptors (though
      // bionic works around that), and there are no *xattrat(2) calls, so we
      // just use lgetxattr(2).
      char *path = dirtree_path(new, 0);

      (FLAG(L) ? lsm_get_context : lsm_lget_context)(path,(char **)&new->extra);
      free(path);
    }
    if (CFG_TOYBOX_LSM_NONE || !new->extra) new->extra = (long)xstrdup("?");
  }

  if (FLAG(u)) new->st.st_mtime = new->st.st_atime;
  if (FLAG(c)) new->st.st_mtime = new->st.st_ctime;
  new->st.st_blocks >>= 1; // Use 1KiB blocks rather than 512B blocks.

  if (!FLAG(f) || !strcmp(new->name, ".")) {
    struct arg_list *al;

    for (al = TT.I; al; al = al->next)
      if (!fnmatch(al->arg, new->name, 0)) return 0;
  }
  if (!FLAG(a) && !FLAG(A) && !FLAG(f)) {
    struct arg_list *hl;

    for (hl = TT.hide; hl; hl = hl->next)
      if (!fnmatch(hl->arg, new->name, 0)) return 0;
    if (FLAG(B) && *new->name && new->name[strlen(new->name)-1] == '~')
      return 0;
  }
  if (FLAG(a)||FLAG(f)) return DIRTREE_SAVE;
  if (!FLAG(A) && *new->name=='.') return 0;

  return dirtree_notdotdot(new) & DIRTREE_SAVE;
}

static int color_from_mode(mode_t mode)
{
  int color = 0;

  if (S_ISDIR(mode)) color = 256+34;
  else if (S_ISLNK(mode)) color = 256+36;
  else if (S_ISBLK(mode) || S_ISCHR(mode)) color = 256+33;
  else if (S_ISREG(mode) && (mode&0111)) color = 256+32;
  else if (S_ISFIFO(mode)) color = 33;
  else if (S_ISSOCK(mode)) color = 256+35;

  return color;
}

static void zprint(int zap, char *pat, int len, unsigned long arg)
{
  char tmp[32];

  sprintf(tmp, "%%*%s", zap ? "s" : pat);
  if (zap && pat[strlen(pat)-1]==' ') strcat(tmp, " ");
  printf(tmp, len, zap ? (unsigned long)"?" : arg);
}

// Display a list of dirtree entries, according to current format
// Output types -1, -l, -C, or stream

static void listfiles(int dirfd, struct dirtree *indir)
{
  struct dirtree *dt, **sort;
  unsigned long dtlen, ul = 0;
  unsigned width, totals[8], len[8], totpad = 0, pos = 0, *colw, *colof, *ew;
  unsigned long nd, *order;
  char tmp[64];

  if (-1 == dirfd) {
    char *path = title_path(indir);

    ls_error("cannot open directory %s: %s", quote_name(path, Q_ALWAYS),
      strerror(errno));
    free(path);
    if (indir->parent && !indir->parent->parent) toys.exitval = 2;

    return;
  }

  memset(totals, 0, sizeof(totals));
  memset(len, 0, sizeof(len));

  // Top level directory was already populated by main()
  if (!indir->parent) {
    // Silently descend into single directory listed by itself on command line.
    // In this case only show dirname/total header when given -R.
    dt = indir->child;
    if (dt && S_ISDIR(dt->st.st_mode) && !dt->next && !(FLAG(d)||FLAG(R))) {
      listfiles(open(dt->name, 0), TT.singledir = dt);

      return;
    }

    // Do preprocessing (Dirtree didn't populate, so callback wasn't called.)
    for (;dt; dt = dt->next) filter(dt);
    if (toys.optflags == (FLAG_1|FLAG_f)) return;
  // Read directory contents. We dup() the fd because this will close it.
  // This reads/saves contents to display later, except for in "ls -1f" mode.
  } else dirtree_recurse(indir, filter, dirfd,
      DIRTREE_STATLESS|DIRTREE_SYMFOLLOW*FLAG(L));

  // Copy linked list to array and sort it. Directories go in array because
  // we visit them in sorted order too. (The nested loops let us measure and
  // fill with the same inner loop.)
  for (sort = 0;;sort = xmalloc(dtlen*sizeof(void *))) {
    for (dtlen = 0, dt = indir->child; dt; dt = dt->next, dtlen++)
      if (sort) sort[dtlen] = dt;
    if (sort || !dtlen) break;
  }

  // Label directory if not top of tree, or if -R
  if (indir->parent && (TT.singledir!=indir || FLAG(R))) {
    char *path = title_path(indir);

    if (TT.nl_title++) xputc('\n');
    xprintf("%s:\n", path);
    free(path);
  }

  // Measure each entry to work out whitespace padding and total blocks
  if (!FLAG(f)) {
    unsigned long long blocks = 0;

    if (!FLAG(U)) qsort(sort, dtlen, sizeof(void *), (void *)compare);
    for (ul = 0; ul<dtlen; ul++) {
      entrylen(sort[ul], len);
      for (width = 0; width<8; width++)
        if (len[width]>totals[width]) totals[width] = len[width];
      blocks += sort[ul]->st.st_blocks;
    }
    totpad = totals[1]+!!totals[1]+totals[6]+!!totals[6]+totals[7]+!!totals[7];
    if ((FLAG(h)||FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)||FLAG(s)) && indir->parent)
    {
      print_with_h(tmp, blocks, 1);
      xprintf("total %s\n", tmp);
    }
  }

  // Entries to show (directories named on the command line are listed
  // separately), and their position in the columns
  {
    unsigned long k, *disp = xmalloc((dtlen+1)*sizeof(long));

    nd = 0;
    for (ul = 0; ul<dtlen; ul++)
      if (!(S_ISDIR(sort[ul]->st.st_mode) && !indir->parent && !FLAG(d)))
        disp[nd++] = ul;
    order = xmalloc((nd+1)*sizeof(long));
    colof = xmalloc((nd+1)*sizeof(unsigned));
    colw = xzalloc((nd+2)*sizeof(unsigned));
    ew = xmalloc((nd+1)*sizeof(unsigned));
    for (k = 0; k<nd; k++) {
      entrylen(sort[disp[k]], len);
      ew[k] = *len+totpad;
      order[k] = disp[k];
      colof[k] = 0;
    }

    // Columns, as many as fit: -C fills down, -x fills across
    if ((FLAG(C)||FLAG(x)) && nd) {
      unsigned long cols, rows = nd, used = 1;

      for (cols = nd; cols>1; cols--) {
        unsigned long total = 0, c;

        if (cols > (TT.screen_width+2)/3) continue;
        rows = (nd+cols-1)/cols;
        used = FLAG(C) ? (nd+rows-1)/rows : cols;
        memset(colw, 0, (used+1)*sizeof(unsigned));
        for (k = 0; k<nd; k++) {
          c = FLAG(C) ? k/rows : k%cols;
          if (ew[k] > colw[c]) colw[c] = ew[k];
        }
        // GNU's rule, found by comparing where the number of columns
        // changes: every column but the last takes its width plus 2; the
        // last takes one more than its width, at least 4 when another column
        // is wider than one character, and 1 when it is at most 3 wide and
        // the others are one character
        {
          int wide = 0;

          for (c = 0; c<used-1; c++) {
            total += colw[c]+2;
            if (colw[c]>1) wide = 1;
          }
          if (wide) total += colw[used-1]+1 < 4 ? 4 : colw[used-1]+1;
          else total += colw[used-1] <= 3 ? 1 : colw[used-1]+1;
        }
        if (total <= TT.screen_width) break;
      }
      if (cols <= 1) {
        cols = 1;
        rows = nd;
        used = 1;
        memset(colw, 0, sizeof(unsigned));
        for (k = 0; k<nd; k++) if (ew[k] > colw[0]) colw[0] = ew[k];
      }
      // print order and column number of each position
      if (FLAG(C)) {
        unsigned long r, c, n = 0;

        for (r = 0; r<rows; r++) for (c = 0; c<used; c++)
          if (c*rows+r < nd) {
            order[n] = disp[c*rows+r];
            colof[n++] = c;
          }
      } else for (k = 0; k<nd; k++) colof[k] = k%cols;
    }
    free(disp);
  }

  // Loop through again to produce output.
  width = 0;
  for (ul = 0; ul<nd; ul++) {
    int ii, zap;
    unsigned curcol = colof[ul], lastlen = *len, color = 0;
    struct stat *st = &((dt = sort[order[ul]])->st);
    mode_t mode = st->st_mode;
    char et = endtype(st), *ss;

    // If we couldn't stat, output ? for most fields
    zap = !st->st_blksize && !st->st_dev && !st->st_ino;

    TT.nl_title=1;

    // Handle padding and wrapping for display purposes
    entrylen(dt, len);
    (void)lastlen;
    if (ul) {
      if (FLAG(m)) xputc(',');
      if (FLAG(C)||FLAG(x)) {
        if (!curcol) {
          xputc('\n');
          pos = 0;
        } else {
          unsigned start = 0, cc;

          for (cc = 0; cc<curcol; cc++) start += colw[cc]+2;
          // pad with tabs where a tab stop is reached, then spaces
          while (pos < start) {
            if (start/8 > (pos+1)/8) {
              xputc('\t');
              pos += 8-pos%8;
            } else {
              xputc(' ');
              pos++;
            }
          }
        }
      } else if (FLAG(1) || width+1+*len > TT.screen_width) {
        xputc('\n');
        width = 0;
      } else {
        xputsn("  "+FLAG(m));
        width += 2-FLAG(m);
      }
    }
    width += *len;
    pos += *len+totpad;

    if (FLAG(i)) zprint(zap, "lu ", totals[1], st->st_ino);

    if (FLAG(s)) {
      print_with_h(tmp, st->st_blocks, 1);
      zprint(zap, "s ", totals[6], (unsigned long)tmp);
    }

    if (FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) {
      mode_to_string(mode, tmp);
      if (zap) memset(tmp+1, '?', 9);
      printf("%s", tmp);
      zprint(zap, "ld", totals[2]+1, st->st_nlink);

      // print user
      if (!FLAG(g)) {
        putchar(' ');
        ii = -totals[3];
        if (zap || FLAG(n)) zprint(zap, "lu", ii, st->st_uid);
        else draw_trim_esc(getusername(st->st_uid), ii, abs(ii), TT.escmore,
                           crunch_qb);
      }

      // print group
      if (!FLAG(o)) {
        putchar(' ');
        ii = -totals[4];
        if (zap || FLAG(n)) zprint(zap, "lu", ii, st->st_gid);
        else draw_trim_esc(getgroupname(st->st_gid), ii, abs(ii), TT.escmore,
                           crunch_qb);
      }
    }
    if (FLAG(Z)) printf(" %-*s "+!FLAG(l), -(int)totals[7], (char *)dt->extra);

    if (FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) {
      struct tm *tm;

      // print major/minor, or size
      if (!zap && (S_ISCHR(st->st_mode) || S_ISBLK(st->st_mode)))
        printf("% *d,% 4d", totals[5]-4, dev_major(st->st_rdev),
          dev_minor(st->st_rdev));
      else {
        print_with_h(tmp, st->st_size, 0);
        zprint(zap, "s", totals[5]+1, (unsigned long)tmp);
      }

      // print the time in the chosen style (default locale)
      {
        time_t t = st->st_mtime, now = time(0);
        char *st_name = TT.time_style ? TT.time_style : "locale", *fmt;
        int old_file;

        if (!strncmp(st_name, "posix-", 6)) st_name += 6;
        old_file = t > now || now-t > 15778476;
        tm = localtime(&t);
        if (!TT.time_style && TT.l>1) fmt = "full";
        else if (!strcmp(st_name, "full-iso")) fmt = "full";
        else if (!strcmp(st_name, "long-iso")) fmt = "%F %H:%M";
        else if (!strcmp(st_name, "iso")) fmt = old_file ? "%F " : "%m-%d %H:%M";
        else if (!strcmp(st_name, "locale"))
          fmt = old_file ? "%b %e  %Y" : "%b %e %H:%M";
        else {
          fmt = st_name+1;
          // "+RECENT\nOLD": the second format is for old files
          if (strchr(fmt, '\n')) {
            char *nl = strchr(fmt, '\n');

            fmt = old_file ? nl+1 : xstrndup(fmt, nl-fmt);
          }
        }
        if (!strcmp(fmt, "full")) {
          char *s = tmp+sprintf(tmp, "%04d-%02d-%02d %02d:%02d:%02d.%09d ",
            tm->tm_year+1900, tm->tm_mon+1, tm->tm_mday, tm->tm_hour,
            tm->tm_min, tm->tm_sec, (int)st->st_mtim.tv_nsec);

          strftime(s, sizeof(tmp)-(s-tmp), "%z", tm);
        } else {
          strftime(tmp, sizeof(tmp), fmt, tm);
          if (!*tmp && *fmt) strcpy(tmp, "?");
        }
        if (zap) strcpy(tmp, "?");
        printf(" %s ", tmp);
      }
    }

    if (FLAG(color)) {
      color = color_from_mode(st->st_mode);
      if (color) printf("\e[%d;%dm", color>>8, color&255);
    }

    ss = dt->name;
    if (TT.qstyle) {
      ss = quote_name(ss, TT.qstyle-1);
      fputs(ss, stdout);
      free(ss);
    } else {
      if (FLAG(Q)) putchar('"');
      crunch_str(&ss, INT_MAX, stdout, TT.escmore, crunch_qb);
      if (FLAG(Q)) putchar('"');
    }
    if (color) printf("\e[0m");

    if ((FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) && S_ISLNK(mode)) {
      printf(" -> ");
      if (!zap && FLAG(color)) {
        struct stat st2;

        if (fstatat(dirfd, dt->symlink, &st2, 0)) color = 256+31;
        else color = color_from_mode(st2.st_mode);

        if (color) printf("\e[%d;%dm", color>>8, color&255);
      }

      zprint(zap, "s", 0, (unsigned long)dt->symlink);
      if (!zap && color) printf("\e[0m");
    }

    if (et) xputc(et);
  }

  if (width || nd) xputc('\n');

  // Free directory entries, recursing first if necessary.

  for (ul = 0; ul<dtlen; free(sort[ul++])) {
    if (FLAG(d) || !S_ISDIR(sort[ul]->st.st_mode)) continue;

    // Recurse into dirs if at top of the tree or given -R
    if (!indir->parent || (FLAG(R) && dirtree_notdotdot(sort[ul])))
      listfiles(openat(dirfd, sort[ul]->name, 0), sort[ul]);
    free((void *)sort[ul]->extra);
  }
  free(sort);
  free(order);
  free(colof);
  free(colw);
  free(ew);
  if (dirfd != AT_FDCWD) close(dirfd);
}

void ls_main(void)
{
  char **s, *noargs[] = {".", 0};
  struct dirtree *dt;
  int dirvdir = 0;
  char *me;

  if (FLAG(full_time)) {
    toys.optflags |= FLAG_l;
    TT.l = 2;
  }
  if (TT.time) {
    char *w = TT.time;

    if (!strncmp(w, "posix-", 6)) w += 6;
    if (!strcmp(w, "atime") || !strcmp(w, "access") || !strcmp(w, "use"))
      toys.optflags |= FLAG_u;
    else if (!strcmp(w, "ctime") || !strcmp(w, "status"))
      toys.optflags |= FLAG_c;
    else if (strcmp(w, "mtime") && strcmp(w, "modification") &&
             strcmp(w, "birth") && strcmp(w, "creation")) {
      ls_error("invalid argument '%s' for '--time'\nValid arguments are:\n"
        "  - [posix-]atime, access, use\n  - [posix-]ctime, status\n"
        "  - [posix-]mtime, modification\n  - [posix-]birth, creation", TT.time);
      toys.exitval = 2;
      return;
    }
  }
  if (TT.time_style) {
    char *st = TT.time_style;

    if (!strncmp(st, "posix-", 6)) st += 6;
    if (*st != '+' && strcmp(st, "full-iso") && strcmp(st, "long-iso") &&
        strcmp(st, "iso") && strcmp(st, "locale")) {
      ls_error("invalid argument '%s' for 'time style'\nValid arguments are:\n"
        "  - [posix-]full-iso\n  - [posix-]long-iso\n  - [posix-]iso\n"
        "  - [posix-]locale\n  - +FORMAT (e.g., +%%H:%%M) for a 'date'-style format",
        TT.time_style);
      toys.exitval = 2;
      return;
    }
    if (!strcmp(st, "full-iso")) TT.l = 2;
    else if (!strcmp(st, "long-iso")) TT.l = 1;
  }

  // dir and vdir are ls with different defaults
  me = getbasename(toys.argv[0]);
  // (a single applet build lists dir and vdir first, error messages say ls)
  progname = me;
  if (*me == 'd' || *me == 'v') {
    int fmt = FLAG(1)||FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)||FLAG(m)||FLAG(x)||
              FLAG(C);

    toys.optflags |= FLAG_b;
    if (!fmt) toys.optflags |= *me == 'd' ? FLAG_C : FLAG_l;
    dirvdir = 1;
  }

  // Do we have an implied -1
  if (dirvdir) {
    if (FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) toys.optflags |= FLAG_1;
    if (TT.color) toys.optflags ^= FLAG_color;
  } else if (isatty(1)) {
    if (!FLAG(show_control_chars)) toys.optflags |= FLAG_b;
    if (FLAG(l)||FLAG(o)||FLAG(n)||FLAG(g)) toys.optflags |= FLAG_1;
    else if (!(FLAG(1)||FLAG(x)||FLAG(m))) toys.optflags |= FLAG_C;
  } else {
    if (!FLAG(m)) toys.optflags |= FLAG_1;
    if (TT.color) toys.optflags ^= FLAG_color;
  }

  // --quoting-style=WORD is -N, -b or -Q, or one of the quote_name() styles
  // (stored in TT.qstyle as the style plus one)
  if (TT.quoting_style) {
    char *styles[] = {"literal", "escape", "c", "locale", "shell",
      "shell-always", "shell-escape", "shell-escape-always"};
    int i, style;

    for (i = 0; i<ARRAY_LEN(styles); i++)
      if (!strcmp(TT.quoting_style, styles[i])) break;
    if (i==ARRAY_LEN(styles)) {
      ls_error("invalid argument '%s' for '--quoting-style'",
        TT.quoting_style);
      toys.exitval = 2;
      xexit();
    }
    toys.optflags &= ~(FLAG_N|FLAG_b|FLAG_Q);
    if (!i) toys.optflags |= FLAG_N;
    else if (i==1) toys.optflags |= FLAG_b;
    else if (i==2) toys.optflags |= FLAG_Q;
    else {
      style = (int []){Q_LOCALE, Q_NEEDED|Q_RAW, Q_ALWAYS|Q_RAW, Q_NEEDED,
        Q_ALWAYS}[i-3];
      TT.qstyle = style+1;
    }
  }

  // -N *doesn't* disable -q; you need --show-control-chars for that.
  if (FLAG(N)) toys.optflags &= ~FLAG_b;

  TT.screen_width = 80;
  if (FLAG(w) && TT.w) TT.screen_width = TT.w;
  else terminal_size(&TT.screen_width, NULL);
  if (TT.screen_width<2) TT.screen_width = 2;
  if (FLAG(b)) TT.escmore = " \\";
  if (FLAG(Q)) TT.escmore = "\\\"";

  // The optflags parsing infrastructure should really do this for us,
  // but currently it has "switch off when this is set", so "-dR" and "-Rd"
  // behave differently
  if (FLAG(d)) toys.optflags &= ~FLAG_R;

  // Iterate through command line arguments, collecting directories and files.
  // Non-absolute paths are relative to current directory. Top of tree is
  // a dummy node to collect command line arguments into pseudo-directory.
  TT.files = dirtree_add_node(0, 0, 0);
  TT.files->dirfd = AT_FDCWD;
  for (s = *toys.optargs ? toys.optargs : noargs; *s; s++) {
    int sym = !(FLAG(l)||FLAG(d)||FLAG(F)) || FLAG(L) || FLAG(H);

    dt = dirtree_add_node(0, *s, DIRTREE_STATLESS|DIRTREE_SYMFOLLOW*sym);

    // note: double_list->prev temporarily goes in dirtree->parent
    if (dt) {
      if (dt->again&DIRTREE_STATLESS) {
        ls_error("cannot access %s: %s", quote_name(*s, Q_ALWAYS),
          strerror(errno));
        toys.exitval = 2;
        free(dt);
      } else dlist_add_nomalloc((void *)&TT.files->child, (void *)dt);
    } else toys.exitval = 1;
  }

  // Convert double_list into dirtree.
  dlist_terminate(TT.files->child);
  for (dt = TT.files->child; dt; dt = dt->next) dt->parent = TT.files;

  // Display the files we collected
  listfiles(AT_FDCWD, TT.files);

  if (CFG_TOYBOX_FREE) free(TT.files);
}
