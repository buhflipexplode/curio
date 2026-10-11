#!/bin/sh

# This has to be a separate file from scripts/make.sh so it can be called
# before menuconfig. (It's called again from scripts/make.sh just to be sure.)

. scripts/portability.sh

mkdir -p "$GENDIR"

genconfig()
{
  # Convert compiler builtin #defines to config symbols
  DEFINES="$($CROSS_COMPILE$CC $CFLAGS -E -dM - </dev/null)"

  for i in ANDROID FDPIC
  do
    X=n
    case "$DEFINES" in *"#define __${i}__ "*) X=y ;; esac

    printf 'config IS_%s\n\tbool\n\tdefault %s\n\n' "$i" "$X" || return 1
  done

  # Reverse sort puts posix first, examples last.
  for j in $(ls toys/*/README | sort -s -r)
  do
    DIR="$(dirname "$j")"

    [ $(ls "$DIR" | wc -l) -lt 2 ] && continue

    echo "menu \"$(head -n 1 $j)\""
    echo

    # extract config stanzas from each source file, in alphabetical order
    for i in $(ls -1 $DIR/*.c)
    do
      # Grab the config block for Config.in
      echo "# $i"
      $SED -n '/^\*\//q;/^config [A-Z]/,$p' $i || return 1
      echo
    done

    echo endmenu || return 1
  done
}

genconfig > "$GENDIR"/Config.in || { rm "$GENDIR"/Config.in; exit 1; }

# Find names of commands that can be built standalone in these C files
toys()
{
  grep 'TOY(.*)' "$@" | grep -v TOYFLAG_NOFORK | grep -v "0))" | \
    $SED -En 's/([^:]*):.*(OLD|NEW)TOY\( *([a-zA-Z][^,]*) *,.*/\1:\3/p'
}

WORKING= PENDING= EXAMPLE=
toys toys/*/*.c | (
while IFS=":" read FILE NAME
do
  printf 'test_%s:\n\tscripts/test.sh %s\n\n' "$NAME" "$NAME"
  [ "$NAME" = help ] && continue
  [ "$NAME" = install ] && continue
  [ "$NAME" = man ] && continue
  [ "$NAME" = sh ] && FILE="toys/*/*.c"
  printf '%s: %s *.[ch] lib/*.[ch]\n\tscripts/single.sh %s\n\n' "$NAME" "$FILE" "$NAME"
  case "$FILE" in
  *example*) EXAMPLE="$EXAMPLE $NAME" ;;
  *pending*) PENDING="$PENDING $NAME" ;;
  *) WORKING="$WORKING $NAME" ;;
  esac
done &&
printf 'clean::\n\t@rm -f %s %s\n' "$WORKING" "$PENDING" &&
printf 'list:\n\t@echo %s\n' "$(echo $WORKING | tr ' ' '\n' | sort | xargs)" &&
printf 'list_example:\n\t@echo %s\n' "$(echo $EXAMPLE | tr ' ' '\n' | sort | xargs)" &&
printf 'list_pending:\n\t@echo %s\n' "$(echo $PENDING | tr ' ' '\n' | sort | xargs)" &&
printf '.PHONY: %s %s\n' "$WORKING" "$PENDING" | $SED 's/ \([^ ]\)/ test_\1/g'
) > .singlemake

brun kconfig -h > "$GENDIR"/help.h || exit 1

if [ $# -eq 1 ]
then
  # when $KCONFIG_ALLCONFIG and $KCONFIG_CONFIG are the same, redirect would zap
  if [ "$KCONFIG_ALLCONFIG" -ef "$KCONFIG_CONFIG" ]
  then
    X=$(mktemp) &&
    mv "$KCONFIG_ALLCONFIG" $X &&
    export KCONFIG_ALLCONFIG=$X &&
    trap "rm -f $X" EXIT || exit 1
  fi
  brun kconfig "$1" > "${KCONFIG_CONFIG:-.config}"
fi
