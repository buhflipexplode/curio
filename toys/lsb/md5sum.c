/* md5sum.c - Calculate hashes md5, sha1, sha224, sha256, sha384, sha512.
 *
 * Copyright 2012, 2021 Rob Landley <rob@landley.net>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://refspecs.linuxfoundation.org/LSB_4.1.0/LSB-Core-generic/LSB-Core-generic/md5sum.html
 * and http://www.ietf.org/rfc/rfc1321.txt
 * and http://www.ietf.org/rfc/rfc4634.txt
 *
 * They're combined this way to share infrastructure, and because md5sum is
 * a LSB standard command (but sha1sum and newer hashes are a good idea,
 * see http://valerieaurora.org/hash.html).
 *
 * We optionally use openssl (or equivalent) to access assembly optimized
 * versions of these functions, but provide a built-in version to reduce
 * required dependencies.
 *
 * coreutils supports --status but not -s, busybox supports -s but not --status

USE_MD5SUM(NEWTOY(md5sum, "(tag)(quiet)(ignore-missing)(strict)b(binary)t(text)c(check)z(zero)s(status)w(warn)", TOYFLAG_USR|TOYFLAG_BIN))
USE_SHA1SUM(OLDTOY(sha1sum, md5sum, TOYFLAG_USR|TOYFLAG_BIN))
USE_SHA224SUM(OLDTOY(sha224sum, md5sum, TOYFLAG_USR|TOYFLAG_BIN))
USE_SHA256SUM(OLDTOY(sha256sum, md5sum, TOYFLAG_USR|TOYFLAG_BIN))
USE_SHA384SUM(OLDTOY(sha384sum, md5sum, TOYFLAG_USR|TOYFLAG_BIN))
USE_SHA512SUM(OLDTOY(sha512sum, md5sum, TOYFLAG_USR|TOYFLAG_BIN))

config MD5SUM
  bool "md5sum"
  default y
  help
    usage: ???sum [-bctzsw] [--tag] [--quiet] [--ignore-missing] [--strict] [FILE]...

    Calculate hash for each input file, reading from stdin if none, writing
    hexadecimal digits to stdout for each input file (md5=32 hex digits,
    sha1=40, sha224=56, sha256=64, sha384=96, sha512=128) followed by filename.

    -b	Binary mode: "HASH *FILE"      -t  Text mode (default): "HASH  FILE"
    --tag	BSD style: "MD5 (FILE) = HASH"
    -z	End each line with NUL instead of newline (names are not escaped)
    -c	Check each line of each FILE is the same hash+filename we'd output
    -s	No output, exit status 0 if all hashes match, 1 otherwise (--status)
    -w	Warn about badly formatted lines when checking (--warn)
    --quiet	Do not print OK for each file that matches
    --ignore-missing	Do not fail or report files that do not exist
    --strict	Exit nonzero for improperly formatted lines

config SHA1SUM
  bool "sha1sum"
  default y
  help
    See md5sum

config SHA224SUM
  bool "sha224sum"
  default y
  help
    See md5sum

config SHA256SUM
  bool "sha256sum"
  default y
  help
    See md5sum

config SHA384SUM
  bool "sha384sum"
  default y
  help
    See md5sum

config SHA512SUM
  bool "sha512sum"
  default y
  help
    See md5sum
*/

#define FORCE_FLAGS
#define FOR_md5sum
#include "toys.h"

GLOBALS(
  int sawline, bad, failed, unread, missing_ok, verified;
)

// "md5sum" -> "MD5"
static char *algo_name(void)
{
  static char buf[16];
  char *s = toys.which->name;
  int i;

  for (i = 0; s[i] && strcmp(s+i, "sum") && i<15; i++) buf[i] = toupper(s[i]);
  buf[i] = 0;

  return buf;
}

static void hash_file(int fd)
{
  hash_by_name(fd, toys.which->name, toybuf);
}

// Callback for loopfiles()
// Call builtin or lib hash function, then display output if necessary
static void do_hash(int fd, char *name)
{
  char *esc = 0, *s;
  int escaped = 0;
  struct stat st;

  if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) {
    error_msg("%s: Is a directory", name ? name : "-");
    toys.exitval = 1;
    return;
  }
  hash_file(fd);
  if (!name) return;
  if (!strcmp(name, "-") && fd == 0) name = "-";

  // names with backslashes or newlines are escaped (and the line starts \)
  if (!FLAG(z) && strpbrk(name, "\\\n")) {
    esc = s = xmalloc(strlen(name)*2+1);
    for (; *name; name++) {
      if (*name == '\\') *s++ = '\\', *s++ = '\\';
      else if (*name == '\n') *s++ = '\\', *s++ = 'n';
      else *s++ = *name;
    }
    *s = 0;
    name = esc;
    escaped = 1;
  }
  if (FLAG(tag)) printf("%s%s (%s) = %s", escaped ? "\\" : "", algo_name(), name,
                        toybuf);
  else printf("%s%s %c%s", escaped ? "\\" : "", toybuf, FLAG(b) ? '*' : ' ',
              name);
  putchar(FLAG(z) ? 0 : '\n');
  free(esc);
}

// Parse a line from a checksum file, returns 0 if it is not one.
// Sets *hash and *name (modified in place).
static int parse_line(char *line, char **hash, char **name)
{
  char *s = line, *p;
  int escaped = 0;

  if (*s == '\\') {
    escaped = 1;
    s++;
  }
  // BSD style: ALGO (NAME) = HASH
  if ((p = strstr(s, " (")) && p-s < 12 && !strncasecmp(s, algo_name(), p-s) &&
      strlen(algo_name()) == p-s) {
    char *close = strstr(p, ") = ");

    if (close) {
      *close = 0;
      *name = p+2;
      *hash = close+4;
      goto unescape;
    }
  }
  // HASH, then " " or "  " or " *" and the name
  for (p = s; isxdigit(*p); p++);
  if (p == s || *p != ' ') return 0;
  *hash = s;
  *p = 0;
  // one space is enough; a second space or a * (binary) may follow
  *name = p+1+(p[1] == ' ' || p[1] == '*');
unescape:
  if (escaped) {
    char *to = *name, *from = *name;

    for (; *from; from++) {
      if (*from == '\\' && from[1] == 'n') *to++ = '\n', from++;
      else if (*from == '\\' && from[1] == '\\') *to++ = '\\', from++;
      else *to++ = *from;
    }
    *to = 0;
  }

  return 1;
}

static void do_c_line(char *line, char *file, int lineno)
{
  char *hash, *name;
  int fd, fail = 0, len = strlen(line);

  while (len && (line[len-1] == '\n' || line[len-1] == '\r')) line[--len] = 0;
  if (!parse_line(line, &hash, &name) || !*name) {
    TT.bad++;
    if (FLAG(w)) error_msg("%s: %d: improperly formatted %s checksum line",
                           file, lineno, algo_name());
    return;
  }
  fd = !strcmp(name, "-") ? 0 : open(name, O_RDONLY);
  TT.sawline = 1;
  if (fd == -1) {
    if (FLAG(ignore_missing) && errno == ENOENT) return;
    if (!FLAG(s)) perror_msg_raw(name);
    TT.unread++;
    toys.exitval = 1;
    if (!FLAG(s)) {
      printf("%s: FAILED open or read\n", name);
      fflush(stdout);
    }
    return;
  }
  TT.verified++;
  hash_file(fd);
  if (strcasecmp(hash, toybuf)) {
    toys.exitval = fail = 1;
    TT.failed++;
  }
  if (!FLAG(s) && !(FLAG(quiet) && !fail)) {
    printf("%s: %s\n", name, fail ? "FAILED" : "OK");
    fflush(stdout);
  }
  if (fd>0) close(fd);
}

// Used instead of loopfiles_line to report error on files containing no hashes.
static void do_c_file(char *name)
{
  FILE *fp = !strcmp(name, "-") ? stdin : fopen(name, "r");
  char *line = 0;
  size_t cap = 0;
  int lineno = 0;

  if (!fp) {
    perror_msg_raw(name);
    toys.exitval = 1;
    return;
  }

  TT.sawline = TT.bad = TT.failed = TT.unread = TT.verified = 0;
  while (getline(&line, &cap, fp) > 0) do_c_line(line, name, ++lineno);
  free(line);
  if (fp!=stdin) fclose(fp);

  if (!TT.sawline && TT.bad) {
    if (!FLAG(s)) error_msg("%s: no properly formatted checksum lines found", name);
    toys.exitval = 1;
  } else if (!TT.sawline) {
    if (!FLAG(s)) error_msg("%s: no properly formatted checksum lines found", name);
    toys.exitval = 1;
  } else if (FLAG(ignore_missing) && !TT.verified) {
    if (!FLAG(s)) error_msg("%s: no file was verified", name);
    toys.exitval = 1;
  }
  if (!FLAG(s)) {
    if (TT.bad && TT.sawline) error_msg("WARNING: %d line%s improperly formatted", TT.bad,
                          TT.bad == 1 ? " is" : "s are");
    if (TT.unread) error_msg("WARNING: %d listed file%s could not be read",
                             TT.unread, TT.unread == 1 ? "" : "s");
    if (TT.failed) error_msg("WARNING: %d computed checksum%s did NOT match",
                             TT.failed, TT.failed == 1 ? "" : "s");
  }
  if (FLAG(strict) && TT.bad) toys.exitval = 1;
}

void md5sum_main(void)
{
  int i;

  if (FLAG(c)) {
    if (!*toys.optargs) do_c_file("-");
    else for (i = 0; toys.optargs[i]; i++) do_c_file(toys.optargs[i]);
  } else {
    if (FLAG(s)) error_exit("-s only with -c");
    loopfiles(toys.optargs, do_hash);
  }
}
