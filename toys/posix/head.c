/* head.c - copy first lines from input to stdout.
 *
 * Copyright 2006 Timothy Elliott <tle@holymonkey.com>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/head.html
 *
 * Deviations from posix: -c

USE_HEAD(NEWTOY(head, "?n(lines)#=10c(bytes)#qvz(zero-terminated)[-nc]", TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_LINEBUF))

config HEAD
  bool "head"
  default y
  help
    usage: head [-cn NUM] [-qv] [FILE...]

    Copy first lines from files to stdout. If no files listed, copy from
    stdin. Filename "-" is a synonym for stdin.

    -n	Number of lines to copy
    -c	Number of bytes to copy
    -q	Never print headers
    -v	Always print headers
    -z	Lines end with NUL, not newline (--zero-terminated)

    A negative NUMBER with -n or -c copies all but the last NUMBER lines or
    bytes.
*/

#define FOR_head
#include "toys.h"

GLOBALS(
  long c, n;

  int file_no;
)

static void do_head(int fd, char *name)
{
  long i = 0, len = 0, lines = TT.n, bytes = TT.c;
  char delim = FLAG(z) ? 0 : '\n';

  if ((toys.optc > 1 && !FLAG(q)) || FLAG(v)) {
    // Print an extra newline for all but the first file
    if (TT.file_no) xprintf("\n");
    xprintf("==> %s <==\n", name);
  }

  // Everything except the last N lines/bytes: read it all
  if (FLAG(c) ? bytes<0 : lines<0) {
    off_t total = 0;
    char *data = readfd(fd, 0, &total);

    if (data) {
      if (FLAG(c)) total = total+bytes > 0 ? total+bytes : 0;
      else {
        long l = -lines, i = total;

        // Drop l lines from the end (the last one may lack a delimiter)
        while (i>0 && l>0) {
          long j = i;

          if (data[j-1] == delim) j--;
          while (j>0 && data[j-1] != delim) j--;
          i = j;
          l--;
        }
        total = i;
      }
      xwrite(1, data, total);
      free(data);
    }
    TT.file_no++;

    return;
  }

  while (FLAG(c) ? bytes : lines) {
    len = read(fd, toybuf, sizeof(toybuf));
    if (len<0) perror_msg_raw(name);
    if (len<1) break;

    if (bytes) {
      i = bytes >= len ? len : bytes;
      bytes -= i;
    } else for(i = 0; i<len;) if (toybuf[i++] == delim && !--lines) break;

    xwrite(1, toybuf, i);
  }

  // attempt to unget extra data
  if (len>i) lseek(fd, i-len, SEEK_CUR);

  TT.file_no++;
}

void head_main(void)
{
  char *arg = *toys.optargs;

  // handle old "-42" style arguments
  if (arg && *arg == '-' && arg[1]) {
    TT.n = atolx(arg+1);
    toys.optc--;
  } else arg = 0;
  loopfiles(toys.optargs+!!arg, do_head);
}
