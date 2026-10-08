/* expr.c - evaluate expression
 *
 * Copyright 2016 Google Inc.
 * Copyright 2013 Daniel Verkamp <daniel@drv.nu>
 *
 * http://pubs.opengroup.org/onlinepubs/9699919799/utilities/expr.html
 *
 * The web standard is incomplete (precedence grouping missing), see:
 * http://permalink.gmane.org/gmane.comp.standards.posix.austin.general/10141
 *
 * eval_expr() uses the recursive "Precedence Climbing" algorithm:
 *
 * Clarke, Keith. "The top-down parsing of expressions." University of London.
 * Queen Mary College. Department of Computer Science and Statistics, 1986.
 *
 * http://www.antlr.org/papers/Clarke-expr-parsing-1986.pdf
 *
 * Nice explanation and Python implementation:
 * http://eli.thegreenplace.net/2012/08/02/parsing-expressions-by-precedence-climbing

USE_EXPR(NEWTOY(expr, 0, TOYFLAG_USR|TOYFLAG_BIN|TOYFLAG_ARGFAIL(2)))

config EXPR
  bool "expr"
  default y
  help
    usage: expr ARG1 OPERATOR ARG2...

    Evaluate expression and print result. For example, "expr 1 + 2" prints "3".

    The supported operators are (grouped from highest to lowest priority):

      ( )    :    * / %    + -    != <= < >= > =    &    |

    Each constant and operator must be a separate command line argument.
    All operators are infix, requiring a value on each side of the operator.
    Operators of the same priority are evaluated left to right. Parentheses
    elevate the priority of expression they contain. The & and | operators
    are logical (not bitwise).

    All operators yield integers, and most operators expect integer arguments.
    Comparisons may alphabetically compare strings, logical operators treat a
    blank string as false and nonblank as true, and the regex operator
    (str : pattern) yields the initial number of matching bytes. (So
    "abc : ab" is 2, but "abc : bc" is 0.) With a \( \) group in the pattern
    the result is the text matched by the first group instead.

    Integers have up to 38 digits (arithmetic does not wrap at 64 bits).

    These prefix forms take the next arguments as operands:

      match STR REGEX    same as STR : REGEX
      substr STR POS LEN LEN characters of STR from position POS (first is 1)
      index STR CHARS    position of the first character of STR found in CHARS
      length STR         number of characters in STR
      + TOKEN            TOKEN as a string even if it is a keyword or operator

    Calling expr from a command shell requires a lot of \( or '*' escaping
    to avoid interpreting shell control characters, vs the shell's "$((1+6/3))".
*/

#define FOR_expr
#include "toys.h"

GLOBALS(
  char **tok;
)

typedef __int128 bigint;

// If s string, otherwise int.
struct value {
  char *s;
  bigint i;
};

// Format a bigint into a new string.
static char *big_str(bigint i)
{
  char buf[48], *s = buf+sizeof(buf)-1;
  unsigned __int128 u = i<0 ? -(unsigned __int128)i : i;

  *s = 0;
  do *--s = '0'+u%10; while ((u /= 10));
  if (i<0) *--s = '-';

  return xstrdup(s);
}

// Get the value as a string.
static char *get_str(struct value *v)
{
  if (v->s) return v->s;
  return big_str(v->i);
}

// Get the value as an integer and return 1, or return 0 if it isn't one.
// An integer is an optional minus sign followed by decimal digits.
static int get_int(struct value *v, bigint *ret)
{
  char *s = v->s;
  bigint n = 0;
  int neg = 0, digits = 0;

  if (!s) {
    *ret = v->i;

    return 1;
  }
  if (*s == '-') neg++, s++;
  for (; isdigit(*s); s++, digits++) {
    if (__builtin_mul_overflow(n, 10, &n) || __builtin_add_overflow(n, *s-'0', &n))
      return 0;
  }
  if (!digits || *s) return 0;
  *ret = neg ? -n : n;

  return 1;
}

// Preserve the invariant that v.s is NULL when the value is an integer.
static void assign_int(struct value *v, bigint i)
{
  v->i = i;
  v->s = 0;
}

// Check if v is 0 or the empty string.
static int is_false(struct value *v)
{
  bigint i;

  return v->s ? (!*v->s || (get_int(v, &i) && !i)) : !v->i;
}

// 'ret' is filled with a string capture or int match position.
// (Results are not freed: the string may still be an operand of a later
// operator, and the program exits right after evaluating the expression.)
static void re(char *target, char *pattern, struct value *ret)
{
  regex_t pat;
  regmatch_t m[2];

  // The empty pattern matches nothing at position 0 (xregcomp would make it
  // a group)
  if (!*pattern) {
    assign_int(ret, 0);
    return;
  }
  xregcomp(&pat, pattern, 0);
  // must match at pos 0
  if (!regexec(&pat, target, 2, m, 0) && !m[0].rm_so) {
    // Return first parenthesized subexpression as string, or length of match
    if (pat.re_nsub>0) {
      if (m[1].rm_so<0) ret->s = "";
      else ret->s = xmprintf("%.*s", (int)(m[1].rm_eo-m[1].rm_so),
        target+m[1].rm_so);
    } else {
      // the length of the match is in characters
      char *matched = xstrndup(target, m[0].rm_eo);

      assign_int(ret, ctlen(matched));
      free(matched);
    }
  } else {
    if (pat.re_nsub>0) ret->s = "";
    else assign_int(ret, 0);
  }
  regfree(&pat);
}

// 4 different signatures of operators.  S = string, I = int, SI = string or
// int.
enum { SI_TO_SI = 1, SI_TO_I, I_TO_I, S_TO_SI };

enum { OR = 1, AND, EQ, NE, GT, GTE, LT, LTE, ADD, SUB, MUL, DIVI, MOD, RE };

// operators grouped by precedence
static struct op_def {
  char *tok;
  char prec, sig, op; // precedence, signature for type coercion, operator ID
} OPS[] = {
  // logical ops, precedence 1 and 2, signature SI_TO_SI
  {"|", 1, SI_TO_SI, OR  },
  {"&", 2, SI_TO_SI, AND },
  // comparison ops, precedence 3, signature SI_TO_I
  {"=", 3, SI_TO_I, EQ }, {"==", 3, SI_TO_I, EQ  }, {"!=", 3, SI_TO_I, NE },
  {">", 3, SI_TO_I, GT }, {">=", 3, SI_TO_I, GTE },
  {"<", 3, SI_TO_I, LT }, {"<=", 3, SI_TO_I, LTE },
  // arithmetic ops, precedence 4 and 5, signature I_TO_I
  {"+", 4, I_TO_I, ADD }, {"-",  4, I_TO_I, SUB },
  {"*", 5, I_TO_I, MUL }, {"/",  5, I_TO_I, DIVI }, {"%", 5, I_TO_I, MOD },
  // regex match, precedence 6, signature S_TO_SI
  {":", 6, S_TO_SI, RE },
  {NULL, 0, 0, 0}, // sentinel
};

static void eval_op(struct op_def *o, struct value *ret, struct value *rhs)
{
  bigint cmp, a, b, x = 0; // x = a OP b for ints.
  char *s, *t; // string operands

  switch (o->sig) {

  case SI_TO_SI:
    switch (o->op) {
    case OR:
      if (is_false(ret)) *ret = *rhs;
      if (is_false(ret)) assign_int(ret, 0);
      break;
    case AND: if (is_false(ret) || is_false(rhs)) assign_int(ret, 0); break;
    }
    break;

  case SI_TO_I:
    if (get_int(ret, &a) && get_int(rhs, &b)) { // both are ints
      cmp = (a > b) - (a < b);
    } else { // otherwise compare both as strings
      cmp = strcoll(s = get_str(ret), t = get_str(rhs));
      if (ret->s != s) free(s);
      if (rhs->s != t) free(t);
    }
    switch (o->op) {
    case EQ:  x = cmp == 0; break;
    case NE:  x = cmp != 0; break;
    case GT:  x = cmp >  0; break;
    case GTE: x = cmp >= 0; break;
    case LT:  x = cmp <  0; break;
    case LTE: x = cmp <= 0; break;
    }
    assign_int(ret, x);
    break;

  case I_TO_I:
    if (!get_int(ret, &a) || !get_int(rhs, &b))
      error_exit("non-integer argument");
    switch (o->op) {
    case ADD: if (__builtin_add_overflow(a, b, &x)) goto overflow; break;
    case SUB: if (__builtin_sub_overflow(a, b, &x)) goto overflow; break;
    case MUL: if (__builtin_mul_overflow(a, b, &x)) goto overflow; break;
    case DIVI: if (b == 0) error_exit("division by zero"); x = a / b; break;
    case MOD:  if (b == 0) error_exit("division by zero"); x = a % b; break;
    }
    assign_int(ret, x);
    break;

  case S_TO_SI: // op == RE
    s = get_str(ret);
    cmp = ret->s!=s; // ret overwritten by re so check now
    re(s, t = get_str(rhs), ret);
    if (cmp) free(s);
    if (rhs->s!=t) free(t);
    break;
  }

  return;

overflow:
  error_exit("integer overflow");
}

// Byte offset of the pos'th (0 based) character of s, or strlen(s)
static size_t char_offset(char *s, long long pos)
{
  size_t off = 0;
  unsigned wc;
  int len;

  while (pos-- > 0 && s[off]) off += (len = ctowc(&wc, s+off, 4))>0 ? len : 1;

  return off;
}

static void eval_expr_prec(struct value *ret, int min_prec);

// Prefix operators: match substr index length. Returns 0 if tok isn't one.
static int prefix_op(struct value *ret)
{
  struct {
    char *name;
    int args;
  } *p, ops[] = {{"match", 2}, {"substr", 3}, {"index", 2}, {"length", 1}, {}};
  char *tok = *TT.tok, *arg[3];
  int i;

  for (p = ops; p->name; p++) if (!strcmp(tok, p->name)) break;
  if (!p->name) return 0;

  TT.tok++;
  for (i = 0; i<p->args; i++) {
    struct value v;

    if (!*TT.tok) error_exit("syntax error: missing argument after '%s'",
      TT.tok[-1]);
    eval_expr_prec(&v, 7);
    arg[i] = get_str(&v);
  }

  if (p->args==1) {
    assign_int(ret, ctlen(arg[0]));
  }
  else if (!strcmp(p->name, "match")) {
    ret->s = 0;
    re(arg[0], arg[1], ret);
  } else if (!strcmp(p->name, "index")) {
    char *s;
    unsigned wc, cc;
    int len, clen, pos = 1;

    assign_int(ret, 0);
    for (s = arg[0]; *s; s += len, pos++) {
      char *c;

      if ((len = ctowc(&wc, s, 4))<1) len = 1, wc = *s;
      for (c = arg[1]; *c; c += clen) {
        if ((clen = ctowc(&cc, c, 4))<1) clen = 1, cc = *c;
        if (cc==wc) {
          assign_int(ret, pos);
          return 1;
        }
      }
    }
  } else {
    bigint pos, len;
    size_t start, end;

    if (!get_int(&(struct value){arg[1], 0}, &pos)
      || !get_int(&(struct value){arg[2], 0}, &len))
        error_exit("non-integer argument");
    if (pos<1 || len<1) ret->s = "";
    else {
      start = char_offset(arg[0], pos-1);
      end = start+char_offset(arg[0]+start, len>0x7fffffff ? 0x7fffffff : len);
      ret->s = xmprintf("%.*s", (int)(end-start), arg[0]+start);
    }
  }

  return 1;
}

// Recurive "Precedence Climbing" evaluation of compound expression, setting ret
static void eval_expr_prec(struct value *ret, int min_prec)
{
  struct value rhs;

  if (!*TT.tok) error_exit("syntax error: missing argument after '%s'",
    TT.tok[-1]);

  // Everything is infix, so set ret to first value, handling parentheses
  if (!strcmp(*TT.tok, "(")) {
    TT.tok++;
    if (*TT.tok && !strcmp(*TT.tok, ")")) error_exit("syntax error: unexpected ')'");
    eval_expr_prec(ret, 1);        // We're inside ( ), so min_prec = 1
    if (!*TT.tok || strcmp(*TT.tok, ")"))
      error_exit("syntax error: expecting ')' after '%s'", TT.tok[-1]);
    TT.tok++;
  } else if (!strcmp(*TT.tok, "+")) {
    // "+ TOKEN" quotes TOKEN as a string
    if (!*++TT.tok) error_exit("syntax error: missing argument after '+'");
    ret->s = *TT.tok++;
  } else if (!prefix_op(ret)) {
    ret->s = *TT.tok;  // simple literal, all values start as strings
    TT.tok++;
  }

  // Evaluate RHS and apply operator until precedence is too low.
  while (*TT.tok) {
    struct op_def *o = OPS;

    while (o->tok) { // Look up operator
      if (!strcmp(*TT.tok, o->tok)) break;
      o++;
    }
    if (!o->tok) break; // Not an operator (extra input will fail later)
    if (o->prec < min_prec) break; // Precedence too low, pop a stack frame
    TT.tok++;

    eval_expr_prec(&rhs, o->prec + 1); // Evaluate RHS, with higher min precedence
    eval_op(o, ret, &rhs); // Apply operator, setting 'ret'
  }
}

void expr_main(void)
{
  struct value ret = {0};

  TT.tok = toys.optargs; // initialize global token
  if (*TT.tok && !strcmp(*TT.tok, "--")) TT.tok++;
  if (!*TT.tok) error_exit("missing operand\nTry 'expr --help' for more information.");
  eval_expr_prec(&ret, 1);
  if (*TT.tok) error_exit("syntax error: unexpected argument '%s'", *TT.tok);

  if (ret.s) printf("%s\n", ret.s);
  else {
    char *s = big_str(ret.i);

    printf("%s\n", s);
    free(s);
  }

  toys.exitval = is_false(&ret);
}
