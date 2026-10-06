/* split.c - split a file into smaller files
 *
 * Copyright 2013 Rob Landley <rob@landley.net>
 * SPDX-License-Identifier: 0BSD
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/split.html
 *
 * Phase 3: rewritten with the GNU options (-C -d -e -l -n -t -u -x -NUM
 * --additional-suffix --filter --verbose --numeric-suffixes ...), checked
 * against the reference program's output.

USE_SPLIT(NEWTOY(split, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_NOHELP))

config SPLIT
  bool "split"
  default y
  help
    usage: split [-a LEN] [-b BYTES|-C BYTES|-l LINES|-n CHUNKS] [-dxeu] [-t SEP]
           [--additional-suffix=SUF] [--filter=CMD] [--verbose]
           [--numeric-suffixes[=FROM]] [--hex-suffixes[=FROM]] [INPUT [PREFIX]]

    Copy INPUT (or stdin) data to a series of PREFIXaa, PREFIXab... files
    (PREFIX defaults to "x").

    -a	Suffix length (default 2)
    -b	BYTES/file (10, 10K, 10M, 10G... KB MB are powers of 1000)
    -C	At most BYTES/file, keeping whole lines
    -d	Numeric suffixes (00, 01...); -x hexadecimal suffixes
    -e	Do not make empty files (with -n)
    -l	LINES/file (default 1000), also -NUMBER
    -n	CHUNKS: N, K/N, l/N, l/K/N, r/N or r/K/N
    -t	Lines end with SEP, not newline
    -u	Unbuffered
    --filter	Run CMD for each chunk, with the file name in $FILE
    --verbose	Say when a file is created
*/

#define FOR_split
#include "toys.h"
#include <getopt.h>

static struct {
  long long b, C, l, a, n_chunks, n_k, from;
  int d, x, e, u, verbose, mode, chunk_kind, have_n;
  char sep, *additional, *filter, *prefix;
  int outfd, nfiles;
  FILE *filter_pipe;
} S;

#define MODE_LINES 0
#define MODE_BYTES 1
#define MODE_LINEBYTES 2
#define MODE_CHUNKS 3

static void die_msg(char *fmt, char *arg)
{
  fprintf(stderr, "split: ");
  fprintf(stderr, fmt, arg);
  fputc('\n', stderr);
  toys.exitval = 1;
  xexit();
}

static long long parse_count(char *arg, char *what)
{
  char *end, *suffixes = "KMGTPEZY";
  unsigned long long n;
  int base = 1024, i;

  n = strtoull(arg, &end, 10);
  if (end == arg || *arg == '-') {
    char msg[96];

    snprintf(msg, sizeof(msg), "invalid number of %s: '%%s'", what);
    die_msg(msg, arg);
  }
  if (*end) {
    if (!strcmp(end, "b")) n *= 512;
    else {
      char *p = strchr(suffixes, toupper(*end));

      if (!p || (end[1] && strcmp(end+1, "B") && strcmp(end+1, "iB"))) {
        char msg[96];

        snprintf(msg, sizeof(msg), "invalid number of %s: '%%s'", what);
        die_msg(msg, arg);
      }
      if (end[1] == 'B') base = 1000;
      for (i = 0; i<=p-suffixes; i++) n *= base;
    }
  }

  return n;
}

// the suffix for file number n
static char *suffix(long long n)
{
  static char buf[64];
  char *digits = S.x ? "0123456789abcdef" : "abcdefghijklmnopqrstuvwxyz";
  int base = S.d ? 10 : S.x ? 16 : 26, i;
  long long v = n;

  if (S.d || S.x) {
    char *d10 = S.x ? "0123456789abcdef" : "0123456789";

    digits = d10;
  }
  buf[S.a] = 0;
  for (i = S.a-1; i>=0; i--) {
    buf[i] = digits[v%base];
    v /= base;
  }
  if (v) {
    // the numeric forms grow one digit when they run out; letters do not
    if (S.d || S.x) return 0;
    return 0;
  }

  return buf;
}

static void close_output(void)
{
  if (S.filter_pipe) {
    pclose(S.filter_pipe);
    S.filter_pipe = 0;
    S.outfd = -1;
  } else if (S.outfd >= 0) {
    close(S.outfd);
    S.outfd = -1;
  }
}

// Start the next output file
static void open_output(void)
{
  char *sfx = suffix(S.from+S.nfiles), *name;

  if (!sfx) die_msg("output file suffixes exhausted%s", "");
  name = xmprintf("%s%s%s", S.prefix, sfx, S.additional ? S.additional : "");
  if (S.verbose) xprintf("creating file '%s'\n", name);
  if (S.filter) {
    setenv("FILE", name, 1);
    fflush(stdout);
    S.filter_pipe = popen(S.filter, "w");
    if (!S.filter_pipe) perror_exit("popen");
    S.outfd = fileno(S.filter_pipe);
  } else S.outfd = xcreate(name, O_WRONLY|O_CREAT|O_TRUNC, 0666);
  free(name);
  S.nfiles++;
}

static void out(char *data, long len)
{
  if (S.outfd < 0) open_output();
  if (len) writeall(S.outfd, data, len);
}

// read the whole input (needed for -n)
static char *slurp_input(int fd, long long *size)
{
  char *buf = 0;
  long long len = 0, cap = 0;
  int got;

  for (;;) {
    if (len+65536 > cap) buf = xrealloc(buf, cap = cap ? cap*2 : 1<<20);
    if ((got = read(fd, buf+len, cap-len)) <= 0) break;
    len += got;
  }
  *size = len;

  return buf;
}

static void split_chunks(int fd)
{
  long long size, base, extra, i, pos = 0;
  char *data = slurp_input(fd, &size);
  long long n = S.n_chunks;
  int lines = S.chunk_kind == 'l', rr = S.chunk_kind == 'r';

  base = size/n;
  extra = size%n;
  if (rr) {
    // round robin: line j goes to file j%n
    long long start = 0, j = 0;
    int *opened = xzalloc(n*sizeof(int));
    int *fds = xmalloc(n*sizeof(int));

    for (i = 0; i<n; i++) fds[i] = -1;
    for (pos = 0; pos <= size; pos++) {
      if (pos == size || data[pos] == S.sep) {
        long long len = pos-start+(pos<size);
        long long target = j%n;

        if (len) {
          if (S.n_k) {
            if (target == S.n_k-1) xwrite(1, data+start, len);
          } else {
            if (!opened[target]) {
              S.nfiles = target;
              S.outfd = -1;
              open_output();
              fds[target] = S.outfd;
              opened[target] = 1;
            }
            writeall(fds[target], data+start, len);
          }
          j++;
        }
        start = pos+1;
      }
    }
    if (!S.n_k) for (i = 0; i<n; i++) {
      if (!opened[i] && !S.e) {
        S.nfiles = i;
        S.outfd = -1;
        open_output();
        fds[i] = S.outfd;
      }
      if (fds[i] >= 0) close(fds[i]);
    }
    free(data);
    return;
  }
  for (i = 0; i<n; i++) {
    long long lo = i*base+(i < extra ? i : extra);
    long long hi = lo+base+(i < extra);
    long long from = lo, to = hi;

    if (lines) {
      // lines whose first byte lies in this chunk
      from = lo;
      to = hi;
      if (from > 0 && from < size && data[from-1] != S.sep)
        while (from < size && data[from-1] != S.sep) from++;
      if (to < size && to > 0 && data[to-1] != S.sep)
        while (to < size && data[to-1] != S.sep) to++;
      if (i == n-1) to = size;
    }
    if (S.n_k) {
      if (i == S.n_k-1) xwrite(1, data+from, to-from);
      continue;
    }
    if (from >= to && S.e) continue;
    S.outfd = -1;
    S.nfiles = i;
    open_output();
    if (to > from) writeall(S.outfd, data+from, to-from);
    close_output();
  }
  free(data);
}

static void split_stream(int fd)
{
  long long lines_left = S.l, bytes_left = S.b, got;
  char *buf = xmalloc(65536);
  int started = 0;

  S.outfd = -1;
  while ((got = read(fd, buf, 65536)) > 0) {
    long long off = 0;

    while (off < got) {
      long long take;

      if (S.mode == MODE_BYTES) {
        take = got-off;
        if (take > bytes_left) take = bytes_left;
        out(buf+off, take);
        started = 1;
        off += take;
        bytes_left -= take;
        if (!bytes_left) {
          close_output();
          bytes_left = S.b;
        }
      } else if (S.mode == MODE_LINES) {
        char *nl = memchr(buf+off, S.sep, got-off);

        take = nl ? nl-(buf+off)+1 : got-off;
        out(buf+off, take);
        started = 1;
        off += take;
        if (nl && !--lines_left) {
          close_output();
          lines_left = S.l;
        }
      } else {
        // -C: whole lines up to C bytes
        static long long filled;
        char *nl = memchr(buf+off, S.sep, got-off);
        long long linelen = nl ? nl-(buf+off)+1 : got-off;

        take = linelen;
        if (filled && filled+take > S.C && nl) {
          close_output();
          filled = 0;
        }
        if (take > S.C-filled) {
          take = S.C-filled;
          if (!take) {
            close_output();
            filled = 0;
            continue;
          }
        }
        out(buf+off, take);
        started = 1;
        filled += take;
        off += take;
        if (filled >= S.C) {
          close_output();
          filled = 0;
        }
      }
    }
  }
  close_output();
  free(buf);
  (void)started;
}

void split_main(void)
{
  static struct option lopts[] = {
    {"suffix-length", 1, 0, 'a'}, {"bytes", 1, 0, 'b'},
    {"line-bytes", 1, 0, 'C'}, {"numeric-suffixes", 2, 0, 'd'},
    {"hex-suffixes", 2, 0, 'x'}, {"elide-empty-files", 0, 0, 'e'},
    {"lines", 1, 0, 'l'}, {"number", 1, 0, 'n'}, {"separator", 1, 0, 't'},
    {"unbuffered", 0, 0, 'u'}, {"additional-suffix", 1, 0, 1},
    {"filter", 1, 0, 2}, {"verbose", 0, 0, 3}, {"help", 0, 0, 4},
    {"version", 0, 0, 5}, {0, 0, 0, 0}
  };
  int c, fd, i, digits = 0;
  char *infile = "-";

  S.a = 2;
  S.l = 1000;
  S.sep = '\n';
  S.prefix = "x";
  S.outfd = -1;
  optind = 1;
  opterr = 0;
  while ((c = getopt_long(toys.optc+1, toys.argv, "0123456789a:b:C:d::x::el:n:t:u",
                          lopts, 0)) != -1) {
    if (c >= '0' && c <= '9') {
      S.l = (digits ? S.l*10 : 0)+(c-'0');
      digits = 1;
      S.mode = MODE_LINES;
      continue;
    }
    digits = 0;
    switch (c) {
      case 'a': S.a = parse_count(optarg, "suffix length"); break;
      case 'b': S.b = parse_count(optarg, "bytes");
                if (!S.b) die_msg("invalid number of bytes: '%s'", optarg);
                S.mode = MODE_BYTES;
                break;
      case 'C': S.C = parse_count(optarg, "bytes");
                if (!S.C) die_msg("invalid number of bytes: '%s'", optarg);
                S.mode = MODE_LINEBYTES;
                break;
      case 'd': S.d = 1; S.x = 0; if (optarg) S.from = strtoll(optarg, 0, 10); break;
      case 'x': S.x = 1; S.d = 0; if (optarg) S.from = strtoll(optarg, 0, 16); break;
      case 'e': S.e = 1; break;
      case 'l': S.l = parse_count(optarg, "lines");
                if (!S.l) die_msg("invalid number of lines: '%s'", optarg);
                S.mode = MODE_LINES;
                break;
      case 'n': {
        char *s = optarg, *slash;

        S.mode = MODE_CHUNKS;
        S.chunk_kind = 0;
        if (*s == 'l' || *s == 'r') {
          S.chunk_kind = *s;
          if (s[1] != '/') die_msg("invalid number of chunks: '%s'", optarg);
          s += 2;
        }
        if ((slash = strchr(s, '/'))) {
          S.n_k = strtoll(s, 0, 10);
          s = slash+1;
          if (S.n_k < 1) die_msg("invalid chunk number: '%s'", optarg);
        }
        S.n_chunks = strtoll(s, 0, 10);
        if (S.n_chunks < 1 || (S.n_k > S.n_chunks))
          die_msg("invalid number of chunks: '%s'", optarg);
        break;
      }
      case 't':
        if (strlen(optarg) != 1) {
          if (!strcmp(optarg, "\\0")) optarg = "";
          else die_msg("multi-character separator '%s'", optarg);
        }
        S.sep = *optarg;
        break;
      case 'u': S.u = 1; break;
      case 1: S.additional = optarg; break;
      case 2: S.filter = optarg; break;
      case 3: S.verbose = 1; break;
      case 4:
        puts("Usage: split [OPTION]... [FILE [PREFIX]]");
        return;
      case 5: puts("split (curio)"); return;
      default:
        fprintf(stderr, "split: invalid option\nTry 'split --help' for more information.\n");
        toys.exitval = 1;
        return;
    }
  }
  if (S.mode == MODE_LINEBYTES && S.C < 1) die_msg("invalid number of bytes: '%s'", "0");
  if (optind < toys.optc+1) infile = toys.argv[optind++];
  if (optind < toys.optc+1) S.prefix = toys.argv[optind++];
  if (optind < toys.optc+1) {
    fprintf(stderr, "split: extra operand '%s'\nTry 'split --help' for more information.\n", toys.argv[optind]);
    toys.exitval = 1;
    return;
  }
  if (S.filter && S.mode == MODE_CHUNKS && S.n_k) die_msg("--filter does not process a chunk extracted to standard output%s", "");
  (void)i;

  if (!strcmp(infile, "-")) fd = 0;
  else if ((fd = open(infile, O_RDONLY)) < 0) {
    fprintf(stderr, "split: cannot open '%s' for reading: %s\n", infile,
            strerror(errno));
    toys.exitval = 1;
    return;
  }

  if (S.mode == MODE_CHUNKS) split_chunks(fd);
  else split_stream(fd);
  if (fd) close(fd);
}
