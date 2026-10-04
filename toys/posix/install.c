/* install.c - copy files and set their attributes
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Written for curio. The mode given with -m is applied exactly (the umask
 * does not change it) and the file is replaced by unlink and create.

USE_INSTALL(NEWTOY(install, "<1(strip-program):cC(compare)d(directory)D(create-leading)p(preserve-timestamps)s(strip)v(verbose)T(no-target-directory)t:(target-directory)m:(mode)o:(owner)g:(group)b(backup):;S:(suffix)", TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_UMASK))

config INSTALL
  bool "install"
  default y
  help
    usage: install [-CbcDdpsTv] [-o USER] [-g GROUP] [-m MODE] [-S SUFFIX] [-t TARGET] SOURCE... DEST

    Copy files and set attributes. With -t every SOURCE goes into the
    directory TARGET, otherwise DEST is the last argument: a directory that
    receives every SOURCE, or the new name of a single SOURCE.

    -b	Rename an existing DEST to a backup (--backup[=none|numbered|existing|simple])
    -C	Don't copy if DEST has the same data, mode and owner (--compare)
    -c	Ignored (compatibility)
    -D	Create leading directories of DEST (all of TARGET with -t)
    -d	Act like mkdir -p (--directory)
    -g	Make copy belong to GROUP (--group)
    -m	Set permissions to MODE, default 755 (--mode; not changed by umask)
    -o	Make copy belong to USER (--owner)
    -p	Preserve timestamps (--preserve-timestamps)
    -S	Backup suffix, default ~ or $SIMPLE_BACKUP_SUFFIX (--suffix)
    -s	Strip the copy with "strip" or --strip-program=PROG (--strip)
    -T	DEST is always a file (--no-target-directory)
    -t	Copy files to TARGET dir (--target-directory)
    -v	Verbose
*/

#define FOR_install
#include "toys.h"

GLOBALS(
  char *S, *b, *g, *o, *m, *t, *strip;

  unsigned mode;
  uid_t uid;
  gid_t gid;
)

// Same data, mode and owner as src?
static int same_content(char *src, char *dest, struct stat *sst)
{
  struct stat dst;
  int fa, fb, same = 0;

  if (stat(dest, &dst) || !S_ISREG(dst.st_mode) || sst->st_size!=dst.st_size
    || (dst.st_mode&07777)!=TT.mode
    || (TT.o && dst.st_uid!=TT.uid) || (TT.g && dst.st_gid!=TT.gid)) return 0;
  if ((fa = open(src, O_RDONLY))<0) return 0;
  if ((fb = open(dest, O_RDONLY))>=0) {
    off_t left = sst->st_size;

    same = 1;
    while (same && left>0) {
      int a = readall(fa, toybuf, sizeof(toybuf)/2),
          b = readall(fb, toybuf+sizeof(toybuf)/2, sizeof(toybuf)/2);

      if (a!=b || a<1 || memcmp(toybuf, toybuf+sizeof(toybuf)/2, a)) same = 0;
      left -= a;
    }
    close(fb);
  }
  close(fa);

  return same;
}

// Create parent directories of dest (all of dest if whole)
static int make_leading(char *dest, int whole)
{
  if (mkpathat(AT_FDCWD, dest, (0777&~toys.old_umask)|0300,
    MKPATHAT_MAKE|MKPATHAT_MKLAST*whole|MKPATHAT_VERBOSE*FLAG(v))) {
    error_msg("cannot create directory '%s': %s", dest, strerror(errno));

    return 1;
  }

  return 0;
}

static void install_file(char *src, char *dest)
{
  struct stat sst, dst;
  char *bak = 0;
  int fdin, fdout;

  if (stat(src, &sst)) return error_msg("cannot stat '%s': %s", src, strerror(errno));
  if (S_ISDIR(sst.st_mode)) return error_msg("omitting directory '%s'", src);
  if (!lstat(dest, &dst)) {
    if (S_ISDIR(dst.st_mode))
      return error_msg("cannot overwrite directory '%s' with non-directory '%s'",
        dest, src);
    if (same_file(&sst, &dst))
      return error_msg("'%s' and '%s' are the same file", src, dest);
  }
  if (FLAG(D) && !FLAG(t)) {
    char *dir = xstrdup(dest);
    char *s = strrchr(dir, '/');

    if (s && s>dir) {
      *s = 0;
      if (make_leading(dir, 1)) return free(dir);
    }
    free(dir);
  }
  if (FLAG(C) && same_content(src, dest, &sst)) return;

  if (!lstat(dest, &dst)) {
    if (FLAG(b)) bak = backup_name(dest, TT.b, TT.S);
    if (bak ? rename(dest, bak) : unlink(dest)) {
      error_msg("cannot %s '%s': %s", bak ? "backup" : "remove", dest,
        strerror(errno));
      return free(bak);
    }
  }

  if ((fdin = open(src, O_RDONLY))<0)
    return error_msg("cannot open '%s': %s", src, strerror(errno));
  if ((fdout = open(dest, O_WRONLY|O_CREAT|O_EXCL, 0600))<0) {
    error_msg("cannot create regular file '%s': %s", dest, strerror(errno));
    close(fdin);
    return free(bak);
  }
  if (xsendfile(fdin, fdout)<0) perror_msg("write '%s'", dest);
  close(fdin);

  if (FLAG(p)) {
    struct timespec ts[] = {sst.st_atim, sst.st_mtim};

    futimens(fdout, ts);
  }
  if (FLAG(o)||FLAG(g)) {
    if (fchown(fdout, FLAG(o) ? TT.uid : -1, FLAG(g) ? TT.gid : -1))
      perror_msg("cannot change ownership of '%s'", dest);
  }
  close(fdout);

  // Strip may rewrite the file, and chown clears setuid bits: mode is last
  if (FLAG(s) && xrun((char *[]){TT.strip ? : "strip", dest, 0}))
    toys.exitval = 1;
  if (chmod(dest, TT.mode)) perror_msg("cannot set permissions of '%s'", dest);

  if (FLAG(v)) {
    printf("'%s' -> '%s'", src, dest);
    if (bak) printf(" (backup: '%s')", bak);
    xputc('\n');
  }
  free(bak);
}

static void install_dirs(void)
{
  char **ss;

  for (ss = toys.optargs; *ss; ss++) {
    if (mkpathat(AT_FDCWD, *ss, TT.mode, MKPATHAT_MKLAST|MKPATHAT_MAKE
      |MKPATHAT_VERBOSE*FLAG(v))) {
      perror_msg("cannot create directory '%s'", *ss);
      continue;
    }
    if ((FLAG(g)||FLAG(o)) && chown(*ss, FLAG(o) ? TT.uid : -1,
      FLAG(g) ? TT.gid : -1)) perror_msg("cannot change ownership of '%s'", *ss);
    if (chmod(*ss, TT.mode)) perror_msg("cannot set permissions of '%s'", *ss);
  }
}

void install_main(void)
{
  char *dest = 0, *target = TT.t, **ss;
  struct stat st;
  int count = toys.optc, dir;

  // Directories made on the way are 755 whatever the umask was
  toys.old_umask = 022;
  TT.mode = TT.m ? string_to_mode(TT.m, 0) : 0755;
  if (FLAG(o)) TT.uid = xgetuid(TT.o);
  if (FLAG(g)) TT.gid = xgetgid(TT.g);
  if (FLAG(b) && TT.b) backup_name("", TT.b, TT.S);  // validate the backup type early

  if (FLAG(d)) return install_dirs();

  if (!FLAG(t)) {
    if (count<2) {
      error_msg("missing destination file operand after '%s'", toys.optargs[0]);
      help_exit(0);
    }
    dest = toys.optargs[--count];
    dir = !FLAG(T) && !stat(dest, &st) && S_ISDIR(st.st_mode);
    if (FLAG(T) && count>1) {
      error_msg("extra operand '%s'", toys.optargs[1]);
      help_exit(0);
    }
    if (!dir && count>1 && !FLAG(T))
      error_exit("target '%s' is not a directory", dest);
    if (FLAG(D) && !dir && !FLAG(T) && count==1 && dest[strlen(dest)-1]=='/')
      dir = 1;
    if (dir) target = dest;
  } else if (FLAG(D)) {
    if (make_leading(target, 1)) return;
  }

  if (target) {
    if (stat(target, &st) || !S_ISDIR(st.st_mode)) {
      if (FLAG(D) && !FLAG(t) && make_leading(target, 1)) return;
      if (stat(target, &st))
        error_exit("target '%s': %s", target, strerror(errno));
      if (!S_ISDIR(st.st_mode)) error_exit("target '%s' is not a directory", target);
    }
    for (ss = toys.optargs; count--; ss++) {
      char *to = xmprintf("%s/%s", target, getbasename(*ss));

      install_file(*ss, to);
      free(to);
    }
  } else install_file(toys.optargs[0], dest);
}
