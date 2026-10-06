/* csplit.c - split files on context
 *
 * Copyright 2023 Oliver Webb <aquahobbyist@proton.me>
 * SPDX-License-Identifier: 0BSD
 *
 * See https://pubs.opengroup.org/onlinepubs/9699919799/utilities/csplit.html
 *
 * Phase 3: rewritten to follow csplit(1) as GNU provides it (-b -z -k -s
 * -f -n, {N} and {*}, offsets, --suppress-matched), checked against the
 * reference program's output.

USE_CSPLIT(NEWTOY(csplit, "<1(suppress-matched)s(silent)k(keep-files)z(elide-empty-files)q(quiet)b:(suffix-format)f:(prefix)n#(digits)", TOYFLAG_USR|TOYFLAG_BIN))

config CSPLIT
  bool "csplit"
  default y
  help
    usage: csplit [-kszq] [-b FORMAT] [-f PREFIX] [-n DIGITS] [--suppress-matched] FILE PATTERN...

    Split FILE (- is stdin) into pieces at the lines the PATTERNs select,
    writing PREFIX00, PREFIX01... (default "xx") and printing the size of
    each piece.

    -b	Suffix printf format for the number (default %02d)
    -f	Prefix for the file names
    -k	Keep the files when there is an error
    -n	Digits in the number (default 2)
    -s	Silent: no size messages (also -q)
    -z	Do not make empty files

    Patterns:
    INTEGER		Break before this line number
    /REGEXP/[OFFSET]	Break before the next line that matches (OFFSET lines later)
    %REGEXP%[OFFSET]	Skip to the next line that matches, writing nothing
    {INTEGER}		Repeat the previous pattern this many times
    {*}		Repeat the previous pattern as often as possible
*/

#define FOR_csplit
#include "toys.h"

GLOBALS(
  long n;
  char *f, *b;
)

static struct {
  char **lines;
  long *lens;
  long nlines;
  int nfiles;
  char **names;
  int cap;
} C;

static void cleanup_files(void)
{
  int i;

  if (FLAG(k)) return;
  for (i = 0; i<C.nfiles; i++) unlink(C.names[i]);
}

static long cur;
static int running;

static void write_piece(long from, long to);

static void fail(char *fmt, char *arg, int rep)
{
  fprintf(stderr, "csplit: ");
  fprintf(stderr, fmt, arg);
  if (rep) fprintf(stderr, " on repetition %d", rep);
  fputc('\n', stderr);
  // the rest of the input still becomes the last piece
  if (running && (strstr(fmt, "range") || strstr(fmt, "match")))
    write_piece(cur, C.nlines);
  cleanup_files();
  toys.exitval = 1;
  xexit();
}

// write lines [from, to) to the next output file
static void write_piece(long from, long to)
{
  char *name, num[64];
  long i, bytes = 0;
  int fd;
  char *fmt = TT.b ? : (FLAG(n) ? xmprintf("%%0%ldd", TT.n) : "%02d");

  if (FLAG(z) && from >= to) return;
  snprintf(num, sizeof(num), fmt, C.nfiles);
  name = xmprintf("%s%s", TT.f ? : "xx", num);
  if (C.nfiles == C.cap)
    C.names = xrealloc(C.names, (C.cap = C.cap ? C.cap*2 : 16)*sizeof(char *));
  C.names[C.nfiles++] = name;
  fd = xcreate(name, O_WRONLY|O_CREAT|O_TRUNC, 0666);
  for (i = from; i<to; i++) {
    xwrite(fd, C.lines[i], C.lens[i]);
    bytes += C.lens[i];
  }
  close(fd);
  if (!FLAG(s) && !FLAG(q)) xprintf("%ld\n", bytes);
}

void csplit_main(void)
{
  FILE *fp = !strcmp(*toys.optargs, "-") ? stdin : fopen(*toys.optargs, "r");
  char *line = 0, **pat;
  size_t cap = 0, lcap = 0;
  ssize_t len;
  long searchfrom = 0, prev_line = 0;
  int i;

  if (toys.optc < 2) {
    fprintf(stderr, "csplit: missing operand after '%s'\nTry 'csplit --help' for more information.\n", *toys.optargs);
    toys.exitval = 1;
    return;
  }
  if (!fp) {
    fprintf(stderr, "csplit: cannot open '%s' for reading: %s\n", *toys.optargs, strerror(errno));
    toys.exitval = 1;
    return;
  }
  while ((len = getline(&line, &cap, fp)) > 0) {
    if (C.nlines == (long)lcap) {
      lcap = lcap ? lcap*2 : 1024;
      C.lines = xrealloc(C.lines, lcap*sizeof(char *));
      C.lens = xrealloc(C.lens, lcap*sizeof(long));
    }
    C.lines[C.nlines] = xmemdup(line, len);
    C.lens[C.nlines++] = len;
  }
  free(line);
  if (fp != stdin) fclose(fp);

  // integer patterns must increase
  for (pat = toys.optargs+1; *pat; pat++) {
    char *e;
    long v = strtol(*pat, &e, 10);

    if (**pat != '/' && **pat != '%' && **pat != '{' && !*e) {
      if (prev_line && v <= prev_line) {
        fprintf(stderr, "csplit: line number '%ld' is smaller than preceding line number, %ld\n", v, prev_line);
        toys.exitval = 1;
        return;
      }
      prev_line = v;
    }
  }
  running = 1;

  for (pat = toys.optargs+1; *pat; pat++) {
    char *p = *pat;
    long target = 0, offset = 0;
    int skip = 0, regex = 0, rep = 0, repeat_forever = 0, rep_n = 0, n_args;
    regex_t re;

    if (*p == '{') fail("'%s': invalid pattern", p, 0);
    // repeat count follows the pattern
    if (pat[1] && *pat[1] == '{') {
      char *r = pat[1]+1;

      if (*r == '*' && r[1] == '}') repeat_forever = 1;
      else {
        char *end;

        rep_n = strtol(r, &end, 10);
        if (end == r || *end != '}' || rep_n < 0)
          {
          fprintf(stderr, "csplit: '%.*s'}: integer required between '{' and '}'\n", (int)strlen(pat[1])-1, pat[1]);
          toys.exitval = 1;
          xexit();
        };
      }
      n_args = 1;
    } else n_args = 0;

    if (*p == '/' || *p == '%') {
      char delim = *p, *end = strrchr(p+1, delim), *rx;

      if (!end) {
        fprintf(stderr, "csplit: %s: closing delimiter '%c' missing\n", p, delim);
        toys.exitval = 1;
        xexit();
      };
      rx = xstrndup(p+1, end-(p+1));
      skip = delim == '%';
      regex = 1;
      if (end[1]) {
        char *e;

        offset = strtol(end+1, &e, 10);
        if (*e) fail("'%s': integer expected after delimiter", p, 0);
      }
      if (regcomp(&re, rx, REG_NOSUB)) fail("'%s': invalid regular expression", p, 0);
      free(rx);
    } else {
      char *e;

      target = strtol(p, &e, 10);
      if (*e || target < 1) {
        if (*e) fail("'%s': invalid pattern", p, 0);
        fail("%s: line number must be greater than zero", p, 0);
      }
    }

    do {
      long split;

      if (regex) {
        long j;

        for (j = searchfrom; j<C.nlines; j++) {
          char *l = xstrndup(C.lines[j], C.lens[j]);
          int rc, ll = strlen(l);

          if (ll && l[ll-1] == '\n') l[ll-1] = 0;
          rc = regexec(&re, l, 0, 0, 0);
          free(l);
          if (!rc) break;
        }
        if (j >= C.nlines) {
          if (repeat_forever && rep) goto done_pattern;
          fail("'%s': match not found", p, rep);
        }
        searchfrom = j+1;
        split = j+offset;
        if (split < cur) split = cur;
        if (split > C.nlines) fail("'%s': line number out of range", p, rep);
      } else {
        split = target-1;
        if (split < cur || split >= C.nlines)
          fail("'%s': line number out of range", p, rep);
      }
      if (repeat_forever && regex && rep && split <= cur) goto done_pattern;
      if (!skip) write_piece(cur, split);
      cur = split;
      if (!regex) searchfrom = cur;
      // --suppress-matched: the line that made the split is not written
      if (FLAG(suppress_matched) && cur < C.nlines) cur++;
      rep++;
      if (!regex) target += strtol(p, 0, 10);
    } while ((repeat_forever && cur < C.nlines) || rep <= rep_n);
done_pattern:
    pat += n_args;
    if (regex) regfree(&re);
  }

  write_piece(cur, C.nlines);
  (void)i;
}
