/* id.c - print real and effective user and group IDs
 *
 * Copyright 2012 Sony Network Entertainment, Inc.
 *
 * by Tim Bird <tim.bird@am.sony.com>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/id.html

USE_ID(NEWTOY(id, ">1"SKIP_TOYBOX_LSM_NONE("Z")"nGgru[!"SKIP_TOYBOX_LSM_NONE("Z")"Ggu]", TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT|TOYFLAG_MOREHELP(!CFG_TOYBOX_LSM_NONE)))
USE_GROUPS(NEWTOY(groups, NULL, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT))
USE_LOGNAME(NEWTOY(logname, ">0", TOYFLAG_USR|TOYFLAG_BIN))
USE_WHOAMI(OLDTOY(whoami, logname, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT))

config ID
  bool "id"
  default y
  help
    usage: id [-Ggnru!Z] [USER...]

    Print user and group ID.

    -G	Show all group IDs
    -g	Show only the effective group ID
    -n	Print names instead of numeric IDs (to be used with -Ggu)
    -r	Show real ID instead of effective ID
    -u	Show only the effective user ID
    !-Z	Show only security context

config GROUPS
  bool "groups"
  default y
  help
    usage: groups [user]

    Print the groups a user is in.

config LOGNAME
  bool "logname"
  default y
  help
    usage: logname

    Print the name of the user that logged in (from the login records).

config WHOAMI
  bool "whoami"
  default y
  help
    usage: whoami

    Print the current user name.
*/

#define FOR_id
#define FORCE_FLAGS
#include "toys.h"

GLOBALS(
  int is_groups;
)

// Name of a user or group id, or NULL if the id has no entry.
static char *idname(int group, unsigned u)
{
  if (group) {
    struct group *gr = getgrgid(u);

    return gr ? gr->gr_name : 0;
  } else {
    struct passwd *pw = getpwuid(u);

    return pw ? pw->pw_name : 0;
  }
}

// Print one id, as a number or with -n as a name. An id that has no name is
// printed as a number and is an error with -n (the exit status is 1).
static void showone(char *prefix, int group, unsigned u, int done)
{
  char *s = FLAG(n) ? idname(group, u) : 0;

  if (s) printf("%s%s", prefix, s);
  else {
    if (FLAG(n)) {
      error_msg("cannot find name for %s ID %u", group ? "group" : "user", u);
      toys.exitval = 1;
    }
    printf("%s%u", prefix, u);
  }
  if (done) {
    xputc('\n');
    xexit();
  }
}

// Print an id as number(name), or only the number if it has no name.
static void showid(char *prefix, int group, unsigned u)
{
  char *s = idname(group, u);

  if (s) printf("%s%u(%s)", prefix, u, s);
  else printf("%s%u", prefix, u);
}

static void do_id(char *username)
{
  struct passwd *pw;
  uid_t uid = getuid(), euid = geteuid();
  gid_t gid = getgid(), egid = getegid();
  gid_t *groups = (gid_t *)toybuf;
  int i = sizeof(toybuf)/sizeof(gid_t), ngroups;

  // check if a username is given
  if (username) {
    pw = getpwnam(username);
    if (!pw) {
      uid = atolx_range(username, 0, INT_MAX);
      if ((pw = bufgetpwuid(uid))) username = pw->pw_name;
    }
    if (!pw) error_exit("no such user '%s'", username);
    uid = euid = pw->pw_uid;
    gid = egid = pw->pw_gid;
    if (TT.is_groups) printf("%s : ", pw->pw_name);
  }

  // The ids of the process need no entry in the user and group databases.
  if (FLAG(u)) showone("", 0, FLAG(r) ? uid : euid, 1);
  if (FLAG(g)) showone("", 1, FLAG(r) ? gid : egid, 1);

  ngroups = username ? getgrouplist(username, gid, groups, &i)
    : getgroups(i, groups);
  if (ngroups<0) perror_exit("getgroups");

  // The real group, the effective group if it is another, then the others.
  if (FLAG(G)) {
    showone("", 1, gid, 0);
    if (egid != gid) showone(" ", 1, egid, 0);
    for (i = 0; i<ngroups; i++)
      if (groups[i] != gid && groups[i] != egid) showone(" ", 1, groups[i], 0);
    xputc('\n');
    return;
  }

  if (!FLAG(Z)) {
    showid("uid=", 0, uid);
    showid(" gid=", 1, gid);
    if (uid != euid) showid(" euid=", 0, euid);
    if (gid != egid) showid(" egid=", 1, egid);

    showid(" groups=", 1, egid);
    for (i = 0; i<ngroups; i++)
      if (groups[i] != egid) showid(",", 1, groups[i]);
  }

  if (!CFG_TOYBOX_LSM_NONE) {
    if (lsm_enabled()) {
      char *context = lsm_context();

      printf("%s%s", FLAG(Z) ? "" : " context=", context);
      if (CFG_TOYBOX_FREE) free(context);
    } else if (FLAG(Z)) error_exit("%s disabled", lsm_name());
  }

  xputc('\n');
}

void id_main(void)
{
  if ((FLAG(n) || FLAG(r)) && !(FLAG(G) || FLAG(g) || FLAG(u)))
    error_exit("printing only names or real IDs requires -u, -g, or -G");

  if (toys.optc) while(*toys.optargs) do_id(*toys.optargs++);
  else do_id(NULL);
}

void groups_main(void)
{
  TT.is_groups = 1;
  toys.optflags = FLAG_G|FLAG_n;
  id_main();
}

void logname_main(void)
{
  // whoami is the effective user, logname the user that logged in
  if (!strcmp(toys.which->name, "logname")) {
    char *s = getlogin();

    if (!s || !*s) error_exit("no login name");
    xputs(s);

    return;
  }
  toys.optflags = FLAG_u|FLAG_n;
  id_main();
}
