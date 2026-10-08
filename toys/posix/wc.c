/* wc.c - Word count
 *
 * Copyright 2011 Rob Landley <rob@landley.net>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/wc.html

USE_WC(NEWTOY(wc, "(total):(files0-from):L(max-line-length)c(bytes)m(chars)w(words)l(lines)", TOYFLAG_USR|TOYFLAG_BIN))

config WC
  bool "wc"
  default y
  help
    usage: wc [-Llwcm] [FILE...]

    Count lines, words, and characters in input.

    -L	Show max line length
    -l	Show lines
    -w	Show words
    -c	Show bytes
    -m	Show characters
    --files0-from=FILE  Read NUL separated file names from FILE ("-": stdin)
    --total=WHEN        Show the total: auto, always, only or never

    By default outputs lines, words, bytes, and filename for each
    argument (or from stdin if none). Displays only either bytes
    or characters. The numbers are as wide as the digits of the total size of
    the files (7 for standard input and other files that aren't regular).
*/

#define FOR_wc
#include "toys.h"

GLOBALS(
  char *files0_from, *total;

  unsigned long totals[5];
  int width, only;
)

static void show_lengths(unsigned long *lengths, char *name)
{
  int i, space = TT.width, first = 1, only = TT.only && lengths != TT.totals;

  for (i = 0; i<ARRAY_LEN(TT.totals); i++) {
    if (toys.optflags&(1<<i) && !only) {
      printf(" %*ld"+first, space, lengths[i]);
      first = 0;
    }
    if (i==4) TT.totals[i] = maxof(TT.totals[i], lengths[i]);
    else TT.totals[i] += lengths[i];
  }
  if (only) return;
  if (name && (*toys.optargs || TT.files0_from)) printf(" %s", name);
  xputc('\n');
}

static void do_wc(int fd, char *name)
{
  int len = 0, clen = 1, space = 0, err = 0;
  unsigned long word = 0, lengths[ARRAY_LEN(TT.totals)] = {0}, line = 0;

  // fast path: wc -c normalfile is file length.
  if (toys.optflags == FLAG_c) {
    struct stat st;

    // On Linux, files in /proc often report their size as 0.
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size) {
      lengths[3] = st.st_size;
      goto show;
    }
  }

  for (;;) {
    int pos, done = 0, len2 = read(fd, toybuf+len, sizeof(toybuf)-len);
    unsigned wchar;

    // the error comes after the counts of what was read, as in GNU wc
    if (len2<0) err = errno;
    else len += len2;
    if (len2<1) done++;

    for (pos = 0; pos<len; pos++) {
      if (toybuf[pos]=='\n') lengths[0]++;
      lengths[3]++;
      if (FLAG(m)||FLAG(L)||(FLAG(w) && locale_is_multibyte())) {
        // If we've consumed next wide char
        if (--clen<1) {
          // next wide size, don't count invalid, fetch more data if necessary
          clen = ctowc(&wchar, toybuf+pos, len-pos);
          if (clen == -1) continue;
          if (clen == -2 && !done) break;

          lengths[2]++;
          line += maxof(wcwidth(wchar), 0);
          if (wchar=='\t') line += 8-(line&7);
          else if (wchar=='\n' || wchar=='\r') {
            if (line>lengths[4]) lengths[4] = line;
            line = 0;
          }

          // the no-break spaces separate words too
          space = iswspace(wchar) || wchar==0xa0 || wchar==0x2007 ||
            wchar==0x202f;
        }
      } else space = isspace(toybuf[pos]);

      if (space) word=0;
      else {
        if (!word) lengths[1]++;
        word=1;
      }
    }
    if (done) break;
    if (pos != len) memmove(toybuf, toybuf+pos, len-pos);
    len -= pos;
  }
  if (line>lengths[4]) lengths[4] = line;

show:
  show_lengths(lengths, name);
  if (err) {
    fflush(stdout);
    errno = err;
    perror_msg_raw(name);
  }
}

// Field width: with one column and one file none, otherwise the digits of the
// sum of the sizes of the files (7 if standard input or not a regular file).
static void get_width(char **names)
{
  unsigned long long total = 0;
  int i, n = 0, columns = 0;

  for (i = 0; i<5; i++) if (toys.optflags&(1<<i)) columns++;
  TT.width = 1;
  if (columns==1 && (!names || !names[0] || !names[1])) return;
  if (!names || !*names) {
    TT.width = 7;

    return;
  }
  for (; *names; names++) {
    struct stat st;

    if (!strcmp(*names, "-")) {
      TT.width = 7;

      return;
    }
    if (stat(*names, &st)) continue;
    if (!S_ISREG(st.st_mode)) {
      TT.width = 7;

      return;
    }
    total += st.st_size;
  }
  for (n = 1; total >= 10; total /= 10) n++;
  TT.width = n;
}

void wc_main(void)
{
  char **names = toys.optargs, *total = TT.total ? : "auto";
  int count;

  if (!toys.optflags) toys.optflags = FLAG_l|FLAG_w|FLAG_c;
  if (TT.files0_from) {
    FILE *fp = strcmp(TT.files0_from, "-") ? xfopen(TT.files0_from, "r") : stdin;
    char *list = 0;
    size_t len = 0;
    ssize_t got;
    int n = 0;

    names = 0;
    while ((got = getdelim(&list, &len, 0, fp))>0) {
      names = xrealloc(names, (n+2)*sizeof(char *));
      names[n++] = xstrdup(list);
      names[n] = 0;
    }
    free(list);
    if (fp != stdin) fclose(fp);
    if (!names) names = xzalloc(sizeof(char *));
  }
  if (strcmp(total, "auto") && strcmp(total, "always") && strcmp(total, "only")
    && strcmp(total, "never")) error_exit("invalid argument '%s' for '--total'", total);
  get_width(names);
  if (!strcmp(total, "only")) TT.width = 1;
  for (count = 0; names[count]; count++);
  if (!count && !TT.files0_from) count = 1;
  TT.only = !strcmp(total, "only");

  loopfiles(names, do_wc);
  if (!strcmp(total, "always") || !strcmp(total, "only")
    || (!strcmp(total, "auto") && count>1)) show_lengths(TT.totals, TT.only ? 0 : "total");
}
