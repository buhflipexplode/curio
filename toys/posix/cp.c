/* Copyright 2008 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/cp.html
 * And http://opengroup.org/onlinepubs/9699919799/utilities/mv.html
 * And http://refspecs.linuxfoundation.org/LSB_5.0.0/LSB-Core-generic/LSB-Core-generic.html#INSTALL
 *
 * Posix says "cp -Rf dir file" shouldn't delete file, but our -f does.
 *
 * Deviations from posix: -adlnrsvF, --preserve... about half the
 * functionality in this cp isn't in posix. Posix is stuck in the 1970's.
 *
 * TODO: --preserve=links
 * TODO: what's this _CP_mode system.posix_acl_ business? We chmod()?

// options shared between mv/cp must be in same order (right to left)
// for FLAG macros to work out right in shared infrastructure.

USE_CP(NEWTOY(cp, "<1(preserve):;(no-preserve):(sparse):(reflink):;(attributes-only)D(parents)R(recursive)HLPprudaslv(verbose)nF(remove-destination)fit:(target-directory)T(no-target-directory)b(backup):;S:(suffix)[-HLPd][-niu][+Rr]", TOYFLAG_BIN))
USE_MV(NEWTOY(mv, "<1x(swap)v(verbose)nF(remove-destination)fit:(target-directory)T(no-target-directory)b(backup):;S:(suffix)[-ni]", TOYFLAG_BIN))

config CP
  bool "cp"
  default y
  help
    usage: cp [-abDdFfHiLlnPpRrsTuv] [--preserve=motcxa] [-S SUFFIX] [-t TARGET] SOURCE... [DEST]

    Copy files from SOURCE to DEST.  If more than one SOURCE, DEST must
    be a directory.

    -a	Same as -dpr
    -b	Rename an existing DEST to a backup (--backup[=none|numbered|existing|simple])
    -D	Create leading dirs under DEST (--parents)
    -d	Don't dereference symlinks
    -F	Delete any existing DEST first (--remove-destination)
    -f	Delete destination files we can't write to
    -H	Follow symlinks listed on command line
    -i	Interactive, prompt before overwriting existing DEST
    -L	Follow all symlinks
    -l	Hard link instead of copy
    -n	No clobber (don't overwrite DEST)
    -P	Do not follow symlinks
    -p	Preserve timestamps, ownership, and mode
    -R	Recurse into subdirectories (DEST must be a directory)
    -r	Synonym for -R
    -S	Backup suffix, default ~ or $SIMPLE_BACKUP_SUFFIX (--suffix)
    -s	Symlink instead of copy
    -T	DEST always treated as file, max 2 arguments
    -t	Copy to TARGET dir (no DEST)
    -u	Update (keep newest mtime)
    -v	Verbose

    --attributes-only  Create DEST with the attributes of SOURCE but no data
    --no-preserve=LIST Don't preserve these (same words as --preserve)
    --reflink[=WHEN]   Clone data where the filesystem allows (auto, always, never)
    --sparse=WHEN      Accepted (auto, always, never); holes in SOURCE are kept

    Arguments to --preserve are the first letter(s) of:

            mode - permissions (ignore umask for rwx, copy suid and sticky bit)
       ownership - user and group
      timestamps - file creation, modification, and access times.
         context - security context
           xattr - extended attributes
             all - all of the above

config MV
  bool "mv"
  default y
  help
    usage: mv [-bFfinTvx] [-S SUFFIX] [-t TARGET] SOURCE... [DEST]

    -b	Rename an existing DEST to a backup (--backup[=none|numbered|existing|simple])
    -F	Delete any existing DEST first (--remove-destination)
    -f	Force copy by deleting destination file
    -S	Backup suffix, default ~ or $SIMPLE_BACKUP_SUFFIX (--suffix)
    -i	Interactive, prompt before overwriting existing DEST
    -n	No clobber (don't overwrite DEST)
    -t	Move to TARGET dir (no DEST)
    -T	DEST always treated as file, max 2 arguments
    -v	Verbose
    -x	Atomically exchange source/dest (--swap)

*/

#define FORCE_FLAGS
#define FOR_cp
#include "toys.h"

// A name in a message is quoted as the GNU programs do.
#define QN(s) quote_name(s, Q_ALWAYS)

#ifndef FICLONE
#define FICLONE _IOW(0x94, 9, int)
#endif

GLOBALS(
  union {
    // cp's options (mv has the first three)
    struct {
      char *S, *b, *t, *reflink, *sparse, *no_preserve, *preserve;
    } c;
  };

  char *destname;
  struct stat top;
  int (*callback)(struct dirtree *try);
  uid_t uid;
  gid_t gid;
  int pflags, nomode;
  struct cp_link {
    struct cp_link *next;
    dev_t dev;
    ino_t ino;
    char *dest;
  } *links;
)

struct cp_preserve {
  char *name;
} static const cp_preserve[] = TAGGED_ARRAY(CP,
  {"mode"}, {"ownership"}, {"timestamps"}, {"context"}, {"xattr"},
);

void cp_xattr(int fdin, int fdout, char *file)
{
  ssize_t listlen, len;
  char *name, *value, *list;

  if (!(TT.pflags&(_CP_xattr|_CP_context))) return;
  if ((listlen = xattr_flist(fdin, 0, 0))<1) return;

  list = xmalloc(listlen);
  xattr_flist(fdin, list, listlen);
  for (name = list; name-list < listlen; name += strlen(name)+1) {
    // context copies security, xattr copies everything else
    len = strncmp(name, "security.", 9) ? _CP_xattr : _CP_context;
    if (!(TT.pflags&len)) continue;
    if ((len = xattr_fget(fdin, name, 0, 0))>0) {
      value = xmalloc(len);
      if (len == xattr_fget(fdin, name, value, len))
        if (xattr_fset(fdout, name, value, len, 0))
          perror_msg("%s setxattr(%s=%s)", file, name, value);
      free(value);
    }
  }
  free(list);
}

// Callback from dirtree_read() for each file/directory under a source dir.

// traverses two directories in parallel: try->dirfd is source dir,
// try->extra is dest dir. TODO: filehandle exhaustion?

// Copy file data, --sparse=always turns blocks of zeroes into holes and
// --reflink tries to share the data blocks first.
static void copy_data(int fdin, int fdout, struct stat *st)
{
  char *sparse = TT.c.sparse, *reflink = FLAG(reflink) ? TT.c.reflink ? : "always" : 0;

  if (reflink && strcmp(reflink, "never") && !ioctl(fdout, FICLONE, fdin)) return;
  if (reflink && !strcmp(reflink, "always"))
    error_msg("failed to clone: %s", strerror(errno));
  if (sparse && !strcmp(sparse, "always")) {
    int len;
    off_t pos = 0;

    while ((len = readall(fdin, toybuf, 4096))>0) {
      int i;

      for (i = 0; i<len && !toybuf[i]; i++);
      if (i==len) pos = lseek(fdout, len, SEEK_CUR);
      else xwrite(fdout, toybuf, len);
    }
    if (pos && ftruncate(fdout, lseek(fdout, 0, SEEK_CUR))) perror_msg("truncate");
  } else xsendfile(fdin, fdout);
}

static int cp_node(struct dirtree *try)
{
  int fdout = -1, cfd = try->parent ? try->parent->extra : AT_FDCWD,
      save = DIRTREE_SAVE*(CFG_MV && *toys.which->name == 'm'), rc = 0, rr = 0,
      tfd = dirtree_parentfd(try);
  char *s = 0, *catch = try->parent ? try->name : TT.destname, *err = "%s";
  struct stat cst;

  if (!dirtree_notdotdot(try)) return 0;

  // If returning from COMEAGAIN, jump straight to -p logic at end.
  if (S_ISDIR(try->st.st_mode) && (try->again&DIRTREE_COMEAGAIN)) {
    fdout = try->extra;
    err = 0;

    // If mv child had a problem, free data and don't try to delete parent dir.
    if (try->child) {
      save = 0;
      llist_traverse(try->child, free);
    }

    cp_xattr(try->dirfd, try->extra, catch);
  } else {
    // -d is only the same as -r for symlinks, not for directories
    if (S_ISLNK(try->st.st_mode) && FLAG(d)) rr++;

    // Detect recursive copies via repeated top node (cp -R .. .) or
    // identical source/target (fun with hardlinks).
    if ((same_file(&TT.top, &try->st) && (catch = TT.destname))
        || (!fstatat(cfd, catch, &cst, 0) && same_file(&cst, &try->st)))
    {
      err = dirtree_path(try, 0);
      error_msg("%s and %s are the same file", QN(err), QN(catch));
      free(err);

      return save;
    }

    // -a preserves hard links between the files it copies
    if (FLAG(a) && S_ISREG(try->st.st_mode) && try->st.st_nlink>1 && !FLAG(l)) {
      struct cp_link *cl;

      for (cl = TT.links; cl; cl = cl->next)
        if (cl->dev==try->st.st_dev && cl->ino==try->st.st_ino) break;
      if (cl) {
        unlinkat(cfd, catch, 0);
        if (!linkat(AT_FDCWD, cl->dest, cfd, catch, 0)) return save;
      }
    }

    // Handle -inuvF
    if (!faccessat(cfd, catch, F_OK, 0) && !S_ISDIR(cst.st_mode)) {
      if (S_ISDIR(try->st.st_mode))
        error_msg("dir at %s", QN(s = dirtree_path(try, 0)));
      else if (FLAG(F) && unlinkat(cfd, catch, 0))
        error_msg("unlink %s", QN(catch));
      else if (FLAG(i)) {
        fprintf(stderr, "%s: overwrite %s", toys.which->name, QN(catch));
        if (yesno(0)) rc++;
      } else if (!(FLAG(u) && nanodiff(&try->st.st_mtim, &cst.st_mtim)>0)
                 && !FLAG(n)) rc++;
      free(s);
      if (!rc) return save;
    }

    if (FLAG(v)) {
      printf("%s%s -> %s\n", (CFG_MV && *toys.which->name == 'm')
        ? "renamed " : "", QN(s = dirtree_path(try, 0)), QN(catch));
      free(s);
    }

    // Loop for -f retry after unlink
    do {
      int ii, fdin = -1;

      // directory, hardlink, symlink, mknod (char, block, fifo, socket), file

      // Copy directory

      if (S_ISDIR(try->st.st_mode)) {
        struct stat st2;

        if (!FLAG(a) && !FLAG(r) && !rr) {
          error_msg("-r not specified; omitting directory %s",
            QN(s = dirtree_path(try, 0)));
          free(s);
          err = 0;
          break;
        }

        // Always make directory writeable to us, so we can create files in it.
        //
        // Yes, there's a race window between mkdir() and open() so it's
        // possible that -p can be made to chown a directory other than the one
        // we created. The closest we can do to closing this is make sure
        // that what we open _is_ a directory rather than something else.

        if (!mkdirat(cfd, catch, try->st.st_mode | 0200) || errno == EEXIST)
          if (-1 != (try->extra = openat(cfd, catch, O_NOFOLLOW)))
            if (!fstat(try->extra, &st2) && S_ISDIR(st2.st_mode))
              return DIRTREE_COMEAGAIN | DIRTREE_SYMFOLLOW*FLAG(L);

      // Hardlink

      } else if (FLAG(l)) {
        if (!linkat(tfd, try->name, cfd, catch, 0)) err = 0;

      // Copy tree as symlinks. For non-absolute paths this involves
      // appending the right number of .. entries as you go down the tree.

      } else if (FLAG(s)) {
        char *s, *s2;
        struct dirtree *or;

        s = dirtree_path(try, 0);
        for (ii = 0, or = try; or->parent; or = or->parent) ii++;
        if (*or->name == '/') ii = 0;
        if (ii) {
          s2 = xmprintf("%*c%s", 3*ii, ' ', s);
          free(s);
          s = s2;
          while(ii--) {
            memcpy(s2, "../", 3);
            s2 += 3;
          }
        }
        if (!symlinkat(s, cfd, catch)) {
          err = 0;
          fdout = AT_FDCWD;
        }
        free(s);

      // Do something _other_ than copy contents of a file?
      } else if (!S_ISREG(try->st.st_mode)
                 && (try->parent||FLAG(a)||FLAG(P)||FLAG(r)||rr))
      {
        // make symlink, or make block/char/fifo/socket
        if (S_ISLNK(try->st.st_mode)
            ? readlinkat0(tfd, try->name, toybuf, sizeof(toybuf)) &&
              (!unlinkat(cfd, catch, 0) || ENOENT == errno) &&
              !symlinkat(toybuf, cfd, catch)
            : !mknodat(cfd, catch, try->st.st_mode, try->st.st_rdev))
        {
          err = 0;
          fdout = AT_FDCWD;
        }

      // Copy contents of file.
      } else {
        fdin = openat(tfd, try->name, O_RDONLY);
        if (fdin < 0) {
          catch = try->name;
          break;
        }

        // When copying contents use symlink target's attributes
        if (S_ISLNK(try->st.st_mode)) fstat(fdin, &try->st);
        fdout = openat(cfd, catch, O_RDWR|O_CREAT|O_TRUNC*!FLAG(attributes_only),
          TT.nomode ? 0666 : try->st.st_mode);
        if (fdout >= 0) {
          if (!FLAG(attributes_only)) copy_data(fdin, fdout, &try->st);
          err = 0;
        }

        cp_xattr(fdin, fdout, catch);
        if (FLAG(a) && try->st.st_nlink>1 && fdout >= 0) {
          struct dirtree *top;
          struct cp_link *cl = xzalloc(sizeof(struct cp_link));

          for (top = try; top->parent; top = top->parent);
          s = dirtree_path(try, 0);
          cl->dev = try->st.st_dev;
          cl->ino = try->st.st_ino;
          cl->dest = xmprintf("%s%s", TT.destname, s+strlen(top->name));
          cl->next = TT.links;
          TT.links = cl;
          free(s);
        }
      }
      if (fdin != -1) close(fdin);
    } while (err && (FLAG(f)||FLAG(n)) && !unlinkat(cfd, catch, 0));
  }

  // Did we make a thing?
  if (fdout != -1) {
    // Inability to set --preserve isn't fatal, some require root access.

    // ownership
    if (TT.pflags & _CP_ownership) {

      // permission bits already correct for mknod and don't apply to symlink
      // If we can't get a filehandle to the actual object, use racy functions
      if (fdout == AT_FDCWD)
        rc = fchownat(cfd, catch, try->st.st_uid, try->st.st_gid,
                      AT_SYMLINK_NOFOLLOW);
      else rc = fchown(fdout, try->st.st_uid, try->st.st_gid);
      if (rc && !geteuid()) {
        char *pp;

        perror_msg("chown %s", QN(pp = dirtree_path(try, 0)));
        free(pp);
      }
    }

    // timestamp
    if (TT.pflags & _CP_timestamps) {
      struct timespec times[] = {try->st.st_atim, try->st.st_mtim};

      if (fdout == AT_FDCWD) utimensat(cfd, catch, times, AT_SYMLINK_NOFOLLOW);
      else futimens(fdout, times);
    }

    // mode comes last because other syscalls can strip suid bit
    if (fdout != AT_FDCWD) {
      if (TT.pflags & _CP_mode) fchmod(fdout, try->st.st_mode);
      xclose(fdout);
    }

    if (save)
      if (unlinkat(tfd, try->name, S_ISDIR(try->st.st_mode) ? AT_REMOVEDIR :0))
        err = "%s";
  }

  if (err) {
    if (catch == try->name) {
      s = dirtree_path(try, 0);
      while (try->parent) try = try->parent;
      catch = xmprintf("%s%s", TT.destname, s+strlen(try->name));
      free(s);
      s = catch;
    } else s = 0;
    perror_msg(err, catch);
    free(s);
  }

  return 0;
}

// -b: rename an existing destination to its backup name
static void do_backup(char *dest)
{
  struct stat st;
  char *bak;

  if (!FLAG(b) || lstat(dest, &st) || S_ISDIR(st.st_mode)) return;
  if ((bak = backup_name(dest, TT.c.b, TT.c.S))) {
    if (rename(dest, bak)) perror_msg("cannot backup %s", QN(dest));
    free(bak);
  }
}

void cp_main(void)
{
  char *tt = TT.c.t,
    *destname = tt ? : toys.optargs[--toys.optc];
  int i, destdir = !stat(destname, &TT.top);

  if (!toys.optc) error_exit("Needs 2 arguments");
  if (!destdir && errno==ENOENT && FLAG(D)) {
    if (tt && mkpathat(AT_FDCWD, tt, 0777, MKPATHAT_MAKE|MKPATHAT_MKLAST))
      perror_exit("-t %s", QN(tt));
    destdir = 1;
  } else {
    destdir = destdir && S_ISDIR(TT.top.st_mode);
    if (!destdir && (toys.optc>1 || FLAG(D) || tt)) {
      if (errno == ENOENT)
        error_exit("target %s: No such file or directory", QN(destname));
      error_exit("target %s is not a directory", QN(destname));
    }
  }

  if (FLAG(T)) {
    if (toys.optc>1) help_exit("Max 2 arguments");
    if (destdir)
      error_exit("cannot overwrite directory %s with non-directory %s",
        QN(destname), QN(toys.optargs[0]));
  }

  if (FLAG(a)||FLAG(p)) TT.pflags = _CP_mode|_CP_ownership|_CP_timestamps;

  // Not using comma_args() (yet?) because interpeting as letters.
  if (FLAG(preserve)) {
    char *pre = xstrdup(TT.c.preserve ? TT.c.preserve : "mot"), *s;

    if (comma_remove(pre, "all")) TT.pflags = ~0;
    for (i=0; i<ARRAY_LEN(cp_preserve); i++)
      while (comma_remove(pre, cp_preserve[i].name)) TT.pflags |= 1<<i;
    if (*pre) {

      // Try to interpret as letters, commas won't set anything this doesn't.
      for (s = pre; *s; s++) {
        for (i=0; i<ARRAY_LEN(cp_preserve); i++)
          if (*s == *cp_preserve[i].name) break;
        if (i == ARRAY_LEN(cp_preserve)) {
          if (*s == 'a') TT.pflags = ~0;
          else break;
        } else TT.pflags |= 1<<i;
      }

      if (*s) error_exit("bad --preserve=%s", pre);
    }
    free(pre);
  }
  // --no-preserve=LIST
  if (FLAG(no_preserve)) {
    char *np = xstrdup(TT.c.no_preserve), *s;

    if (comma_remove(np, "all")) TT.pflags = 0, TT.nomode = 1;
    for (i=0; i<ARRAY_LEN(cp_preserve); i++)
      while (comma_remove(np, cp_preserve[i].name)) {
        TT.pflags &= ~(1<<i);
        if (i == CP_mode) TT.nomode = 1;
      }
    for (s = np; *s; s++) {
      if (*s==',') continue;
      for (i=0; i<ARRAY_LEN(cp_preserve); i++)
        if (*s == *cp_preserve[i].name) break;
      if (i == ARRAY_LEN(cp_preserve)) error_exit("bad --no-preserve=%s", np);
      TT.pflags &= ~(1<<i);
      if (i == CP_mode) TT.nomode = 1;
    }
    free(np);
  }
  if (TT.pflags & _CP_mode) umask(0);
  if (!TT.callback) TT.callback = cp_node;

  // Loop through sources
  for (i=0; i<toys.optc; i++) {
    char *src = toys.optargs[i], *trail;
    int send = 1;

    if (!(trail = strrchr(src, '/')) || trail[1]) trail = 0;
    else while (trail>src && *trail=='/') *trail-- = 0;

    if (destdir) {
      char *s = FLAG(D) ? src : getbasename(src);

      TT.destname = xmprintf("%s/%s", destname, s);
      if (FLAG(D)) {
        if (!(s = fileunderdir(TT.destname, destname))) {
          error_msg("%s not under %s", TT.destname, destname);
          continue;
        }
        // TODO: .. follows abspath, not links...
        free(s);
        mkpath(TT.destname);
      }
    } else TT.destname = destname;

    // "mv across devices" triggers cp fallback path, so set that as default
    errno = EXDEV;
    if (CFG_MV && *toys.which->name == 'm') {
      if (!FLAG(f) || FLAG(n)) {
        struct stat st;
        int exists = !stat(TT.destname, &st);

        // Prompt if -i or file isn't writable.  Technically "is writable" is
        // more complicated (022 is not writeable by the owner, just everybody
        // _else_) but I don't care.
        if (exists && (FLAG(i) || (!(st.st_mode & 0222) && isatty(0)))) {
          fprintf(stderr, "%s: overwrite %s", toys.which->name,
            QN(TT.destname));
          if (!yesno(0)) send = 0;
          else unlink(TT.destname);
        }
        // if -n and dest exists, don't try to rename() or copy
        if (exists && FLAG(n)) send = 0;
      }
      if (send) {
        char *bak = FLAG(b) ? backup_name(TT.destname, TT.c.b, TT.c.S) : 0;
        struct stat st;

        if (bak && (lstat(TT.destname, &st) || S_ISDIR(st.st_mode) ||
          rename(TT.destname, bak))) free(bak), bak = 0;
        if (!(send = rename(src, TT.destname)) && FLAG(v)) {
          printf("renamed %s -> %s", QN(src), QN(TT.destname));
          if (bak) printf(" (backup: %s)", QN(bak));
          xputc('\n');
        }
        free(bak);
      }
      if (trail) trail[1] = '/';
    }

    // Copy if we didn't mv or hit an error, skipping nonexistent sources
    if (send && !(CFG_MV && *toys.which->name == 'm')) do_backup(TT.destname);
    if (send) {
      if (errno!=EXDEV || dirtree_flagread(src, DIRTREE_SHUTUP+
        DIRTREE_SYMFOLLOW*(FLAG(H)|FLAG(L)), TT.callback))
          perror_msg("cannot stat %s", QN(src));
    }
    if (destdir) free(TT.destname);
  }
}

// Export cp's flags into mv flag context.

static inline int cp_flag_dpr(void) { return FLAG_d|FLAG_p|FLAG_r; }

#define FOR_mv
#include <generated/flags.h>

void mv_main(void)
{
  toys.optflags |= cp_flag_dpr();
  TT.pflags =~0;

  if (FLAG(x)) {
    if (toys.optc != 2) error_exit("-x needs 2 args");
    if (rename_exchange(toys.optargs[0], toys.optargs[1]))
      perror_exit("-x %s %s", toys.optargs[0], toys.optargs[1]);
  } else cp_main();
}
