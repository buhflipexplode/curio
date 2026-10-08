/* mktemp.c - Create a temporary file or directory.
 *
 * Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 *
 * http://refspecs.linuxfoundation.org/LSB_4.1.0/LSB-Core-generic/LSB-Core-generic/mktemp.html

USE_MKTEMP(NEWTOY(mktemp, ">1(suffix):(tmpdir);:uqd(directory)p:t", TOYFLAG_BIN))

config MKTEMP
  bool "mktemp"
  default y
  help
    usage: mktemp [-dqtu] [-p DIR] [--suffix=SUFFIX] [TEMPLATE]

    Safely create a new file "DIR/TEMPLATE" and print its name.

    -d	Create directory instead of file (--directory)
    -p	Put new file in DIR (--tmpdir)
    -q	Quiet, no error messages
    -t	Prefer $TMPDIR > DIR > /tmp (default DIR > $TMPDIR > /tmp)
    -u	Don't create anything, just print what would be created
    --suffix	Append SUFFIX to TEMPLATE (the X's come before it)

    Each X in TEMPLATE is replaced with a random printable character. The
    default TEMPLATE is tmp.XXXXXXXXXX.
*/

#define FOR_mktemp
#include "toys.h"

GLOBALS(
  char *p, *tmpdir, *suffix;
)

// Replace the X's before position len with 64 chars from posix portable
// character set (all but "_").
static void fill_x(char *template, int len)
{
  long long rr;
  char *s = template+len;

  xgetrandom(&rr, sizeof(rr));
  while (s-- > template) {
    if (*s != 'X') break;
    *s = '-'+(rr&63);
    if (*s>'.') ++*s;
    if (*s>'9') (*s) += 7;
    if (*s>'Z') (*s) += 6;
    rr>>=6;
  }
}

// mkdtemp() can't do a suffix: try random names until one is created.
static int make_dir(char *template, char *orig, int len)
{
  int i;

  for (i = 0; i<100; i++) {
    strcpy(template, orig);
    fill_x(template, len);
    if (!mkdir(template, 0700)) return 0;
    if (errno != EEXIST) break;
  }

  return 1;
}

// mkstemps() only replaces the last six X's; GNU replaces all of the run.
static int make_file(char *template, char *orig, int len)
{
  int i, fd;

  for (i = 0; i<100; i++) {
    strcpy(template, orig);
    fill_x(template, len);
    if (-1 != (fd = open(template, O_RDWR|O_CREAT|O_EXCL, 0600))) {
      close(fd);

      return 0;
    }
    if (errno != EEXIST) break;
  }

  return 1;
}

void mktemp_main(void)
{
  char *template = *toys.optargs, *dir, *te = getenv("TMPDIR"), *orig;
  int len, suflen = TT.suffix ? strlen(TT.suffix) : 0;

  // --tmpdir's argument is optional's but -p is mandatory, so can't combine
  if (!TT.p && FLAG(tmpdir)) {
    TT.p = TT.tmpdir ? TT.tmpdir : "";
    toys.optflags |= FLAG_p;
  }
  dir = TT.p;
  // if template, no prefix unless -pt. if !template, always prefix
  if (!dir || !*dir || (FLAG(t) && te && *te)) dir = te;
  if (!dir || !*dir) dir = "/tmp";
  if (!template) template = "tmp.XXXXXXXXXX";
  else {
    if (*template == '/' && TT.p && *TT.p) perror_exit("-p + /template");
    if (!FLAG(p) && !FLAG(t)) dir = 0;
  }

  // TODO: coreutils cleans paths, so -p /t/// would result in /t/xxx...
  template = dir ? xmprintf("%s/%s%s", dir, template, TT.suffix ? : "")
    : xmprintf("%s%s", template, TT.suffix ? : "");
  orig = xstrdup(template);
  len = strlen(template)-suflen;
  if (len<3 || strncmp(template+len-3, "XXX", 3)) {
    if (FLAG(q)) {
      toys.exitval = 1;
      return;
    }
    error_exit("too few X's in template %s", quote_name(orig, Q_LOCALE));
  }

  // In theory you just xputs(mktemp(template)) for -u, in practice there's
  // link-time deprecation warnings if you do that. So we fake up our own:
  if (FLAG(u)) fill_x(template, len);
  else if (FLAG(d) ? make_dir(template, orig, len)
    : make_file(template, orig, len)) {
    if (FLAG(q)) {
      toys.exitval = 1;
      return;
    } else perror_exit("failed to create %s via template %s",
        FLAG(d) ? "directory" : "file", quote_name(orig, Q_LOCALE));
  }

  xputs(template);
  if (CFG_TOYBOX_FREE) free(template);
}
