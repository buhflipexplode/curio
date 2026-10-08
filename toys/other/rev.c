/* rev.c - reverse lines of a set of given input files
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>

USE_REV(NEWTOY(rev, NULL, TOYFLAG_USR|TOYFLAG_BIN))

config REV
  bool "rev"
  default y
  help
    usage: rev [FILE...]

    Output each line reversed, when no files are given stdin is used.
*/

#include "toys.h"

// Reverse the characters of a line (bytes where a character is a byte). The
// newline stays at the end if there was one, and a line without one is written
// without one. NUL bytes are data.
static void rev_line(char **pline, long len)
{
  char *line, *out;
  long i, n;
  unsigned wc;
  int nl = 0, bytes;

  if (!pline) return;
  line = *pline;
  if (len && line[len-1]=='\n') nl = 1, len--;

  out = xmalloc(len+1);
  for (i = 0; i<len; i += bytes) {
    bytes = locale_is_multibyte() ? ctowc(&wc, line+i, len-i) : 1;
    if (bytes<1) bytes = 1;
    n = len-i-bytes;
    memcpy(out+n, line+i, bytes);
  }
  fwrite(out, 1, len, stdout);
  free(out);
  if (nl) putchar('\n');
}

void rev_main(void)
{
  loopfiles_lines(toys.optargs, rev_line);
}
