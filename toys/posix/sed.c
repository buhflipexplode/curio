/* sed.c - stream editor. Thing that does s/// and other stuff.
 *
 * Copyright 2014 Rob Landley <rob@landley.net>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/sed.html
 *
 * xform See https://www.gnu.org/software/tar/manual/html_section/transform.html
 *
 * TODO: lines > 2G could wrap signed int length counters. Not just getline()
 * but N and s///
 * TODO: make y// handle unicode, unicode delimiters
 * TODO: handle error return from emit(), error_msg/exit consistently
 *       What's the right thing to do for -i when write fails? Skip to next?
 * test '//q' with no previous regex, also repeat previous regex?
 *
 * Deviations from POSIX: allow extended regular expressions with -r,
 * editing in place with -i, separate with -s, NUL-delimited strings with -z,
 * printf escapes in text, line continuations, semicolons after all commands,
 * 2-address anywhere an address is allowed, "T" command, multiline
 * continuations for [abc], \; to end [abc] argument before end of line.
 * Explicit violations of stuff posix says NOT to do: N at EOF does default
 * print, l escapes \n
 * Added --tarxform mode to support tar --xform

USE_SED(NEWTOY(sed, "(help)(version)(tarxform)(debug)(sandbox)(posix)(follow-symlinks)l#(line-length)e*(expression)f*(file)i(in-place):;n(quiet)(silent)E(regexp-extended)rz(null-data)s(separate)ub[+Er]", TOYFLAG_BIN|TOYFLAG_AUTOCONF))

config SED
  bool "sed"
  default y
  help
    usage: sed [-inrszuE] [-l N] [-e SCRIPT]...|SCRIPT [-f SCRIPT_FILE]... [FILE...]

    Stream editor. Apply editing SCRIPTs to lines of input.

    -e	Add SCRIPT to list
    -f	Add contents of SCRIPT_FILE to list
    -i	Edit each file in place (-iEXT keeps backup file with extension EXT, an
    	* in EXT stands for the file name: -i'bak_*')
    -l	Wrap the l command at N characters (default 70, 0 means never)
    -n	No default output (use the p command to output matched lines)
    -r	Use extended regular expression syntax
    -E	POSIX alias for -r
    -s	Treat input files separately (implied by -i)
    -u	Accepted and ignored (output is written as it is produced)
    -b	Accepted and ignored
    -z	Use \0 rather than \n as input line separator

    The GNU long options --in-place, --quiet, --silent, --expression, --file,
    --regexp-extended, --null-data, --separate, --line-length, --debug and
    --posix are accepted. --debug prints the program as compiled and a trace of
    every cycle. --posix rejects the commands e F z v, one-line a i c and the
    address forms I M first~step addr,+N addr,~N, reads BRE \+ \? \| and the
    class letters \s \w \b \< and the like, the replacement case changes
    \U \L \u \l \E and the file name /dev/stdout as plain text, and makes N
    on the last line delete the pattern space without printing it.
    --follow-symlinks edits the target of a symlink with -i and --sandbox
    rejects the e r w commands.
    A script starting with the line "#n" works as -n.

    A SCRIPT is one or more COMMANDs separated by newlines or semicolons.
    All -e SCRIPTs and -f SCRIPT_FILE contents are combined in order as if
    separated by newlines. If no -e or -f then first argument is the SCRIPT.

    COMMANDs apply to every line unless prefixed with an ADDRESS of the form:

      [ADDRESS[,ADDRESS]][!]COMMAND

    ADDRESS is a line number (starting at 1), a /REGULAR EXPRESSION/, or $ for
    last line (-s or -i makes it last line of each file). One address matches one
    line, ADDRESS,ADDRESS matches from first to second inclusive. Two regexes can
    match multiple ranges. ADDRESS,+N ends N lines later, ADDRESS,~N at the
    next multiple of N. FIRST~STEP matches every STEPth line from FIRST, and
    0,/REGEX/ ends on the first line if it matches. A /REGEX/ may be followed
    by I (ignore case) or M (^ and $ match at embedded newlines). ! inverts
    the match.

    REGULAR EXPRESSIONS start and end with the same character (anything but
    backslash or newline). To use the delimiter in the regex escape it with a
    backslash, and printf escapes (\abcefnrtv and octal, hex, and unicode) work.
    An empty regex repeats the previous one. ADDRESS regexes require any
    first delimiter except / to be \escaped to distinguish it from COMMANDs.

    Sed reads each line of input, processes it, and writes it out or discards it
    before reading the next. Sed can remember one additional line in a separate
    buffer (the h, H, g, G, and x commands), and can read the next line of input
    early (the n and N commands), but otherwise operates on individual lines.

    Each COMMAND starts with a single character. Commands with no arguments are:

      !  Run this command when the ADDRESS _didn't_ match.
      {  Start new command block, continuing until a corresponding "}".
         Command blocks nest and can have ADDRESSes applying to the whole block.
      }  End command block (this COMMAND cannot have an address)
      d  Delete this line and move on to the next one
         (ignores remaining COMMANDs)
      D  Delete one line of input and restart command SCRIPT (same as "d"
         unless you've glued lines together with "N" or similar)
      g  Get remembered line (overwriting current line)
      G  Get remembered line (appending to current line)
      h  Remember this line (overwriting remembered line)
      H  Remember this line (appending to remembered line, if any)
      l  Print line escaping \abfrtvn, octal escape other nonprintng chars,
         wrap lines at 70 characters (or "l N", or -l N) with \, append $.
      z  Empty the pattern space
      F  Print the name of the current input file ("-" for standard input)
      n  Print default output and read next line over current line (quit at EOF)
      N  Append \n and next line of input to this line. Quit at EOF without
         default output. Advances line counter for ADDRESS and "=".
      p  Print this line
      P  Print this line up to first newline (from "N")
      q  Quit (print default output, no more commands processed or lines read)
      x  Exchange this line with remembered line (overwrite in both directions)
      =  Print the current line number (plus newline)
      #  Comment, ignores rest of this line of SCRIPT (until newline)

    Commands that take an argument:

      : LABEL    Target for jump commands
      a TEXT     Append text to output before reading next line
      b LABEL    Branch, jumps to :LABEL (with no LABEL to end of SCRIPT)
      c TEXT     Delete matching ADDRESS range and output TEXT instead
      i TEXT     Insert text (output immediately)
      r FILE     Append contents of FILE to output before reading next line.
      R FILE     Append the next line of FILE (one line per execution).
      W FILE     Write the first line of the pattern space to FILE.
      e [COMMAND] Run COMMAND and output the result before the line, without
                 COMMAND run the pattern space as a command and replace it
                 with the output.
      v          Accepted and ignored.
      s/S/R/F    Search for regex S replace match with R using flags F. Delimiter
                 is anything but \n or \, escape with \ to use in S or R. Printf
                 escapes work. Unescaped & in R becomes full matched text, \1
                 through \9 = parenthetical subexpression from S. \U \L \u \l
                 change the case of what follows (until \E), \xHH \oNNN \dNNN
                 \cX are characters. \ at end of line appends next line of
                 SCRIPT. The flags in F are:
                 [0-9]    A number N, substitute only Nth match (with g, the Nth
                          and all later ones)
                 g        Global, substitute all matches
                 i/I      Ignore case when matching
                 m/M      ^ and $ match at embedded newlines
                 e        Run the resulting line as a command, replace it
                 p        Print resulting line when match found and replaced
                 w [file] Write (append) line to file when match replaced
      t LABEL    Test, jump if s/// command matched this line since last test
      T LABEL    Test false, jump to :LABEL only if no s/// found a match
      w FILE     Write (append) line to file
      y/old/new/ Change each character in 'old' to corresponding character
                 in 'new' (with standard backslash escapes, delimiter can be
                 any repeated character except \ or \n)

    The TEXT arguments (to a c i) may end with an unescaped "\" to append
    the next line (leading whitespace is not skipped), and treat ";" as a
    literal character (use "\;" instead).
*/

#define FOR_sed
#include "toys.h"

GLOBALS(
  char *i;
  struct arg_list *f, *e;
  long l;

  // R files, current input name, "#n" check
  struct rfile {
    struct rfile *next;
    char *name;
    FILE *fp;
  } *rfiles;
  char *fname;
  int gotscript, missing;

  // processed pattern list
  struct double_list *pattern;

  char *nextline, *remember, *tarxform;
  void *restart, *lastregex;
  long nextlen, rememberlen, count;
  int fdout, noeol;
  unsigned xx, tarxlen, xflags;
  char delim, xftype;
)

// Linked list of parsed sed commands. Offset fields indicate location where
// regex or string starts, ala offset+(char *)struct, because we remalloc()
// these to expand them for multiline inputs, and pointers would have to be
// individually adjusted.

struct sedcmd {
  struct sedcmd *next, *prev;

  // Begin and end of each match
  long lmatch[2]; // line number of match
  int rmatch[2];  // offset of regex struct for prefix matches (/abc/,/def/p)
  int arg1, arg2, w; // offset of two arguments per command, plus s//w filename
  unsigned not, hit;
  unsigned sflags; // s///flag bits, see SFLAG macros below
  long step, mult;  // first~step, addr,~mult
  int zero;         // 0,/regex/
  int dbgi;         // --debug: index of the text of this command (-1: none)
  char *dbgre[3];   // --debug: text of the address regexes and of the s regex
  char dbgf[2];     // --debug: flags of the address regexes (1 I, 2 M)
  char c; // action
};

#define SFLAG_i 1
#define SFLAG_g 2
#define SFLAG_p 4
#define SFLAG_x 8
#define SFLAG_slash 16
#define SFLAG_R 32
#define SFLAG_S 64
#define SFLAG_H 128
#define SFLAG_e 256
#define SFLAG_M 512
#define SFLAG_COUNT 16 // s///N count is stored above this many bits

// Write out line with potential embedded NUL, handling eol/noeol
static int emit(char *line, long len, int eol)
{
  int l = len, old = line[len];

  if (FLAG(tarxform)) {
    TT.tarxform = xrealloc(TT.tarxform, TT.tarxlen+len+TT.noeol+eol);
    if (TT.noeol) TT.tarxform[TT.tarxlen++] = TT.delim;
    memcpy(TT.tarxform+TT.tarxlen, line, len);
    TT.tarxlen += len;
    if (eol) TT.tarxform[TT.tarxlen++] = TT.delim;
  } else {
    if (TT.noeol && !writeall(TT.fdout, &TT.delim, 1)) return 1;
    if (eol) line[len++] = TT.delim;
    if (!len) return 0;
    l = writeall(TT.fdout, line, len);
    if (eol) line[len-1] = old;
  }
  TT.noeol = !eol;
  if (l != len) {
    if (TT.fdout != 1) perror_msg("short write");

    return 1;
  }

  return 0;
}

// Extend allocation to include new string, with newline between if newlen<0

static char *extend_string(char **old, char *new, int oldlen, int newlen)
{
  int newline = newlen < 0;
  char *s;

  if (newline) newlen = -newlen;
  s = *old = xrealloc(*old, oldlen+newlen+newline+1);
  if (newline) s[oldlen++] = TT.delim;
  memcpy(s+oldlen, new, newlen);
  s[oldlen+newlen] = 0;

  return s+oldlen+newlen+1;
}

// An empty regex repeats the previous one
static void *get_regex(void *command, int offset)
{
  if (!offset) {
    if (!TT.lastregex) error_exit("no previous regex");
    return TT.lastregex;
  }

  return TT.lastregex = offset+(char *)command;
}

// Value of \xHH \oNNN \dNNN \cX at s (just after the backslash), or -1.
// *len is the number of characters used including the letter.
static int char_escape(char *s, int *len)
{
  int v = 0, k = 1, max = 0, base = 0;

  if (*s == 'x' && isxdigit(s[1])) max = 2, base = 16;
  else if (*s == 'o' && s[1]>='0' && s[1]<='7') max = 3, base = 8;
  else if (*s == 'd' && isdigit(s[1])) max = 3, base = 10;
  else if (*s == 'c' && s[1]) {
    *len = 2;

    return toupper(s[1])^64;
  } else return -1;

  while (k<=max && isxdigit(s[k])) {
    int d = isdigit(s[k]) ? s[k]-'0' : (s[k]|32)-'a'+10;

    if (d>=base) break;
    v = v*base+d;
    k++;
  }
  *len = k;

  return v&255;
}

// Build the replacement text of one s/// match in out (large enough), return
// its length: & and \0-\9 insert text from the match, \n \t and friends,
// \xHH \oNNN \dNNN \cX are characters, \U \L change the case of what
// follows until \E and \u \l change the next character.
static long build_repl(char *out, char *new, regmatch_t *match, char *rline,
  regex_t *reg)
{
  long n = 0;
  int mode = 0, once = 0, off;

  for (off = 0; new[off]; off++) {
    char lit, *src = &lit;
    long slen = 1;

    if (new[off] == '\\') {
      int cc = new[++off]-'0', clen, v;

      if (!new[off]) break;
      if (cc>=0 && cc<=9) {
        if (cc > reg->re_nsub) error_exit("no s//\\%d/", cc);
        if (match[cc].rm_so == -1) continue;
        src = rline+match[cc].rm_so;
        slen = match[cc].rm_eo-match[cc].rm_so;
      } else if (!FLAG(posix) && (new[off]=='U' || new[off]=='L')) {
        mode = new[off];
        continue;
      } else if (!FLAG(posix) && new[off]=='E') {
        mode = once = 0;
        continue;
      } else if (!FLAG(posix) && (new[off]=='u' || new[off]=='l')) {
        once = new[off];
        continue;
      } else if ((v = char_escape(new+off, &clen))>=0) {
        lit = v;
        off += clen-1;
      } else if (!(lit = unescape(new[off]))) lit = new[off];
    } else if (new[off] == '&') {
      src = rline+match[0].rm_so;
      slen = match[0].rm_eo-match[0].rm_so;
    } else lit = new[off];

    // Copy, changing case one character at a time
    while (slen > 0) {
      unsigned wc;
      int cv = once ? once : mode, l = (cv && (*src&0x80)) ? ctowc(&wc, src, slen) : 1, k;

      if (l<1) l = 1, cv = 0;
      if (cv) {
        if (l==1) wc = *src&255;
        wc = (cv=='U' || cv=='u') ? towupper(wc) : towlower(wc);
        if (0<(k = wctoc(out+n, wc))) n += k;
        else {
          memcpy(out+n, src, l);
          n += l;
        }
        once = 0;
      } else {
        memcpy(out+n, src, l);
        n += l;
      }
      src += l;
      slen -= l;
    }
  }

  return n;
}

// Run command (a malloc()ed string) through sh. Returns its output as the
// new line (the old line is freed), or if !replace prints it and returns line.
static char *run_command(char *line, long *len, int replace)
{
  FILE *fp;
  char *out = 0;
  size_t olen = 0;
  int c;

  fflush(0);
  if (!(fp = popen(line, "r"))) {
    perror_msg("popen");

    return line;
  }
  while ((c = fgetc(fp)) != EOF) {
    if (!(olen&255)) out = xrealloc(out, olen+257);
    out[olen++] = c;
  }
  pclose(fp);
  if (!out) out = xmalloc(1);
  if (replace) {
    if (olen && out[olen-1] == '\n') olen--;
    out[olen] = 0;
    free(line);
    *len = olen;

    return out;
  }
  out[olen] = 0;
  *len = olen;

  return out;
}

// Apply pattern to line from input file

// --debug: the program as GNU prints it ("SED PROGRAM:", the commands as
// compiled) and a trace of every cycle.
static char **dbg_text;
static int *dbg_depth, dbg_n;

struct dbgbuf {
  char *s;
  long len;
};

static void dbg_put(struct dbgbuf *b, char *s, long len)
{
  b->s = xrealloc(b->s, b->len+len+1);
  memcpy(b->s+b->len, s, len);
  b->s[b->len += len] = 0;
}

static void dbg_puts(struct dbgbuf *b, char *s)
{
  dbg_put(b, s, strlen(s));
}

static void dbg_printf(struct dbgbuf *b, char *fmt, ...)
{
  va_list va;
  char *s;

  va_start(va, fmt);
  s = xmalloc(vsnprintf(0, 0, fmt, va)+1);
  va_end(va);
  va_start(va, fmt);
  vsprintf(s, fmt, va);
  va_end(va);
  dbg_puts(b, s);
  free(s);
}

// Text as a PATTERN: line shows it: \ doubled, \a \f \n \r \t \v, other
// control characters as \oNNN, the rest as the bytes. slash: also / as \/
static void dbg_esc(struct dbgbuf *b, char *s, long len, int slash)
{
  char *ctl = "\\\a\f\n\r\t\v", *let = "\\afnrtv", *p, buf[8];

  for (; len>0; s++, len--) {
    int c = *s&255;

    if (c && (p = strchr(ctl, c))) sprintf(buf, "\\%c", let[p-ctl]);
    else if (c<32 || c==127) sprintf(buf, "\\o%03o", c);
    else if (slash && c=='/') strcpy(buf, "\\/");
    else *buf = c, buf[1] = 0;
    dbg_puts(b, buf);
  }
}

// An address regex as written: /TEXT/ and its I and M flags
static void dbg_addrre(struct dbgbuf *b, struct sedcmd *c, int i)
{
  dbg_puts(b, "/");
  dbg_esc(b, c->dbgre[i], strlen(c->dbgre[i]), 1);
  dbg_puts(b, "/");
  if (c->dbgf[i]&1) dbg_puts(b, "I");
  if (c->dbgf[i]&2) dbg_puts(b, "M");
}

// The replacement of s as GNU lists it: escapes processed, \1 and & and the
// case changes as written
static void dbg_repl(struct dbgbuf *b, char *new)
{
  int off;

  for (off = 0; new[off]; off++) {
    char buf[8] = {new[off], 0};
    int n = 1;

    if (new[off] == '\\') {
      int cc = new[++off]-'0', clen, v;

      if (!new[off]) break;
      if (cc>=0 && cc<=9) {
        if (cc) n = sprintf(buf, "\\%d", cc);
        else *buf = '&';
      } else if (!FLAG(posix) && strchr("ULEul", new[off]))
        n = sprintf(buf, "\\%c", new[off]);
      else if ((v = char_escape(new+off, &clen))>=0) {
        *buf = v;
        off += clen-1;
      } else if (!(*buf = unescape(new[off]))) *buf = new[off];
    }
    dbg_put(b, buf, n);
  }
}

// y as GNU lists it: in a single byte locale the table of the characters that
// change, in order of the byte values, in UTF-8 the strings as written
static void dbg_y(struct dbgbuf *b, char *from, char *to)
{
  unsigned char map[256] = {0};
  char seen[256] = {0}, *t;
  int i;

  if (locale_is_utf8()) {
    dbg_puts(b, from);
    dbg_puts(b, "/");
    dbg_puts(b, to);
    return;
  }
  for (i = 0; from[i] && to[i]; i++) {
    if (!seen[from[i]&255]) map[from[i]&255] = to[i];
    seen[from[i]&255] = 1;
  }
  t = xmalloc(257);
  for (i = 0; i<256; i++) if (seen[i] && map[i]!=i) *t = i, dbg_put(b, t, 1);
  dbg_puts(b, "/");
  for (i = 0; i<256; i++) if (seen[i] && map[i]!=i) *t = map[i], dbg_put(b, t, 1);
  free(t);
}

// The text GNU prints for a command (NULL for v, which GNU does not list)
static char *dbg_format(struct sedcmd *c)
{
  struct dbgbuf b = {0};
  char *s, *cmd = (char *)c, op = c->c;
  int i;

  if (op == 'v') return 0;
  for (i = 0; i<2; i++) {
    long l = c->lmatch[i];

    if (!(l || c->dbgre[i] || (!i && (c->zero || c->step)))) break;
    if (i) dbg_puts(&b, ",");
    if (c->dbgre[i]) dbg_addrre(&b, c, i);
    else if (l==-1) dbg_puts(&b, "$");
    else if (i && c->mult) dbg_printf(&b, "~%ld", c->mult);
    else if (i && l<-1) dbg_printf(&b, "+%ld", -2-l);
    else {
      dbg_printf(&b, "%ld", l);
      if (!i && c->step) dbg_printf(&b, "~%ld", c->step);
    }
  }
  i = b.len;
  if (c->not) dbg_puts(&b, "!");
  if (i) dbg_puts(&b, " ");

  s = c->arg1 ? cmd+c->arg1 : "";
  if (op == 's') {
    long n = c->sflags>>SFLAG_COUNT;

    dbg_puts(&b, "s/");
    if (c->dbgre[2]) dbg_esc(&b, c->dbgre[2], strlen(c->dbgre[2]), 1);
    dbg_puts(&b, "/");
    dbg_repl(&b, cmd+c->arg2);
    dbg_puts(&b, "/");
    if (c->sflags&SFLAG_i) dbg_puts(&b, "i");
    if (c->sflags&SFLAG_M) dbg_puts(&b, "m");
    if (c->sflags&SFLAG_g) dbg_puts(&b, "g");
    if (c->sflags&SFLAG_e) dbg_puts(&b, "e");
    if (c->sflags&SFLAG_p) dbg_puts(&b, "p");
    if (n) dbg_printf(&b, "%ld", n);
    if (c->w) dbg_printf(&b, "w%s", cmd+c->w+5);
  } else if (op == 'y') {
    dbg_puts(&b, "y/");
    dbg_y(&b, s, cmd+c->arg2);
    dbg_puts(&b, "/");
  } else if (strchr("aic", op)) dbg_printf(&b, "%c\\%s\n", op, s);
  else if (op == 'e') dbg_printf(&b, "e %s%s", s, *s ? "\n" : "");
  else if (op == 'w' || op == 'W') dbg_printf(&b, "%c%s", op, cmd+c->w+5);
  else if (op == 'r' || op == 'R') dbg_printf(&b, "%c %s", op, s);
  else if (strchr("btTqQ", op)) dbg_printf(&b, "%c%s%s", op, *s ? " " : "", s);
  else if (op == ':') dbg_printf(&b, ":%s", s);
  else if (op == 'l' && c->arg2) dbg_printf(&b, "l %d", c->arg2-1);
  else dbg_put(&b, &op, 1);

  return b.s;
}

static void dbg_print_program(void)
{
  int i;

  puts("SED PROGRAM:");
  for (i = 0; i<dbg_n; i++) printf("  %*s%s\n", 2*dbg_depth[i], "", dbg_text[i]);
  fflush(stdout);
}

// The trace indents by the blocks entered so far, which a command that leaves
// a block (d, b) does not undo: the same as GNU
static void dbg_command(struct sedcmd *command)
{
  static int depth;

  if (command->dbgi<0) return;
  if (command->c == '}' && depth>0) depth--;
  printf("COMMAND: %*s%s\n", 2*depth, "", dbg_text[command->dbgi]);
  fflush(stdout);
  if (command->c == '{') depth++;
}

// PATTERN: and HOLD: lines
static void dbg_line(char *label, char *line, long len)
{
  struct dbgbuf b = {0};

  dbg_esc(&b, line, len, 0);
  printf("%s%s\n", label, b.s ? : "");
  free(b.s);
  fflush(stdout);
}

// MATCHED REGEX REGISTERS: the first match of an s command
static void dbg_regs(regex_t *reg, char *line, regmatch_t *match)
{
  int i;

  puts("MATCHED REGEX REGISTERS");
  for (i = 0; i<=reg->re_nsub && i<255; i++) {
    if (match[i].rm_so == -1) break;
    printf("  regex[%d] = %d-%d '", i, (int)match[i].rm_so, (int)match[i].rm_eo);
    fwrite(line+match[i].rm_so, 1, match[i].rm_eo-match[i].rm_so, stdout);
    puts("'");
  }
  fflush(stdout);
}

static void sed_line(char **pline, long plen)
{
  struct append {
    struct append *next, *prev;
    int file;
    char *str;
  } *append = 0;
  char *line;
  long len;
  struct sedcmd *command;
  int eol = 0, tea = 0, noeoc = 0;

  if (FLAG(tarxform)) {
    if (!pline) return;

    line = *pline;
    len = plen;
    *pline = 0;
    pline = 0;
  } else {
    line = TT.nextline;
    len = TT.nextlen;

    // Ignore EOF for all files before last unless -i or -s
    if (!pline && !FLAG(i) && !FLAG(s)) return;

    // Grab next line for deferred processing (EOF detection: we get a NULL
    // pline at EOF to flush last line). Note that only end of _last_ input
    // file matches $ (unless we're doing -i).
    TT.nextline = 0;
    TT.nextlen = 0;
    if (pline) {
      TT.nextline = *pline;
      TT.nextlen = plen;
      *pline = 0;
    }
  }

  if (!line || !len) return;
  if (line[len-1] == TT.delim) line[--len] = eol++;
  if (FLAG(tarxform) && len) {
    TT.xftype = line[--len];
    line[len] = 0;
  }
  TT.count++;
  if (FLAG(debug)) {
    // (a line read by N continues the cycle)
    if (!TT.restart) {
      printf("INPUT:   '%s' line %ld\n", TT.fname && strcmp(TT.fname, "-") ?
        TT.fname : "STDIN", TT.count);
      fflush(stdout);
    }
    dbg_line("PATTERN: ", line, len);
  }

  // To prevent N as last command from restarting script, we added 1 to restart
  // so we'd use it here even when NULL. Alas, compilers that think C has
  // references instead of pointers assume ptr-1 can never be NULL (demonstrably
  // untrue) and inappropriately dead code eliminate, so use LP64 math until
  // we get a -fpointers-are-not-references compiler option.
  command = (void *)(TT.restart ? ((unsigned long)TT.restart)-1
    : (unsigned long)TT.pattern);
  TT.restart = 0;

  while (command) {
    char *str, c = command->c;

    if (FLAG(debug) && line) dbg_command(command);

    // Have we got a line or regex matching range for this rule?
    if (*command->lmatch || *command->rmatch || command->step || command->zero) {
      int miss = 0;
      long lm;

      // In a match that might end?
      if (command->hit) {
        if (!(lm = command->lmatch[1])) {
          if (!command->rmatch[1]) command->hit = 0;
          else {
            void *rm = get_regex(command, command->rmatch[1]);

            // regex match end includes matching line, so defer deactivation
            if (line && !regexec0(rm, line, len, 0, 0, 0)) miss = 1;
          }
        } else if (lm > 0 && lm < TT.count) command->hit = 0;
        else if (lm < -1 && TT.count == command->hit+(-lm-1)) command->hit = 0;

      // Start a new match?
      } else {
        if (command->zero) {
          // 0,/regex/ only starts before the first line
        } else if (command->step) {
          if (TT.count >= *command->lmatch
            && !((TT.count-*command->lmatch)%command->step))
              command->hit = TT.count;
        } else if (!(lm = *command->lmatch)) {
          void *rm = get_regex(command, *command->rmatch);

          if (line && !regexec0(rm, line, len, 0, 0, 0))
            command->hit = TT.count;
        } else if (lm == TT.count || (lm == -1 && !pline))
          command->hit = TT.count;

        // addr,~N ends at the next multiple of N after addr (also when addr
        // is one): same as addr,+X
        if (command->hit==TT.count && command->mult)
          command->lmatch[1] = -2-(command->mult-TT.count%command->mult);

        if (!command->lmatch[1] && !command->rmatch[1]) miss = 1;
      }

      // Didn't match?
      lm = !(command->not^!!command->hit);

      // Deferred disable from regex end match
      if (miss || command->lmatch[1] == TT.count) command->hit = 0;

      if (lm) {
        // Handle skipping curly bracket command group
        if (c == '{') {
          int curly = 1;

          while (curly) {
            command = command->next;
            if (command->c == '{') curly++;
            if (command->c == '}') curly--;
          }
          if (FLAG(debug) && line) dbg_command(command);
        }
        command = command->next;
        continue;
      }
    }

    // A deleted line can still update line match state for later commands
    if (!line) {
      command = command->next;
      continue;
    }

    // Process command

    if (c=='a' || c=='r') {
      struct append *a = xzalloc(sizeof(struct append));
      if (command->arg1) a->str = command->arg1+(char *)command;
      a->file = c=='r';
      dlist_add_nomalloc((void *)&append, (void *)a);
    } else if (c=='b' || c=='t' || c=='T') {
      int t = tea;

      if (c != 'b') tea = 0;
      if (c=='b' || t^(c=='T')) {
        if (!command->arg1) break;
        str = command->arg1+(char *)command;
        for (command = (void *)TT.pattern; command; command = command->next)
          if (command->c == ':' && !strcmp(command->arg1+(char *)command, str))
            break;
        if (!command) error_exit("no :%s", str);
        if (FLAG(debug)) dbg_command(command);
      }
    } else if (c=='c') {
      str = command->arg1+(char *)command;
      if (!command->hit) emit(str, strlen(str), 1);
      free(line);
      line = 0;
      continue;
    } else if (c=='d') {
      free(line);
      line = 0;
      continue;
    } else if (c=='D') {
      int found = 0;

      // Delete up to \n or end of buffer
      str = line;
      while ((str-line)<len) if (*(str++) == TT.delim) {
        found = 1;
        break;
      }
      len -= str - line;
      memmove(line, str, len);

      // if "delete" blanks line, disable further processing
      // otherwise trim and restart script (--debug: no end of cycle line
      // when there was no newline to delete up to)
      if (!len) {
        noeoc = !found;
        free(line);
        line = 0;
      } else {
        line[len] = 0;
        command = (void *)TT.pattern;
        if (FLAG(debug)) dbg_line("PATTERN: ", line, len);
      }
      continue;
    } else if (c=='g') {
      free(line);
      line = xmemdup(TT.remember, TT.rememberlen+1);
      len = TT.rememberlen;
    } else if (c=='G') {
      line = xrealloc(line, len+TT.rememberlen+2);
      line[len++] = TT.delim;
      memcpy(line+len, TT.remember, TT.rememberlen);
      line[len += TT.rememberlen] = 0;
    } else if (c=='h') {
      free(TT.remember);
      TT.remember = xstrdup(line);
      TT.rememberlen = len;
    } else if (c=='H') {
      TT.remember = xrealloc(TT.remember, TT.rememberlen+len+2);
      TT.remember[TT.rememberlen++] = TT.delim;
      memcpy(TT.remember+TT.rememberlen, line, len);
      TT.remember[TT.rememberlen += len] = 0;
    } else if (c=='i') {
      str = command->arg1+(char *)command;
      emit(str, strlen(str), 1);
    } else if (c=='l') {
      int i, x, off, width = command->arg2 ? command->arg2-1
        : TT.l ? TT.l : 70;
      char esc[8];

      // Lines are cut so that with the \ they are width characters long,
      // width 0 or 1 never cuts.
      if (width > sizeof(toybuf)-16) width = sizeof(toybuf)-16;
      for (i = off = 0; i<len; i++) {
        int el;

        x = stridx("\\\a\b\f\r\t\v\n", line[i]);
        if (x != -1) {
          esc[0] = '\\';
          esc[1] = "\\abfrtvn"[x];
          el = 2;
        } else if (isascii(line[i]) && isprint(line[i])) {
          esc[0] = line[i];
          el = 1;
        } else el = sprintf(esc, "\\%03o", (unsigned char)line[i]);

        if (width>1 && off+el > width-1) {
          toybuf[off++] = '\\';
          emit(toybuf, off, 1);
          off = 0;
        }
        memcpy(toybuf+off, esc, el);
        off += el;
      }
      toybuf[off++] = '$';
      emit(toybuf, off, 1);
    } else if (c=='n') {
      // The +1 forces restart processing even when next is null
      TT.restart = (void *)(((unsigned long)command->next)+1);

      break;
    } else if (c=='N') {
      // Can't just grab next line because we could have multiple N and
      // we need to actually read ahead to get N;$p EOF detection right.
      if (pline) {
        // The +1 forces restart processing even when  next is null
        TT.restart = (void *)(((unsigned long)command->next)+1);
        extend_string(&line, TT.nextline, len, -TT.nextlen);
        free(TT.nextline);
        TT.nextline = line;
        TT.nextlen += len + 1;
        line = 0;

      // --posix: N on the last line deletes the pattern space
      } else if (FLAG(posix)) {
        free(line);
        line = 0;
      }

      // Pending append goes out right after N
      goto done;
    } else if (c=='p' || c=='P') {
      char *l = (c=='P') ? strchr(line, TT.delim) : 0;

      if (emit(line, l ? l-line : len, eol)) break;
    } else if (c=='q' || c=='Q') {
      if (pline) *pline = (void *)1;
      free(TT.nextline);
      if (!toys.exitval && command->arg1)
        toys.exitval = atoi(command->arg1+(char *)command);
      TT.nextline = 0;
      TT.nextlen = 0;
      if (c=='Q') line = 0;
      noeoc = 1;

      break;
    } else if (c=='s') {
      char *rline = line, *new = command->arg2 + (char *)command, *l2 = 0;
      regmatch_t *match = (void *)toybuf;
      regex_t *reg = get_regex(command, command->arg1);
      int mflags = 0, count = 0, l2used = 0, zmatch = 1, l2l = len, l2old = 0,
        bonk = 0, mlen, off, newlen, first = FLAG(debug), nmatch = 10;
      char *rep;

      // --debug shows all the registers
      if (first && reg->re_nsub >= nmatch)
        nmatch = reg->re_nsub < 255 ? reg->re_nsub+1 : 255;

      // Skip suppressed --tarxform types
      if (TT.xftype && (command->sflags & (SFLAG_R<<stridx("rsh", TT.xftype))));

      // Loop finding match in remaining line (up to remaining len)
      else while (!regexec0(reg, rline, len-(rline-line), nmatch, match, mflags)) {
        mlen = match[0].rm_eo-match[0].rm_so;

        // --debug: the registers of the first match
        if (first) dbg_regs(reg, line, match);
        first = 0;

        // xform matches ending in / aren't allowed to match entire line
        if ((command->sflags & SFLAG_slash) && mlen==len) {
          while (len && ++bonk && line[--len]=='/');
          continue;
        }

        mflags = REG_NOTBOL;

        // Zero length matches don't count immediately after a previous match
        if (!mlen && !zmatch) {
          if (rline-line == len) break;
          if (l2) l2[l2used++] = *rline++;
          zmatch++;
          continue;
        } else zmatch = 0;

        // If we're replacing only a specific match, skip if this isn't it
        off = command->sflags>>SFLAG_COUNT;
        if (off && ++count < off) {
          if (l2) memcpy(l2+l2used, rline, match[0].rm_eo);
          l2used += match[0].rm_eo;
          rline += match[0].rm_eo;

          continue;
        }
        // The fact getline() can allocate unbounded amounts of memory is
        // a bigger issue, but while we're here check for integer overflow
        if (match[0].rm_eo > INT_MAX) perror_exit(0);

        // newlen = strlen(new) but with \1 and & and printf escapes. First
        // measure the most it can be, then build it (case changes with
        // \U \L \u \l \E can make characters longer).
        for (off = newlen = 0; new[off]; off++) {
          int cc = -1;

          if (new[off] == '&') cc = 0;
          else if (new[off] == '\\') cc = new[++off] - '0';
          if (cc < 0 || cc > 9) {
            newlen++;
            continue;
          }
          newlen += match[cc].rm_eo-match[cc].rm_so;
        }
        rep = xmalloc(newlen*3+16);
        newlen = build_repl(rep, new, match, rline, reg);

        // Copy changed data to new string

        // Adjust allocation size of new string, copy data we know we'll keep
        l2l += newlen-mlen;
        if ((mlen = l2l|0xfff) > l2old) {
          l2 = xrealloc(l2, ++mlen);
          if (l2used && !l2old) memcpy(l2, rline-l2used, l2used);
          l2old = mlen;
        }
        if (match[0].rm_so) {
          memcpy(l2+l2used, rline, match[0].rm_so);
          l2used += match[0].rm_so;
        }

        // copy in new replacement text
        memcpy(l2+l2used, rep, newlen);
        free(rep);
        l2used += newlen;
        rline += match[0].rm_eo;

        if (!(command->sflags & SFLAG_g)) break;
      }
      len += bonk;

      // If we made any changes, finish off l2 and swap it for line
      if (l2) {
        // grab trailing unmatched data and null terminator, swap with original
        mlen = len-(rline-line);
        memcpy(l2+l2used, rline, mlen+1);
        len = l2used + mlen;
        free(line);
        line = l2;
      }

      if (mflags && (command->sflags & SFLAG_e)) {
        line = run_command(line, &len, 1);
      }
      if (mflags) {
        if (command->sflags & SFLAG_p) emit(line, len, eol);

        tea = 1;
        if (command->w) goto writenow;
      }
    } else if (c=='w' || c=='W') {
      int fd, noeol;
      char *name;
      long wlen;

writenow:
      if (FLAG(tarxform)) error_exit("tilt");

      // W writes up to the first newline
      wlen = len;
      if (c=='W') {
        char *nl = memchr(line, TT.delim, len);

        if (nl) wlen = nl-line;
      }

      // Swap out emit() context
      fd = TT.fdout;
      noeol = TT.noeol;

      // We save filehandle and newline status before filename
      name = command->w + (char *)command;
      memcpy(&TT.fdout, name, 4);
      name += 4;
      TT.noeol = *(name++);

      // write, then save/restore context
      if (emit(line, wlen, eol))
        perror_exit("w '%s'", command->arg1+(char *)command);
      *(--name) = TT.noeol;
      TT.noeol = noeol;
      TT.fdout = fd;
    } else if (c=='x') {
      long swap = TT.rememberlen;

      str = TT.remember;
      TT.remember = line;
      line = str;
      TT.rememberlen = len;
      len = swap;
    } else if (c=='y') {
      char *from, *to = (char *)command, *out = xmalloc(len*4+1);
      int i, o = 0;

      from = to+command->arg1;
      to += command->arg2;

      // Characters (as the locale defines them) of the first string map to
      // the same position in the second
      for (i = 0; i<len; ) {
        unsigned wc;
        int l = ctowc(&wc, line+i, len-i), k;
        char *f = from, *t = to;

        if (l<1) l = 1;
        for (;;) {
          unsigned fc;
          int fl, tl;

          if (!*f) break;
          if ((fl = ctowc(&fc, f, 4))<1) fl = 1, fc = *f&255;
          if ((tl = ctowc(&wc, t, 4))<1) tl = 1;
          if (fl == l && !memcmp(f, line+i, l)) {
            memcpy(out+o, t, tl);
            o += tl;
            break;
          }
          f += fl;
          t += tl;
        }
        if (!*f) {
          for (k = 0; k<l; k++) out[o++] = line[i+k];
        }
        i += l;
      }
      out[o] = 0;
      free(line);
      line = out;
      len = o;
    } else if (c=='=') {
      sprintf(toybuf, "%ld", TT.count);
      if (emit(toybuf, strlen(toybuf), 1)) break;
    } else if (c=='z') {
      len = *line = 0;
    } else if (c=='F') {
      int i;

      // (emit() writes the newline after the string, so it can't be const)
      str = xstrdup(TT.fname);
      i = emit(str, strlen(str), 1);
      free(str);
      if (i) break;
    } else if (c=='R') {
      struct rfile *rf;
      char *rl = 0;
      size_t rn = 0;

      str = command->arg1+(char *)command;
      for (rf = TT.rfiles; rf && strcmp(rf->name, str); rf = rf->next);
      if (!rf) {
        rf = xzalloc(sizeof(struct rfile));
        rf->name = str;
        rf->fp = fopen(str, "r");
        rf->next = TT.rfiles;
        TT.rfiles = rf;
      }
      if (rf->fp && getline(&rl, &rn, rf->fp)>0) {
        struct append *a = xzalloc(sizeof(struct append));

        rl[strcspn(rl, "\n")] = 0;
        a->str = rl;
        dlist_add_nomalloc((void *)&append, (void *)a);
      } else free(rl);
    } else if (c=='e') {
      long olen;

      if (command->arg1) {
        char *o = run_command(command->arg1+(char *)command, &olen, 0);

        if (TT.noeol) xwrite(TT.fdout, &TT.delim, 1);
        TT.noeol = 0;
        writeall(TT.fdout, o, olen);
        free(o);
      } else line = run_command(line, &len, 1);
    }

    if (FLAG(debug) && line) {
      if (strchr("synGxz", c)) dbg_line("PATTERN: ", line, len);
      if (strchr("ghHx", c)) dbg_line("HOLD:    ", TT.remember, TT.rememberlen);
    }
    command = command->next;
  }

done:
  if (FLAG(debug) && !TT.restart && !noeoc) {
    puts("END-OF-CYCLE:");
    fflush(stdout);
  }
  if (line && !FLAG(n)) emit(line, len, eol);

  // TODO: should "sed -z ax" use \n instead of NUL?
  if (dlist_terminate(append)) while (append) {
    struct append *a = append->next;

    if (append->file) {
      int fd = open(append->str, O_RDONLY);

      // Force newline if noeol pending
      if (fd != -1) {
        if (TT.noeol) xwrite(TT.fdout, &TT.delim, 1);
        TT.noeol = 0;
        xsendfile(fd, TT.fdout);
        close(fd);
      }
    } else if (append->str) emit(append->str, strlen(append->str), 1);
    else emit(line, 0, 0);
    free(append);
    append = a;
  }
  free(line);

  if (TT.tarxlen) {
    dprintf(TT.fdout, "%08x", --TT.tarxlen);
    writeall(TT.fdout, TT.tarxform, TT.tarxlen);
    TT.tarxlen = 0;
  }
}

// Backup file name for -i'pattern*': each * becomes the file's name
static char *backup_path(char *name, char *suffix)
{
  char *b = getbasename(name), *res = xstrdup(""), *seg, *next, *copy, *s;

  for (seg = copy = xstrdup(suffix); ; seg = next+1) {
    next = strchr(seg, '*');
    if (next) *next = 0;
    s = xmprintf("%s%s%s", res, seg, next ? b : "");
    free(res);
    res = s;
    if (!next) break;
  }
  free(copy);
  if (strchr(res, '/')) return res;

  // next to the file
  if ((b = strrchr(name, '/'))) {
    s = xmprintf("%.*s/%s", (int)(b-name), name, res);
    free(res);
    res = s;
  }

  return res;
}

// Callback called on each input file
static void do_sed_file(int fd, char *name)
{
  char *tmp, *s, *real = 0;

  TT.fname = fd ? name : "-";
  if (FLAG(i)) {
    if (!fd) return error_msg("-i on stdin");

    // --follow-symlinks edits the file a symlink points to
    if (FLAG(follow_symlinks) && (real = realpath(name, 0))) name = real;
    TT.fdout = copy_tempfile(fd, name, &tmp);
  }
  if (FLAG(i) || FLAG(s)) {
    struct sedcmd *command;

    TT.count = 0;
    for (command = (void *)TT.pattern; command; command = command->next)
      command->hit = command->zero;
  }
  do_lines(fd, TT.delim, sed_line);
  if (FLAG(i)) {
    if (TT.i && *TT.i) {
      // An * in the suffix is the file name, with a / in the result it's a
      // path, otherwise the backup is next to the file.
      if (strchr(TT.i, '*')) {
        s = backup_path(name, TT.i);
        xrename(name, s);
        free(s);
      } else {
        xrename(name, s = xmprintf("%s%s", name, TT.i));
        free(s);
      }
    }
    replace_tempfile(-1, TT.fdout, &tmp);
    TT.fdout = 1;
    free(real);
  }
  if (FLAG(i) || FLAG(s)) {
    TT.nextline = 0;
    TT.nextlen = TT.noeol = 0;
  }
}

// Set while parsing a regex: \b is a word boundary there, not a backspace
static int rx_mode;

// Copy chunk of string between two delimiters, converting printf escapes.
// returns processed copy of string (0 if error), *pstr advances to next
// unused char. if delim (or *delim) is 0 uses/saves starting char as delimiter
// if regxex, ignore delimiter in [ranges]
static char *unescape_delimited_string(char **pstr, char *delim)
{
  char *to, *from, mode = 0, d;

  // Grab leading delimiter (if necessary), allocate space for new string
  from = *pstr;
  if (!delim || !*delim) {
    if (!(d = *(from++))) return 0;
    if (d == '\\') d = *(from++);
    if (!d || d == '\\') return 0;
    if (delim) *delim = d;
  } else d = *delim;
  to = delim = xmalloc(strlen(*pstr)+1);

  while (mode || *from != d) {
    if (!*from) return 0;

    // delimiter in regex character range doesn't count
    if (*from == '[') {
      if (!mode) {
        mode = ']';
        if (from[1]=='-' || from[1]==']') *(to++) = *(from++);
      } else if (mode == ']' && strchr(".=:", from[1])) {
        *(to++) = *(from++);
        mode = *from;
      }
    } else if (*from == mode) {
      if (mode == ']') mode = 0;
      else {
        *(to++) = *(from++);
        mode = ']';
      }
    // Length 1 range (X-X with same X) is "undefined" and makes regcomp err,
    // but the perl build does it, so we need to filter it out.
    } else if (mode && *from == '-' && from[-1] == from[1]) {
      from+=2;
      continue;
    } else if (*from == '\\') {
      if (!from[1]) return 0;

      // Check escaped end delimiter before printf style escapes.
      if (from[1] == d) from++;
      else if (from[1]=='\\') *(to++) = *(from++);
      else {
        int clen, v = mode ? -1 : char_escape(from+1, &clen);
        char c = (rx_mode && from[1]=='b') ? 0 : unescape(from[1]);

        // \x41 style characters
        if (v>=0) {
          *(to++) = v;
          from += clen+1;
          continue;
        }

        if (c) {
          *(to++) = c;
          from+=2;
          continue;
        } else if (!mode) *(to++) = *(from++);
      }
    }
    *(to++) = *(from++);
  }
  *to = 0;
  *pstr = from+1;

  return delim;
}

// Where the parser is, for error messages: -e expression #N, char M (at is the
// last character read) or file NAME line N
static char *perr_base, *perr_file;
static long perr_line, perr_expr;

static void perr(char *at, char *fmt, ...)
{
  va_list va;
  char *msg;

  va_start(va, fmt);
  msg = xmalloc(vsnprintf(0, 0, fmt, va)+1);
  va_end(va);
  va_start(va, fmt);
  vsprintf(msg, fmt, va);
  va_end(va);
  if (perr_file) error_exit("file %s line %ld: %s", perr_file, perr_line, msg);
  error_exit("-e expression #%ld, char %ld: %s", perr_expr, at-perr_base+1, msg);
}

// --posix: in a BRE \+ \? \| and \s \S \w \W \b \B \< \> \` \' are the
// characters after the backslash (not in a bracket expression)
static void posix_bre(char *s)
{
  char *to = s;

  while (*s) {
    if (*s == '[') {
      *to++ = *s++;
      if (*s == '^') *to++ = *s++;
      if (*s == ']') *to++ = *s++;
      while (*s && *s != ']') {
        if (*s == '[' && s[1] && strchr(".:=", s[1])) {
          char d = s[1];

          *to++ = *s++;
          *to++ = *s++;
          while (*s && !(*s == d && s[1] == ']')) *to++ = *s++;
          if (*s) *to++ = *s++;
        }
        if (*s) *to++ = *s++;
      }
      if (*s) *to++ = *s++;
    } else if (*s == '\\' && s[1]) {
      if (strchr("+?|sSwWbB<>`'", s[1])) s++;
      else *to++ = *s++;
      *to++ = *s++;
    } else *to++ = *s++;
  }
  *to = 0;
}

// y strings: \\ is one backslash
static void y_unslash(char *s)
{
  char *to = s;

  for (; *s; s++) {
    if (*s == '\\' && s[1] == '\\') s++;
    *to++ = *s;
  }
  *to = 0;
}

// Translate pattern strings into command structures. Each command structure
// is a single allocation (which requires some math and remalloc at times).
static void parse_pattern(char **pline, long len)
{
  struct sedcmd *command = (void *)TT.pattern;
  char *line, *reg, c, *errstart;
  int i;

  line = errstart = pline ? *pline : "";
  if (len && line[len-1]=='\n') line[--len] = 0;
  perr_base = line;
  if (pline && perr_file) perr_line++;

  // A script starting with the line "#n" is the same as -n
  if (!TT.gotscript++ && pline && line[0]=='#' && line[1]=='n'
    && (!line[2] || line[2]=='\n')) toys.optflags |= FLAG_n;

  // Append this line to previous multiline command? (hit indicates type.)
  // During parsing "hit" stores data about line continuations, but in
  // sed_line() it means the match range attached to this command
  // is active, so processing the continuation must zero it again.
  if (command && command->prev->hit) {
    // Remove half-finished entry from list so remalloc() doesn't confuse it
    TT.pattern = TT.pattern->prev;
    command = dlist_pop(&TT.pattern);
    c = command->c;
    reg = (char *)command;
    reg += command->arg1 + strlen(reg + command->arg1);

    // Resume parsing for 'a' or 's' command. (Only two that can do this.)
    // TODO: using 256 to indicate 'a' means our s/// delimiter can't be
    // a unicode character.
    if (command->hit < 256) goto resume_s;
    else goto resume_a;
  }

  // Loop through commands in this line.

  command = 0;
  for (;;) {
    if (command) dlist_add_nomalloc(&TT.pattern, (void *)command);

    // If there's no more data on this line, return.
    for (;;) {
      while (isspace(*line) || *line == ';') line++;
      if (*line == '#') while (*line && *line != '\n') line++;
      else break;
    }
    if (!*line) return;

    if (FLAG(tarxform) && strstart(&line, "flags=")) {
      TT.xflags = 7;
      while (0<=(i = stridx("rRsShH", *line))) {
        if (i&1) TT.xflags |= 1<<(i>>1);
        else TT.xflags &= ~(1<<(i>>1));
        line++;
      }
      continue;
    }

    // Start by writing data into toybuf.

    errstart = line;
    memset(toybuf, 0, sizeof(struct sedcmd));
    command = (void *)toybuf;
    reg = toybuf + sizeof(struct sedcmd);

    // Parse address range (if any)
    for (i = 0; i < 2; i++) {
      if (*line == ',') line++;
      else if (i) break;

      if (i && FLAG(posix) && strchr("+~", *line) && isdigit(line[1]))
        perr(line, "unexpected `,'");
      if (i && *line == '+' && isdigit(line[1])) {
        line++;
        command->lmatch[i] = -2-strtol(line, &line, 0);
      } else if (i && *line == '~' && isdigit(line[1])) {
        command->mult = strtol(line+1, &line, 0);
        if (command->mult) command->lmatch[i] = -2;
        else command->lmatch[i] = command->lmatch[0];
      } else if (isdigit(*line)) {
        command->lmatch[i] = strtol(line, &line, 0);
        if (!i && *line == '~' && isdigit(line[1])) {
          if (FLAG(posix)) {
            if (!command->lmatch[0]) perr(line, "invalid usage of line address 0");
            perr(line, "unknown command: `~'");
          }
          command->step = strtol(line+1, &line, 0);
          if (!command->step) command->step = 0;
        } else if (!i && !command->lmatch[0]) command->zero = 1;
      } else if (*line == '$') {
        command->lmatch[i] = -1;
        line++;
      } else if (*line == '/' || *line == '\\') {
        char *s = line;

        int rflags = REG_EXTENDED*FLAG(r);

        rx_mode = 1;
        s = unescape_delimited_string(&line, 0);
        rx_mode = 0;
        if (!s) goto error;
        for (; !FLAG(posix); line++) {
          if (*line == 'I') rflags |= REG_ICASE;
          else if (*line == 'M') rflags |= REG_NEWLINE;
          else break;
        }
        if (FLAG(debug)) {
          command->dbgre[i] = xstrdup(s);
          command->dbgf[i] = (rflags&REG_ICASE ? 1 : 0)+(rflags&REG_NEWLINE ? 2 : 0);
        }
        if (!*s) command->rmatch[i] = 0;
        else {
          if (FLAG(posix) && !(rflags&REG_EXTENDED)) posix_bre(s);
          xregcomp((void *)reg, s, rflags);
          command->rmatch[i] = reg-toybuf;
          reg += sizeof(regex_t);
        }
        free(s);
      } else break;
    }
    if (command->zero && (!command->rmatch[1] || i<2))
      error_exit("invalid usage of line address 0");

    while (isspace(*line)) line++;
    if (!*line) break;

    if (*line == '!') {
      command->not = 1;
      line++;
    }
    while (isspace(*line)) line++;
    if (!*line) break;

    c = command->c = *(line++);
    if (FLAG(posix) && strchr("eFzv", c))
      perr(line-1, "unknown command: `%c'", c);
    if (strchr("}:", c) && i) break;
    if (strchr("aiqQr=", c) && i>1) break;

    // Allocate memory and copy out of toybuf now that we know how big it is
    command = xmemdup(toybuf, reg-toybuf);
    reg = (reg-toybuf) + (char *)command;

    // Parse arguments by command type
    if (c == '{') TT.nextlen++;
    else if (c == '}') {
      if (!TT.nextlen--) break;
    } else if (c == 's') {
      char *end, delim = 0;
      int flags;

      // s/pattern/replacement/flags

      // line continuations use arg1 (back at the start of the function),
      // so let's fill out arg2 first (since the regex part can't be multiple
      // lines) and swap them back later.

      // get pattern (just record, we parse it later)
      command->arg2 = reg - (char *)command;
      rx_mode = 1;
      TT.remember = unescape_delimited_string(&line, &delim);
      rx_mode = 0;
      if (!TT.remember) goto error;

      reg += sizeof(regex_t);
      command->arg1 = reg-(char *)command;
      command->hit = delim;
resume_s:
      // get replacement - don't replace escapes yet because \1 and \& need
      // processing later, after we replace \\ with \ we can't tell \\1 from \1
      end = line;
      while (*end != command->hit) {
        if (!*end) goto error;
        if (*end++ == '\\') {
          if (!*end || *end == '\n') {
            end[-1] = '\n';
            break;
          }
          end++;
        }
      }

      reg = extend_string((void *)&command, line, reg-(char *)command,end-line);
      line = end;
      // line continuation? (note: '\n' can't be a valid delim).
      if (*line == command->hit) command->hit = 0;
      else {
        if (!*line) continue;
        reg--;
        line++;
        goto resume_s;
      }

      // swap arg1/arg2 so they're back in order arguments occur.
      i = command->arg1;
      command->arg1 = command->arg2;
      command->arg2 = i;
      command->sflags = TT.xflags*SFLAG_R;

      // get flags
      for (line++; *line; line++) {
        long l;

        if (isspace(*line) && *line != '\n') continue;
        if (0 <= (l = stridx("igpx", *line))) command->sflags |= 1<<l;
        else if (*line == 'I') command->sflags |= 1<<0;
        else if (*line == 'e') command->sflags |= SFLAG_e;
        else if (*line == 'M' || *line == 'm') command->sflags |= SFLAG_M;
        else if (FLAG(tarxform) && 0 <= (l = stridx("RSH", *line)))
          command->sflags |= SFLAG_R<<l;
        // Given that the default is rsh all enabled... why do these exist?
        else if (FLAG(tarxform) && 0 <= (l = stridx("rsh", *line)))
          command->sflags &= ~(SFLAG_R<<l);
        else if (!(command->sflags>>SFLAG_COUNT)
          && 0<(l = strtol(line, &line, 10))) {
          command->sflags |= l << SFLAG_COUNT;
          line--;
        } else break;
      }
      flags = (FLAG(r) || (command->sflags & SFLAG_x)) ? REG_EXTENDED : 0;
      if (command->sflags & SFLAG_i) flags |= REG_ICASE;
      if (command->sflags & SFLAG_M) flags |= REG_NEWLINE;
      if (FLAG(sandbox) && (command->sflags & SFLAG_e || *line == 'w'))
        error_exit("-e expression #1, char 1: e/r/w commands disabled in sandbox mode");

      // We deferred actually parsing the regex until we had the s///i flag
      // allocating the space was done by extend_string() above
      if (FLAG(debug)) command->dbgre[2] = xstrdup(TT.remember);
      if (!*TT.remember) command->arg1 = 0;
      else {
        if (FLAG(posix) && !(flags&REG_EXTENDED)) posix_bre(TT.remember);
        xregcomp((void *)(command->arg1+(char *)command), TT.remember, flags);
        if (FLAG(tarxform) && TT.remember[strlen(TT.remember)-1]=='/')
          command->sflags |= SFLAG_slash;
      }
      free(TT.remember);
      TT.remember = 0;
      if (*line == 'w') {
        line++;
        goto writenow;
      }
    } else if (c == 'w' || c == 'W') {
      int fd, delim;
      char *cc;

      // Since s/// uses arg1 and arg2, and w needs a persistent filehandle and
      // eol status, and to retain the filename for error messages, we'd need
      // to go up to arg5 just for this. Compromise: dynamically allocate the
      // filehandle and eol status.

writenow:
      while (isspace(*line)) line++;
      if (!*line) goto error;
      for (cc = line; *cc && *cc != '\n'; cc++)
        if (*cc == '\\' && cc[1] == ';') break;
      delim = *cc;
      *cc = 0;
      if (FLAG(sandbox)) error_exit("-e expression #1, char 1: e/r/w commands disabled in sandbox mode");
      if (!FLAG(posix) && !strcmp(line, "/dev/stdout")) fd = 1;
      else if (!FLAG(posix) && !strcmp(line, "/dev/stderr")) fd = 2;
      else fd = xcreate(line, O_WRONLY|O_CREAT|O_TRUNC|O_APPEND, 0644);
      *cc = delim;

      command->w = reg - (char *)command;
      command = xrealloc(command, command->w+(cc-line)+6);
      reg = command->w + (char *)command;

      memcpy(reg, &fd, 4);
      reg += 4;
      *(reg++) = 0;
      memcpy(reg, line, cc-line);
      reg += cc-line;
      *(reg++) = 0;

      line = cc;
      if (delim == '\\') line += 2;
    } else if (c == 'y') {
      char *s, delim = 0;
      int len;

      if (!(s = unescape_delimited_string(&line, &delim))) goto error;
      y_unslash(s);
      command->arg1 = reg-(char *)command;
      len = strlen(s);
      reg = extend_string((void *)&command, s, reg-(char *)command, len);
      free(s);
      command->arg2 = reg-(char *)command;
      if (!(s = unescape_delimited_string(&line, &delim))) goto error;
      y_unslash(s);
      if (ctlen(s) != ctlen((char *)command+command->arg1)) goto error;
      reg = extend_string((void *)&command, s, reg-(char*)command, strlen(s));
      free(s);
    } else if (strchr("abcirtTqQw:eRv", c)) {
      int end;

      if (FLAG(sandbox) && strchr("erR", c))
        error_exit("-e expression #1, char 1: e/r/w commands disabled in sandbox mode");
      // l takes an optional width, handled with the other no argument commands

      // trim leading spaces
      while (isspace(*line) && *line != '\n') line++;
      if (FLAG(posix) && strchr("aic", c) && *line != '\\')
        perr(line, "expected \\ after `a', `c' or `i'");

      // Resume logic differs from 's' case because we don't add a newline
      // unless it's after something, so we add it on return instead.
resume_a:
      command->hit = 0;

      // btTqQ: end with space or semicolon, aicrw continue to newline.
      if (!(end = strcspn(line, strchr(":btTqQv", c) ? "}; \t\r\n\v\f" : "\n"))){
        // Argument's optional for btTqQve
        if (strchr("btTqQve", c)) continue;
        else if (!command->arg1) break;
      }
      // Error checking: qQ can only have digits after them
      if (c=='q' || c=='Q') {
        for (i = 0; i<end && isdigit(line[i]); i++);
        if (i != end) {
          line += i;
          break;
        }
      }

      // Extend allocation to include new string. We use offsets instead of
      // pointers so realloc() moving stuff doesn't break things. Ok to write
      // \n over NUL terminator because call to extend_string() adds it back.
      if (!command->arg1) command->arg1 = reg - (char*)command;
      else if (*(command->arg1+(char *)command)) *(reg++) = '\n';
      else if (!pline) {
        command->arg1 = 0;
        continue;
      }
      reg = extend_string((void *)&command, line, reg - (char *)command, end);

      // Recopy data to remove escape sequences and handle line continuation.
      if (strchr("aci", c)) {
        reg -= end+1;
        for (i = end; i; i--) {
          if ((*reg++ = *line++)=='\\') {

            // escape at end of line: resume if -e escaped literal newline,
            // else request callback and resume with next line
            if (!--i) {
              *--reg = 0;
              if (FLAG(posix) && !*line && !perr_file)
                perr(line-1, "incomplete command");
              if (*line) {
                line++;
                goto resume_a;
              }
              command->hit = 256;
              break;
            }
            if (!(reg[-1] = unescape(*line))) reg[-1] = *line;
            line++;
          }
        }
        *reg = 0;
      } else line += end;

    // l takes an optional width
    } else if (c == 'l') {
      while (isspace(*line) && *line != '\n') line++;
      if (isdigit(*line)) command->arg2 = 1+strtol(line, &line, 10);

    // Commands that take no arguments
    } else if (!strchr("{dDgGhHnNpPxzF=", c))
      perr(line-1, "unknown command: `%c'", c);
  }

error:
  error_exit("bad pattern '%s'@%ld (%c)", errstart, line-errstart+1L, *line);
}

// Is the pointer "find" within the string "range".
static int instr(char *find, char *range)
{
  return find>=range && range+strlen(range)>=find;
}

void sed_main(void)
{
  char **args = toys.optargs, **aa;

  if (FLAG(tarxform)) toys.optflags |= FLAG_z;
  if (!FLAG(z)) TT.delim = '\n';

  // Parse pattern into commands.

  // If no -e or -f, first argument is the pattern.
  if (!TT.e && !TT.f) {
    if (!*toys.optargs) error_exit("no pattern");
    (TT.e = xzalloc(sizeof(struct arg_list)))->arg = *(args++);
  }

  // -e and -f care about order, so use argv[] to recreate original order
  for (aa = toys.argv+1; *aa; aa++) {
    if (TT.e && instr(TT.e->arg, *aa)) {
      perr_file = 0;
      perr_expr++;
      parse_pattern(&TT.e->arg, strlen(TT.e->arg));
      free(llist_pop(&TT.e));
    }
    if (TT.f && instr(TT.f->arg, *aa)) {
      perr_file = TT.f->arg;
      perr_line = 0;
      do_lines(xopenro(TT.f->arg), TT.delim, parse_pattern);
      free(llist_pop(&TT.f));
    }
  }
  parse_pattern(0, 0);
  perr_file = 0;
  dlist_terminate(TT.pattern);
  if (TT.nextlen) error_exit("no }");
  if (TT.pattern) {
    struct sedcmd *command = (void *)TT.pattern;

    // 0,/regex/ starts out inside the range
    for (; command; command = command->next) command->hit = command->zero;
  }
  if (FLAG(debug)) {
    struct sedcmd *command = (void *)TT.pattern;
    int depth = 0;

    for (; command; command = command->next) {
      char *text = dbg_format(command);

      if ((command->dbgi = text ? dbg_n : -1)<0) continue;
      if (command->c == '}') depth--;
      dbg_text = xrealloc(dbg_text, (dbg_n+1)*sizeof(char *));
      dbg_depth = xrealloc(dbg_depth, (dbg_n+1)*sizeof(int));
      dbg_text[dbg_n] = text;
      dbg_depth[dbg_n++] = depth;
      if (command->c == '{') depth++;
    }
    dbg_print_program();
  }

  TT.fdout = 1;
  TT.remember = xstrdup("");

  // A missing input file is exit status 2 (the rest of the files are read)
  for (aa = args; *aa; aa++)
    if (strcmp(*aa, "-") && access(*aa, F_OK)) TT.missing = 1;

  // Inflict pattern upon input files. Long version because !O_CLOEXEC
  loopfiles_rw(args, O_RDONLY|WARN_ONLY, 0, do_sed_file);

  // Provide EOF flush at end of cumulative input for non-i mode.
  if (!FLAG(i) && !FLAG(s)) {
    toys.optflags |= FLAG_s;
    sed_line(0, 0);
  }
  if (TT.missing && toys.exitval == 1) toys.exitval = 2;

  // TODO: need to close fd when done for TOYBOX_FREE?
}
