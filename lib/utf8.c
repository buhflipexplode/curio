#include "toys.h"

// Set by crunch_str() before it calls escout: bytes of the valid character
// that is being escaped, or 0 when it is an invalid byte (then wc is the byte).
int crunch_validbytes;

// Show width many columns, negative means from right edge, out=0 just measure
// if escout, send it unprintable chars, otherwise pass through raw data.
// Returns width in columns, moves *str to end of data consumed.
int crunch_str(char **str, int width, FILE *out, char *escmore,
  int (*escout)(FILE *out, int cols, int wc))
{
  int columns = 0, col, bytes;
  char *start, *end;
  unsigned wc;

  for (end = start = *str; *end; columns += col, end += bytes) {
    if ((bytes = ctowc(&wc, end, 4))>0 && (col = wcwidth(wc))>=0) {
      if (!escmore || wc>255 || !strchr(escmore, wc)) {
        if (width-columns<col) break;
        if (out) fwrite(end, bytes, 1, out);

        continue;
      }
    }

    crunch_validbytes = bytes>0 ? bytes : 0;
    if (bytes<1) {
      bytes = 1;
      wc = *end;
    }
    col = width-columns;
    if (col<1) break;
    if (escout) {
      if ((col = escout(out, col, wc))<0) break;
    } else if (out) fwrite(end, 1, bytes, out);
  }
  *str = end;

  return columns;
}


// standard escapes: ^X if <32, <XX> if invalid UTF8, U+XXXX if UTF8 !iswprint()
int crunch_escape(FILE *out, int cols, int wc)
{
  char buf[11];
  int rc;

  if (wc<' ') rc = sprintf(buf, "^%c", '@'+wc);
  else if (wc<256) rc = sprintf(buf, "<%02X>", wc);
  else rc = sprintf(buf, "U+%04X", wc);

  if (rc > cols) buf[rc = cols] = 0;
  if (out) fputs(buf, out);

  return rc;
}

// Display "standard" escapes in reverse video.
int crunch_rev_escape(FILE *out, int cols, int wc)
{
  int rc;

  xputsn("\e[7m");
  rc = crunch_escape(out, cols, wc);
  xputsn("\e[27m");

  return rc;
}

// Write width chars at start of string to strdout with standard escapes
// Returns length in columns so caller can pad it out with spaces.
int draw_str(char *start, int width)
{
  return crunch_str(&start, width, stdout, 0, crunch_rev_escape);
}

// What a character is: 0 plain bytes (one byte is one character), 1 UTF-8,
// 2 another multibyte character set that libc knows. -1 not looked at yet.
static int ctype_kind = -1;

static int ctype_classify(void)
{
  char *cs = nl_langinfo(CODESET);

  if (!strcasecmp(cs, "UTF-8") || !strcasecmp(cs, "UTF8")) return 1;

  return MB_CUR_MAX>1 ? 2 : 0;
}

// Set up the character type from LC_ALL, LC_CTYPE and LANG, once per process.
// With none of them set, or C or POSIX, or a locale libc cannot load,
// setlocale() leaves the C locale and characters are plain bytes. Nothing is
// forced: UTF-8 is used when the locale says UTF-8.
void locale_init(void)
{
  setlocale(LC_CTYPE, "");
  setlocale(LC_COLLATE, "");
  ctype_kind = ctype_classify();
}

// True if a character can be more than one byte (UTF-8 or another multibyte
// locale). False in the C locale, where one byte is one character.
int locale_is_multibyte(void)
{
  if (ctype_kind<0) ctype_kind = ctype_classify();

  return ctype_kind>0;
}

// True if the locale's character type is UTF-8. Also used for output that GNU
// programs only produce in a UTF-8 locale (curly quotes).
int locale_is_utf8(void)
{
  if (ctype_kind<0) ctype_kind = ctype_classify();

  return ctype_kind==1;
}

// Decode the character at str in the locale's character type: UTF-8, plain
// bytes, or what mbrtowc() says for another locale. Returns bytes consumed
// (0 for NUL), -1 for an invalid sequence, -2 if it needs more data, like
// utf8towc(). A byte that the C locale cannot decode is a character of its own.
int ctowc(unsigned *wc, char *str, unsigned len)
{
  mbstate_t mbs = {0};
  wchar_t w;
  size_t rc;

  if (locale_is_utf8()) return utf8towc(wc, str, len);
  if (!len) return -2;
  if (!(*str&0x80)) return !!(*wc = *str);

  rc = mbrtowc(&w, str, len, &mbs);
  if (rc == (size_t)-2) return -2;
  if (rc == (size_t)-1) {
    if (locale_is_multibyte()) return -1;
    *wc = *str&255;

    return 1;
  }
  *wc = w;

  return rc;
}

// Encode wc in the locale's character type, the other way from ctowc(). Does
// not null terminate. Returns bytes written, or -1 if the locale cannot
// represent wc. In plain bytes mode wc<256 is the byte.
int wctoc(char *s, unsigned wc)
{
  mbstate_t mbs = {0};
  size_t rc;

  if (locale_is_utf8()) return wctoutf8(s, wc);
  if (wc<128) {
    *s = wc;

    return 1;
  }

  rc = wcrtomb(s, wc, &mbs);
  if (rc == (size_t)-1) {
    if (locale_is_multibyte() || wc>255) return -1;
    *s = wc;

    return 1;
  }

  return rc;
}

// Number of characters in a string (an invalid byte counts as one).
int ctlen(char *s)
{
  unsigned wc;
  int n = 0, len;

  while (*s) {
    n++;
    s += (len = ctowc(&wc, s, 4))>0 ? len : 1;
  }

  return n;
}

// Return columns (of the locale's characters)
int utf8len(char *str)
{
  return crunch_str(&str, INT_MAX, 0, 0, crunch_rev_escape);
}

// Return bytes used by (up to) this many columns
int utf8skip(char *str, int width)
{
  char *s = str;

  crunch_str(&s, width, 0, 0, crunch_rev_escape);

  return s-str;
}

// Print utf8 to stdout with standard escapes, trimmed to width and padded
// out to padto. If padto<0 left justify. Returns columns printed
int draw_trim_esc(char *str, int padto, int width, char *escmore,
  int (*escout)(FILE *out, int cols, int wc))
{
  int apad = abs(padto), len = utf8len(str);

  if (padto>=0 && len>width) str += utf8skip(str, len-width);
  if (len>width) len = width;

  // Left pad if right justified
  if (padto>0 && apad>len) printf("%*s", apad-len, "");
  crunch_str(&str, len, stdout, 0, crunch_rev_escape);
  if (padto<0 && apad>len) printf("%*s", apad-len, "");

  return (apad > len) ? apad : len;
}

// draw_trim_esc() with default escape
int draw_trim(char *str, int padto, int width)
{
  return draw_trim_esc(str, padto, width, 0, 0);
}

// Is the character at s printable? *len is the bytes it takes (an invalid
// sequence and a NUL are one byte, not printable).
static int quote_printable(char *s, int *len)
{
  unsigned wc;
  int n = ctowc(&wc, s, 4);

  if (n<1) return *len = 1, 0;
  *len = n;
  if (wc<128) return wc>=32 && wc<127;

  return !!iswprint(wc);
}

// Append the escape for byte c: the letter of a C escape, or three octal digits.
static char *quote_escape(char *to, unsigned char c)
{
  int i = stridx("\a\b\f\n\r\t\v", c);

  if (i>=0 && c) return to+sprintf(to, "\\%c", "abfnrtv"[i]);

  return to+sprintf(to, "\\%03o", c);
}

// Quote a name for a diagnostic. Q_ALWAYS and Q_NEEDED use the shell escape
// style ('a b', 'a'$'\n''b', "a'b"), the first always quoting and the second
// only when the shell would need it; Q_LOCALE quotes with the locale's
// quotation marks and C escapes ('a\nb' in the C locale, curly marks in UTF-8).
// Characters the locale cannot print, and invalid bytes, are written as octal
// bytes. Returns a malloc'd string (diagnostic paths do not free it).
static char *quote_body(char *name, int style)
{
  char *out = xmalloc(8*strlen(name)+16), *to = out, *s;
  int len, raw = style&Q_RAW, quoted, esc = 0, sq = 0, dq = 1, open = 0;

  style &= ~Q_RAW;
  quoted = style!=Q_NEEDED;

  if (style==Q_LOCALE) {
    to = stpcpy(to, locale_is_utf8() ? "\xe2\x80\x98" : "'");
    for (s = name; *s; s += len) {
      if (quote_printable(s, &len) && *s!='\\' && (*s!='\'' || locale_is_utf8()))
        memcpy(to, s, len), to += len;
      else if (len==1 && (*s=='\\' || *s=='\'')) *to++ = '\\', *to++ = *s;
      else for (int i = 0; i<len; i++) to = quote_escape(to, s[i]);
    }
    to = stpcpy(to, locale_is_utf8() ? "\xe2\x80\x99" : "'");
    *to = 0;

    return out;
  }

  // What does the name need?
  for (s = name; *s; s += len) {
    if (!quote_printable(s, &len)) {
      if (!raw) esc = 1;
      else if (*s=='\t' || *s=='\n') quoted = 1;
    } else if (*s=='\'') sq = 1;
    else if (strchr(" \"!$&()*:;<=>?[\\^`|", *s)) quoted = 1;
    // double quotes are only for a name that has nothing else to quote
    if (len==1 && strchr("\"!$&()*;<=>?[\\^`{|}~#", *s)) dq = 0;
  }
  if (*name=='#' || *name=='~' || !*name || esc || sq) quoted = 1;
  if (!quoted) {
    strcpy(out, name);

    return out;
  }
  if (sq && dq && !esc) {
    *to++ = '"';
    to = stpcpy(to, name);
    *to++ = '"';
    *to = 0;

    return out;
  }

  *to++ = '\'';
  open = 1;
  for (s = name; *s; s += len) {
    if (raw || quote_printable(s, &len)) {
      if (raw) quote_printable(s, &len);
      if (*s=='\'') to = stpcpy(to, open ? "'\\''" : "\\'");
      else {
        if (!open) *to++ = '\'', open = 1;
        memcpy(to, s, len), to += len;
      }
    } else {
      if (open) *to++ = '\'', open = 0;
      to = stpcpy(to, "$'");
      // all the unprintable bytes in a row share one $'...'
      for (;;) {
        for (int i = 0; i<len; i++) to = quote_escape(to, s[i]);
        s += len;
        if (!*s || quote_printable(s, &len)) break;
      }
      *to++ = '\'';
      len = 0;
    }
  }
  if (open) *to++ = '\'';
  *to = 0;

  return out;
}

// quote_name() leaves errno alone: the caller is about to print it.
char *quote_name(char *name, int style)
{
  int err = errno;
  char *out = quote_body(name, style);

  errno = err;

  return out;
}
