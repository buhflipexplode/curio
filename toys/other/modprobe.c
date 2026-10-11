/* SPDX-License-Identifier: 0BSD */
/* modprobe.c - Load and unload Linux kernel modules with dependencies.
 *
 * Copyright 2012 Madhur Verma <mad.flexi@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * No Standard.

USE_MODPROBE(NEWTOY(modprobe, "(first-time)C:S:(set-version)n(dry-run)d*b(use-blacklist)D(show-depends)s(syslog)v(verbose)q(quiet)r(remove)la(all)", TOYFLAG_SBIN))

config MODPROBE
  bool "modprobe"
  default y
  help
    usage: modprobe [-abDlnqrsv] [-d DIR] [-S VERSION] [-C CONFIG] [--first-time] MODULE [SYMBOL=VALUE...]

    Load or unload kernel modules, resolving aliases and dependencies.

    -a, --all            Load all MODULE arguments
    -b, --use-blacklist  Apply blacklist to module names on command line too
    -C CONFIG            Use CONFIG file or directory instead of /etc/modprobe.d
    -D, --show-depends   List dependencies of MODULE without loading
    -d DIR               Root directory prefix for /lib/modules/VERSION
    --first-time         Fail if MODULE is already loaded (or not loaded with -r)
    -l                   List matching modules in modules.dep
    -n, --dry-run        Do everything except actual kernel load/unload
    -q, --quiet          Suppress error messages
    -r, --remove         Remove MODULE(s) instead of loading
    -S, --set-version VERSION  Use VERSION instead of uname -r
    -s, --syslog         Report errors via syslog instead of stderr
    -v, --verbose        Print actions taken
*/

#define FOR_modprobe
#include "toys.h"

struct alias_rule {
  struct alias_rule *next;
  char *pattern;
  char *target;
};

struct opt_rule {
  struct opt_rule *next;
  char *name;
  char *opts;
};

#define MOD_ALOADED   0x0001
#define MOD_BLACKLIST 0x0002
#define MOD_FNDDEPMOD 0x0004
#define MOD_BUILTIN   0x0008
#define MOD_VISITING  0x0010
#define MOD_EMITTED   0x0020

struct module_s {
  uint32_t flags;
  char *name;
  char *filepath;
  char *opts;
  struct arg_list *deps;
  struct arg_list *pre_soft;
  struct arg_list *post_soft;
};

GLOBALS(
  struct arg_list *dirs;
  char *S, *C;

  struct arg_list *dbase[256];
  struct alias_rule *aliases, **alias_tail;
  struct opt_rule *raw_opts;
  struct arg_list *moddirs;
  char *cmdopts;
)

#define MODNAME_LEN 256

static void mod_err(const char *fmt, ...)
{
  va_list va;

  toys.exitval = 1;
  if (FLAG(q)) return;
  va_start(va, fmt);
  if (FLAG(s)) vsyslog(LOG_ERR, fmt, va);
  else verror_msg((char *)fmt, 0, va);
  va_end(va);
}

static void mod_perror(const char *fmt, ...)
{
  int err = errno;
  va_list va;

  toys.exitval = 1;
  if (FLAG(q)) return;
  va_start(va, fmt);
  if (FLAG(s)) {
    char buf[512];

    vsnprintf(buf, sizeof(buf), fmt, va);
    syslog(LOG_ERR, "%s: %s", buf, strerror(err));
  } else verror_msg((char *)fmt, err, va);
  va_end(va);
}

static void mod_info(const char *fmt, ...)
{
  va_list va;

  if (!FLAG(v)) return;
  va_start(va, fmt);
  if (FLAG(s)) vsyslog(LOG_INFO, fmt, va);
  else {
    vprintf(fmt, va);
    putchar('\n');
  }
  va_end(va);
}

// Normalize a module name or .ko path: basename, strip trailing .ko, '-' -> '_'.
// NEVER call this on alias patterns or modalias queries before fnmatch().
static char *norm_modname(const char *file, char *mod)
{
  const char *from, *end;
  size_t i, len;

  if (!file) return NULL;
  if (!mod) mod = xmalloc(MODNAME_LEN);

  from = getbasename((char *)file);
  len = strlen(from);
  if (len > 3 && !strcmp(from + len - 3, ".ko")) len -= 3;
  end = from + len;

  for (i = 0; i < MODNAME_LEN - 1 && from + i < end; i++)
    mod[i] = (from[i] == '-') ? '_' : from[i];
  mod[i] = '\0';
  return mod;
}

static char *add_opts(char *opts, const char *toadd)
{
  char *norm, *dst;
  const char *p;
  int in_quote = 0, prev_space = 1;
  char *res;

  if (!toadd) return opts;
  while (*toadd == ' ' || *toadd == '\t') toadd++;
  if (!*toadd) return opts;

  norm = dst = xmalloc(strlen(toadd) + 1);
  for (p = toadd; *p; p++) {
    if (*p == '"') {
      in_quote = !in_quote;
      *dst++ = *p;
      prev_space = 0;
    } else if (!in_quote && (*p == ' ' || *p == '\t')) {
      if (!prev_space) {
        *dst++ = ' ';
        prev_space = 1;
      }
    } else {
      *dst++ = *p;
      prev_space = 0;
    }
  }
  if (dst > norm && dst[-1] == ' ') dst--;
  *dst = '\0';

  if (!*norm) {
    free(norm);
    return opts;
  }
  if (!opts || !*opts) {
    free(opts);
    return norm;
  }
  res = xmprintf("%s %s", opts, norm);
  free(opts);
  free(norm);
  return res;
}

static void llist_add_head(struct arg_list **old, void *data)
{
  struct arg_list *node = xmalloc(sizeof(struct arg_list));

  node->arg = (char *)data;
  node->next = *old;
  *old = node;
}

static void llist_add_tail(struct arg_list **head, void *data)
{
  while (*head) head = &(*head)->next;
  *head = xzalloc(sizeof(struct arg_list));
  (*head)->arg = (char *)data;
}

static struct module_s *get_mod(const char *mod, int add)
{
  char name[MODNAME_LEN];
  struct module_s *modentry;
  struct arg_list *temp;
  unsigned i, hash = 0;

  norm_modname(mod, name);
  if (!name[0]) return NULL;
  for (i = 0; name[i]; i++) hash = (hash * 31) + (unsigned char)name[i];
  hash %= ARRAY_LEN(TT.dbase);
  for (temp = TT.dbase[hash]; temp; temp = temp->next) {
    modentry = (struct module_s *)temp->arg;
    if (!strcmp(modentry->name, name)) return modentry;
  }
  if (!add) return NULL;
  modentry = xzalloc(sizeof(*modentry));
  modentry->name = xstrdup(name);
  llist_add_head(&TT.dbase[hash], modentry);
  return modentry;
}

// Strip unquoted '#' comments and trim trailing whitespace.
static void strip_comment_and_trim(char *s)
{
  int in_quote = 0;
  char *p;
  size_t len;

  for (p = s; *p; p++) {
    if (*p == '"') in_quote = !in_quote;
    else if (*p == '#' && !in_quote) {
      *p = '\0';
      break;
    }
  }
  len = strlen(s);
  while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t'
      || s[len - 1] == '\r' || s[len - 1] == '\n'))
    s[--len] = '\0';
}

// Read logical line supporting '\' continuations and '#' comments anywhere.
// Returns 1 on logical line (may be empty -> skipped internally), 0 on EOF.
static int read_logical_line(FILE *fp, char **out)
{
  char *acc = NULL, *raw = NULL;
  size_t acc_len = 0, raw_cap = 0;
  ssize_t n;

  for (;;) {
    n = getline(&raw, &raw_cap, fp);
    if (n <= 0) {
      free(raw);
      if (acc) {
        strip_comment_and_trim(acc);
        char *lead = acc;
        while (*lead == ' ' || *lead == '\t') lead++;
        if (*lead) {
          char *res = xstrdup(lead);
          free(acc);
          *out = res;
          return 1;
        }
        free(acc);
      }
      return 0;
    }

    while (n > 0 && (raw[n - 1] == '\n' || raw[n - 1] == '\r')) raw[--n] = '\0';

    // Check if physical line is a pure comment line when not continuing
    if (!acc) {
      char *lead = raw;
      while (*lead == ' ' || *lead == '\t') lead++;
      if (!*lead || *lead == '#') continue;
    }

    // Check for trailing '\' continuation (only if not inside a '#' comment)
    int cont = 0;
    {
      int in_q = 0, saw_hash = 0;
      ssize_t k;
      for (k = 0; k < n; k++) {
        if (raw[k] == '"') in_q = !in_q;
        else if (raw[k] == '#' && !in_q) {
          saw_hash = 1;
          break;
        }
      }
      if (!saw_hash && n > 0 && raw[n - 1] == '\\') {
        raw[--n] = '\0';
        cont = 1;
      }
    }

    acc = xrealloc(acc, acc_len + (size_t)n + 1);
    memcpy(acc + acc_len, raw, (size_t)n + 1);
    acc_len += (size_t)n;

    if (!cont) {
      free(raw);
      raw = NULL;
      strip_comment_and_trim(acc);
      char *lead = acc;
      while (*lead == ' ' || *lead == '\t') lead++;
      if (!*lead) {
        free(acc);
        acc = NULL;
        acc_len = 0;
        continue;
      }
      *out = xstrdup(lead);
      free(acc);
      return 1;
    }
  }
}

static char *next_tok(char **p)
{
  char *s = *p, *start;

  while (*s == ' ' || *s == '\t') s++;
  if (!*s) {
    *p = s;
    return NULL;
  }
  start = s;
  while (*s && *s != ' ' && *s != '\t') s++;
  if (*s) *s++ = '\0';
  *p = s;
  return start;
}

static void parse_config_path(const char *path, int require_conf_ext);

static void parse_config_stream(FILE *fc, const char *filename)
{
  char *line = NULL;

  while (read_logical_line(fc, &line)) {
    char *cur = line, *cmd, *arg1;

    cmd = next_tok(&cur);
    if (!cmd) {
      free(line);
      continue;
    }

    if (!strcmp(cmd, "alias")) {
      char *arg2;
      arg1 = next_tok(&cur);
      arg2 = next_tok(&cur);
      if (arg1 && arg2) {
        struct alias_rule *ar = xzalloc(sizeof(*ar));
        ar->pattern = xstrdup(arg1);
        ar->target = norm_modname(arg2, NULL);
        *TT.alias_tail = ar;
        TT.alias_tail = &ar->next;
      }
    } else if (!strcmp(cmd, "options")) {
      arg1 = next_tok(&cur);
      while (*cur == ' ' || *cur == '\t') cur++;
      if (arg1 && *cur) {
        struct module_s *m = get_mod(arg1, 1);
        if (m) m->opts = add_opts(m->opts, cur);
        // Also save under raw name in case options targeted an alias
        if (strchr(arg1, '-') || strchr(arg1, ':')) {
          struct opt_rule *orule = xzalloc(sizeof(*orule));
          orule->name = xstrdup(arg1);
          orule->opts = xstrdup(cur);
          orule->next = TT.raw_opts;
          TT.raw_opts = orule;
        }
      }
    } else if (!strcmp(cmd, "blacklist")) {
      arg1 = next_tok(&cur);
      if (arg1) {
        struct module_s *m = get_mod(arg1, 1);
        if (m) m->flags |= MOD_BLACKLIST;
      }
    } else if (!strcmp(cmd, "softdep")) {
      arg1 = next_tok(&cur);
      if (arg1) {
        struct module_s *m = get_mod(arg1, 1);
        int mode = 0; // 1 = pre, 2 = post
        char *tok;

        while (m && (tok = next_tok(&cur))) {
          if (!strcmp(tok, "pre:")) mode = 1;
          else if (!strcmp(tok, "post:")) mode = 2;
          else if (!strncmp(tok, "pre:", 4) && tok[4]) {
            mode = 1;
            llist_add_tail(&m->pre_soft, xstrdup(tok + 4));
          } else if (!strncmp(tok, "post:", 5) && tok[5]) {
            mode = 2;
            llist_add_tail(&m->post_soft, xstrdup(tok + 5));
          } else if (mode == 1) {
            llist_add_tail(&m->pre_soft, xstrdup(tok));
          } else if (mode == 2) {
            llist_add_tail(&m->post_soft, xstrdup(tok));
          }
        }
      }
    } else if (!strcmp(cmd, "include")) {
      arg1 = next_tok(&cur);
      if (arg1) parse_config_path(arg1, 0);
    } else if (!strcmp(cmd, "install") || !strcmp(cmd, "remove")) {
      // Ignored in clean-room finit_module implementation
    } else if (!FLAG(q)) {
      error_msg("Invalid option %s found in file %s", cmd, filename);
      toys.exitval = 0; // Non-fatal config warning unless probe itself fails
    }

    free(line);
  }
}

static void parse_config_path(const char *path, int require_conf_ext)
{
  struct stat st;

  if (!path || stat(path, &st) < 0) return;
  if (S_ISREG(st.st_mode)) {
    FILE *fc;
    if (require_conf_ext) {
      const char *base = getbasename((char *)path);
      if (base[0] == '.' || !strend((char *)base, ".conf")) return;
    }
    fc = fopen(path, "r");
    if (fc) {
      parse_config_stream(fc, path);
      fclose(fc);
    }
  } else if (S_ISDIR(st.st_mode)) {
    struct dirent **namelist = NULL;
    int i, n = scandir(path, &namelist, NULL, alphasort);

    if (n < 0) return;
    for (i = 0; i < n; i++) {
      const char *dname = namelist[i]->d_name;
      if (dname[0] != '.' && strend((char *)dname, ".conf")) {
        char *sub = xmprintf("%s/%s", path, dname);
        parse_config_path(sub, 1);
        free(sub);
      }
      free(namelist[i]);
    }
    free(namelist);
  }
}

static void load_builtins(const char *moddir)
{
  char *p = xmprintf("%s/modules.builtin", moddir);
  FILE *fp = fopen(p, "r");
  char *line = NULL;

  free(p);
  if (!fp) return;
  while (read_logical_line(fp, &line)) {
    struct module_s *m = get_mod(line, 1);
    if (m) m->flags |= MOD_BUILTIN;
    free(line);
  }
  fclose(fp);
}

static void load_depfile(const char *moddir)
{
  char *p = xmprintf("%s/modules.dep", moddir);
  FILE *fp = fopen(p, "r");
  char *line = NULL;

  free(p);
  if (!fp) return;
  while (read_logical_line(fp, &line)) {
    char *colon = strchr(line, ':');
    if (colon) {
      struct module_s *m;
      char *rest, *tok;

      *colon = '\0';
      m = get_mod(line, 1);
      if (m && !(m->flags & MOD_FNDDEPMOD)) {
        m->flags |= MOD_FNDDEPMOD;
        m->filepath = (line[0] == '/') ? xstrdup(line)
                                       : xmprintf("%s/%s", moddir, line);
        rest = colon + 1;
        while ((tok = next_tok(&rest))) {
          char *dep_path = (tok[0] == '/') ? xstrdup(tok)
                                           : xmprintf("%s/%s", moddir, tok);
          llist_add_head(&m->deps, dep_path); // reversed so head is deepest dep
        }
      }
    }
    free(line);
  }
  fclose(fp);
}

static int list_modules(const char *moddir, const char *pattern)
{
  char *p = xmprintf("%s/modules.dep", moddir);
  FILE *fp = fopen(p, "r");
  char *line = NULL;
  int found = 0;

  free(p);
  if (!fp) return -1;
  while (read_logical_line(fp, &line)) {
    char *colon = strchr(line, ':');
    if (colon) {
      char *base, *dot;
      *colon = '\0';
      base = xstrdup(getbasename(line));
      dot = strend(base, ".ko");
      if (dot) *dot = '\0';
      if (!pattern || !fnmatch(pattern, base, 0) || !fnmatch(pattern, line, 0)) {
        puts(line);
        found = 1;
      }
      free(base);
    }
    free(line);
  }
  fclose(fp);
  return found ? 0 : -1;
}

static int rm_mod(const char *modname)
{
  char norm[MODNAME_LEN];

  if (!modname) return syscall(__NR_delete_module, NULL, O_NONBLOCK);
  norm_modname(modname, norm);
  return syscall(__NR_delete_module, norm, O_NONBLOCK);
}

static int ins_mod(const char *filepath, const char *flags)
{
  int fd = open(filepath, O_RDONLY | O_CLOEXEC);
  int rc;

  if (fd < 0) return -1;
  rc = syscall(__NR_finit_module, fd, flags ? flags : "", 0);
  if (rc && errno == ENOSYS) {
    off_t len = 0;
    char *buf = readfd(fd, NULL, &len);
    if (buf) {
      rc = syscall(__NR_init_module, buf, len, flags ? flags : "");
      free(buf);
    }
  }
  close(fd);
  return rc;
}

static char *collect_alias_opts(const char *raw_query)
{
  struct opt_rule *r;
  char *opts = NULL;

  if (!raw_query) return NULL;
  for (r = TT.raw_opts; r; r = r->next) {
    if (!strcmp(r->name, raw_query)) opts = add_opts(opts, r->opts);
  }
  return opts;
}

static char *add_cmdopt(char **argv)
{
  char *opt = NULL;

  while (*++argv) {
    char *var = *argv, *eq = strchr(var, '=');
    if (eq && strchr(eq + 1, ' ')) {
      char *quoted = xmprintf("%.*s\"%s\"", (int)(eq - var + 1), var, eq + 1);
      opt = add_opts(opt, quoted);
      free(quoted);
    } else {
      opt = add_opts(opt, var);
    }
  }
  return opt;
}

static int probe_query(const char *query, const char *extra_opts, int optional);

static int load_module_tree(struct module_s *m, const char *extra_opts,
                            int is_target)
{
  struct arg_list *al;
  char *options = NULL;

  if (m->flags & MOD_VISITING) return 0;
  if (!is_target && (m->flags & MOD_EMITTED)) return 0;
  if (m->flags & MOD_BUILTIN) {
    if (FLAG(D)) {
      if (!(m->flags & MOD_EMITTED)) {
        printf("builtin %s\n", m->name);
        m->flags |= MOD_EMITTED;
      }
      return 0;
    }
    if (is_target && FLAG(first_time)) {
      mod_err("module %s already in kernel (builtin)", m->name);
      return -1;
    }
    mod_info("builtin %s", m->name);
    return 0;
  }

  if (!(m->flags & MOD_FNDDEPMOD)) return -1;

  if (!FLAG(D) && is_target && FLAG(first_time) && (m->flags & MOD_ALOADED)) {
    mod_err("module %s already in kernel", m->name);
    return -1;
  }

  m->flags |= MOD_VISITING;

  // 1. Load pre: softdeps (best-effort)
  for (al = m->pre_soft; al; al = al->next)
    probe_query(al->arg, NULL, 1);

  // 2. Load hard dependencies recursively in bottom-up order
  for (al = m->deps; al; al = al->next) {
    struct module_s *dep = get_mod(al->arg, 1);
    if (!dep) continue;
    if (!(dep->flags & MOD_FNDDEPMOD) && !(dep->flags & MOD_BUILTIN)) {
      dep->flags |= MOD_FNDDEPMOD;
      dep->filepath = xstrdup(al->arg);
    }
    if (load_module_tree(dep, NULL, 0) < 0) {
      m->flags &= ~MOD_VISITING;
      return -1;
    }
  }

  // 3. Emit (-D) or insert this module
  options = add_opts(options, m->opts);
  if (is_target) {
    options = add_opts(options, extra_opts);
    options = add_opts(options, TT.cmdopts);
  }

  if (FLAG(D)) {
    if (!(m->flags & MOD_EMITTED)) {
      if (options && *options)
        printf("insmod %s %s\n", m->filepath, options);
      else
        printf("insmod %s\n", m->filepath);
      m->flags |= MOD_EMITTED;
    }
  } else if (m->flags & MOD_ALOADED) {
    mod_info("%s already loaded", m->filepath);
    m->flags |= MOD_EMITTED;
  } else if (FLAG(n)) {
    mod_info("insmod %s %s", m->filepath, options ? options : "");
    m->flags |= MOD_ALOADED | MOD_EMITTED;
  } else {
    errno = 0;
    int rc = ins_mod(m->filepath, options ? options : "");
    mod_info("insmod %s %s", m->filepath, options ? options : "");
    if (rc && errno == EEXIST && !FLAG(first_time)) rc = 0;
    if (rc) {
      mod_perror("can't load module %s (%s)", m->name, m->filepath);
      free(options);
      m->flags &= ~MOD_VISITING;
      return -1;
    }
    m->flags |= MOD_ALOADED | MOD_EMITTED;
  }
  free(options);

  // 4. Load post: softdeps (best-effort)
  for (al = m->post_soft; al; al = al->next)
    probe_query(al->arg, NULL, 1);

  m->flags &= ~MOD_VISITING;
  return 0;
}

static int remove_module_tree(struct module_s *m, int is_target)
{
  struct arg_list *al, *rev_deps = NULL;

  if (m->flags & MOD_BUILTIN) {
    if (is_target) mod_err("module %s is builtin", m->name);
    return -1;
  }
  if (!(m->flags & MOD_FNDDEPMOD) && !(m->flags & MOD_ALOADED)) {
    if (is_target) mod_err("module %s not found in modules.dep", m->name);
    return -1;
  }
  if (!(m->flags & MOD_ALOADED)) {
    if (is_target && FLAG(first_time)) {
      mod_err("module %s is not in kernel", m->name);
      return -1;
    }
    return 0;
  }

  if (FLAG(n) || FLAG(D)) {
    mod_info("rmmod %s", m->name);
    m->flags &= ~MOD_ALOADED;
  } else {
    if (rm_mod(m->name)) {
      if (is_target) {
        mod_perror("can't unload module %s", m->name);
        return -1;
      }
      return 0;
    }
    mod_info("rmmod %s", m->name);
    m->flags &= ~MOD_ALOADED;
  }

  // m->deps is stored reversed (deepest first); reverse back to top-down for unload
  for (al = m->deps; al; al = al->next) llist_add_head(&rev_deps, al->arg);
  for (al = rev_deps; al; al = al->next) {
    struct module_s *dep = get_mod(al->arg, 0);
    if (dep && (dep->flags & MOD_ALOADED)) remove_module_tree(dep, 0);
  }
  while (rev_deps) {
    struct arg_list *tmp = rev_deps;
    rev_deps = rev_deps->next;
    free(tmp);
  }
  return 0;
}

static int probe_query(const char *query, const char *extra_opts, int optional)
{
  struct module_s *direct = NULL;
  struct alias_rule *ar;
  int matched_alias = 0, ran_any = 0;

  if (!query || !*query) return 0;

  // Real module names never contain '/' or ':'.
  if (!strchr(query, '/') && !strchr(query, ':')) {
    direct = get_mod(query, 0);
    if (direct && ((direct->flags & MOD_BUILTIN)
        || (direct->flags & MOD_FNDDEPMOD)
        || (FLAG(r) && (direct->flags & MOD_ALOADED)))) {
      if (FLAG(b) && (direct->flags & MOD_BLACKLIST)) {
        mod_info("module %s is blacklisted", direct->name);
        return 0;
      }
      if (FLAG(r)) return remove_module_tree(direct, !optional);
      return load_module_tree(direct, extra_opts, !optional);
    }
  }

  // Otherwise match raw query against raw alias patterns with fnmatch()
  for (ar = TT.aliases; ar; ar = ar->next) {
    int match = !fnmatch(ar->pattern, query, 0);
    if (!match && !strchr(query, '/') && !strchr(query, ':')
        && !strchr(query, '.')) {
      // Plain identifier alias: allow '-' / '_' equivalence
      char qnorm[MODNAME_LEN], pnorm[MODNAME_LEN];
      norm_modname(query, qnorm);
      norm_modname(ar->pattern, pnorm);
      match = !fnmatch(pnorm, qnorm, 0);
    }
    if (!match) continue;

    matched_alias = 1;
    struct module_s *target = get_mod(ar->target, 1);
    if (!target) continue;
    if (!FLAG(r) && (target->flags & MOD_BLACKLIST)) {
      mod_info("alias target %s is blacklisted", target->name);
      continue;
    }
    char *aopts = collect_alias_opts(query);
    if (extra_opts) aopts = add_opts(aopts, extra_opts);

    ran_any = 1;
    if (FLAG(r)) remove_module_tree(target, !optional);
    else if (!(target->flags & (MOD_BUILTIN | MOD_FNDDEPMOD))) {
      if (!optional)
        mod_err("module %s not found in modules.dep", target->name);
    } else {
      load_module_tree(target, aopts, !optional);
    }
    free(aopts);
  }

  if (matched_alias) {
    if (!ran_any && !optional) {
      // All matching alias targets were blacklisted
      return 0;
    }
    return 0;
  }

  if (!optional) mod_err("module %s not found in modules.dep", query);
  return -1;
}

static void clear_emitted_flags(void)
{
  unsigned i;
  struct arg_list *al;

  for (i = 0; i < ARRAY_LEN(TT.dbase); i++) {
    for (al = TT.dbase[i]; al; al = al->next) {
      struct module_s *m = (struct module_s *)al->arg;
      m->flags &= ~(MOD_EMITTED | MOD_VISITING);
    }
  }
}

void modprobe_main(void)
{
  struct utsname uts;
  const char *kver;
  struct arg_list *d;
  FILE *fs;
  char *procline = NULL;

  TT.alias_tail = &TT.aliases;

  if (toys.optc < 1 && !FLAG(r) && !FLAG(l)) help_exit("missing module name");

  if (FLAG(s)) openlog("modprobe", 0, LOG_DAEMON);

  if (FLAG(r) && !toys.optc) {
    if (!FLAG(n) && !FLAG(D) && rm_mod(NULL)) mod_perror("rmmod");
    if (FLAG(s)) closelog();
    return;
  }

  uname(&uts);
  kver = TT.S ? TT.S : uts.release;

  if (!TT.dirs) {
    llist_add_tail(&TT.moddirs, xmprintf("/lib/modules/%s", kver));
  } else {
    for (d = TT.dirs; d; d = d->next) {
      char *root = xstrdup(d->arg);
      size_t rlen = strlen(root);
      while (rlen > 0 && root[rlen - 1] == '/') root[--rlen] = '\0';
      llist_add_tail(&TT.moddirs, xmprintf("%s/lib/modules/%s", root, kver));
      free(root);
    }
  }

  if (FLAG(l)) {
    for (d = TT.moddirs; d; d = d->next) {
      if (!list_modules(d->arg, toys.optc ? toys.optargs[0] : NULL)) {
        if (FLAG(s)) closelog();
        return;
      }
    }
    mod_err("no module found");
    if (FLAG(s)) closelog();
    return;
  }

  // Read /proc/modules to mark currently loaded modules
  fs = fopen("/proc/modules", "r");
  if (fs) {
    size_t cap = 0;
    while (getline(&procline, &cap, fs) > 0) {
      char *sp = strchr(procline, ' ');
      if (sp) {
        *sp = '\0';
        struct module_s *m = get_mod(procline, 1);
        if (m) m->flags |= MOD_ALOADED;
      }
    }
    free(procline);
    fclose(fs);
  }

  // Parse configuration files (/etc/modprobe.d or -C override)
  if (FLAG(C)) {
    parse_config_path(TT.C, 0);
  } else {
    parse_config_path("/etc/modprobe.conf", 0);
    parse_config_path("/etc/modprobe.d", 1);
  }

  // Parse module directory metadata files (all optional / non-fatal if missing)
  for (d = TT.moddirs; d; d = d->next) {
    char *p;

    load_builtins(d->arg);
    load_depfile(d->arg);

    p = xmprintf("%s/modules.softdep", d->arg);
    parse_config_path(p, 0);
    free(p);

    p = xmprintf("%s/modules.symbols", d->arg);
    parse_config_path(p, 0);
    free(p);

    p = xmprintf("%s/modules.alias", d->arg);
    parse_config_path(p, 0);
    free(p);
  }

  if (FLAG(a) || FLAG(r)) {
    char **argv;
    for (argv = toys.optargs; *argv; argv++) {
      clear_emitted_flags();
      probe_query(*argv, NULL, 0);
    }
  } else {
    TT.cmdopts = add_cmdopt(toys.optargs);
    probe_query(toys.optargs[0], NULL, 0);
    free(TT.cmdopts);
    TT.cmdopts = NULL;
  }

  if (FLAG(s)) closelog();
}
