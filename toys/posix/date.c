/* date.c - set/get the date
 *
 * Copyright 2012 Andre Renaud <andre@bluewatersys.com>
 *
 * See http://opengroup.org/onlinepubs/9699919799/utilities/date.html
 *
 * Note: setting a 2 year date is 50 years back/forward from today,
 * not posix's hardwired magic dates.

USE_DATE(NEWTOY(date, "(debug)(rfc-3339):f:(file)d:(date)D:I(iso-8601):;r:(reference)s:(set)u(utc)(universal)R(rfc-email)[!dr]", TOYFLAG_BIN))

config DATE
  bool "date"
  default y
  help
    usage: date [-uR] [-I RES] [-r FILE] [-d DATE] [-f FILE] [+DISPLAY_FORMAT] [-D SET_FORMAT] [SET]

    Set/get the current date/time. With no SET shows the current date.

    -d	Show DATE instead of current time (convert date format)
    -D	+FORMAT for SET or -d (instead of MMDDhhmm[[CC]YY][.ss])
    -f	Show the date of each line of FILE (as -d)
    -I RES	ISO 8601 with RESolution d=date/h=hours/m=minutes/s=seconds/n=ns
    -R	RFC 5322 format (--rfc-email)
    -r	Use modification time of FILE instead of current date
    --rfc-3339=date|seconds|ns	RFC 3339 format
    -s DATE	Set the system clock to DATE.
    -u	Use UTC instead of current timezone
    --debug	Describe how DATE was read, and the result (to stderr)

    Supported input formats:

    MMDDhhmm[[CC]YY][.ss]     POSIX (not with -d)
    @UNIXTIME[.FRACTION]      seconds since midnight 1970-01-01
    YYYY-MM-DD [hh:mm[:ss]]   ISO 8601
    hh:mm[:ss]                24-hour time today
    Jan 2 2020, 2 Jan 2020    month names, also 01/02/2020 and 20200102
    now yesterday tomorrow, weekday names (Mon, next monday, third friday)
    +1 day, 3 weeks ago, next month   relative to the rest of the string

    All input formats can be followed by fractional seconds, and/or a UTC
    offset such as -0800.

    All input formats can be preceded by TZ="id" to set the input time zone
    separately from the output time zone. Otherwise $TZ sets both.

    +FORMAT specifies display format string using strftime(3) syntax:

    %% literal %             %n newline              %t tab
    %S seconds (00-60)       %M minute (00-59)       %m month (01-12)
    %H hour (0-23)           %I hour (01-12)         %p AM/PM
    %y short year (00-99)    %Y year                 %C century
    %a short weekday name    %A weekday name         %u day of week (1-7, 1=mon)
    %b short month name      %B month name           %Z timezone name
    %j day of year (001-366) %d day of month (01-31) %e day of month ( 1-31)
    %N nanosec (output only)

    %U Week of year (0-53 start Sunday)   %W Week of year (0-53 start Monday)
    %V Week of year (1-53 start Monday, week < 4 days not part of this year)

    %F "%Y-%m-%d"   %R "%H:%M"        %T "%H:%M:%S"        %z  timezone (-0800)
    %D "%m/%d/%y"   %r "%I:%M:%S %p"  %h "%b"              %:z timezone (-08:00)
    %x locale date  %X locale time    %c locale date/time  %s  unix epoch time
*/

#define FOR_date
#include "toys.h"

GLOBALS(
  char *s, *r, *I, *D, *d, *f, *rfc3339;

  unsigned nano;
)

// For --debug: the globals of lib/getdate.c
extern int gd_debug, gd_utc;
extern char *gd_tzstr;

// --debug: what was done, as "date: ..." lines on stderr
static void debug_line(char *fmt, ...)
{
  va_list va;

  fputs("date: ", stderr);
  va_start(va, fmt);
  vfprintf(stderr, fmt, va);
  va_end(va);
  fputc('\n', stderr);
}

// The time as the zone of the string (TZ="...") or the local zone has it
static void debug_time(time_t t, int local)
{
  struct tm tm;
  char off[16] = "UTC", *old = NULL;
  int swap = local && gd_tzstr;

  if (swap) {
    if ((old = getenv("TZ"))) old = xstrdup(old);
    setenv("TZ", gd_tzstr, 1);
    tzset();
  }
  if (local) {
    long z;

    localtime_r(&t, &tm);
    z = tm.tm_gmtoff<0 ? -tm.tm_gmtoff : tm.tm_gmtoff;
    sprintf(off, "UTC%c%02ld", tm.tm_gmtoff<0 ? '-' : '+', z/3600);
    if (z%3600) sprintf(off+strlen(off), ":%02ld", z%3600/60);
  } else gmtime_r(&t, &tm);
  if (swap) {
    if (old) setenv("TZ", old, 1);
    else unsetenv("TZ");
    tzset();
    free(old);
  }
  debug_line("final: (Y-M-D) %d-%02d-%02d %02d:%02d:%02d (%s)",
    tm.tm_year+1900, tm.tm_mon+1, tm.tm_mday, tm.tm_hour, tm.tm_min,
    tm.tm_sec, off);
}

// --debug, after the date was read: the zone, the result and the format
static void debug_final(char *format_string, time_t t, int dated)
{
  if (dated) {
    char *e = gd_tzstr ? gd_tzstr : getenv("TZ");

    debug_line("timezone: %s", FLAG(u) ? "Universal Time" : e
      ? xmprintf("TZ=\"%s\" environment value", e) : "system default");
    debug_line("final: %lld.%09u (epoch-seconds)", (long long)t, TT.nano);
    debug_time(t, 0);
    debug_time(t, 1);
  }
  debug_line("output format: %s", quote_name(format_string, Q_LOCALE));
}

// Handles any leading `TZ="blah" ` in the input string.
static void parse_date(char *str, time_t *t, int gnu)
{
  char *new_tz = NULL, *old_tz QUIET, *s = str, *q = NULL;
  struct timespec ts;
  int i = 0;

  gd_tzstr = NULL;
  if (!strncmp(str, "TZ=\"", 4)) {
    // Extract the time zone and skip any whitespace.
    new_tz = str+4;
    if (!(q = str = strchr(new_tz, '"'))) xvali_date(0, s);
    *str++ = 0;
    while (isspace(*str)) str++;

    // Switch $TZ.
    old_tz = getenv("TZ");
    setenv("TZ", new_tz, 1);
    tzset();
    gd_tzstr = xstrdup(new_tz);
  }

  // The time is kept to the nanosecond for a string with no date or time
  clock_gettime(CLOCK_REALTIME, &ts);
  *t = ts.tv_sec;
  TT.nano = ts.tv_nsec;
  if (gnu) i = parse_gnudate(str, t, &TT.nano);
  if (q) *q = '"';
  if (i==-2) xvali_date(0, s);
  if (!gnu || i) {
    xparsedate(str, t, &TT.nano, 1);
    if (gnu && gd_debug)
      debug_line("parsed with the formats of the old numeric forms");
  }
  if (new_tz) {
    if (old_tz) setenv("TZ", old_tz, 1);
    else unsetenv("TZ");
  }
}

// Print strftime plus %N and %:z escape(s). Note: modifies fmt in those cases.
static void puts_time(char *fmt, struct tm *tm)
{
  char *s, *snap, *out;

  for (s = fmt;;s++) {
    long n = 0;

    // Find next %N/%:z or end of format string.
    if (*(snap = s)) {
      if (*s != '%') continue;
      if (*++s == 'N') n = 9;
      else if (isdigit(*s) && s[1] == 'N') n = *s++-'0';
      else if (*s == ':' && s[1] == 'z') s++, n++;
      else if (*s == 'q') n = 0;
      else continue;
    }

    // Only modify input string if needed (default format is constant string).
    if (*s) *snap = 0;
    // Do we have any regular work for strftime to do?
    out = toybuf;
    if (*fmt) {
      if (!strftime(out, sizeof(toybuf)-12, fmt, tm))
        perror_exit("bad format '%s'", fmt);
      out += strlen(out);
    }
    // Do we have any custom formatting to append to that?
    if (*s == 'N') {
      sprintf(out, "%09u", TT.nano);
      out[n] = 0;
    } else if (*s == 'q') {
      sprintf(out, "%d", tm->tm_mon/3+1);
    } else if (*s == 'z') {
      strftime(out, 10, "%z", tm);
      memmove(out+4, out+3, strlen(out+3)+1);
      out[3] = ':';
    }
    xputsn(toybuf);
    if (!*s || !*(fmt = s+1)) break;
  }
  xputc('\n');
}

void date_main(void)
{
  char *setdate = *toys.optargs, *format_string = "%a %b %e %H:%M:%S %Z %Y",
    *tz = NULL;
  time_t t;

  if (toys.optc>1)
    error_exit("extra operand %s", quote_name(toys.optargs[1], Q_LOCALE));
  if (FLAG(debug)) gd_debug = 1;

  if (FLAG(I)) {
    char *iso_formats[] = {"%F","%FT%H%:z","%FT%R%:z","%FT%T%:z","%FT%T,%N%:z"};
    int i = stridx("dhmsn", (TT.I && *TT.I) ? *TT.I : 'd');

    if (i<0) help_exit("bad -I: %s", TT.I);
    format_string = xstrdup(iso_formats[i]);
  }

  if (FLAG(u)) {
    tz = getenv("TZ");
    setenv("TZ", "UTC", 1);
    tzset();
    gd_utc = 1;
  }

  if (FLAG(R)) format_string = xstrdup("%a, %d %b %Y %H:%M:%S %z");
  if (TT.rfc3339) {
    char *rfc[] = {"%F", "%F %T%:z", "%F %T.%N%:z"};
    int i = stridx("dsn", *TT.rfc3339);

    if (i<0 || (TT.rfc3339[1] && strcmp(TT.rfc3339, i==0 ? "date" :
      i==1 ? "seconds" : "ns"))) error_exit("invalid argument '%s' for '--rfc-3339'", TT.rfc3339);
    format_string = xstrdup(rfc[i]);
  }

  if (toys.optc && *toys.optargs[0] == '+') {
    format_string = toys.optargs[0]+1;
    setdate = 0;
  }

  // -f FILE: show each line as with -d
  if (TT.f) {
    FILE *fp = !strcmp(TT.f, "-") ? stdin : xfopen(TT.f, "r");
    char *line = 0;
    size_t len = 0;

    while (getline(&line, &len, fp)>0) {
      line[strcspn(line, "\n")] = 0;
      if (!*line) continue;
      parse_date(line, &t, 1);
      if (FLAG(debug)) debug_final(format_string, t, 1);
      puts_time(xstrdup(format_string), localtime(&t));
    }
    free(line);
    if (fp != stdin) fclose(fp);
    if (FLAG(u)) {
      if (tz) setenv("TZ", tz, 1);
      else unsetenv("TZ");
      tzset();
    }

    return;
  }

  if (TT.d) {
    if (TT.D) {
      struct tm tm = {};
      char *s = strptime(TT.d, TT.D+(*TT.D=='+'), &tm);

      t = (s && !*s) ? xvali_date(&tm, s) : xvali_date(0, TT.d);
    } else parse_date(TT.d, &t, 1);
  } else {
    struct timespec ts;
    struct stat st;

    if (TT.r) {
      xstat(TT.r, &st);
      ts = st.st_mtim;
    } else clock_gettime(CLOCK_REALTIME, &ts);

    t = ts.tv_sec;
    TT.nano = ts.tv_nsec;
  }

  if (FLAG(s)) {
    if (setdate) help_exit("can't set two dates at once");
    setdate = TT.s;
  }

  // Fall through to display if no arguments
  if (!setdate);
  // Supplying a format argument means display
  else if (toys.optc && *toys.optargs[0] == '+')
    format_string = toys.optargs[0]+1;

  // Set the date
  else {
    struct timeval tv;

    parse_date(setdate, &t, FLAG(s));
    tv.tv_sec = t;
    tv.tv_usec = TT.nano/1000;
    if (settimeofday(&tv, NULL) < 0) perror_msg("cannot set date");
  }

  if (FLAG(debug)) debug_final(format_string, t, !!TT.d);

  puts_time(format_string, localtime(&t));

  if (FLAG(u)) {
    if (tz) setenv("TZ", tz, 1);
    else unsetenv("TZ");
    tzset();
  }
  if (CFG_TOYBOX_FREE && FLAG(I)) free(format_string);
}
