/* swapoff.c - Disable region for swapping
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>

USE_SWAPOFF(NEWTOY(swapoff, "av", TOYFLAG_SBIN|TOYFLAG_NEEDROOT))

config SWAPOFF
  bool "swapoff"
  default y
  help
    usage: swapoff [-av] [FILE...]

    Disable swapping on a device or file.

    -a	Disable all active swap areas in /proc/swaps
    -v	Verbose
*/

#define FOR_swapoff
#include "toys.h"

static char *resolve_swap_dev(char *spec)
{
  char *val = spec, *s = 0;

  if (strstart(&val, "UUID=")) {
    if (*val) s = chomp(xrunread((char *[]){"blkid", "-U", val, 0}, 0));
    if (!s || !*s) {
      free(s);
      error_msg("No uuid %s", val);
      return 0;
    }
    return s;
  }
  if (strstart(&val, "LABEL=")) {
    if (*val) s = chomp(xrunread((char *[]){"blkid", "-L", val, 0}, 0));
    if (!s || !*s) {
      free(s);
      error_msg("No label %s", val);
      return 0;
    }
    return s;
  }
  return xstrdup(spec);
}

static void xswapoff(char *str)
{
  if (FLAG(v)) printf("swapoff %s\n", str);
  if (swapoff(str)) perror_msg("failed to remove swaparea '%s'", str);
}

void swapoff_main(void)
{
  char *ss, *line, **args;
  FILE *fp;

  if (!FLAG(a) && !toys.optc) help_exit("need FILE or -a");
  if (FLAG(a) && (fp = fopen("/proc/swaps", "r"))) {
    while ((line = xgetline(fp))) {
      if (*line == '/') {
        ss = line + strcspn(line, " \t");
        if (*ss) {
          *ss = 0;
          octal_deslash(line);
          xswapoff(line);
        }
      }
      free(line);
    }
    fclose(fp);
  }
  for (args = toys.optargs; *args; args++) {
    char *dev = resolve_swap_dev(*args);

    if (!dev) continue;
    xswapoff(dev);
    free(dev);
  }
}
