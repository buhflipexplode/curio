/* users.c - print the names of the logged in users
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Reads the utmp file (or FILE) like who(1) does.

USE_USERS(NEWTOY(users, ">1", TOYFLAG_USR|TOYFLAG_BIN))

config USERS
  bool "users"
  default y
  help
    usage: users [FILE]

    Print the names of the users that are logged in, sorted, on one line.
    A user logged in more than once is listed once for each login. FILE is
    a utmp file (default /var/run/utmp).
*/

#define FOR_users
#include "toys.h"

static int compare_names(const void *a, const void *b)
{
  return strcmp(*(char **)a, *(char **)b);
}

void users_main(void)
{
  struct utmpx entry;
  char **names = 0;
  int count = 0, i;
  FILE *fp = fopen(*toys.optargs ? : "/var/run/utmp", "r");

  // (read the file directly, getutxent() is a stub in some C libraries)
  if (!fp) {
    if (*toys.optargs) perror_exit("%s", *toys.optargs);

    return;
  }
  while (fread(&entry, sizeof(entry), 1, fp) == 1) {
    if (entry.ut_type != USER_PROCESS || !*entry.ut_user) continue;
    names = xrealloc(names, (count+1)*sizeof(char *));
    names[count++] = xmprintf("%.*s", (int)sizeof(entry.ut_user), entry.ut_user);
  }
  fclose(fp);

  qsort(names, count, sizeof(char *), compare_names);
  for (i = 0; i<count; i++) {
    if (i) xputc(' ');
    xputsn(names[i]);
    free(names[i]);
  }
  if (count) xputc('\n');
  free(names);
}
