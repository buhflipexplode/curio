/* pstree.c - display a tree of processes
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Written from the pstree(1) manual page and /proc (proc(5)); the output
 * layout was matched by running the reference program, not by reading its
 * source.

USE_PSTREE(NEWTOY(pstree, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config PSTREE
  bool "pstree"
  default y
  help
    usage: pstree [-acglnpsStTuUAGZ] [-h|-H PID] [-N TYPE] [-C TYPE] [PID|USER]

    Display a tree of processes, starting at PID (default 1) or at every
    process of USER that has a parent owned by somebody else.

    -a  Show command line arguments (a vertical tree)
    -A  ASCII line drawing (default); -U UTF-8, -G VT100 line drawing
    -c  Do not merge identical subtrees (implied by -a for processes)
    -g  Show process group ids (implies -c)
    -h  Highlight the current process and its ancestors
    -H  Highlight process PID and its ancestors
    -l  Do not truncate long lines
    -n  Sort by PID instead of by name
    -N  Namespace sort (accepted, ignored); -S namespace changes (ignored)
    -p  Show PIDs (implies -c)
    -s  Show the parents of the selected process
    -t  Show full thread names; -T hide threads
    -u  Show uid transitions
    -Z  Show the security context
    -V  Show the version
*/

#define FOR_pstree
#include "toys.h"
#include <getopt.h>

struct proc {
  int pid, ppid, pgid, thread, hl;
  uid_t uid;
  char *name, *trans, *ctx, **argv;
  int argc, empty, nkids, cap;
  struct proc *parent, **kids;
};

struct sb {
  char *s;
  int len, cap;
};

struct grp {
  struct proc *p;
  int count;
};

static struct {
  struct proc **all;
  int nall;
  int a, c, g, l, n, p, s, t, T, u, Z, style, width;
  struct sb line;
  char *bold, *plain;
} P;

// symbols: dash3, first-child, middle-child, last-child, bar
static char *syms[3][5] = {
  {"---", "-+-", "|-", "`-", "|"},
  {"───", "─┬─", "├─", "└─", "│"},
  {"\033(0\017qqq\033(B", "\033(0\017qwq\033(B", "\033(0\017tq\033(B",
   "\033(0\017mq\033(B", "\033(0\017x\033(B"},
};
#define DASH3 syms[P.style][0]
#define FIRST syms[P.style][1]
#define TEE syms[P.style][2]
#define LAST syms[P.style][3]
#define BAR syms[P.style][4]

static const char *usage_text =
"Usage: pstree [-acglpsStTuZ] [ -h | -H PID ] [ -n | -N type ]\n"
"              [ -A | -G | -U ] [ PID | USER ]\n"
"   or: pstree -V\n"
"\n"
"Display a tree of processes.\n"
"\n"
"  -a, --arguments     show command line arguments\n"
"  -A, --ascii         use ASCII line drawing characters\n"
"  -c, --compact-not   don't compact identical subtrees\n"
"  -C, --color=TYPE    color process by attribute\n"
"                      (age)\n"
"  -g, --show-pgids    show process group ids; implies -c\n"
"  -G, --vt100         use VT100 line drawing characters\n"
"  -h, --highlight-all highlight current process and its ancestors\n"
"  -H PID, --highlight-pid=PID\n"
"                      highlight this process and its ancestors\n"
"  -l, --long          don't truncate long lines\n"
"  -n, --numeric-sort  sort output by PID\n"
"  -N TYPE, --ns-sort=TYPE\n"
"                      sort output by this namespace type\n"
"                              (cgroup, ipc, mnt, net, pid, time, user, uts)\n"
"  -p, --show-pids     show PIDs; implies -c\n"
"  -s, --show-parents  show parents of the selected process\n"
"  -S, --ns-changes    show namespace transitions\n"
"  -t, --thread-names  show full thread names\n"
"  -T, --hide-threads  hide threads, show only processes\n"
"  -u, --uid-changes   show uid transitions\n"
"  -U, --unicode       use UTF-8 (Unicode) line drawing characters\n"
"  -V, --version       display version information\n"
"  -Z, --security-context\n"
"                      show security attributes\n"
"\n"
"  PID    start at this PID; default is 1 (init)\n"
"  USER   show only trees rooted at processes of this user\n";

static void sb_add(struct sb *sb, char *s)
{
  int len = strlen(s);

  if (sb->len+len+1 > sb->cap) {
    sb->cap = (sb->len+len+1)*2;
    sb->s = xrealloc(sb->s, sb->cap);
  }
  memcpy(sb->s+sb->len, s, len+1);
  sb->len += len;
}

// display columns of s, skipping escape sequences, counting UTF-8 characters
static int vw(char *s)
{
  int w = 0;

  for (; *s; s++) {
    if (*s == 033) {
      if (s[1] == '[') {
        s += 2;
        while (*s && !isalpha(*s)) s++;
        if (!*s) break;
      } else if (s[1] == '(' && s[2]) s += 2;
    } else if (*s == 017) continue;
    else if ((*s&0xc0) != 0x80) w++;
  }

  return w;
}

// print the pending line, cut to the terminal width
static void flush(void)
{
  char *s = P.line.s;

  if (!s) s = "";
  if (!P.l && vw(s) > P.width) {
    int w = 0;
    char *t;

    for (t = s; *t; t++) {
      if (*t == 033) {
        if (t[1] == '[') {
          while (t[1] && !isalpha(*t)) t++;
          continue;
        } else if (t[1] == '(' && t[2]) {
          t += 2;
          continue;
        }
      } else if (*t == 017) continue;
      else if ((*t&0xc0) == 0x80) continue;
      if (++w >= P.width) break;
    }
    // t is the character that would start column P.width
    while (t[1] && (t[1]&0xc0) == 0x80) t++;
    *t = 0;
    xprintf("%s+\n", s);
  } else xprintf("%s\n", s);
  P.line.len = 0;
  if (P.line.s) *P.line.s = 0;
}

static char *spaces(char *pre, int n, char *tail)
{
  return xmprintf("%s%*s%s", pre, n, "", tail);
}

// escape control characters and backslashes like pstree does
static char *escape(char *s, int len)
{
  struct sb sb = {0};
  char buf[8];
  int i;

  for (i = 0; i<len; i++) {
    unsigned char c = s[i];

    if (c == '\\') sb_add(&sb, "\\\\");
    else if (c < 32 || c == 127 || (c >= 128)) {
      sprintf(buf, "\\%03o", c);
      sb_add(&sb, buf);
    } else {
      buf[0] = c;
      buf[1] = 0;
      sb_add(&sb, buf);
    }
  }
  if (!sb.s) return xstrdup("");

  return sb.s;
}

static int proc_cmp(const void *a, const void *b)
{
  struct proc *x = *(struct proc **)a, *y = *(struct proc **)b;
  int rc = 0;

  if (!P.n) rc = strcmp(x->name, y->name);
  if (rc) return rc;

  return x->pid < y->pid ? -1 : x->pid > y->pid;
}

static int pid_cmp(const void *a, const void *b)
{
  struct proc *x = *(struct proc **)a, *y = *(struct proc **)b;

  return x->pid < y->pid ? -1 : x->pid > y->pid;
}

static void add_kid(struct proc *parent, struct proc *kid)
{
  if (parent->nkids == parent->cap) {
    parent->cap = parent->cap ? parent->cap*2 : 4;
    parent->kids = xrealloc(parent->kids, parent->cap*sizeof(*parent->kids));
  }
  parent->kids[parent->nkids++] = kid;
  kid->parent = parent;
}

static struct proc *find(int pid)
{
  struct proc key = {.pid = pid}, *k = &key, **r;

  r = bsearch(&k, P.all, P.nall, sizeof(*P.all), pid_cmp);

  return r ? *r : 0;
}

// read the process list from /proc
static void scan(void)
{
  DIR *dir = opendir("/proc");
  struct dirent *de;
  int cap = 0, ppid[1], i;

  if (!dir) perror_exit("/proc");
  while ((de = readdir(dir))) {
    char *s, *e, *cmd, path[64];
    struct proc *p;
    struct stat st;
    int fd, len, pid = atoi(de->d_name);

    if (pid < 1 || strspn(de->d_name, "0123456789") != strlen(de->d_name))
      continue;
    sprintf(path, "/proc/%d/stat", pid);
    if (!(s = readfile(path, toybuf, sizeof(toybuf)))) continue;
    if (!(s = strchr(s, '(')) || !(e = strrchr(s, ')'))) continue;
    p = xzalloc(sizeof(*p));
    p->pid = pid;
    p->name = escape(s+1, e-s-1);
    s = e+2;
    p->empty = *s == 'Z';
    if (sscanf(s, "%*c %d %d", &ppid[0], &p->pgid) != 2) {
      free(p);
      continue;
    }
    sprintf(path, "/proc/%d", pid);
    if (!stat(path, &st)) p->uid = st.st_uid;
    if (P.Z) {
      char *c;

      sprintf(path, "/proc/%d/attr/current", pid);
      c = readfile(path, toybuf, sizeof(toybuf));
      if (c) {
        c = xstrdup(c);
        len = strlen(c);
        while (len && isspace(c[len-1])) c[--len] = 0;
      } else c = xstrdup("");
      p->ctx = c;
    }

    // command line, without argv[0]
    sprintf(path, "/proc/%d/cmdline", pid);
    len = 0;
    cmd = 0;
    if ((fd = open(path, O_RDONLY)) != -1) {
      int got, cmdcap = 0;

      for (;;) {
        if (len+4096 > cmdcap) cmd = xrealloc(cmd, cmdcap += 8192);
        if ((got = read(fd, cmd+len, 4096)) <= 0) break;
        len += got;
        if (len > 1<<20) break;
      }
      close(fd);
    }
    if (!len) p->empty = 1;
    else {
      char *a = cmd, *end = cmd+len;

      // skip argv[0], then one entry per NUL terminated argument
      a += strnlen(a, end-a)+1;
      while (a < end) {
        int n = strnlen(a, end-a);

        p->argv = xrealloc(p->argv, (p->argc+1)*sizeof(char *));
        p->argv[p->argc++] = escape(a, n);
        a += n+1;
      }
    }
    free(cmd);

    if (P.nall == cap) {
      cap = cap ? cap*2 : 256;
      P.all = xrealloc(P.all, cap*sizeof(*P.all));
    }
    p->ppid = ppid[0];
    P.all[P.nall++] = p;
  }
  closedir(dir);

  qsort(P.all, P.nall, sizeof(*P.all), pid_cmp);
  for (i = 0; i<P.nall; i++) {
    struct proc *parent = P.all[i]->ppid ? find(P.all[i]->ppid) : 0;

    if (parent && parent != P.all[i]) add_kid(parent, P.all[i]);
  }

  // threads
  if (!P.T) {
    int n = P.nall;

    for (i = 0; i<n; i++) {
      struct proc *m = P.all[i];
      char path[64];
      DIR *td;

      sprintf(path, "/proc/%d/task", m->pid);
      if (!(td = opendir(path))) continue;
      while ((de = readdir(td))) {
        int tid = atoi(de->d_name);
        struct proc *t;

        if (tid < 1 || tid == m->pid) continue;
        t = xzalloc(sizeof(*t));
        t->pid = tid;
        t->pgid = m->pgid;
        t->uid = m->uid;
        t->thread = 1;
        t->ctx = m->ctx;
        t->name = 0;
        if (P.t) {
          char *c;

          sprintf(path, "/proc/%d/task/%d/comm", m->pid, tid);
          if ((c = readfile(path, toybuf, sizeof(toybuf)))) {
            int l = strlen(c);

            if (l && c[l-1] == '\n') l--;
            t->name = escape(c, l);
          }
          sprintf(path, "/proc/%d/task", m->pid);
        }
        if (!t->name) t->name = xstrdup(m->name);
        add_kid(m, t);
      }
      closedir(td);
    }
  }
}

// uid transition text for p
static void set_trans(struct proc *p)
{
  int i;

  if (P.u && p->parent && p->parent->uid != p->uid) {
    struct passwd *pw = getpwuid(p->uid);

    p->trans = pw ? xstrdup(pw->pw_name) : xmprintf("%u", p->uid);
  }
  for (i = 0; i<p->nkids; i++) set_trans(p->kids[i]);
}

static void sort_tree(struct proc *p)
{
  int i;

  if (p->nkids > 1) qsort(p->kids, p->nkids, sizeof(*p->kids), proc_cmp);
  for (i = 0; i<p->nkids; i++) sort_tree(p->kids[i]);
}

static int same(struct proc *a, struct proc *b)
{
  int i;

  if (P.c || a->thread != b->thread) return 0;
  if ((P.a || P.Z) && !a->thread) return 0;
  if (strcmp(a->name, b->name) || a->hl != b->hl) return 0;
  if (P.p && a->pid != b->pid) return 0;
  if (P.g && a->pgid != b->pgid) return 0;
  if ((a->trans != 0) != (b->trans != 0)) return 0;
  if (a->trans && strcmp(a->trans, b->trans)) return 0;
  if (a->ctx && strcmp(a->ctx, b->ctx ? : "")) return 0;
  if (a->nkids != b->nkids) return 0;
  for (i = 0; i<a->nkids; i++) if (!same(a->kids[i], b->kids[i])) return 0;

  return 1;
}

static int groups(struct proc *n, struct grp **out)
{
  struct grp *g = n->nkids ? xmalloc(n->nkids*sizeof(*g)) : 0;
  int i, j, ng = 0;

  for (i = 0; i<n->nkids; i++) {
    for (j = 0; j<ng; j++) if (same(g[j].p, n->kids[i])) break;
    if (j == ng) {
      g[ng].p = n->kids[i];
      g[ng++].count = 0;
    }
    g[j].count++;
  }
  *out = g;

  return ng;
}

// "name" or "{name}" plus the (pid,pgid,user) items
static char *label(struct proc *n, int cnt, int dash_a)
{
  struct sb items = {0}, out = {0};
  char buf[32], *s;

  if (P.p) {
    sprintf(buf, "%d", n->pid);
    sb_add(&items, buf);
  }
  if (P.g) {
    sprintf(buf, "%d", n->pgid);
    if (items.len) sb_add(&items, ",");
    sb_add(&items, buf);
  }
  if (n->trans) {
    if (items.len) sb_add(&items, ",");
    sb_add(&items, n->trans);
  }
  if (P.Z) {
    s = xmprintf("`%s'", n->ctx ? : "");
    if (items.len) sb_add(&items, ",");
    sb_add(&items, s);
    free(s);
  }

  if (n->hl && P.bold) sb_add(&out, P.bold);
  if (cnt > 1) {
    sprintf(buf, "%d*[", cnt);
    sb_add(&out, buf);
  }
  if (dash_a && n->empty && !n->thread) sb_add(&out, "(");
  if (n->thread) sb_add(&out, "{");
  sb_add(&out, n->name);
  if (n->thread) sb_add(&out, "}");
  if (items.len) {
    sb_add(&out, dash_a ? "," : "(");
    sb_add(&out, items.s);
    if (!dash_a) sb_add(&out, ")");
  }
  if (dash_a && n->empty && !n->thread) sb_add(&out, ")");
  if (n->hl && P.bold) sb_add(&out, P.plain);
  free(items.s);

  return out.s;
}

// the arguments of n as they fit into the line (width cw already used)
static char *fit_args(struct proc *n, int cw)
{
  struct sb sb = {0};
  int i, tot = 0, room = P.width-5-cw-1, kept = 0, used = 0;

  if (n->thread || n->empty || !n->argc) return 0;
  for (i = 0; i<n->argc; i++) tot += strlen(n->argv[i])+(i>0);
  if (P.l || tot <= room) {
    for (i = 0; i<n->argc; i++) {
      if (i) sb_add(&sb, " ");
      sb_add(&sb, n->argv[i]);
    }
    return sb.s;
  }
  for (i = 0; i<n->argc; i++) {
    int l = strlen(n->argv[i])+(i>0);

    if (used+l > room) break;
    used += l;
    kept++;
  }
  for (i = 0; i<kept; i++) {
    if (i) sb_add(&sb, " ");
    sb_add(&sb, n->argv[i]);
  }
  if (!kept) sb_add(&sb, "...");
  else {
    int rem = room-used, drop = strlen(n->argv[kept]);

    if (rem >= 19 && drop < 100) sb_add(&sb, " ");
    sb_add(&sb, "...");
  }

  return sb.s;
}

// plain horizontal tree; the current line is already started
static void draw(struct proc *n, int cnt, char *cont, char *closer)
{
  char *text = label(n, cnt, 0), *up, *nc;
  struct grp *g;
  int ng = groups(n, &g), w = vw(text), i;

  sb_add(&P.line, text);
  free(text);
  if (!ng) {
    if (cnt > 1) sb_add(&P.line, "]");
    sb_add(&P.line, closer);
    flush();
    return;
  }
  up = cnt > 1 ? xmprintf("]%s", closer) : xstrdup(closer);
  if (ng == 1) {
    sb_add(&P.line, DASH3);
    nc = spaces(cont, w+3, "");
    draw(g[0].p, g[0].count, nc, up);
    free(nc);
  } else for (i = 0; i<ng; i++) {
    int last = i == ng-1;

    if (!i) sb_add(&P.line, FIRST);
    else {
      char *pre = spaces(cont, w+1, last ? LAST : TEE);

      sb_add(&P.line, pre);
      free(pre);
    }
    if (last) nc = spaces(cont, w+3, "");
    else {
      char *t = xmprintf("%s ", BAR);

      nc = spaces(cont, w+1, t);
      free(t);
    }
    draw(g[i].p, g[i].count, nc, last ? up : "");
    free(nc);
  }
  free(up);
  free(g);
}

// vertical tree for -a
static void drawa(struct proc *n, int cnt, char *pfx, char *closer)
{
  char *text = label(n, cnt, P.a), *args, *up;
  struct grp *g;
  int ng = groups(n, &g), i;

  sb_add(&P.line, text);
  if (P.a && (args = fit_args(n, vw(P.line.s)))) {
    sb_add(&P.line, " ");
    sb_add(&P.line, args);
    free(args);
  }
  free(text);
  if (!ng) {
    if (cnt > 1) sb_add(&P.line, "]");
    sb_add(&P.line, closer);
    flush();
    return;
  }
  flush();
  up = cnt > 1 ? xmprintf("]%s", closer) : xstrdup(closer);
  for (i = 0; i<ng; i++) {
    int last = i == ng-1;
    char *np, *t;

    sb_add(&P.line, pfx);
    sb_add(&P.line, last ? LAST : TEE);
    if (last) np = xmprintf("%s%s", pfx, P.Z && !P.a ? "   " : "    ");
    else {
      t = xmprintf("%s%s", BAR, P.Z && !P.a ? "  " : "   ");
      np = xmprintf("%s%s", pfx, t);
      free(t);
    }
    drawa(g[i].p, g[i].count, np, last ? up : "");
    free(np);
  }
  free(up);
  free(g);
}

static void show(struct proc *n)
{
  P.line.len = 0;
  if (P.line.s) *P.line.s = 0;
  if (P.a) drawa(n, 1, "  ", "");
  else if (P.Z) drawa(n, 1, " ", "");
  else draw(n, 1, "", "");
}

static void mark_hl(int pid)
{
  struct proc *p = find(pid);

  for (; p; p = p->parent) p->hl = 1;
}

void pstree_main(void)
{
  static struct option lopts[] = {
    {"arguments", 0, 0, 'a'}, {"ascii", 0, 0, 'A'}, {"compact-not", 0, 0, 'c'},
    {"color", 1, 0, 'C'}, {"show-pgids", 0, 0, 'g'}, {"vt100", 0, 0, 'G'},
    {"highlight-all", 0, 0, 'h'}, {"highlight-pid", 1, 0, 'H'},
    {"long", 0, 0, 'l'}, {"numeric-sort", 0, 0, 'n'}, {"ns-sort", 1, 0, 'N'},
    {"show-pids", 0, 0, 'p'}, {"show-parents", 0, 0, 's'},
    {"ns-changes", 0, 0, 'S'}, {"thread-names", 0, 0, 't'},
    {"hide-threads", 0, 0, 'T'}, {"uid-changes", 0, 0, 'u'},
    {"unicode", 0, 0, 'U'}, {"version", 0, 0, 'V'},
    {"security-context", 0, 0, 'Z'}, {0, 0, 0, 0}
  };
  int c, hall = 0, hpid = 0, hset = 0, pid = 1, want_user = 0;
  uid_t uid = 0;
  struct proc *start, **roots = 0;
  char *term, *cols;
  int nroots = 0, i;
  struct winsize ws;

  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "aAcC:gGhH:lnN:pstTuUVSZ",
                          lopts, 0)) != -1) {
    if (c == 'a') P.a = 1;
    else if (c == 'A') P.style = 0;
    else if (c == 'c') P.c = 1;
    else if (c == 'C' || c == 'N' || c == 'S') continue;
    else if (c == 'g') P.g = 1;
    else if (c == 'G') P.style = 2;
    else if (c == 'h') hall = 1;
    else if (c == 'H') {
      char *e;

      hpid = strtol(optarg, &e, 10);
      if (*e || e == optarg) {
        fputs(usage_text, stderr);
        toys.exitval = 1;
        return;
      }
      hset = 1;
    } else if (c == 'l') P.l = 1;
    else if (c == 'n') P.n = 1;
    else if (c == 'p') P.p = 1;
    else if (c == 's') P.s = 1;
    else if (c == 't') P.t = 1;
    else if (c == 'T') P.T = 1;
    else if (c == 'u') P.u = 1;
    else if (c == 'U') P.style = 1;
    else if (c == 'V') {
      xputs("pstree (curio)");
      return;
    } else if (c == 'Z') P.Z = 1;
    else {
      fputs(usage_text, stderr);
      toys.exitval = 1;
      return;
    }
  }
  if (toys.optc+1-optind > 1) {
    fputs(usage_text, stderr);
    toys.exitval = 1;
    return;
  }
  if (optind < toys.optc+1) {
    char *arg = toys.argv[optind];

    if (arg[strspn(arg, "0123456789")] || !*arg) {
      struct passwd *pw = getpwnam(arg);

      if (!pw) {
        fprintf(stderr, "No such user name: %s\n", arg);
        toys.exitval = 1;
        xexit();
      }
      uid = pw->pw_uid;
      want_user = 1;
    } else pid = atoi(arg);
  }

  term = getenv("TERM");
  if ((hset || hall) && !term && hset) {
    fprintf(stderr, "TERM is not set\n");
    toys.exitval = 1;
    xexit();
  }
  if ((hset || hall) && term && *term && strcmp(term, "dumb")) {
    // bold/normal as the terminfo entry gives them (only the entry's
    // existence and the linux console's reset differ from the usual)
    char *dirs[] = {"/usr/share/terminfo", "/etc/terminfo", "/lib/terminfo",
                    "/usr/lib/terminfo"};
    int i, known = 0;

    for (i = 0; i<ARRAY_LEN(dirs); i++) {
      char *path = xmprintf("%s/%c/%s", dirs[i], *term, term);

      known |= !access(path, R_OK);
      free(path);
    }
    if (!known && hset) {
      fprintf(stderr, "Can't get terminal capabilities\n");
      toys.exitval = 1;
      xexit();
    }
    if (known) {
      P.bold = "\033[1m";
      P.plain = strcmp(term, "linux") ? "\033[0m" : "\033[m\017";
    }
  }

  if ((cols = getenv("COLUMNS")) && atoi(cols) > 0) P.width = atoi(cols);
  else if (!ioctl(1, TIOCGWINSZ, &ws) && ws.ws_col) P.width = ws.ws_col;
  else P.width = 132;

  scan();
  for (i = 0; i<P.nall; i++) {
    struct proc *p = P.all[i];

    if (!p->parent) set_trans(p);
  }
  for (i = 0; i<P.nall; i++) if (!P.all[i]->parent) sort_tree(P.all[i]);
  if (P.bold) {
    if (hall) mark_hl(getpid());
    if (hset) mark_hl(hpid);
  }

  if (want_user) {
    for (i = 0; i<P.nall; i++) {
      struct proc *p = P.all[i];

      if (p->uid != uid || (p->parent && p->parent->uid == uid)) continue;
      roots = xrealloc(roots, (nroots+1)*sizeof(*roots));
      roots[nroots++] = p;
    }
    if (nroots > 1) qsort(roots, nroots, sizeof(*roots), proc_cmp);
    for (i = 0; i<nroots; i++) {
      struct proc *saved = roots[i]->parent;

      if (i) xputc('\n');
      roots[i]->parent = 0;
      show(roots[i]);
      roots[i]->parent = saved;
    }
    return;
  }

  if (!(start = find(pid))) return;
  if (P.s && start->parent) {
    struct proc *p, *prev = start;

    // keep only the chain of ancestors above start
    for (p = start->parent; p; prev = p, p = p->parent) {
      struct proc **k = xmalloc(sizeof(*k));

      k[0] = prev;
      p->kids = k;
      p->nkids = 1;
      p->cap = 1;
      start = p;
    }
  }
  show(start);
}
