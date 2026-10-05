/* tac.c - output lines in reverse order
 *
 * Copyright 2012 Rob Landley <rob@landley.net>
 *
 * -b -r -s added for curio (0BSD).

USE_TAC(NEWTOY(tac, "bs:r(regex)", TOYFLAG_USR|TOYFLAG_BIN))

config TAC
  bool "tac"
  default y
  help
    usage: tac [-br] [-s SEPARATOR] [FILE...]

    Output the records of each FILE in reverse order, lines by default.

    -b	The separator belongs before each record, not after it (--before)
    -r	The separator is a regular expression (--regex)
    -s	Use SEPARATOR instead of newline
*/

#define FOR_tac
#include "toys.h"

GLOBALS(
  char *s;
)

// Write data[0..len) as records in reverse order
static void do_tac(int fd, char *name)
{
  off_t len = 0;
  char *data = readfd(fd, 0, &len), *sep = TT.s ? TT.s : "\n";
  long *start = 0, count = 0, pos = 0, i, slen = strlen(sep);
  regex_t re;

  if (!data) return perror_msg_raw(name);
  if (FLAG(r)) xregcomp(&re, sep, REG_EXTENDED);
  if (!slen) error_exit("empty separator");

  // Record boundaries: with the separator after a record the next record
  // starts after it, with -b the separator starts a record.
  start = xmalloc(sizeof(long));
  start[count++] = 0;
  while (pos < len) {
    long at, end;

    if (FLAG(r)) {
      regmatch_t m;

      m.rm_so = pos;
      m.rm_eo = len;
      if (regexec(&re, data, 1, &m, REG_STARTEND|(pos ? REG_NOTBOL : 0))) break;
      at = m.rm_so;
      end = m.rm_eo;
      if (end == at) {   // empty match: step over a character
        pos = at+1;
        continue;
      }
    } else {
      char *s = memmem(data+pos, len-pos, sep, slen);

      if (!s) break;
      at = s-data;
      end = at+slen;
    }
    start = xrealloc(start, (count+1)*sizeof(long));
    start[count++] = FLAG(b) ? at : end;
    pos = end;
  }

  // -b: a separator at the very start is its own first record boundary
  if (FLAG(b) && count > 1 && start[1] == 0) {
    memmove(start, start+1, (count-1)*sizeof(long));
    count--;
  }
  // With the separator after, the final boundary (end of data) isn't a record
  if (!FLAG(b) && count > 1 && start[count-1] == len) count--;

  for (i = count-1; i >= 0; i--) {
    long to = i == count-1 ? len : start[i+1];

    xwrite(1, data+start[i], to-start[i]);
  }
  free(start);
  free(data);
  if (FLAG(r)) regfree(&re);
}

void tac_main(void)
{
  loopfiles(toys.optargs, do_tac);
}
