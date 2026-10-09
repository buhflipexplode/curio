/* ps.c - show process list
 *
 * Copyright 2015 Rob Landley <rob@landley.net>
 *
 * See http://pubs.opengroup.org/onlinepubs/9699919799/utilities/ps.html
 * And http://kernel.org/doc/Documentation/filesystems/proc.txt Table 1-4
 * And linux kernel source fs/proc/array.c function do_task_stat()
 *
 * Deviations from posix: no -n because /proc/self/wchan exists; we use -n to
 * mean "show numeric users and groups" instead.
 * Posix says default output should have field named "TTY" but if you "-o tty"
 * the same field should be called "TT" which is _INSANE_ and I'm not doing it.
 * Similarly -f outputs USER but calls it UID (we call it USER).
 * It also says that -o "args" and "comm" should behave differently but use
 * the same title, which is not the same title as the default output. (No.)
 * Select by session id is -s not -g. Posix doesn't say truncated fields
 * should end with "+" but it's pretty common behavior.
 *
 * Posix defines -o ADDR as "The address of the process" but the process
 * start address is a constant on any elf system with mmu. The procps ADDR
 * field always prints "-" with an alignment of 1, which is why it has 11
 * characters left for "cmd" in in 80 column "ps -l" mode. On x86-64 you
 * need 12 chars, leaving nothing for cmd: I.E. posix 2008 ps -l mode can't
 * be sanely implemented on 64 bit Linux systems. In procps there's ps -y
 * which changes -l by removing the "F" column and swapping RSS for ADDR,
 * leaving 9 chars for cmd, so we're using that as our -l output.
 *
 * Added a bunch of new -o fields posix doesn't mention, and we don't
 * label "ps -o command,args,comm" as "COMMAND COMMAND COMMAND". We don't
 * output argv[0] unmodified for -o comm or -o args (but procps violates
 * posix for -o comm anyway, it's stat[2] not argv[0]).
 *
 * Note: iotop is STAYROOT so it can read other process's /proc/$PID/io
 *       files (why they're not globally readable when the rest of proc
 *       data is...?) and get a global I/O picture. Normal top is NOT,
 *       even though you can -o AIO there, to give sysadmins the option
 *       to reduce security exposure.)
 *
 * TODO: ps aux (att & bsd style "ps -ax" vs "ps ax" behavior difference)
 * TODO: switch -fl to -y
 * TODO: thread support /proc/$d/task/%d/stat (and -o stat has "l")
 * TODO: iotop: Window size change: respond immediately. Why not padding
 *       at right edge? (Not adjusting to screen size at all? Header wraps?)
 * TODO: top: thread support and SMP
 * TODO: pgrep -f only searches the amount of cmdline that fits in toybuf.
 * TODO: pgrep qemu-system-i386 never matches because one char too long

USE_PS(NEWTOY(ps, "(cols):(columns):(width):(forest)C*q*k(sort)*P(ppid)*aAdeflMno*O*p(pid)*s(sid)*t(tty)*Tu(user)*U(User)*g(group)*G(Group)*wZh(no-headers)(no-header)xcHLmjFyV[+Ae][!oO]", TOYFLAG_BIN))
// stayroot because iotop needs root to read other process' proc/$$/io
// TOP and IOTOP have a large common option block used for common processing,
// the default values are different but the flags are in the same order.
USE_TOP(NEWTOY(top, ">0c(cmdline-toggle)S(accum-time-toggle)i(idle-toggle)E:(scale-summary-mem)e:(scale-task-mem)U*(filter-any-user)w#(width)V(version)1(single-cpu-toggle)O(list-fields)h(help)" "H(threads-show)k*o*(sort-override)p*(pid)u*(filter-only-euser)s#<1d%<100=3000(delay)m#n#<1(iterations)b(batch-mode)q", TOYFLAG_USR|TOYFLAG_BIN))
USE_IOTOP(NEWTOY(iotop, ">0AaKO" "Hk*o*p*u*s#<1=7d%<100=3000m#n#<1bq", TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_STAYROOT))
USE_PGREP(NEWTOY(pgrep, "(signal):(env)*AO:HVq:(queue)w(lightweight)F:(pidfile)r:(runstates)a(list-full)c(count)l(list-name)d:(delimiter)u*(euid)U*(uid)t*(terminal)s*(session)P*(parent)g*(pgroup)G*(group)f(full)n(newest)o(oldest)v(inverse)x(exact)L:i(ignore-case)[-no]", TOYFLAG_USR|TOYFLAG_BIN))
USE_PKILL(NEWTOY(pkill,    "(signal):(env)*AO:HVq:(queue)w(lightweight)F:(pidfile)r:(runstates)Qc(count)e(echo)d:(delimiter)u*(euid)U*(uid)t*(terminal)s*(session)P*(parent)g*(pgroup)G*(group)f(full)n(newest)o(oldest)v(inverse)x(exact)l:i(ignore-case)[-no]", TOYFLAG_USR|TOYFLAG_BIN))

config PS
  bool "ps"
  default y
  help
    usage: ps [-AadeFfHhjLlmnVwxyZ] [-C CMD,] [-gG GROUP,] [-k FIELD,] [-o FIELD,] [-p PID,] [-t TTY,] [-uU USER,]
    	ps [aAcefhjlnuwx] [o FIELD,] [p PID,]

    List processes. Arguments without a dash are BSD style letters: a (all
    with a terminal), x (without a terminal; with no a, only your own),
    u (user format), l (long), j (jobs), c (command name only), h (no header),
    n (numeric), w (wide), f (process tree, as --forest), e is accepted and
    ignored; o and p take the next argument.

    Which processes to show (-gGuUpPt selections may be comma separated lists):

    -A  All					-a  Has terminal not session leader
    -C  Command names (kernel thread name)	-q  PIDs (same as -p)
    -d  All but session leaders		-e  Synonym for -A
    -g  In GROUPs				-G  In real GROUPs (before sgid)
    -p  PIDs (--pid)			-P  Parent PIDs (--ppid)
    -s  In session IDs			-t  Attached to selected TTYs
    -T  Show threads also			-u  Owned by selected USERs
    -U  Real USERs (before suid)

    Output modifiers:

    -h  No header line (--no-headers)	-H  Process tree, two spaces per level
    --forest  Process tree drawn with \_ (BSD letter f)
    -j  Jobs format (PID,PGID,SID,TTY,TIME,CMD)
    -L  Show threads (like -T)		-m  Accepted and ignored
    -k  Sort FIELDs (-FIELD to reverse)	-M  Measure/pad future field widths
    -n  Show numeric USER and GROUP		-w  Wide output (don't truncate fields)
    --cols N  Cut the lines at N columns (also --columns, --width, $COLUMNS)
    -V  Show the version

    Which FIELDs to show. (-o HELP for list, default = -o PID,TTY,TIME,CMD)

    -f  Full listing (-o USER:8=UID,PID,PPID,C,START=STIME,TTY,TIME,ARGS=CMD)
    -F  Extra full listing (-f with SZ,RSS,PSR after C)
    -l  Long listing (-o F,S,UID,PID,PPID,C,PRI,NI,ADDR,SZ,WCHAN,TTY,TIME,CMD)
    -y  With -l: no F, RSS instead of ADDR
    -o  Output FIELDs instead of defaults, each with optional :size and =title
        (the list may be comma or space separated; COMM, ARGS, TTY, ETIME,
        PCPU, PMEM, SID, LWP, NLWP, START, LSTART use procps names and titles)
    -O  Add FIELDS to defaults
    -Z  Include LABEL

config TOP
  bool "top"
  default y
  help
    usage: top [-bcHhiOqSs1V] [-d SECS] [-E SCALE] [-e SCALE] [-m LINES] [-n NUM] [-o FIELD] [-p PIDS] [-U USER] [-u USER] [-w COLUMNS]

    Show process activity in real time. The summary and the process rows have
    the layout of procps top: PID USER PR NI VIRT RES %CPU %MEM TIME+ S COMMAND,
    in the order of the process tree, or sorted by the field of -o.

    -b	Batch mode (no tty); the width is -w, $COLUMNS or 80
    -c	Show the process name instead of the command line
    -d	Delay SECONDS between each cycle (default 3)
    -E -e	Memory scale of the summary and the tasks (k m g t p e)
    -H	Show threads
    -h	Show a short help text
    -i	Hide the processes that did not use the CPU
    -m	Maximum number of tasks to show
    -n	Exit after NUMBER iterations
    -O	List the field names and exit
    -o	Sort by FIELD (a leading - sorts upwards), no process tree
    -p	Show these PIDs
    -q	Quiet (no header lines)
    -S	Add the time of the children to TIME+
    -s	Number of the column that the interactive sort starts on (default 7,
	%CPU), -o overrides it; this is not procps' secure mode
    -U	Show these USERs (any of the user ids)
    -u	Show these USERs (effective user id)
    -V	Show the version
    -w	Output width (batch mode)
    -1	One line for all CPUs (default: one per CPU)
    -k	Fallback sort FIELDS (default -%CPU,-ETIME,-PID)

    Cursor UP/DOWN or LEFT/RIGHT to move list, SHIFT LEFT/RIGHT to change sort,
    space to force update, R to reverse sort, Q to exit.

# Requires CONFIG_IRQ_TIME_ACCOUNTING in the kernel for /proc/$$/io
config IOTOP
  bool "iotop"
  default y
  help
    usage: iotop [-AaKObq] [-n NUMBER] [-d SECONDS] [-p PID,] [-u USER,]

    Rank processes by I/O.

    -A	All I/O, not just disk
    -a	Accumulated I/O (not percentage)
    -H	Show threads
    -K	Kilobytes
    -k	Fallback sort FIELDS (default -[D]IO,-ETIME,-PID)
    -m	Maximum number of tasks to show
    -O	Only show processes doing I/O
    -o	Show FIELDS (default PID,PR,USER,[D]READ,[D]WRITE,SWAP,[D]IO,COMM)
    -s	Sort by field number (0-X, default 6)
    -b	Batch mode (no tty)
    -d	Delay SECONDS between each cycle (default 3)
    -n	Exit after NUMBER iterations
    -p	Show these PIDs
    -u	Show these USERs
    -q	Quiet (no header lines)

    Cursor LEFT/RIGHT to change sort, UP/DOWN move list, space to force
    update, R to reverse sort, Q to exit.

config PGREP
  bool "pgrep"
  default y
  help
    usage: pgrep [-aAcfilnovxw] [-d DELIM] [-L SIGNAL] [-O SECS] [-F FILE] [PATTERN] [-G GID,] [-g PGRP,] [-P PPID,] [-s SID,] [-t TERM,] [-U UID,] [-u EUID,] [--env NAME=VAL,]

    Search for process(es). PATTERN is an extended regular expression checked
    against command names.

    -a	Show the full command line
    -A	Leave out the ancestors of this process
    -c	Show only count of matches
    -d	Use DELIM instead of newline
    -F	Take the PIDs from FILE
    -L	Send SIGNAL instead of printing name
    -l	Show command name
    -f	Check full command line for PATTERN
    -i	Ignore case in PATTERN (--ignore-case)
    -G	Match real Group ID(s)
    -g	Match Process Group(s) (0 is current user)
    -n	Newest match only
    -o	Oldest match only
    -O	Only processes older than SECS seconds
    -P	Match Parent Process ID(s)
    -r	Match run states (D,S,Z...)
    -s	Match Session ID(s) (0 for current)
    -t	Match Terminal(s); an unknown terminal matches nothing
    -U	Match real User ID(s)
    -u	Match effective User ID(s)
    -v	Negate the match
    -w	Accepted (threads are not listed)
    -x	Match whole command (not substring)
    --env	Match processes with NAME=VALUE (or NAME) in the environment

config PKILL
  bool "pkill"
  default y
  help
    usage: pkill [-SIGNAL] [-AcefHinovx] [-q VALUE] [-O SECS] [-F FILE] [PATTERN] [-G GID,] [-g PGRP,] [-P PPID,] [-s SID,] [-t TERM,] [-U UID,] [-u EUID,] [--signal SIGNAL] [--env NAME=VAL,]

    Send a signal (default SIGTERM) to the processes that match, selected as
    with pgrep. The signal is a number or a name in capitals (-9, -KILL,
    -SIGKILL) and may be given after other options, or as --signal SIGNAL.

    -A	Leave out the ancestors of this process
    -c	Show the count of matches (the signal is sent too)
    -e	Show what is killed ("NAME killed (pid N)")
    -F	Take the PIDs from FILE
    -f	Check full command line for PATTERN
    -H	Only processes that have a handler for the signal
    -l SIG	Send SIG (an older way to give the signal)
    -O	Only processes older than SECS seconds
    -q	Send the signal with VALUE (sigqueue)
    -G	Match real Group ID(s)
    -g	Match Process Group(s) (0 is current user)
    -n	Newest match only
    -o	Oldest match only
    -P	Match Parent Process ID(s)
    -s	Match Session ID(s) (0 for current)
    -t	Match Terminal(s); an unknown terminal matches nothing
    -U	Match real User ID(s)
    -u	Match effective User ID(s)
    -x	Match whole command (not substring)
*/

#define FOR_ps
#include "toys.h"

GLOBALS(
  union {
    struct {
      struct arg_list *G, *g, *U, *u, *t, *s, *p, *O, *o, *P, *k, *q, *C;
      char *width, *columns, *cols;
    } ps;
    struct {
      long n, m, d, s;
      struct arg_list *u, *p, *o, *k;
      long w;
      struct arg_list *U;
      char *e, *E;
    } top;
    struct {
      char *L;
      struct arg_list *G, *g, *P, *s, *t, *U, *u;
      char *d, *r, *F, *q, *O;
      struct arg_list *env;
      char *sig;

      void *regexes, *snapshot;
      int signal;
      pid_t self, match;
    } pgrep;
  };

  struct ps_ptr_len {
    void *ptr;
    long len;
  } gg, GG, pp, PP, ss, tt, uu, UU;
  struct dirtree *threadparent;
  unsigned width, height, scroll;
  dev_t tty;
  void *fields, *kfields;
  long long ticks, bits, time;
  int kcount, forcek, sortpos, pidlen, gnuo, bsdtty, ncmds;
  char **cmds;
  int (*match_process)(long long *slot);
  void (*show_process)(void *tb);
)

// Linked list of -o fields selected for display, in order, with :len and =title

struct ofields {
  struct ofields *next, *prev;
  short which, len, reverse, bsd;
  char *title;
};

/* The function get_ps() reads all the data about one process, saving it in
 * toybox as a struct procpid. Simple ps calls then pass toybuf directly to
 * show_ps(), but features like sorting append a copy to a linked list
 * for further processing once all processes have been read.
 *
 * struct procpid contains a slot[] array of 64 bit values, with the following
 * data at each position in the array. Most is read from /proc/$PID/stat (see
 * https://kernel.org/doc/Documentation/filesystems/proc.txt table 1-4) but
 * we replace several fields with don't use with other data. */

enum {
 SLOT_pid,      /*process id*/            SLOT_ppid,      // parent process id
 SLOT_pgrp,     /*process group*/         SLOT_sid,       // session id
 SLOT_ttynr,    /*tty the process uses*/  SLOT_ttypgrp,   // pgrp of the tty
 SLOT_flags,    /*task flags*/            SLOT_minflt,    // minor faults
 SLOT_cminflt,  /*minor faults+child*/    SLOT_majflt,    // major faults
 SLOT_cmajflt,  /*major faults+child*/    SLOT_utime,     // user+kernel jiffies
 SLOT_stime,    /*kernel mode jiffies*/   SLOT_cutime,    // utime+child utime
 SLOT_cstime,   /*stime+child*/           SLOT_priority,  // priority level
 SLOT_nice,     /*nice level*/            SLOT_numthreads,// thread count
 SLOT_vmlck,    /*locked memory*/         SLOT_starttime, // jiffies after boot
 SLOT_vsize,    /*virtual memory size*/   SLOT_rss,       // resident set size
 SLOT_rsslim,   /*limit in bytes on rss*/ SLOT_startcode, // code segment addr
 SLOT_endcode,  /*code segment address*/  SLOT_startstack,// stack address
 SLOT_esp,      /*task stack pointer*/    SLOT_eip,       // instruction pointer
 SLOT_iobytes,  /*All I/O bytes*/         SLOT_diobytes,  // disk I/O bytes
 SLOT_utime2,   /*relative utime (top)*/  SLOT_uid,       // user id
 SLOT_ruid,     /*real user id*/          SLOT_gid,       // group id
 SLOT_rgid,     /*real group id*/         SLOT_exitsig,   // sent to parent
 SLOT_taskcpu,  /*CPU running on*/        SLOT_rtprio,    // realtime priority
 SLOT_policy,   /*man sched_setscheduler*/SLOT_blkioticks,// IO wait time
 SLOT_gtime,    /*guest jiffies of task*/ SLOT_cgtime,    // gtime+child
 SLOT_startbss, /*data/bss address*/      SLOT_endbss,    // end addr data+bss
// end of /proc/$PID/stat fields
 SLOT_upticks,  /*uptime-starttime*/      SLOT_argv0len,  // argv[0] length
 SLOT_uptime,   /*sysinfo.uptime*/        SLOT_totalram,  // sysinfo.totalram
 SLOT_vsz,      /*Virtual mem Size*/      SLOT_shr,       // Shared memory
 SLOT_pcy,      /*Android sched pol*/     SLOT_rchar,     // All bytes read
 SLOT_wchar,    /*All bytes written*/     SLOT_rbytes,    // Disk bytes read
 SLOT_wbytes,   /*Disk bytes written*/    SLOT_swap,      // Swap pages used
 SLOT_bits,     /*32 or 64*/              SLOT_tid,       // Thread ID
 SLOT_tcount,   /*Thread count*/

 SLOT_count /* Size of array */
};

/* In addition to slot[], carevup contains 6 string fields to display
   command name, tty device, selinux label... They're stored one after the
   other in str[] (separated by null terminators), and offset[] contains the
   starting position of each string after the first (which is always 0). */

// Data layout in toybuf
struct procpid {
  long long slot[SLOT_count]; // data (see enum above)
  unsigned short offset[6];   // offset of fields in str[] (skip CMD, always 0)
  char state;
  char pcy[3];                // Android scheduling policy
  char str[];                 // CMD, TTY, WCHAN, LABEL, COMM, ARGS, NAME
};

/* The typos[] array lists all the types understood by "ps -o", I.E all the
 * columns ps and top know how to display. Each entry has:
 *
 * name: the column name, displayed at top and used to select column with -o
 *
 * width: the display width. Fields are padded to this width when displaying
 *        to a terminal (negative means right justified). Strings are truncated
 *        to fit, numerical fields are padded but not truncated (although
 *        the display code reclaims unused padding from later fields to try to
 *        get the overflow back).
 *
 * slot: which slot[] out of procpid. Negative means it's a string field.
 *       value|XX requests extra display/sort processing.
 *
 * The TAGGED_ARRAY plumbing produces an enum of indexes, the "tag" is the
 * first string argument and the prefix is the first argument to TAGGED_ARRAY
 * so in this case "NAME" becomes PS_NAME which is the offset into typos[]
 * for that entry, and also _PS_NAME (the bit position, 1<<PS_NAME).
 * We record active columns in TT.bits, ala:
 *
 *   if (TT.bits & _PS_NAME) printf("-o included PS_NAME");
 */

#define XX 64 // force string representation for sorting, etc

// TODO: Android uses -30 for LABEL, but ideally it would auto-size.
struct typography {
  char *name, *help;
  signed char width, slot;
} static const typos[] = TAGGED_ARRAY(PS,
  // Numbers. (What's in slot[] is what's displayed, sorted numerically.)
  {"PID", "Process ID", 6, SLOT_pid},
  {"PPID", "Parent Process ID", 6, SLOT_ppid},
  {"PRI", "Priority (dynamic 0 to 139)", 3, SLOT_priority},
  {"NI", "Niceness (static 19 to -20)", 3, SLOT_nice},
  {"ADDR", "Instruction pointer", 4+sizeof(long), SLOT_eip},
  {"SZ", "4k pages to swap out", 5, SLOT_vsize},
  {"RSS", "Resident Set Size (DRAM pages)", 6, SLOT_rss},
  {"PGID", "Process Group ID", 5, SLOT_pgrp},
  {"VSZ", "Virtual memory size (1k units)", 7, SLOT_vsize},
  {"MAJFL", "Major page faults", 6, SLOT_majflt},
  {"MINFL", "Minor page faults", 6, SLOT_minflt},
  {"PR", "Prio Reversed (dyn 39-0, RT)", 2, SLOT_priority},
  {"PSR", "Processor last executed on", 3, SLOT_taskcpu},
  {"RTPRIO", "Realtime priority", 6, SLOT_rtprio},
  {"SCH", "Scheduling policy (0=other, 1=fifo, 2=rr, 3=batch, 4=iso, 5=idle)",
   3, SLOT_policy},
  {"CPU", "Which processor running on", 3, SLOT_taskcpu},
  {"TID", "Thread ID", 5, SLOT_tid},
  {"TCNT", "Thread count", 4, SLOT_tcount},
  {"SID", "Session ID", 5, SLOT_sid},
  {"TPGID", "Foreground process group of the terminal", 5, SLOT_ttypgrp},
  {"NLWP", "Number of threads in the process", 4, SLOT_numthreads},
  {"BIT", "32 or 64", 3, SLOT_bits},

  // String fields (-1 is procpid->str, rest are str+offset[1-slot])
  {"TTY", "Controlling terminal", -8, -2},
  {"WCHAN", "Wait location in kernel", -6, -3},
  {"LABEL", "Security label", -30, -4},
  {"COMM", "EXE filename (/proc/PID/exe)", -27, -5},
  {"NAME", "Process name (PID's argv[0])", -27, -7},
  {"COMMAND", "EXE path (/proc/PID/exe)", -27, -5},
  {"CMDLINE", "Command line (argv[])", -27, -6},
  {"ARGS", "CMDLINE minus initial path", -27, -6},
  {"CMD", "Thread name (/proc/TID/stat:2)", -15, -1},

  // user/group (may call getpwuid() or similar)
  {"UID", "User id", 5, SLOT_uid},
  {"USER", "User name", -12, XX|SLOT_uid},
  {"RUID", "Real (before suid) user ID", 4, SLOT_ruid},
  {"RUSER", "Real (before suid) user name", -8, XX|SLOT_ruid},
  {"GID", "Group ID", 8, SLOT_gid},
  {"GROUP", "Group name", -8, XX|SLOT_gid},
  {"RGID", "Real (before sgid) Group ID", 4, SLOT_rgid},
  {"RGROUP", "Real (before sgid) group name", -8, XX|SLOT_rgid},

  // clock displays (00:00:00)
  {"TIME", "CPU time consumed", 8, SLOT_utime},
  {"ELAPSED", "Elapsed time since PID start", 11, SLOT_starttime},
  {"TIME+", "CPU time (high precision)", 9, SLOT_utime},

  // Percentage displays (fixed point, one decimal digit. 123 -> 12.3)
  {"C", "Total %CPU used since start", 1, SLOT_utime2},
  {"%VSZ", "VSZ as % of physical memory", 5, SLOT_vsize},
  {"%MEM", "RSS as % of physical memory", 5, SLOT_rss},
  {"%CPU", "Percentage of CPU time used", 4, SLOT_utime2},

  // human_readable (function human_readable() in lib, 1.23M, 1.4G, etc)
  {"VIRT", "Virtual memory size", 4, SLOT_vsz},
  {"RES", "Short RSS", 4, SLOT_rss},
  {"SHR", "Shared memory", 4, SLOT_shr},
  {"READ", "Data read", 6, SLOT_rchar},
  {"WRITE", "Data written", 6, SLOT_wchar},
  {"IO", "Data I/O", 6, SLOT_iobytes},
  {"DREAD", "Data read from disk", 6, SLOT_rbytes},
  {"DWRITE", "Data written to disk", 6, SLOT_wbytes},
  {"SWAP", "Swap I/O", 6, SLOT_swap},
  {"DIO", "Disk I/O", 6, SLOT_diobytes},

  // Misc (special cases)
  {"STIME", "Start time (ISO 8601)", 5, SLOT_starttime},
  {"START", "Start time (HH:MM, MonDD or year)", 5, SLOT_starttime},
  {"LSTART", "Start time (weekday month day time year)", -24, SLOT_starttime},
  {"F", "Flags 1=FORKNOEXEC 4=SUPERPRIV", 1, XX|SLOT_flags},
  {"S", "Process state:\n"
   "\t  R (running) S (sleeping) D (device I/O) T (stopped)  t (trace stop)\n"
   "\t  X (dead)    Z (zombie)   P (parked)     I (idle)\n"
   "\t  Also between Linux 2.6.33 and 3.13:\n"
   "\t  x (dead)    K (wakekill) W (waking)\n",
   -1, XX},
  {"STAT", "Process state (S) plus:\n"
   "\t  < high priority          N low priority L locked memory\n"
   "\t  s session leader         + foreground   l multithreaded",
   -5, XX},
  {"PCY", "Android scheduling policy", 3, XX|SLOT_pcy},
);

static struct procpid **top_tree_order(struct procpid **tb, int n, int **depth,
  int init_roots);

// Show sorted "-o help" text for fields listed in toybuf[len]
static void help_fields(int len, int multi)
{
  int i, j, k, left = 0;
  struct typography *t;

  // Quick and dirty sort of toybuf[] entries (see TODO below)
  for (j = len; j--; ) {
    k = -1;

    for (i=0; i<j; i++) {
      if (strcmp(typos[toybuf[i]].name, typos[toybuf[i+1]].name)>0) {
        k = toybuf[i];
        toybuf[i] = toybuf[i+1];
        toybuf[i+1] = k;
      }
    }
    if (k == -1) break;
  }

  // Display loop
  for (i = j = 0; i<len; i++, j++) {
    t = (void *)(typos+toybuf[i]);
    if (strlen(t->help)>30) {
      if (multi) printf("  %-8s%s\n", t->name, t->help);
      else j--;
    } else if (!multi) {
      left = !(j&1);
      printf("  %-8s%*s%c"+2*!left, t->name, -30*left, t->help, 10+22*left);
    }
  }
  if (!multi && left) xputc('\n');
}

// Print help text for each -o field, with categories.
static void help_help(void)
{
  int i, jump = PS_CMD+1-PS_COMM;

  // TODO: sort the array of -o types so they're already alphabetical and
  // don't need sorting here. A regex to find everything that currently cares
  // about symbol order might be: "which *[><]=* *PS"

  // First show the half-dozen variants of command line display.

  printf("Command line field types:\n\n");
  for (i = 0; i<jump; i++) toybuf[i] = PS_COMM+i;
  help_fields(jump, 0);

  // Show the rest of the -o types, starting with the ones that don't columnize

  printf("\nProcess attribute field types:\n\n");
  for (i = 0; i<ARRAY_LEN(typos)-jump; i++) toybuf[i] = i+(i>=PS_COMM)*jump;
  help_fields(ARRAY_LEN(typos)-jump, 1);
  help_fields(ARRAY_LEN(typos)-jump, 0);

  xexit();
}

// procps style error: the message, then curio's own short usage, on stderr
static void ps_usage_error(char *msg)
{
  fprintf(stderr, "error: %s\n\nUsage: ps [options]\nSee ps --help or ps(1).\n",
    msg);
  toys.exitval = 1;
  xexit();
}

// pgrep and pkill: the message, a blank line and the usage (status 2)
static void pgrep_usage_error(char *fmt, char *arg, int len)
{
  char *name = toys.which->name;

  fprintf(stderr, "%s: ", name);
  fprintf(stderr, fmt, len, arg);
  fprintf(stderr, "\n\nUsage: %s [options] <pattern>\nSee %s --help or %s(1).\n",
    name, name, name);
  toys.exitval = 2;
  xexit();
}

// lib/args.c calls this for an option that the toy does not know
void ps_badopt(char *arg, int longopt)
{
  char *name = toys.which->name;

  if (!strcmp(name, "ps"))
    ps_usage_error(longopt ? "unknown gnu long option"
      : "unsupported SysV option");
  if (!strcmp(name, "pgrep") || !strcmp(name, "pkill")) {
    // procps has these three, curio does not: its usual message and status 1
    if (longopt && (strstart(&arg, "cgroup") || strstart(&arg, "ns")))
      return;
    if (longopt) pgrep_usage_error("unrecognized option '--%.*s'", arg,
      strcspn(arg, "="));
    else pgrep_usage_error("invalid option -- '%.*s'", arg, 1);
  }
}

// process match filter for top/ps/pgrep: Return 0 to discard, nonzero to keep
static int shared_match_process(long long *slot)
{
  int pg = toys.which->name[0] == 'p' && toys.which->name[1] != 's';
  struct ps_ptr_len match[] = {
    {&TT.gg, pg ? SLOT_pgrp : SLOT_gid}, {&TT.GG, SLOT_rgid}, {&TT.pp, SLOT_pid},
    {&TT.PP, SLOT_ppid}, {&TT.ss, SLOT_sid}, {&TT.tt, SLOT_ttynr},
    {&TT.uu, SLOT_uid}, {&TT.UU, SLOT_ruid}
  };
  int i, j;
  long *ll = 0;

  // Do we have -g -G -p -P -s -t -u -U options selecting processes?
  for (i = 0; i < ARRAY_LEN(match); i++) {
    struct ps_ptr_len *mm = match[i].ptr;

    if (mm->len) {
      ll = mm->ptr;
      for (j = 0; j<mm->len; j++) if (ll[j] == slot[match[i].len]) return 1;
    }
  }

  return ll ? 0 : -1;
}

// process match filter for ps: Return 0 to discard, nonzero to keep
static int ps_match_process(long long *slot)
{
  int i = shared_match_process(slot);

  if (i>0) return 1;
  // If we had selections and didn't match them, don't display
  if (!i) return 0;

  // BSD "ps a": every process with a terminal, session leaders included
  if (TT.bsdtty) return !!slot[SLOT_ttynr];

  // Filter implicit categories for other display types
  if ((FLAG(a)||FLAG(d)) && slot[SLOT_sid]==*slot) return 0;
  if (FLAG(a) && !slot[SLOT_ttynr]) return 0;
  if (!(FLAG(a)||FLAG(d)||FLAG(A)||FLAG(e)) && TT.tty!=slot[SLOT_ttynr])
    return 0;

  return 1;
}

// top shows its rows in the procps layout; these are its state
static int top_accum, top_forest;
static char *tree_prefix; // drawn before the command of a row (ps, top)
static int ps_env; // BSD letter e: the environment follows the command
static char top_scale; // -e: k m g t p e, or 0 for "m, then as needed"

static int top_mode(void)
{
  return *toys.which->name == 't';
}

// KiB value as procps top writes it: the scale unit with one decimal, a larger
// unit when the number does not fit the column
static char *top_mem(char *out, long long kib, int width)
{
  char *units = "kmgtpe";
  int i = top_scale ? stridx(units, top_scale) : 1;
  double v;

  for (;; i++) {
    v = kib;
    for (int j = 0; j<i; j++) v /= 1024;
    if (!i) sprintf(out, "%lld", kib);
    else sprintf(out, "%.1f%c", v, units[i]);
    if (strlen(out)<=width || i>=5) break;
  }

  return out;
}

// Generate display string (260 bytes at end of toybuf) from struct ofield
static char *string_field(struct procpid *tb, struct ofields *field)
{
  char *buf = toybuf+sizeof(toybuf)-260, *out = buf, *s;
  int which = field->which, sl = typos[which].slot;
  long long *slot = tb->slot, ll = (sl >= 0) ? slot[sl&(XX-1)] : 0;

  // numbers, mostly from /proc/$PID/stat
  if (which <= PS_BIT) {
    char *fmt = "%lld";

    if (which==PS_PRI) ll = field->reverse==2 ? ll+60 : 39-ll;
    if (which==PS_ADDR) fmt = "-";
    else if (which==PS_SZ) ll >>= 12;
    else if (which==PS_RSS) ll <<= 2;
    else if (which==PS_VSZ) ll >>= 10;
    else if (which==PS_PR && ll<-9) fmt="RT";
    else if ((which==PS_RTPRIO || which==PS_BIT) && ll == 0) fmt="-";
    sprintf(out, fmt, ll);

  // String fields
  } else if (sl < 0) {
    out = tb->str;
    sl *= -1;
    // First string slot has offset 0, others are offset[-slot-2]
    if (--sl) out += tb->offset[--sl];
    if ((which==PS_ARGS && !top_mode()) || which==PS_COMM) {
      int i;

      s = out;
      for (i = 0; (which==PS_ARGS) ? i < slot[SLOT_argv0len] : out[i]; i++)
        if (out[i] == '/') s = out+i+1;
      out = s;
    }
    if (which>=PS_COMM && !*out)
      sprintf(out = buf, top_mode() ? "%s" : "[%s]", tb->str);
    // ps --forest, ps -H and top draw the process tree in the command column
    if (tree_prefix && *tree_prefix && (which==PS_ARGS || which==PS_CMD ||
        which==PS_COMM || which==PS_COMMAND || which==PS_CMDLINE ||
        which==PS_NAME)) {
      char tmp[260];

      snprintf(tmp, sizeof(tmp), "%s", out);
      snprintf(buf, 260, "%s%s", tree_prefix, tmp);
      out = buf;
    }
    // ps e appends the environment of the process to the command
    if (ps_env && which==PS_ARGS && !top_mode()) {
      static char *envbuf;
      off_t len = 0;
      char path[48], *env;

      sprintf(path, "/proc/%lld/environ", *slot);
      if ((env = readfileat(AT_FDCWD, path, 0, &len)) && len>0) {
        int i = strlen(out);

        free(envbuf);
        envbuf = xmalloc(i+len+2);
        memcpy(envbuf, out, i);
        envbuf[i++] = ' ';
        memcpy(envbuf+i, env, len);
        for (; len && !env[len-1]; len--);
        envbuf[i+len] = 0;
        for (; len--; ) if (!envbuf[i+len]) envbuf[i+len] = ' ';
        out = envbuf;
      }
      free(env);
    }
    // procps shows no wait channel as "-" and cuts the name to the column
    if (which==PS_WCHAN && !top_mode()) {
      if (!strcmp(out, "0")) out = "-";
      if (strlen(out)>abs(field->len)) {
        snprintf(buf, 260, "%.*s", abs(field->len), out);
        out = buf;
      }
    }

  // user/group
  } else if (which <= PS_RGROUP) {
    sprintf(out, "%lld", ll);
    if (sl&XX) {
      if (which > PS_RUSER) {
        struct group *gr = bufgetgrgid(ll);

        if (gr) out = gr->gr_name;
      } else {
        struct passwd *pw = bufgetpwuid(ll);

        if (pw) out = pw->pw_name;
      }
    }

  // Clock displays
  } else if (which <= PS_TIME_) {
    int unit = 60, pad = 2, j = TT.ticks;
    time_t seconds;

    if (which!=PS_TIME_) unit *= 60*24;
    else pad = 0;
    // top adjusts slot[SLOT_upticks], we want original meaning.
    if (which==PS_ELAPSED) ll = (slot[SLOT_uptime]*j)-slot[SLOT_starttime];
    else if (which==PS_TIME_ && top_accum)
      ll += slot[SLOT_cutime]+slot[SLOT_cstime];
    seconds = ll/j;

    // BSD formats show minutes (without limit) and seconds
    if (which==PS_TIME && field->bsd) {
      sprintf(out, "%ld:%02ld", (long)(seconds/60), (long)(seconds%60));

      return out;
    }

    // Output days-hours:mins:secs, skipping non-required fields with zero
    // TIME has 3 required fields, ETIME has 2. (Posix!) TIME+ is from top
    for (s = 0, j = 2*(which==PS_TIME_); j<4; j++) {
      if (!s && (seconds>unit || j == 1+(which!=PS_TIME))) s = out;
      if (s) {
        s += sprintf(s, j ? "%0*ld": "%*ld", pad, (long)(seconds/unit));
        pad = 2;
        if ((*s = "-::"[j])) s++;
      }
      seconds %= unit;
      unit /= j ? 60 : 24;
    }
    if (which==PS_TIME_ && s-out<8)
      sprintf(s, ".%02lld", (100*(ll%TT.ticks))/TT.ticks);

  // Percentage displays
  } else if (which <= PS__CPU) {
    ll = slot[sl&(XX-1)]*1000;
    if (which==PS__VSZ || which==PS__MEM)
      ll /= slot[SLOT_totalram]/((which==PS__VSZ) ? 1024 : 4096);
    else if (slot[SLOT_upticks]) ll /= slot[SLOT_upticks];
    sl = ll;
    if (which==PS_C) sl += 5;
    sprintf(out, "%d", sl/10);
    if (which!=PS_C && (sl<1000 || top_mode()))
      sprintf(out+strlen(out), ".%d", sl%10);

  // Human readable
  } else if (which <= PS_DIO) {
    int i = abs(field->len);

    if (i<4) i = 4;
    s = out;
    if ((ll = slot[typos[which].slot])<0) {
      ll = -ll;
      *s++ = '-';
      if (i>4) i--;
    }
    if (which <= PS_SHR) ll *= sysconf(_SC_PAGESIZE);
    if (top_mode() && which <= PS_SHR) top_mem(out = buf, ll/1024, i);
    else if (TT.forcek) sprintf(out, "%lldk", ll/1024);
    else human_readable_long(s, ll, i-1, 0, 0);

  // Posix doesn't specify what flags should say. Man page says
  // 1 for PF_FORKNOEXEC and 4 for PF_SUPERPRIV from linux/sched.h
  } else if (which==PS_F) sprintf(out, "%llo", (slot[SLOT_flags]>>6)&5);
  else if (which==PS_S || which==PS_STAT) {
    s = out;
    *s++ = tb->state;
    if (which==PS_STAT) {
      // TODO l = multithreaded
      if (slot[SLOT_nice]<0) *s++ = '<';
      else if (slot[SLOT_nice]>0) *s++ = 'N';
      if (slot[SLOT_sid]==*slot) *s++ = 's';
      if (slot[SLOT_vmlck]) *s++ = 'L';
      if (slot[SLOT_ttypgrp]==*slot) *s++ = '+';
    }
    *s = 0;
  } else if (which==PS_STIME) {
    time_t t = time(0)-slot[SLOT_uptime]+slot[SLOT_starttime]/TT.ticks;

    // Padding behavior's a bit odd: default field size is just hh:mm.
    // Increasing stime:size reveals more data at left until full,
    // so move start address so yyyy-mm-dd hh:mm revealed on left at :16,
    // then add :ss on right for :19.
    strftime(out, 260, "%F %T", localtime(&t));
    out = out+strlen(out)-3-abs(field->len);
    if (out<buf) out = buf;

  } else if (which==PS_START || which==PS_LSTART) {
    time_t now = time(0), t = now-slot[SLOT_uptime]+slot[SLOT_starttime]/TT.ticks;

    strftime(out, 260, which==PS_LSTART ? "%a %b %e %T %Y"
      : now-t<86400 ? (strcmp(field->title, "STARTED") ? "%H:%M" : "%T") : now-t<365*86400 ? "%b%d" : "%Y",
      localtime(&t));
  } else if (which==PS_PCY) sprintf(out, "%.2s", tb->pcy);
  else if (CFG_TOYBOX_DEBUG) error_exit("bad which %d", which);

  return out;
}

// Display process data that get_ps() read from /proc, formatting via TT.fields
static void show_ps(void *p)
{
  struct procpid *tb = p;
  struct ofields *field = TT.fields;
  int pad, len, width = TT.width, abslen, sign, olen, scroll, extra = 0;

  // Skip TT.scroll many fields (but not last one)
  for (scroll = TT.scroll; scroll && field->next; scroll--) field = field->next;

  // Loop through fields to display
  for (; field; field = field->next) {
    char *out = string_field(tb, field);

    // Output the field, appropriately padded

    // Minimum one space between each field
    if (width<2) break;
    if (field != TT.fields) {
      putchar(' ');
      width--;
    }

    // Don't truncate number fields, but try to reclaim extra offset from later
    // fields that can naturally be shorter
    abslen = abs(field->len);
    sign = field->len<0 ? -1 : 1;
    olen = (TT.tty) ? utf8len(out) : strlen(out);
    if ((field->which<=PS_BIT || FLAG(w) || field->bsd) && olen>abslen) {
      // overflow but remember by how much
      extra += olen-abslen;
      abslen = olen;
    } else if (extra && olen<abslen) {
      int unused = abslen-olen;

      // If later fields have slack space, take back overflow
      if (unused>extra) unused = extra;
      abslen -= unused;
      extra -= unused;
    }
    if (abslen>width) abslen = width;
    len = pad = abslen;
    pad *= sign;

    // If last field is left justified, no trailing spaces.
    if (!field->next && sign<0) {
      pad = -1;
      len = width;
    }

    // If we truncated a left-justified field, show + instead of last char
    if (olen>len && len>1 && sign<0) {
      width--;
      len--;
      if (field->next) pad++;
      abslen = 0;
    }

    if (TT.tty) width -= draw_trim(out, pad, len);
    else width -= printf("%*.*s", pad, len, out);
    if (!abslen) putchar('+');
    if (!width) break;
  }
  putchar(TT.time ? '\r' : '\n');
}

// dirtree callback: read data about a process, then display or store it.
// Fills toybuf with struct procpid and either DIRTREE_SAVEs a copy to ->extra
// (in -k mode) or calls show_ps directly on toybuf (for low memory systems).
static int get_ps(struct dirtree *new)
{
  struct {
    char *name;     // Path under /proc/$PID directory
    long long bits; // Only fetch extra data if an -o field is displaying it
  } fetch[] = {
    // sources for procpid->offset[] data
    {"fd/", _PS_TTY}, {"wchan", _PS_WCHAN}, {"attr/current", _PS_LABEL},
    {"exe", _PS_COMMAND|_PS_COMM}, {"cmdline", _PS_CMDLINE|_PS_ARGS|_PS_NAME},
    {"", _PS_NAME}
  };
  struct procpid *tb = (void *)toybuf;
  long long *slot = tb->slot;
  char *name, *s, *buf = tb->str, *end = 0;
  FILE *fp;
  struct sysinfo si;
  int i, j, fd;
  off_t len;

  // Recurse one level into /proc children, skip non-numeric entries
  if (!new->parent)
    return DIRTREE_RECURSE|DIRTREE_SHUTUP|DIRTREE_PROC
      |(DIRTREE_SAVE*(TT.threadparent||!TT.show_process));

  // Grab PID and figure out if we're a thread or a process
  memset(slot, 0, sizeof(tb->slot));
  slot[SLOT_tid] = *slot = atol(new->name);
  if (TT.threadparent && TT.threadparent->extra) {
    struct procpid *tb2 = (struct procpid *)TT.threadparent->extra;

    *slot = *tb2->slot;
    // Parent also shows up as a thread, but we need to reread task/stat fields
    // to get non-collated info for just parent thread (vs whole process).
    if (*slot == slot[SLOT_tid]) slot = tb2->slot;
  }
  fd = dirtree_parentfd(new);

  // Read /proc/$PID/stat into half of toybuf.
  len = 2048;
  sprintf(buf, "%lld/stat", slot[SLOT_tid]);
  if (!readfileat(fd, buf, buf, &len)) return 0;

  // parse oddball fields: the first field is same as new->name (skip it)
  // and the second and third (name and state) are the only non-numeric fields.
  // Name has (parentheses) around it, and can have embedded ')' so match
  // _last_ ')' (VFS limits filenames to 255 bytes max, sanity check that).
  // TODO: kernel task struct actually limits name to 16 chars?
  if (!(name = strchr(buf, '('))) return 0;
  for (s = ++name; *s; s++) if (*s == ')') end = s;
  if (!end || end-name>255) return 0;
  if (1>sscanf(s = end, ") %c%n", &tb->state, &i)) return 0;

  // All remaining fields should be numeric, parse them into slot[] array
  // (skipping first 3 stat fields and first slot[], both were handled above)
  // yes this means the alignment's off: stat[4] becomes slot[1]
  for (j = SLOT_ppid; j<SLOT_upticks; j++)
    if (1>sscanf(s += i, " %lld%n", slot+j, &i)) break;

  // Now we've read the data, move status and name right after slot[] array,
  // and convert low chars to ? for non-tty display while we're at it.
  for (i = 0; i<end-name; i++)
    if ((tb->str[i] = name[i]) < ' ')
      if (!TT.tty) tb->str[i] = '?';
  buf = tb->str+i;
  *buf++ = 0;
  len = sizeof(toybuf)-(buf-toybuf);

  // Overwrite useless/obsolete stat fields with more interesting data.

  // save uid, ruid, gid, gid, and rgid int slots 31-34 (we don't use sigcatch
  // or numeric wchan, and the remaining two are always zero), and vmlck into
  // 18 (which is "obsolete, always 0" from stat)
  slot[SLOT_uid] = new->st.st_uid;
  slot[SLOT_gid] = new->st.st_gid;

  // TIME and TIME+ use combined value, ksort needs 'em added.
  slot[SLOT_utime] += slot[SLOT_stime];
  slot[SLOT_utime2] = slot[SLOT_utime];

  // Do we need to read "status"?
  if ((TT.bits&(_PS_RGROUP|_PS_RUSER|_PS_STAT|_PS_RUID|_PS_RGID|_PS_SWAP
               |_PS_IO|_PS_DIO)) || TT.GG.len || TT.UU.len)
  {
    off_t temp = len;

    sprintf(buf, "%lld/status", slot[SLOT_tid]);
    if (!readfileat(fd, buf, buf, &temp)) *buf = 0;
    s = strafter(buf, "\nUid:");
    slot[SLOT_ruid] = s ? atol(s) : new->st.st_uid;
    s = strafter(buf, "\nGid:");
    slot[SLOT_rgid] = s ? atol(s) : new->st.st_gid;
    if ((s = strafter(buf, "\nVmLck:"))) slot[SLOT_vmlck] = atoll(s)*1024;
    if ((s = strafter(buf, "\nVmSwap:"))) slot[SLOT_swap] = atoll(s)*1024;
  }

  // Do we need to read "io"?
  if (TT.bits&(_PS_READ|_PS_WRITE|_PS_DREAD|_PS_DWRITE|_PS_IO|_PS_DIO)) {
    off_t temp = len;

    sprintf(buf, "%lld/io", slot[SLOT_tid]);
    if (!readfileat(fd, buf, buf, &temp)) *buf = 0;
    if ((s = strafter(buf, "rchar:"))) slot[SLOT_rchar] = atoll(s);
    if ((s = strafter(buf, "wchar:"))) slot[SLOT_wchar] = atoll(s);
    if ((s = strafter(buf, "read_bytes:"))) slot[SLOT_rbytes] = atoll(s);
    if ((s = strafter(buf, "write_bytes:"))) slot[SLOT_wbytes] = atoll(s);
    slot[SLOT_iobytes] = slot[SLOT_rchar]+slot[SLOT_wchar]+slot[SLOT_swap];
    slot[SLOT_diobytes] = slot[SLOT_rbytes]+slot[SLOT_wbytes]+slot[SLOT_swap];
  }

  // If we were updating thread parent with its own task info, we're done.
  if (slot != tb->slot) return 0;

  // We now know enough to skip processes we don't care about. ps -C selects
  // by command name in addition to the other selections.
  if (TT.ncmds && TT.match_process==ps_match_process) {
    for (i = 0; i<TT.ncmds && strcmp(TT.cmds[i], tb->str); i++);
    if (i==TT.ncmds && shared_match_process(slot)<=0) return 0;
  } else if (TT.match_process && !TT.match_process(slot)) return 0;

  // /proc data is generated as it's read, so for maximum accuracy on slow
  // systems (or ps | more) we re-fetch uptime as we fetch each /proc line.
  sysinfo(&si);
  slot[SLOT_uptime] = si.uptime;
  slot[SLOT_totalram] = si.totalram;
  slot[SLOT_upticks] = slot[SLOT_uptime]*TT.ticks - slot[SLOT_starttime];

  // Do we need to read "statm"?
  if (TT.bits&(_PS_VIRT|_PS_SHR)) {
    off_t temp = len;

    sprintf(buf, "%lld/statm", slot[SLOT_tid]);
    if (!readfileat(fd, buf, buf, &temp)) *buf = 0;

    // Skip redundant RSS field, we got it from stat.
    slot[SLOT_vsz] = slot[SLOT_shr] = 0;
    sscanf(buf, "%lld %*d %lld", &slot[SLOT_vsz], &slot[SLOT_shr]);
  }

  // Do we need to read "exe"?
  if (TT.bits&_PS_BIT) {
    off_t temp = 6;

    sprintf(buf, "%lld/exe", slot[SLOT_tid]);
    if (readfileat(fd, buf, buf, &temp) && !smemcmp(buf, "\177ELF", 4)) {
      if (buf[4] == 1) slot[SLOT_bits] = 32;
      else if (buf[4] == 2) slot[SLOT_bits] = 64;
    }
  }

  // Do we need Android scheduling policy?
  if (TT.bits&_PS_PCY) {
    // Find the cpuset line in "/proc/$pid/cgroup", extract the final field,
    // and translate it to one of Android's traditional 2-char names.
    // TODO: if other Linux systems start using cgroups, conditionalize this.
    sprintf(buf, "/proc/%lld/cgroup", slot[SLOT_tid]);
    if ((fp = fopen(buf, "re"))) {
      char *s, *line;
      while ((line = xgetline(fp))) {
        if ((s = strstr(line, ":cpuset:/"))) {
          s += strlen(":cpuset:/");
          sprintf(tb->pcy, "%.2s","? fgfg  bgtarswicd"+2*anystr(s, (char *[]){
            "", "foreground", "system-background", "background", "top-app",
            "restricted", "foreground_window", "camera-daemon", 0}));
        }
        free(line);
      }
      fclose(fp);
    } else strcpy(tb->pcy, "-");
  }

  // Done using buf[] (tb->str) as scratch space, now read string data,
  // saving consective null terminated strings. (Save starting offsets into
  // str->offset to avoid strlen() loop to find relevant string.)

  // Fetch string data while parentfd still available, appending to buf.
  // (There's well over 3k of toybuf left. We could dynamically malloc, but
  // it'd almost never get used, querying length of a proc file is awkward,
  // fixed buffer is nommu friendly... Wait for somebody to complain. :)

  // The fetch[] array at the start of the function says what file to read
  // and what -o display field outputs it (to skip the ones we don't need).

  slot[SLOT_argv0len] = 0;
  for (j = 0; j<ARRAY_LEN(fetch); j++) {
    tb->offset[j] = buf-(tb->str);
    if (!(TT.bits&fetch[j].bits)) {
      *buf++ = 0;
      continue;
    }

    // Determine available space: reserve 256 bytes (guaranteed minimum) for
    // each string we haven't checked yet, tb->str starts after the numeric
    // arrays in struct procpid, and we reserve 260 bytes scratch space at the
    // end of toybuf for output conversion in string_field(). Other than that,
    // each use all available space, and future strings that don't use their
    // guaranteed minimum add to the pool.
    len = sizeof(toybuf)-256*(ARRAY_LEN(fetch)-j)-(buf-toybuf)-260;
    sprintf(buf, "%lld/%s", slot[SLOT_tid], fetch[j].name);

    // For exe (j==3) readlink() instead of reading file's contents
    // for -o NAME (j==5) copy data from threadparent (PID) into thread (TID).
    if (j==3 || j==5) {
      struct procpid *ptb = 0;
      int k;

      // Thread doesn't have exe or argv[0], so use parent's
      if (TT.threadparent && TT.threadparent->extra)
        ptb = (void *)TT.threadparent->extra;

      if (j==3 && !ptb) len = readlinkat0(fd, buf, buf, len);
      else {
        if (j==3) i = strlen(s = ptb->str+ptb->offset[3]);
        else {
          if (!ptb || slot[SLOT_argv0len]) ptb = tb;
          i = ptb->slot[SLOT_argv0len];
          s = ptb->str+ptb->offset[4];
          while (-1!=(k = stridx(s, '/')) && k<i) {
            s += k+1;
            i -= k+1;
          }
        }
        if (i<len) len = i;
        memcpy(buf, s, len);
        buf[len] = 0;
      }

    // Turning stat's SLOT_ttynr into a string is an outright heuristic ordeal.
    } else if (!j) {
      int rdev = slot[SLOT_ttynr];
      struct stat st;

      // Call no tty "?" rather than "0:0".
      strcpy(buf, "?");
      if (rdev) {
        // Can we readlink() our way to a name?
        for (i = 0; i<3; i++) {
          sprintf(buf, "%lld/fd/%i", slot[SLOT_tid], i);
          if (!fstatat(fd, buf, &st, 0) && S_ISCHR(st.st_mode)
            && st.st_rdev == rdev && (len = readlinkat0(fd, buf, buf, len)))
              break;
        }

        // Couldn't find it, try all the tty drivers.
        if (i == 3) {
          int tty_major = 0, maj = dev_major(rdev), min = dev_minor(rdev);

          if ((fp = fopen("/proc/tty/drivers", "r"))) {
            while (fscanf(fp, "%*s %256s %d %*s %*s", buf, &tty_major) == 2) {
              // TODO: we could parse the minor range too.
              if (tty_major == maj) {
                len = strlen(buf);
                len += sprintf(buf+len, "%d", min);
                if (!stat(buf, &st) && S_ISCHR(st.st_mode) && st.st_rdev==rdev)
                  break;
              }
              tty_major = 0;
            }
            fclose(fp);
          }

          // Really couldn't find it, so just show major:minor.
          if (!tty_major) len = sprintf(buf, "%d:%d", maj, min);
        }

        s = buf;
        if (strstart(&s, "/dev/")) memmove(buf, s, len -= 4);
      }

    // For the rest, the data we want is in a file we can just read.
    } else {
      int temp = 0;

      // When command has no arguments, don't space over the NUL
      if (readfileat(fd, buf, buf, &len) && len>0) {

        // Trim trailing whitespace and NUL bytes
        while (len)
          if (!buf[len-1] || isspace(buf[len-1])) buf[--len] = 0;
          else break;

        // Turn NUL to space, other low ascii to ? (in non-tty mode), except
        // cmdline has a trailing NUL that we don't want to turn to space.
        for (i=0; i<len-1; i++) {
          char c = buf[i];

          if (!c) {
            if (!temp) temp = i;
            c = ' ';
          } else if (!TT.tty && c<' ') c = '?';
          buf[i] = c;
        }
      } else *buf = len = 0;

      // Store end of argv[0] so ARGS and CMDLINE can differ.
      // We do it for each file string slot but last is cmdline, which sticks.
      slot[SLOT_argv0len] = temp ? : len;  // Position of _first_ NUL
    }

    // Each case above calculated/retained len, so we don't need to re-strlen.
    buf += len+1;
  }

  // Record that we saw another process, and display/return now if appropriate
  TT.kcount++;
  if (TT.show_process && !TT.threadparent) {
    TT.show_process(tb);

    return 0;
  }

  // We're retaining data (probably to sort it), save copy in list.
  s = xmalloc(buf-toybuf);
  new->extra = (long)s;
  memcpy(s, toybuf, buf-toybuf);

  return DIRTREE_SAVE;
}

// wrapper for get_ps() that also collects threads under each processes
static int get_threads(struct dirtree *new)
{
  struct dirtree *dt;
  struct procpid *tb;
  unsigned pid, kcount;

  if (!new->parent) return get_ps(new);
  pid = atol(new->name);

  TT.threadparent = new;
  if (!get_ps(new)) {
    // it exited out from under us
    TT.threadparent = 0;

    return 0;
  }

  // Recurse down into tasks, retaining thread groups.
  // Disable show_process at least until we can calculate tcount
  kcount = TT.kcount;
  sprintf(toybuf, "/proc/%u/task", pid);
  new->child = dirtree_flagread(toybuf, DIRTREE_SHUTUP|DIRTREE_PROC, get_ps);
  if (new->child == DIRTREE_ABORTVAL) new->child = 0;
  TT.threadparent = 0;
  kcount = TT.kcount-kcount+1;
  tb = (void *)new->extra;
  tb->slot[SLOT_tcount] = kcount;

  // Fill out tid and thread count for each entry in group (if it didn't exit
  // out from under us again; asynchronous reads of unlocked data are fun!)
  if (new->child) for (dt = new->child->child; dt; dt = dt->next) {
    tb = (void *)dt->extra;
    tb->slot[SLOT_pid] = pid;
    tb->slot[SLOT_tcount] = kcount;
  }

  // Save or display
  if (!TT.show_process) return DIRTREE_SAVE;
  TT.show_process((void *)new->extra);
  if ((dt = new->child)) {
    new->child = 0;
    while (dt->child) {
      new = dt->child->next;
      TT.show_process((void *)dt->child->extra);
      free(dt->child);
      dt->child = new;
    }
    free(dt);
  }

  return 0;
}

// Parse one FIELD argument (with optional =name :width) into struct ofields
static char *parse_ko(void *data, char *type, int length)
{
  struct ofields *field;
  char *width, *title, *end, *s;
  int i, j, k;

  // Caller's WOULD_EXIT catches -o help and prints help
  if (length==4 && !strncasecmp(type, "HELP", length)) xexit();

  // Get title, length of title, type, end of type, and display width

  // Chip off =name to display
  if ((end = strchr(type, '=')) && length>(end-type)) {
    title = end+1;
    length -= (end-type)+1;
  } else {
    end = type+length;
    title = 0;
  }

  // Chip off :width to display
  if ((width = strchr(type, ':')) && width<end) {
    if (!title) length = width-type;
  } else width = 0;

  // Allocate structure plus extra space to append a copy of title data
  // (this way it's same lifetime, freeing struct automatically frees title)
  field = xzalloc(sizeof(struct ofields)+(length+1)*!!title);
  if (title) {
    memcpy(field->title = (char *)(field+1), title, length);
    field->title[length] = 0;
  }

  if (width) {
    field->len = strtol(++width, &title, 10);
    if (!isdigit(*width) || title != end) return title;
    end = --width;
  }

  // Find type
  field->reverse = 1;
  if (*type == '-') field->reverse = -1;
  else if (*type != '+') type--;
  type++;
  for (i = 0; i<ARRAY_LEN(typos); i++) {
    field->which = i;
    for (j = 0; j<2; j++) {
      if (!j) s = typos[i].name;
      // posix requires alternate names for some fields
      else if (-1==(k = stridx((char []){PS_NI, PS_SCH, PS_ELAPSED, PS__CPU,
        PS_VSZ, PS_USER, PS_TID, PS__MEM, PS_TTY, PS_START, PS_TIME, 0}, i)))
        continue;
      else
        s = ((char *[]){"NICE", "SCHED", "ETIME", "PCPU", "VSIZE", "UNAME",
          "LWP", "PMEM", "TT", "START_TIME", "CPUTIME"})[k];

      if (!strncasecmp(type, s, end-type) && strlen(s)==end-type) break;
    }
    if (j!=2) break;
  }
  if (i==ARRAY_LEN(typos)) return type;

  // ps -o uses the procps meaning and title of some names: COMM is the
  // thread name, COMMAND and ARGS the command line, TTY is titled TT.
  if (TT.gnuo) {
    char *t = 0;

    if (field->which==PS_COMM) field->which = PS_CMD, t = "COMMAND";
    else if (field->which==PS_COMMAND || field->which==PS_ARGS
             || field->which==PS_CMDLINE) field->which = PS_ARGS, t = "COMMAND";
    else if (field->which==PS_CMD) field->which = PS_ARGS, t = "CMD";
    else if (field->which==PS_TTY) t = "TT";
    else if (field->which==PS_TID && !strncasecmp(type, "LWP", 3)) t = "LWP";
    else if (field->which==PS_LSTART) t = "STARTED";
    else if (field->which==PS_START && strncasecmp(type, "START_TIME", 10))
      t = "STARTED";
    if (!field->title) field->title = t;
  }
  if (!field->title) field->title = typos[field->which].name;
  k = field->which<2 ? TT.pidlen : typos[field->which].width;
  if (!field->len) {
    field->len = k;
    // A title longer than the field widens it
    if (strlen(field->title)>abs(k)) field->len = k<0 ? -strlen(field->title) : strlen(field->title);
  } else if (k<0) field->len *= -1;
  dlist_add_nomalloc(data, (void *)field);

  return 0;
}

// Write FIELD list into display header string (truncating at blen),
// and return bitfield of which FIELDs are used.
static long long get_headers(struct ofields *field, char *buf, int blen)
{
  long long bits = 0;
  int len = 0, scroll;

  // Skip TT.scroll many fields (but not last one)
  for (scroll = TT.scroll; scroll && field->next; scroll--) field = field->next;

  for (; field; field = field->next) {
    len += snprintf(buf+len, blen-len, " %*s"+!bits, field->len,
      field->title);
    bits |= 1LL<<field->which;
  }

  return bits;
}

// Parse command line options -p -s -t -u -U -g -G
static char *parse_rest(void *data, char *str, int len)
{
  struct ps_ptr_len *pl = (struct ps_ptr_len *)data;
  long *ll = pl->ptr;
  char *end, *name = 0;
  int num = 0, namelen = 0;

  // Allocate next chunk of data
  if (!(15&pl->len))
    ll = pl->ptr = xrealloc(pl->ptr, sizeof(long)*(pl->len+16));

  // Parse numerical input
  if (isdigit(*str)) {
    ll[pl->len] = xstrtol(str, &end, 10);
    if (end==(len+str)) num++;
    // For pkill, -s 0 represents pkill's session id.
    if (pl==&TT.ss && ll[pl->len]==0) ll[pl->len] = getsid(0);
  }

  // PID can't be zero but SID can be 0 before the init task calls setsid().
  if (pl==&TT.pp || pl==&TT.ss) {
    if (num && ll[pl->len]>-(pl==&TT.ss)) {
      pl->len++;

      return 0;
    }
  } else if (pl==&TT.tt) {
    // -t ? is the processes without a terminal
    if (len==1 && *str=='?') {
      ll[pl->len++] = 0;

      return 0;
    }
    // -t pts = 12,pts/12 tty = /dev/tty2,tty2,S0
    if (!num) {
      if (strstart(&str, strcpy(toybuf, "/dev/"))) len -= 5;
      name = str, namelen = len;
      if (strstart(&str, "pts/")) {
        len -= 4;
        num++;
      } else if (strstart(&str, "tty")) len -= 3;
    }
    if (len<256 && (!(end = strchr(str, '/')) || end-str>len)) {
      struct stat st;

      end = toybuf + sprintf(toybuf, "/dev/%s", num ? "pts/" : "tty");
      memcpy(end, str, len);
      end[len] = 0;
      // ps refuses an unknown terminal, pgrep and pkill match nothing
      if (stat(toybuf, &st)) {
        // any other device name, such as -t /dev/null
        if (name) sprintf(toybuf, "/dev/%.*s", namelen, name);
        if (!name || stat(toybuf, &st)) {
          if (toys.which->name[1]=='s') ps_usage_error("TTY could not be found");
          st.st_rdev = -1;
        }
      }
      ll[pl->len++] = st.st_rdev;

      return 0;
    }
  } else if (len<255) {
    char name[256];

    if (num) {
      pl->len++;

      return 0;
    }

    memcpy(name, str, len);
    name[len] = 0;
    if (pl==&TT.gg || pl==&TT.GG) {
      struct group *gr = getgrnam(name);
      if (gr) {
        ll[pl->len++] = gr->gr_gid;

        return 0;
      }
    } else if (pl==&TT.uu || pl==&TT.UU) {
      struct passwd *pw = getpwnam(name);
      if (pw) {
        ll[pl->len++] = pw->pw_uid;

        return 0;
      }
    }
  }

  // Return error
  return str;
}

// sort processes by FIELD(s) listed in option -k
static int ksort(void *aa, void *bb)
{
  struct ofields *field;
  struct procpid *ta = *(struct procpid **)aa, *tb = *(struct procpid **)bb;
  int ret = 0, slot;

  for (field = TT.kfields; field && !ret; field = field->next) {
    slot = typos[field->which].slot;

    // Can we do numeric sort?
    if (!(slot&XX)) {
      if (ta->slot[slot]<tb->slot[slot]) ret = -1;
      if (ta->slot[slot]>tb->slot[slot]) ret = 1;
    }

    // fallback to string sort
    if (!ret) {
      memccpy(toybuf, string_field(ta, field), 0, 2048);
      toybuf[2048] = 0;
      ret = strcmp(toybuf, string_field(tb, field));
    }
    ret *= field->reverse;
  }

  return ret;
}

// Collect ->extra field from leaf nodes DIRTREE_SAVEd by get_ps() into array
// (recursion because tree from get_thread() isn't flat list of siblings)
static struct procpid **collate_leaves(struct procpid **tb, struct dirtree *dt)
{
  while (dt) {
    struct dirtree *next = dt->next;

    if (dt->extra) *(tb++) = (void *)dt->extra;
    if (dt->child) tb = collate_leaves(tb, dt->child);
    free(dt);
    dt = next;
  }

  return tb;
}

// Allocate struct procpid array of length count and populate it with ->extra
// fields from dirtree leaf nodes. (top diffs old & new array to show changes)
static struct procpid **collate(int count, struct dirtree *dt)
{
  struct procpid **tbsort = xmalloc(count*sizeof(struct procpid *));

  collate_leaves(tbsort, dt);

  return tbsort;
}

// ps -o accepts FIELD lists separated by commas or spaces, convert in place
// (titles after = may contain spaces, those lists are left alone). A blank
// next to a comma, or an empty name between two commas, is an error.
static void space_list(struct arg_list *arg)
{
  for (; arg; arg = arg->next) {
    char *from = arg->arg, *to = from, *end;
    int sep = 1;

    for (end = from; ; from = end+1) {
      end = from+strcspn(from, ",");
      if (isspace(*from) || (end>from && isspace(end[-1]))
          || (end==from && *end && (from==arg->arg || end[1])))
        ps_usage_error("improper format list");
      if (!*end) break;
    }
    from = arg->arg;
    if (strchr(from, '=')) continue;
    for (; *from; from++) {
      if (*from==' ' || *from=='\t' || *from==',') {
        if (!sep++) *to++ = ',';
      } else {
        sep = 0;
        *to++ = *from;
      }
    }
    if (sep && to>arg->arg) to--;
    *to = 0;
  }
}

// Append a copy of str to an option argument list
static void arg_append(struct arg_list **list, char *str)
{
  struct arg_list *al = xzalloc(sizeof(struct arg_list)), **pp = list;

  al->arg = xstrdup(str);
  while (*pp) pp = &(*pp)->next;
  *pp = al;
}

// Add a numeric id to a -u/-p style selection
static void add_selection(struct ps_ptr_len *pl, long id)
{
  if (!(15&pl->len)) pl->ptr = xrealloc(pl->ptr, sizeof(long)*(pl->len+16));
  ((long *)pl->ptr)[pl->len++] = id;
}

// Header line without trailing blanks (the last column is left justified).
// --cols and COLUMNS cut the rows but not the header.
static int hdr_nocut;

static void show_header(void)
{
  char *end;

  if (FLAG(h)) return;
  for (end = toybuf+strlen(toybuf); end>toybuf && end[-1]==' '; ) *--end = 0;
  printf("%.*s\n", hdr_nocut ? (int)strlen(toybuf) : (int)TT.width, toybuf);
}

// parse command line arguments (ala -k -o) with a comma separated FIELD list
static void default_ko(char *s, void *fields, char *err, struct arg_list *arg)
{
  struct arg_list def;
  int x;

  memset(&def, 0, sizeof(struct arg_list));
  def.arg = s;
  WOULD_EXIT(x, comma_args(arg ? arg : &def, fields, err, parse_ko));
  if (x) help_help();
}

static void common_setup(void)
{
  char buf[128];
  int i;

  TT.ticks = sysconf(_SC_CLK_TCK); // units for starttime/uptime

  if (-1 != (i = tty_fd())) {
    struct stat st;

    if (!fstat(i, &st)) TT.tty = st.st_rdev;
  }

  if (readfile("/proc/sys/kernel/pid_max", buf, 128))
    while (isdigit(buf[TT.pidlen])) TT.pidlen++;
  else TT.pidlen = 6;
}

void ps_main(void)
{
  char **arg;
  struct dirtree *dt;
  char *not_o, *cols, *bstat, bsd_fmt = 0;
  int i, bsd = 0, bsd_a = 0, bsd_x = 0, bsd_c = 0, forest = 0, bsdtime = 0, wide;

  if (FLAG(V)) {
    show_version();

    return;
  }
  common_setup();

  if (FLAG(L)) toys.optflags |= FLAG_T;
  if (FLAG(forest)) forest++;

  // parse command line options other than -o
  comma_args(TT.ps.P, &TT.PP, "bad -P", parse_rest);
  comma_args(TT.ps.p, &TT.pp, "bad -p", parse_rest);
  comma_args(TT.ps.t, &TT.tt, "bad -t", parse_rest);
  comma_args(TT.ps.s, &TT.ss, "bad -s", parse_rest);
  comma_args(TT.ps.u, &TT.uu, "bad -u", parse_rest);
  comma_args(TT.ps.U, &TT.UU, "bad -U", parse_rest);
  comma_args(TT.ps.g, &TT.gg, "bad -g", parse_rest);
  comma_args(TT.ps.G, &TT.GG, "bad -G", parse_rest);
  comma_args(TT.ps.k, &TT.kfields, "bad -k", parse_ko);
  dlist_terminate(TT.kfields);

  // Extra arguments are extra -p args, or BSD style letters (ps aux, ps axo
  // pid,comm). BSD letters change the default format and process selection.
  for (arg = toys.optargs; *arg; arg++) {
    char *s = *arg;

    if (isdigit(*s) || *s==',') {
      if (parse_rest(&TT.pp, s, strlen(s))) error_exit("bad %s", s);
      continue;
    }
    for (; *s; s++) {
      if (*s=='a') bsd_a++;
      else if (*s=='x') bsd_x++;
      else if (strchr("ulj", *s)) {
        if (bsd_fmt && bsd_fmt!=*s) ps_usage_error("conflicting format options");
        bsd_fmt = *s;
      }
      else if (*s=='c') bsd_c++;
      else if (*s=='h') toys.optflags |= FLAG_h;
      else if (*s=='n') toys.optflags |= FLAG_n;
      else if (*s=='w') toys.optflags |= FLAG_w;
      else if (*s=='A') toys.optflags |= FLAG_A;
      else if (*s=='f') forest++;
      else if (*s=='e') ps_env++;
      else if (strchr("rTmHL", *s)) continue;
      else if (strchr("oOp", *s)) {
        if (!*++arg) error_exit("bad %s", s-1);
        if (*s=='p') {
          if (parse_rest(&TT.pp, *arg, strlen(*arg))) error_exit("bad %s",*arg);
        } else arg_append(*s=='o' ? &TT.ps.o : &TT.ps.O, *arg);
        break;
      } else ps_usage_error("unsupported option (BSD syntax)");
    }
    bsd++;
  }

  // One format only: -f, -l and -F combine with each other, not with BSD
  // formats; -l and -F do not take -o. -y needs -l (or a BSD format).
  if ((bsd_fmt && (FLAG(f) || FLAG(l) || FLAG(F)))
      || (TT.ps.o && (FLAG(l) || FLAG(F))))
    ps_usage_error("conflicting format options");
  if (FLAG(y)) {
    if (TT.ps.o)
      ps_usage_error("can not use output modifiers with user-defined output");
    if (!FLAG(l) && !bsd)
      ps_usage_error("modifier -y without format -l makes no sense");
  }

  // If we can't query terminal size pad to 80 but do -w
  wide = FLAG(w);
  TT.width = 80;
  if (!isatty(1) || !terminal_size(&TT.width, 0)) toys.optflags |= FLAG_w;
  if (FLAG(w)) TT.width = 99999;

  // --cols, --columns and --width cut the lines, so does $COLUMNS when the
  // output is not a terminal (but not when w was given)
  if (!(cols = TT.ps.cols ? : TT.ps.columns ? : TT.ps.width)
      && !wide && !isatty(1) && (cols = getenv("COLUMNS")) && !isdigit(*cols))
    cols = 0;
  if (cols) {
    char *end;
    long n = strtol(cols, &end, 10);

    if (n<1 || *end || end==cols) {
      if (TT.ps.cols || TT.ps.columns || TT.ps.width)
        ps_usage_error("number of columns must follow --cols, --width, or --columns");
    } else TT.width = n, hdr_nocut++;
  }

  if (bsd_a && bsd_x) toys.optflags |= FLAG_A;
  else if (bsd_a) TT.bsdtty = 1, toys.optflags |= FLAG_A;
  else if (bsd_x) add_selection(&TT.uu, geteuid());

  // -C selects by command name
  if (TT.ps.C) {
    struct arg_list *al;
    char *tok;

    for (al = TT.ps.C; al; al = al->next)
      for (tok = strtok(al->arg, ","); tok; tok = strtok(0, ",")) {
        TT.cmds = xrealloc(TT.cmds, (TT.ncmds+1)*sizeof(char *));
        TT.cmds[TT.ncmds++] = tok;
      }
  }
  comma_args(TT.ps.q, &TT.pp, "bad -q", parse_rest);
  space_list(TT.ps.o);
  space_list(TT.ps.O);

  // Figure out which fields to display. BSD letters next to -f, -F or -j
  // (not -l) add STAT, and the BSD formats show TIME as M:SS.
  bsdtime = bsd && !TT.ps.o && !FLAG(l);
  bstat = bsdtime && !bsd_fmt ? "STAT," : "";
  not_o = "%sTTY,TIME,CMD";
  if (bsd_fmt=='u')
    not_o = "USER:8,%s%%CPU:4,%%MEM:4,VSZ:6,RSS:5,TTY,STAT,START,TIME,ARGS=COMMAND";
  if (bsd_fmt=='l') not_o = "F,UID,%sPPID,PRI,NI,VSZ,RSS,WCHAN,STAT,TTY,TIME,ARGS=COMMAND";
  if (bsd_fmt=='j') not_o = "PPID,%sPGID,SID,TTY,TPGID,STAT,UID,TIME,ARGS=COMMAND";
  if (!bsd_fmt && bsd) not_o = "%sTTY,STAT,TIME,ARGS=COMMAND";
  if (FLAG(j)) sprintf(not_o = toybuf+128, "%%sPGID,SID,TTY,%sTIME,%s", bstat,
    *bstat ? "ARGS=COMMAND" : "CMD");
  if (FLAG(l))
    sprintf(not_o = toybuf+128, "%sS,%s,%%sPPID,C:2,PRI,NI,%s,SZ,WCHAN:6,%s%sTTY,TIME,%s",
      FLAG(y) ? "" : "F,", FLAG(f)||FLAG(F) ? "USER:8=UID" : "UID",
      FLAG(y) ? "RSS:5" : "ADDR:4", FLAG(F) ? FLAG(y) ? "PSR," : "RSS:5,PSR,"
      : "", FLAG(f)||FLAG(F) ? "START=STIME," : "",
      FLAG(f)||FLAG(F) ? "ARGS=CMD" : "CMD");
  else if (FLAG(f)||FLAG(F))
    sprintf(not_o = toybuf+128,
      "USER:8=UID,%%sPPID,%s,%sSTART=STIME,TTY,%sTIME,ARGS=CMD",
      FLAG(T) ? "TCNT" : "C:2", FLAG(F) ? "SZ,RSS:5,PSR," : "", bstat);
  else if (CFG_IS_ANDROID) sprintf(not_o = toybuf+128,
    "USER,%%sPPID,VSIZE:10,RSS,WCHAN:10,ADDR:10,S,%s",FLAG(T) ? "CMD" : "NAME");
  sprintf(toybuf, not_o, FLAG(T) ? "PID,TID," : "PID,");

  // Init TT.fields. This only uses toybuf if TT.ps.o is NULL
  if (FLAG(Z)) default_ko("LABEL", &TT.fields, 0, 0);
  TT.gnuo = !!TT.ps.o;
  default_ko(toybuf, &TT.fields, "bad -o", TT.ps.o);

  // The BSD formats show STAT 4 wide and TIME as M:SS, 6 wide
  if (bsdtime && TT.fields) {
    struct ofields *field = TT.fields;

    do {
      if (field->which==PS_TIME || field->which==PS_STAT) {
        field->bsd = 1;
        field->len = field->which==PS_TIME ? 6 : -4;
      }
    } while ((field = field->next) != TT.fields);
  }

  TT.gnuo = 1;
  if (TT.ps.O) {
    if (TT.fields) TT.fields = ((struct ofields *)TT.fields)->prev;
    comma_args(TT.ps.O, &TT.fields, "bad -O", parse_ko);
    if (TT.fields) TT.fields = ((struct ofields *)TT.fields)->next;
  }
  TT.gnuo = 0;
  dlist_terminate(TT.fields);

  // ps -l shows PRI as the kernel priority plus 60 (80 for a normal process)
  if (FLAG(l)) {
    struct ofields *field;

    for (field = TT.fields; field; field = field->next)
      if (field->which==PS_PRI) field->reverse = 2;
  }

  // BSD "ps c" shows the command name without arguments
  if (bsd_c) {
    struct ofields *field;

    for (field = TT.fields; field; field = field->next)
      if (field->which==PS_ARGS) field->which = PS_CMD;
  }

  // -f and -n change the meaning of some fields
  if (FLAG(f)||FLAG(n)) {
    struct ofields *field;

    for (field = TT.fields; field; field = field->next) {
      if (FLAG(n) && field->which>=PS_UID
        && field->which<=PS_RGROUP && (typos[field->which].slot&XX))
          field->which--;
    }
  }

  // Calculate seen fields bit array, and if we aren't deferring printing
  // print headers now (for low memory/nommu systems).
  TT.bits = get_headers(TT.fields, toybuf, sizeof(toybuf));
  if (!FLAG(M) && toybuf[strspn(toybuf, " ")]) show_header();
  if (!(FLAG(k)||FLAG(M)||forest||FLAG(H))) TT.show_process = show_ps;
  TT.match_process = ps_match_process;
  dt = dirtree_flagread("/proc", DIRTREE_SHUTUP|DIRTREE_PROC,
    (FLAG(T) || (TT.bits&(_PS_TID|_PS_TCNT)))
      ? get_threads : get_ps);

  if ((dt != DIRTREE_ABORTVAL) && (FLAG(k)||FLAG(M)||forest||FLAG(H))) {
    struct procpid **tbsort = collate(TT.kcount, dt);

    if (FLAG(M)) {
      for (i = 0; i<TT.kcount; i++) {
        struct ofields *field;

        for (field = TT.fields; field; field = field->next) {
          int len = strlen(string_field(tbsort[i], field));

          if (abs(field->len)<len) field->len = (field->len<0) ? -len : len;
        }
      }

      // Now that we've recalculated field widths, re-pad headers again
      get_headers(TT.fields, toybuf, sizeof(toybuf));
      show_header();
    }

    if (FLAG(k)) qsort(tbsort, TT.kcount, sizeof(void *), (void *)ksort);
    if (forest || FLAG(H)) {
      // process tree order; --forest draws " \_ " lines, -H indents two spaces
      int *depth, k, l, j, count = TT.kcount;
      struct procpid **ordered = top_tree_order(tbsort, count, &depth, forest);
      char pre[1024];

      for (i = 0; i<count; i++) {
        char *p = pre;

        *pre = 0;
        if (forest) {
          for (l = 1; l<depth[i] && p-pre<1000; l++) {
            for (j = i+1, k = 0; j<count && depth[j]>=l; j++)
              if (depth[j]==l) {
                k = 1;
                break;
              }
            p += sprintf(p, k ? " |  " : "    ");
          }
          if (depth[i]) strcpy(p, " \\_ ");
        } else if (depth[i]) sprintf(pre, "%*s", 2*(depth[i]<500 ? depth[i] : 500), "");
        tree_prefix = pre;
        show_ps(ordered[i]);
        tree_prefix = 0;
      }
      for (i = 0; i<count; i++) free(tbsort[i]);
      free(ordered);
      free(depth);
    } else for (i = 0; i<TT.kcount; i++) {
      show_ps(tbsort[i]);
      free(tbsort[i]);
    }
    if (CFG_TOYBOX_FREE) free(tbsort);
  }

  if (!TT.kcount) toys.exitval = 1;
  if (CFG_TOYBOX_FREE) {
    free(TT.gg.ptr);
    free(TT.GG.ptr);
    free(TT.pp.ptr);
    free(TT.PP.ptr);
    free(TT.ss.ptr);
    free(TT.tt.ptr);
    free(TT.uu.ptr);
    free(TT.UU.ptr);
    llist_traverse(TT.fields, free);
  }
}

#define FOR_top
#include "generated/flags.h"

// select which of the -o fields to sort by
static void setsort(int pos)
{
  struct ofields *field, *field2;
  int i = 0;

  if (pos<0) pos = 0;

  for (field = TT.fields; field; field = field->next) {
    if ((TT.sortpos = i++)<pos && field->next) continue;
    field2 = TT.kfields;
    field2->which = field->which;
    field2->len = field->len;
    break;
  }
}

// If we have both, adjust slot[deltas[]] to be relative to previous
// measurement rather than process start. Stomping old.data is fine
// because we free it after displaying.
static int merge_deltas(long long *oslot, long long *nslot, int milis)
{
  char deltas[] = {SLOT_utime2, SLOT_iobytes, SLOT_diobytes, SLOT_rchar,
                   SLOT_wchar, SLOT_rbytes, SLOT_wbytes, SLOT_swap};
  int i;

  for (i = 0; i<ARRAY_LEN(deltas); i++)
    oslot[deltas[i]] = nslot[deltas[i]] - oslot[deltas[i]];
  oslot[SLOT_upticks] = (milis*TT.ticks)/1000;

  return 1;
}

static int header_line(int line, int rev)
{
  if (!line) return 0;

  if (FLAG(b)) puts(toybuf);
  else {
    printf("%s%-*.*s%s\r\n", rev?"\e[7m":"", rev?TT.width:0, TT.width, toybuf,
      rev?"\e[0m":"");
  }

  return line-1;
}

static int top_pidcmp(const void *a, const void *b)
{
  long long x = (*(struct procpid **)a)->slot[SLOT_tid],
            y = (*(struct procpid **)b)->slot[SLOT_tid];

  return x<y ? -1 : x>y;
}

// Processes in process tree order (a parent, then its children by pid, each
// followed by its own children); depths[] receives the level of each row. A
// process whose parent is not in the list starts a tree of its own.
static struct procpid **top_tree_order(struct procpid **tb, int n, int **depth,
  int init_roots)
{
  struct procpid **sorted = xmalloc((n+1)*sizeof(*sorted)),
    **out = xmalloc((n+1)*sizeof(*out));
  struct procpid *keyp;
  int *first = xmalloc((n+1)*sizeof(int)), *next = xmalloc((n+1)*sizeof(int)),
    *par = xmalloc((n+1)*sizeof(int)), *stack = xmalloc((n+1)*sizeof(int)),
    *sdep = xmalloc((n+1)*sizeof(int)), i, sp, k = 0;
  struct procpid **hit;

  memcpy(sorted, tb, n*sizeof(*sorted));
  qsort(sorted, n, sizeof(*sorted), top_pidcmp);
  *depth = xmalloc((n+1)*sizeof(int));
  for (i = 0; i<n; i++) first[i] = -1;
  for (i = 0; i<n; i++) {
    struct procpid fake = {};

    par[i] = -1;
    // (a thread other than the first hangs off its process)
    fake.slot[SLOT_tid] = sorted[i]->slot[SLOT_tid]!=sorted[i]->slot[SLOT_pid]
      ? sorted[i]->slot[SLOT_pid] : sorted[i]->slot[SLOT_ppid];
    keyp = &fake; // (bsearch wants a pointer to the key's pointer)
    if (init_roots && fake.slot[SLOT_tid]==1) fake.slot[SLOT_tid] = 0;
    if (fake.slot[SLOT_tid]!=sorted[i]->slot[SLOT_tid] &&
        (hit = bsearch(&keyp, sorted, n, sizeof(*sorted), top_pidcmp)))
      par[i] = hit-sorted;
    // (lists end up in descending order, popped in ascending order)
    next[i] = -1;
    if (par[i]>=0) {
      next[i] = first[par[i]];
      first[par[i]] = i;
    }
  }
  for (i = 0; i<n; i++) {
    if (par[i]>=0) continue;
    sp = 0;
    stack[sp] = i;
    sdep[sp++] = 0;
    while (sp) {
      int cur = stack[--sp], d = sdep[sp], c;

      out[k] = sorted[cur];
      (*depth)[k++] = d;
      for (c = first[cur]; c>=0; c = next[c]) {
        stack[sp] = c;
        sdep[sp++] = d+1;
      }
    }
  }
  free(sorted);
  free(first);
  free(next);
  free(par);
  free(stack);
  free(sdep);

  return out;
}

static void top_cursor_cleanup(void)
{
  xputsn("\e[?25h");
}


static void top_common(
  int (*filter)(long long *oslot, long long *nslot, int milis))
{
  long long timeout = 0, now, stats[16];
  struct proclist {
    struct procpid **tb;
    int count;
    long long whence;
  } plist[2], *plold, *plnew, old, new, mix;
  char scratch[16], *pos;
  unsigned tock = 0;
  int i, lines, topoff = 0, done = 0, nrows = 0, *depths = 0;
  struct procpid **rows = 0;
  char tbuf[200];

  if (!TT.fields) perror_exit("no -o");

  // Avoid flicker and hide the cursor in interactive mode.
  if (!FLAG(b)) {
    sigatexit(top_cursor_cleanup);
    xputsn("\e[?25l");
  }

  toys.signal = SIGWINCH;
  TT.bits = get_headers(TT.fields, toybuf, sizeof(toybuf));
  *scratch = 0;
  memset(plist, 0, sizeof(plist));
  memset(stats, 0, sizeof(stats));
  do {
    struct dirtree *dt;
    int recalc = 1;

    plold = plist+(tock++&1);
    plnew = plist+(tock&1);
    plnew->whence = millitime();
    dt = dirtree_flagread("/proc", DIRTREE_SHUTUP|DIRTREE_PROC,
      (FLAG(H) || (TT.bits&(_PS_TID|_PS_TCNT))) ? get_threads : get_ps);
    if (dt == DIRTREE_ABORTVAL) error_exit("no /proc");
    plnew->tb = collate(plnew->count = TT.kcount, dt);
    TT.kcount = 0;

    if (readfile("/proc/stat", pos = toybuf, sizeof(toybuf))) {
      long long *st = stats+8*(tock&1);

      // user nice system idle iowait irq softirq host
      sscanf(pos, "cpu %lld %lld %lld %lld %lld %lld %lld %lld",
        st, st+1, st+2, st+3, st+4, st+5, st+6, st+7);
    }

    // First time, wait a quarter of a second to collect a little delta data.
    if (!plold->tb) {
      msleep(250);
      continue;
    }

    // Collate old and new into "mix", depends on /proc read in pid sort order
    old = *plold;
    new = *plnew;
    mix.tb = xmalloc((old.count+new.count)*sizeof(struct procpid));
    mix.count = 0;

    while (old.count || new.count) {
      struct procpid *otb = old.count ? *old.tb : 0,
                     *ntb = new.count ? *new.tb : 0;

      // If we just have old for this process, it exited. Discard it.
      if (old.count && (!new.count || *otb->slot < *ntb->slot)) {
        old.tb++;
        old.count--;

        continue;
      }

      // If we just have new, use it verbatim
      if (!old.count || *otb->slot > *ntb->slot) mix.tb[mix.count] = ntb;
      else {
        // Keep or discard
        if (filter(otb->slot, ntb->slot, new.whence-old.whence)) {
          mix.tb[mix.count] = otb;
          mix.count++;
        }
        old.tb++;
        old.count--;
      }
      new.tb++;
      new.count--;
    }

    // Don't re-fetch data if it's not time yet, just re-display existing data.
    for (;;) {
      if (recalc) {
        qsort(mix.tb, mix.count, sizeof(struct procpid *), (void *)ksort);
        // Rows to show: in process tree order or sorted, without idle ones
        // when asked (top -i)
        free(rows);
        free(depths);
        depths = 0;
        if (top_forest) rows = top_tree_order(mix.tb, mix.count, &depths, 0);
        else {
          rows = xmalloc((mix.count+1)*sizeof(*rows));
          memcpy(rows, mix.tb, mix.count*sizeof(*rows));
        }
        nrows = mix.count;
        if (top_mode() && FLAG(i)) {
          int k, j = 0;

          for (k = 0; k<nrows; k++) {
            if (!rows[k]->slot[SLOT_utime2]) continue;
            rows[j] = rows[k];
            if (depths) depths[j] = depths[k];
            j++;
          }
          nrows = j;
        }
        if (!FLAG(b)) {
          printf("\e[H\e[J");
          if (toys.signal) {
            toys.signal = 0;
            terminal_probesize(&TT.width, &TT.height);
          }
        }
        if (TT.top.m) TT.height = TT.top.m+5;
        lines = TT.height;
      }
      if (recalc && !FLAG(q)) {
        // Display "top" header.
        if (*toys.which->name == 't') {
          struct ofields field;


          // Summary lines in the procps layout: uptime and load, task
          // states, per-CPU (or total) usage, memory and swap.
          time_t tnow = time(0);
          struct tm *ltm = localtime(&tnow);
          long loadn = 0, nusers = 0, upsec = 0;
          double l3[3] = {0, 0, 0};
          unsigned long long cur[17][8];
          static unsigned long long prevc[17][8];
          int ncpu = 0, nr = 0, ns = 0, nd = 0, nt = 0, nz = 0;
          char *st;
          struct utmpx *ux;
          FILE *cf;

          field.which = PS_S;
          for (i = 0; i<mix.count; i++) {
            switch (*string_field(mix.tb[i], &field)) {
              case 'R': nr++; break;
              case 'D': nd++; break;
              case 'T': case 't': nt++; break;
              case 'Z': nz++; break;
              default: ns++;
            }
          }
          if ((st = readfile("/proc/loadavg", toybuf+512, 200)))
            sscanf(st, "%lf %lf %lf", l3, l3+1, l3+2);
          if ((st = readfile("/proc/uptime", toybuf+512, 200))) upsec = atof(st);
          setutxent();
          while ((ux = getutxent())) if (ux->ut_type == USER_PROCESS) nusers++;
          endutxent();
          (void)loadn;
          pos = toybuf+sprintf(toybuf, "top - %02d:%02d:%02d up ", ltm->tm_hour,
                               ltm->tm_min, ltm->tm_sec);
          if (upsec/86400) pos += sprintf(pos, "%ld day%s, ", upsec/86400,
                                          upsec/86400 > 1 ? "s" : "");
          if ((upsec/3600)%24) pos += sprintf(pos, "%2ld:%02ld", (upsec/3600)%24,
                                              (upsec/60)%60);
          else pos += sprintf(pos, "%ld min", (upsec/60)%60);
          sprintf(pos, ",  %ld user%s,  load average: %.2f, %.2f, %.2f",
                  nusers, nusers == 1 ? "" : "s", l3[0], l3[1], l3[2]);
          lines = header_line(lines, 0);
          sprintf(toybuf, "%ss: %d total, %d running, %d sleep, %d d-sleep, "
                  "%d stopped, %d zombie", FLAG(H) ? "Thread" : "Task",
                  mix.count, nr, ns, nd, nt, nz);
          lines = header_line(lines, 0);

          // CPU lines: per processor in pairs, or one total with -1
          memset(cur, 0, sizeof(cur));
          if ((cf = fopen("/proc/stat", "r"))) {
            char ln[256];

            while (fgets(ln, sizeof(ln), cf)) {
              int idx = -1;
              unsigned long long v[8] = {0};

              if (!strncmp(ln, "cpu ", 4)) idx = 16;
              else if (!strncmp(ln, "cpu", 3) && isdigit(ln[3])) {
                idx = atoi(ln+3);
                if (idx >= 16) continue;
                if (idx+1 > ncpu) ncpu = idx+1;
              } else continue;
              sscanf(strchr(ln, ' ')+1, "%llu %llu %llu %llu %llu %llu %llu %llu",
                     v, v+1, v+2, v+3, v+4, v+5, v+6, v+7);
              memcpy(cur[idx], v, sizeof(v));
            }
            fclose(cf);
          }
          {
            int one = FLAG(1), ncrow = one ? 1 : ncpu, r;
            int barw = one ? TT.width-27 : (TT.width-56)/2;

            if (barw<0) barw = 0;
            if (barw>(one ? 100 : 512)) barw = one ? 100 : 512;
            char cell[600];

            for (r = 0; r<ncrow; r++) {
              int idx = one ? 16 : r;
              unsigned long long d[8], tot = 0;
              double usr, sys;
              int k;

              for (k = 0; k<8; k++) {
                d[k] = cur[idx][k]-prevc[idx][k];
                tot += d[k];
              }
              if (!tot) tot = 1;
              usr = 100.0*(d[0]+d[1])/tot;
              sys = 100.0*(d[2]+d[5]+d[6])/tot;
              if (one) sprintf(cell, "%%Cpu(s): %5.1f/%-5.1f %3d[%*s] ", usr, sys,
                               (int)(usr+sys+0.5), barw, "");
              else sprintf(cell, "%%Cpu%-3d: %5.1f/%-5.1f %3d[%*s] ", r, usr,
                           sys, (int)(usr+sys+0.5), barw, "");
              if (one || !(r&1)) strcpy(toybuf, cell);
              else strcat(strcat(toybuf, "  "), cell);
              if (one || (r&1) || r == ncrow-1) lines = header_line(lines, 0);
            }
            memcpy(prevc, cur, sizeof(cur));
          }

          // Memory and swap, with the unit chosen like the summary scale
          if (readfile("/proc/meminfo", toybuf+256, sizeof(toybuf)-256)) {
            static char *keys[] = {"MemTotal:", "\nMemAvailable:", "\nSwapTotal:",
              "\nSwapFree:"};
            double v[4];
            int shift = 20, one = FLAG(1), mbar = one ? TT.width-27 :
              (TT.width-56)/2;
            char *unit = "GiB", mcell[560], scell[560];

            if (mbar<0) mbar = 0;
            if (mbar>(one ? 100 : 512)) mbar = one ? 100 : 512;

            for (i = 0; i<4; i++) {
              pos = strafter(toybuf+256, keys[i]);
              v[i] = pos ? atof(pos) : 0;
            }
            if (TT.top.E) {
              int u = tolower(*TT.top.E);

              shift = u == 'k' ? 0 : u == 'm' ? 10 : u == 'g' ? 20 :
                u == 't' ? 30 : u == 'p' ? 40 : 50;
              unit = (char *[]){"KiB", "MiB", "GiB", "TiB", "PiB", "EiB"}[shift/10];
            } else if (v[0] < 1024*1024) {
              shift = 10;
              unit = "MiB";
            }
            sprintf(mcell, "%s Mem : %4.1f/%-9.*f[%*s] ", unit,
                    v[0] ? 100.0*(v[0]-v[1])/v[0] : 0.0, !!shift,
                    v[0]/(double)(1ULL<<shift), mbar, "");
            sprintf(scell, "%s Swap: %4.1f/%-9.*f[%*s] ", unit,
                    v[2] ? 100.0*(v[2]-v[3])/v[2] : 0.0, !!shift,
                    v[2]/(double)(1ULL<<shift), mbar, "");
            if (one) {
              strcpy(toybuf, mcell);
              lines = header_line(lines, 0);
              strcpy(toybuf, scell);
              lines = header_line(lines, 0);
            } else {
              strcpy(toybuf, mcell);
              strcat(toybuf, "  ");
              strcat(toybuf, scell);
              lines = header_line(lines, 0);
            }
          }
          *toybuf = 0;
        // Display "iotop" header.
        } else {
          struct ofields *field;
          struct procpid tb;

          memset(&tb, 0, sizeof(struct procpid));
          pos = stpcpy(toybuf, "Totals:");
          for (field = TT.fields; field; field = field->next) {
            long long ll, bits = 0;
            int slot = typos[field->which].slot&(XX-1);

            if (field->which<PS_C || field->which>PS_DIO) continue;
            ll = 1LL<<field->which;
            if (bits&ll) continue;
            bits |= ll;
            for (i=0; i<mix.count; i++)
              tb.slot[slot] += mix.tb[i]->slot[slot];
            pos += snprintf(pos, sizeof(toybuf)/2-(pos-toybuf),
              " %s: %*s,", typos[field->which].name,
              field->len, string_field(&tb, field));
          }
          *--pos = 0;
        }

        lines = header_line(lines, 0);
        // print line of header labels for currently displayed fields
        get_headers(TT.fields, pos = toybuf, sizeof(toybuf));
        for (i = TT.scroll; *pos; i++) {
          while (isspace(*pos)) pos++;
          if (!FLAG(b) && pos!=toybuf && i==TT.sortpos) pos[-1] = '[';
          while (*pos && !isspace(*pos)) pos++;
          if (!FLAG(b) && *pos && i==TT.sortpos) *pos++ = ']';
        }
        if (FLAG(b)) while (isspace(*(pos-1))) --pos;
        *pos = 0;
        lines = header_line(lines, 1);
      }
      if (!recalc && !FLAG(b)) printf("\e[%dH\e[J", 1+TT.height-lines);

      for (i = 0; i<lines && i+topoff<nrows; i++) {
        // Running processes are shown in bold.
        int bold = !FLAG(b) && rows[i+topoff]->state == 'R';

        if (!FLAG(b) && i) putchar('\n');
        if (bold) printf("\e[1m");
        if (depths && depths[i+topoff]) {
          snprintf(tbuf, sizeof(tbuf), "%*s`- ", 4*depths[i+topoff]-3, "");
          tree_prefix = tbuf;
        } else tree_prefix = 0;
        show_ps(rows[i+topoff]);
        tree_prefix = 0;
        if (bold) printf("\e[m");
      }

      if (TT.top.n && !--TT.top.n) {
        done++;
        break;
      }

      now = millitime();
      if (timeout<=now) timeout = new.whence+TT.top.d;
      if (timeout<=now || timeout>now+TT.top.d) timeout = now+TT.top.d;

      fflush(stdout);

      // In batch mode, we ignore the keyboard.
      if (FLAG(b)) {
        msleep(timeout-now);
        // A blank line between datasets.
        xputc('\n');
        break;
      }

      recalc = 1;
      i = scan_key_getsize(scratch, timeout-now, &TT.width, &TT.height);
      if (i==-1 || i==3 || toupper(i)=='Q') {
        done++;
        break;
      }
      if (i==-2) break;
      if (i==-3) continue;

      // Flush unknown escape sequences.
      if (i==27) while (0<scan_key_getsize(scratch, 0, &TT.width, &TT.height));
      else if (i=='\r' || i==' ') {
        timeout = 0;
        break;
      } else if (toupper(i)=='R')
        ((struct ofields *)TT.kfields)->reverse *= -1;
      else {
        i -= 256;
        if (i == (KEY_SHIFT|KEY_LEFT)) setsort(TT.sortpos-1);
        else if (i == (KEY_SHIFT|KEY_RIGHT)) setsort(TT.sortpos+1);
        else if (i == KEY_RIGHT) TT.scroll++;
        else if (i == KEY_LEFT && TT.scroll) TT.scroll--;
        else if (recalc-- && i == KEY_UP) topoff--;
        else if (i == KEY_DOWN) topoff++;
        else if (i == KEY_PGDN) topoff += lines;
        else if (i == KEY_PGUP) topoff -= lines;
        else continue;
        if (topoff<0) topoff = 0;
        if (topoff>nrows) topoff = nrows;
      }
    }

    free(mix.tb);
    for (i=0; i<plold->count; i++) free(plold->tb[i]);
    free(plold->tb);
  } while (!done);

  if (!FLAG(b)) tty_reset();
}

static void top_setup(char *defo, char *defk)
{
  common_setup();

  // Are we doing "batch" output or interactive?
  if (FLAG(b)) {
    TT.width = TT.height = 99999;
    if (top_mode()) {
      char *cols = getenv("COLUMNS");

      TT.width = (cols && atoi(cols)>0) ? atoi(cols) : 80;
    }
    if (TT.top.w > 0) TT.width = TT.top.w;
  } else {
    // Grab starting time, make terminal raw, switch off cursor,
    // set signal handler to put terminal/cursor back to normal at exit.
    TT.time = millitime();
    start_redraw(&TT.width, &TT.height);
  }

  comma_args(TT.top.u, &TT.uu, "bad -u", parse_rest);
  comma_args(TT.top.U, &TT.UU, "bad -U", parse_rest);
  comma_args(TT.top.p, &TT.pp, "bad -p", parse_rest);
  TT.match_process = shared_match_process;

  default_ko(defo, &TT.fields, "bad -o", TT.top.o);
  dlist_terminate(TT.fields);

  // First (dummy) sort field is overwritten by setsort()
  default_ko("-S", &TT.kfields, 0, 0);
  default_ko(defk, &TT.kfields, "bad -k", TT.top.k);
  dlist_terminate(TT.kfields);
  setsort(TT.top.s-1);
}

// The field names of procps top, as "top -O" lists them
static char *top_names[] = {"PID", "PPID", "UID", "USER", "RUID", "RUSER",
  "SUID", "SUSER", "GID", "GROUP", "PGRP", "TTY", "TPGID", "SID", "PR", "NI",
  "nTH", "P", "%CPU", "TIME", "TIME+", "%MEM", "VIRT", "SWAP", "RES", "CODE",
  "DATA", "SHR", "nMaj", "nMin", "nDRT", "S", "COMMAND", "WCHAN", "Flags",
  "CGROUPS", "SUPGIDS", "SUPGRPS", "TGID", "OOMa", "OOMs", "ENVIRON", "vMj",
  "vMn", "USED", "nsIPC", "nsMNT", "nsNET", "nsPID", "nsUSER", "nsUTS", "LXC",
  "RSan", "RSfd", "RSlk", "RSsh", "CGNAME", "NU", "LOGID", "EXE", "RSS", "PSS",
  "PSan", "PSfd", "PSsh", "USS", "ioR", "ioRop", "ioW", "ioWop", "AGID", "AGNI",
  "STARTED", "ELAPSED", "%CUU", "%CUC", "nsCGROUP", "nsTIME", "CLS", "Docker",
  "nFD"};

static void top_help(void)
{
  xputs("\nUsage:\n top [options]\n\nOptions:\n"
" -b, --batch-mode                run in non-interactive batch mode\n"
" -c, --cmdline-toggle            reverse last remembered 'c' state\n"
" -d, --delay =SECS [.TENTHS]     iterative delay as SECS [.TENTHS]\n"
" -E, --scale-summary-mem =SCALE  set mem as: k,m,g,t,p,e for SCALE\n"
" -e, --scale-task-mem =SCALE     set mem with: k,m,g,t,p for SCALE\n"
" -H, --threads-show              show tasks plus all their threads\n"
" -i, --idle-toggle               reverse last remembered 'i' state\n"
" -n, --iterations =NUMBER        exit on maximum iterations NUMBER\n"
" -O, --list-fields               output all field names, then exit\n"
" -o, --sort-override =FIELD      force sorting on this named FIELD\n"
" -p, --pid =PIDLIST              monitor only the tasks in PIDLIST\n"
" -S, --accum-time-toggle         reverse last remembered 'S' state\n"
" -s, --secure-mode               run with secure mode restrictions\n"
" -U, --filter-any-user =USER     show only processes owned by USER\n"
" -u, --filter-only-euser =USER   show only processes owned by USER\n"
" -w, --width [=COLUMNS]          change print width [,use COLUMNS]\n"
" -1, --single-cpu-toggle         reverse last remembered '1' state\n"
"\n"
" -h, --help                      display this help text, then exit\n"
" -V, --version                   output version information & exit\n"
"\nFor more details see top(1).");
}

// Check an -e or -E scale argument and return the letter
static char top_scale_arg(char *arg)
{
  if (!arg) return 0;
  if (arg[0] && !arg[1] && strchr("kmgtpeKMGTPE", *arg)) return tolower(*arg);
  error_exit("bad memory scaling arg '%s'", arg);

  return 0;
}

void top_main(void)
{
  char *cmd = FLAG(c) ? "CMD=COMMAND" : "ARGS=COMMAND", *over = 0;
  int i;

  if (FLAG(V)) {
    show_version();
    return;
  }
  if (FLAG(h)) {
    top_help();
    return;
  }
  if (FLAG(O)) {
    for (i = 0; i<ARRAY_LEN(top_names); i++) xputs(top_names[i]);
    return;
  }
  top_scale = top_scale_arg(TT.top.e);
  top_scale_arg(TT.top.E);
  top_accum = FLAG(S);
  if (TT.top.o) {
    struct arg_list *al;

    for (al = TT.top.o; al; al = al->next) over = al->arg;
    top_forest = 0;
  } else top_forest = 1;

  // The rows of procps top; -H shows the thread id as PID
  sprintf(toybuf, "%s:7%s,USER:8,PR:3,NI:3,VIRT:7,RES:6,%%CPU:5,%%MEM:5,"
    "TIME+:9,S,%s", FLAG(H) ? "TID" : "PID", FLAG(H) ? "=PID" : "", cmd);
  if (!TT.top.s) TT.top.s = 7;
  TT.top.o = 0;
  top_setup(toybuf, "-%CPU,-ETIME,-PID");

  // -o FIELD: sort by this field, highest first (a leading - gives lowest
  // first, a + is the default), instead of the default order
  if (over) {
    struct ofields *kf = TT.kfields, *tmp = 0;
    char *spec = xmprintf("%c%s", *over=='-' ? '+' : '-',
      *over=='-' || *over=='+' ? over+1 : over);

    if (parse_ko(&tmp, spec, strlen(spec)))
      error_exit("unrecognized field name '%s'", over);
    kf->which = tmp->which;
    kf->len = tmp->len;
    kf->reverse = tmp->reverse;
    TT.sortpos = -1;
    free(spec);
  }

  top_common(merge_deltas);
}

#define FOR_iotop
#include "generated/flags.h"

// Compare old and new proces lists to measure changes
static int iotop_filter(long long *oslot, long long *nslot, int milis)
{
  // Current I/O, or accumulated since process start?
  if (!FLAG(a)) merge_deltas(oslot, nslot, milis);
  else oslot[SLOT_upticks] = ((millitime()-TT.time)*TT.ticks)/1000;

  return !FLAG(O) || oslot[SLOT_iobytes+!FLAG(A)];
}

void iotop_main(void)
{
  char *s1 = 0, *s2 = 0, *d = "D"+FLAG(A);

  if (FLAG(K)) TT.forcek++;

  top_setup(s1 = xmprintf("PID,PR,USER,%sREAD,%sWRITE,SWAP,%sIO,COMM",d,d,d),
    s2 = xmprintf("-%sIO,-ETIME,-PID",d));
  free(s1);
  free(s2);
  top_common(iotop_filter);
}

// pkill's plumbing wraps pgrep's and thus mostly takes place in pgrep's flag
// context, so force pgrep's flags on even when building pkill standalone.
// (All the pgrep/pkill functions drop out when building ps standalone.)
#define FORCE_FLAGS
#define FOR_pgrep
#include "generated/flags.h"

struct regex_list {
  struct regex_list *next;
  regex_t reg;
};

static void do_pgk(struct procpid *tb)
{
  int pk = toys.which->name[1] == 'k';

  if (TT.pgrep.signal || pk) {
    int err;

    if (TT.pgrep.q) {
      union sigval sv;

      sv.sival_int = atoi(TT.pgrep.q);
      err = sigqueue(*tb->slot, TT.pgrep.signal, sv);
    } else err = kill(*tb->slot, TT.pgrep.signal);
    if (err) {
      char *s = num_to_sig(TT.pgrep.signal);

      if (!s) sprintf(s = toybuf, "%d", TT.pgrep.signal);
      perror_msg("%s->%lld", s, *tb->slot);
    } else if (pk && FLAG(l)) printf("%s killed (pid %lld)\n", tb->str, *tb->slot);
  }
  if (!FLAG(c) && !pk) {
    static int printed;

    if (TT.pgrep.d && printed++) printf("%s", TT.pgrep.d);
    printf("%lld", *tb->slot);
    if (FLAG(a)|FLAG(l)) printf(" %s", tb->str+tb->offset[4]*FLAG(a));
    if (!TT.pgrep.d) printf("\n");
  }
}

static long long pgrep_sel_pid, pgrep_anc[64];
static int pgrep_nanc;
static int pgrep_sel;

static void match_pgrep(void *p)
{
  struct procpid *tb = p;
  regmatch_t match;
  struct regex_list *reg;
  char *name = tb->str+tb->offset[4]*FLAG(f);

  // Never match ourselves.
  if (TT.pgrep.self == *tb->slot) return;
  // -O: only processes older than that many seconds
  if (TT.pgrep.O && tb->slot[SLOT_upticks]/TT.ticks < atol(TT.pgrep.O)) return;
  // -A: not our ancestors
  if (FLAG(A)) {
    int i;

    for (i = 0; i<pgrep_nanc; i++) if (pgrep_anc[i]==*tb->slot) return;
  }
  // -H: only if the process has a handler for the signal
  if (FLAG(H)) {
    char path[64], *st;
    unsigned long long caught = 0;

    sprintf(path, "/proc/%lld/status", *tb->slot);
    if ((st = readfile(path, toybuf+2048, 2048)) && (st = strstr(st, "SigCgt:")))
      sscanf(st+7, "%llx", &caught);
    if (!(caught & (1ULL<<(TT.pgrep.signal-1)))) return;
  }
  // --env: the environment has NAME=VALUE (or NAME)
  if (TT.pgrep.env) {
    char path[64], *buf = 0;
    size_t cap = 0;
    FILE *fp;
    int hit = 0;

    sprintf(path, "/proc/%lld/environ", *tb->slot);
    if ((fp = fopen(path, "r"))) {
      while (!hit && getdelim(&buf, &cap, 0, fp)>0) {
        struct arg_list *al;

        for (al = TT.pgrep.env; al && !hit; al = al->next) {
          char *list = xstrdup(al->arg), *tok, *sp;

          for (tok = strtok_r(list, ",", &sp); tok; tok = strtok_r(0, ",", &sp))
            // NAME=VALUE must match the whole entry, a bare NAME its name
            if (strchr(tok, '=') ? !strcmp(buf, tok) :
                (!strncmp(buf, tok, strlen(tok)) && buf[strlen(tok)]=='='))
              hit++;
          free(list);
        }
      }
      free(buf);
      fclose(fp);
    }
    if (!hit) return;
  }
  if (TT.pgrep.r) {
    char *st = TT.pgrep.r;

    while (*st && (*st == ',' || *st != tb->state)) st++;
    if (!*st) return;
  }

  {
    // -v negates the selectors and the pattern together
    int ok = pgrep_sel_pid == *tb->slot ? pgrep_sel != 0 : 1;

    if (TT.pgrep.regexes) {
      for (reg = TT.pgrep.regexes; reg; reg = reg->next) {
        if (regexec(&reg->reg, name, 1, &match, 0)) continue;
        if (FLAG(x))
          if (match.rm_so || match.rm_eo!=strlen(name)) continue;
        break;
      }
      if (!reg) ok = 0;
    }
    if (!ok == !FLAG(v)) return;
  }

  // pgrep should return success if there's a match.
  toys.exitval = 0;

  // Repurpose a field for -c count.
  TT.sortpos++;
  if (FLAG(n)||FLAG(o)) {
    long long ll = tb->slot[SLOT_starttime];

    if (FLAG(o)) ll *= -1;
    if (TT.time && (FLAG(o) ? TT.time>=ll : TT.time>ll)) return;
    TT.time = ll;
    free(TT.pgrep.snapshot);
    TT.pgrep.snapshot = xmemdup(toybuf, (name+strlen(name)+1)-toybuf);
  } else do_pgk(tb);
}

static int pgrep_match_process(long long *slot)
{
  int i = shared_match_process(slot);

  // remember the selector result for match_pgrep (-1: none given)
  pgrep_sel_pid = *slot;
  pgrep_sel = i;

  return 1;
}

void pgrep_main(void)
{
  char **arg;
  struct regex_list *reg;

  TT.pgrep.self = getpid();
  TT.ticks = sysconf(_SC_CLK_TCK);
  if (FLAG(V)) {
    show_version();
    return;
  }

  // -SIGNAL (found by pkill_prescan) and --signal give the signal, -L too
  if (TT.pgrep.sig) TT.pgrep.L = TT.pgrep.sig;
  if (TT.pgrep.L && 0>(TT.pgrep.signal = sig_to_num(TT.pgrep.L))) {
    fprintf(stderr, "Unknown signal \"%s\".\nUsage: %s [options] <pattern>\n"
      "See %s --help or %s(1).\n", TT.pgrep.L, toys.which->name,
      toys.which->name, toys.which->name);
    toys.exitval = 2;
    xexit();
  }
  if (FLAG(H) && !TT.pgrep.signal) TT.pgrep.signal = SIGTERM;
  if (FLAG(A)) {
    long long pid = getppid();
    char path[64], *st;

    while (pid>1 && pgrep_nanc<ARRAY_LEN(pgrep_anc)) {
      pgrep_anc[pgrep_nanc++] = pid;
      sprintf(path, "/proc/%lld/stat", pid);
      if (!(st = readfile(path, toybuf+2048, 2048)) || !(st = strrchr(st, ')'))
          || 1>sscanf(st, ") %*c %lld", &pid)) break;
    }
  }

  comma_args(TT.pgrep.G, &TT.GG, "bad -G", parse_rest);
  comma_args(TT.pgrep.g, &TT.gg, "bad -g", parse_rest);
  comma_args(TT.pgrep.P, &TT.PP, "bad -P", parse_rest);
  comma_args(TT.pgrep.s, &TT.ss, "bad -s", parse_rest);
  comma_args(TT.pgrep.t, &TT.tt, "bad -t", parse_rest);
  comma_args(TT.pgrep.U, &TT.UU, "bad -U", parse_rest);
  comma_args(TT.pgrep.u, &TT.uu, "bad -u", parse_rest);

  if (TT.pgrep.F) {
    char *text = readfile(TT.pgrep.F, 0, 0), *tok;
    struct arg_list *al = 0, **tail = &al;

    if (!text) perror_exit("%s", TT.pgrep.F);
    if ((tok = strtok(text, " \t\r\n,"))) {
      *tail = xzalloc(sizeof(**tail));
      (*tail)->arg = xstrdup(tok);
      tail = &(*tail)->next;
    }
    comma_args(al, &TT.pp, "bad -F", parse_rest);
  }

  if ((toys.optflags&(FLAG_x|FLAG_f)) ||
      !(toys.optflags&(FLAG_G|FLAG_g|FLAG_P|FLAG_s|FLAG_t|FLAG_U|FLAG_u)))
    if (!toys.optc && !TT.pgrep.F) {
      fprintf(stderr, "%s: no matching criteria specified\n"
        "Try `%s --help' for more information.\n", toys.which->name,
        toys.which->name);
      toys.exitval = 2;
      xexit();
    }

  if (FLAG(f)|FLAG(a)) TT.bits |= _PS_CMDLINE;
  for (arg = toys.optargs; *arg; arg++) {
    reg = xmalloc(sizeof(struct regex_list));
    xregcomp(&reg->reg, *arg, REG_EXTENDED|(FLAG(i) ? REG_ICASE : 0));
    reg->next = TT.pgrep.regexes;
    TT.pgrep.regexes = reg;
  }
  TT.match_process = pgrep_match_process;
  TT.show_process = match_pgrep;

  // pgrep should return failure if there are no matches.
  toys.exitval = 1;

  dirtree_flagread("/proc", DIRTREE_SHUTUP|DIRTREE_PROC, get_ps);
  if (FLAG(c)) printf("%d\n", TT.sortpos);
  if (TT.pgrep.snapshot) {
    do_pgk(TT.pgrep.snapshot);
    if (CFG_TOYBOX_FREE) free(TT.pgrep.snapshot);
  }
  if (TT.pgrep.d) xputc('\n');
}

#define FOR_pkill
#include "generated/flags.h"

// -SIGNAL (a number or a signal name in capitals) may be anywhere on the
// command line of pkill. Take it and "--signal SIG" out before the options
// are parsed and hand it over in TT.pgrep.sig.
static char *pkill_sig;

void pkill_prescan(char **argv)
{
  int i, j;

  for (i = 1; argv[i]; i++) {
    char *a = argv[i], *sig = 0;
    int n = 1;

    if (!strcmp(a, "--")) break;
    if (!strncmp(a, "--signal=", 9)) sig = a+9;
    else if (!strcmp(a, "--signal") && argv[i+1]) sig = argv[i+1], n = 2;
    else if (*a=='-' && a[1] && a[1]!='-') {
      for (j = 1; isdigit(a[j]); j++);
      if (!a[j]) sig = a+1;
      else {
        for (j = 1; isupper(a[j]) || isdigit(a[j]); j++);
        if (!a[j] && j>2 && sig_to_num(a+1)>=0) sig = a+1;
      }
    }
    if (!sig) continue;
    pkill_sig = sig;
    for (j = i; argv[j+n-1]; j++) argv[j] = argv[j+n];
    i--;
  }
}

void pkill_main(void)
{
  // pgrep -v negates the match, pkill has no such option
  if (FLAG(v)) pgrep_usage_error("invalid option -- '%.*s'", "v", 1);
  if (pkill_sig) TT.pgrep.sig = pkill_sig;
  if (!TT.pgrep.sig && !TT.pgrep.L) TT.pgrep.signal = SIGTERM;
  pgrep_main();
}
