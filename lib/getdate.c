/* getdate.c - parse the date strings of "date -d" and "touch -d"
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Written for curio from the documented behaviour of the GNU programs
 * (date -d) as seen from their output: free order items separated by white
 * space or commas, which are
 *
 *   @SECONDS[.FRAC]        now today yesterday tomorrow
 *   H:MM[:SS[.FRAC]] [am|pm]   H am|pm      zone: Z UTC GMT EST... +HH[[:]MM]
 *   YYYY-MM-DD  YYYYMMDD  M/D[/Y]  Month D[,] [Y]  D Month [Y]  Month
 *   weekday names, [next|last|this|first|third...twelfth] WEEKDAY|UNIT
 *   [+-]N UNIT [ago]       UNIT is second minute hour day week fortnight
 *                          month year (plural and abbreviated forms)
 *
 * A date without a time means midnight, relative items alone keep the time
 * of day. Parsing is done in the local time zone ($TZ), a zone given in the
 * string overrides that. A signed number right after a time is a zone.
 *
 * With gd_debug set the way the string is read goes to stderr, in the form
 * of the GNU date --debug: one line for each item in the order read (an
 * item is shown when the next one has been read, so a word that is not
 * known is shown before the item in front of it), then the starting time
 * and the relative items as they are applied.
 */

#include "toys.h"

int gd_debug;    // nonzero: show on stderr how the string is read
char *gd_tzstr;  // for the trace: the TZ="..." the caller took off the string
int gd_utc;      // for the trace: the caller made the zone UTC (date -u)

enum { R_YEAR, R_MON, R_DAY, R_HOUR, R_MIN, R_SEC, R_N };

// what the last item read was (it decides what a following word or sign means)
enum { L_NONE, L_TIME, L_TIMEZ, L_ZONE, L_REL, L_DATE, L_OTHER };

struct gd {
  int year, mon, day, hour, min, sec, ampm; // ampm: 0 none, 1 am, 2 pm
  long nano;
  int have_date, have_time, have_year, have_mon, have_day, have_zone, zone;
  int have_wd, wd, wdord;                   // weekday 0-6, ordinal (-1 last)
  int have_lz, lz_dst;                      // name of the local zone, isdst
  int have_rel, adj_from;                   // relative item seen, year typed in 2 digits (+1)
  long long rel[R_N];                       // y mon day hour min sec

  // what the trace needs
  int last, lastidx, dk, frac, tkind, tzin, comma, tsep, cur_year;
  long long lastn;
  char wdname[32], *multi;
  char pend[512], after[160];               // lines of the item not shown yet
  int prel;                                 // pend is the relative item
};

static char *wdabbr[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

static int word_idx(char *s, int len, char *list[], int minlen)
{
  int i;

  for (i = 0; list[i]; i++) {
    int ll = strlen(list[i]);

    if (len>=minlen && len<=ll && !strncasecmp(s, list[i], len)) return i;
  }

  return -1;
}

static char *months[] = {"january", "february", "march", "april", "may", "june",
  "july", "august", "september", "october", "november", "december", 0},
  *days[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday",
  "saturday", 0};

// "second" is the unit, never the ordinal
static char *ords[] = {"first", "", "third", "fourth", "fifth", "sixth",
  "seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth", 0};

// Unit word to rel[] index, with the multiplier (a week is 7 days)
static int unit_idx(char *s, int len, int *mult)
{
  struct { char *name; int idx, mult; } u[] = {
    {"second", R_SEC, 1}, {"sec", R_SEC, 1}, {"minute", R_MIN, 1},
    {"min", R_MIN, 1}, {"hour", R_HOUR, 1}, {"day", R_DAY, 1},
    {"week", R_DAY, 7}, {"fortnight", R_DAY, 14}, {"month", R_MON, 1},
    {"year", R_YEAR, 1}, {}
  };
  int i;

  *mult = 1;
  if (len>1 && (s[len-1]=='s' || s[len-1]=='S')) len--;
  for (i = 0; u[i].name; i++)
    if (len==strlen(u[i].name) && !strncasecmp(s, u[i].name, len)) {
      *mult = u[i].mult;

      return u[i].idx;
    }

  return -1;
}

static int dim(int year, int mon)
{
  static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31};

  if (mon==1 && ((year%4==0 && year%100) || year%400==0)) return 29;

  return d[mon];
}

// Number of leading digits of s
static int ndigits(char *s)
{
  int n = 0;

  while (isdigit(s[n])) n++;

  return n;
}

static long long num(char *s, int len)
{
  long long ll = 0;

  while (len--) ll = ll*10+*s++-'0';

  return ll;
}

// Two digit years are in 1969-2068, others are as typed
static int year2(long long y, int len)
{
  if (len==2) return y<69 ? 2000+y : 1900+y;

  return y;
}

// zone abbreviations: offset in minutes east of UTC
static int zone_name(char *s, int len, int *off)
{
  struct { char *name; int off; } z[] = {
    {"z", 0}, {"utc", 0}, {"gmt", 0}, {"ut", 0}, {"est", -300}, {"edt", -240},
    {"cst", -360}, {"cdt", -300}, {"mst", -420}, {"mdt", -360},
    {"pst", -480}, {"pdt", -420}, {}
  };
  int i;

  for (i = 0; z[i].name; i++)
    if (len==strlen(z[i].name) && !strncasecmp(s, z[i].name, len)) {
      *off = z[i].off;

      return 1;
    }

  return 0;
}

// The abbreviation of the zone in use ($TZ): *isdst says which one
static int local_zone(char *s, int len, int *isdst)
{
  int i;

  tzset();
  for (i = 0; i<2; i++)
    if (tzname[i] && len==strlen(tzname[i]) && !strncasecmp(s, tzname[i], len)
      && (i==0 || daylight)) {
      *isdst = i;

      return 1;
    }

  return 0;
}

// Zone offset after its sign, H, HH, HMM, HHMM or H:MM: minutes, or -1
static int zone_off(char *s, char **end)
{
  int n = ndigits(s), h, m = 0;
  char *t = s+n;

  if (!n) return -1;
  if (*t==':' && isdigit(t[1])) {
    int k = ndigits(t+1);

    if (n>2 || k>2) return -1;
    h = num(s, n);
    m = num(t+1, k);
    t += 1+k;
  } else if (n<=2) h = num(s, n);
  else if (n<=4) h = num(s, n)/100, m = num(s, n)%100;
  else return -1;
  if (h*60+m>24*60) return -1;
  *end = t;

  return h*60+m;
}

// "+05:30", "-05" and so on
static char *zone_txt(int min, char *buf)
{
  int a = min<0 ? -min : min;

  sprintf(buf, "%c%02d", min<0 ? '-' : '+', a/60);
  if (a%60) sprintf(buf+3, ":%02d", a%60);

  return buf;
}


static int utc_name(char *w, int len)
{
  return (len==1 && (*w|32)=='z') || (len==2 && !strncasecmp(w, "ut", 2))
    || (len==3 && (!strncasecmp(w, "utc", 3) || !strncasecmp(w, "gmt", 3)));
}

// A word the grammar knows (for the message about a word after "next")
static int word_known(char *w, int len)
{
  int mult, i;

  return word_idx(w, len, months, 3)>=0 || word_idx(w, len, days, 3)>=0
    || zone_name(w, len, &i) || local_zone(w, len, &i)
    || unit_idx(w, len, &mult)>=0 || (len==3 && !strncasecmp(w, "ago", 3))
    || (len==2 && (!strncasecmp(w, "am", 2) || !strncasecmp(w, "pm", 2)))
    || (len==3 && !strncasecmp(w, "now", 3))
    || (len==5 && !strncasecmp(w, "today", 5))
    || (len==9 && !strncasecmp(w, "yesterday", 9))
    || (len==8 && !strncasecmp(w, "tomorrow", 8))
    || (len==4 && (!strncasecmp(w, "next", 4) || !strncasecmp(w, "last", 4)
    || !strncasecmp(w, "this", 4)))
    || ((i = word_idx(w, len, ords, 5))>=0 && *ords[i]);
}

// Parse H[:MM[:SS[.frac]]] at *p (digits already known), advance *p
static int get_time(struct gd *g, char **p)
{
  char *s = *p;
  int n = ndigits(s), hour, min = 0, sec = 0, frac = 0;
  long nano = 0;

  if (n>2) return 0;
  hour = num(s, n);
  s += n;
  if (*s==':' && isdigit(s[1])) {
    s++;
    n = ndigits(s);
    if (n>2) return 0;
    min = num(s, n);
    s += n;
    if (*s==':' && isdigit(s[1])) {
      s++;
      n = ndigits(s);
      if (n>2) return 0;
      sec = num(s, n);
      s += n;
      if ((*s=='.' || *s==',') && isdigit(s[1])) {
        int i;

        for (s++, i = 0; i<9; i++) {
          nano *= 10;
          if (isdigit(*s)) nano += *s++-'0';
        }
        while (isdigit(*s)) s++;
        frac = 1;
      }
    }
  }
  g->hour = hour, g->min = min, g->sec = sec, g->nano = nano, g->frac = frac;
  g->have_time = 1;
  *p = s;

  return 1;
}

//// The trace. Lines are made with the "date: " in front and kept until the
//// item after them has been read (some of them grow in the meantime).

static void gd_pr(char *fmt, ...)
{
  va_list va;

  if (!gd_debug) return;
  fputs("date: ", stderr);
  va_start(va, fmt);
  vfprintf(stderr, fmt, va);
  va_end(va);
  fputc('\n', stderr);
}

static void gd_line(char *dst, int len, char *fmt, va_list va)
{
  int n = snprintf(dst, len, "date: ");

  n += vsnprintf(dst+n, len-n, fmt, va);
  if (n>len-2) n = len-2;
  dst[n] = '\n';
  dst[n+1] = 0;
}

// The relative items so far, as the trace shows them
static char *gd_reltxt(struct gd *g, char *buf)
{
  static char *unit[] = {"year(s)", "month(s)", "day(s)", "hour(s)", "minutes",
    "seconds"};
  char *s = buf;
  int i;

  *s = 0;
  for (i = 0; i<R_N; i++)
    if (g->rel[i]) s += sprintf(s, "%s%+lld %s", s==buf ? "" : " ", g->rel[i],
      unit[i]);
  if (!*buf) strcpy(buf, "today/this/now");

  return buf;
}

// Show the item that was waiting
static void gd_flush(struct gd *g)
{
  char buf[256];

  if (gd_debug) {
    if (g->prel) gd_pr("parsed relative part: %s", gd_reltxt(g, buf));
    fputs(g->pend, stderr);
    fputs(g->after, stderr);
  }
  *g->pend = *g->after = g->prel = 0;
}

// Add a line after the waiting ones
static void gd_more(struct gd *g, char *fmt, ...)
{
  va_list va;
  int n = strlen(g->pend);

  if (!gd_debug) return;
  va_start(va, fmt);
  gd_line(g->pend+n, sizeof(g->pend)-n, fmt, va);
  va_end(va);
}

// Replace the waiting lines (the item grew: a zone, "pm", a year)
static void gd_set(struct gd *g, char *fmt, ...)
{
  va_list va;

  if (!gd_debug) return;
  g->prel = 0;
  va_start(va, fmt);
  gd_line(g->pend, sizeof(g->pend), fmt, va);
  va_end(va);
}

// Show the waiting item, then wait with a new one
static void gd_put(struct gd *g, char *fmt, ...)
{
  va_list va;

  gd_flush(g);
  if (!gd_debug) return;
  va_start(va, fmt);
  gd_line(g->pend, sizeof(g->pend), fmt, va);
  va_end(va);
}

// The string can't be read: say so (and where the reading stopped)
static int gd_bad(struct gd *g, char *rest)
{
  gd_flush(g);
  if (rest && *rest) gd_pr("error: parsing failed, stopped at '%s'", rest);
  else gd_pr("error: parsing failed");

  return -1;
}

static int gd_unknown(struct gd *g, char *w, int len, char *rest)
{
  char up[64];
  int i;

  for (i = 0; i<len && i<63; i++) up[i] = toupper(w[i]);
  up[i] = 0;
  gd_pr("error: unknown word '%s'", up);

  return gd_bad(g, rest);
}

// A relative item: shown with the ones before it. ago: it can be followed by
// "ago".
static void gd_rel_item(struct gd *g, int idx, long long n, int ago)
{
  gd_flush(g);
  g->have_rel = 1;
  g->rel[idx] += n;
  g->prel = 1;
  g->last = ago ? L_REL : L_OTHER;
  g->lastidx = idx;
  g->lastn = n;
}

// The lines of a date item: the year as typed (y), a warning before it and
// one after it for a year of two digits
static void gd_date_lines(struct gd *g, char *kind, long long y, char *warn,
  int adj)
{
  *g->pend = 0;
  if (warn) gd_more(g, "warning: %s", warn);
  gd_more(g, "parsed %s part: (Y-M-D) %04lld-%02d-%02d", kind, y, g->mon+1,
    g->day);
  if (adj) g->adj_from = y+1;
}

static void gd_date_item(struct gd *g, char *kind, long long y, char *warn,
  int adj, int dk)
{
  gd_flush(g);
  gd_date_lines(g, kind, y, warn, adj);
  g->last = L_DATE;
  g->dk = dk;
}

// The weekday item, named as the trace names it
static void gd_wd_item(struct gd *g, char *prefix, int ord, int wd)
{
  g->have_wd = g->have_date = 1;
  g->wd = wd;
  g->wdord = ord;
  sprintf(g->wdname, "%s%s", prefix, wdabbr[wd]);
  gd_put(g, "parsed day part: %s (day ordinal=%d number=%d)", g->wdname, ord,
    wd);
  g->last = L_OTHER;
}

// The line of the time item that was read last
static void gd_time_line(struct gd *g)
{
  char hms[64], zb[16], *s = hms;

  s += sprintf(s, "%02d:%02d:%02d", g->hour, g->min, g->sec);
  if (g->frac) s += sprintf(s, ".%09ld", g->nano);
  if (g->ampm==2) s += sprintf(s, "pm");
  if (g->tzin) sprintf(s, " UTC%s", zone_txt(g->zone, zb));
  if (g->tkind==2) gd_set(g, "parsed datetime part: (Y-M-D) %04d-%02d-%02d %s",
    g->year, g->mon+1, g->day, hms);
  else gd_set(g, "parsed %s part: %s", g->tkind ? "number" : "time", hms);
}

// A time was read (kind 0 time, 1 number). After a date and a T it is one
// item with the date.
static void gd_time_item(struct gd *g, int kind)
{
  if (g->tsep && g->last==L_DATE) kind = 2;
  else gd_flush(g);
  g->tkind = kind;
  g->tsep = g->tzin = 0;
  gd_time_line(g);
  g->last = L_TIME;
}

// Parse the string. Returns 0 for success, -1 if it can't be understood.
static int gd_parse(struct gd *g, char *s)
{
  char *start = s;

  g->last = L_NONE;
  for (;;) {
    int n, sign = 0, len;
    char *w;

    for (g->comma = 0; isspace(*s) || *s==','; s++) if (*s==',') g->comma = 1;
    if (!*s) break;

    // @seconds is handled by the caller. Words:
    if (isalpha(*s)) {
      int i, mult = 1;

      for (w = s; isalpha(*s); s++);
      len = s-w;
      if (*s=='.' && len<=4) s++; // "Jan." "Mon."

      if (len==3 && !strncasecmp(w, "ago", 3)) {
        if (g->last!=L_REL) return gd_bad(g, 0);
        g->rel[g->lastidx] -= 2*g->lastn;
        g->lastn = -g->lastn;
        g->last = L_OTHER;
        gd_flush(g);
      } else if (len==2 && (!strncasecmp(w, "am", 2)
        || !strncasecmp(w, "pm", 2))) {
        if (g->last!=L_TIME || g->ampm) return gd_bad(g, 0);
        g->ampm = (*w|32)=='a' ? 1 : 2;
        gd_time_line(g);
      } else if (len==1 && (*w|32)=='t' && isdigit(*s)) {
        // a bare T separates date and time in ISO format
        g->tsep = 1;
      } else if (len==3 && !strncasecmp(w, "now", 3)) {
        gd_rel_item(g, R_DAY, 0, 0);
        gd_flush(g);
      } else if (len==5 && !strncasecmp(w, "today", 5)) {
        gd_rel_item(g, R_DAY, 0, 0);
        gd_flush(g);
      } else if (len==9 && !strncasecmp(w, "yesterday", 9)) {
        gd_rel_item(g, R_DAY, -1, 0);
        gd_flush(g);
      } else if (len==8 && !strncasecmp(w, "tomorrow", 8)) {
        gd_rel_item(g, R_DAY, 1, 0);
        gd_flush(g);
      } else if (len>=3 && (i = word_idx(w, len, months, 3))>=0) {
        // "Jan 2 2020" "Jan 2, 2020" "Jan 2020" handled by number rules below
        if (g->have_mon || g->have_day) {
          g->multi = "date";
          break;
        }
        gd_flush(g);
        g->mon = i;
        g->have_mon = g->have_date = 1;
        g->last = L_OTHER;
      } else if (len>=3 && (i = word_idx(w, len, days, 3))>=0) {
        if (g->have_wd) {
          g->multi = "days";
          break;
        }
        gd_wd_item(g, "", 0, i);
      } else if ((len==4 && (!strncasecmp(w, "next", 4)
        || !strncasecmp(w, "last", 4) || !strncasecmp(w, "this", 4)))
        || (len>=5 && (i = word_idx(w, len, ords, 5))>=0 && *ords[i])) {
        char prefix[32], *e;
        int ord = 0, wl, un;

        // next/last/this and the ordinals first, third ... twelfth take a
        // weekday or a unit
        if (len!=4) ord = i+1, sprintf(prefix, ord==1 ? "next/first " : "%s ",
          ords[i]);
        else if (!strncasecmp(w, "next", 4)) ord = 1, strcpy(prefix, "next/first ");
        else if (!strncasecmp(w, "last", 4)) ord = -1, strcpy(prefix, "last ");
        else strcpy(prefix, "this ");
        for (e = s; isspace(*e); e++);
        for (w = e; isalpha(*e); e++);
        wl = e-w;
        if (wl>=3 && (i = word_idx(w, wl, days, 3))>=0) {
          if (g->have_wd) {
            g->multi = "days";
            break;
          }
          s = e;
          if (*s=='.' && wl<=4) s++;
          gd_wd_item(g, prefix, ord, i);
          gd_flush(g);
        } else if ((un = unit_idx(w, wl, &mult))>=0) {
          s = e;
          gd_rel_item(g, un, (long long)ord*mult, ord!=0);
        } else if (wl && !word_known(w, wl)) return gd_unknown(g, w, wl, e);
        else return gd_bad(g, 0);
      } else if (!utc_name(w, len) && local_zone(w, len, &i)) {
        // the zone in use ($TZ) is known by its name
        if (g->have_zone || g->have_lz) {
          g->multi = "time-zone";
          break;
        }
        g->have_lz = 1;
        g->lz_dst = i;
        gd_put(g, "parsed local_zone part: isdst=%d", i);
        g->last = L_OTHER;
      } else if (zone_name(w, len, &mult)) {
        char zb[16];

        if (g->have_zone || g->have_lz) {
          g->multi = "time-zone";
          break;
        }
        g->have_zone = 1;
        g->zone = mult;
        gd_put(g, "parsed zone part: UTC%s", zone_txt(mult, zb));
        g->last = L_ZONE;
      } else if ((i = unit_idx(w, len, &mult))>=0) {
        // "day" alone is one day
        gd_rel_item(g, i, mult, 1);
      } else return gd_unknown(g, w, len, s);
      continue;
    }

    // Signs: relative amounts "+1 day", zone offsets "+0100" "-08:00"
    if ((*s=='+' || *s=='-') && isdigit(s[1])) {
      char *t = s+1, *u;
      int off;

      sign = *s=='-' ? -1 : 1;
      n = ndigits(t);

      // right after a time it is a zone, whatever follows ("12:00 +1 day")
      if (g->last==L_TIME) {
        if (g->have_zone || g->have_lz) {
          g->multi = "time-zone";
          break;
        }
        if ((off = zone_off(t, &u))<0) {
          *g->pend = 0;

          return gd_bad(g, 0);
        }
        g->have_zone = g->tzin = 1;
        g->zone = sign*off;
        gd_time_line(g);
        g->last = L_TIMEZ;
        s = u;
        continue;
      }

      // after a zone name: a relative item ("EST +1 day", shown before the
      // zone) or an offset added to the zone ("UTC+1")
      if (g->last==L_ZONE) {
        int mult = 1, idx;

        for (u = t+n; isspace(*u); u++);
        for (w = u; isalpha(*u); u++);
        if ((idx = unit_idx(w, u-w, &mult))<0 || u-w<=2) {
          char zb[16];

          if ((off = zone_off(t, &u))<0) return gd_bad(g, 0);
          g->zone += sign*off;
          gd_set(g, "parsed zone part: UTC%s", zone_txt(g->zone, zb));
          g->last = L_ZONE;
          s = u;
          continue;
        }
        strcpy(g->after, g->pend);
        *g->pend = 0;
        g->lastn = sign*num(t, n)*mult;
        g->rel[idx] += g->lastn;
        g->prel = 1;
        g->last = L_REL;
        g->lastidx = idx;
        s = u;
        continue;
      }
      s++;
    }

    // Numbers
    if (isdigit(*s)) {
      char *t, *u;
      int mult = 1, idx = -1;

      n = ndigits(s);
      t = s+n;

      // A unit or a month name after the number
      for (u = t; isspace(*u); u++);
      for (w = u; isalpha(*u); u++);
      len = u-w;
      if (len>2) idx = unit_idx(w, len, &mult);

      // after a sign only a relative item is allowed
      if (sign) {
        if (idx<0) return gd_bad(g, 0);
        gd_rel_item(g, idx, sign*num(s, n)*mult, 1);
        s = u;
        continue;
      }

      // Time of day: H:MM
      if (*t==':' && isdigit(t[1])) {
        if (g->have_time) {
          g->multi = "time";
          break;
        }
        if (!get_time(g, &s)) return gd_bad(g, 0);
        gd_time_item(g, 0);
        continue;
      }

      // ISO date YYYY-MM-DD (also with a trailing time after 'T')
      if (*t=='-' && n>=3 && isdigit(t[1])) {
        long long y = num(s, n);
        int m, d = 1, k;

        t++;
        k = ndigits(t);
        if (k<1 || k>2) return gd_bad(g, 0);
        m = num(t, k);
        t += k;
        if (*t=='-' && isdigit(t[1])) {
          t++;
          k = ndigits(t);
          if (k<1 || k>2) return gd_bad(g, 0);
          d = num(t, k);
          t += k;
        }
        if (g->have_year || g->have_mon || g->have_day) {
          g->multi = "date";
          break;
        }
        g->year = y, g->mon = m-1, g->day = d;
        g->have_year = g->have_mon = g->have_day = g->have_date = 1;
        s = t;
        gd_date_item(g, "date", y, 0, 0, 0);
        continue;
      }

      // M/D[/Y] or Y/M/D
      if (*t=='/' && isdigit(t[1])) {
        int a = num(s, n), b, c = 0, k, kc = 0, adj = 0;
        long long y = g->cur_year;
        char warn[96], *wp = 0;

        t++;
        k = ndigits(t);
        b = num(t, k);
        t += k;
        if (*t=='/' && isdigit(t[1])) {
          t++;
          kc = ndigits(t);
          c = num(t, kc);
          t += kc;
        }
        if (g->have_year || g->have_mon || g->have_day) {
          g->multi = "date";
          break;
        }
        g->have_mon = g->have_day = g->have_date = 1;
        if (!kc) g->mon = a-1, g->day = b;
        else if (n>=4) {
          y = g->year = a, g->mon = b-1, g->day = c;
          g->have_year = 1;
          sprintf(wp = warn, "value %d has 4 digits. Assuming YYYY/MM/DD", a);
        } else {
          y = c;
          g->year = year2(c, kc);
          g->mon = a-1, g->day = b;
          g->have_year = 1;
          adj = kc==2;
          sprintf(wp = warn,
            "value %d has less than 4 digits. Assuming MM/DD/YY[YY]", a);
        }
        s = t;
        gd_date_item(g, "date", y, wp, adj, 0);
        continue;
      }

      // YYYYMMDD[THHMMSS]
      if (n==8 && !g->have_day && !g->have_mon) {
        g->year = num(s, 4), g->mon = num(s+4, 2)-1, g->day = num(s+6, 2);
        // not YYYYMMDD? (could be the POSIX MMDDhhmm of date)
        if (g->mon<0 || g->mon>11 || g->day<1 || g->day>31) return gd_bad(g, 0);
        g->have_year = g->have_mon = g->have_day = g->have_date = 1;
        s += 8;
        gd_date_item(g, "number", g->year, 0, 0, 0);
        continue;
      }
      // HHMMSS after a T was split above: 6 digits following "T"
      if (n==6 && s>start && (s[-1]|32)=='t' && !g->have_time) {
        g->hour = num(s, 2), g->min = num(s+2, 2), g->sec = num(s+4, 2);
        g->nano = g->frac = 0;
        g->have_time = 1;
        s += 6;
        gd_time_item(g, 1);
        continue;
      }

      // Number followed by a unit: relative item.
      if (idx>=0) {
        gd_rel_item(g, idx, num(s, n)*mult, 1);
        s = u;
        continue;
      }

      // A month name after the number: day of month, "5 Jan" "5 Jan 2020"
      if (len>=3 && (idx = word_idx(w, len, months, 3))>=0 && n<=2) {
        if (g->have_day || g->have_mon) {
          g->multi = "date";
          break;
        }
        g->day = num(s, n);
        g->mon = idx;
        g->have_mon = g->have_day = g->have_date = 1;
        s = u;
        if (*s=='.' && len<=4) s++;
        gd_date_item(g, "date", g->have_year ? g->year : g->cur_year, 0, 0, 2);
        continue;
      }

      // am/pm after hour: "3 pm" "3pm"
      if (len==2 && (!strncasecmp(w, "am", 2) || !strncasecmp(w, "pm", 2))
        && n<=2) {
        if (g->have_time) {
          g->multi = "time";
          break;
        }
        g->hour = num(s, n), g->min = g->sec = g->nano = g->frac = 0;
        g->ampm = (*w|32)=='a' ? 1 : 2;
        g->have_time = 1;
        s = u;
        gd_time_item(g, 0);
        continue;
      }

      // Day of month after a month name, year after the day
      if (g->have_mon && !g->have_day && n<=2) {
        g->day = num(s, n);
        g->have_day = 1;
        s = t;
        gd_date_item(g, "date", g->have_year ? g->year : g->cur_year, 0, 0, 1);
        continue;
      }
      if (!g->have_year && n<=4 && (g->have_mon || g->have_day)) {
        long long y = num(s, n);
        int adj = n==2;

        g->year = year2(y, n);
        g->have_year = 1;
        s = t;
        if (g->last==L_DATE && (g->dk==2 || (g->dk==1 && g->comma))) {
          // the year belongs to the date: one item
          gd_date_lines(g, "date", y, 0, adj);
        } else {
          gd_put(g, "parsed number part: year: %lld", y);
          if (adj) g->adj_from = y+1;
          g->last = L_OTHER;
        }
        g->dk = 0;
        continue;
      }
      // 4 digits alone: HHMM
      if (n==4) {
        if (g->have_time) {
          g->multi = "time";
          break;
        }
        g->hour = num(s, 2), g->min = num(s+2, 2), g->sec = g->nano = g->frac = 0;
        g->have_time = 1;
        s = t;
        gd_time_item(g, 1);
        continue;
      }
      return gd_bad(g, 0);
    }

    return gd_bad(g, 0);
  }

  gd_flush(g);

  return 0;
}

// The date and time of tm for the trace, with the zone of the string
static char *gd_ymd(char *buf, struct tm *tm, char *zsuf)
{
  sprintf(buf, "(Y-M-D) %d-%02d-%02d %02d:%02d:%02d%s", tm->tm_year+1900,
    tm->tm_mon+1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, zsuf);

  return buf;
}

// tm as seconds, and tm itself is made right (31 February is in March)
static time_t gd_mk(struct tm *tm, int zoned)
{
  return zoned ? timegm(tm) : mktime(tm);
}

// The fields the user typed do not make a date: say what is different in
// what the system makes of them
static void gd_invalid(struct tm *user, struct tm *norm, int dayerr)
{
  char a[96], b[96], ruler[80];
  int i, diff[6] = {
    user->tm_year!=norm->tm_year, user->tm_mon!=norm->tm_mon,
    user->tm_mday!=norm->tm_mday, user->tm_hour!=norm->tm_hour,
    user->tm_min!=norm->tm_min, user->tm_sec!=norm->tm_sec},
    col[6] = {39, 44, 47, 50, 53, 56}, wid[6] = {4, 2, 2, 2, 2, 2};
  // an hour that is not there in the zone: all fields are in range
  int dst = !dayerr && user->tm_mon>=0 && user->tm_mon<12 && user->tm_hour<24
    && user->tm_min<60 && user->tm_sec<60 && user->tm_mday>=1
    && user->tm_mday<=dim(user->tm_year+1900, user->tm_mon);

  memset(ruler, ' ', sizeof(ruler));
  for (i = 0; i<6; i++) if (diff[i]) memset(ruler+col[i], '-', wid[i]);
  for (i = sizeof(ruler)-1; i && ruler[i-1]==' '; i--);
  ruler[i] = 0;
  memcpy(ruler, "date:", 5);
  gd_pr("error: invalid date/time value:");
  gd_pr("    user provided time: '%s'", gd_ymd(a, user, ""));
  gd_pr("       normalized time: '%s'", gd_ymd(b, norm, ""));
  fprintf(stderr, "%s\n", ruler);
  gd_pr("     possible reasons:");
  if (dayerr) gd_pr("       invalid day/month combination;");
  else if (dst) gd_pr("       nonexistent due to daylight-saving time;");
  gd_pr("       numeric values overflow;");
  gd_pr("       missing timezone");
}

// Parse str relative to *t (now), set *t and *nano. Returns 0, -1 if the
// string isn't in a form understood here, or -2 for a date that doesn't exist.
int parse_gnudate(char *str, time_t *t, unsigned *nano)
{
  struct gd g = {};
  struct tm tm, tmp;
  char *s = str, zsuf[24] = "", buf[128], zb[16], *e;
  time_t base = *t, cur, after;
  long long ll;
  int len = 0, zoned, od, ay, am;

  while (isspace(*s)) s++;

  // @SECONDS[.FRAC]
  if (*s=='@' && 1==sscanf(s, "@%lld%n", &ll, &len)) {
    *nano = 0;
    s += len;
    if (*s=='.') for (len = 0, s++; len<9; len++) {
      *nano *= 10;
      if (isdigit(*s)) *nano += *s++-'0';
    }
    gd_pr("parsed number of seconds part: number of seconds: %lld", ll);
    while (isspace(*s)) s++;
    if (isalpha(*s)) {
      char *w = s;

      while (isalpha(*s)) s++;
      if (!word_known(w, s-w)) return gd_unknown(&g, w, s-w, s);
    }
    if (*s) return gd_bad(&g, 0);
    gd_pr("input timezone: '@timespec' - always UTC");
    *t = ll;

    return 0;
  }

  localtime_r(&base, &tm);
  g.cur_year = tm.tm_year+1900;
  if (gd_parse(&g, s)) return -1;

  // Nothing to read: the day is today and the time 00:00:00
  if (g.last==L_NONE && !g.multi) {
    g.hour = g.min = g.sec = g.nano = g.frac = 0;
    g.have_time = 1;
    gd_time_item(&g, 1);
    gd_flush(&g);
  }

  // A zone alone is midnight
  if ((g.have_zone || g.have_lz) && !g.have_time && !g.have_rel)
    g.have_date = 1;

  // Fields: start from the current time (as the clock shows it here: the
  // zone of the string is put on these fields)
  zoned = g.have_zone;
  if (zoned) sprintf(zsuf, " TZ=%s", zone_txt(g.zone, zb));

  if (gd_debug) {
    if (zoned) gd_pr("input timezone: parsed date/time string (%s)",
      zone_txt(g.zone, zb));
    else if (gd_tzstr) gd_pr("input timezone: TZ=\"%s\" in date string",
      gd_tzstr);
    else if (gd_utc)
      gd_pr("input timezone: TZ=\"UTC0\" environment value or -u");
    else if ((e = getenv("TZ"))) gd_pr("input timezone: TZ=\"%s\" environment value%s",
      e, g.lz_dst ? ", dst" : "");
    else gd_pr("input timezone: system default");
  }
  if (g.multi) {
    gd_pr("error: seen multiple %s parts", g.multi);

    return -2;
  }
  if (g.adj_from) gd_pr("warning: adjusting year value %d to %d", g.adj_from-1,
    g.year);

  if (g.have_time) {
    if (g.ampm ? (g.hour<1 || g.hour>12) : g.hour>23) {
      gd_pr("error: invalid hour %d%s", g.hour,
        g.ampm==1 ? "am" : g.ampm==2 ? "pm" : "");

      return -2;
    }
    if (g.ampm==1 && g.hour==12) g.hour = 0;
    else if (g.ampm==2 && g.hour<12) g.hour += 12;
    gd_pr("using specified time as starting value: '%02d:%02d:%02d'", g.hour,
      g.min, g.sec);
  } else if (g.have_date) gd_pr("warning: using midnight as starting time: 00:00:00");
  else gd_pr("using current time as starting value: '%02d:%02d:%02d'",
    tm.tm_hour, tm.tm_min, tm.tm_sec);
  if (!(g.have_year || g.have_mon || g.have_day || g.have_wd))
    gd_pr("using current date as starting value: '(Y-M-D) %04d-%02d-%02d'",
      tm.tm_year+1900, tm.tm_mon+1, tm.tm_mday);

  if (g.have_year) tm.tm_year = g.year-1900;
  if (g.have_mon) tm.tm_mon = g.mon;
  if (g.have_day) tm.tm_mday = g.day;
  else if (g.have_mon || g.have_year) tm.tm_mday = 1;
  if (g.have_date || g.have_time) {
    if (g.have_time) {
      tm.tm_hour = g.hour, tm.tm_min = g.min, tm.tm_sec = g.sec;
      *nano = g.nano;
    } else tm.tm_hour = tm.tm_min = tm.tm_sec = *nano = 0;
    tm.tm_isdst = g.have_lz ? g.lz_dst : -1;
  }

  // A weekday with a day of the month is left out (as GNU)
  if (g.have_wd && g.have_day)
    gd_pr("warning: day (%s) ignored when explicit dates are given", g.wdname);

  // Check what was typed, mktime() would roll it over
  if (g.have_date || g.have_time) {
    tmp = tm;
    gd_mk(&tmp, zoned);
    if (tmp.tm_year!=tm.tm_year || tmp.tm_mon!=tm.tm_mon
      || tmp.tm_mday!=tm.tm_mday || tmp.tm_hour!=tm.tm_hour
      || tmp.tm_min!=tm.tm_min || tmp.tm_sec!=tm.tm_sec) {
      if (gd_debug) gd_invalid(&tm, &tmp, tm.tm_mday!=tmp.tm_mday);

      return -2;
    }
  }

  // Weekday: "monday" is today or later, "next monday" after today, "last
  // monday" before today, "this monday" today or later, "third monday" the
  // third from today. It is found from the date before the relative items
  // are added.
  if (g.have_wd && !g.have_day) {
    int diff;

    tmp = tm;
    if (gd_mk(&tmp, zoned)==-1 && tmp.tm_year!=69) return -1;
    diff = (g.wd-tmp.tm_wday+7)%7;
    if (g.wdord>0) diff += 7*(g.wdord-1)+(diff ? 0 : 7);
    else if (g.wdord<0) diff = diff ? diff-7 : -7;
    tm.tm_mday += diff;
    tm.tm_isdst = g.have_lz ? g.lz_dst : -1;
    gd_mk(&tm, zoned);
    gd_pr("new start date: '%s' is '%s'", g.wdname, gd_ymd(buf, &tm, zsuf));
  }
  if (g.have_wd || g.have_date || g.have_time) tm.tm_isdst = -1;
  gd_pr("starting date/time: '%s'", gd_ymd(buf, &tm, zsuf));

  // Relative items: years, months, days by the date
  if (g.rel[R_YEAR] || g.rel[R_MON] || g.rel[R_DAY]) {
    if (g.rel[R_YEAR] || g.rel[R_MON])
      gd_pr("warning: when adding relative months/years, it is recommended to specify the 15th of the months");
    if (g.rel[R_DAY] && (tm.tm_hour!=12 || tm.tm_min || tm.tm_sec))
      gd_pr("warning: when adding relative days, it is recommended to specify noon");
    od = tm.tm_mday;
    ll = tm.tm_mon+g.rel[R_MON];
    ay = tm.tm_year+1900+g.rel[R_YEAR]+ll/12-(ll%12<0);
    am = (ll%12+12)%12;
    tm.tm_year += g.rel[R_YEAR];
    tm.tm_mon += g.rel[R_MON];
    tm.tm_mday += g.rel[R_DAY];
    tm.tm_isdst = -1;
    cur = gd_mk(&tm, zoned);
    gd_pr("after date adjustment (%+lld years, %+lld months, %+lld days),",
      g.rel[R_YEAR], g.rel[R_MON], g.rel[R_DAY]);
    gd_pr("    new date/time = '%s'", gd_ymd(buf, &tm, zsuf));

    // 31 January and a month: the day is not in the month
    if (od>dim(ay, am)) {
      struct tm n = {.tm_year = ay-1900, .tm_mon = am, .tm_mday = od,
        .tm_hour = 12};

      timegm(&n);
      gd_pr("warning: month/year adjustment resulted in shifted dates:");
      gd_pr("     adjusted Y M D: %04d %02d %02d", ay, am+1, od);
      gd_pr("   normalized Y M D: %04d %02d %02d", n.tm_year+1900, n.tm_mon+1,
        n.tm_mday);
    }
  } else {
    tmp = tm;
    cur = gd_mk(&tmp, zoned);
  }
  if (zoned) cur -= g.zone*60;
  gd_pr("'%s' = %lld epoch-seconds", gd_ymd(buf, &tm, zsuf), (long long)cur);

  // hours, minutes and seconds are added to the time
  if (g.rel[R_HOUR] || g.rel[R_MIN] || g.rel[R_SEC]) {
    gd_pr("after time adjustment (%+lld hours, %+lld minutes, %+lld seconds, +0 ns),",
      g.rel[R_HOUR], g.rel[R_MIN], g.rel[R_SEC]);
    after = cur+g.rel[R_HOUR]*3600+g.rel[R_MIN]*60+g.rel[R_SEC];
    gd_pr("    new time = %lld epoch-seconds", (long long)after);
    localtime_r(&cur, &tmp);
    localtime_r(&after, &tm);
    if (tmp.tm_isdst!=tm.tm_isdst)
      gd_pr("warning: daylight saving time changed after time adjustment");
    cur = after;
  }
  *t = cur;

  return 0;
}
