/* mount.c - mount filesystems
 *
 * Copyright 2014 Rob Landley <rob@landley.net>
 * Copyright 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * See http://refspecs.linuxfoundation.org/LSB_4.1.0/LSB-Core-generic/LSB-Core-generic/mount.html
 *
 * Note: -hV is bad spec, haven't implemented -FsLU yet
 * no mtab (/proc/mounts does it) so -n is NOP.
 * TODO mount -o loop,autoclear (linux git 96c5865559ce)
 * TODO mount jffs2.img dir (block2mtd)
 * TODO fstab user
 * TODO mount [^/]*:def = nfs, \\samba

USE_MOUNT(NEWTOY(mount, "?iRO:afnrvwt:o*[-rw]", TOYFLAG_BIN|TOYFLAG_STAYROOT))
//USE_NFSMOUNT(NEWTOY(nfsmount, "<2>2", TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT))

config MOUNT
  bool "mount"
  default y
  help
    usage: mount [-afiFrsvw] [-t TYPE] [-o OPTION,] [[DEVICE] DIR]

    Mount new filesystem(s) on directories. With no arguments, display existing
    mounts.

    -a	Mount all entries in /etc/fstab (with -t, only entries of that TYPE)
    -O	Only mount -a entries that have this option
    -f	Fake it (don't actually mount)
    -i	Don't call /sbin/mount.<type> helper
    -r	Read only (same as -o ro)
    -w	Read/write (default, same as -o rw)
    -t	Specify filesystem type
    -v	Verbose

    OPTIONS is a comma separated list of options, which can also be supplied
    as --longopts. On POSIX filesystems without native superblock uid=/gid=
    options (ext4, ext3, ext2, xfs, btrfs, bind mounts), -o uid=USER[,gid=GROUP]
    and -o idmap=FROM:TO[,FROM_GID:TO_GID] (or -o X-mount.idmap=...) transparently
    apply a Linux VFS idmapped mount (MOUNT_ATTR_IDMAP).

    Autodetects loopback mounts (a file on a directory) and bind mounts (file
    on file, directory on directory), so you don't need to say --bind or --loop.
    You can also "mount -a /path" to mount everything in /etc/fstab under /path,
    even if it's noauto. DEVICE starting with UUID=, LABEL=, PARTUUID=, or
    PARTLABEL= is resolved automatically.

#config SMBMOUNT
#  bool "smbmount"
#  default n
#  helo
#    usage: smbmount SHARE DIR
#
#    Mount smb share with user/pasword prompt as necessary.
#
#config NFSMOUNT
#  bool "nfsmount"
#  default n
#  help
#    usage: nfsmount SHARE DIR
#
#    Invoke an eldrich horror from the dawn of time.
*/

#define FOR_mount
#include "toys.h"

GLOBALS(
  struct arg_list *o;
  char *t, *O;

  unsigned long flags;
  char *opts;
  int okuser;
)

// mount.tests should check for all of this:
// TODO detect existing identical mount (procfs with different dev name?)
// TODO user, users, owner, group, nofail
// TODO -p (passfd)
// TODO -a -t notype,type2
// TODO --subtree
// TODO make "mount --bind,ro old new" work (implicit -o remount)
// TODO mount -a
// TODO mount -o remount
// TODO fstab: lookup default options for mount
// TODO implement -v
// TODO "mount -a -o remount,ro" should detect overmounts
// TODO work out how that differs from "mount -ar"
// TODO what if you --bind mount a block device somewhere (file, dir, dev)
// TODO "touch servername; mount -t cifs servername path"
// TODO mount -o remount a user mount
// TODO mount image.img sub (auto-loopback) then umount image.img
// TODO mount UUID=blah

// Strip flags out of comma separated list of options, return flags,.
// TODO: flip order and it's tagged array?
static long flag_opts(char *new, long flags, char **more)
{
  struct {
    char *name;
    long flags;
  } opts[] = {
    {"loop", 0}, {"defaults", 0}, {"quiet", 0}, // NOPs
    {"user", 0}, {"nouser", 0}, // checked in fstab, ignored in -o
    {"bind", MS_REC}, {"rbind", ~MS_REC}, // Autodetected but override defaults
    {"ro", MS_RDONLY}, {"rw", ~MS_RDONLY},
    {"nosuid", MS_NOSUID}, {"suid", ~MS_NOSUID},
    {"nodev", MS_NODEV}, {"dev", ~MS_NODEV},
    {"noexec", MS_NOEXEC}, {"exec", ~MS_NOEXEC},
    {"sync", MS_SYNCHRONOUS}, {"async", ~MS_SYNCHRONOUS},
    {"noatime", MS_NOATIME}, {"atime", ~MS_NOATIME},
    {"norelatime", ~MS_RELATIME}, {"relatime", MS_RELATIME},
    {"nodiratime", MS_NODIRATIME}, {"diratime", ~MS_NODIRATIME},
    {"loud", ~MS_SILENT},
    {"shared", MS_SHARED}, {"rshared", MS_SHARED|MS_REC},
    {"slave", MS_SLAVE}, {"rslave", MS_SLAVE|MS_REC},
    {"private", MS_PRIVATE}, {"rprivate", MS_SLAVE|MS_REC},
    {"unbindable", MS_UNBINDABLE}, {"runbindable", MS_UNBINDABLE|MS_REC},
    {"remount", MS_REMOUNT}, {"move", MS_MOVE},
    // mand dirsync rec iversion strictatime
  };

  if (new) for (;;) {
    char *comma = strchr(new, ',');
    int i;

    if (comma) *comma = 0;

    // If we recognize an option, apply flags
    for (i = 0; i < ARRAY_LEN(opts); i++) if (!strcasecmp(opts[i].name, new)) {
      long ll = opts[i].flags;

      if (ll < 0) flags &= ll;
      else flags |= ll;

      break;
    }

    // If we didn't recognize it, keep non-empty string version
    if (*new && more && i == ARRAY_LEN(opts)) {
      i = *more ? strlen(*more) : 0;
      *more = xrealloc(*more, i + strlen(new) + 2);
      if (i) (*more)[i++] = ',';
      strcpy(i+*more, new);
    }

    if (!comma) break;
    *comma = ',';
    new = comma + 1;
  }

  return flags;
}

static void mount_filesystem(char *dev, char *dir, char *type,
  unsigned long flags, char *opts);

#ifdef __linux__
#ifndef CLONE_NEWUSER
#define CLONE_NEWUSER 0x10000000
#endif
#ifndef AT_EMPTY_PATH
#define AT_EMPTY_PATH 0x1000
#endif
#ifndef AT_RECURSIVE
#define AT_RECURSIVE 0x8000
#endif
#ifndef OPEN_TREE_CLONE
#define OPEN_TREE_CLONE 1
#endif
#ifndef OPEN_TREE_CLOEXEC
#define OPEN_TREE_CLOEXEC O_CLOEXEC
#endif
#ifndef MOVE_MOUNT_F_EMPTY_PATH
#define MOVE_MOUNT_F_EMPTY_PATH 0x00000004
#endif
#ifndef MOVE_MOUNT_T_SYMLINKS
#define MOVE_MOUNT_T_SYMLINKS 0x00000010
#endif
#ifndef MOUNT_ATTR_IDMAP
#define MOUNT_ATTR_IDMAP 0x00100000
#endif
#ifndef MNT_DETACH
#define MNT_DETACH 2
#endif
#ifndef __NR_open_tree
#define __NR_open_tree 428
#endif
#ifndef __NR_move_mount
#define __NR_move_mount 429
#endif
#ifndef __NR_mount_setattr
#define __NR_mount_setattr 442
#endif

struct curio_mount_attr {
  uint64_t attr_set;
  uint64_t attr_clr;
  uint64_t propagation;
  uint64_t userns_fd;
};
#endif

struct idmap_spec {
  int has_uid, has_gid, has_pw_gid, has_idmap;
  int has_idmap_uid, has_idmap_gid;
  int do_mkdir;
  mode_t mkdir_mode;
  uid_t target_uid, idmap_uid_from, idmap_uid_to;
  gid_t target_gid, pw_gid, idmap_gid_from, idmap_gid_to;
  uint32_t idmap_uid_cnt, idmap_gid_cnt;
  char *uid_user;
  char *userns_path;
};

static void free_idmap_spec(struct idmap_spec *spec)
{
  free(spec->uid_user);
  free(spec->userns_path);
  memset(spec, 0, sizeof(*spec));
}

// Filesystems whose kernel superblock parser or mount.<type> helper accepts
// uid=/gid= directly in the mount(2) option string.
static int fs_has_native_uid_gid(const char *type, unsigned long flags)
{
  static const char *const native[] = {
    "vfat", "msdos", "umsdos", "fat", "exfat",
    "ntfs", "ntfs3", "ntfs-3g", "lowntfs-3g",
    "iso9660", "udf", "hfs", "hfsplus", "hpfs", "adfs", "affs",
    "tmpfs", "ramfs", "devpts", "hugetlbfs",
    "debugfs", "tracefs", "securityfs",
    "cifs", "smb3", "smbfs"
  };
  size_t i;

  if ((flags & (MS_BIND | MS_MOVE)) || !type) return 0;
  if (!strncmp(type, "fuse", 4)) return 1;
  for (i = 0; i < ARRAY_LEN(native); i++)
    if (!strcmp(type, native[i])) return 1;
  return 0;
}

static void parse_idmap_pair(const char *raw, int is_gid, uint32_t *from,
  uint32_t *to, uint32_t *cnt)
{
  char *copy = xstrdup((char *)raw), *c1, *c2, *end = 0;
  long n = 1;

  c1 = strchr(copy, ':');
  if (!c1 || c1 == copy || !c1[1]) error_exit("bad idmap '%s'", raw);
  *c1++ = 0;
  c2 = strchr(c1, ':');
  if (c2) {
    *c2++ = 0;
    errno = 0;
    n = estrtol(c2, &end, 10);
    if (errno || !end || *end || n < 1 || (uint64_t)n > 4294967294ULL)
      error_exit("bad idmap count '%s'", raw);
  }
  *from = is_gid ? xgetgid(copy) : xgetuid(copy);
  *to = is_gid ? xgetgid(c1) : xgetuid(c1);
  *cnt = (uint32_t)n;
  if (*from != *to && *cnt > 1) {
    uint64_t lo = *from < *to ? *from : *to;
    uint64_t hi = *from < *to ? *to : *from;

    if (lo + *cnt > hi || hi + *cnt > 4294967295ULL)
      error_exit("overlapping idmap range '%s'", raw);
  }
  free(copy);
}

static int parse_idmap_value(const char *val, struct idmap_spec *spec)
{
  char *work, *p, *sub;
  int pending_gid_pair = 0, idx = 0;

  if (!*val) error_exit("empty idmap= option");
  spec->has_idmap = 1;

  if (val[0] == '/') {
    free(spec->userns_path);
    spec->userns_path = xstrdup((char *)val);
    return 0;
  }

  work = xstrdup((char *)val);
  p = work;
  while (*p) {
    char *c1, *c2, *c3;
    uint32_t f = 0, t = 0, c = 1;

    while (*p == ' ' || *p == '\t' || *p == '/' || *p == ';') p++;
    if (!*p) break;
    sub = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '/' && *p != ';') p++;
    if (*p) *p++ = 0;

    if ((sub[0] == 'u' || sub[0] == 'g' || sub[0] == 'b' ||
         sub[0] == 'U' || sub[0] == 'G' || sub[0] == 'B') && sub[1] == ':') {
      char kind = tolower((unsigned char)sub[0]);

      if (kind == 'u' || kind == 'b') {
        parse_idmap_pair(sub + 2, 0, &f, &t, &c);
        spec->has_idmap_uid = 1;
        spec->idmap_uid_from = f;
        spec->idmap_uid_to = t;
        spec->idmap_uid_cnt = c;
      }
      if (kind == 'g' || kind == 'b') {
        parse_idmap_pair(sub + 2, 1, &f, &t, &c);
        spec->has_idmap_gid = 1;
        spec->idmap_gid_from = f;
        spec->idmap_gid_to = t;
        spec->idmap_gid_cnt = c;
      }
      pending_gid_pair = 0;
      idx++;
      continue;
    }

    // Check for 4-field FROM_UID:TO_UID:FROM_GID:TO_GID
    c1 = strchr(sub, ':');
    c2 = c1 ? strchr(c1 + 1, ':') : 0;
    c3 = c2 ? strchr(c2 + 1, ':') : 0;
    if (c3 && !strchr(c3 + 1, ':')) {
      *c2 = 0;
      parse_idmap_pair(sub, 0, &f, &t, &c);
      spec->has_idmap_uid = 1;
      spec->idmap_uid_from = f;
      spec->idmap_uid_to = t;
      spec->idmap_uid_cnt = c;
      parse_idmap_pair(c2 + 1, 1, &f, &t, &c);
      spec->has_idmap_gid = 1;
      spec->idmap_gid_from = f;
      spec->idmap_gid_to = t;
      spec->idmap_gid_cnt = c;
      pending_gid_pair = 0;
    } else if (idx == 0) {
      parse_idmap_pair(sub, 0, &f, &t, &c);
      spec->has_idmap_uid = 1;
      spec->idmap_uid_from = f;
      spec->idmap_uid_to = t;
      spec->idmap_uid_cnt = c;
      pending_gid_pair = 1;
    } else {
      parse_idmap_pair(sub, 1, &f, &t, &c);
      spec->has_idmap_gid = 1;
      spec->idmap_gid_from = f;
      spec->idmap_gid_to = t;
      spec->idmap_gid_cnt = c;
      pending_gid_pair = 0;
    }
    idx++;
  }
  free(work);
  return pending_gid_pair;
}

static void extract_idmap_opts(const char *in_opts, struct idmap_spec *spec,
  char **opts_stripped, char **opts_native_uid)
{
  char *copy, *tok, *comma;
  int after_idmap_uid = 0;

  memset(spec, 0, sizeof(*spec));
  *opts_stripped = 0;
  *opts_native_uid = 0;
  if (!in_opts || !*in_opts) return;

  copy = xstrdup((char *)in_opts);
  for (tok = copy; tok; tok = comma ? comma + 1 : 0) {
    comma = strchr(tok, ',');
    if (comma) *comma = 0;
    if (!*tok) continue;

    if (!strncasecmp(tok, "uid=", 4)) {
      char *val = tok + 4, *num;
      struct passwd *pw;

      after_idmap_uid = 0;
      if (!*val) error_exit("empty uid= option");
      pw = getpwnam(val);
      if (pw) {
        spec->target_uid = pw->pw_uid;
        free(spec->uid_user);
        spec->uid_user = xstrdup(pw->pw_name);
        spec->has_pw_gid = 1;
        spec->pw_gid = pw->pw_gid;
      } else {
        spec->target_uid = xgetuid(val);
        pw = getpwuid(spec->target_uid);
        free(spec->uid_user);
        spec->uid_user = pw ? xstrdup(pw->pw_name) : 0;
        if (pw) {
          spec->has_pw_gid = 1;
          spec->pw_gid = pw->pw_gid;
        }
      }
      spec->has_uid = 1;
      num = xmprintf("uid=%u", (unsigned)spec->target_uid);
      comma_collate(opts_native_uid, num);
      free(num);
    } else if (!strncasecmp(tok, "gid=", 4)) {
      char *val = tok + 4, *num;

      after_idmap_uid = 0;
      if (!*val) error_exit("empty gid= option");
      spec->target_gid = xgetgid(val);
      spec->has_gid = 1;
      num = xmprintf("gid=%u", (unsigned)spec->target_gid);
      comma_collate(opts_native_uid, num);
      free(num);
    } else if (!strncasecmp(tok, "idmap=", 6) ||
               !strncasecmp(tok, "x-mount.idmap=", 14)) {
      after_idmap_uid = parse_idmap_value(strchr(tok, '=') + 1, spec);
    } else if (after_idmap_uid && !strchr(tok, '=') && strchr(tok, ':')) {
      uint32_t f = 0, t = 0, c = 1;

      parse_idmap_pair(tok, 1, &f, &t, &c);
      spec->has_idmap_gid = 1;
      spec->idmap_gid_from = f;
      spec->idmap_gid_to = t;
      spec->idmap_gid_cnt = c;
      after_idmap_uid = 0;
    } else if (!strcasecmp(tok, "x-mount.mkdir") ||
               !strncasecmp(tok, "x-mount.mkdir=", 14)) {
      after_idmap_uid = 0;
      spec->do_mkdir = 1;
      spec->mkdir_mode = 0755;
      if (tok[13] == '=' && tok[14]) {
        char *end = 0;
        long m = estrtol(tok + 14, &end, 8);

        if (errno || !end || *end || m < 0 || m > 07777)
          error_exit("bad X-mount.mkdir mode '%s'", tok + 14);
        spec->mkdir_mode = (mode_t)m;
      }
    } else {
      after_idmap_uid = 0;
      comma_collate(opts_stripped, tok);
      comma_collate(opts_native_uid, tok);
    }
  }
  free(copy);
}

#ifdef __linux__
// Determine contiguous mapped ID ceiling starting from 0 in current userns
// (4294967295 in init_user_ns; e.g. 65537 in nested container userns).
static uint64_t userns_id_limit(const char *map_path)
{
  FILE *fp = fopen(map_path, "r");
  uint64_t limit = 0, ns_id, host_id, cnt;

  if (!fp) return 4294967295ULL;
  while (fscanf(fp, "%" SCNu64 " %" SCNu64 " %" SCNu64,
                &ns_id, &host_id, &cnt) == 3) {
    if (ns_id == limit) limit += cnt;
    else break;
  }
  fclose(fp);
  if (limit == 0 || limit > 4294967295ULL) limit = 4294967295ULL;
  return limit;
}

static int format_swap_map(char *buf, size_t bufsz, uint32_t from, uint32_t to,
  uint32_t cnt, uint64_t limit)
{
  uint64_t a = from, b = to, c = cnt;
  int len = 0, n;

  if (c == 0 || a == b) {
    n = snprintf(buf, bufsz, "0 0 %" PRIu64 "\n", limit);
    return (n > 0 && (size_t)n < bufsz) ? n : -1;
  }
  if (a > b) {
    uint64_t tmp = a;
    a = b;
    b = tmp;
  }
  if (b + c > limit) return -1;

  if (a > 0) {
    n = snprintf(buf + len, bufsz - len, "0 0 %" PRIu64 "\n", a);
    if (n < 0 || (size_t)n >= bufsz - len) return -1;
    len += n;
  }
  n = snprintf(buf + len, bufsz - len, "%" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
               a, b, c);
  if (n < 0 || (size_t)n >= bufsz - len) return -1;
  len += n;
  if (b > a + c) {
    n = snprintf(buf + len, bufsz - len,
                 "%" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
                 a + c, a + c, b - (a + c));
    if (n < 0 || (size_t)n >= bufsz - len) return -1;
    len += n;
  }
  n = snprintf(buf + len, bufsz - len, "%" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
               b, a, c);
  if (n < 0 || (size_t)n >= bufsz - len) return -1;
  len += n;
  if (limit > b + c) {
    n = snprintf(buf + len, bufsz - len,
                 "%" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
                 b + c, b + c, limit - (b + c));
    if (n < 0 || (size_t)n >= bufsz - len) return -1;
    len += n;
  }
  return len;
}

static int write_proc_map(pid_t pid, const char *which, const char *content,
  int len)
{
  char path[64];
  int fd, wr;

  snprintf(path, sizeof(path), "/proc/%d/%s", (int)pid, which);
  fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0) return -1;
  wr = writeall(fd, (void *)content, len);
  close(fd);
  return (wr == len) ? 0 : -1;
}

static int create_swap_userns(uint32_t uid_from, uint32_t uid_to,
  uint32_t uid_cnt, uint32_t gid_from, uint32_t gid_to, uint32_t gid_cnt)
{
  char umap[512], gmap[512], nspath[64], ch = 0;
  uint64_t ulimit = userns_id_limit("/proc/self/uid_map");
  uint64_t glimit = userns_id_limit("/proc/self/gid_map");
  int ulen, glen, p_ready[2], p_done[2], ns_fd = -1, status, saved_err = 0;
  pid_t pid;

  ulen = format_swap_map(umap, sizeof(umap), uid_from, uid_to, uid_cnt, ulimit);
  glen = format_swap_map(gmap, sizeof(gmap), gid_from, gid_to, gid_cnt, glimit);
  if (ulen < 0 || glen < 0) {
    errno = ERANGE;
    return -1;
  }

  if (pipe(p_ready) < 0) return -1;
  if (pipe(p_done) < 0) {
    saved_err = errno;
    close(p_ready[0]);
    close(p_ready[1]);
    errno = saved_err;
    return -1;
  }

  fflush(0);
  pid = fork();
  if (pid < 0) {
    saved_err = errno;
    close(p_ready[0]);
    close(p_ready[1]);
    close(p_done[0]);
    close(p_done[1]);
    errno = saved_err;
    return -1;
  }

  if (pid == 0) {
    close(p_ready[0]);
    close(p_done[1]);
    if (unshare(CLONE_NEWUSER) < 0) _exit(1);
    if (write(p_ready[1], "1", 1) != 1) _exit(1);
    close(p_ready[1]);
    (void)read(p_done[0], &ch, 1);
    close(p_done[0]);
    _exit(0);
  }

  close(p_ready[1]);
  close(p_done[0]);

  if (read(p_ready[0], &ch, 1) != 1 || ch != '1') {
    saved_err = EPERM;
    goto out;
  }
  if (write_proc_map(pid, "uid_map", umap, ulen) < 0 ||
      write_proc_map(pid, "gid_map", gmap, glen) < 0) {
    saved_err = errno ? errno : EPERM;
    goto out;
  }
  snprintf(nspath, sizeof(nspath), "/proc/%d/ns/user", (int)pid);
  ns_fd = open(nspath, O_RDONLY | O_CLOEXEC);
  if (ns_fd < 0) saved_err = errno;

out:
  close(p_ready[0]);
  close(p_done[1]);
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR);
  if (ns_fd < 0) errno = saved_err;
  return ns_fd;
}

static int apply_vfs_idmap(const char *dir, unsigned long flags,
  const struct idmap_spec *spec)
{
  uint32_t uid_from = 0, uid_to = 0, uid_cnt = 0;
  uint32_t gid_from = 0, gid_to = 0, gid_cnt = 0;
  int ns_fd = -1, tree_fd = -1, saved_err = 0;
  unsigned int ot_flags = OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC;
  unsigned int ms_flags = AT_EMPTY_PATH;
  struct curio_mount_attr attr;
  char *real_dir = xabspath((char *)dir, 0);
  const char *target_dir = real_dir ? real_dir : dir;

  if (flags & (MS_REMOUNT | MS_MOVE)) {
    free(real_dir);
    return 0;
  }

  if (spec->userns_path) {
    ns_fd = open(spec->userns_path, O_RDONLY | O_CLOEXEC);
    if (ns_fd < 0) {
      saved_err = errno;
      umount2(target_dir, MNT_DETACH);
      free(real_dir);
      errno = saved_err;
      perror_msg("idmap '%s'", spec->userns_path);
      return -1;
    }
  } else if (spec->has_idmap) {
    if (spec->has_idmap_uid && spec->idmap_uid_from != spec->idmap_uid_to &&
        spec->idmap_uid_cnt > 0) {
      uid_from = spec->idmap_uid_from;
      uid_to = spec->idmap_uid_to;
      uid_cnt = spec->idmap_uid_cnt;
    }
    if (spec->has_idmap_gid && spec->idmap_gid_from != spec->idmap_gid_to &&
        spec->idmap_gid_cnt > 0) {
      gid_from = spec->idmap_gid_from;
      gid_to = spec->idmap_gid_to;
      gid_cnt = spec->idmap_gid_cnt;
    }
    if (!uid_cnt && !gid_cnt) {
      free(real_dir);
      return 0;
    }
    ns_fd = create_swap_userns(uid_from, uid_to, uid_cnt,
                               gid_from, gid_to, gid_cnt);
    if (ns_fd < 0) {
      saved_err = errno;
      umount2(target_dir, MNT_DETACH);
      free(real_dir);
      errno = saved_err;
      perror_msg("idmap userns '%s'", dir);
      return -1;
    }
  } else {
    gid_t want_gid = spec->has_gid ? spec->target_gid : spec->pw_gid;
    int have_want_gid = (spec->has_gid || spec->has_pw_gid);
    struct stat st_home, st_root;
    int found_home = 0;

    if (spec->uid_user && *spec->uid_user && !strchr(spec->uid_user, '/')) {
      char *p = xmprintf("%s/home/%s", target_dir, spec->uid_user);

      if (!lstat(p, &st_home)) found_home = 1;
      free(p);
      if (!found_home) {
        p = xmprintf("%s/%s", target_dir, spec->uid_user);
        if (!lstat(p, &st_home) && S_ISDIR(st_home.st_mode)) found_home = 1;
        free(p);
      }
    }

    if (found_home) {
      if (spec->has_uid && st_home.st_uid != spec->target_uid) {
        uid_from = st_home.st_uid;
        uid_to = spec->target_uid;
        uid_cnt = 1;
      }
      if (have_want_gid && st_home.st_gid != want_gid) {
        gid_from = st_home.st_gid;
        gid_to = want_gid;
        gid_cnt = 1;
      }
    } else {
      int have_root = !lstat(target_dir, &st_root);

      if (spec->has_uid) {
        if (have_root && st_root.st_uid != 0 &&
            st_root.st_uid != spec->target_uid) {
          uid_from = st_root.st_uid;
          uid_to = spec->target_uid;
          uid_cnt = 1;
        } else if (spec->target_uid != 1000) {
          uid_from = 1000;
          uid_to = spec->target_uid;
          uid_cnt = 1;
        }
      }
      if (have_want_gid) {
        if (have_root && st_root.st_gid != 0 &&
            st_root.st_gid != want_gid) {
          gid_from = st_root.st_gid;
          gid_to = want_gid;
          gid_cnt = 1;
        } else if (spec->has_gid && want_gid != 1000) {
          gid_from = 1000;
          gid_to = want_gid;
          gid_cnt = 1;
        }
      }
    }

    if (!uid_cnt && !gid_cnt) {
      if (FLAG(v))
        printf("idmap '%s': on-disk ownership already matches target\n", dir);
      free(real_dir);
      return 0;
    }

    ns_fd = create_swap_userns(uid_from, uid_to, uid_cnt,
                               gid_from, gid_to, gid_cnt);
    if (ns_fd < 0) {
      saved_err = errno;
      umount2(target_dir, MNT_DETACH);
      free(real_dir);
      errno = saved_err;
      perror_msg("idmap userns '%s'", dir);
      return -1;
    }
  }

  if (FLAG(v) && (uid_cnt || gid_cnt))
    printf("idmap '%s': uid %u<->%u (cnt=%u), gid %u<->%u (cnt=%u)\n",
           dir, uid_from, uid_to, uid_cnt, gid_from, gid_to, gid_cnt);

  if (flags & MS_REC) {
    ot_flags |= AT_RECURSIVE;
    ms_flags |= AT_RECURSIVE;
  }

  tree_fd = syscall(__NR_open_tree, AT_FDCWD, target_dir, ot_flags);
  if (tree_fd < 0) {
    saved_err = errno;
    close(ns_fd);
    umount2(target_dir, MNT_DETACH);
    free(real_dir);
    errno = saved_err;
    perror_msg("open_tree '%s'", dir);
    return -1;
  }

  memset(&attr, 0, sizeof(attr));
  attr.attr_set = MOUNT_ATTR_IDMAP;
  attr.userns_fd = (uint64_t)ns_fd;

  if (syscall(__NR_mount_setattr, tree_fd, "", ms_flags,
              &attr, sizeof(attr)) < 0) {
    saved_err = errno;
    close(tree_fd);
    close(ns_fd);
    // If explicit -o idmap= was requested, fail cleanly; if -o uid= was passed
    // on a filesystem without FS_ALLOW_IDMAP (EINVAL), keep mount with warning.
    if (!spec->has_idmap && saved_err == EINVAL) {
      fprintf(stderr, "mount: warning: '%s' filesystem does not support VFS idmapping\n", dir);
      free(real_dir);
      return 0;
    }
    umount2(target_dir, MNT_DETACH);
    free(real_dir);
    errno = saved_err;
    perror_msg("mount_setattr(MOUNT_ATTR_IDMAP) '%s'", dir);
    return -1;
  }

  close(ns_fd);

  if (umount2(target_dir, MNT_DETACH) < 0) {
    saved_err = errno;
    close(tree_fd);
    free(real_dir);
    errno = saved_err;
    perror_msg("umount2 '%s'", dir);
    return -1;
  }

  if (syscall(__NR_move_mount, tree_fd, "", AT_FDCWD, target_dir,
              MOVE_MOUNT_F_EMPTY_PATH | MOVE_MOUNT_T_SYMLINKS) < 0) {
    saved_err = errno;
    close(tree_fd);
    free(real_dir);
    errno = saved_err;
    perror_msg("move_mount '%s'", dir);
    return -1;
  }

  close(tree_fd);
  free(real_dir);
  return 0;
}
#endif

static int try_external_mount_helper(const char *type, char *dev, char *dir,
  unsigned long flags, const char *helper_opts, int *helper_rc)
{
  static const char *const dirs[] = {
    "/usr/sbin", "/usr/bin", "/sbin", "/bin"
  };
  char path[256], *fopts = 0, *argv[8];
  size_t i;
  int ac = 0, rc;

  if (FLAG(i) || !type || !*type || strchr(type, '/')) return -1;
  for (i = 0; i < ARRAY_LEN(dirs); i++) {
    snprintf(path, sizeof(path), "%s/mount.%s", dirs[i], type);
    if (!access(path, X_OK)) goto found;
    if (!strcmp(type, "ntfs")) {
      snprintf(path, sizeof(path), "%s/mount.ntfs-3g", dirs[i]);
      if (!access(path, X_OK)) goto found;
    }
  }
  return -1;

found:
  comma_collate(&fopts, (flags & MS_RDONLY) ? "ro" : "rw");
  if (flags & MS_NOSUID) comma_collate(&fopts, "nosuid");
  if (flags & MS_NODEV) comma_collate(&fopts, "nodev");
  if (flags & MS_NOEXEC) comma_collate(&fopts, "noexec");
  if (flags & MS_NOATIME) comma_collate(&fopts, "noatime");
  if (flags & MS_RELATIME) comma_collate(&fopts, "relatime");
  if (flags & MS_SYNCHRONOUS) comma_collate(&fopts, "sync");
  if (flags & MS_REMOUNT) comma_collate(&fopts, "remount");
  if (helper_opts && *helper_opts) comma_collate(&fopts, (char *)helper_opts);

  if (FLAG(v))
    printf("try helper '%s' for '%s' on '%s'\n", path, dev, dir);
  fflush(0);

  // mount(8) external helper convention: mount.<type> spec dir [-v] [-o opts]
  argv[ac++] = path;
  argv[ac++] = dev;
  argv[ac++] = dir;
  if (FLAG(v)) argv[ac++] = "-v";
  if (fopts && *fopts) {
    argv[ac++] = "-o";
    argv[ac++] = fopts;
  }
  argv[ac] = 0;
  rc = xrun(argv);
  free(fopts);
  if (rc) toys.exitval = rc;
  if (helper_rc) *helper_rc = rc;
  return 0;
}

static void mount_filesystem(char *dev, char *dir, char *type,
  unsigned long flags, char *opts)
{
  FILE *fp = 0;
  int rc = EINVAL, used_native_uid = 0;
  char *buf = 0, *opts_stripped = 0, *opts_native_uid = 0;
  struct idmap_spec idspec;

  if (FLAG(f)) return;

  if (getuid()) {
    if (TT.okuser) TT.okuser = 0;
    else {
      error_msg("'%s' not user mountable in fstab", dev);

      return;
    }
  }

  if (strstart(&dev, "UUID=")) {
    char *s = chomp(xrunread((char *[]){"blkid", "-U", dev, 0}, 0));

    if (!s || !*s || strlen(s)>=sizeof(toybuf)) {
      free(s);
      return error_msg("No uuid %s", dev);
    }
    strcpy(dev = toybuf, s);
    free(s);
  } else if (strstart(&dev, "LABEL=")) {
    char *s = chomp(xrunread((char *[]){"blkid", "-L", dev, 0}, 0));

    if (!s || !*s || strlen(s)>=sizeof(toybuf)) {
      free(s);
      return error_msg("No label %s", dev);
    }
    strcpy(dev = toybuf, s);
    free(s);
  } else if (strstart(&dev, "PARTUUID=")) {
    char *p = xmprintf("/dev/disk/by-partuuid/%s", dev), *s = xabspath(p, 1);

    free(p);
    if (!s || strlen(s)>=sizeof(toybuf)) {
      free(s);
      return error_msg("No partuuid %s", dev);
    }
    strcpy(dev = toybuf, s);
    free(s);
  } else if (strstart(&dev, "PARTLABEL=")) {
    char *p = xmprintf("/dev/disk/by-partlabel/%s", dev), *s = xabspath(p, 1);

    free(p);
    if (!s || strlen(s)>=sizeof(toybuf)) {
      free(s);
      return error_msg("No partlabel %s", dev);
    }
    strcpy(dev = toybuf, s);
    free(s);
  }

  extract_idmap_opts(opts, &idspec, &opts_stripped, &opts_native_uid);
  if (idspec.do_mkdir && dir && access(dir, F_OK) != 0) {
    if (mkpathat(AT_FDCWD, dir, idspec.mkdir_mode, MKPATHAT_MAKE|MKPATHAT_MKLAST))
      perror_exit("mkdir '%s'", dir);
  }

  // Autodetect bind mount or filesystem type

  if (type && (!strcmp(type, "auto") || !strcmp(type, "none"))) type = 0;
  if (flags & MS_MOVE) {
    if (type) error_exit("--move with -t");
  } else if (!type) {
    struct stat stdev, stdir;

    // file on file or dir on dir is a --bind mount.
    if (!stat(dev, &stdev) && !stat(dir, &stdir)
        && ((S_ISREG(stdev.st_mode) && S_ISREG(stdir.st_mode))
            || (S_ISDIR(stdev.st_mode) && S_ISDIR(stdir.st_mode))))
    {
      flags ^= MS_REC;
      flags |= MS_BIND;
    } else fp = xfopen("/proc/filesystems", "r");
  } else if (!strcmp(type, "ignore")) {
    goto cleanup;
  } else if (!strcmp(type, "swap")) {
    if (!FLAG(a)) toys.exitval |= xrun((char *[]){"swapon", "--", dev, 0});
    goto cleanup;
  }

  for (;;) {
    int fd = -1, ro = 0;
    char *call_opts;

    // If type wasn't specified, try all of them in order.
    if (fp && !buf) {
      size_t i;

      if (getline(&buf, &i, fp)<1) {
        char *detected = chomp(xrunread((char *[]){"fstype", dev, 0}, 0));
        int hrc = 0;

        if (detected && *detected && strcmp(detected, "unknown") &&
            !try_external_mount_helper(detected, dev, dir, flags,
                                       fs_has_native_uid_gid(detected, flags)
                                         ? opts_native_uid : opts_stripped,
                                       &hrc)) {
          free(detected);
          rc = hrc;
          used_native_uid = 1;
          break;
        }
        free(detected);
        error_msg("%s: need -t", dev);
        break;
      }
      type = buf;
      // skip nodev devices
      if (!isspace(*type)) {
        free(buf);
        buf = 0;

        continue;
      }
      // trim whitespace
      while (isspace(*type)) type++;
      i = strlen(type);
      if (i) type[i-1] = 0;
      // fuseblk requires a FUSE daemon fd= option and cannot be raw-mounted
      if (!strcmp(type, "fuseblk")) {
        free(buf);
        buf = 0;

        continue;
      }
    }

    used_native_uid = fs_has_native_uid_gid(type, flags);
    call_opts = used_native_uid ? opts_native_uid : opts_stripped;

    if (FLAG(v)) printf("try '%s' type '%s' on '%s'\n", dev, type, dir);
    for (;;) {
      rc = mount(dev, dir, type, flags, call_opts);
      // Did we succeed, fail unrecoverably, or already try read-only?
      if (!rc || (errno != EACCES && errno != EROFS) || (flags&MS_RDONLY))
        break;
      // If we haven't already tried it, use the BLKROSET ioctl to ensure
      // that the underlying device isn't read-only.
      if (fd == -1) {
        if (FLAG(v))
          printf("trying BLKROSET ioctl on '%s'\n", dev);
        if (-1 != (fd = open(dev, O_RDONLY))) {
          rc = ioctl(fd, BLKROSET, &ro);
          close(fd);
          if (!rc) continue;
        }
      }
      fprintf(stderr, "'%s' is read-only\n", dev);
      flags |= MS_RDONLY;
    }

    // Trying to autodetect loop mounts like bind mounts above (file on dir)
    // isn't good enough because "mount -t ext2 fs.img dir" is valid, but if
    // you _do_ accept loop mounts with -t how do you tell "-t cifs" isn't
    // looking for a block device if it's not in /proc/filesystems yet
    // because the fs module won't be loaded until you try the mount, and
    // if you can't then DEVICE existing as a file would cause a false
    // positive loopback mount (so "touch servername" becomes a potential
    // denial of service attack...)
    //
    // Solution: try the mount, let the kernel tell us it wanted a block
    // device, then do the loopback setup and retry the mount.

    if (rc && errno == ENOTBLK) {
      char *losetup[] = {"losetup", (flags&MS_RDONLY)?"-fsr":"-fs", dev, 0};

      if ((dev = chomp(xrunread(losetup, 0)))) continue;
      error_msg("%s failed", *losetup);
      break;
    }

    if (rc && !fp && type && errno == ENODEV) {
      int hrc = 0;

      if (!try_external_mount_helper(type, dev, dir, flags, call_opts, &hrc)) {
        free(buf);
        buf = 0;
        rc = hrc;
        used_native_uid = 1;
        break;
      }
    }

    free(buf);
    buf = 0;
    if (!rc) break;
    if (fp && (errno == EINVAL || errno == EBUSY)) continue;

    perror_msg("'%s'->'%s'", dev, dir);

    break;
  }
  if (fp) fclose(fp);

#ifdef __linux__
  if (!rc && (idspec.has_idmap ||
              (!used_native_uid && (idspec.has_uid || idspec.has_gid)))) {
    apply_vfs_idmap(dir, flags, &idspec);
  }
#endif

cleanup:
  free(opts_stripped);
  free(opts_native_uid);
  free_idmap_spec(&idspec);
}

void mount_main(void)
{
  char *opts = 0, *dev = 0, *dir = 0, **ss;
  long flags = MS_SILENT;
  struct arg_list *o;
  struct mtab_list *mtl, *mtl2 = 0, *mm, *remount;

// TODO
// remount
//   - overmounts
// shared subtree
// -o parsed after fstab options
// test if mountpoint already exists (-o noremount?)

  // First pass; just accumulate string, don't parse flags yet. (This is so
  // we can modify fstab entries with -a, or mtab with remount.)
  for (o = TT.o; o; o = o->next) comma_collate(&opts, o->arg);
  if (FLAG(r)) comma_collate(&opts, "ro");
  if (FLAG(w)) comma_collate(&opts, "rw");
  if (FLAG(R)) comma_collate(&opts, "rbind");

  // Treat each --option as -o option
  for (ss = toys.optargs; *ss; ss++) {
    char *sss = *ss;

    // If you realy, really want to mount a file named "--", we support it.
    if (sss[0]=='-' && sss[1]=='-' && sss[2]) comma_collate(&opts, sss+2);
    else if (!dev) dev = sss;
    else if (!dir) dir = sss;
    // same message as lib/args.c ">2" which we can't use because --opts count
    else error_exit("Max 2 arguments\n");
  }

  if (FLAG(a) && dir) error_exit("-a with >1 arg");

  // For remount we need _last_ match (in case of overmounts), so traverse
  // in reverse order. (Yes I'm using remount as a boolean for a bit here,
  // the double cast is to get gcc to shut up about it.)
  remount = (void *)(long)comma_scan(opts, "remount", 0);
  if ((FLAG(a) && !access("/proc/mounts", R_OK)) || remount) {
    mm = dlist_terminate(mtl = mtl2 = xgetmountlist(0));
    if (remount) remount = mm;
  }

  // Do we need to do an /etc/fstab trawl?
  // This covers -a, -o remount, one argument, all user mounts
  if (FLAG(a) || (dev && (!dir || getuid() || remount))) {
    if (!remount) dlist_terminate(mtl = xgetmountlist("/etc/fstab"));

    for (mm = remount ? remount : mtl; mm; mm = (remount ? mm->prev : mm->next))
    {
      char *aopts = 0;
      struct mtab_list *mmm = 0;
      unsigned long aflags;
      int noauto, len;

      // Check for noauto and get it out of the option list. (Unknown options
      // that make it to the kernel give filesystem drivers indigestion.)
      noauto = comma_scan(mm->opts, "noauto", 1);

      if (FLAG(a)) {
        // "mount -a /path" to mount all entries under /path
        if (dev) {
           len = strlen(dev);
           if (strncmp(dev, mm->dir, len)
               || (mm->dir[len] && mm->dir[len] != '/')) continue;
        } else if (noauto) continue; // never present in the remount case
        if (!strcmp(mm->type, "swap") || !strcmp(mm->type, "sw")) continue;
        if (!mountlist_istype(mm, TT.t) || !comma_scanall(mm->opts, TT.O))
          continue;
      } else {
        if (dir && strcmp(dir, mm->dir)) continue;
        if (strcmp(dev, mm->device) && (dir || strcmp(dev, mm->dir))) continue;
      }

      // Don't overmount the same dev on the same directory
      // (Unless root explicitly says to in non -a mode.)
      if (mtl2 && !remount)
        for (mmm = mtl2; mmm; mmm = mmm->next)
          if (!strcmp(mm->dir, mmm->dir) &&
              (!strcmp(mm->device, mmm->device) || !strcmp(mm->dir, "/")))
            break;

      // user only counts from fstab, not opts.
      if (!mmm) {
        TT.okuser = comma_scan(mm->opts, "user", 1);
        aflags = flag_opts(mm->opts, flags, &aopts);
        aflags = flag_opts(opts, aflags, &aopts);

        mount_filesystem(mm->device, mm->dir, mm->type, aflags, aopts);
      } // TODO else if (getuid()) error_msg("already there") ?
      free(aopts);

      if (!FLAG(a)) break;
    }
    if (CFG_TOYBOX_FREE) {
      llist_traverse(mtl, free);
      llist_traverse(mtl2, free);
    }
    if (!mm && !FLAG(a))
      error_exit("'%s' not in %s", dir ? dir : dev,
                 remount ? "/proc/mounts" : "fstab");

  // show mounts from /proc/mounts
  } else if (!dev) {
    for (mtl = xgetmountlist(0); mtl && (mm = dlist_pop(&mtl)); free(mm)) {
      char *s = mm->device, *ss = "", *temp;
      struct stat st;

      if (TT.t && strcmp(TT.t, mm->type)) continue;
      if (*s == '/') {
        if (!stat(mm->device, &st) && S_ISBLK(st.st_mode) &&
            dev_major(st.st_rdev)==7)
        {
          temp = xmprintf("/sys/block/loop%d/loop/backing_file",
            dev_minor(st.st_rdev));
          s = chomp(readfile(temp, 0, 0));
          free(temp);
          if (s) {
            ss = xmprintf(",file=%s"+!*mm->opts, s);
            free(s);
          };
        }
        s = xabspath(mm->device, 0);
      }
      xprintf("%s on %s type %s (%s%s)\n", s, mm->dir, mm->type, mm->opts, ss);
      if (s != mm->device) free(s);
      if (*ss) free(ss);
    }

  // two arguments
  } else {
    char *more = 0;

    flags = flag_opts(opts, flags, &more);
    mount_filesystem(dev, dir, TT.t, flags, more);
    if (CFG_TOYBOX_FREE) free(more);
  }
}
