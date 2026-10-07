/* getdate.c - parse the date strings of "date -d" and "touch -d"
 *
 * SPDX-License-Identifier: 0BSD
 *
 * Written for curio from the documented behaviour of the GNU programs
 * (date -d) as seen from their output: free order items separated by white
 * space or commas, which are
 *
 *   @SECONDS[.FRAC]        now today yesterday tomorrow noon midnight
 *   H:MM[:SS[.FRAC]] [am|pm]   H am|pm      zone: Z UTC GMT EST... +HH[[:]MM]
 *   YYYY-MM-DD  YYYYMMDD  M/D[/Y]  Month D[,] [Y]  D Month [Y]  Month
 *   weekday names, next|last|this WEEKDAY|UNIT
 *   [+-]N UNIT [ago]       UNIT is second minute hour day week fortnight
 *                          month year (plural and abbreviated forms)
 *
 * A date without a time means midnight, relative items alone keep the time
 * of day. Parsing is done in the local time zone ($TZ), a zone given in the
 * string overrides that.
 */

#include "toys.h"

struct gd {
  int year, mon, day, hour, min, sec, ampm; // ampm: 0 none, 1 am, 2 pm
  long nano;
  int have_date, have_time, have_year, have_mon, have_day, have_zone, zone;
  int have_wd, wd, wdord;                    // weekday 0-6, ordinal (-1 last)
  long long rel[7];                          // y mon day hour min sec weeks
  int last_rel;                              // index in rel[] of last item
};

enum { R_YEAR, R_MON, R_DAY, R_HOUR, R_MIN, R_SEC, R_WEEK };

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

// Unit word to rel[] index, with the multiplier for fortnights
static int unit_idx(char *s, int len, int *mult)
{
  struct { char *name; int idx, mult; } u[] = {
    {"second", R_SEC, 1}, {"sec", R_SEC, 1}, {"minute", R_MIN, 1},
    {"min", R_MIN, 1}, {"hour", R_HOUR, 1}, {"day", R_DAY, 1},
    {"week", R_WEEK, 1}, {"fortnight", R_WEEK, 2}, {"month", R_MON, 1},
    {"year", R_YEAR, 1}, {}
  };
  int i;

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

static int year2(long long y, int len)
{
  if (len<=2) return y<69 ? 2000+y : 1900+y;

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

// Parse H[:MM[:SS[.frac]]] at *p (digits already known), advance *p
static int get_time(struct gd *g, char **p)
{
  char *s = *p;
  int n = ndigits(s);

  if (n>2) return 0;
  g->hour = num(s, n);
  s += n;
  g->min = g->sec = 0;
  g->nano = 0;
  if (*s==':' && isdigit(s[1])) {
    s++;
    n = ndigits(s);
    if (n>2) return 0;
    g->min = num(s, n);
    s += n;
    if (*s==':' && isdigit(s[1])) {
      s++;
      n = ndigits(s);
      if (n>2) return 0;
      g->sec = num(s, n);
      s += n;
      if ((*s=='.' || *s==',') && isdigit(s[1])) {
        int i;

        for (s++, i = 0; i<9; i++) {
          g->nano *= 10;
          if (isdigit(*s)) g->nano += *s++-'0';
        }
        while (isdigit(*s)) s++;
      }
    }
  }
  g->have_time = 1;
  *p = s;

  return 1;
}

static void rel_add(struct gd *g, int idx, long long n)
{
  g->rel[idx] += n;
  g->last_rel = idx;
}

// Parse the string. Returns 0 for success, -1 if it can't be understood.
static int gd_parse(struct gd *g, char *s)
{
  char *start = s;

  g->last_rel = -1;
  for (;;) {
    int n, sign = 0, len;
    char *w;

    while (isspace(*s) || *s==',') s++;
    if (!*s) break;

    // @seconds is handled by the caller. Words:
    if (isalpha(*s)) {
      int i, mult = 1;

      for (w = s; isalpha(*s); s++);
      len = s-w;
      if (*s=='.' && len<=4) s++; // "Jan." "Mon."

      if (len==3 && !strncasecmp(w, "ago", 3)) {
        if (g->last_rel<0) return -1;
        g->rel[g->last_rel] = -g->rel[g->last_rel];
      } else if (len==2 && (!strncasecmp(w, "am", 2)
        || !strncasecmp(w, "pm", 2))) {
        if (!g->have_time || g->ampm || g->hour<1 || g->hour>12) return -1;
        g->ampm = (*w|32)=='a' ? 1 : 2;
      } else if (len==1 && (*w|32)=='t' && isdigit(*s)) {
        // a bare T separates date and time in ISO format
      } else if (len==3 && !strncasecmp(w, "now", 3)) {
      } else if (len==5 && !strncasecmp(w, "today", 5)) {
      } else if (len==9 && !strncasecmp(w, "yesterday", 9)) rel_add(g, R_DAY, -1);
      else if (len==8 && !strncasecmp(w, "tomorrow", 8)) rel_add(g, R_DAY, 1);
      else if (len==4 && !strncasecmp(w, "noon", 4)) {
        g->hour = 12, g->min = g->sec = 0, g->have_time = 1;
      } else if (len==8 && !strncasecmp(w, "midnight", 8)) {
        g->hour = g->min = g->sec = 0, g->have_time = 1;
      } else if (len>=3 && (i = word_idx(w, len, months, 3))>=0) {
        if (g->have_mon) return -1;
        g->mon = i;
        g->have_mon = g->have_date = 1;
        // "Jan 2 2020" "Jan 2, 2020" "Jan 2020" handled by number rules below
      } else if (len>=3 && (i = word_idx(w, len, days, 3))>=0) {
        if (g->have_wd) return -1;
        g->have_wd = g->have_date = 1;
        g->wd = i;
      } else if ((i = zone_name(w, len, &mult))) {
        if (g->have_zone) return -1;
        g->have_zone = 1;
        g->zone = mult;
      } else if (len==4 && (!strncasecmp(w, "next", 4)
        || !strncasecmp(w, "last", 4) || !strncasecmp(w, "this", 4))) {
        // handled below
      } else {
        char *ords[] = {"first", "second", "third", "fourth", "fifth", "sixth",
          "seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth", 0};

        if ((i = word_idx(w, len, ords, 5))>=0 && len>=5) {
          // "third day": same as "3 day"
          while (isspace(*s)) s++;
          for (w = s; isalpha(*s); s++);
          if ((n = unit_idx(w, s-w, &mult))<0) return -1;
          rel_add(g, n, (long long)(i+1)*mult);
          continue;
        }
        return -1;
      }

      // next/last/this need a unit or weekday after them
      if (len==4 && (!strncasecmp(w, "next", 4) || !strncasecmp(w, "last", 4)
        || !strncasecmp(w, "this", 4))) {
        int ord = !strncasecmp(w, "next", 4) ? 1 : !strncasecmp(w, "last", 4)
          ? -1 : 0;

        while (isspace(*s)) s++;
        for (w = s; isalpha(*s); s++);
        if ((i = word_idx(w, s-w, days, 3))>=0 && s-w>=3) {
          if (g->have_wd) return -1;
          g->have_wd = g->have_date = 1;
          g->wd = i;
          g->wdord = ord ? ord : 2; // 2: this
        } else if ((n = unit_idx(w, s-w, &mult))>=0)
          rel_add(g, n, ord*mult);
        else return -1;
      }
      continue;
    }

    // Signs: relative amounts "+1 day", zone offsets "+0100" "-08:00"
    if ((*s=='+' || *s=='-') && isdigit(s[1])) {
      sign = *s=='-' ? -1 : 1;
      s++;
      n = ndigits(s);
      // zone offset after a time (not followed by a unit word)
      {
        char *t = s+n;
        int hh, mm = 0, k = n;

        if (*t==':' && isdigit(t[1])) {
          mm = ndigits(t+1) == 2 ? num(t+1, 2) : -1;
          if (mm<0) return -1;
          hh = num(s, n);
          t += 3;
          k = 4;
        } else hh = n<=2 ? num(s, n) : num(s, n)/100, mm = n>2 ? num(s, n)%100 : 0;
        while (isspace(*t)) t++;
        if (g->have_time && !g->have_zone && !isalpha(*t) && k<=4) {
          g->have_zone = 1;
          g->zone = sign*(hh*60+mm);
          s = *(s+n)==':' ? s+n+3 : s+n;
          continue;
        }
      }
    }

    // Numbers
    if (isdigit(*s)) {
      char *t;

      n = ndigits(s);
      t = s+n;

      // Time of day: H:MM
      if (*t==':' && isdigit(t[1])) {
        if (g->have_time) return -1;
        if (!get_time(g, &s)) return -1;
        continue;
      }

      // ISO date YYYY-MM-DD (also with a trailing time after 'T')
      if (*t=='-' && n>=3 && isdigit(t[1])) {
        long long y = num(s, n);
        int m, d = 1, k;

        t++;
        k = ndigits(t);
        if (k<1 || k>2) return -1;
        m = num(t, k);
        t += k;
        if (*t=='-' && isdigit(t[1])) {
          t++;
          k = ndigits(t);
          if (k<1 || k>2) return -1;
          d = num(t, k);
          t += k;
        }
        if (g->have_year || g->have_mon || g->have_day) return -1;
        g->year = y, g->mon = m-1, g->day = d;
        g->have_year = g->have_mon = g->have_day = g->have_date = 1;
        s = t;
        continue;
      }

      // M/D[/Y]
      if (*t=='/' && isdigit(t[1])) {
        int m = num(s, n), d, k;

        t++;
        k = ndigits(t);
        d = num(t, k);
        t += k;
        if (g->have_year || g->have_mon || g->have_day) return -1;
        if (*t=='/' && isdigit(t[1])) {
          t++;
          k = ndigits(t);
          g->year = year2(num(t, k), k);
          g->have_year = 1;
          t += k;
        }
        g->mon = m-1, g->day = d;
        g->have_mon = g->have_day = g->have_date = 1;
        s = t;
        continue;
      }

      // YYYYMMDD[THHMMSS]
      if (n==8 && !g->have_day && !g->have_mon) {
        g->year = num(s, 4), g->mon = num(s+4, 2)-1, g->day = num(s+6, 2);
        // not YYYYMMDD? (could be the POSIX MMDDhhmm of date)
        if (g->mon<0 || g->mon>11 || g->day<1 || g->day>31) return -1;
        g->have_year = g->have_mon = g->have_day = g->have_date = 1;
        s += 8;
        continue;
      }
      // HHMMSS after a T was split above: 6 digits following "T"
      if (n==6 && s>start && (s[-1]|32)=='t' && !g->have_time) {
        g->hour = num(s, 2), g->min = num(s+2, 2), g->sec = num(s+4, 2);
        g->have_time = 1;
        s += 6;
        continue;
      }

      // Number followed by a unit: relative item. Month name: day of month.
      {
        char *u = t;
        int mult = 1, idx;

        while (isspace(*u)) u++;
        for (w = u; isalpha(*u); u++);
        len = u-w;

        if (len && (idx = unit_idx(w, len, &mult))>=0 && len>2) {
          rel_add(g, idx, (sign ? sign : 1)*num(s, n)*mult);
          s = u;
          continue;
        }
        if (len>=3 && word_idx(w, len, months, 3)>=0 && !g->have_day && n<=2) {
          g->day = num(s, n);
          g->have_day = g->have_date = 1;
          s = t;
          continue;
        }
        // am/pm after hour: "3 pm" "3pm"
        if (len==2 && (!strncasecmp(w, "am", 2) || !strncasecmp(w, "pm", 2))
          && n<=2 && !g->have_time) {
          g->hour = num(s, n), g->min = g->sec = g->nano = 0;
          g->have_time = 1;
          s = t;
          continue;
        }
      }

      // Day of month after a month name, year after the day
      if (g->have_mon && !g->have_day && n<=2) {
        g->day = num(s, n);
        g->have_day = 1;
        s = t;
        continue;
      }
      if (!g->have_year && n<=4 && (g->have_mon || g->have_day)) {
        g->year = year2(num(s, n), n);
        g->have_year = 1;
        s = t;
        continue;
      }
      // 4 digits alone: HHMM
      if (n==4 && !g->have_time) {
        g->hour = num(s, 2), g->min = num(s+2, 2), g->sec = g->nano = 0;
        g->have_time = 1;
        s = t;
        continue;
      }
      return -1;
    }

    return -1;
  }

  return 0;
}

// Parse str relative to *t (now), set *t and *nano. Returns 0, -1 if the
// string isn't in a form understood here, or -2 for a date that doesn't exist.
int parse_gnudate(char *str, time_t *t, unsigned *nano)
{
  struct gd g = {};
  struct tm tm;
  char *s = str;
  time_t base = *t;
  long long ll;
  int len = 0;

  while (isspace(*s)) s++;
  *nano = 0;

  // @SECONDS[.FRAC]
  if (*s=='@' && 1==sscanf(s, "@%lld%n", &ll, &len)) {
    s += len;
    if (*s=='.') for (len = 0, s++; len<9; len++) {
      *nano *= 10;
      if (isdigit(*s)) *nano += *s++-'0';
    }
    while (isspace(*s)) s++;
    if (*s) return -1;
    *t = ll;

    return 0;
  }

  if (gd_parse(&g, s)) return -1;

  // Fields: start from the current time in the zone in use
  if (g.have_zone) {
    time_t shifted = base+g.zone*60;

    gmtime_r(&shifted, &tm);
  } else localtime_r(&base, &tm);
  tm.tm_isdst = -1;

  if (g.have_year) tm.tm_year = g.year-1900;
  if (g.have_mon) tm.tm_mon = g.mon;
  if (g.have_day) tm.tm_mday = g.day;
  else if (g.have_mon || g.have_year) tm.tm_mday = 1;
  if (g.have_date || g.have_time) {
    if (g.have_time) {
      if (g.ampm==1 && g.hour==12) g.hour = 0;
      else if (g.ampm==2 && g.hour<12) g.hour += 12;
      tm.tm_hour = g.hour, tm.tm_min = g.min, tm.tm_sec = g.sec;
      *nano = g.nano;
    } else tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
  }

  // Check what was typed, before mktime() would roll it over
  if (g.have_mon && (g.mon<0 || g.mon>11)) return -2;
  if (g.have_day && (g.day<1 || g.day>dim(tm.tm_year+1900, tm.tm_mon))) return -2;
  if (g.have_time && (g.hour>24 || g.min>59 || g.sec>60)) return -2;

  // Weekday: "monday" is today or later, "next monday" after today, "last
  // monday" before today, "this monday" today or later. It is found from the
  // date before the relative items are added, and a date with a day of the
  // month in it (as GNU) leaves it out.
  if (g.have_wd && !g.have_day) {
    time_t tmp;
    struct tm t2 = tm;
    int diff;

    t2.tm_isdst = -1;
    if (g.have_zone) tmp = timegm(&t2); else tmp = mktime(&t2);
    if (tmp==-1 && t2.tm_year!=69) return -1;
    diff = (g.wd-t2.tm_wday+7)%7;
    if (g.wdord==1 && !diff) diff = 7;
    else if (g.wdord==-1) diff = diff ? diff-7 : -7;
    tm.tm_mday += diff;
  }

  // Relative items
  tm.tm_year += g.rel[R_YEAR];
  tm.tm_mon += g.rel[R_MON];
  tm.tm_mday += g.rel[R_DAY]+7*g.rel[R_WEEK];
  tm.tm_hour += g.rel[R_HOUR];
  tm.tm_min += g.rel[R_MIN];
  tm.tm_sec += g.rel[R_SEC];

  if (g.have_zone) *t = timegm(&tm)-g.zone*60;
  else {
    tm.tm_isdst = -1;
    *t = mktime(&tm);
  }

  return 0;
}
