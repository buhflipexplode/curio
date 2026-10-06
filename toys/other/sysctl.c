/* sysctl.c - A utility to read and manipulate the sysctl parameters.
 *
 * Copyright 2014 Bilal Qureshi <bilal.jmi@gmail.com>
 * Copyright 2014 Kyungwan Han <asura321@gmail.com>
 * SPDX-License-Identifier: 0BSD
 *
 * Phase 3: options and messages follow the procps-ng sysctl(8) manual page
 * and were checked against the reference program's behaviour, not its
 * source.

USE_SYSCTL(NEWTOY(sysctl, 0, TOYFLAG_SBIN|TOYFLAG_NOHELP|TOYFLAG_LINEBUF))

config SYSCTL
  bool "sysctl"
  default y
  help
    usage: sysctl [-aAXbeNnqw] [-r REGEX] [-p [FILE]|--system] [KEY[=VALUE]...]

    Read/write system control data (under /proc/sys).

    -a  Show all values (also -A, -X); --deprecated includes old keys
    -b  Print values without a newline
    -e  Ignore unknown keys
    -N  Print key names only
    -n  Print values only
    -p  Read values from FILE (default /etc/sysctl.conf; also --load, -f)
    -q  Do not echo the value after a write
    -r  Only keys matching the regular expression (--pattern)
    -w  Write a value (KEY=VALUE); an argument with = is always written
    --dry-run  Show what would be written without writing
    --system   Read the system configuration directories
*/

#define FOR_sysctl
#include "toys.h"
#include <getopt.h>

static const char *usage_text =
"\n"
"Usage:\n"
" sysctl [options] [variable[=value] ...]\n"
"\n"
"Options:\n"
"  -a, --all            display all variables\n"
"  -A                   alias of -a\n"
"  -X                   alias of -a\n"
"      --deprecated     include deprecated parameters to listing\n"
"      --dry-run        Print the key and values but do not write\n"
"  -b, --binary         print value without new line\n"
"  -e, --ignore         ignore unknown variables errors\n"
"  -N, --names          print variable names without values\n"
"  -n, --values         print only values of the given variable(s)\n"
"  -p, --load[=<file>]  read values from file\n"
"  -f                   alias of -p\n"
"      --system         read values from all system directories\n"
"  -r, --pattern <expression>\n"
"                       select setting that match expression\n"
"  -q, --quiet          do not echo variable set\n"
"  -w, --write          enable writing a value to variable\n"
"  -o                   does nothing\n"
"  -x                   does nothing\n"
"  -d                   alias of -h\n"
"\n"
" -h, --help     display this help and exit\n"
" -V, --version  output version information and exit\n"
"\n"
"For more details see sysctl(8).\n";

static struct {
  int a, b, e, N, n, q, w, deprecated, dry, pattern, pgiven;
  regex_t re;
} S;

static int cmp_str(const void *a, const void *b)
{
  return strcmp(*(char **)a, *(char **)b);
}

// the file below /proc/sys for a key (dots and slashes: whichever comes
// first is the separator, the other is a literal character)
static char *key_path(char *key)
{
  char *p = xmprintf("/proc/sys/%s", key), *s;
  char *dot = strchr(key, '.'), *slash = strchr(key, '/');
  int swap = dot && (!slash || dot < slash);

  if (swap) for (s = p+10; *s; s++) *s = *s == '.' ? '/' : *s == '/' ? '.' : *s;

  return p;
}

// display name: the path below /proc/sys with dots
static char *display_name(char *path)
{
  char *name = xstrdup(path+10), *s;

  for (s = name; *s; s++) if (*s == '/') *s = '.';

  return name;
}

static int is_deprecated(char *name)
{
  return (strstr(name, ".base_reachable_time") && !strstr(name, "_ms")) ||
    (strstr(name, ".retrans_time") && !strstr(name, "_ms"));
}

static int dir_rc, walking;

static void show_file(char *path, char *name)
{
  char *val, *line, *next;
  int len;
  struct stat st;

  if (walking && strstr(path+10, "//"))
    fprintf(stderr, "sysctl: separators should not be repeated: %s\n",
            strstr(path+10, "//"));
  if (!stat(path, &st) && !(st.st_mode&0444)) return;
  if (S.N && !S.n && !S.b) {
    printf("%s\n", name);
    return;
  }
  if (!(val = readfile(path, 0, 0))) {
    if (errno == EACCES || errno == EPERM) {
      fprintf(stderr, "sysctl: permission denied on key '%s'\n", name);
      dir_rc = 1;
    } else if (errno != EIO && errno != EINVAL)
      fprintf(stderr, "sysctl: reading key \"%s\": %s\n", name, strerror(errno));
    return;
  }
  len = strlen(val);
  while (len && val[len-1] == '\n') val[--len] = 0;
  // a value of several lines is shown as several entries
  for (line = val; line; line = next) {
    next = strchr(line, '\n');
    if (next) *next++ = 0;
    if (S.b) fputs(line, stdout);
    else if (S.N) printf("%s\n", name);
    else if (S.n) printf("%s\n", line);
    else printf("%s = %s\n", name, line);
  }
  free(val);
}

static void walk(char *path)
{
  struct stat st;
  char *name;

  if (stat(path, &st)) return;
  if (S_ISDIR(st.st_mode)) {
    DIR *dir = opendir(path);
    struct dirent *de;
    char **names = 0;
    int n = 0, i;

    if (!dir) return;
    while ((de = readdir(dir))) {
      if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
      names = xrealloc(names, (n+1)*sizeof(char *));
      names[n++] = xstrdup(de->d_name);
    }
    closedir(dir);
    if (n > 1) qsort(names, n, sizeof(char *), cmp_str);
    for (i = 0; i<n; i++) {
      char *sub = xmprintf("%s/%s", path, names[i]);

      walk(sub);
      free(sub);
      free(names[i]);
    }
    free(names);
    return;
  }
  if (!S_ISREG(st.st_mode)) return;
  name = display_name(path);
  if (strstr(path, "stat_refresh")) goto out;
  if (!S.deprecated && is_deprecated(name)) goto out;
  if (S.pattern && regexec(&S.re, name, 0, 0, 0)) goto out;
  show_file(path, name);
out:
  free(name);
}

// read or write one KEY[=VALUE]; returns nonzero on error
static int do_key(char *arg, char *file, int line)
{
  char *eq = strchr(arg, '='), *key, *path, *name;
  int rc = 0, ignore = 0;
  struct stat st;

  if (*arg == '-' && file) {
    ignore = 1;
    arg++;
    eq = strchr(arg, '=');
  }
  ignore = 0;
  key = eq ? xstrndup(arg, eq-arg) : xstrdup(arg);
  if (!*key) {
    fprintf(stderr, "sysctl: \"\" is an unknown key\n");
    free(key);

    return 255;
  }
  {
    // trim blanks around the key and the value
    char *k = key+strlen(key);

    while (k > key && isspace(k[-1])) *--k = 0;
    for (k = key; isspace(*k); k++);
    if (k != key) memmove(key, k, strlen(k)+1);
  }
  {
    char *rep = strstr(key, "..");

    if (!rep) rep = strstr(key, "//");
    if (rep && rep[2]) fprintf(stderr, "sysctl: separators should not be repeated: %s\n", rep);
    else if (rep) fprintf(stderr, "sysctl: separators should not be repeated: %s\n", rep);
  }
  path = key_path(key);
  name = display_name(path);
  if (stat(path, &st)) {
    if (!S.e && !ignore)
      fprintf(stderr, "sysctl: cannot stat %s: %s\n", path, strerror(errno));
    rc = S.e || ignore ? 0 : 1;
    goto out;
  }
  if (eq) {
    char *val = eq+1;
    int fd, len;

    while (isspace(*val)) val++;
    len = strlen(val);
    while (len && isspace(val[len-1])) val[--len] = 0;
    if (S.dry) {
      printf(S.n ? "%s\n" : "%s = %s\n", S.n ? val : name, val);
      goto out;
    }
    if ((fd = open(path, O_WRONLY)) < 0 || dprintf(fd, "%s\n", val) < 0) {
      int err = errno;

      if (fd >= 0) close(fd);
      if ((err == EACCES || err == EROFS) && (st.st_mode&0222)) {
        fprintf(stderr, "sysctl: permission denied on key \"%s\"\n", name);
        rc = 1;
      } else if (err == EACCES || err == EPERM || err == EROFS) {
        fprintf(stderr, "sysctl: setting key \"%s\": Operation not permitted\n", name);
      } else {
        fprintf(stderr, "sysctl: setting key \"%s\": %s\n", name, strerror(err));
        rc = 1;
      }
      goto out;
    }
    if (fd >= 0) close(fd);
    if (!S.q) printf(S.n ? "%s\n" : "%s = %s\n", S.n ? val : name, val);
  } else if (S_ISDIR(st.st_mode)) {
    dir_rc = 0;
    walking = 1;
    walk(path);
    walking = 0;
    rc = dir_rc;
  }
  else {
    show_file(path, name);
  }
out:
  free(key);
  free(path);
  free(name);
  (void)line;

  return rc;
}

static int load_file(char *file)
{
  FILE *fp = !strcmp(file, "-") ? stdin : fopen(file, "r");
  char *line = 0;
  size_t cap = 0;
  int lineno = 0, rc = 0;

  if (!fp) {
    fprintf(stderr, "sysctl: cannot open \"%s\": %s\n", file, strerror(errno));
    return 1;
  }
  while (getline(&line, &cap, fp) > 0) {
    char *s = line;
    int len = strlen(s);

    lineno++;
    while (len && isspace(s[len-1])) s[--len] = 0;
    while (isspace(*s)) s++;
    if (!*s || *s == '#' || *s == ';') continue;
    if (!strchr(s, '=')) {
      fprintf(stderr, "sysctl: %s(%d): invalid syntax, continuing...\n", file,
              lineno);
      continue;
    }
    if (do_key(s, file, lineno)) rc = 1;
  }
  free(line);
  if (fp != stdin) fclose(fp);

  return rc;
}

static int system_files(void)
{
  static char *dirs[] = {"/etc/sysctl.d", "/run/sysctl.d",
    "/usr/local/lib/sysctl.d", "/usr/lib/sysctl.d", "/lib/sysctl.d"};
  char **names = 0, **paths = 0;
  int n = 0, i, d, rc = 0;

  for (d = 0; d<ARRAY_LEN(dirs); d++) {
    DIR *dir = opendir(dirs[d]);
    struct dirent *de;

    if (!dir) continue;
    while ((de = readdir(dir))) {
      int len = strlen(de->d_name), dup = 0;

      if (len < 6 || strcmp(de->d_name+len-5, ".conf")) continue;
      for (i = 0; i<n; i++) if (!strcmp(names[i], de->d_name)) dup = 1;
      if (dup) continue;
      names = xrealloc(names, (n+1)*sizeof(char *));
      paths = xrealloc(paths, (n+1)*sizeof(char *));
      names[n] = xstrdup(de->d_name);
      paths[n++] = xmprintf("%s/%s", dirs[d], de->d_name);
    }
    closedir(dir);
  }
  // sort by file name
  for (i = 0; i<n; i++) {
    int j;

    for (j = i+1; j<n; j++) if (strcmp(names[j], names[i]) < 0) {
      char *t = names[i];

      names[i] = names[j];
      names[j] = t;
      t = paths[i];
      paths[i] = paths[j];
      paths[j] = t;
    }
  }
  for (i = 0; i<n; i++) {
    if (!S.q) printf("* Applying %s ...\n", paths[i]);
    if (load_file(paths[i])) rc = 1;
  }
  if (!access("/etc/sysctl.conf", R_OK)) {
    if (!S.q) printf("* Applying /etc/sysctl.conf ...\n");
    if (load_file("/etc/sysctl.conf")) rc = 1;
  }

  return rc;
}

void sysctl_main(void)
{
  static struct option lopts[] = {
    {"all", 0, 0, 'a'}, {"deprecated", 0, 0, 1}, {"dry-run", 0, 0, 2},
    {"binary", 0, 0, 'b'}, {"ignore", 0, 0, 'e'}, {"names", 0, 0, 'N'},
    {"values", 0, 0, 'n'}, {"load", 2, 0, 'p'}, {"system", 0, 0, 3},
    {"pattern", 1, 0, 'r'}, {"quiet", 0, 0, 'q'}, {"write", 0, 0, 'w'},
    {"help", 0, 0, 'h'}, {"version", 0, 0, 'V'}, {0, 0, 0, 0}
  };
  int c, load = 0, system = 0, i, rc = 0, help = 0;
  char *file = 0;

  optind = 1;
  while ((c = getopt_long(toys.optc+1, toys.argv, "aAXbeNnp::fr:qwoxdhV", lopts, 0)) != -1) {
    switch (c) {
      case 'a': case 'A': case 'X': S.a = 1; break;
      case 1: S.deprecated = 1; break;
      case 2: S.dry = 1; break;
      case 'b': S.b = 1; break;
      case 'e': S.e = 1; break;
      case 'N': S.N = 1; break;
      case 'n': S.n = 1; break;
      case 'p': load = 1; if (optarg) file = optarg; break;
      case 'f': load = 1; break;
      case 3: system = 1; break;
      case 'r': {
        int e = regcomp(&S.re, optarg, REG_EXTENDED|REG_NOSUB);

        S.pgiven = 1;
        if (!e) S.pattern = 1;
        break;
      }
      case 'q': S.q = 1; break;
      case 'w': S.w = 1; break;
      case 'o': case 'x': break;
      case 'd': case 'h': help = 1; break;
      case 'V': xputs("sysctl from curio"); return;
      default:
        fputs(usage_text, stdout);
        return;
    }
  }
  if (help) {
    fputs(usage_text, stdout);
    return;
  }
  if (system) {
    toys.exitval = system_files();
    return;
  }
  if (load) {
    if (file && load_file(file)) toys.exitval = 1;
    if (!file && optind >= toys.optc+1)
      toys.exitval = load_file("/etc/sysctl.conf");
    for (i = toys.optc; i>=optind; i--)
      if (load_file(toys.argv[i])) toys.exitval = 1;
    return;
  }
  if (S.pgiven && !S.a && optind < toys.optc+1) return;
  if (S.a) {
    walk("/proc/sys");
    return;
  }
  if (optind >= toys.optc+1) {
    if (toys.optc > 0) {
      fprintf(stderr, "sysctl: no variables specified\nTry `sysctl --help' for more information.\n");
      toys.exitval = 1;
    } else {
      fputs(usage_text, stderr);
      toys.exitval = 1;
    }
    return;
  }
  for (i = optind; i<toys.optc+1; i++) {
    char *arg = toys.argv[i];

    if (S.w && !strchr(arg, '=')) {
      fprintf(stderr, "sysctl: command line(%d): invalid syntax, continuing...\n",
              i-optind);
      rc = 1;
      continue;
    }
    if ((c = do_key(arg, 0, 0))) rc = c;
  }
  toys.exitval = rc;
}
