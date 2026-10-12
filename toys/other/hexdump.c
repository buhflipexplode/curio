/* hexdump.c - Dump file content in hexadecimal format to stdout
 *
 * Copyright 2021 Moritz Röhrich <moritz@ildefons.de>
 * SPDX-License-Identifier: 0BSD

USE_HEXDUMP(NEWTOY(hexdump, "bcCdn#<0os#<0vx[!bcCdox]", TOYFLAG_USR|TOYFLAG_BIN))

config HEXDUMP
  bool "hexdump"
  default y
  help
    usage: hexdump [-bcCdovx] [-n LEN] [-s SKIP] [FILE...]

    Dump file(s) in hexadecimal format.

    -n LEN	Show LEN bytes of output
    -s SKIP	Skip bytes of input
    -v	Verbose (don't combine identical lines)

    Display type:
    -b One byte octal   -c One byte character -C Canonical (hex + ASCII)
    -d Two byte decimal -o Two byte octal     -x Two byte hexadecimal (default)
*/

#define FOR_hexdump
#include "toys.h"

GLOBALS(
  long s, n;

  long long len, pos, ppos;
  const char *fmt;
  unsigned int fn, bc;
  unsigned char linebuf[16];
)

static const char *make_printable(unsigned char byte)
{
  switch (byte) {
    case '\0': return "\\0";
    case '\a': return "\\a";
    case '\b': return "\\b";
    case '\t': return "\\t";
    case '\n': return "\\n";
    case '\v': return "\\v";
    case '\f': return "\\f";
    case '\r': return "\\r";
    default: return "??";
  }
}

static void flush_line(void)
{
  unsigned short block, adv, i;

  if (!TT.bc) return;
  if (!FLAG(C) && !FLAG(c)) {
    printf("%07llx", TT.ppos);
    adv = FLAG(b) ? 1 : 2;
    for (i = 0; i < TT.bc; i += adv) {
      block = (FLAG(b) || i == TT.bc - 1)
        ? (unsigned short)TT.linebuf[i]
        : (unsigned short)(TT.linebuf[i] | ((unsigned short)TT.linebuf[i + 1] << 8));
      printf(TT.fmt, block);
    }
  } else if (FLAG(C)) {
    printf("%08llx", TT.ppos);
    for (i = 0; i < 16; i++) {
      if (!(i % 8)) putchar(' ');
      if (i < TT.bc) printf(" %02x", TT.linebuf[i]);
      else printf("   ");
    }
    printf("  |");
    for (i = 0; i < TT.bc; i++) {
      if (TT.linebuf[i] < ' ' || TT.linebuf[i] > '~') putchar('.');
      else putchar(TT.linebuf[i]);
    }
    putchar('|');
  } else {
    printf("%07llx", TT.ppos);
    for (i = 0; i < TT.bc; i++) {
      if (TT.linebuf[i] >= ' ' && TT.linebuf[i] <= '~')
        printf("%4c", TT.linebuf[i]);
      else printf("%4s", make_printable(TT.linebuf[i]));
    }
  }
  putchar('\n');
  TT.ppos += TT.bc;
  TT.bc = 0;
}

static void do_hexdump(int fd, char *name)
{
  unsigned short i;
  int sl = 0, have_prev = 0;
  unsigned char prevbuf[16];

  TT.fn++;
  if (FLAG(s) && (TT.s - TT.pos > 0)) {
    off_t fs = lseek(fd, 0, SEEK_END);

    if (fs >= 0) {
      if (fs < TT.s - TT.pos) {
        TT.pos += fs;
        TT.ppos += fs;
        return;
      }
      xlseek(fd, TT.s - TT.pos, SEEK_SET);
      TT.ppos = TT.s;
      TT.pos = TT.s;
    } else {
      long long rem = TT.s - TT.pos;
      while (rem > 0) {
        ssize_t r = read(fd, toybuf, rem > (long long)sizeof(toybuf) ? (size_t)sizeof(toybuf) : (size_t)rem);
        if (r <= 0) {
          if (r < 0) perror_exit("read");
          return;
        }
        rem -= r;
        TT.pos += r;
        TT.ppos += r;
      }
    }
  }

  for (;;) {
    long long want = 16 - TT.bc;

    if (FLAG(n)) {
      long long left = TT.s + TT.n - TT.pos;
      if (left <= 0) break;
      if (left < want) want = left;
    }
    TT.len = readall(fd, toybuf, want);
    if (TT.len <= 0) break;

    TT.pos += TT.len;
    memcpy(TT.linebuf + TT.bc, toybuf, TT.len);
    TT.bc += TT.len;

    if (TT.bc == 16) {
      if (!FLAG(v) && have_prev && !memcmp(TT.linebuf, prevbuf, 16)) {
        if (!sl) {
          puts("*");
          sl = 1;
        }
        TT.ppos += 16;
        TT.bc = 0;
      } else {
        memcpy(prevbuf, TT.linebuf, 16);
        have_prev = 1;
        sl = 0;
        flush_line();
      }
    }
  }

  if (TT.len < 0) perror_exit("read");
  (void)i;
}

void hexdump_main(void)
{
  if (FLAG(b)) TT.fmt = " %03o";
  else if (FLAG(d)) TT.fmt = " %05u";
  else if (FLAG(o)) TT.fmt = " %06o";
  else TT.fmt = " %04x";

  loopfiles(toys.optargs, do_hexdump);
  flush_line();
  if (TT.pos > 0) printf("%0*llx\n", 7 + FLAG(C), TT.pos);
}
