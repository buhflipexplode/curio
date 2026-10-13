/* rfkill.c - Enable/disable wireless devices.
 *
 * Copyright 2014 Ranjan Kumar <ranjankumar.bth@gmail.com>
 * Copyright 2014 Kyungwan Han <asura321@gmail.com>
 *
 * No Standard

USE_RFKILL(NEWTOY(rfkill, ">2", TOYFLAG_USR|TOYFLAG_SBIN))

config RFKILL
  bool "rfkill"
  default y
  help
    usage: rfkill [COMMAND] [DEVICE]

    Enable/disable wireless devices.

    Commands:
    list [DEVICE]   List current state (default)
    block DEVICE    Disable device
    unblock DEVICE  Enable device

    DEVICE is an index number, or one of:
    all, wlan(wifi), bluetooth, uwb(ultrawideband), wimax, wwan, gps, fm.
*/

#define FOR_rfkill
#include "toys.h"
#include <linux/rfkill.h>

static void print_rfkill_item(unsigned idx, const char *name, const char *type,
  int soft, int hard)
{
  xprintf("%u: %s: %s\n", idx, name ? name : "unknown", type ? type : "unknown");
  xprintf("\tSoft blocked: %s\n", soft ? "yes" : "no");
  xprintf("\tHard blocked: %s\n", hard ? "yes" : "no");
}

static void list_sysfs_rfkill(int tid, int idx, const char *tname)
{
  DIR *dp = opendir("/sys/class/rfkill");
  struct dirent *de;

  if (!dp) return;
  while ((de = readdir(dp))) {
    unsigned ridx;
    char *line = 0, *name = 0, *type = 0, *end;
    FILE *fp;
    size_t l = 0;
    ssize_t len;
    int soft = 0, hard = 0;

    if (strncmp(de->d_name, "rfkill", 6)) continue;
    ridx = strtoul(de->d_name+6, &end, 10);
    if (*end || (idx != -1 && (int)ridx != idx)) continue;

    snprintf(toybuf, sizeof(toybuf), "/sys/class/rfkill/%s/uevent", de->d_name);
    if (!(fp = fopen(toybuf, "r"))) continue;
    while ((len = getline(&line, &l, fp)) > 0) {
      char *s = line;
      if (line[len-1] == '\n') line[len-1] = 0;
      if (strstart(&s, "RFKILL_NAME=")) name = xstrdup(s);
      else if (strstart(&s, "RFKILL_TYPE=")) type = xstrdup(s);
    }
    free(line);
    fclose(fp);

    if (tid > 0 && tname && type && strcmp(type, tname)) {
      free(name);
      free(type);
      continue;
    }

    snprintf(toybuf, sizeof(toybuf), "/sys/class/rfkill/%s/soft", de->d_name);
    if (readfile(toybuf, toybuf, sizeof(toybuf))) soft = atoi(toybuf);
    snprintf(toybuf, sizeof(toybuf), "/sys/class/rfkill/%s/hard", de->d_name);
    if (readfile(toybuf, toybuf, sizeof(toybuf))) hard = atoi(toybuf);

    print_rfkill_item(ridx, name, type, soft, hard);
    free(name);
    free(type);
  }
  closedir(dp);
}

void rfkill_main(void)
{
  struct rfkill_event rfevent;
  int fd, tvar = 0, idx = -1, tid = RFKILL_TYPE_ALL;
  char **optargs = toys.optargs, *tname = 0;
  struct arglist {
    char *name, *sysname;
    int idx;
  } rftypes[] = {
    {"all", 0, RFKILL_TYPE_ALL}, {"wifi", "wlan", RFKILL_TYPE_WLAN},
    {"wlan", "wlan", RFKILL_TYPE_WLAN},
    {"bluetooth", "bluetooth", RFKILL_TYPE_BLUETOOTH},
    {"uwb", "uwb", RFKILL_TYPE_UWB},
    {"ultrawideband", "uwb", RFKILL_TYPE_UWB},
    {"wimax", "wimax", RFKILL_TYPE_WIMAX}, {"wwan", "wwan", RFKILL_TYPE_WWAN},
    {"gps", "gps", RFKILL_TYPE_GPS}, {"fm", "fm", 7} // RFKILL_TYPE_FM = 7
  };

  // Parse command line options
  if (*optargs) {
    for (tvar = 0; tvar < 3; tvar++)
      if (!strcmp((char *[]){"list", "block", "unblock"}[tvar], *optargs)) break;
    if (tvar == 3) error_exit("unknown cmd '%s'", *optargs);
    optargs++;
  }
  if (tvar && !*optargs) error_exit("'%s' needs IDENTIFIER", optargs[-1]);
  if (*optargs) {
    int i;
    for (i = 0; i < ARRAY_LEN(rftypes); i++)
      if (!strcmp(rftypes[i].name, *optargs)) break;
    if (i == ARRAY_LEN(rftypes)) idx = atolx_range(*optargs, 0, INT_MAX);
    else {
      tid = rftypes[i].idx;
      tname = rftypes[i].sysname;
    }
  }

  // Perform requested action
  fd = open("/dev/rfkill", (tvar ? O_RDWR : O_RDONLY)|O_NONBLOCK);
  if (fd < 0) {
    if (!tvar && (errno == ENOENT || errno == EACCES || errno == ENODEV)) {
      list_sysfs_rfkill(tid, idx, tname);
      return;
    }
    perror_exit("/dev/rfkill");
  }
  if (tvar) {
    // block/unblock
    memset(&rfevent, 0, sizeof(rfevent));
    rfevent.soft = tvar == 1;
    if (idx >= 0) {
      rfevent.idx = idx;
      rfevent.op = RFKILL_OP_CHANGE;
    } else {
      rfevent.type = tid;
      rfevent.op = RFKILL_OP_CHANGE_ALL;
    }
    xwrite(fd, &rfevent, sizeof(rfevent));
  } else {
    // show list.
    while (sizeof(rfevent) == readall(fd, &rfevent, sizeof(rfevent))) {
      char *line = 0, *name = 0, *type = 0;
      FILE *fp;
      size_t l = 0;
      ssize_t len;

      // filter list items
      if ((tid > 0 && tid != rfevent.type) || (idx != -1 && idx != (int)rfevent.idx))
        continue;

      sprintf(toybuf, "/sys/class/rfkill/rfkill%u/uevent", rfevent.idx);
      if ((fp = fopen(toybuf, "r"))) {
        while ((len = getline(&line, &l, fp)) > 0) {
          char *s = line;

          if (line[len-1] == '\n') line[len-1] = 0;
          if (strstart(&s, "RFKILL_NAME=")) name = xstrdup(s);
          else if (strstart(&s, "RFKILL_TYPE=")) type = xstrdup(s);
        }
        free(line);
        fclose(fp);
      }

      print_rfkill_item(rfevent.idx, name, type, rfevent.soft, rfevent.hard);
      free(name);
      free(type);
    }
  }
  xclose(fd);
}
