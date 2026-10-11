.. SPDX-License-Identifier: 0BSD

=====================
curio and Toybox
=====================

curio is a fork of Toybox 0.8.15 (0BSD). This document lists what curio
changes relative to Toybox. Everything else is unchanged upstream code.

The multicall name
==================

The multicall binary is named ``curio``. Toybox names it ``toybox``.

* The build produces ``curio`` and ``generated/unstripped/curio``
  (``OUTNAME`` in ``configure``). With ``TARGET`` set the binary is
  ``curio-$TARGET``, as upstream does with ``toybox-$TARGET``.
* ``curio``, ``curio --help``, ``curio --long``, ``curio --version`` and
  ``curio COMMAND [ARGS...]`` behave as the matching ``toybox`` invocations.
  Help, usage and version text that names the multicall binary says
  ``curio``. Error messages from the multiplexer itself use that name too.
* ``curio toybox COMMAND ARGS`` works, so does a symlink called ``toybox``
  (or ``toybox-ARCH``), because ``toybox`` is accepted as an alias for the
  multiplexer, both as ``argv[0]`` and as a subcommand. Upstream scripts
  and tests that call ``toybox`` keep working.
* ``make curio`` builds the binary. ``make toybox`` is kept as an alias for
  it, because upstream scripts such as ``mkroot`` use that target.

Where the name lives
====================

The name is set in one place for C code, ``CURIO_ID`` in ``toys.h``, next
to ``CURIO_ALIAS`` (the accepted upstream name). ``main.c`` lists the
multiplexer entry of ``toy_list[]`` under that name, and ``toy_find()``
accepts both names. The multiplexer's internal identifiers
(``toybox_main``, ``CONFIG_TOYBOX``, ``HELP_toybox``, the ``USE_TOYBOX()``
macro, and so on) are not renamed, which keeps merges from upstream small.
Shell scripts take the output name from ``OUTNAME`` in ``configure``.

Installing
==========

``make install`` and ``make install_flat`` (``scripts/install.sh``) copy
``curio`` into ``$PREFIX`` (``$PREFIX/bin`` for ``install``) and create the
command links pointing at it.

They also create a ``toybox`` link next to the binary, of the same kind as
the command links (a symlink with ``--symlink``, otherwise a hard link).
The link costs nothing, and upstream tooling such as ``mkroot`` and the
Toybox release scripts looks for a ``toybox`` entry. Remove the ``toybox`` line in
``scripts/install.sh`` to drop it. ``make uninstall`` and
``make uninstall_flat`` remove both names.

Test suite
==========

``make tests`` runs the unmodified Toybox test suite against ``curio``.
``scripts/runtest.sh`` recognises the ``curio`` version string in addition
to ``toybox`` when it decides whether a host command is the multicall
binary.

Build configuration
===================

``make defconfig`` gives the configuration used for Curve Linux. It differs
from Toybox's in these defaults (the ``default`` line of the ``config`` block
of each applet):

* On: ``getty``, ``modprobe``, ``syslogd``, ``klogd`` (promoted from
  ``toys/pending`` to ``toys/other``), and ``expr``, ``tr``, ``csplit``,
  ``stty`` (in ``toys/pending``). Build and test scripts under ``configure``
  and ``scripts/`` run with POSIX ``/bin/sh`` without requiring ``bash``.
* Off, because the Curve Linux image takes them from other packages:
  ``grep``, ``egrep``, ``fgrep``, ``find``, ``xargs``, ``sort`` (FreeBSD
  programs of chimerautils), ``awk`` (FreeBSD awk), and ``tar``, ``cmp``,
  ``patch``, ``gunzip``, ``zcat``, ``bzcat``, ``bunzip2``, ``cpio``.
* Off, because they use ``crypt()``: ``su``, ``passwd``, ``login``,
  ``sulogin``, ``mkpasswd``, ``chsh``. With them off the binary does not link
  ``libcrypt``; ``readelf -d curio`` lists ``libc`` and ``libm`` only.

Everything can still be switched with ``make menuconfig``-style editing of
``.config`` (``scripts/genconfig.sh``); the sources of the applets are
unchanged.

Behaviour changes for GNU compatibility
=======================================

The changes below make curio follow what the GNU programs print, as seen from
running them, so that build systems and test suites written against GNU
programs work. Each has tests in ``tests/``. Messages go to standard error as
before; where a message text differs from before, it follows the GNU text.

``cat``
    ``-e``, ``-t`` and ``-A`` imply ``-v``, as ``-vE``, ``-vT`` and ``-vET``.
    Added ``-E``, ``-T``, ``-n``, ``-b``, ``-s`` and the long options.
    An input that is the output file is refused with ``cat: NAME: input file
    is output file`` and exit status 1, and ``cat`` goes on with the next
    file. The input and the output must be the same file (device and inode)
    and the output a regular file, and the output position, which is the end
    of the file when it is opened for appending, must lie past the input
    position. So ``cat f >> f`` and ``cat a f >> f`` are refused, while
    ``cat f f > f`` (the shell has emptied ``f``), ``cat f 1<>f`` and a
    ``cat`` on a device or a pipe copy as before. Without the check a file
    that is read and appended to at the same time grows without end.

``id``, ``groups``, ``whoami``
    A process whose effective ids differ from its real ids (a set-user-id
    program, or one that called ``seteuid()``) keeps its effective ids: curio
    used to give them up before ``id`` ran, so ``id -u`` printed the real user
    ID. ``-u`` and ``-g`` print the effective ID and ``-r`` the real one.
    Without options the line starts with the real ``uid=`` and ``gid=``, adds
    ``euid=`` and ``egid=`` when they differ, and ``groups=`` starts with the
    effective group. ``-G`` prints the real group, the effective group when it
    is another, then the others, each once (``-r`` does not change it). An ID
    that has no entry in the user or group database is printed as a number
    (no ``(name)``); with ``-n`` it is a message ``cannot find name for user
    ID N`` and exit status 1, and the number is printed. ``-n`` and ``-r``
    without ``-u``, ``-g`` or ``-G`` are an error (exit status 1).

``ls``
    ``-R`` titles are the directory names as typed (``ls -R lib/`` prints
    ``lib/:``) and subdirectories are appended with one slash.

``ps``
    BSD style letters without a dash (``a x u l j c h n w``; ``o`` and ``p``
    take the next argument), so ``ps aux``, ``ps axo pid,comm`` and
    ``ps h -o pid -p 1`` work. ``-o`` takes comma or space separated lists
    and a ``=title`` no longer narrows the column. With ``-o`` the names
    ``comm``, ``args``, ``command``, ``cmd``, ``tty`` have the procps meaning
    and header (``COMMAND``, ``TT``). New fields ``sid``, ``tpgid``, ``nlwp``,
    ``lwp``, ``pmem``, ``start``, ``lstart``, ``start_time``. New options
    ``-C``, ``-q``, ``-j``, ``-L`` (as ``-T``), ``-h``/``--no-headers``, ``-H``
    and ``-m`` (accepted, no indentation or grouping is done). Header lines
    have no trailing blanks.

``expr``
    The result of ``A : RE | B : RE`` was freed too early and printed garbage;
    fixed. Added ``match``, ``substr``, ``index``, ``length``, ``+ TOKEN``,
    ``--``. Integers have up to 38 digits (128 bit) instead of wrapping at 64
    bits; beyond that the error is ``integer overflow``. The messages of
    syntax errors follow GNU. ``|`` of two false values is ``0``.

``install``
    Now in ``toys/posix/install.c``, no longer part of ``cp.c``. The mode of
    ``-m`` and the default 755 do not depend on the umask and include setuid,
    setgid and sticky bits. Added ``-b``/``--backup[=CONTROL]``, ``-S``,
    ``-T``, ``-t``/``--target-directory``, ``-C``, ``--owner``, ``--group``,
    ``--strip-program`` and the other long names. An existing destination is
    removed and recreated, so a program that is running can be replaced.

``date``, ``touch -d``
    ``date -d`` and ``touch -d`` read the dates GNU date reads: ``now``,
    ``yesterday``, ``tomorrow``, ``+1 month``, ``3 days ago``,
    ``next friday``, ``third friday``, ``Jan 2 2020``,
    ``January 2, 2020 3:04 PM``, ``Thu, 02 Jan 2020 03:04:05 +0000``,
    ``01/02/2020``, ``20200102``, zone names and offsets
    (``lib/getdate.c``). A date that doesn't exist (``2021-02-29``) is an
    error instead of rolling over. ``noon`` and ``midnight`` are not words
    (as in GNU date), and ``second`` is the unit, not an ordinal. A signed
    number right after a time is a zone (``12:00 +1 day`` is 12:00 at +01:00,
    plus one day), a string with no date and no time keeps the nanoseconds of
    the clock, ``-d ''`` is today at 00:00:00, and hours, minutes and seconds
    are added as elapsed time. The older ``MMDDhhmm[[CC]YY]`` forms still
    work. Added ``-f``/``--file``, ``-R``, ``--rfc-3339``, ``--reference``,
    ``--universal`` and ``%q``. A second operand is an error
    (``extra operand '+%m'``).

``sed``
    ``first~step``, ``addr,~N``, ``0,/re/``, ``/re/I`` and ``/re/M``; the
    ``s`` flags ``e``, ``M`` and ``N`` combined with ``g``; ``\U \L \u \l \E``;
    ``\xHH \oNNN \dNNN \cX`` and ``\b`` (a word boundary in a regex); the
    commands ``R``, ``W``, ``z``, ``F``, ``e`` and ``v``; ``l N`` and
    ``-l N`` (default 70, as GNU); ``#n`` as the first line; ``-i'pre_*'``;
    ``--follow-symlinks``; ``--sandbox``; ``w /dev/stdout`` and
    ``/dev/stderr``; status 2 for a missing input file; ``y`` with UTF-8
    characters; the long options ``--in-place``, ``--quiet``, ``--silent``,
    ``--expression``, ``--file``, ``--regexp-extended``, ``--separate``,
    ``--null-data`` and ``--line-length``; ``-u`` and ``-b`` are accepted
    without effect. ``--debug`` prints the program as GNU lists it (the
    compiled form), then for each cycle the input line, the pattern space,
    every command that runs, the registers of the first match of an ``s``
    (``MATCHED REGEX REGISTERS``), the hold space after ``g h H x`` and the end
    of the cycle. ``--posix`` turns off the GNU extensions that can be told
    apart: ``N`` on the last line deletes the pattern space without printing
    it; the commands ``e F z v``, one-line ``a i c`` and the address forms
    ``I M first~step addr,+N addr,~N`` are errors; in a BRE ``\+ \? \|`` and
    the class letters (``\s \w \b \<`` and the like) are plain characters;
    ``\U \L \u \l \E`` in the replacement are plain letters; and ``w
    /dev/stdout`` writes to a file of that name. The messages and the
    ``char N`` positions are GNU's.

``head``, ``tail``, ``tac``, ``wc``, ``od``, ``tr``
    ``head -n -N`` and ``-c -N`` (all but the last N), ``-z``; ``tail -q``,
    ``-v``, ``-z`` (and ``--quiet``, ``--silent``, ``--verbose``), and ``-n 0`` prints nothing; ``tac -s``, ``-b``, ``-r``;
    ``wc`` pads its numbers to the digits of the total size of the files
    (7 for standard input) with no padding for one file and one column, and
    has ``--files0-from``, ``--total`` and the long names; ``od`` puts one
    space before each field and prints the short last line after ``*``;
    ``tr`` accepts ``[c*N]`` and ``[c*]`` in the second set.

GNU long options and messages
    ``rm`` (``-d``, ``-I``, ``--one-file-system``, ``--no-preserve-root``,
    GNU ``-v`` text), ``mkdir`` and ``rmdir`` (``-v`` on standard output),
    ``ln`` (``-b``, ``-S``, ``-P``, ``-L``, long names), ``cp`` and ``mv``
    (``-b``, ``-S``, ``--backup``, ``--target-directory``,
    ``--no-preserve``, ``--attributes-only``, ``--reflink``, ``--sparse``,
    ``-a`` keeps hard links, ``mv -v`` prints ``renamed``), ``stat``
    (``--printf``, ``--dereference``, ``--file-system``, ``--terse``,
    quoted ``%N``, ``%W``, GNU file type names), ``touch`` (``--reference``,
    ``--date``, ``--time``, ...), ``mktemp`` (``--suffix``), ``readlink`` and
    ``realpath`` (``--canonicalize-existing``, ``--canonicalize-missing``,
    ...), ``chmod`` (``--reference``, ``-H``, ``-L``, ``-P``, long names),
    ``chown`` and ``chgrp`` (``--from``, ``-c``, GNU ``-v`` text), ``du``
    (long names of the existing options). Error messages of these programs
    start with the GNU words (``cannot remove``, ``cannot stat``, ...).

``free``
    Prints the layout of procps ``free``: ``buff/cache`` and ``available``
    columns, KiB by default, ``-b -k -m -g -h --si -w -t -l -s -c`` and the
    long unit names (``--kilo``, ``--mebi``, ...). ``used`` is ``total`` minus
    ``available``.

``pgrep``, ``pkill``
    ``-i`` and the long names of the existing options (``--count``,
    ``--list-name``, ``--delimiter``, ``--exact``, ``--full``, ``--newest``,
    ``--oldest``, ``--inverse``, ...).

New applets
    ``users`` (names of the users in the utmp file, sorted, one line).

Known differences from GNU
==========================

* The character type follows the locale (see "Phase 3 additions (part 4)"):
  bytes with no locale, ``C`` or ``POSIX``, as GNU. GNU ``fmt`` counts bytes
  also in a UTF-8 locale, curio counts display columns there. GNU ``paste``
  takes the bytes of ``-d`` as delimiters, curio takes the characters (an
  invalid byte in the list is a delimiter of one byte). ``cut -n -b`` in a
  UTF-8 locale treats bytes; GNU numbers characters.
* Accidents of the GNU programs that are not copied: ``sed`` ``\U``, ``\L``,
  ``\u`` and ``\l`` turn every byte above 127 into 0xFF in the C locale
  (curio leaves the bytes), ``sed --debug`` prints such a byte as ``\o3777...``
  (curio prints the byte), ``rev`` fails in the C locale on a byte above 127
  (curio reverses bytes), ``expand`` leaves a tab unexpanded after an invalid
  byte in UTF-8, ``ls -C`` puts no separator after a name with a control
  character in a UTF-8 locale, ``watch`` stops a line at a byte above 127 in
  the C locale, ``date -d @-1.5`` gives -2.5 (curio -1.5) and ``--cols`` of
  ``ps`` may print rows up to twice the width.
* ``--version`` prints curio's own line (``NAME (curio) 0.8.15``) and the
  comparison suite lists those cases as accepted differences
  (``cases/accepted.txt``).
* Toybox resets ``SIGPIPE`` to the default in every applet.
* ``sed --debug`` writes the bytes above 127 of the pattern space and of the
  hold space as they are; GNU writes each as ``\o`` and a sign-extended
  number (``\o37777777703``). GNU lists ``addr,+0`` and ``addr,~0`` as
  ``[ADDR-NULL]`` and writes a NUL byte after the text of an ``e`` command in
  the trace from the second cycle on; curio does neither. ``sed --posix`` does not
  check ``l``, ``q``, ``Q`` and ``}`` for extra characters (GNU: "extra
  characters after command") and keeps ``-s``, ``-i`` and ``-z``.
* ``date --debug`` shows how the string was read as GNU does: one line for
  each item (``parsed date part``, ``parsed time part``, ...), the starting
  time, the relative items as they are applied, the errors (``unknown
  word``, ``invalid date/time value`` with the fields that differ) and the
  time zone, result and format lines. It differs from GNU in these points:
  ``@-1.5`` is -1.5 (GNU shows -2.5); a second item of a kind that may come
  once (two dates, two times) is not shown, the reading stops there; GNU
  shows such an item with no text. A string that only the old
  ``MMDDhhmm[[CC]YY]`` formats can read gets a line saying so after
  ``parsing failed``. Forms GNU reads in another way (a number of one or two
  digits alone as an hour, a comment in parentheses, a ``T`` apart from the
  date, ``Jan 2021`` as a year) are read as before or rejected, and the
  trace shows what curio did. Month names may be shortened to three letters
  or more, GNU wants the full name or three letters. The zone names are the
  few of the table in ``lib/getdate.c`` and the abbreviations of the zone in
  use.
* ``fmt`` breaks lines with a cost model fitted to GNU's output, not GNU's
  own algorithm. On generated test text 99.8 to 100 percent of the plain
  paragraphs wrap as GNU does (-w 20 to 150, -g, indented text). With
  sentences the share is 75 to 96 percent, 89 percent for ordinary text
  with commas and short sentences and 75 percent for long paragraphs: the
  rules for breaks near sentence ends are only partly known.
* ``watch`` needs a terminal on stdin (as procps does); with ``TERM=dumb`` it
  first clears the screen with blanks and draws the header, as procps does,
  and for any other ``TERM`` it only prints the error. It draws the "in
  0.002s (0)" line, but with ``-e`` it stops at once with ``Exit status N``
  and does not wait for a key under a footer line as procps does.
* ``top`` uses ``-s`` for the sort column number (procps: secure mode) and
  ``-w`` needs a number. The TIME+ column is shown as ``M:SS.hh`` only.
* ``ps -l`` has an ``ADDR`` column four wide and right aligned (procps
  aligns it differently, and its header does not line up with the rows),
  ``ps l`` has other priority numbers, ``ps u`` and ``ps aux`` match the
  procps columns only for ordinary names (``USER`` is cut at eight columns
  with a ``+`` on a terminal, not when the output is piped), ``ps -l w`` and
  ``ps -j w`` show the command name, not the command line. ``ps -f -j`` and
  ``-F -j`` do not add ``PGID`` and ``SID``. ``ps --help`` is curio's help.
  The usage text after an error is curio's own, short. The text of
  the errors for ``-p``, ``-u`` and an unknown ``-o`` field is curio's.
  ``--cols N`` cuts the rows at ``N`` columns, procps in most cases at
  ``2*N``; the header is not cut.
* ``pgrep`` and ``pkill`` have no ``--cgroup``, ``--ns`` and ``--nslist``;
  ``pgrep -w`` is accepted without effect. The usage text that they write
  after an invalid option is curio's own, short (an unknown ``--cgroup``,
  ``--ns`` or ``--nslist`` gets curio's usual message and exit status 1).
  ``pkill`` has no ``-v``; ``pkill -l`` and ``-Q`` are curio's (procps does
  not know them).
* ``pidof -t`` and ``-w`` are accepted without effect (threads and kernel
  threads are not listed); an unknown option gets curio's usual message.
* ``md5sum -b`` is GNU's binary marker, not "brief" as in earlier curio.
* Column widths of ``ls -C -w N`` and ``-x -w N`` at the exact fit follow GNU
  on all widths of a set of generated names, except for names of mixed
  length where one column is a single character wide (see the ``ls`` entry
  of "Phase 3 additions (part 3)").

Phase 3 additions (part 2)
==========================

New applets: ``pstree`` (``-a -A -c -g -G -h -H -l -n -p -s -t -T -u -U -Z``,
PID or USER argument) and ``fuser`` (``-k -i -m -M -n -s -u -v -w -SIGNAL``,
``tcp``/``udp`` names), written from the man pages and checked against
procps/psmisc output. ``dir`` and ``vdir`` are links to ``ls`` (``ls -C -b`` and
``ls -l -b``).

Rewritten or extended, with GNU options and messages:

* process tools: ``killall``, ``uptime``, ``w``, ``pwdx``, ``pmap`` (``-x -X
  -XX -d -q -p -A``), ``vmstat``, ``sysctl``, ``watch``, ``top`` (``-c -S -i
  -E -e -U -w -1 -V``), ``pgrep``/``pkill`` (``-F -r``, ``pgrep -v`` over selectors
  and pattern, ``-g`` is the process group).
* ``ls`` (``-Q -I --hide -B --si -v --sort=version --time --time-style``,
  GNU columns with tabs), ``du`` (``-B -S -t -0 -X --exclude --time
  --files0-from --inodes --apparent-size --si``), ``df`` (``-T -B -m --total
  --output -l -x``).
* ``md5sum`` and the ``sha*sum`` programs (``--tag --quiet --ignore-missing
  --warn --strict -z -t``), ``cksum -a``, ``cut`` (``-s``, ``--complement``,
  ``-z``), ``uniq`` (``-D --group --all-repeated``), ``seq``, ``timeout``,
  ``tail`` (``--pid --retry --follow``), ``od`` (``-a -S --endian``, ``z``),
  ``split`` (``-C -d -x -e -n K/N l/N r/N -t -u --filter --verbose
  --additional-suffix``), ``csplit`` and ``fmt`` (``-w -g -u -s -c -t -p``).

Phase 3 additions (part 3)
==========================

Differences from GNU found by the comparison suite and by the writers of the
manual pages, fixed in the programs below. Items that change an option are
marked [man].

* ``--version`` prints ``NAME (curio) 0.8.15`` with the name of the applet
  (``sed (curio) 0.8.15 (is not GNU sed 9.0)`` for the programs that
  answer autoconf), ``curio --version`` still prints ``curio 0.8.15``. The
  programs with their own ``-V`` or ``-v`` (``top``, ``watch``, ``w``,
  ``pmap``, ``vmstat``, ``pwdx``, ``uptime``, ``sysctl``, ``du``, ``fuser``,
  ``killall``, ``pstree``, ``split``, ``pgrep``, ``pkill``) print the same
  line, on standard output, from one function (``show_version()``). [man]
* ``top`` has the procps rows ``PID USER PR NI VIRT RES %CPU %MEM TIME+ S
  COMMAND``: the process tree in batch mode, the command line (``-c`` toggles
  to the name), memory as ``226.9m`` or ``3.0g`` (``-e k m g t p e``), the
  width from ``-w``, ``$COLUMNS`` or 80 with a ``+`` at a cut command, and bars
  that follow the width. ``-o [+-]FIELD`` sorts by a field (highest first,
  a ``-`` gives lowest first, no tree), ``-O`` lists the field names, ``-S``,
  ``-i`` (hide idle), ``-h`` prints the usage. [man]
* ``ls -l`` shows ``Nov 24 23:58`` for a recent file and ``Jan  1  2020``
  for an old one or one in the future (six months). ``-C`` and ``-x`` with
  ``-w`` need one column more than the text, as GNU does; for names of mixed
  length where the first column is a single character the rule is an
  approximation. [man]
* ``watch`` shows ``Every Ns: COMMAND`` on the left and ``host: HH:MM:SS`` on
  the right of the first line (the command is cut, with an ellipsis in a
  UTF-8 locale). ``-r`` is a flag. [man]
* ``fmt`` chooses the breaks with the squared distance of each line to 93.5
  percent of the width (integer division), a fixed cost per line, half the
  squared difference to the next line (not for the line before the last), an
  extra cost for a last line of one short word and the sentence rules (a
  break after a sentence end or a comma is favoured, a break after the first
  word of a sentence or before its last word is not). ``-g`` alone sets the
  width to the goal plus 10; a goal larger than the width is the error
  ``invalid width: 'N': Value too large for defined data type`` with status
  1.
* ``date -d`` ignores ``next``, ``last``, the ordinals ``first`` to
  ``twelfth`` and weekday words when the string has a day of the month, finds
  a weekday before it adds relative items, and rejects two weekday words.
  ``--debug`` is accepted (see above). [man]
* ``sed --debug`` and ``-l N`` / ``--line-length=N``. [man]
* ``ps --forest`` (and the BSD letter ``f``) draws `` \_ `` lines, ``-H``
  indents by two spaces per level, ``-l`` has the ``F S UID PID PPID C PRI NI
  ADDR SZ WCHAN TTY TIME CMD`` columns (``PRI`` is the priority plus 60),
  ``-lf`` and ``-f`` have the procps layout (``UID`` 8 wide, ``STIME`` as
  ``HH:MM`` or ``MonDD``). [man]
* ``pgrep -t`` with an unknown terminal matches nothing and prints no error
  (``ps -t`` with one is an error, see "Phase 3 additions (part 4)").
  ``pkill`` takes ``-SIGNAL`` (a number or a name in capitals) anywhere on
  the command line, ``--signal SIGNAL``, ``-e`` (``NAME killed (pid N)``),
  ``-c``, ``-q VALUE``, ``-H``, ``-O SECONDS``, ``-A``, ``--env`` and ``-V``;
  ``pgrep`` also takes ``-A``, ``-O``, ``-H``, ``-w``, ``-V`` and ``--env``.
  ``pkill -V`` is the version now (it was "verbose"). [man]
* ``uname -o`` and the last word of ``uname -a`` are ``Linux`` (they were
  ``Toybox``; GNU prints ``GNU/Linux``). [man]
* ``mktemp`` replaces every ``X`` of the last run of ``X`` in the template
  (``tmp.XXXXXXXXXX`` gives ten random characters, not six). [man]
* ``chown OWNER:`` also sets the group, to the login group of OWNER. [man]
* ``logname`` prints the login name (from ``getlogin()``, ``logname: no login
  name`` without one); ``whoami`` prints the effective user. [man]
* ``tail`` accepts ``--quiet``, ``--silent`` and ``--verbose``. [man]

Phase 3 additions (part 4)
==========================

The character type
------------------

Toybox switches to a UTF-8 character type whatever the locale is, so under
``LC_ALL=C`` every program still counted UTF-8 characters, where GNU counts
bytes. curio takes the character type from the locale, the way libc sets it
up from ``LC_ALL``, ``LC_CTYPE`` and ``LANG`` (the first one that is set and
not empty):

* **No locale, ``C`` or ``POSIX``**, or a locale that libc cannot load: plain
  bytes. One byte is one character, ``.`` in a regular expression matches one
  byte, ``wc -m`` equals ``wc -c`` and ``cut -c`` cuts bytes.
* **A UTF-8 locale** (``C.UTF-8``, ``en_US.UTF-8``): UTF-8, as before.
* **Another locale that libc has**, such as ``en_US.ISO-8859-1``: whatever
  libc says, that is ``MB_CUR_MAX`` and ``mbrtowc()``. A single byte locale
  counts bytes, a multibyte one such as ``ja_JP.eucjp`` counts its characters.

``lib/utf8.c`` has the one place that decides. ``locale_init()`` (called from
``toy_singleinit()``) sets ``LC_CTYPE`` and remembers the kind;
``locale_is_utf8()`` and ``locale_is_multibyte()`` answer from that, and
``ctowc()``, ``wctoc()`` and ``ctlen()`` decode, encode and count characters
for the current kind. ``utf8towc()`` and ``wctoutf8()`` stay strict UTF-8
codecs. The programs below use the library calls and never look at the
environment themselves.

* ``wc`` (``-m``, ``-L``), ``cut`` (``-c``, ``-n``, ``-C``), ``expr``
  (``length``, ``substr``, ``index``, ``match`` and ``:``, which return
  characters), ``sed`` (``.`` and bracket expressions through libc regex,
  ``y``, ``\U \L \u \l``), ``fold``, ``expand``, ``paste``, ``watch``,
  ``grep`` (what counts as a binary file), ``ls`` (column widths, ``-q``,
  ``-b``, ``-Q``), ``ps``, ``top``, ``hexedit``, ``echo -e`` and ``find
  -printf`` (``\u``) follow the locale; ``fmt`` measures with libc's
  ``mbtowc()`` and ``wcwidth()``. ``tr`` and ``printf`` (``%c``, ``%.Ns``) work on bytes in every
  locale, as GNU.
* In the C locale a byte above 127 is a character of its own that no libc
  function knows: it has no width in ``wc -L`` and in the columns of ``ls``,
  it is one column in ``fold`` and ``fmt``, and ``ls -q`` shows it as ``?``.
  ``sed l`` prints every byte above 127 in octal in all locales, as GNU. A
  ``\x`` or ``\0`` escape of ``echo -e`` is a byte, in every locale.
* ``ls`` ends the last line also when the names have no width, ``cut -c``
  counts an invalid byte as one character, ``expand`` counts display columns
  and passes invalid bytes through (it stopped with an error at the first
  multibyte character), and ``expr match`` returns characters.
* ``date --debug`` (the ``output format`` line), ``invalid date`` and
  ``extra operand`` of ``date``, and ``watch`` use curly quotes and an
  ellipsis when the locale libc loaded is UTF-8, not when the environment
  names one.
* ``file`` and ``pstree -U`` recognise and draw UTF-8 whatever the locale is.
* The tests in ``tests/`` that need UTF-8 call ``utf8locale``; ``make tests``
  runs under ``LC_ALL=C``.
* Not changed: ``awk``, ``sh`` and ``vi`` (not built by default) still decode
  UTF-8 unconditionally.

Phase 3 additions (part 5)
==========================

Differences from GNU left open by the Phase 3 audit and fixed here.

* Names in diagnostics are quoted by ``quote_name()`` (``lib/utf8.c``) the
  way GNU quotes them. ``perror_msg_raw()`` and ``perror_exit_raw()``, which
  most programs use for a file that cannot be opened (``cat``, ``wc``,
  ``od``, ``cut``, ``cksum``, ``head``, ``tee``, ``xopen()``, ``dirtree``),
  quote only when a shell would need it: ``cat: 'a b': No such file or
  directory``, ``cat: nofile: ...``. ``ls``, ``rm``, ``cp`` and ``mv`` always
  quote (``rm: cannot remove 'x': ...``, ``'a'$'\n''b'`` for a newline,
  ``"a'b"`` for a quote). ``mkdir``, ``mktemp`` and ``date`` quote with the
  locale's quotation marks (``'name'`` in the C locale, curly marks in a
  UTF-8 locale, with C escapes inside). Bytes that the locale cannot print
  and invalid bytes are written as octal, ``'caf'$'\303\251'`` in the C
  locale and ``café`` in a UTF-8 locale. The other programs still print the
  name raw.
* ``ls --quoting-style=WORD`` takes ``literal``, ``escape``, ``c``,
  ``locale``, ``shell``, ``shell-always``, ``shell-escape`` and
  ``shell-escape-always``. ``ls`` orders names with ``strcoll()`` (the
  locale's collation, bytes in the C locale; ``locale_init()`` now sets
  ``LC_COLLATE``), and keeps the two bytes of a valid but unprintable
  character such as U+0085 together.
* ``printf`` converts ``\uHHHH`` and ``\UHHHHHHHH`` (in the format and in
  ``%b``) to the character of the locale, and writes the escape back with
  upper case digits when the locale has no such character; a surrogate or a
  short escape is an error. ``printf %q`` quotes its argument for a shell.
  ``echo -e`` has no ``\u`` escape any more: the text stays as written.
* ``rev`` reverses characters in a multibyte locale and bytes elsewhere, keeps
  NUL bytes and does not add a newline to a last line without one.
* ``wc -w`` in a multibyte locale reads characters and takes U+00A0, U+2007
  and U+202F as separators of words; a directory is counted (as nothing)
  before its error is printed. ``expand`` counts a byte of a single byte
  locale with the width of its character, ``expand -i`` and ``--initial``
  expand only the tabs at the start of a line, ``od -c`` prints the printable
  bytes above 127 of a single byte locale as themselves, and ``tr`` knows
  ``[:print:]`` and ``[:graph:]`` and takes every class from the locale's
  tables for the bytes above 127. ``tr`` with no operand, or with one operand
  when translating, is an error as in GNU. ``paste`` has ``-z``,
  ``--serial``, ``--delimiters``, ``--zero-terminated`` and names the file it
  cannot open.

``ps``, ``pgrep``, ``pkill`` and ``pidof``
------------------------------------------

``ps`` has the formats and the messages of procps ``ps`` where scripts depend
on them:

* ``-F`` is the full format with ``SZ``, ``RSS`` and ``PSR`` after ``C``
  (``-F -l`` is ``F S UID PID PPID C PRI NI ADDR SZ WCHAN RSS PSR STIME TTY
  TIME CMD``). ``-y`` is a modifier of ``-l``: it drops ``F`` and shows ``RSS``
  in the place of ``ADDR``; ``-y`` without ``-l`` and without BSD letters is an
  error. ``-V`` prints the version line, as ``--version``.
* BSD letters next to ``-f``, ``-F`` or ``-j`` (``ps -ef ww``, ``ps -f a``,
  ``ps -F x``) insert ``STAT`` before ``TIME``, and every format of BSD style
  (``ps w``, ``ps -e w``, ``ps u``, ``ps l``, ``ps j``) shows ``TIME`` as
  minutes and seconds (``0:03``, ``62:05``: minutes have no limit), six columns
  wide. ``-l w``, ``-o ... ww`` and ``-ww`` change nothing. The BSD letter
  ``e`` appends the environment of the process to the command (``ps ef``).
  ``-o cputime`` is another name of ``time``.
* ``--cols N``, ``--columns N`` and ``--width N`` cut the rows at ``N``
  columns, as does ``COLUMNS`` when the output is not a terminal (``-w`` and
  the BSD letter ``w`` win over ``COLUMNS``, not over ``--cols``). ``N`` must
  be a number above zero.
* ``-t`` takes ``?`` (the processes without a terminal) and device names
  such as ``/dev/null``; a terminal that does not exist is an error.
* Errors are written as procps does, on standard error, with exit status 1:
  ``error: MESSAGE``, a blank line and two lines of usage (``Usage: ps
  [options]`` and a reference to ``ps --help`` and ps(1)). The messages are
  ``unknown gnu long option``, ``unsupported SysV option`` (an unknown short
  option), ``unsupported option (BSD syntax)`` (an unknown BSD letter),
  ``TTY could not be found``, ``improper format list`` (a blank next to a
  comma, an empty name between commas or a blank at the start of a ``-o``
  list), ``conflicting format options`` (two formats: ``-f u``, ``-l -o``,
  ``u l``), ``can not use output modifiers with user-defined output``
  (``-y -o``), ``modifier -y without format -l makes no sense`` and ``number of
  columns must follow --cols, --width, or --columns``.

``pkill`` rejects ``-v`` as an invalid option (exit status 2); ``pgrep -v``
negates the match as before. ``pgrep`` and ``pkill`` write an unknown short
option as ``NAME: invalid option -- 'X'`` and an unknown long option as
``NAME: unrecognized option '--NAME'``, each followed by a blank line, two
lines of usage and exit status 2; an unknown signal in ``--signal`` (or ``-L``) is
``Unknown signal "NAME".`` with the same usage lines.

``pidof`` lists the PIDs highest first, and the matching of a name follows
procps: a name without a slash matches the command name (``argv[0]``
without its directory) or the name of the executable file; a name with a
slash matches the path of the executable file (the same file counts), an
``argv[0]`` equal to it, or an ``argv[0]`` without a directory equal to its
last component. With ``-x`` a script is also found by its own name, when the
kernel named the process after it (it was started as ``./script`` and not
as ``sh script``). ``-S SEP`` separates the PIDs with ``SEP``, ``-q`` writes
nothing and only sets the exit status, ``-c`` skips processes with another
root directory, and ``-o %PPID`` omits the parent of ``pidof``.

System and module utilities
===========================

``getty``, ``modprobe``, ``syslogd`` and ``klogd`` live in ``toys/other`` and
are enabled in ``defconfig``:

* ``getty`` supports ``--noclear`` and ``--show-issue``, rejects login names
  that start with ``-`` or contain control characters, passes ``--`` before
  the user name to the login program, sets ``0:tty`` ownership (mode ``0620``,
  falling back to ``0:0`` and ``0600``) and calls ``vhangup(2)`` when running
  as root, preserves the current baud rate when the speed operand is ``0``,
  and expands ``/etc/issue`` escapes (``\s``, ``\n``, ``\r``, ``\v``, ``\m``,
  ``\l``, ``\d``, ``\t``, ``\b``, ``\\``).
* ``modprobe`` matches raw alias and ``$MODALIAS`` patterns with ``fnmatch(3)``
  without altering slashes or dots, normalizes hyphens to underscores on module
  names (as does ``rmmod``), reads ``modules.builtin`` and ``softdep``
  (``pre:`` and ``post:``) directives, prints ``insmod`` and ``builtin`` lines
  under ``-D``/``--show-depends`` without loading modules, and supports
  ``-a``/``--all``, ``-b``/``--use-blacklist``, ``-C``, ``-d``,
  ``--first-time``, ``-l``, ``-n``/``--dry-run``, ``-q``/``--quiet``,
  ``-r``/``--remove``, ``-S``/``--set-version``, ``-s``/``--syslog`` and
  ``-v``/``--verbose`` for uncompressed ``.ko`` modules.
* ``syslogd`` evaluates ``syslog.conf`` rules with per-facility priority
  bitmasks (combining multiple rules for the same destination and supporting
  ``-`` path prefixes to omit forced sync, as well as ``-O -`` for standard
  output), reloads configuration on ``SIGHUP`` without leaking descriptors,
  and removes listening sockets on exit.
* ``klogd`` installs a ``sigaction(2)`` stop flag without ``SA_RESTART`` so
  termination signals interrupt its read loop cleanly, opens the ``kernel``
  syslog connection before logging startup, parses ``<N>`` priority prefixes,
  and restores console printk level on shutdown when ``-c`` is active.

Unchanged
=========

``LICENSE``, ``README`` and ``www/`` are Toybox's own and still describe
``toybox``. ``COPYING`` covers curio's changes, also 0BSD.
