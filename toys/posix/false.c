/* false.c - Return nonzero.
 *
 * Copyright 2007 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/false.html

USE_FALSE(NEWTOY(false, NULL, TOYFLAG_BIN|TOYFLAG_NOHELP|TOYFLAG_MAYFORK))

config FALSE
  bool "false"
  default y
  help
    usage: false

    Return nonzero.
*/

#include "toys.h"

void false_main(void)
{
  // "false --version" as the only argument prints the version and succeeds
  if (toys.argv[1] && !toys.argv[2] && !strcmp(toys.argv[1], "--version"))
    show_version();
  else toys.exitval = 1;
}
