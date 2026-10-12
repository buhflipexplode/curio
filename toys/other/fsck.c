/* fsck.c - check and repair Linux filesystems
 *
 * Copyright 2013 Sandeep Sharma <sandeep.jack2756@gmail.com>
 * Copyright 2013 Kyungwan Han <asura321@gmail.com>
 * SPDX-License-Identifier: 0BSD

USE_FSCK(NEWTOY(fsck, "?t:ANPRTVsC#", TOYFLAG_SBIN))

config FSCK
  bool "fsck"
  default y
  help
    usage: fsck [-ANPRTVs] [-C FD] [-t FSTYPE] [FS_OPTS] [BLOCKDEV]...

    Check and repair filesystems by dispatching to fsck.FSTYPE.

    -A	Walk /etc/fstab and check all filesystems
    -N	Don't execute, just show what would be done
    -P	With -A, check root filesystem in parallel with others
    -R	With -A, skip the root filesystem
    -T	Don't show title on startup
    -V	Verbose
    -s	Serialize fsck operations
    -C n	Pass progress file descriptor n to filesystem checker
    -t TYPE	List of filesystem types to check (prefix with no to exclude)
*/

#define FOR_fsck
#include "toys.h"
#include <mntent.h>

#define FLAG_WITHOUT_NO_PRFX 1
#define FLAG_WITH_NO_PRFX 2
#define FLAG_DONE 1

GLOBALS(
  long fd_num;
  char *t_list;

  struct double_list *devices;
  char *arr_flag;
  char **arr_type;
  int negate;
  int sum_status;
  int nr_run;
  int sig_num;
  long max_nr_run;
)

struct f_sys_info {
  char *device, *mountpt, *type, *opts;
  int passno, flag;
  struct f_sys_info *next;
};

struct child_list {
  struct child_list *next;
  pid_t pid;
  char *prog_name, *dev_name;
};

static struct f_sys_info *filesys_info = NULL;
static struct child_list *c_list = NULL;

static void kill_all(void)
{
  struct child_list *child;

  for (child = c_list; child; child = child->next)
    kill(child->pid, SIGTERM);
  _exit(32);
}

static long strtol_range(char *str, int min, int max)
{
  char *endptr = NULL;
  long ret_value;

  errno = 0;
  ret_value = strtol(str, &endptr, 10);
  if (errno || !endptr || *endptr || endptr == str)
    error_exit("invalid number '%s'", str);
  if (ret_value < min || ret_value > max)
    error_exit("number '%s' out of range [%d-%d]", str, min, max);
  return ret_value;
}

static struct f_sys_info *create_db(struct mntent *f_info)
{
  struct f_sys_info *temp = filesys_info;

  if (temp) {
    while (temp->next) temp = temp->next;
    temp->next = xzalloc(sizeof(struct f_sys_info));
    temp = temp->next;
  } else filesys_info = temp = xzalloc(sizeof(struct f_sys_info));

  temp->device = xstrdup(f_info->mnt_fsname);
  temp->mountpt = xstrdup(f_info->mnt_dir);
  if (strchr(f_info->mnt_type, ',')) temp->type = xstrdup("auto");
  else temp->type = xstrdup(f_info->mnt_type);
  temp->opts = xstrdup(f_info->mnt_opts);
  temp->passno = f_info->mnt_passno;
  return temp;
}

static int is_no_prefix(char **p)
{
  int no = 0;

  if ((*p)[0] == 'n' && (*p)[1] == 'o') no = 2;
  else if ((*p)[0] == '!') no = 1;
  *p += no;
  return no ? 1 : 0;
}

static void fix_tlist(void)
{
  char *p, *s = TT.t_list;
  int n = 1, no;

  while ((s = strchr(s, ','))) {
    s++;
    n++;
  }

  TT.arr_flag = xzalloc(n + 1);
  TT.arr_type = xzalloc((n + 1) * sizeof(char *));
  s = TT.t_list;
  n = 0;
  while ((p = strsep(&s, ","))) {
    no = is_no_prefix(&p);
    if (!strcmp(p, "loop")) {
      TT.arr_flag[n] = no ? FLAG_WITH_NO_PRFX : FLAG_WITHOUT_NO_PRFX;
      TT.negate = no;
    } else if (!strncmp(p, "opts=", 5)) {
      p += 5;
      TT.arr_flag[n] = is_no_prefix(&p) ? FLAG_WITH_NO_PRFX : FLAG_WITHOUT_NO_PRFX;
      TT.negate = no;
    } else {
      if (!n) TT.negate = no;
      if (n && TT.negate != no)
        error_exit("all or none of -t types must be negated");
    }
    TT.arr_type[n++] = p;
  }
}

static int ignore_type(char *type)
{
  static const char *const ignored_types[] = {
    "ignore", "iso9660", "nfs", "proc", "sysfs", "devtmpfs",
    "sw", "swap", "tmpfs", "devpts", "cgroup", "cgroup2",
    "debugfs", "tracefs", "securityfs", "efivarfs", NULL
  };
  int i;

  for (i = 0; ignored_types[i]; i++)
    if (!strcmp(ignored_types[i], type)) return 1;
  return 0;
}

static int to_be_ignored(struct f_sys_info *finfo)
{
  int i, ret = 0, type_present = 0;

  if (!finfo->passno) return 1;
  if (TT.arr_type) {
    for (i = 0; TT.arr_type[i]; i++) {
      if (!TT.arr_flag[i]) {
        type_present = 2;
        if (!strcmp(TT.arr_type[i], finfo->type)) ret = 0;
        else ret = 1;
      } else if (TT.arr_flag[i] == FLAG_WITH_NO_PRFX) {
        if (hasmntopt((const struct mntent *)finfo, TT.arr_type[i])) return 1;
      } else {
        if (!hasmntopt((const struct mntent *)finfo, TT.arr_type[i])) return 1;
      }
    }
  }
  if (ignore_type(finfo->type)) return 1;
  if (TT.arr_type && type_present != 2) return 0;
  return TT.negate ? !ret : ret;
}

static char *resolve_device(char *dev)
{
  char *s = 0;

  fflush(stdout);
  if (!strncmp(dev, "UUID=", 5))
    s = chomp(xrunread((char *[]){"blkid", "-U", dev + 5, 0}, 0));
  else if (!strncmp(dev, "LABEL=", 6))
    s = chomp(xrunread((char *[]){"blkid", "-L", dev + 6, 0}, 0));
  if (s && *s) return s;
  free(s);
  return xstrdup(dev);
}

static char *detect_fstype(char *dev)
{
  char *s;

  fflush(stdout);
  s = chomp(xrunread((char *[]){"blkid", "-o", "value", "-s", "TYPE", dev, 0}, 0));

  if (s && *s) return s;
  free(s);
  return xstrdup("ext4");
}

static char *find_checker(const char *prog)
{
  static const char *const dirs[] = { "/usr/sbin", "/sbin", "/usr/bin", "/bin", NULL };
  char *path_env = getenv("PATH");
  int i;

  if (strchr(prog, '/'))
    return !access(prog, X_OK) ? xstrdup(prog) : NULL;
  if (path_env && *path_env) {
    char *copy = xstrdup(path_env), *s = copy, *dir;

    while ((dir = strsep(&s, ":"))) {
      char *cand = xmprintf("%s/%s", *dir ? dir : ".", prog);
      if (!access(cand, X_OK)) {
        free(copy);
        return cand;
      }
      free(cand);
    }
    free(copy);
  }
  for (i = 0; dirs[i]; i++) {
    char *cand = xmprintf("%s/%s", dirs[i], prog);
    if (!access(cand, X_OK)) return cand;
    free(cand);
  }
  return NULL;
}

static void do_fsck(struct f_sys_info *finfo)
{
  struct child_list *child;
  char **args, *type = 0, *dev_resolved = 0, *checker = 0;
  pid_t pid;
  int i = 1, j = 0;

  dev_resolved = resolve_device(finfo->device);

  if (strcmp(finfo->type, "auto")) type = xstrdup(finfo->type);
  else if (TT.t_list && strncmp(TT.t_list, "no", 2) && TT.t_list[0] != '!'
      && strncmp(TT.t_list, "opts=", 5) && strncmp(TT.t_list, "loop", 4)
      && (!TT.arr_type || !TT.arr_type[1]))
    type = xstrdup(TT.t_list);
  else type = detect_fstype(dev_resolved);

  args = xzalloc((toys.optc + 5) * sizeof(char *));
  args[0] = xmprintf("fsck.%s", type);
  free(type);

  if (FLAG(C)) args[i++] = xmprintf("-C%ld", TT.fd_num);
  while (toys.optargs[j]) {
    if (*toys.optargs[j]) args[i++] = xstrdup(toys.optargs[j]);
    j++;
  }
  args[i++] = dev_resolved;
  args[i] = NULL;

  checker = find_checker(args[0]);
  if (!checker) {
    if (FLAG(A)) {
      if (FLAG(V))
        xprintf("fsck: %s not found; skipping %s\n", args[0], dev_resolved);
      for (j = 0; j < i; j++) free(args[j]);
      free(args);
      return;
    }
    fprintf(stderr, "fsck: cannot execute %s: No such file or directory\n", args[0]);
    for (j = 0; j < i; j++) free(args[j]);
    free(args);
    TT.sum_status |= 8;
    return;
  }

  TT.nr_run++;
  if (FLAG(V) || FLAG(N)) {
    printf("[%s (%d) -- %s]", args[0], TT.nr_run,
        (finfo->mountpt && *finfo->mountpt) ? finfo->mountpt : dev_resolved);
    for (j = 0; args[j]; j++) xprintf(" %s", args[j]);
    xputc('\n');
    fflush(stdout);
  }

  if (FLAG(N)) {
    free(checker);
    for (j = 0; j < i; j++) free(args[j]);
    free(args);
    TT.nr_run--;
    return;
  }

  if ((pid = fork()) < 0) {
    perror_msg_raw(args[0]);
    free(checker);
    for (j = 0; j < i; j++) free(args[j]);
    free(args);
    TT.nr_run--;
    TT.sum_status |= 8;
    return;
  }
  if (!pid) {
    execv(checker, args);
    perror_msg("cannot execute %s", args[0]);
    _exit(8);
  }
  free(checker);

  child = xzalloc(sizeof(struct child_list));
  child->dev_name = xstrdup(dev_resolved);
  child->prog_name = xstrdup(args[0]);
  child->pid = pid;
  child->next = c_list;
  c_list = child;

  for (j = 0; j < i; j++) free(args[j]);
  free(args);
}

static int wait_for(int for_all)
{
  pid_t pid;
  int status = 0, child_exited;
  struct child_list *prev, *temp;

  if (!c_list) return TT.sum_status;
  for (;;) {
    errno = 0;
    pid = wait(&status);
    if (TT.sig_num) kill_all();
    if (pid < 0) {
      if (errno == EINTR) continue;
      if (errno == ECHILD) break;
      perror_exit("wait");
    }

    temp = c_list;
    prev = temp;
    child_exited = 0;
    while (temp) {
      if (temp->pid == pid) {
        child_exited = 1;
        break;
      }
      prev = temp;
      temp = temp->next;
    }
    if (child_exited) {
      if (WIFEXITED(status)) TT.sum_status |= WEXITSTATUS(status);
      else if (WIFSIGNALED(status)) {
        TT.sum_status |= 4;
        if (WTERMSIG(status) != SIGINT)
          error_msg("%s %s terminated by signal %d",
              temp->prog_name, temp->dev_name, WTERMSIG(status));
        TT.sum_status |= 8;
      } else {
        TT.sum_status |= 4;
        error_msg("%s %s unexpected wait status %x",
            temp->prog_name, temp->dev_name, status);
      }
      TT.nr_run--;
      if (prev == temp) c_list = c_list->next;
      else prev->next = temp->next;
      free(temp->prog_name);
      free(temp->dev_name);
      free(temp);
      if (!for_all || !c_list) break;
    }
  }
  return TT.sum_status;
}

static int scan_all(void)
{
  struct f_sys_info *finfo = filesys_info;
  int ret = 0, passno;

  if (FLAG(V)) {
    xprintf("Checking all filesystems\n");
    fflush(stdout);
  }
  while (finfo) {
    if (to_be_ignored(finfo)) finfo->flag |= FLAG_DONE;
    finfo = finfo->next;
  }

  if (!FLAG(P)) {
    for (finfo = filesys_info; finfo; finfo = finfo->next) {
      if (!strcmp(finfo->mountpt, "/")) {
        if (FLAG(R) || (finfo->flag & FLAG_DONE)) {
          finfo->flag |= FLAG_DONE;
          break;
        }
        do_fsck(finfo);
        finfo->flag |= FLAG_DONE;
        if (TT.sig_num) kill_all();
        ret |= wait_for(1);
        if (ret >= 4) return ret;
        break;
      }
    }
  }

  if (FLAG(R)) {
    for (finfo = filesys_info; finfo; finfo = finfo->next)
      if (!strcmp(finfo->mountpt, "/")) finfo->flag |= FLAG_DONE;
  }

  passno = 1;
  while (1) {
    int max_pass = 0;

    for (finfo = filesys_info; finfo; finfo = finfo->next)
      if (!finfo->flag && finfo->passno > max_pass) max_pass = finfo->passno;
    if (!max_pass) break;

    for (finfo = filesys_info; finfo; finfo = finfo->next) {
      if (finfo->flag) continue;
      if (finfo->passno == passno) {
        do_fsck(finfo);
        finfo->flag |= FLAG_DONE;
        if (FLAG(s) || (TT.max_nr_run > 0 && TT.nr_run >= TT.max_nr_run))
          ret |= wait_for(0);
      }
    }
    if (TT.sig_num) kill_all();
    ret |= wait_for(1);
    passno++;
  }
  return ret;
}

static void record_sig_num(int sig)
{
  TT.sig_num = sig;
}

void fsck_main(void)
{
  struct mntent mt;
  struct double_list *dev;
  struct f_sys_info *finfo;
  FILE *fp;
  char *tmp, **arg = toys.optargs;

  sigatexit(record_sig_num);
  while (*arg) {
    if ((**arg == '/') || strchr(*arg, '=') ||
        (**arg != '-' && access(*arg, F_OK) == 0)) {
      dlist_add(&TT.devices, xstrdup(*arg));
      **arg = '\0';
    }
    arg++;
  }
  if (FLAG(t)) fix_tlist();
  if (!(tmp = getenv("FSTAB_FILE"))) tmp = "/etc/fstab";
  if ((fp = setmntent(tmp, "r"))) {
    while (getmntent_r(fp, &mt, toybuf, sizeof(toybuf))) create_db(&mt);
    endmntent(fp);
  } else if (!TT.devices || FLAG(A)) {
    perror_exit("setmntent %s", tmp);
  }

  if (!FLAG(T)) {
    xprintf("fsck (curio)\n");
    fflush(stdout);
  }

  if ((tmp = getenv("FSCK_MAX_INST")))
    TT.max_nr_run = strtol_range(tmp, 0, INT_MAX);
  if (!TT.devices || FLAG(A)) {
    toys.exitval = scan_all();
    goto free_all;
  }

  dev = TT.devices;
  dev->prev->next = NULL;
  for (; dev; dev = dev->next) {
    for (finfo = filesys_info; finfo; finfo = finfo->next)
      if (!strcmp(finfo->device, dev->data)
          || !strcmp(finfo->mountpt, dev->data)) break;
    if (!finfo) {
      mt.mnt_fsname = dev->data;
      mt.mnt_dir = "";
      mt.mnt_type = "auto";
      mt.mnt_opts = "";
      mt.mnt_passno = -1;
      finfo = create_db(&mt);
    }
    do_fsck(finfo);
    finfo->flag |= FLAG_DONE;
    if (FLAG(s) || (TT.max_nr_run > 0 && TT.nr_run >= TT.max_nr_run))
      toys.exitval |= wait_for(0);
  }
  if (TT.sig_num) kill_all();
  toys.exitval |= wait_for(1);

free_all:
  if (CFG_TOYBOX_FREE) {
    struct f_sys_info *temp;

    llist_traverse(TT.devices, llist_free_double);
    free(TT.arr_type);
    free(TT.arr_flag);
    for (finfo = filesys_info; finfo;) {
      temp = finfo->next;
      free(finfo->device);
      free(finfo->mountpt);
      free(finfo->type);
      free(finfo->opts);
      free(finfo);
      finfo = temp;
    }
  }
}
