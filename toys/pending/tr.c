/* tr.c - translate or delete characters
 *
 * Copyright 2014 Sandeep Sharma <sandeep.jack2756@gmail.com>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/tr.html
 * TODO: -a (ascii)

USE_TR(NEWTOY(tr, "^<0>2Ccstd[+cC]", TOYFLAG_USR|TOYFLAG_BIN))

config TR
  bool "tr"
  default y
  help
    usage: tr [-cdst] SET1 [SET2]

    Translate, squeeze, or delete characters from stdin, writing to stdout

    -c/-C  Take complement of SET1
    -d     Delete input characters coded SET1
    -s     Squeeze multiple output characters of SET2 into one character
    -t     Truncate SET1 to length of SET2

    A set may contain ranges (a-z), classes ([:alpha:]), [=c=], escapes, and
    in SET2 [c*N] (N copies of c, N is octal with a leading 0) or [c*] (copies
    of c to make SET2 as long as SET1).
*/

#define FOR_tr
#include "toys.h"

GLOBALS(
  short *map;
  int len1, len2;
)

enum {
  class_alpha, class_alnum, class_digit,
  class_lower,class_upper,class_space,class_blank,
  class_punct,class_cntrl,class_xdigit,class_print,class_graph,class_invalid
};

// Position and character of a [c*] fill in the set being expanded (or -1)
static int fillpos = -1;
static char fillch;

static void map_translation(char *set1 , char *set2)
{
  int i = TT.len1, k = 0;

  if (FLAG(d))
    for (; i; i--, k++) TT.map[set1[k]] = set1[k]|0x100; //set delete bit

  if (FLAG(s)) {
    for (i = TT.len1, k = 0; i; i--, k++)
      TT.map[set1[k]] = TT.map[set1[k]]|0x200;
    for (i = TT.len2, k = 0; i; i--, k++)
      TT.map[set2[k]] = TT.map[set2[k]]|0x200;
  }
  i = k = 0;
  while (!FLAG(d) && set2 && TT.len1--) { //ignore set2 if -d present
    TT.map[set1[i]] = ((TT.map[set1[i]] & 0xFF00) | set2[k]);
    if (set2[k + 1]) k++;
    i++;
  }
}

static int handle_escape_char(char **esc_val) //taken from printf
{
  char *ptr = *esc_val;
  int esc_length = 0;
  unsigned  base = 0, num = 0, result = 0, count = 0;

  if (*ptr == 'x') {
    ptr++;
    esc_length++;
    base = 16;
  } else if (isdigit(*ptr)) base = 8;

  while (esc_length < 3 && base) {
    num = tolower(*ptr) - '0';
    if (num > 10) num += ('0' - 'a' + 10);
    if (num >= base) {
      if (base == 16) {
        esc_length--;
        if (!esc_length) {// Invalid hex value eg. /xvd, print as it is /xvd
          result = '\\';
          ptr--;
        }
      }
      break;
    }
    esc_length++;
    result = (char)(count = (count * base) + num);
    ptr++;
  }
  if (base) ptr--;
  else if (!(result = unescape(*ptr))) {
    result = '\\';
    ptr--;
  }
  *esc_val = ptr;
  return result;
}

static int find_class(char *class_name)
{
  int i;
  static char *class[] = {
    "[:alpha:]","[:alnum:]","[:digit:]", "[:lower:]","[:upper:]","[:space:]",
    "[:blank:]","[:punct:]","[:cntrl:]", "[:xdigit:]", "[:print:]", "[:graph:]"
  };

  for (i = 0; i != class_invalid; i++)
    if (!memcmp(class_name, class[i], 9+(*class_name == 'x'))) break;

  return i;
}

static char *expand_set(char *arg, int *len, size_t until)
{
  int i = 0, j, k, size = 256;
  char *set = xzalloc(size), *orig = arg;

  while (*arg) {
    if (arg-orig >= until) break;
    if (i >= size) {
      size += 256;
      set = xrealloc(set, size);
    }
    if (*arg == '\\') {
      arg++;
      set[i++] = handle_escape_char(&arg);
      arg++;
      continue;
    }
    if (arg[1] == '-') {
      if (!arg[2]) goto save;
      j = *arg;
      k = arg[2];
      if (j > k)
        error_exit("range-endpoints of '%c-%c' are in reverse collating sequence order", j, k);
      while (j <= k) set[i++] = j++;
      arg += 3;
      continue;
    }
    // [c*N] repeats c N times, [c*] fills out the set
    if (*arg == '[' && arg[1] && arg[2] == '*' && strchr(arg+3, ']')) {
      char *end = strchr(arg+3, ']'), *e;
      long n = strtol(arg+3, &e, arg[3]=='0' ? 8 : 10);

      if (end == arg+3 || (e == end && !n)) {
        fillpos = i;
        fillch = arg[1];
        arg = end+1;
        continue;
      } else if (e == end) {
        while (n-- > 0) {
          if (i >= size) set = xrealloc(set, size += 256);
          set[i++] = arg[1];
        }
        arg = end+1;
        continue;
      }
    }
    if (*arg == '[' && arg[1] == ':') {

      // the bytes the locale puts in the class, in byte order
      static int (*is[])(int) = {isalpha, isalnum, isdigit, islower, isupper,
        isspace, isblank, ispunct, iscntrl, isxdigit, isprint, isgraph};

      if ((j = find_class(arg)) == class_invalid) goto save;
      if (i+256 > size) set = xrealloc(set, size += 256);
      for (k = 0; k <= 255; k++) if (is[j](k)) set[i++] = k;
      arg += j == class_xdigit ? 10 : 9;
      continue;
    }
    if (*arg == '[' && arg[1] == '=') { //[=char=] only
      arg += 2;
      if (*arg) set[i++] = *arg;
      if (!arg[1] || arg[1] != '=' || arg[2] != ']')
        error_exit("bad equiv class");
      continue;
    }
save:
    set[i++] = *arg++;
  }
  *len = i;
  return set;
}

static void print_map(char *set1, char *set2)
{
  int n, ch, src, dst, prev = -1;

  while ((n = read(0, toybuf, sizeof(toybuf)))) {
    if (!FLAG(d) && !FLAG(s))
      for (dst = 0; dst < n; dst++) toybuf[dst] = TT.map[toybuf[dst]];
    else for (src = dst = 0; src < n; src++) {
      ch = TT.map[toybuf[src]];
      if (FLAG(d) && (ch & 0x100)) continue;
      if (FLAG(s) && ((ch & 0x200) && prev == ch)) continue;
      toybuf[dst++] = prev = ch;
    }
    xwrite(1, toybuf, dst);
  }
}

static void do_complement(char **set)
{
  int i = 0, j = 0;
  char *comp = xmalloc(256);

  for (; i < 256; i++) {
    if (memchr(*set, i, TT.len1)) continue;
    else comp[j++] = (char)i;
  }
  free(*set);
  TT.len1 = j;
  *set = comp;
}

void tr_main(void)
{
  char *set1, *set2 = NULL;
  int i = 0;

  if (!toys.optc) error_exit("missing operand");
  if (toys.optc==1 && !FLAG(d) && !FLAG(s))
    error_exit("missing operand after '%s'\nTwo strings must be given when translating.", *toys.optargs);
  TT.map = xmalloc(256*sizeof(*TT.map));
  for (; i < 256; i++) TT.map[i] = i; //init map

  set1 = expand_set(*toys.optargs, &TT.len1,
      (FLAG(t) && toys.optargs[1]) ? strlen(toys.optargs[1]) : -1);
  if (FLAG(c)) do_complement(&set1);
  if (toys.optargs[1]) {
    if (!*toys.optargs[1]) error_exit("set2 can't be empty string");
    set2 = expand_set(toys.optargs[1], &TT.len2, -1);
    if (fillpos >= 0) {
      int extra = TT.len1-TT.len2;

      if (extra > 0) {
        set2 = xrealloc(set2, TT.len2+extra+1);
        memmove(set2+fillpos+extra, set2+fillpos, TT.len2-fillpos);
        memset(set2+fillpos, fillch, extra);
        TT.len2 += extra;
      }
    }
  }
  map_translation(set1, set2);

  print_map(set1, set2);
  free(set1);
  free(set2);
}
