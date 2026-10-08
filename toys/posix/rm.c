/* rm.c - remove files
 *
 * Copyright 2012 Rob Landley <rob@landley.net>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/rm.html

USE_RM(NEWTOY(rm, "(no-preserve-root)(preserve-root)(one-file-system)f(force)iR(recursive)r(recursive)v(verbose)dI[-fiI]", TOYFLAG_BIN))

config RM
  bool "rm"
  default y
  help
    usage: rm [-dfIiRrv] FILE...

    Remove each argument from the filesystem.

    -d	Remove empty directories too
    -f	Force: remove without confirmation, no error if it doesn't exist
    -I	Prompt once before removing three or more files or recursively
    -i	Interactive: prompt for confirmation
    -rR	Recursive: remove directory contents
    -v	Verbose

    --no-preserve-root removes "/" when asked, --one-file-system stays on
    the filesystem of each argument when recursing.
*/

#define FOR_rm
#include "toys.h"

GLOBALS(
  dev_t top_dev;
)

static int do_rm(struct dirtree *try)
{
  int fd=dirtree_parentfd(try), dir=S_ISDIR(try->st.st_mode), or=0, using=0;
  char *s;

  // Skip . and .. (yes, even explicitly on the command line: posix says to)
  if (isdotdot(try->name)) return 0;

  // Intentionally fail non-recursive attempts to remove even an empty dir
  // (via wrong flags to unlinkat) because POSIX says to. -d removes empty ones.
  if (dir && !FLAG(r) && !FLAG(R)) {
    if (FLAG(d)) using = AT_REMOVEDIR;
    goto skip;
  }

  // --one-file-system: don't descend into other filesystems
  if (dir && TT.top_dev && try->st.st_dev != TT.top_dev) {
    s = dirtree_path(try, 0);
    error_msg("skipping %s, since it's on a different device",
      quote_name(s, Q_ALWAYS));
    free(s);
    goto nodelete;
  }

  // This is either the posix section 2(b) prompt or the section 3 prompt.
  if (!FLAG(f)
    && (!S_ISLNK(try->st.st_mode) && faccessat(fd, try->name, W_OK, 0))) or++;

  // Posix section 1(a), don't prompt for nonexistent.
  if (or && errno == ENOENT) goto skip;

  if (!(dir && try->again) && ((or && isatty(0)) || FLAG(i))) {
    char *s = dirtree_path(try, 0);

    fprintf(stderr, "rm %s%s%s", or ? "ro " : "", dir ? "dir " : "", s);
    free(s);
    or = yesno(0);
    if (!or) goto nodelete;
  }

  // handle directory recursion
  if (dir) {
    using = AT_REMOVEDIR;
    // Handle chmod 000 directories when -f
    if (faccessat(fd, try->name, R_OK, 0)) {
      if (FLAG(f)) wfchmodat(fd, try->name, 0700);
      else goto skip;
    }
    if (!try->again) return DIRTREE_COMEAGAIN;
    if (try->symlink) goto skip;
    if (FLAG(i)) {
      char *s = dirtree_path(try, 0);

      // This is the section 2(d) prompt. (Yes, posix says to prompt twice.)
      fprintf(stderr, "rmdir %s", s);
      free(s);
      or = yesno(0);
      if (!or) goto nodelete;
    }
  }

skip:
  if (!unlinkat(fd, try->name, using)) {
    if (FLAG(v)) {
      char *s = dirtree_path(try, 0);
      printf("removed %s%s\n", dir ? "directory " : "", quote_name(s, Q_ALWAYS));
      free(s);
    }
  } else {
    if (!dir || try->symlink != (char *)2) {
      char *s = dirtree_path(try, 0);

      perror_msg("cannot remove %s", quote_name(s, Q_ALWAYS));
      free(s);
    }
nodelete:
    if (try->parent) try->parent->symlink = (char *)2;
  }

  return 0;
}

void rm_main(void)
{
  char **s;

  struct stat st;

  // -I asks once for three or more files and for recursion
  if (FLAG(I) && (toys.optc>3 || ((FLAG(r)||FLAG(R)) && toys.optc))) {
    fprintf(stderr, "rm: remove %d argument%s%s? ", toys.optc,
      toys.optc==1 ? "" : "s", (FLAG(r)||FLAG(R)) ? " recursively" : "");
    if (!yesno(0)) return;
  }

  // Can't use <1 in optstring because zero arguments with -f isn't an error
  if (!toys.optc && !FLAG(f)) help_exit("Needs 1 argument");

  for (s = toys.optargs; *s; s++) {
    if (!FLAG(no_preserve_root) && (FLAG(r)||FLAG(R)) && !strcmp(*s, "/")) {
      error_msg("it is dangerous to operate recursively on '/'\n"
        "use --no-preserve-root to override this failsafe");
      toys.exitval = 1;
      continue;
    }
    if (!FLAG(no_preserve_root) && !strcmp(*s, "/")) {
      error_msg("cannot remove '/': Is a directory");
      toys.exitval = 1;
      continue;
    }
    // "rm dir/.*" can expand to include .. which generally isn't what you want
    if (!strcmp("..", basename(*s))) {
      error_msg("bad path %s", *s);
      continue;
    }

    // Files that already don't exist aren't errors for -f. Use lstat() instead
    // of faccessat() because bionic doesn't support AT_SYMLINK_NOFOLLOW
    if (lstat(*s, (void *)toybuf)) {
      if (FLAG(f) && errno == ENOENT) continue;
      perror_msg("cannot remove %s", quote_name(*s, Q_ALWAYS));
      continue;
    }

    // There's a race here where a file removed between the above check and
    // dirtree's stat would report the nonexistence as an error, but that's
    // not a normal "it didn't exist" so I'm ok with it.
    TT.top_dev = 0;
    if (FLAG(one_file_system) && !stat(*s, &st)) TT.top_dev = st.st_dev;
    dirtree_read(*s, do_rm);
  }
}
