/* true.c - Return zero.
 *
 * Copyright 2007 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/true.html

USE_TRUE(NEWTOY(true, NULL, TOYFLAG_BIN|TOYFLAG_NOHELP|TOYFLAG_MAYFORK))
USE_TRUE(OLDTOY(:, true, TOYFLAG_NOFORK|TOYFLAG_NOHELP))

config TRUE
  bool "true"
  default y
  help
    usage: true

    Return zero.
*/

#include "toys.h"

void true_main(void)
{
  // "true --version" (as the only argument; ":" shares this function)
  if (!strcmp(toys.which->name, "true") && toys.argv[1] && !toys.argv[2] &&
      !strcmp(toys.argv[1], "--version")) show_version();
}
