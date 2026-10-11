#!/bin/sh

# build each command as a standalone executable

. scripts/portability.sh

NOBUILD=1 scripts/make.sh > /dev/null &&
${HOSTCC:-cc} -I . scripts/install.c -o "$UNSTRIPPED"/instlist &&
export PREFIX=${PREFIX:-change/} &&
mkdir -p "$PREFIX" || exit 1

# Build all the commands standalone
for i in $("$UNSTRIPPED"/instlist)
do
  printf ' %s' "$i" &&
  scripts/single.sh $i >"$PREFIX/${i}.bad" 2>&1 &&
    rm "$PREFIX/${i}.bad" || printf '*'
done
echo
