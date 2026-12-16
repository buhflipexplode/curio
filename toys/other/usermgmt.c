/* usermgmt.c - useradd, usermod, userdel, groupadd, groupdel
 *
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 * SPDX-License-Identifier: 0BSD

USE_USERADD(NEWTOY(useradd, "<1>1m(create-home)M(no-create-home)r(system)g(gid):G(groups):s(shell):u(uid)#<0>2147483647d(home-dir):c(comment):[-mM]", TOYFLAG_NEEDROOT|TOYFLAG_UMASK|TOYFLAG_SBIN))
USE_USERMOD(NEWTOY(usermod, "<1>1o(non-unique)a(append)m(move-home)L(lock)U(unlock)u(uid)#<0>2147483647G(groups):g(gid):s(shell):l(login):d(home):c(comment):[-LU]", TOYFLAG_NEEDROOT|TOYFLAG_SBIN))
USE_USERDEL(NEWTOY(userdel, "<1>1r(remove)f(force)", TOYFLAG_NEEDROOT|TOYFLAG_SBIN))
USE_GROUPADD(NEWTOY(groupadd, "<1>1r(system)f(force)g(gid)#<0>2147483647", TOYFLAG_NEEDROOT|TOYFLAG_SBIN))
USE_GROUPDEL(NEWTOY(groupdel, "<1>1f(force)", TOYFLAG_NEEDROOT|TOYFLAG_SBIN))

config USERADD
  bool "useradd"
  default y
  help
    usage: useradd [-mMr] [-g GROUP] [-G GROUPS] [-s SHELL] [-u UID] [-d HOME] [-c COMMENT] USER

    Create a new user account.

    -c COMMENT  GECOS comment field
    -d HOME     Home directory path
    -g GROUP    Primary group name or numeric GID
    -G GROUPS   Comma-separated supplementary groups
    -m          Create home directory
    -M          Do not create home directory
    -r          Create a system account (UID 100-999)
    -s SHELL    Login shell (default /bin/sh)
    -u UID      Explicit numeric UID

config USERMOD
  bool "usermod"
  default y
  help
    usage: usermod [-amoLU] [-u UID] [-g GROUP] [-G GROUPS] [-s SHELL] [-l NEWNAME] [-d HOME] [-c COMMENT] USER

    Modify an existing user account.

    -a          Append to supplementary groups (with -G)
    -c COMMENT  Change GECOS comment field
    -d HOME     Change home directory
    -g GROUP    Change primary group name or GID
    -G GROUPS   Set supplementary groups (comma-separated)
    -l NEWNAME  Rename login name
    -L          Lock password
    -m          Move existing home directory (with -d)
    -o          Allow non-unique UID (with -u)
    -s SHELL    Change login shell
    -u UID      Change numeric user ID
    -U          Unlock password

config USERDEL
  bool "userdel"
  default y
  help
    usage: userdel [-rf] USER

    Delete a user account.

    -f  Force removal
    -r  Remove home directory and mail spool

config GROUPADD
  bool "groupadd"
  default y
  help
    usage: groupadd [-rf] [-g GID] GROUP

    Create a new group.

    -f      Exit 0 if group already exists
    -g GID  Explicit numeric GID
    -r      Create a system group (GID 100-999)

config GROUPDEL
  bool "groupdel"
  default y
  help
    usage: groupdel [-f] GROUP

    Delete a group.

    -f  Delete even if primary group of a user
*/

#define FOR_useradd
#include "toys.h"

GLOBALS(
  union {
    struct {
      char *c, *d;
      long u;
      char *s, *G, *g;
    } ua;
    struct {
      char *c, *d, *l, *s, *g, *G;
      long u;
    } um;
    struct {
      long g;
    } ga;
  };
)

static int valid_acct_name(const char *s)
{
  const char *p;

  if (!s || !*s || strlen(s) > 64) return 0;
  if (*s == '-' || *s == '.') return 0;
  for (p = s; *p; p++) {
    if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '-' || *p == '.'))
      return 0;
  }
  return 1;
}

static void atomic_replace_lines(const char *path, char **lines, int nlines, mode_t defmode)
{
  struct stat st;
  mode_t mode = defmode;
  char *tmp = xmprintf("%s.XXXXXX", path);
  int fd, i;
  FILE *fp;

  if (!stat(path, &st)) mode = st.st_mode & 0777;
  if ((fd = mkstemp(tmp)) < 0) perror_exit("mkstemp %s", path);
  fchmod(fd, mode);
  if (!(fp = fdopen(fd, "w"))) perror_exit("fdopen %s", path);
  for (i = 0; i < nlines; i++) {
    if (fputs(lines[i], fp) == EOF) perror_exit("write %s", path);
    if (!*lines[i] || lines[i][strlen(lines[i]) - 1] != '\n') fputc('\n', fp);
  }
  if (fflush(fp) || fsync(fd) || fclose(fp)) perror_exit("save %s", path);
  if (rename(tmp, path)) perror_exit("rename %s", path);
  free(tmp);
}

static int read_all_lines(const char *path, char ***out_lines)
{
  FILE *fp = fopen(path, "r");
  char **lines = NULL, *line = NULL;
  size_t cap = 0;
  ssize_t n;
  int count = 0;

  if (!fp) {
    *out_lines = NULL;
    return -1;
  }
  while ((n = getline(&line, &cap, fp)) > 0) {
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    lines = xrealloc(lines, (count + 1) * sizeof(*lines));
    lines[count++] = xstrdup(line);
  }
  free(line);
  fclose(fp);
  *out_lines = lines;
  return count;
}

static void free_lines(char **lines, int n)
{
  int i;
  for (i = 0; i < n; i++) free(lines[i]);
  free(lines);
}

static int line_matches_key(const char *line, const char *key)
{
  size_t klen = strlen(key);
  return !strncmp(line, key, klen) && line[klen] == ':';
}

static void db_upsert(const char *path, const char *key, const char *newline,
                      mode_t defmode, int optional)
{
  char **lines = NULL;
  int n = read_all_lines(path, &lines), i, found = 0;

  if (n < 0) {
    if (optional) return;
    n = 0;
  }
  for (i = 0; i < n; i++) {
    if (line_matches_key(lines[i], key)) {
      free(lines[i]);
      lines[i] = xstrdup(newline);
      found = 1;
      break;
    }
  }
  if (!found) {
    lines = xrealloc(lines, (n + 1) * sizeof(*lines));
    lines[n++] = xstrdup(newline);
  }
  atomic_replace_lines(path, lines, n, defmode);
  free_lines(lines, n);
}

static void db_delete(const char *path, const char *key, mode_t defmode, int optional)
{
  char **lines = NULL;
  int n = read_all_lines(path, &lines), i, o = 0;

  if (n < 0) {
    if (optional) return;
    return;
  }
  for (i = 0; i < n; i++) {
    if (line_matches_key(lines[i], key)) {
      free(lines[i]);
      continue;
    }
    lines[o++] = lines[i];
  }
  atomic_replace_lines(path, lines, o, defmode);
  free_lines(lines, o);
}

static int group_has_member(const char *members, const char *user)
{
  size_t ulen = strlen(user);
  const char *p = members;

  while (p && *p) {
    const char *c = strchr(p, ',');
    size_t len = c ? (size_t)(c - p) : strlen(p);
    if (len == ulen && !strncmp(p, user, ulen)) return 1;
    p = c ? c + 1 : NULL;
  }
  return 0;
}

static char *group_edit_members(const char *members, const char *user,
                                const char *newname, int mode)
{
  // mode: 1=add user, 0=remove user, 2=rename user->newname
  char *copy = xstrdup(members ? members : ""), *tok, *save = NULL;
  char *res = xstrdup("");
  int present = 0;

  for (tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    const char *emit = tok;
    if (!strcmp(tok, user)) {
      present = 1;
      if (mode == 0) continue;
      if (mode == 2) emit = newname;
    }
    if (*res) {
      char *tmp = xmprintf("%s,%s", res, emit);
      free(res);
      res = tmp;
    } else {
      free(res);
      res = xstrdup(emit);
    }
  }
  free(copy);
  if (mode == 1 && !present) {
    if (*res) {
      char *tmp = xmprintf("%s,%s", res, user);
      free(res);
      res = tmp;
    } else {
      free(res);
      res = xstrdup(user);
    }
  }
  return res;
}

static void group_file_edit(const char *path, const char *gname,
                            const char *user, const char *newname,
                            int mode, int optional)
{
  // If gname != NULL, edit only that group; if gname == NULL, edit all groups.
  char **lines = NULL;
  int n = read_all_lines(path, &lines), i, changed = 0;

  if (n < 0) {
    if (optional) return;
    perror_exit("open %s", path);
  }
  for (i = 0; i < n; i++) {
    char *last = strrchr(lines[i], ':');
    char *edited, *nl;

    if (!last) continue;
    if (gname && !line_matches_key(lines[i], gname)) continue;
    if (mode != 1 && !group_has_member(last + 1, user)) continue;
    edited = group_edit_members(last + 1, user, newname, mode);
    *last = 0;
    nl = xmprintf("%s:%s", lines[i], edited);
    free(edited);
    free(lines[i]);
    lines[i] = nl;
    changed = 1;
  }
  if (changed) atomic_replace_lines(path, lines, n, optional ? 0600 : 0644);
  free_lines(lines, n);
}

static long resolve_group_gid(const char *spec)
{
  char *end = NULL;
  long v;
  struct group *gr;

  if ((gr = getgrnam(spec))) return gr->gr_gid;
  v = strtol(spec, &end, 10);
  if (end && !*end && v >= 0 && (gr = getgrgid((gid_t)v))) return gr->gr_gid;
  error_exit("group '%s' does not exist", spec);
}

static long pick_free_uid(int sys)
{
  long id = sys ? 100 : 1000;
  long limit = sys ? 999 : 60000;

  while (id <= limit && getpwuid((uid_t)id)) id++;
  if (id > limit) error_exit("no free UID available");
  return id;
}

static long pick_free_gid(int sys)
{
  long id = sys ? 100 : 1000;
  long limit = sys ? 999 : 60000;

  while (id <= limit && getgrgid((gid_t)id)) id++;
  if (id > limit) error_exit("no free GID available");
  return id;
}

static void add_group_record(const char *name, long gid)
{
  char *line = xmprintf("%s:x:%ld:", name, gid);
  db_upsert("/etc/group", name, line, 0644, 0);
  free(line);
  line = xmprintf("%s:!::", name);
  db_upsert("/etc/gshadow", name, line, 0600, 1);
  free(line);
}

static void copy_dir_recursive(const char *src, const char *dst, uid_t uid, gid_t gid)
{
  DIR *dp;
  struct dirent *de;
  struct stat st;

  if (mkdir(dst, 0755) && errno != EEXIST) perror_exit("mkdir %s", dst);
  if (chown(dst, uid, gid)) perror_msg("chown %s", dst);
  if (!(dp = opendir(src))) return;
  while ((de = readdir(dp))) {
    char *sp, *dpth;
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
    sp = xmprintf("%s/%s", src, de->d_name);
    dpth = xmprintf("%s/%s", dst, de->d_name);
    if (!lstat(sp, &st)) {
      if (S_ISDIR(st.st_mode)) {
        copy_dir_recursive(sp, dpth, uid, gid);
        chmod(dpth, st.st_mode & 0777);
      } else if (S_ISLNK(st.st_mode)) {
        char lnk[1024];
        ssize_t l = readlink(sp, lnk, sizeof(lnk) - 1);
        if (l >= 0) {
          lnk[l] = 0;
          if (!symlink(lnk, dpth)) lchown(dpth, uid, gid);
        }
      } else if (S_ISREG(st.st_mode)) {
        int in = open(sp, O_RDONLY);
        int out = open(dpth, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777);
        if (in >= 0 && out >= 0) {
          char buf[4096];
          ssize_t n;
          while ((n = read(in, buf, sizeof(buf))) > 0) writeall(out, buf, n);
          fchown(out, uid, gid);
          fchmod(out, st.st_mode & 0777);
        }
        if (in >= 0) close(in);
        if (out >= 0) close(out);
      }
    }
    free(sp);
    free(dpth);
  }
  closedir(dp);
}

static void mkdir_parents(const char *path)
{
  char *copy = xstrdup(path), *p;

  for (p = copy + 1; *p; p++) {
    if (*p == '/') {
      *p = 0;
      mkdir(copy, 0755);
      *p = '/';
    }
  }
  free(copy);
}

static void parse_and_validate_groups(const char *csv, char ***out_grps, int *out_n)
{
  char *copy = xstrdup(csv), *tok, *save = NULL;
  char **grps = NULL;
  int n = 0;

  for (tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    if (!getgrnam(tok)) error_exit("group '%s' does not exist", tok);
    grps = xrealloc(grps, (n + 1) * sizeof(*grps));
    grps[n++] = xstrdup(tok);
  }
  free(copy);
  *out_grps = grps;
  *out_n = n;
}

void useradd_main(void)
{
  const char *user = toys.optargs[0];
  const char *gecos = TT.ua.c ? TT.ua.c : "";
  const char *shell = TT.ua.s ? TT.ua.s : "/bin/sh";
  char *home = TT.ua.d ? xstrdup(TT.ua.d) : xmprintf("/home/%s", user);
  char **sup_grps = NULL;
  int nsup = 0, i, sys = !!FLAG(r);
  long uid, gid;
  int create_priv_grp = 0;
  char *line;

  if (!valid_acct_name(user)) error_exit("invalid username '%s'", user);
  if (getpwnam(user)) error_exit("user '%s' already exists", user);

  if (FLAG(u)) {
    uid = TT.ua.u;
    if (getpwuid((uid_t)uid)) error_exit("UID %ld already in use", uid);
  } else uid = pick_free_uid(sys);

  if (TT.ua.g) {
    gid = resolve_group_gid(TT.ua.g);
  } else {
    struct group *existing = getgrnam(user);
    if (existing) gid = existing->gr_gid;
    else {
      gid = (!getgrgid((gid_t)uid)) ? uid : pick_free_gid(sys);
      create_priv_grp = 1;
    }
  }

  if (TT.ua.G && *TT.ua.G) parse_and_validate_groups(TT.ua.G, &sup_grps, &nsup);

  if (create_priv_grp) add_group_record(user, gid);

  line = xmprintf("%s:x:%ld:%ld:%s:%s:%s", user, uid, gid, gecos, home, shell);
  db_upsert("/etc/passwd", user, line, 0644, 0);
  free(line);

  line = xmprintf("%s:!:%lu:0:99999:7:::", user, (unsigned long)(time(NULL) / 86400));
  db_upsert("/etc/shadow", user, line, 0600, 0);
  free(line);

  for (i = 0; i < nsup; i++) {
    group_file_edit("/etc/group", sup_grps[i], user, NULL, 1, 0);
    group_file_edit("/etc/gshadow", sup_grps[i], user, NULL, 1, 1);
    free(sup_grps[i]);
  }
  free(sup_grps);

  if (FLAG(m) && !FLAG(M)) {
    mkdir_parents(home);
    if (access(home, F_OK)) {
      if (!access("/etc/skel", R_OK))
        copy_dir_recursive("/etc/skel", home, (uid_t)uid, (gid_t)gid);
      else {
        if (mkdir(home, 0755) && errno != EEXIST) perror_exit("mkdir %s", home);
        if (chown(home, (uid_t)uid, (gid_t)gid)) perror_msg("chown %s", home);
      }
      chmod(home, 0755);
    }
  }
  free(home);
}

#define CLEANUP_useradd
#define FOR_usermod
#include "generated/flags.h"

static void shadow_lock_unlock(const char *user, int lock)
{
  char **lines = NULL;
  int n = read_all_lines("/etc/shadow", &lines), i;

  if (n < 0) return;
  for (i = 0; i < n; i++) {
    if (line_matches_key(lines[i], user)) {
      char *c1 = strchr(lines[i], ':');
      if (c1) {
        char *pw = c1 + 1;
        char *nl;
        if (lock && *pw != '!') {
          *c1 = 0;
          nl = xmprintf("%s:!%s", lines[i], pw);
          free(lines[i]);
          lines[i] = nl;
        } else if (!lock && *pw == '!') {
          *c1 = 0;
          nl = xmprintf("%s:%s", lines[i], pw + 1);
          free(lines[i]);
          lines[i] = nl;
        }
      }
      break;
    }
  }
  atomic_replace_lines("/etc/shadow", lines, n, 0600);
  free_lines(lines, n);
}

static void shadow_rename(const char *oldname, const char *newname)
{
  char **lines = NULL;
  int n = read_all_lines("/etc/shadow", &lines), i;

  if (n < 0) return;
  for (i = 0; i < n; i++) {
    if (line_matches_key(lines[i], oldname)) {
      char *c1 = strchr(lines[i], ':');
      if (c1) {
        char *nl = xmprintf("%s%s", newname, c1);
        free(lines[i]);
        lines[i] = nl;
      }
      break;
    }
  }
  atomic_replace_lines("/etc/shadow", lines, n, 0600);
  free_lines(lines, n);
}

void usermod_main(void)
{
  const char *user = toys.optargs[0];
  struct passwd *pw = getpwnam(user);
  char *newname, *gecos, *home, *shell, *oldhome;
  uid_t uid;
  gid_t gid;
  char **sup_grps = NULL;
  int nsup = 0, i;

  if (!pw) error_exit("user '%s' does not exist", user);
  if (FLAG(a) && !FLAG(G)) error_exit("-a requires -G");
  if (FLAG(m) && !FLAG(d)) error_exit("-m requires -d");

  uid = pw->pw_uid;
  gid = TT.um.g ? (gid_t)resolve_group_gid(TT.um.g) : pw->pw_gid;
  newname = TT.um.l ? xstrdup(TT.um.l) : xstrdup(pw->pw_name);
  gecos = TT.um.c ? xstrdup(TT.um.c) : xstrdup(pw->pw_gecos);
  oldhome = xstrdup(pw->pw_dir);
  home = TT.um.d ? xstrdup(TT.um.d) : xstrdup(pw->pw_dir);
  shell = TT.um.s ? xstrdup(TT.um.s) : xstrdup(pw->pw_shell);

  if (FLAG(u)) {
    struct passwd *ex = getpwuid((uid_t)TT.um.u);

    if (!FLAG(o) && ex && strcmp(ex->pw_name, user))
      error_exit("UID %ld already exists", TT.um.u);
    uid = (uid_t)TT.um.u;
  }

  if (TT.um.l && strcmp(user, TT.um.l)) {
    if (!valid_acct_name(TT.um.l)) error_exit("invalid username '%s'", TT.um.l);
    if (getpwnam(TT.um.l)) error_exit("user '%s' already exists", TT.um.l);
  }
  if (FLAG(G) && TT.um.G && *TT.um.G)
    parse_and_validate_groups(TT.um.G, &sup_grps, &nsup);

  if (TT.um.l && strcmp(user, TT.um.l)) {
    char *line = xmprintf("%s:x:%lu:%lu:%s:%s:%s", newname,
                          (unsigned long)uid, (unsigned long)gid, gecos, home, shell);
    db_delete("/etc/passwd", user, 0644, 0);
    db_upsert("/etc/passwd", newname, line, 0644, 0);
    free(line);
    shadow_rename(user, newname);
    group_file_edit("/etc/group", NULL, user, newname, 2, 0);
    group_file_edit("/etc/gshadow", NULL, user, newname, 2, 1);
  } else {
    char *line = xmprintf("%s:x:%lu:%lu:%s:%s:%s", newname,
                          (unsigned long)uid, (unsigned long)gid, gecos, home, shell);
    db_upsert("/etc/passwd", user, line, 0644, 0);
    free(line);
  }

  if (FLAG(L)) shadow_lock_unlock(newname, 1);
  if (FLAG(U)) shadow_lock_unlock(newname, 0);

  if (FLAG(G)) {
    if (!FLAG(a)) {
      group_file_edit("/etc/group", NULL, newname, NULL, 0, 0);
      group_file_edit("/etc/gshadow", NULL, newname, NULL, 0, 1);
    }
    for (i = 0; i < nsup; i++) {
      group_file_edit("/etc/group", sup_grps[i], newname, NULL, 1, 0);
      group_file_edit("/etc/gshadow", sup_grps[i], newname, NULL, 1, 1);
      free(sup_grps[i]);
    }
  }
  free(sup_grps);

  if (FLAG(m) && strcmp(oldhome, home) && !access(oldhome, F_OK)) {
    mkdir_parents(home);
    if (rename(oldhome, home)) perror_exit("move %s -> %s", oldhome, home);
  }

  free(newname);
  free(gecos);
  free(oldhome);
  free(home);
  free(shell);
}

#define CLEANUP_usermod
#define FOR_userdel
#include "generated/flags.h"

void userdel_main(void)
{
  const char *user = toys.optargs[0];
  struct passwd *pw = getpwnam(user);
  struct group *pg;
  char *home;
  gid_t pgid;

  if (!pw) error_exit("user '%s' does not exist", user);
  home = xstrdup(pw->pw_dir);
  pgid = pw->pw_gid;

  db_delete("/etc/passwd", user, 0644, 0);
  db_delete("/etc/shadow", user, 0600, 1);
  group_file_edit("/etc/group", NULL, user, NULL, 0, 0);
  group_file_edit("/etc/gshadow", NULL, user, NULL, 0, 1);

  // Remove empty user private group if no other user has it as primary GID
  if ((pg = getgrnam(user)) && pg->gr_gid == pgid && (!pg->gr_mem || !pg->gr_mem[0])) {
    struct passwd *p;
    int in_use = 0;
    setpwent();
    while ((p = getpwent())) {
      if (p->pw_gid == pgid) { in_use = 1; break; }
    }
    endpwent();
    if (!in_use) {
      db_delete("/etc/group", user, 0644, 0);
      db_delete("/etc/gshadow", user, 0600, 1);
    }
  }

  if (FLAG(r)) {
    char *mail = xmprintf("/var/spool/mail/%s", user);
    if (!access(home, F_OK)) xrun((char *[]){"rm", "-rf", home, 0});
    if (!access(mail, F_OK)) unlink(mail);
    free(mail);
  }
  free(home);
}

#define CLEANUP_userdel
#define FOR_groupadd
#include "generated/flags.h"

void groupadd_main(void)
{
  const char *name = toys.optargs[0];
  long gid;

  if (!valid_acct_name(name)) error_exit("invalid group name '%s'", name);
  if (getgrnam(name)) {
    if (FLAG(f)) return;
    error_exit("group '%s' already exists", name);
  }
  if (FLAG(g)) {
    gid = TT.ga.g;
    if (getgrgid((gid_t)gid)) error_exit("GID %ld already in use", gid);
  } else gid = pick_free_gid(!!FLAG(r));

  add_group_record(name, gid);
}

#define CLEANUP_groupadd
#define FOR_groupdel
#include "generated/flags.h"

void groupdel_main(void)
{
  const char *name = toys.optargs[0];
  struct group *gr = getgrnam(name);

  if (!gr) error_exit("group '%s' does not exist", name);
  if (!FLAG(f)) {
    struct passwd *pw;
    setpwent();
    while ((pw = getpwent())) {
      if (pw->pw_gid == gr->gr_gid) {
        endpwent();
        error_exit("cannot remove primary group of user '%s'", pw->pw_name);
      }
    }
    endpwent();
  }
  db_delete("/etc/group", name, 0644, 0);
  db_delete("/etc/gshadow", name, 0600, 1);
}
