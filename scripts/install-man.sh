#!/bin/sh
# SPDX-License-Identifier: 0BSD
#
# Install the manual pages of curio.
#
# usage: scripts/install-man.sh DESTDIR [MANDIR]
#
# The pages of section 1 go to $DESTDIR$MANDIR/man1 and those of section 8 to
# $DESTDIR$MANDIR/man8. MANDIR defaults to /usr/share/man. The page files are
# man/NAME.SECTION in the source tree. Set MAN_GZIP=1 to install them
# compressed (NAME.SECTION.gz).
#
# The script does not make the index of the pages (mandoc.db or whatis); run
# makewhatis (mandoc) or mandb (man-db) on the directory afterwards if needed.

set -e

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  echo "usage: $0 DESTDIR [MANDIR]" >&2
  exit 1
fi

DESTDIR=$1
MANDIR=${2:-/usr/share/man}
SRC=$(cd "$(dirname "$0")/.." && pwd)/man

[ -d "$SRC" ] || { echo "$0: no directory $SRC" >&2; exit 1; }

for sec in 1 8; do
  dir=$DESTDIR$MANDIR/man$sec
  made=
  for f in "$SRC"/*."$sec"; do
    [ -f "$f" ] || continue
    [ -n "$made" ] || { mkdir -p "$dir"; made=1; }
    name=${f##*/}
    if [ -n "$MAN_GZIP" ]; then
      gzip -9n < "$f" > "$dir/$name.gz"
      chmod 644 "$dir/$name.gz"
    else
      cp "$f" "$dir/$name"
      chmod 644 "$dir/$name"
    fi
  done
done
