/* column.c - Format input into multiple columns or a table
 *
 * SPDX-License-Identifier: 0BSD

USE_COLUMN(NEWTOY(column, "c#<1=80o:s:tx", TOYFLAG_USR|TOYFLAG_BIN))

config COLUMN
  bool "column"
  default y
  help
    usage: column [-tx] [-c COLS] [-s SEP] [-o OSEP] [FILE...]

    Format input into multiple columns or an aligned table.

    -c COLS	Output width in columns (default terminal width or 80)
    -o OSEP	Output column separator for -t (default two spaces)
    -s SEP	Input delimiter characters for -t (default whitespace)
    -t	Create a table aligning input fields
    -x	Fill columns across rows before moving down
*/

#define FOR_column
#include "toys.h"

GLOBALS(
  char *s, *o;
  long c;
)

struct col_row {
  char **cells;
  size_t ncells;
};

static char **lines;
static size_t nlines, caplines;

static void read_lines_fd(int fd, char *name)
{
  FILE *fp = fd ? fdopen(fd, "r") : stdin;
  char *line = 0;
  size_t cap = 0;
  ssize_t n;

  if (!fp) perror_exit("%s", name);
  while ((n = getline(&line, &cap, fp)) > 0) {
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    if (nlines == caplines) {
      caplines = caplines ? caplines * 2 : 64;
      lines = xrealloc(lines, caplines * sizeof(char *));
    }
    lines[nlines++] = xstrdup(line);
  }
  free(line);
  if (fp != stdin) fclose(fp);
}

static void print_table(void)
{
  struct col_row *rows = xzalloc(nlines * sizeof(struct col_row));
  size_t maxcols = 0, *widths = 0, r, c;
  const char *sep = TT.s ? TT.s : " \t";
  const char *osep = TT.o ? TT.o : "  ";

  for (r = 0; r < nlines; r++) {
    char *p = lines[r];
    size_t cap = 0;

    while (*p) {
      char *start;
      size_t len;

      p += strspn(p, sep);
      if (!*p) break;
      start = p;
      len = strcspn(p, sep);
      p += len;
      if (rows[r].ncells == cap) {
        cap = cap ? cap * 2 : 8;
        rows[r].cells = xrealloc(rows[r].cells, cap * sizeof(char *));
      }
      rows[r].cells[rows[r].ncells++] = xstrndup(start, len);
    }
    if (rows[r].ncells > maxcols) maxcols = rows[r].ncells;
  }

  widths = xzalloc((maxcols + 1) * sizeof(size_t));
  for (r = 0; r < nlines; r++) {
    for (c = 0; c < rows[r].ncells; c++) {
      size_t len = strlen(rows[r].cells[c]);
      if (len > widths[c]) widths[c] = len;
    }
  }

  for (r = 0; r < nlines; r++) {
    for (c = 0; c < rows[r].ncells; c++) {
      if (c > 0) xputsn(osep);
      if (c + 1 < rows[r].ncells)
        xprintf("%-*s", (int)widths[c], rows[r].cells[c]);
      else
        xputsn(rows[r].cells[c]);
      free(rows[r].cells[c]);
    }
    xputc('\n');
    free(rows[r].cells);
  }
  free(widths);
  free(rows);
}

static void print_columns(void)
{
  size_t i, maxlen = 0, colw, ncols, nrows, r, c;
  unsigned width = 80;

  if (FLAG(c)) width = TT.c;
  else terminal_size(&width, 0);
  if (!width) width = 80;

  for (i = 0; i < nlines; i++) {
    size_t len = strlen(lines[i]);
    if (len > maxlen) maxlen = len;
  }
  colw = maxlen + 2;
  ncols = (colw > 0 && width >= colw) ? width / colw : 1;
  if (ncols < 1) ncols = 1;
  nrows = (nlines + ncols - 1) / ncols;

  for (r = 0; r < nrows; r++) {
    for (c = 0; c < ncols; c++) {
      size_t idx = FLAG(x) ? (r * ncols + c) : (c * nrows + r);
      size_t next_idx = FLAG(x) ? (r * ncols + c + 1) : ((c + 1) * nrows + r);

      if (idx >= nlines) continue;
      if (c + 1 < ncols && next_idx < nlines)
        xprintf("%-*s", (int)colw, lines[idx]);
      else
        xputsn(lines[idx]);
    }
    xputc('\n');
  }
}

void column_main(void)
{
  size_t i;

  lines = 0;
  nlines = caplines = 0;
  loopfiles(toys.optargs, read_lines_fd);
  if (nlines) {
    if (FLAG(t)) print_table();
    else print_columns();
  }
  for (i = 0; i < nlines; i++) free(lines[i]);
  free(lines);
}
