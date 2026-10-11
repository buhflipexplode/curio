# Simple test harness infrastructure
#
# Copyright 2005 by Rob Landley

# This file defines three main functions: "testing", "testcmd", and "txpect".

# The following environment variables enable optional behavior in "testing":
#    DEBUG - Show every command run by test script.
#    VERBOSE - "all"    continue after failed test
#              "fail"   show diff and stop at first failed test
#              "nopass" don't show successful tests
#              "quiet"  don't show diff -u for failures
#              "spam"   show passing test command lines
#
# The "testcmd" function takes five arguments:
#	$1) Description to display when running command
#	$2) Command line arguments to command
#	$3) Expected result (on stdout)
#	$4) Data written to file "input"
#	$5) Data written to stdin
#
# The "testing" function is like testcmd but takes a complete command line
# (I.E. you have to include the command name.) The variable $C is an absolute
# path to the command being tested, which can bypass shell builtins.
#
# The exit value of testcmd is the exit value of the command it ran.
#
# The environment variable "FAILCOUNT" contains a cumulative total of the
# number of failed tests.
#
# The environment variable "SKIP" says how many upcoming tests to skip,
# defaulting to 0 and counting down when set to a higher number.
#
# Function "optional" enables/disables tests based on configuration options.

export FAILCOUNT=0 SKIP=0
: ${SHOWPASS:=PASS} ${SHOWFAIL:=FAIL} ${SHOWSKIP:=SKIP}
if tty -s <&1
then
  SHOWPASS="$(printf '\033[1;32m%s\033[0m' "$SHOWPASS")"
  SHOWFAIL="$(printf '\033[1;31m%s\033[0m' "$SHOWFAIL")"
  SHOWSKIP="$(printf '\033[1;33m%s\033[0m' "$SHOWSKIP")"
fi

if [ "$(printf '%b' '\x41' 2>/dev/null)" = A ]
then
  echone() { printf '%b' "$1"; }
else
  echone() { env printf '%b' "$1"; }
fi

# Helper functions

# Check if VERBOSE= contains a given string. (This allows combining.)
verbose_has()
{
  case "$VERBOSE" in
    *"$1"*) return 0 ;;
    *) return 1 ;;
  esac
}

wrong_args()
{
  if [ $# -ne 5 ]
  then
    printf "%s\n" "Test '$1' has $# arguments" >&2
    _i=1
    for _arg in "$@"
    do
      printf "%d:'%s'\n" "$_i" "$_arg" >&2
      _i=$((_i + 1))
    done
    exit 1
  fi
}

# Announce success
do_pass()
{
  verbose_has nopass || printf "%s\n" "$SHOWPASS: $NAME"
}

# Announce failure and handle fallout for txpect
do_fail()
{
  FAILCOUNT=$((FAILCOUNT + 1))
  printf "%s\n" "$SHOWFAIL: $NAME"
  if [ -n "$CASE" ]
  then
    echo "Expected '$CASE'"
    echo "Got '$A'"
  fi
  ! verbose_has all && exit 1
}

# Functions test files call directly

# Set SKIP high if option not enabled in $OPTIONFLAGS (unless OPTIONFLAGS blank)
optional()
{
  case "$OPTIONFLAGS" in
    "") SKIP=0 ;;
    *":$1:"*) SKIP=0 ;;
    *) SKIP=99999 ;;
  esac
}

# Evalute command line and skip next test when false
skipnot()
{
  if verbose_has spam
  then
    echo "$@"
    eval "$@"
  else
    eval "$@" >/dev/null 2>&1
  fi
  [ $? -eq 0 ] || { SKIP=$((SKIP + 1)); return 1; }
}

# Skip this test (rest of command line) when not running toybox.
toyonly()
{
  [ -z "$TEST_HOST" ] && IS_TOYBOX=toybox
  : ${IS_TOYBOX:=$("$C" --version 2>/dev/null | grep -oE 'toybox|curio')} \
    ${IS_TOYBOX:="$(basename "$(readlink -f "$C")")"}
  # Ideally we'd just check for "toybox", but toybox sed lies to make autoconf
  # happy, so we have at least two things to check for.
  case "$IS_TOYBOX" in
    toybox*|curio*) ;;
    This\ is\ not\ GNU*) ;;
    *) [ "$SKIP" -eq 0 ] && SKIP=$((SKIP + 1)) ;;
  esac

  "$@"
}

# Takes five arguments: "name" "command" "result" "infile" "stdin"
testing()
{
  wrong_args "$@"

  [ -z "$1" ] && NAME="$2" || NAME="$1"
  [ "${NAME#$CMDNAME }" = "$NAME" ] && NAME="$CMDNAME $1"

  [ -n "$DEBUG" ] && set -x

  if [ "$SKIP" -gt 0 ]
  then
    verbose_has quiet || printf "%s\n" "$SHOWSKIP: $NAME"
    SKIP=$((SKIP - 1))

    return 0
  fi

  echone "$3" > "$TESTDIR"/expected
  [ -n "$4" ] && echone "$4" > input || rm -f input
  echone "$5" | ${EVAL:-eval} " $2" > "$TESTDIR"/actual
  RETVAL=$?

  # Catch segfaults
  [ $RETVAL -gt 128 ] &&
    echo "exited with signal (or returned $RETVAL)" >> actual
  DIFF="$(cd "$TESTDIR"; diff -au${NOSPACE:+w} expected actual 2>&1)"
  [ -z "$DIFF" ] && do_pass || VERBOSE=all do_fail
  if ! verbose_has quiet && { [ -n "$DIFF" ] || verbose_has spam; }
  then
    [ -n "$4" ] && printf "%s\n" "printf '%b' \"$4\" > input"
    [ -n "$5" ] && printf "%s" "printf '%b' '$5' |"
    printf "%s '%s'\n" "${EVAL:-eval}" "$2"
    [ -n "$DIFF" ] && printf "%s\n" "$DIFF"
  fi

  [ -n "$DIFF" ] && ! verbose_has all && exit 1
  rm -f input ../expected ../actual

  [ -n "$DEBUG" ] && set +x

  return 0
}

# Wrapper for "testing", adds command name being tested to start of command line
testcmd()
{
  wrong_args "$@"

  testing "${1:-$CMDNAME $2}" "\"$C\" $2" "$3" "$4" "$5"
}

utf8locale()
{
  for _loc in $LC_ALL C.UTF-8 en_US.UTF-8
  do
    [ "$(LC_ALL=$_loc locale charmap 2>/dev/null)" = UTF-8 ] && LC_ALL=$_loc && break
  done
  unset _loc
}

# Simple implementation of "expect" written in shell.

# txpect NAME COMMAND [I/O/E/X/R[OE]string]...
# Run COMMAND and interact with it:
# I send string to input
# OE read exactly this string from stdout or stderr (bare = read+discard line)
#    note: non-bare does not read \n unless you include it
# R prefix means O or E is regex match (read line, must contain substring)
# X close stdin/stdout/stderr and match return code (blank means nonzero)
txpect()
{
  # Run command with redirection through fifos on fds 7, 8, 9
  NAME="$CMDNAME $1"
  CASE=
  VERBOSITY=
  _nl="
"

  if [ $# -lt 2 ] || ! mkfifo "in-$$" "out-$$" "err-$$"
  then
    do_fail
    return
  fi
  eval " $2" <"in-$$" >"out-$$" 2>"err-$$" &
  PID=$!
  shift 2
  exec 7>"in-$$" 8<"out-$$" 9<"err-$$" && rm -f "in-$$" "out-$$" "err-$$"

  [ $? -ne 0 ] && { do_fail; return; }

  while [ $# -gt 0 ] && [ -n "$PID" ]
  do
    VERBOSITY="$VERBOSITY$_nl$1"
    LEN=$((${#1} - 1))
    CASE="$1"
    A=
    B=

    verbose_has spam && echo "txpect $CASE"
    case "$1" in
      I*)
        printf '%s' "${1#?}" >&7 || { do_fail; break; }
        ;;
      R[OE]*|[OE]*)
        case "$1" in
          R*)
            LEN=0
            _rest="${1#?}"
            ;;
          *)
            _rest="$1"
            ;;
        esac
        case "$_rest" in
          E*) O=9 ;;
          *) O=8 ;;
        esac
        if [ "$LEN" -eq 0 ]
        then
          IFS= read -r A <&"$O"
          X=$?
        else
          A="$(dd bs=1 count="$LEN" 2>/dev/null <&"$O")"
          X=$?
        fi
        verbose_has spam && echo "txgot $X '$A'"
        VERBOSITY="$VERBOSITY$_nl$A"
        if [ "$LEN" -eq 0 ]
        then
          if [ -z "$A" ] || [ "$X" -ne 0 ]
          then
            do_fail
            break
          fi
          case "$1" in
            R*)
              _pat="${1#??}"
              if [ -n "$_pat" ] && ! printf '%s\n' "$A" | grep -q "$_pat"
              then
                do_fail
                break
              fi
              ;;
          esac
        else
          if [ "$A" != "${1#?}" ]
          then
            do_fail
            break
          fi
        fi
        ;;
      X*)
        exec 7>&-
        wait "$PID"
        A=$?
        exec 8<&- 9<&-
        if [ "$LEN" -eq 0 ]
        then
          [ "$A" -eq 0 ] && { do_fail; break; }
        else
          [ "$A" != "${1#?}" ] && { do_fail; break; }
        fi
        do_pass
        return
        ;;
      *)
        do_fail
        break
        ;;
    esac
    shift
  done
  exec 7>&- 8<&- 9<&- 2>/dev/null

  if [ $# -eq 0 ]
  then
    do_pass
  else
    ! verbose_has quiet && printf '%s\n' "$VERBOSITY" >&2
    do_fail
  fi
}
