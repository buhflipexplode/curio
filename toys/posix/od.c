/* od.c - Provide octal/hex dumps of data
 *
 * Copyright 2012 Andre Renaud <andre@bluewatersys.com>
 * Copyright 2012 Rob Landley <rob@landley.net>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/od.html

USE_OD(NEWTOY(od, "(endian):j#vw#<1=16N#xsodcbaA:t*S#(strings)", TOYFLAG_USR|TOYFLAG_BIN))

config OD
  bool "od"
  default y
  help
    usage: od [-abcdosxv] [-j #] [-N #] [-w #] [-S #] [-A doxn] [-t acdfoux[#]z]
              [--endian=big|little]

    Dump data in octal/hex.

    -A	Address base (decimal, octal, hexadecimal, none)
    -j	Skip this many bytes of input
    -N	Stop dumping after this many bytes
    -t	Output type a(scii) c(har) d(ecimal) f(loat) o(ctal) u(nsigned) (he)x
    	plus optional size in bytes
    	aliases: -b=-t o1, -c=-t c, -d=-t u2, -o=-t o2, -s=-t d2, -x=-t x2
    -S	Output strings of at least this many printable characters (--strings)
    -a	Same as -t a
    --endian	Byte order of the numbers read (big or little)
    A z after a -t type adds the characters of the line (>abc<)
    -v	Don't collapse repeated lines together
    -w	Total line width in bytes (default 16)
*/

#define FOR_od
#include "toys.h"

GLOBALS(
  long S;
  struct arg_list *t;
  char *A;
  long N, w, j;
  char *endian;

  int address_idx;
  unsigned types, leftover, star;
  char *buf; // Points to buffers[0] or buffers[1].
  char *bufs[2]; // Used to detect duplicate lines.
  off_t pos;
)

static char *ascii = "nulsohstxetxeotenqackbel bs ht nl vt ff cr so si"
  "dledc1dc2dc3dc4naksynetbcan emsubesc fs gs rs us sp";

struct odtype {
  int type;
  int size;
  int z;
};

static int big_endian(void)
{
  if (TT.endian) return !strcmp(TT.endian, "big");

  return IS_BIG_ENDIAN;
}

static int od_out_t(struct odtype *t, char *buf, int *offset)
{
  unsigned k;
  int throw = 0, pad = 0;

  // Handle ascii
  if (t->type < 2) {
    char c = TT.buf[(*offset)++];

    pad += 4;
    if (!t->type) {
      c &= 127;
      if (c<=32) sprintf(buf, "%.3s", ascii+(3*c));
      else if (c==127) strcpy(buf, "del");
      else sprintf(buf, "%c", c);
    } else {
      char *bfnrtav = "\b\f\n\r\t\a\v", *s = strchr(bfnrtav, c);
      if (s) sprintf(buf, "\\%c", "bfnrtav0"[s-bfnrtav]);
      // a byte above 127 is itself where the (single byte) locale says it
      // is printable, and octal in the C locale and in a multibyte locale
      else if (c < 32 || c == 127 || (c > 127 &&
        (locale_is_multibyte() || !isprint(c)))) sprintf(buf, "%03o", c);
      else {
        // TODO: this should be UTF8 aware.
        sprintf(buf, "%c", c);
      }
    }
  } else if (CFG_TOYBOX_FLOAT && t->type == 6) {
    long double ld;
    union {float f; double d; long double ld;} fdl;

    memset(&fdl, 0, sizeof(fdl));
    if (big_endian() != IS_BIG_ENDIAN) {
      int b;

      for (b = 0; b<t->size; b++)
        ((char *)&fdl)[b] = TT.buf[*offset+t->size-1-b];
    } else memcpy(&fdl, TT.buf+*offset, t->size);
    *offset += t->size;
    if (sizeof(float) == t->size) {
      ld = fdl.f;
      throw = 9;
      pad += 16;
    } else if (sizeof(double) == t->size) {
      ld = fdl.d;
      throw = 17;
      pad += 25;
    } else if (sizeof(long double) == t->size) {
      ld = fdl.ld;
      throw = 21;
      pad += 32;
    } else error_exit("bad -tf '%d'", t->size);

    // the shortest form that reads back as the same number
    if (ld != ld || ld-ld != 0) sprintf(buf, "%.*Lg", throw, ld);
    else for (k = 1; k<=throw; k++) {
      long double back;

      sprintf(buf, "%.*Lg", k, ld);
      if (sizeof(float) == t->size) back = strtof(buf, 0);
      else if (sizeof(double) == t->size) back = strtod(buf, 0);
      else back = strtold(buf, 0);
      if (back == ld) break;
    }
  // Integer types
  } else {
    unsigned long long ll = 0, or;
    char *c[] = {"%*lld", "%*llu", "%0*llo", "%0*llx"}, *class = c[t->type-2];

    // Work out width of field
    if (t->size == 8) {
      or = -1LL;
      if (t->type == 2) or >>= 1;
    } else or = (1LL<<(8*t->size))-1;
    throw = sprintf(buf, class, 0, or);

    // Accumulate integer based on size argument
    for (k=0; k < t->size; k++) {
      or = TT.buf[(*offset)++];
      ll |= or << (8*(big_endian() ? t->size-k-1 : k));
    }

    // Handle negative values
    if (t->type == 2) {
      or = sizeof(or) - t->size;
      throw++;
      if (or && (ll & (1l<<((8*t->size)-1))))
        ll |= ((or<<(8*or))-1) << (8*t->size);
    }

    sprintf(buf, class, throw, ll);
    pad += throw+1;
  }

  return pad;
}

static void od_outline(void)
{
  char buf[128], *abases[] = {"", "%07lld", "%07llo", "%06llx"};
  struct odtype *types = (struct odtype *)toybuf;
  int i, j, len, pad = 0, padsize = 1;

  if (TT.leftover<TT.w) memset(TT.buf+TT.leftover, 0, TT.w-TT.leftover);

  // Handle duplciate lines as *
  if (!FLAG(v) && TT.j != TT.pos && TT.leftover==TT.w
    && !smemcmp(TT.bufs[0], TT.bufs[1], TT.w))
  {
    if (!TT.star) {
      xputs("*");
      TT.star++;
    }

  // Print line position
  } else {
    TT.star = 0;

    // off_t varies so expand it to largest possible size
    xprintf(abases[TT.address_idx], (long long)TT.pos);
    if (!TT.leftover) {
      if (TT.address_idx) xputc('\n');
      return;
    }
  }

  TT.pos += len = TT.leftover;
  TT.leftover = 0;
  if (TT.star) return;

  // Find the widest output type: width of one element per byte consumed
  // (a 2 byte element of width 5 is 2.5 per byte), as pad over padsize.
  for (i = 0; i<TT.types; i++) {
    int bytes = 0;

    j = od_out_t(types+i, buf, &bytes);
    if (j*padsize > pad*bytes) pad = j, padsize = bytes;
  }

  // For each output type, print one line
  for (i=0; i<TT.types; i++) {
    for (j = 0; j<len;) {
      int bytes = j;

      // pad for as many bytes as were consumed, and indent non-numbered lines
      od_out_t(types+i, buf, &bytes);
      xprintf("%*s", (pad*(bytes-j)+padsize-1)/padsize + 7*(!!i)*!j*!!TT.address_idx, buf);
      j = bytes;
    }
    if (types[i].z) {
      int full = (pad*TT.w+padsize-1)/padsize, used = 0, b;

      // pad the numbers out to a whole line, then show the characters
      for (j = 0; j<len;) {
        int bytes = j;

        od_out_t(types+i, buf, &bytes);
        used += (pad*(bytes-j)+padsize-1)/padsize;
        j = bytes;
      }
      xprintf("%*s>", full-used+2, "");
      for (b = 0; b<len; b++) {
        unsigned char c = TT.buf[b];

        xputc(c >= 32 && c < 127 ? c : '.');
      }
      xputc('<');
    }
    xputc('\n');
  }

  // Toggle buffer for "same as last time" check.
  TT.buf = (TT.buf == TT.bufs[0]) ? TT.bufs[1] : TT.bufs[0];
}

// -S: strings of printable characters that end with a NUL
static struct {
  char *str;
  long len, cap;
  off_t start;
} S;

static void do_strings(int fd, char *name)
{
  char *abases[] = {"", "%07lld ", "%07llo ", "%06llx "};
  int got, i;

  while ((got = read(fd, toybuf, sizeof(toybuf))) > 0) {
    for (i = 0; i<got; i++, TT.pos++) {
      unsigned char c = toybuf[i];

      if (c == 0) {
        if (S.len >= TT.S) {
          xprintf(abases[TT.address_idx], (long long)S.start);
          S.str[S.len] = 0;
          xputs(S.str);
        }
        S.len = 0;
      } else if (isprint(c) || c == '\t') {
        if (!S.len) S.start = TT.pos;
        if (S.len+2 > S.cap) S.str = xrealloc(S.str, S.cap = S.cap ? S.cap*2 : 256);
        S.str[S.len++] = c;
      } else S.len = 0;
    }
  }
  if (got < 0) perror_msg_raw(name);
}

// Loop through input files
static void do_od(int fd, char *name)
{
  // Skip input, possibly more than one entire file.
  if (TT.j > TT.pos) {
    off_t pos = TT.j-TT.pos, off = lskip(fd, pos);

    if (off >= 0) TT.pos += pos-off;
    if (TT.j > TT.pos) return;
  }

  for(;;) {
    char *buf = TT.buf + TT.leftover;
    int len = TT.w - TT.leftover;

    if (FLAG(N)) {
      if (!TT.N) break;
      if (TT.N < len) len = TT.N;
    }

    len = readall(fd, buf, len);
    if (len < 0) {
      perror_msg_raw(name);
      break;
    }
    if (TT.N) TT.N -= len;
    TT.leftover += len;
    if (TT.leftover < TT.w) break;

    od_outline();
  }
}

// Handle one -t argument (including implicit ones)
static void append_base(char *base)
{
  char *s = base;
  struct odtype *types = (struct odtype *)toybuf;
  int type;

  for (;;) {
    int size = 1;

    if (!*s) return;
    if (TT.types >= sizeof(toybuf)/sizeof(struct odtype)) break;
    if (-1 == (type = stridx("acduox"USE_TOYBOX_FLOAT("f"), *(s++)))) break;

    if (isdigit(*s)) {
      size = strtol(s, &s, 10);
      if (type < 2 && size != 1) break;
      if (CFG_TOYBOX_FLOAT && type == 6 && size == sizeof(long double));
      else if (size < 1 || size > 8) break;
    } else if (CFG_TOYBOX_FLOAT && type == 6) {
      int sizes[] = {sizeof(float), sizeof(double), sizeof(long double)};
      if (-1 == (size = stridx("FDL", *s))) size = sizeof(double);
      else {
        s++;
        size = sizes[size];
      }
    } else if (type > 1) {
      if (-1 == (size = stridx("CSIL", *s))) size = 4;
      else {
        s++;
        size = 1 << size;
      }
    }

    types[TT.types].type = type;
    types[TT.types].size = size;
    types[TT.types].z = 0;
    if (*s == 'z') {
      types[TT.types].z = 1;
      s++;
    }
    TT.types++;
  }

  error_exit("bad -t %s", base);
}

void od_main(void)
{
  struct arg_list *arg;

  if (TT.endian && strcmp(TT.endian, "big") && strcmp(TT.endian, "little")) {
    fprintf(stderr, "od: invalid argument '%s' for '--endian'\nValid arguments are:\n  - 'little'\n  - 'big'\nTry 'od --help' for more information.\n", TT.endian);
    toys.exitval = 1;
    return;
  }
  TT.bufs[0] = xzalloc(TT.w);
  TT.bufs[1] = xzalloc(TT.w);
  TT.buf = TT.bufs[0];

  if (!TT.A) TT.address_idx = 2;
  else if (0>(TT.address_idx = stridx("ndox", *TT.A)))
    error_exit("bad -A '%c'", *TT.A);

  // Collect -t entries

  for (arg = TT.t; arg; arg = arg->next) append_base(arg->arg);
  if (FLAG(a)) append_base("a");
  if (FLAG(b)) append_base("o1");
  if (FLAG(c)) append_base("c");
  if (FLAG(d)) append_base("u2");
  if (FLAG(o)) append_base("o2");
  if (FLAG(s)) append_base("d2");
  if (FLAG(x)) append_base("x2");
  if (!TT.types) append_base("o2");

  if (FLAG(S)) {
    if (TT.S < 1) TT.S = 3;
    loopfiles(toys.optargs, do_strings);
    return;
  }
  loopfiles(toys.optargs, do_od);

  if (TT.leftover) od_outline();
  od_outline();

  if (CFG_TOYBOX_FREE) {
    free(TT.bufs[0]);
    free(TT.bufs[1]);
  }
}
