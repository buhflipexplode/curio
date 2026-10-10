/* cat.c - copy inputs to stdout.
 *
 * Copyright 2006 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/cat.html

USE_CAT(NEWTOY(cat, "uv(show-nonprinting)teA(show-all)T(show-tabs)E(show-ends)n(number)b(number-nonblank)s(squeeze-blank)", TOYFLAG_BIN))

config CAT
  bool "cat"
  default y
  help
    usage: cat [-AbeEnstTuv] [FILE...]

    Copy (concatenate) files to stdout.  If no files listed, copy from stdin.
    Filename "-" is a synonym for stdin.

    -A	Same as -vET
    -b	Number nonblank output lines (overrides -n)
    -e	Same as -vE
    -E	Mark each newline with $
    -n	Number all output lines
    -s	Squeeze repeated empty lines into one
    -t	Same as -vT
    -T	Show tabs as ^I
    -u	Copy one byte at a time (slow)
    -v	Display nonprinting characters as escape sequences with M-x for
    	high ascii characters (>127), and ^x for other nonprinting chars
    	(all but newline and tab)
*/

#define FOR_cat
#define FORCE_FLAGS
#include "toys.h"

GLOBALS(
  long long lineno;
  int midline, blanks;
)

// True if reading this input would feed the output file back into itself.
// The output must be a regular file with the same device and inode as the
// input, and the output position (the end of the file when appending) must
// lie beyond the input position: then every byte written is read again and
// the file grows without end.  Writing at or behind the read position ends.
static int input_is_output(int fd)
{
  struct stat in, out;
  off_t ipos, opos;

  if (fstat(fd, &in) || fstat(1, &out) || !S_ISREG(out.st_mode)
      || in.st_dev != out.st_dev || in.st_ino != out.st_ino) return 0;
  if (fcntl(1, F_GETFL)&O_APPEND) opos = out.st_size;
  else opos = lseek(1, 0, SEEK_CUR);
  ipos = lseek(fd, 0, SEEK_CUR);

  return opos>=0 && ipos>=0 && opos>ipos;
}

static void do_cat(int fd, char *name)
{
  int i, len, size = FLAG(u) ? 1 : sizeof(toybuf),
      showv = FLAG(v)||FLAG(e)||FLAG(t)||FLAG(A),
      showe = FLAG(E)||FLAG(e)||FLAG(A), showt = FLAG(T)||FLAG(t)||FLAG(A),
      number = FLAG(n)||FLAG(b), fancy = showv||showe||showt||number||FLAG(s);

  if (input_is_output(fd)) {
    char *q = quote_name(name, Q_NEEDED);

    error_msg("%s: input file is output file", q);
    free(q);

    return;
  }

  for(;;) {
    len = read(fd, toybuf, size);
    if (len<0) perror_msg_raw(name);
    if (len<1) break;
    if (!fancy) {
      xwrite(1, toybuf, len);
      continue;
    }
    for (i = 0; i<len; i++) {
      unsigned char c = toybuf[i];

      if (!TT.midline) {
        if (c == '\n') {
          // Repeated empty lines are dropped by -s, only the first is kept
          if (FLAG(s) && TT.blanks) continue;
          TT.blanks++;
          if (FLAG(n) && !FLAG(b)) printf("%6lld\t", ++TT.lineno);
        } else {
          TT.blanks = 0;
          if (number) printf("%6lld\t", ++TT.lineno);
          TT.midline = 1;
        }
      }
      if (c == '\n') {
        if (showe) xputc('$');
        TT.midline = 0;
      } else if (c == '\t') {
        if (showt) {
          printf("^I");
          continue;
        }
      } else if (showv) {
        if (c>127) {
          printf("M-");
          c -= 128;
        }
        if (c == 127) {
          printf("^?");
          continue;
        } else if (c<32) {
          printf("^%c", c+'@');
          continue;
        }
      }
      xputc(c);
    }
  }
}

void cat_main(void)
{
  loopfiles(toys.optargs, do_cat);
}
