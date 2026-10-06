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

* On: ``expr``, ``tr``, ``csplit``, ``stty`` (all in ``toys/pending``).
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
    ``yesterday``, ``tomorrow``, ``noon``, ``+1 month``, ``3 days ago``,
    ``next friday``, ``Jan 2 2020``, ``January 2, 2020 3:04 PM``,
    ``Thu, 02 Jan 2020 03:04:05 +0000``, ``01/02/2020``, ``20200102``, zone
    names and offsets (``lib/getdate.c``). A date that doesn't exist
    (``2021-02-29``) is an error instead of rolling over. The older
    ``MMDDhhmm[[CC]YY]`` forms still work. Added ``-f``/``--file``, ``-R``,
    ``--rfc-3339``, ``--reference``, ``--universal`` and ``%q``.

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
    ``--null-data``, ``--line-length``, and ``-u``, ``-b``, ``--posix`` and
    ``--debug`` accepted without effect.

``head``, ``tail``, ``tac``, ``wc``, ``od``, ``tr``
    ``head -n -N`` and ``-c -N`` (all but the last N), ``-z``; ``tail -q``,
    ``-v``, ``-z``, and ``-n 0`` prints nothing; ``tac -s``, ``-b``, ``-r``;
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

* curio always uses a UTF-8 character type (Toybox's choice), so
  ``wc -m``, ``cut -c``, ``sed`` and ``expr length`` count characters also
  with ``LC_ALL=C``; GNU counts bytes there.
* Toybox resets ``SIGPIPE`` to the default in every applet.
* ``sed --debug`` and ``--posix`` do nothing.
* ``ls -l`` keeps curio's ISO date by default; ``--time-style=locale`` gives
  GNU's ``Jan  1  2020`` form.
* ``fmt`` breaks lines with a cost model fitted to GNU's output, not GNU's
  own algorithm; a few paragraphs wrap differently. ``top`` shows the procps
  summary lines but its process rows keep curio's layout. ``watch`` needs a
  terminal on stdin (as procps does).
* ``md5sum -b`` is GNU's binary marker, not "brief" as in earlier curio.
* Column widths of ``ls -C -w N`` at the exact fit follow GNU on the cases
  that were compared, not necessarily on every width.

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
  -E -e -U -w -1 -V``), ``pgrep``/``pkill`` (``-F -r``, ``-v`` over selectors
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

Unchanged
=========

``LICENSE``, ``README`` and ``www/`` are Toybox's own and still describe
``toybox``. ``COPYING`` covers curio's changes, also 0BSD.
