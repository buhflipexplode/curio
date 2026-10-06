/* uniq.c - report or filter out repeated lines in a file
 *
 * Copyright 2012 Georgi Chorbadzhiyski <georgi@unixsol.org>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/uniq.html
 *
 * Phase 3: -D, --group, --all-repeated and the GNU long options; checked
 * against the reference program's output.

USE_UNIQ(NEWTOY(uniq, "(group):;(all-repeated):;f#(skip-fields)s#(skip-chars)w#(check-chars)z(zero-terminated)i(ignore-case)c(count)d(repeated)Du(unique)", TOYFLAG_USR|TOYFLAG_BIN))

config UNIQ
  bool "uniq"
  default y
  help
    usage: uniq [-cdDuiz] [-w MAXCHARS] [-f FIELDS] [-s CHAR] [--group[=METHOD]]
           [--all-repeated[=METHOD]] [INFILE [OUTFILE]]

    Report or filter out repeated lines in a file

    -c	Show counts before each line
    -d	Show only lines that are repeated (one of each)
    -D	Show all the repeated lines (--all-repeated=none|prepend|separate)
    -u	Show only lines that are unique
    -i	Ignore case when comparing lines
    -z	Lines end with \0 not \n
    -w	Compare maximum X chars per line
    -f	Ignore first X fields
    -s	Ignore first X chars
    --group[=separate|prepend|append|both]	Show all lines, groups separated
*/

#define FOR_uniq
#include "toys.h"

GLOBALS(
  long w, s, f;
  char *all_repeated, *group;
)

struct entry {
  char *text;
};

static struct {
  struct entry *lines;
  int n, cap;
  int groups_done;
} G;

static char *skip(char *str)
{
  long nchars = TT.s, nfields = TT.f;

  // Skip fields first
  while (nfields-- > 0) {
    while (*str && isspace(*str)) str++;
    while (*str && !isspace(*str)) str++;
  }
  // Skip chars
  while (*str && nchars-- > 0) str++;

  return str;
}

static int same(char *a, char *b)
{
  if (TT.f > 0 || TT.s > 0) {
    a = skip(a);
    b = skip(b);
  }
  if (!TT.w) return !(FLAG(i) ? strcasecmp(a, b) : strcmp(a, b));

  return !(FLAG(i) ? strncasecmp(a, b, TT.w) : strncmp(a, b, TT.w));
}

static void emit(FILE *out, char *line, char eol)
{
  fputs(line, out);
  fputc(eol, out);
}

// Show one finished group of identical lines
static void flush_group(FILE *out, char eol)
{
  int i, n = G.n;
  char *method = TT.group ? : TT.all_repeated;

  if (!n) return;
  if (FLAG(group)) {
    if (!method || !*method) method = "separate";
    if (!strcmp(method, "prepend") || !strcmp(method, "both")) fputc(eol, out);
    else if (!strcmp(method, "separate") && G.groups_done) fputc(eol, out);
    for (i = 0; i<n; i++) emit(out, G.lines[i].text, eol);
    if (!strcmp(method, "append")) fputc(eol, out);
  } else if (FLAG(D) || FLAG(all_repeated)) {
    if (n > 1) {
      if (method && (!strcmp(method, "prepend") ||
                     (!strcmp(method, "separate") && G.groups_done)))
        fputc(eol, out);
      if (method && !strcmp(method, "prepend") && 0) fputc(eol, out);
      for (i = 0; i<n; i++) emit(out, G.lines[i].text, eol);
      G.groups_done++;
    }
    for (i = 0; i<n; i++) free(G.lines[i].text);
    G.n = 0;
    return;
  } else {
    int show = FLAG(d) && FLAG(u) ? 0 : FLAG(d) ? n > 1 : FLAG(u) ? n == 1 : 1;

    if (show) {
      if (FLAG(c)) fprintf(out, "%7d ", n);
      emit(out, G.lines[0].text, eol);
    }
  }
  G.groups_done++;
  for (i = 0; i<n; i++) free(G.lines[i].text);
  G.n = 0;
}

void uniq_main(void)
{
  FILE *infile = stdin, *outfile = stdout;
  char *line = 0, eol = FLAG(z) ? 0 : '\n';
  size_t cap = 0;
  ssize_t len;

  if (FLAG(group) && (FLAG(c) || FLAG(d) || FLAG(D) || FLAG(u) ||
                      FLAG(all_repeated))) {
    fprintf(stderr, "uniq: --group is mutually exclusive with -c/-d/-D/-u\n"
            "Try 'uniq --help' for more information.\n");
    toys.exitval = 1;
    return;
  }
  if (FLAG(group) && TT.group && strcmp(TT.group, "separate") &&
      strcmp(TT.group, "prepend") && strcmp(TT.group, "append") &&
      strcmp(TT.group, "both")) {
    fprintf(stderr, "uniq: invalid argument '%s' for '--group'\nValid arguments are:\n"
            "  - 'prepend'\n  - 'append'\n  - 'separate'\n  - 'both'\n"
            "Try 'uniq --help' for more information.\n", TT.group);
    toys.exitval = 1;
    return;
  }
  if (FLAG(all_repeated) && TT.all_repeated && strcmp(TT.all_repeated, "none") &&
      strcmp(TT.all_repeated, "prepend") && strcmp(TT.all_repeated, "separate")) {
    fprintf(stderr, "uniq: invalid argument '%s' for '--all-repeated'\nValid arguments are:\n"
            "  - 'none'\n  - 'prepend'\n  - 'separate'\n"
            "Try 'uniq --help' for more information.\n", TT.all_repeated);
    toys.exitval = 1;
    return;
  }
  if (toys.optc > 2) {
    fprintf(stderr, "uniq: extra operand '%s'\nTry 'uniq --help' for more information.\n", toys.optargs[2]);
    toys.exitval = 1;
    return;
  }

  if (toys.optc >= 1 && strcmp(toys.optargs[0], "-"))
    if (!(infile = fopen(toys.optargs[0], "r")))
      perror_exit("%s", toys.optargs[0]);
  if (toys.optc >= 2 && strcmp(toys.optargs[1], "-") &&
      !(outfile = fopen(toys.optargs[1], "w")))
    perror_exit("%s", toys.optargs[1]);

  while ((len = getdelim(&line, &cap, eol, infile)) > 0) {
    if (line[len-1] == eol) line[--len] = 0;
    if (G.n && !same(G.lines[0].text, line)) flush_group(outfile, eol);
    if (G.n == G.cap)
      G.lines = xrealloc(G.lines, (G.cap = G.cap ? G.cap*2 : 16)*sizeof(*G.lines));
    G.lines[G.n++].text = xstrdup(line);
  }
  flush_group(outfile, eol);
  if (FLAG(group) && G.groups_done && TT.group && !strcmp(TT.group, "both"))
    fputc(eol, outfile);

  if (CFG_TOYBOX_FREE) {
    if (outfile != stdout) fclose(outfile);
    if (infile != stdin) fclose(infile);
    free(line);
  }
}
