/* curve_mount.c - Mount filesystems with automatic calling-user UID/GID mapping.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>

USE_CURVE_MOUNT(NEWTOY(curve_mount, "<1>2mrvwu:g:t:o*[-rw]", 0))
USE_CURVE_MOUNT(OLDTOY(curve-mount, curve_mount, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT))

config CURVE_MOUNT
  bool "curve-mount"
  default y
  help
    usage: curve-mount [-mrvw] [-t TYPE] [-u USER] [-g GROUP] [-o OPTION,] DEVICE [DIR]

    Mount DEVICE on DIR (creating DIR if missing) and map filesystem ownership
    to the invoking non-root user ($SUDO_USER, $DOAS_USER, loginuid, or -u USER).
    Uses Linux VFS idmapped mounts (MOUNT_ATTR_IDMAP) on POSIX filesystems
    (ext4, ext3, ext2, xfs, btrfs, bind mounts) and native uid=/gid= options on
    FAT/exFAT/NTFS/ISO9660/tmpfs.

    -g	Target group name or GID (default: target user's primary group)
    -m	Create mountpoint directory if missing
    -o	Additional comma-separated mount options
    -r	Mount read-only (same as -o ro)
    -t	Specify filesystem type (default: auto-detect)
    -u	Target user name or UID (default: auto-detect invoking user)
    -v	Verbose output
    -w	Mount read/write (default)
*/

#define FOR_curve_mount
#include "toys.h"

GLOBALS(
  struct arg_list *o;
  char *t, *g, *u;
)

static int resolve_user_name(const char *name, uid_t *uid_out, gid_t *gid_out,
  char **uname_out)
{
  struct passwd *pw;

  if (!name || !*name) return 0;
  pw = getpwnam(name);
  if (pw) {
    *uid_out = pw->pw_uid;
    *gid_out = pw->pw_gid;
    *uname_out = xstrdup(pw->pw_name);
    return 1;
  }
  return 0;
}

static int resolve_user_id(uid_t uid, uid_t *uid_out, gid_t *gid_out,
  char **uname_out)
{
  struct passwd *pw = getpwuid(uid);

  *uid_out = uid;
  if (pw) {
    *gid_out = pw->pw_gid;
    *uname_out = xstrdup(pw->pw_name);
  } else {
    *gid_out = (gid_t)uid;
    *uname_out = 0;
  }
  return 1;
}

static int parse_positive_uid(const char *s, uid_t *out)
{
  char *end = 0;
  unsigned long long v;

  if (!s || !isdigit((unsigned char)*s)) return 0;
  errno = 0;
  v = strtoull(s, &end, 10);
  if (errno || !end || (*end && *end != '\n') || v == 0 || v >= 4294967295ULL)
    return 0;
  *out = (uid_t)v;
  return 1;
}

static int detect_target_user(uid_t *uid_out, gid_t *gid_out, char **uname_out)
{
  static const char *const user_envs[] = {"SUDO_USER", "DOAS_USER"};
  static const char *const uid_envs[] = {"SUDO_UID", "DOAS_UID", "PKEXEC_UID"};
  static const char *const fallback_envs[] = {"LOGNAME", "USER"};
  size_t i;
  int fd;
  uid_t u;
  char *login_s;

  *uname_out = 0;
  if (TT.u) {
    struct passwd *pw = getpwnam(TT.u);

    if (pw) {
      *uid_out = pw->pw_uid;
      *gid_out = pw->pw_gid;
      *uname_out = xstrdup(pw->pw_name);
      return 1;
    }
    return resolve_user_id(xgetuid(TT.u), uid_out, gid_out, uname_out);
  }

  for (i = 0; i < ARRAY_LEN(user_envs); i++) {
    char *s = getenv(user_envs[i]);

    if (s && *s && strcmp(s, "root")) {
      if (resolve_user_name(s, uid_out, gid_out, uname_out)) return 1;
      if (parse_positive_uid(s, &u))
        return resolve_user_id(u, uid_out, gid_out, uname_out);
    }
  }

  for (i = 0; i < ARRAY_LEN(uid_envs); i++) {
    char *s = getenv(uid_envs[i]);

    if (parse_positive_uid(s, &u))
      return resolve_user_id(u, uid_out, gid_out, uname_out);
  }

  login_s = readfile("/proc/self/loginuid", 0, 0);
  if (login_s) {
    int ok = parse_positive_uid(login_s, &u);

    free(login_s);
    if (ok) return resolve_user_id(u, uid_out, gid_out, uname_out);
  }

  for (fd = 0; fd <= 2; fd++) {
    struct stat st;

    if (isatty(fd) && !fstat(fd, &st) && S_ISCHR(st.st_mode) && st.st_uid > 0)
      return resolve_user_id(st.st_uid, uid_out, gid_out, uname_out);
  }

  for (i = 0; i < ARRAY_LEN(fallback_envs); i++) {
    char *s = getenv(fallback_envs[i]);

    if (s && *s && strcmp(s, "root") &&
        resolve_user_name(s, uid_out, gid_out, uname_out))
      return 1;
  }

  if (getuid() != 0)
    return resolve_user_id(getuid(), uid_out, gid_out, uname_out);

  return 0;
}

static void scan_existing_id_opts(const char *opts, int *has_uid, int *has_gid,
  int *has_idmap)
{
  char *copy, *tok, *comma;

  *has_uid = *has_gid = *has_idmap = 0;
  if (!opts || !*opts) return;
  copy = xstrdup((char *)opts);
  for (tok = copy; tok; tok = comma ? comma + 1 : 0) {
    comma = strchr(tok, ',');
    if (comma) *comma = 0;
    if (!strncasecmp(tok, "uid=", 4)) *has_uid = 1;
    else if (!strncasecmp(tok, "gid=", 4)) *has_gid = 1;
    else if (!strncasecmp(tok, "idmap=", 6) ||
             !strncasecmp(tok, "x-mount.idmap=", 14)) *has_idmap = 1;
  }
  free(copy);
}

static int dev_in_fstab(const char *dev)
{
  struct mtab_list *mtl, *mm;
  int found = 0;

  if (access("/etc/fstab", R_OK) != 0) return 0;
  dlist_terminate(mtl = xgetmountlist("/etc/fstab"));
  for (mm = mtl; mm; mm = mm->next) {
    if (!strcmp(dev, mm->device) || !strcmp(dev, mm->dir)) {
      found = 1;
      break;
    }
  }
  llist_traverse(mtl, free);
  return found;
}

static char *auto_media_dir(const char *dev, const char *uname)
{
  char *label = 0, *name = 0, *p, *dir;
  const char *user_part = (uname && *uname) ? uname : "root";

  if (strncmp(dev, "UUID=", 5) && strncmp(dev, "LABEL=", 6) &&
      strncmp(dev, "PARTUUID=", 9) && strncmp(dev, "PARTLABEL=", 10)) {
    label = chomp(xrunread((char *[]){"blkid", "-s", "LABEL", "-o", "value",
                                      (char *)dev, 0}, 0));
  }
  if (label && *label) {
    name = label;
  } else {
    free(label);
    p = strrchr(dev, '/');
    name = xstrdup((char *)(p && p[1] ? p + 1 : dev));
  }
  for (p = name; *p; p++) {
    if (*p == '/' || (unsigned char)*p < 0x20 || *p == 0x7f) *p = '_';
  }
  dir = xmprintf("/run/media/%s/%s", user_part, *name ? name : "disk");
  free(name);
  return dir;
}

void curve_mount_main(void)
{
  struct arg_list *o;
  char *opts = 0, *uname = 0, *dev = toys.optargs[0];
  char *dir = toys.optc > 1 ? toys.optargs[1] : 0, *alloc_dir = 0;
  char *margv[12];
  uid_t target_uid = 0;
  gid_t target_gid = 0;
  int seen_uid = 0, seen_gid = 0, seen_idmap = 0;
  int have_user = 0, created_dir = 0, auto_dir = 0, ac = 0, rc;

  if (geteuid() != 0)
    error_exit("must be run as root (try: sudo curve-mount or doas curve-mount)");

  for (o = TT.o; o; o = o->next) comma_collate(&opts, o->arg);
  if (FLAG(r)) comma_collate(&opts, "ro");
  if (FLAG(w)) comma_collate(&opts, "rw");

  scan_existing_id_opts(opts, &seen_uid, &seen_gid, &seen_idmap);
  if (!seen_idmap) {
    have_user = detect_target_user(&target_uid, &target_gid, &uname);
    if (TT.g) {
      target_gid = xgetgid(TT.g);
      if (!seen_gid) {
        char *gopt = xmprintf("gid=%u", (unsigned)target_gid);
        comma_collate(&opts, gopt);
        free(gopt);
        seen_gid = 1;
      }
    }
    if (have_user && !seen_uid) {
      char *uopt = uname ? xmprintf("uid=%s", uname)
                         : xmprintf("uid=%u", (unsigned)target_uid);
      comma_collate(&opts, uopt);
      free(uopt);
    }
    if (have_user && !seen_gid) {
      char *gopt = xmprintf("gid=%u", (unsigned)target_gid);
      comma_collate(&opts, gopt);
      free(gopt);
    }
  }

  if (!dir && !dev_in_fstab(dev)) {
    dir = alloc_dir = auto_media_dir(dev, uname);
    auto_dir = 1;
  }

  if (dir && access(dir, F_OK) != 0) {
    if (mkpathat(AT_FDCWD, dir, 0755, MKPATHAT_MAKE | MKPATHAT_MKLAST) &&
        errno != EEXIST)
      perror_exit("mkdir '%s'", dir);
    created_dir = 1;
  }

  margv[ac++] = "mount";
  if (FLAG(v)) margv[ac++] = "-v";
  if (TT.t) {
    margv[ac++] = "-t";
    margv[ac++] = TT.t;
  }
  if (opts && *opts) {
    margv[ac++] = "-o";
    margv[ac++] = opts;
  }
  margv[ac++] = "--";
  margv[ac++] = dev;
  if (dir) margv[ac++] = dir;
  margv[ac] = 0;

  rc = xrun(margv);
  if (rc != 0) {
    if (created_dir && dir) rmdir(dir);
    toys.exitval = rc;
  } else if (auto_dir || FLAG(v)) {
    xprintf("%s mounted on %s\n", dev, dir ? dir : "(fstab)");
  }

  free(alloc_dir);
  free(uname);
  free(opts);
}
