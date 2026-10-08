#include "toys.h"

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
