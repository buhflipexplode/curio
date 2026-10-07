/* chgrp.c - Change user and group ownership
 *
 * Copyright 2012 Georgi Chorbadzhiyski <georgi@unixsol.org>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/chown.html
 * See http://opengroup.org/onlinepubs/9699919799/utilities/chgrp.html

USE_CHGRP(NEWTOY(chgrp, "<2(from):h(no-dereference)PLHR(recursive)f(silent)(quiet)v(verbose)c(changes)[-HLP]", TOYFLAG_BIN))
USE_CHOWN(OLDTOY(chown, chgrp, TOYFLAG_BIN))

config CHGRP
  bool "chgrp"
  default y
  help
    usage: chgrp/chown [-RHLP] [-cfvh] [--from=OWNER] GROUP FILE...

    Change group of one or more files.

    -c	Verbose, but only for files that change
    -f	Suppress most error messages
    -h	Change symlinks instead of what they point to
    -R	Recurse into subdirectories (implies -h)
    -H	With -R change target of symlink, follow command line symlinks
    -L	With -R change target of symlink, follow all symlinks
    -P	With -R change symlink, do not follow symlinks (default)
    -v	Verbose
    --from	Only change files currently owned by OWNER (chown OWNER[:GROUP],
    	chgrp GROUP)

config CHOWN
  bool "chown"
  default y
  help
    see: chgrp
*/

#define FOR_chgrp
#define FORCE_FLAGS
#include "toys.h"

GLOBALS(
  char *from;
  uid_t owner;
  gid_t group;
  char *owner_name, *group_name;
  int symfollow;
  uid_t from_owner;
  gid_t from_group;
)

static int do_chgrp(struct dirtree *node)
{
  int fd, ret;

  // Depth first search
  if (!dirtree_notdotdot(node)) return 0;
  if (FLAG(R) && !(node->again&DIRTREE_COMEAGAIN) && S_ISDIR(node->st.st_mode))
    return DIRTREE_COMEAGAIN|DIRTREE_SYMFOLLOW*FLAG(L);

  // --from only changes files with the given current owner and/or group
  if ((TT.from_owner != -1 && TT.from_owner != node->st.st_uid)
    || (TT.from_group != -1 && TT.from_group != node->st.st_gid)) return 0;

  fd = dirtree_parentfd(node);
  ret = fchownat(fd, node->name, TT.owner, TT.group,
    AT_SYMLINK_NOFOLLOW*(!(FLAG(L)|FLAG(H)) && (FLAG(h)|FLAG(R))));

  if (ret || FLAG(v) || FLAG(c)) {
    char *path = dirtree_path(node, 0);
    int user = TT.owner != -1, group = TT.group != -1,
      same = (!user || TT.owner==node->st.st_uid)
        && (!group || TT.group==node->st.st_gid);
    char *what = user ? "ownership" : "group", *old = getusername(node->st.st_uid),
      *oldg = getgroupname(node->st.st_gid);

    if (!ret && (FLAG(v) || (FLAG(c) && !same))) {
      // "changed ownership of 'f' from OLD to NEW", or "ownership of 'f'
      // retained as OLD" (group only: "group" and the group names)
      if (same) xprintf("%s of '%s' retained as ", what, path);
      else xprintf("changed %s of '%s' from ", what, path);
      if (user && group) xprintf("%s:%s", old, oldg);
      else xprintf("%s", user ? old : oldg);
      if (!same) {
        if (user && group) xprintf(" to %s:%s", TT.owner_name, TT.group_name);
        else xprintf(" to %s", user ? TT.owner_name : TT.group_name);
      }
      xputc('\n');
    }
    if (ret == -1 && !FLAG(f))
      perror_msg("changing ownership of '%s'", path);
    free(path);
  }
  toys.exitval |= ret;

  return 0;
}

void chgrp_main(void)
{
  int ischown = toys.which->name[2] == 'o';
  char **s, *own;

  TT.owner = TT.group = -1;
  TT.owner_name = TT.group_name = "";

  // Distinguish chown from chgrp
  if (ischown) {
    char *grp;

    own = xstrdup(*toys.optargs);
    if ((grp = strchr(own, ':')) || (grp = strchr(own, '.'))) {
      *(grp++) = 0;
      TT.group_name = grp;
    }
    if (*own) TT.owner = xgetuid(TT.owner_name = own);
  } else TT.group_name = *toys.optargs;

  if (TT.group_name && *TT.group_name)
    TT.group = xgetgid(TT.group_name);
  // "chown OWNER:" also sets the group, to the login group of OWNER
  else if (ischown && *TT.group_name == 0 && TT.owner != -1 &&
           strchr(*toys.optargs, ':') && *own) {
    struct passwd *pw = getpwuid(TT.owner);
    struct group *gr;

    if (!pw) error_exit("invalid user: '%s'", own);
    TT.group = pw->pw_gid;
    if ((gr = getgrgid(TT.group))) TT.group_name = xstrdup(gr->gr_name);
  }

  TT.from_owner = TT.from_group = -1;
  if (TT.from) {
    char *from = xstrdup(TT.from), *colon = strchr(from, ':');

    if (colon) *colon++ = 0;
    if (ischown && *from) TT.from_owner = xgetuid(from);
    if (colon && *colon) TT.from_group = xgetgid(colon);
    else if (!ischown && *from) TT.from_group = xgetgid(from);
    free(from);
  }

  for (s=toys.optargs+1; *s; s++)
    dirtree_flagread(*s, DIRTREE_SYMFOLLOW*(FLAG(H)|FLAG(L)), do_chgrp);

  if (CFG_TOYBOX_FREE && ischown) free(own);
}
