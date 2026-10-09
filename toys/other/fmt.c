/* fmt.c - Text formatter
 *
 * Copyright 2017 The Android Open Source Project
 * SPDX-License-Identifier: 0BSD
 *
 * No standard.
 *
 * Phase 3: rewritten to follow fmt(1) as GNU provides it (-w -g -u -s -c
 * -t -p -NUMBER, sentence spacing, paragraphs ended by an indentation
 * change). The line breaking minimises the squared distance of each line
 * to a goal width (93% of the width); the constants were fitted to the
 * reference program's output, not taken from its source.

USE_FMT(NEWTOY(fmt, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config FMT
  bool "fmt"
  default y
  help
    usage: fmt [-cstu] [-w WIDTH] [-g GOAL] [-p PREFIX] [-WIDTH] [FILE...]

    Reformat input to wordwrap at a given line length, preserving existing
    indentation level, writing to stdout. Paragraphs end at blank lines and
    where the indentation changes.

    -c	Crown margin: keep the indent of the first two lines
    -g	Goal width (default 93% of the width)
    -p	Only reformat lines that start with PREFIX
    -s	Split long lines but do not join short ones
    -t	Tagged paragraphs (first line indented differently)
    -u	Uniform spacing: one space between words, two after sentences
    -w	Maximum width (default 75), also -WIDTH
*/

#define FOR_fmt
#include "toys.h"
#include <getopt.h>
#include <wchar.h>

static struct {
  long width, goal;
  int c, s, t, u;
  char *prefix;
  // current paragraph
  char **words, **gaps;   // gap[i] is the space that followed word i in its line
  int *wlen, *eol;        // eol: word ended its input line
  int nw, cap;
  char *indent1, *indent2;
  int indent_count, have_indent;
  int err;
} F;

// Extra cost (half units) of a last line that is one word of L columns, for
// L = 0 to 80; longer words cost nothing. 2*(98.203/L^0.572 - 7.194), fitted.
static const unsigned char fmt_short[81] = {0,
  182, 118, 90, 74, 64, 56, 50, 45, 42, 38,
  35, 33, 31, 29, 27, 26, 24, 23, 22, 21,
  20, 19, 18, 18, 17, 16, 15, 15, 14, 14,
  13, 13, 12, 12, 11, 11, 11, 10, 10, 9,
  9, 9, 8, 8, 8, 8, 7, 7, 7, 7,
  6, 6, 6, 6, 5, 5, 5, 5, 5, 4,
  4, 4, 4, 4, 4, 3, 3, 3, 3, 3,
  3, 3, 2, 2, 2, 2, 2, 2, 2, 2
};

static int strwidth_(char *s, int len)
{
  int w = 0;
  wchar_t wc;
  int i = 0, n;

  while (i < len) {
    n = mbtowc(&wc, s+i, len-i);
    if (n < 1) {
      w++;
      i++;
      continue;
    }
    i += n;
    n = wcwidth(wc);
    // an unprintable byte above ASCII in a single byte locale is one column
    w += n < 0 ? !locale_is_multibyte() && wc > 127 : n;
  }

  return w;
}

// width of an indent (tabs go to the next multiple of 8)
static int indent_width(char *s)
{
  int w = 0;

  for (; *s; s++) w = *s == '\t' ? (w|7)+1 : w+1;

  return w;
}

// indentation written as tabs and spaces, the way the reference does
static void put_indent(char *s)
{
  int w = indent_width(s);

  while (w >= 8) {
    xputc('\t');
    w -= 8;
  }
  while (w-- > 0) xputc(' ');
}

static int sentence_end(char *w)
{
  int len = strlen(w);

  while (len && strchr("\")]'", w[len-1])) len--;

  return len && strchr(".?!", w[len-1]);
}

static void add_word(char *start, int len, char *gap, int eol)
{
  if (F.nw == F.cap) {
    F.cap = F.cap ? F.cap*2 : 64;
    F.words = xrealloc(F.words, F.cap*sizeof(char *));
    F.gaps = xrealloc(F.gaps, F.cap*sizeof(char *));
    F.wlen = xrealloc(F.wlen, F.cap*sizeof(int));
    F.eol = xrealloc(F.eol, F.cap*sizeof(int));
  }
  F.words[F.nw] = xstrndup(start, len);
  F.wlen[F.nw] = strwidth_(start, len);
  F.gaps[F.nw] = xstrdup(gap);
  F.eol[F.nw++] = eol;
}

// the space printed after word i when it stays on a line with word i+1
static char *gap_after(int i)
{
  static char one[] = " ", two[] = "  ";

  if (F.eol[i]) {
    // line join
    return F.s ? one : sentence_end(F.words[i]) ? two : one;
  }
  if (F.u) {
    int gaplen = strlen(F.gaps[i]);

    return sentence_end(F.words[i]) && gaplen > 1 ? two : one;
  }

  return F.gaps[i];
}

static void flush_paragraph(void)
{
  int i, j, n = F.nw;
  long *best, w1, w2, maxlen = F.width-1;
  int *from;
  char *i1 = F.indent1 ? : "", *i2 = F.indent2 ? : i1;

  if (!n) return;
  w1 = indent_width(i1);
  w2 = indent_width(i2);
  best = xmalloc((n+1)*sizeof(long));
  from = xmalloc((n+1)*sizeof(int));
  best[0] = 0;
  if (F.s) {
    // split only: fill every line as far as it goes
    long len = w1;

    from[0] = 0;
    for (i = 1; i<=n; i++) {
      long add = F.wlen[i-1]+(i-1 > from[i-1] ? strlen(gap_after(i-2)) : 0);

      from[i] = from[i-1];
      if (len+add > maxlen && i-1 > from[i-1]) {
        from[i] = i-1;
        len = (i-1 ? w2 : w1)+F.wlen[i-1];
      } else len += add;
    }
    // from[i] is the start of the line that ends at word i: turn it into
    // the next break after each line start
    {
      int *starts = xmalloc((n+1)*sizeof(int)), cnt = 0, k;

      for (k = n; k>0; k = from[k]) starts[cnt++] = from[k];
      for (k = 0; k<cnt; k++) from[starts[k]] = k ? starts[k-1] : n;
      free(starts);
    }
  }
  if (!F.s) {
    // Fill from the end: best[j] is the cost of setting words j.. and
    // flen[j] the length of the first line of that setting. Costs are in
    // half units. A line costs the square of its distance to the goal width
    // plus a fixed amount for the line, and half the square of the
    // difference to the next line (not for the line before the last one).
    // A last line of one word costs more, the shorter the word. Breaks after
    // a sentence end (or a comma) are favoured, breaks after the first word
    // of a sentence or before its last word are not. The constants were
    // fitted to the output of the reference program.
    long *flen = xmalloc((n+1)*sizeof(long));
    char *se = xmalloc(n+1);

    for (i = 0; i<n; i++)
      se[i] = sentence_end(F.words[i]) && (i == n-1 || strlen(gap_after(i)) > 1);
    best[n] = 0;
    flen[n] = 0;
    for (j = n-1; j>=0; j--) {
      long len = j ? w2 : w1;

      best[j] = 0;
      for (i = j+1; i<=n; i++) {
        long c;

        len += F.wlen[i-1]+(i-1 > j ? strlen(gap_after(i-2)) : 0);
        if (len > maxlen && i > j+1) break;
        if (i == n) {
          c = 98;
          if (i-j < 2 && F.wlen[j] < 81) c += fmt_short[F.wlen[j]];
        } else {
          c = 2*(F.goal-len)*(F.goal-len)+98;
          if (from[i] != n) c += (len-flen[i])*(len-flen[i]);
          if (se[i-1]) c -= 54;
          else if (F.words[i-1][strlen(F.words[i-1])-1] == ',') c -= 40;
          if (i > 1 && se[i-2]) c += 100;
          if (se[i] && i != n-1) c += 50;
        }
        c += best[i];
        if (i == j+1 || c < best[j]) {
          best[j] = c;
          from[j] = i;
          flen[j] = len;
        }
      }
    }
    free(flen);
    free(se);
  }
  // line starts from front to back (from[] is the next break)
  {
    int a = 0;

    while (a<n) {
      int b = from[a], k;

      if (F.prefix) fputs(F.prefix, stdout);
      put_indent(a ? i2 : i1);
      for (k = a; k<b; k++) {
        fputs(F.words[k], stdout);
        if (k < b-1) fputs(gap_after(k), stdout);
      }
      xputc('\n');
      a = b;
    }
  }
  free(best);
  free(from);
  for (i = 0; i<n; i++) {
    free(F.words[i]);
    free(F.gaps[i]);
  }
  F.nw = 0;
  free(F.indent1);
  free(F.indent2);
  F.indent1 = F.indent2 = 0;
  F.indent_count = 0;
}

static void do_fmt(int fd, char *name)
{
  FILE *fp = fdopen(fd, "r");
  char *line = 0;
  size_t cap = 0;
  ssize_t len;

  while ((len = getline(&line, &cap, fp)) > 0) {
    char *s = line, *end;
    int plen = F.prefix ? strlen(F.prefix) : 0;
    int ind;

    while (len && (line[len-1] == '\n' || line[len-1] == '\r')) line[--len] = 0;

    // a line without the prefix is copied as is
    if (F.prefix && strncmp(s, F.prefix, plen)) {
      flush_paragraph();
      xputs(line);
      continue;
    }
    s += plen;
    // indentation
    for (end = s; *end == ' ' || *end == '\t'; end++);
    ind = end-s;
    if (!*end) {
      // blank line (spaces only): ends the paragraph
      flush_paragraph();
      xputc('\n');
      continue;
    }
    {
      char *indent = xstrndup(s, ind);

      if (F.nw) {
        int cont;

        if (F.s) cont = 0;
        else if ((F.c || F.t) && F.indent_count == 1) cont = 1;
        else if (F.c || F.t) cont = indent_width(indent) == indent_width(F.indent2);
        else cont = indent_width(indent) == indent_width(F.indent1);
        if (!cont) flush_paragraph();
      }
      if (!F.nw) {
        F.indent1 = indent;
        F.indent_count = 1;
      } else {
        if (F.indent_count == 1 && (F.c || F.t)) F.indent2 = indent;
        else free(indent);
        F.indent_count++;
      }
    }
    // words
    s = end;
    while (*s) {
      char *ws = s, *gs;
      int wl, gl;

      while (*s && *s != ' ' && *s != '\t') s++;
      wl = s-ws;
      gs = s;
      while (*s == ' ' || *s == '\t') s++;
      gl = s-gs;
      {
        char *gap = xstrndup(gs, gl);

        add_word(ws, wl, gap, !*s);
        free(gap);
      }
    }
    if (F.s) flush_paragraph();
  }
  flush_paragraph();
  free(line);
  fclose(fp);
  (void)name;
}

void fmt_main(void)
{
  static struct option lopts[] = {
    {"width", 1, 0, 'w'}, {"goal", 1, 0, 'g'}, {"uniform-spacing", 0, 0, 'u'},
    {"split-only", 0, 0, 's'}, {"crown-margin", 0, 0, 'c'},
    {"tagged-paragraph", 0, 0, 't'}, {"prefix", 1, 0, 'p'},
    {"version", 0, 0, 'V'}, {0, 0, 0, 0}
  };
  int c, i, goal_given = 0, width_given = 0;
  char **argv = toys.argv, *e;

  F.width = 75;
  // -NUMBER as the first argument means -w NUMBER
  if (argv[1] && argv[1][0] == '-' && isdigit(argv[1][1])) {
    F.width = strtol(argv[1]+1, &e, 10);
    if (*e) {
      fprintf(stderr, "fmt: invalid width: '%s'\n", argv[1]+1);
      toys.exitval = 1;
      return;
    }
    width_given = 1;
    argv[1] = argv[0];
    argv++;
    toys.optc--;
  }
  optind = 1;
  opterr = 0;
  while ((c = getopt_long(toys.optc+1, argv, "w:g:uscp:t", lopts, 0)) != -1) {
    switch (c) {
      case 'w':
        F.width = strtol(optarg, &e, 10);
        if (*e || F.width < 0) {
          fprintf(stderr, "fmt: invalid width: '%s'\n", optarg);
          toys.exitval = 1;
          return;
        }
        width_given = 1;
        break;
      case 'g':
        F.goal = strtol(optarg, &e, 10);
        if (*e || F.goal < 0) {
          fprintf(stderr, "fmt: invalid width: '%s'\n", optarg);
          toys.exitval = 1;
          return;
        }
        goal_given = 1;
        break;
      case 'V': show_version(); return;
      case 'u': F.u = 1; break;
      case 's': F.s = 1; break;
      case 'c': F.c = 1; break;
      case 't': F.t = 1; break;
      case 'p': F.prefix = optarg; break;
      default:
        fprintf(stderr, "fmt: invalid option -- '%c'\nTry 'fmt --help' for more information.\n", optopt);
        toys.exitval = 1;
        return;
    }
  }
  // -g alone sets the width to the goal plus 10
  if (!goal_given) F.goal = F.width*187/200;
  else {
    if (F.goal > F.width) {
      fprintf(stderr, "fmt: invalid width: '%ld': %s\n", F.goal,
              strerror(EOVERFLOW));
      toys.exitval = 1;
      return;
    }
    if (!width_given) F.width = F.goal+10;
  }
  if (F.width < 1) F.width = 1;

  if (optind >= toys.optc+1) do_fmt(dup(0), "-");
  else for (i = optind; i<toys.optc+1; i++) {
    int fd;

    if (!strcmp(argv[i], "-")) fd = dup(0);
    else if ((fd = open(argv[i], O_RDONLY)) < 0) {
      fprintf(stderr, "fmt: cannot open '%s' for reading: %s\n", argv[i],
              strerror(errno));
      toys.exitval = 1;
      continue;
    }
    do_fmt(fd, argv[i]);
  }
}
