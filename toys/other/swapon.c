/* swapon.c - Enable region for swapping
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>

USE_SWAPON(NEWTOY(swapon, "ap#<0>32767d", TOYFLAG_SBIN|TOYFLAG_NEEDROOT))

config SWAPON
  bool "swapon"
  default y
  help
    usage: swapon [-ad] [-p priority] [filename...]

    Enable swapping on a given device/file.

    -a	Enable all swap devices in /etc/fstab
    -d	Discard freed SSD pages
    -p	Priority (highest priority areas allocated first)
*/

#define FOR_swapon
#include "toys.h"
#include <mntent.h>

GLOBALS(
  long p;
)

static int swap_is_active(const char *dev)
{
  FILE *fp = fopen("/proc/swaps", "r");
  char *line;
  int found = 0;

  if (!fp) return 0;
  while ((line = xgetline(fp))) {
    if (*line == '/') {
      char *sp = line + strcspn(line, " \t");
      *sp = 0;
      octal_deslash(line);
      if (!strcmp(line, dev)) {
        found = 1;
        free(line);
        break;
      }
    }
    free(line);
  }
  fclose(fp);
  return found;
}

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

void swapon_main(void)
{
  // SWAP_FLAG_DISCARD|SWAP_FLAG_DISCARD_ONCE|SWAP_FLAG_DISCARD_PAGES
  int base_flags = FLAG(d)*0x70000;
  char **args;

  if (FLAG(p)) base_flags |= SWAP_FLAG_PREFER | (TT.p << SWAP_FLAG_PRIO_SHIFT);

  if (FLAG(a)) {
    FILE *fp = setmntent("/etc/fstab", "r");
    struct mntent *me;

    if (!fp) perror_exit("/etc/fstab");
    while ((me = getmntent(fp))) {
      int flags = base_flags;
      char *opt, *dev;

      if (strcmp(me->mnt_type, "swap") && strcmp(me->mnt_type, "sw")) continue;
      if (hasmntopt(me, "noauto")) continue;
      if (!(dev = resolve_swap_dev(me->mnt_fsname))) continue;
      if (swap_is_active(dev)) {
        free(dev);
        continue;
      }
      if (!FLAG(d) && hasmntopt(me, "discard")) flags |= 0x70000;
      if (!FLAG(p) && (opt = hasmntopt(me, "pri="))) {
        char *end = 0;
        long pri = strtol(opt + 4, &end, 10);
        if (end && end != opt + 4 && pri >= 0 && pri <= 32767)
          flags |= SWAP_FLAG_PREFER | (pri << SWAP_FLAG_PRIO_SHIFT);
      }
      if (swapon(dev, flags))
        perror_msg("Couldn't swapon '%s'", dev);
      free(dev);
    }
    endmntent(fp);
    return;
  }

  if (!toys.optc) help_exit("need FILE or -a");
  for (args = toys.optargs; *args; args++) {
    char *dev = resolve_swap_dev(*args);

    if (!dev) continue;
    if (swapon(dev, base_flags))
      perror_msg("Couldn't swapon '%s'", dev);
    free(dev);
  }
}
