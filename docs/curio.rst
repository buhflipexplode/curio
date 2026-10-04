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

Unchanged
=========

``LICENSE``, ``README`` and ``www/`` are Toybox's own and still describe
``toybox``. ``COPYING`` covers curio's changes, also 0BSD.
