/* expand.c - expands tabs to space
 *
 * Copyright 2012 Jonathan Clairembault <jonathan at clairembault dot fr>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/expand.html

USE_EXPAND(NEWTOY(expand, "t*(tabs)i(initial)", TOYFLAG_USR|TOYFLAG_BIN))

config EXPAND
  bool "expand"
  default y
  help
    usage: expand [-i] [-t TABLIST] [FILE...]

    Expand tabs to spaces according to tabstops.

    -i	Only expand the tabs at the start of a line
    -t	TABLIST

    Specify tab stops, either a single number instead of the default 8,
    or a comma separated list of increasing numbers representing tabstop
    positions (absolute, not increments) with each additional tab beyond
    that becoming one space.
*/

#define FOR_expand
#include "toys.h"

GLOBALS(
  struct arg_list *t;

  unsigned tabcount, *tab;
)

static void do_expand(int fd, char *name)
{
  int i, len, x=0, stop = 0, initial = 1;

  for (;;) {
    len = readall(fd, toybuf, sizeof(toybuf));
    if (len<0) {
      perror_msg_raw(name);
      return;
    }
    if (!len) break;
    for (i=0; i<len; i++) {
      unsigned blah;
      int width = ctowc(&blah, toybuf+i, len-i);
      char c;

      if (width > 1) {
        initial = 0;
        if (1 != fwrite(toybuf+i, width, 1, stdout)) perror_exit("stdout");
        i += width-1;
        x += maxof(wcwidth(blah), 0);
        continue;
      } else if (width<0) {
        // not a character of this locale: pass the byte through, one column
        initial = 0;
        if (EOF == putc(toybuf[i], stdout)) perror_exit(0);
        x++;
        continue;
      }
      c = toybuf[i];

      if (c != '\t') {
        if (EOF == putc(c, stdout)) perror_exit(0);

        if (c == '\b' && x) width = -1;
        else if (c&128 && !locale_is_multibyte()) {
          // a byte of a single byte locale takes the width of its character
          // (none for the C1 controls); the C locale has no such character
          mbstate_t mbs = {0};
          wchar_t w;

          if (mbrtowc(&w, &c, 1, &mbs)==1) width = maxof(wcwidth(w), 0);
        }
        if (c == '\n') {
          x = stop = 0;
          initial = 1;
          continue;
        }
        if (c != ' ') initial = 0;
      } else if (FLAG(i) && !initial) {
        // -i leaves the tabs after the first non-blank as they are
        if (EOF == putc(c, stdout)) perror_exit(0);
        continue;
      } else {
        if (TT.tabcount < 2) {
          width = TT.tabcount ? *TT.tab : 8;
          width -= x%width;
        } else while (stop < TT.tabcount) {
          if (TT.tab[stop] > x) {
            width = TT.tab[stop] - x;
            break;
          } else stop++;
        }
        xprintf("%*c", width, ' ');
      }
      x += width;
    }
  }
}

// Parse -t options to fill out unsigned array in tablist (if not NULL)
// return number of entries in tablist
static int parse_tablist(unsigned *tablist)
{
  struct arg_list *tabs;
  int tabcount = 0;

  for (tabs = TT.t; tabs; tabs = tabs->next) {
    char *s = tabs->arg;

    while (*s) {
      int count;
      unsigned x, *t = tablist ? tablist+tabcount : &x;

      if (tabcount >= sizeof(toybuf)/sizeof(unsigned)) break;
      if (sscanf(s, "%u%n", t, &count) != 1) break;
      if (tabcount++ && tablist && *(t-1) >= *t) break;
      s += count;
      if (*s==' ' || *s==',') s++;
      else break;
    }
    if (*s) error_exit("bad tablist");
  }

  return tabcount;
}

void expand_main(void)
{
  TT.tabcount = parse_tablist(NULL);

  // Determine size of tablist, allocate memory, fill out tablist
  if (TT.tabcount) {
    TT.tab = xmalloc(sizeof(unsigned)*TT.tabcount);
    parse_tablist(TT.tab);
  }

  loopfiles(toys.optargs, do_expand);
  if (CFG_TOYBOX_FREE) free(TT.tab);
}
