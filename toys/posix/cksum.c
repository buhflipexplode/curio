/* cksum.c - produce crc32 checksum value for each input
 *
 * Copyright 2008 Rob Landley <rob@landley.net>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/cksum.html

USE_CKSUM(NEWTOY(cksum, "(untagged)a:(algorithm)HIPLN", TOYFLAG_BIN))
USE_CRC32(NEWTOY(crc32, 0, TOYFLAG_BIN))

config CKSUM
  bool "cksum"
  default y
  help
    usage: cksum [-HIPLN] [-a ALGORITHM] [--untagged] [FILE...]

    For each file, output crc32 checksum value, length and name of file.
    If no files listed, copy from stdin.  Filename "-" is a synonym for stdin.

    -H	Hexadecimal checksum (defaults to decimal)
    -I	Skip post-inversion
    -P	Pre-inversion
    -L	Little endian (defaults to big endian)
    -N	Do not include length in CRC calculation (or output)
    -a	Algorithm: crc (default) crc32b sysv bsd md5 sha1 sha224 sha256 sha384
	sha512; the digests print as "MD5 (FILE) = HASH" (--untagged: "HASH  FILE")

config CRC32
  bool "crc32"
  default y
  help
    usage: crc32 [file...]

    Output crc32 checksum for each file.
*/

#define FOR_cksum
#define FORCE_FLAGS
#include "toys.h"

GLOBALS(
  char *a;
)

// -a algorithms other than the POSIX crc
static void do_other(int fd, char *name)
{
  char *a = TT.a;
  unsigned long long len = 0;
  int n, i;

  if (!strcmp(a, "crc32b")) {
    unsigned table[256], crc = ~0;

    crc_init(table, 1);
    while ((n = read(fd, toybuf, sizeof(toybuf))) > 0) {
      len += n;
      for (i = 0; i<n; i++) crc = table[(crc^toybuf[i])&0xff] ^ (crc>>8);
    }
    printf("%u %llu", ~crc, len);
    if (toys.optc) printf(" %s", name);
    xputc('\n');
  } else if (!strcmp(a, "sysv")) {
    unsigned long long sum = 0;

    while ((n = read(fd, toybuf, sizeof(toybuf))) > 0) {
      len += n;
      for (i = 0; i<n; i++) sum += (unsigned char)toybuf[i];
    }
    sum = (sum&0xffff)+((sum&0xffffffff)>>16);
    sum = (sum&0xffff)+(sum>>16);
    printf("%u %llu", (unsigned)(sum&0xffff), (len+511)/512);
    if (toys.optc) printf(" %s", name);
    xputc('\n');
  } else if (!strcmp(a, "bsd")) {
    unsigned sum = 0;

    while ((n = read(fd, toybuf, sizeof(toybuf))) > 0) {
      len += n;
      for (i = 0; i<n; i++) sum = ((((sum>>1)+((sum&1)<<15))+(unsigned char)toybuf[i])&0xffff);
    }
    printf("%05u %5llu", sum, (len+1023)/1024);
    if (toys.optc) printf(" %s", name);
    xputc('\n');
  } else {
    char hn[16], upper[16];

    snprintf(hn, sizeof(hn), "%ssum", a);
    hash_by_name(fd, hn, toybuf);
    for (i = 0; a[i] && i<15; i++) upper[i] = toupper(a[i]);
    upper[i] = 0;
    if (FLAG(untagged)) printf("%s  %s\n", toybuf, toys.optc ? name : "-");
    else printf("%s (%s) = %s\n", upper, toys.optc ? name : "-", toybuf);
  }
}

static void do_cksum(int fd, char *name)
{
  unsigned crc_table[256], crc = FLAG(P) ? ~0 : 0;
  unsigned long long llen = 0, llen2 = 0;
  int len, i, done = 0;

  // Init table, loop through data
  crc_init(crc_table, FLAG(L));
  for (;;) {
    len = read(fd, toybuf, sizeof(toybuf));
    if (len<0) perror_msg_raw(name);
    if (len<1) {
      // CRC the length at end
      if (FLAG(N)) break;
      for (llen2 = llen, len = 0; llen2; llen2 >>= 8) toybuf[len++] = llen2;
      done++;
    } else llen += len;
    for (i = 0; i<len; i++)
      crc = FLAG(L) ? crc_table[(crc^toybuf[i])&0xff] ^ (crc>>8)
                    : (crc<<8) ^ crc_table[(crc>>24)^toybuf[i]];
    if (done) break;
  }

  printf(FLAG(H) ? "%08x" : "%u", FLAG(I) ? crc : ~crc);
  if (!FLAG(N)) printf(" %llu", llen);
  if (toys.optc) printf(" %s", name);
  xputc('\n');
}

void cksum_main(void)
{
  if (TT.a) {
    static char *known[] = {"crc", "crc32b", "sysv", "bsd", "md5", "sha1",
      "sha224", "sha256", "sha384", "sha512"};
    int i;

    for (i = 0; i<ARRAY_LEN(known); i++) if (!strcmp(TT.a, known[i])) break;
    if (i == ARRAY_LEN(known)) {
      error_msg("invalid argument '%s' for '--algorithm'", TT.a);
      toys.exitval = 1;
      return;
    }
    if (strcmp(TT.a, "crc")) {
      loopfiles(toys.optargs, do_other);
      return;
    }
  }
  loopfiles(toys.optargs, do_cksum);
}

void crc32_main(void)
{
  toys.optflags |= FLAG_H|FLAG_N|FLAG_P|FLAG_L;
  if (toys.optc) toys.optc--;
  cksum_main();
}
