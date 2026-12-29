// script.c - compiler and virtual machine of the Script object. See script.h.
#include "script.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SYMS   160
#define MAX_FUNCS  32
#define MAX_PARAMS 8
#define MAX_CONSTS 512
#define MAX_TEXT   2048          // print() texts and slot descriptions
#define MAX_NEST   28            // blocks and brackets inside each other (a pair of brackets counts twice)
#define STACK      512           // cells for locals and calculation
#define MAX_CALLS  16
#define NAME_LEN   24

typedef union { float f; int32_t i; } cell_t;
typedef enum { T_VOID, T_BOOL, T_INT, T_FLOAT, T_TIMER } ty_t;
static const char *const TY[] = { "void", "bool", "int", "float", "timer" };

// name, effect on the stack depth
#define OPS(X) \
  X(CONST,1) X(PUSH,1) X(LDG,1) X(STG,-1) X(LDL,1) X(STL,-1) X(LDX,0) X(STX,-2) X(DUP,1) X(POP,-1) \
  X(I2F,0) X(F2I,0) X(I2B,0) X(F2B,0) X(I2F2,0) \
  X(ADDI,-1) X(SUBI,-1) X(MULI,-1) X(DIVI,-1) X(MODI,-1) X(NEGI,0) \
  X(ADDF,-1) X(SUBF,-1) X(MULF,-1) X(DIVF,-1) X(MODF,-1) X(NEGF,0) \
  X(LTI,-1) X(LEI,-1) X(EQI,-1) X(LTF,-1) X(LEF,-1) X(EQF,-1) X(NOT,0) X(SWAP,0) \
  X(JMP,0) X(JZ,-1) X(JNZ,-1) X(CALL,0) X(RET,0) X(RETV,-1) X(FN,0) \
  X(PRS,0) X(PRI,-1) X(PRF,-1) X(PRB,-1) X(PRN,0) X(END,0)
#define X(n,e) O_##n,
typedef enum { OPS(X) O_COUNT } op_t;
#undef X
#define X(n,e) e,
static const int8_t EFFECT[] = { OPS(X) };
#undef X
#define INS(op, arg) ((uint32_t)(op) | (uint32_t)(arg) << 8)

// Built-in functions. args: f float, i int, n either (all int -> int result), b bool, t timer variable, h retain int variable
typedef enum { F_ABS, F_MIN, F_MAX, F_CLAMP, F_SCALE, F_SQRT, F_POW, F_EXP, F_LN, F_LOG10, F_SIN, F_COS, F_TAN, F_ATAN2,
  F_FLOOR, F_CEIL, F_ROUND, F_ONDELAY, F_OFFDELAY, F_PULSE, F_EVERY, F_RISING, F_FALLING, F_ELAPSED, F_RESET, F_UPTIME, F_CHANGED, F_CHANGEDBY,
  F_DEWPOINT, F_WETBULB, F_ENTHALPY, F_MEDIAN, F_PID, F_HYSTERESIS, F_MINONOFF, F_RAMP, F_PWM, F_SMOOTH, F_STALE, F_RUNHOURS } fn_t;
static const struct { const char *name, *args; char ret; } FN[] = {
  {"abs","n",'n'}, {"min","nn",'n'}, {"max","nn",'n'}, {"clamp","nnn",'n'}, {"scale","fffff",'f'}, {"sqrt","f",'f'}, {"pow","ff",'f'},
  {"exp","f",'f'}, {"ln","f",'f'}, {"log10","f",'f'}, {"sin","f",'f'}, {"cos","f",'f'}, {"tan","f",'f'}, {"atan2","ff",'f'},
  {"floor","f",'f'}, {"ceil","f",'f'}, {"round","f",'f'},
  {"on_delay","tbf",'b'}, {"off_delay","tbf",'b'}, {"pulse","tbf",'b'}, {"every","tf",'b'}, {"rising","tb",'b'}, {"falling","tb",'b'},
  {"elapsed","t",'f'}, {"reset","t",'v'}, {"uptime","",'i'},
  {"changed","n",'b'}, {"changed by","nnn",'b'},          // the second is changed(x, amount); its name cannot be typed
  {"dewpoint","ff",'f'}, {"wetbulb","ff",'f'}, {"enthalpy","ff",'f'}, {"median","nnn",'n'},
  {"pid","tfffff",'f'}, {"hysteresis","tfff",'b'}, {"min_on_off","tbff",'b'}, {"ramp","tff",'f'}, {"pwm","tff",'b'},
  {"smooth","tff",'f'}, {"stale","tff",'b'}, {"run_hours","hb",'f'},
};
#define TIMER_CELLS 4
#define NFN ((int)(sizeof FN / sizeof FN[0]))

typedef struct { char name[NAME_LEN]; uint8_t type; bool retain; uint16_t addr, len; } var_t;
typedef struct { int pc; uint16_t nargs, nlocals, depth; } func_t;

struct script_prog {
  slot_def_t slots[MAX_SLOTS];
  char       names[MAX_SLOTS][NAME_LEN];
  uint16_t   doc[MAX_SLOTS];     // offset in text, 0 = none
  uint8_t    ty[MAX_SLOTS];
  int        nslots, nvars, ncells, ncode, nconsts, nfuncs, init_pc, start, change, loop;   // start, change, loop: function index, -1 = none
  int        init_depth;
  var_t     *vars;               // slots first (vars[i] is slot i, "fault" excluded), then variables
  uint32_t  *code;
  uint16_t  *line;               // source line of each instruction
  cell_t    *consts;
  func_t    *funcs;
  char      *text;
};

// ---------------------------------------------------------------- compiler
typedef enum { K_EOF, K_NAME, K_INT, K_FLOAT, K_TEXT, K_OP } tk_t;
typedef enum { S_IN, S_CONFIG, S_OUT, S_VAR, S_CONST, S_LOCAL, S_FUNC } kind_t;
typedef struct { char name[NAME_LEN]; uint8_t kind, type; bool retain; uint16_t addr, len, depth, doc; cell_t val; } sym_t;
typedef struct { const char *at; int line, col; } pos_t;

typedef struct {
  const char *src, *p; int line; const char *bol;
  tk_t k; char s[NAME_LEN]; char op[3]; cell_t num; pos_t tok; int text_at, text_len;
  script_err_t *err; bool bad;
  sym_t syms[MAX_SYMS]; int nsyms;
  struct { uint8_t n, type[MAX_PARAMS]; bool done; } sig[MAX_FUNCS];
  func_t funcs[MAX_FUNCS]; int nfuncs;
  uint32_t code[SCRIPT_MAX_CODE]; uint16_t lines[SCRIPT_MAX_CODE]; int ncode;
  cell_t consts[MAX_CONSTS]; int nconsts;
  char text[MAX_TEXT]; int ntext;
  int ncells, nlocals, maxlocals, scope, depth, maxdepth, nest;
  int fn, ret;                             // function being compiled, its type
  int brk, cont; bool in_loop, in_switch;  // chains of jumps to patch, -1 = none
} cc_t;

static void fail_at(cc_t *c, pos_t at, const char *fmt, const char *a, const char *b) {
  if (c->bad) return;                      // the first mistake is the useful one
  c->bad = true;
  if (c->err) { c->err->line = at.line; c->err->col = at.col; snprintf(c->err->msg, sizeof c->err->msg, fmt, a ? a : "", b ? b : ""); }
  c->k = K_EOF;
}
static void fail(cc_t *c, const char *fmt, const char *a, const char *b) { fail_at(c, c->tok, fmt, a, b); }

static int put_text(cc_t *c, char ch) {
  if (c->ntext >= MAX_TEXT) { fail(c, "too much text in the script", 0, 0); return 0; }
  c->text[c->ntext] = ch; return c->ntext++;
}
static void next(cc_t *c) {
  if (c->bad) { c->k = K_EOF; return; }
  for (;;) {                               // space and comments
    if (*c->p == '\n') { c->line++; c->bol = ++c->p; }
    else if (isspace((unsigned char)*c->p)) c->p++;
    else if (c->p[0] == '/' && c->p[1] == '/') while (*c->p && *c->p != '\n') c->p++;
    else if (c->p[0] == '/' && c->p[1] == '*') {
      c->tok = (pos_t){ c->p, c->line, (int)(c->p - c->bol) + 1 };
      for (c->p += 2; *c->p && !(c->p[0] == '*' && c->p[1] == '/'); c->p++) if (*c->p == '\n') { c->line++; c->bol = c->p + 1; }
      if (!*c->p) { fail(c, "this comment is not closed with */", 0, 0); return; }
      c->p += 2;
    } else break;
  }
  const char *p = c->p;
  c->tok = (pos_t){ p, c->line, (int)(p - c->bol) + 1 };
  c->s[0] = c->op[0] = 0;
  if (!*p) { c->k = K_EOF; return; }
  if (isalpha((unsigned char)*p) || *p == '_') {
    size_t n = 0; while (isalnum((unsigned char)p[n]) || p[n] == '_') n++;
    if (n >= NAME_LEN) { fail(c, "names can have 23 characters at most", 0, 0); return; }
    memcpy(c->s, p, n); c->s[n] = 0; c->p = p + n; c->k = K_NAME; return;
  }
  if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
    const char *q = p; bool fl = false;
    while (isdigit((unsigned char)*q)) q++;
    if (*q == '.') { fl = true; q++; while (isdigit((unsigned char)*q)) q++; }
    if ((*q == 'e' || *q == 'E') && (isdigit((unsigned char)q[1]) || ((q[1] == '-' || q[1] == '+') && isdigit((unsigned char)q[2])))) { fl = true; q += 2; while (isdigit((unsigned char)*q)) q++; }
    double v = strtod(p, NULL);
    if (*q == 'f' && fl) q++;
    if (isalnum((unsigned char)*q) || *q == '_') { fail(c, "this is not a number", 0, 0); return; }
    if (v > (fl ? 3.4e38 : 2147483647.0)) { fail(c, "this number is too large", 0, 0); return; }
    if (fl) c->num.f = (float)v; else c->num.i = (int32_t)v;
    c->k = fl ? K_FLOAT : K_INT; c->p = q; return;
  }
  if (*p == '"') {
    c->k = K_TEXT; c->text_at = c->ntext;
    for (p++; *p && *p != '"' && *p != '\n'; p++) put_text(c, *p == '\\' && (p[1] == '"' || p[1] == '\\') ? *++p : *p);
    if (*p != '"') { fail(c, "this text is not closed with \"", 0, 0); return; }
    put_text(c, 0); c->p = p + 1; return;
  }
  static const char *const TWO[] = { "==","!=","<=",">=","&&","||","+=","-=","*=","/=","++","--" };
  for (size_t i = 0; i < sizeof TWO / sizeof TWO[0]; i++) if (p[0] == TWO[i][0] && p[1] == TWO[i][1]) { strcpy(c->op, TWO[i]); c->k = K_OP; c->p = p + 2; return; }
  if (!strchr("+-*/%<>=!?:;,(){}[]", *p)) { char bad[2] = { (unsigned char)*p < 127 ? *p : '?', 0 }; fail(c, "'%s' does not belong here", bad, 0); return; }
  c->op[0] = *p; c->op[1] = 0; c->k = K_OP; c->p = p + 1;
}
static bool is(cc_t *c, const char *op) { return c->k == K_OP && !strcmp(c->op, op); }
static bool word(cc_t *c, const char *w) { return c->k == K_NAME && !strcmp(c->s, w); }
static bool take(cc_t *c, const char *op) { if (!is(c, op)) return false; next(c); return true; }
static const char *seen(cc_t *c) { return c->k == K_NAME ? c->s : c->k == K_OP ? c->op : c->k == K_TEXT ? "text" : c->k == K_EOF ? "the end" : "a number"; }
static void need(cc_t *c, const char *op) { if (!take(c, op)) fail(c, "expected '%s' before %s", op, seen(c)); }

static int emit(cc_t *c, op_t op, int arg) {
  if (c->ncode >= SCRIPT_MAX_CODE) { fail(c, "the script is too long", 0, 0); return 0; }
  c->code[c->ncode] = INS(op, arg); c->lines[c->ncode] = (uint16_t)c->tok.line;
  c->depth += EFFECT[op]; if (c->depth > c->maxdepth) c->maxdepth = c->depth;
  return c->ncode++;
}
static void emit_const(cc_t *c, cell_t v) {
  if (v.i >= 0 && v.i < 0x800000) { emit(c, O_PUSH, v.i); return; }
  int i = 0; while (i < c->nconsts && c->consts[i].i != v.i) i++;
  if (i == MAX_CONSTS) { fail(c, "too many different numbers", 0, 0); return; }
  if (i == c->nconsts) c->consts[c->nconsts++] = v;
  emit(c, O_CONST, i);
}
static void land(cc_t *c, int at) { c->code[at] = (c->code[at] & 0xff) | (uint32_t)c->ncode << 8; }
// jumps waiting for the same target are chained through their arguments (0 ends the chain)
static void chain(cc_t *c, int *head) { int at = emit(c, O_JMP, *head + 1); *head = at; }
static void land_all(cc_t *c, int head) { while (head >= 0 && !c->bad) { int prev = (int)(c->code[head] >> 8) - 1; land(c, head); head = prev; } }

static sym_t *find(cc_t *c, const char *n) { for (int i = c->nsyms; i-- > 0;) if (!strcmp(c->syms[i].name, n)) return &c->syms[i]; return NULL; }
static int fn_index(const char *n) { for (int i = 0; i < NFN; i++) if (!strcmp(FN[i].name, n)) return i; return -1; }
static bool reserved(const char *n) {
  static const char *const W[] = { "input","output","config","retain","const","bool","int","float","timer","void","if","else","for","while","switch","case","default",
    "break","continue","return","true","false","print","dt","fault" };
  for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) if (!strcmp(W[i], n)) return true;
  return fn_index(n) >= 0;
}
static sym_t *declare(cc_t *c, const char *n, pos_t at, kind_t kind, ty_t type) {
  static sym_t dummy;
  if (reserved(n)) { fail_at(c, at, "'%s' is a word of the language; choose another name", n, 0); return &dummy; }
  sym_t *old = find(c, n);
  if (old && old->depth == c->scope) { fail_at(c, at, "'%s' is already declared", n, 0); return &dummy; }
  if (c->nsyms >= MAX_SYMS) { fail_at(c, at, "too many names in the script", 0, 0); return &dummy; }
  sym_t *s = &c->syms[c->nsyms++];
  memset(s, 0, sizeof *s);
  strcpy(s->name, n); s->kind = kind; s->type = type; s->depth = (uint16_t)c->scope;
  return s;
}
static ty_t type_word(cc_t *c) {
  if (c->k == K_NAME) for (int i = T_BOOL; i <= T_TIMER; i++) if (!strcmp(c->s, TY[i])) return (ty_t)i;
  return T_VOID;
}

static ty_t expr(cc_t *c, int prec);

static void convert(cc_t *c, ty_t from, ty_t to, pos_t at) {
  if (from == to || c->bad) return;
  if (from == T_INT && to == T_FLOAT) { emit(c, O_I2F, 0); return; }
  if (from == T_FLOAT && to == T_INT) fail_at(c, at, "this is a float; write int(...) or int(round(...)) to make it an int", 0, 0);
  else if (from == T_VOID) fail_at(c, at, "this gives no value", 0, 0);
  else if (to == T_BOOL) fail_at(c, at, "this must be true or false; compare the number, such as x != 0", 0, 0);
  else if (from == T_BOOL) fail_at(c, at, "this is a bool; write %s(...) or use x ? 1 : 0", TY[to], 0);
  else fail_at(c, at, "a %s cannot be used as a %s", TY[from], TY[to]);
}
static void expect(cc_t *c, ty_t want) { pos_t at = c->tok; ty_t t = expr(c, 0); convert(c, t, want, at); }

static int cells(cc_t *c, int n);
static void index_of(cc_t *c) { need(c, "["); expect(c, T_INT); need(c, "]"); }

// changed(Input)  changed(Input, 0.5): the value a call reported last is kept in two hidden cells
static ty_t call_changed(cc_t *c) {
  need(c, "(");
  sym_t *s = c->k == K_NAME ? find(c, c->s) : NULL;
  if (!s || (s->kind != S_IN && s->kind != S_CONFIG)) { fail(c, "changed() needs the name of an input or a config setting", 0, 0); return T_VOID; }
  next(c); emit(c, O_PUSH, s->addr);
  if (is(c, ",")) {
    if (s->type == T_BOOL) { fail(c, "'%s' is true or false; write changed(%s)", s->name, s->name); return T_VOID; }
    next(c); emit(c, O_PUSH, cells(c, 2)); expect(c, T_FLOAT);
    need(c, ")"); emit(c, O_FN, F_CHANGEDBY); c->depth -= 2;
  } else { need(c, ")"); emit(c, O_FN, F_CHANGED); }
  return T_BOOL;
}
static ty_t call_builtin(cc_t *c, int f) {
  if (f == F_CHANGED) return call_changed(c);

  const char *a = FN[f].args;
  int n = 0; bool fl = false, num = a[0] == 'n';
  need(c, "(");
  for (; a[n] && !c->bad; n++) {
    if (n) { if (!is(c, ",")) { fail(c, "%s() needs more values", FN[f].name, 0); return T_VOID; } next(c); }
    if (is(c, ")")) { fail(c, "%s() needs more values", FN[f].name, 0); return T_VOID; }
    pos_t p = c->tok;
    if (a[n] == 't' || a[n] == 'h') {
      bool timer = a[n] == 't';
      sym_t *s = c->k == K_NAME ? find(c, c->s) : NULL;
      if (timer && (!s || s->type != T_TIMER)) { fail(c, "%s() needs a timer here, declared with: timer t;", FN[f].name, 0); return T_VOID; }
      if (!timer && (!s || s->kind != S_VAR || s->type != T_INT || !s->retain)) { fail(c, "%s() needs a variable here, declared with: retain int seconds;", FN[f].name, 0); return T_VOID; }
      next(c);
      if (s->len) { index_of(c); emit(c, O_PUSH, s->len); emit(c, O_FN, 254); c->depth--; emit(c, O_PUSH, s->addr); emit(c, O_FN, timer ? 255 : 253); c->depth--; }
      else emit(c, O_PUSH, s->addr);
    } else if (a[n] == 'n') {
      // min(3, 2.5): an int before the first float is converted where it lies
      ty_t t = expr(c, 0);
      if (t != T_INT && t != T_FLOAT) { convert(c, t, T_FLOAT, p); return T_VOID; }
      if (t == T_FLOAT && !fl) { fl = true; for (int k = 1; k <= n; k++) emit(c, O_I2F2, k); }
      else if (t == T_INT && fl) emit(c, O_I2F, 0);
    } else { ty_t t = expr(c, 0); convert(c, t, a[n] == 'f' ? T_FLOAT : a[n] == 'i' ? T_INT : T_BOOL, p); }
  }
  if (is(c, ",")) { fail(c, "%s() has too many values", FN[f].name, 0); return T_VOID; }
  need(c, ")");
  emit(c, O_FN, f + (num && fl ? 128 : 0));
  if (FN[f].ret == 'v') { c->depth -= n; return T_VOID; }
  c->depth += 1 - n; if (c->depth > c->maxdepth) c->maxdepth = c->depth;
  return num ? (fl ? T_FLOAT : T_INT) : FN[f].ret == 'f' ? T_FLOAT : FN[f].ret == 'i' ? T_INT : T_BOOL;
}
static bool by_engine(const char *n) { return !strcmp(n, "start") || !strcmp(n, "change") || !strcmp(n, "loop"); }
static ty_t call_user(cc_t *c, sym_t *s, pos_t at) {
  int f = s->addr, n = 0, want = c->sig[f].n; ty_t type = (ty_t)s->type; char name[NAME_LEN]; strcpy(name, s->name);
  if (by_engine(name)) { fail_at(c, at, "%s() is called by the engine", name, 0); return T_VOID; }
  need(c, "(");
  while (!is(c, ")") && !c->bad) {
    if (n) need(c, ",");
    if (n >= want) { fail(c, "%s() has too many values", name, 0); break; }
    expect(c, (ty_t)c->sig[f].type[n++]);
  }
  if (n < want) fail(c, "%s() needs more values", name, 0);
  need(c, ")");
  emit(c, O_CALL, f);
  c->depth -= n; if (type != T_VOID && ++c->depth > c->maxdepth) c->maxdepth = c->depth;
  return type;
}
static ty_t load(cc_t *c, sym_t *s) {
  if (s->type == T_TIMER) { fail(c, "'%s' is a timer; use it in on_delay(), elapsed() and the like", s->name, 0); return T_VOID; }
  ty_t t = (ty_t)s->type;
  if (s->kind == S_CONST) { emit_const(c, s->val); return t; }
  if (s->len) {
    if (!is(c, "[")) { fail(c, "'%s' is an array; write %s[0]", s->name, s->name); return t; }
    int a = s->addr, n = s->len; index_of(c); emit(c, O_LDX, a | n << 12); return t;
  }
  emit(c, s->kind == S_LOCAL ? O_LDL : O_LDG, s->addr);
  return t;
}
static ty_t primary(cc_t *c) {
  pos_t at = c->tok;
  cell_t v = c->num;
  if (c->k == K_INT)   { next(c); emit_const(c, v); return T_INT; }
  if (c->k == K_FLOAT) { next(c); emit_const(c, v); return T_FLOAT; }
  if (take(c, "(")) { ty_t t = expr(c, 0); need(c, ")"); return t; }
  if (c->k != K_NAME) { fail(c, c->k == K_TEXT ? "text can only be used in print()" : "expected a value before %s", seen(c), 0); return T_VOID; }
  char n[NAME_LEN]; strcpy(n, c->s);
  ty_t to = type_word(c);
  if (to == T_BOOL || to == T_INT || to == T_FLOAT) {     // int(x)
    next(c); need(c, "("); ty_t t = expr(c, 0); need(c, ")");
    if (t == T_VOID) { fail_at(c, at, "this gives no value", 0, 0); return to; }
    if (to == T_FLOAT && t != T_FLOAT) emit(c, O_I2F, 0);
    else if (to == T_INT && t == T_FLOAT) emit(c, O_F2I, 0);
    else if (to == T_BOOL && t != T_BOOL) emit(c, t == T_INT ? O_I2B : O_F2B, 0);
    return to;
  }
  next(c);
  if (!strcmp(n, "true") || !strcmp(n, "false")) { emit(c, O_PUSH, n[0] == 't'); return T_BOOL; }
  if (!strcmp(n, "dt")) { emit(c, O_LDG, 0); return T_FLOAT; }
  if (!strcmp(n, "print")) { fail_at(c, at, "print() gives no value", 0, 0); return T_VOID; }
  int f = fn_index(n);
  if (f >= 0) return call_builtin(c, f);
  sym_t *s = find(c, n);
  if (!s) { fail_at(c, at, is(c, "(") ? "there is no function '%s'" : "'%s' is not declared", n, 0); return T_VOID; }
  return s->kind == S_FUNC ? call_user(c, s, at) : load(c, s);
}
static ty_t unary(cc_t *c) {
  pos_t at = c->tok;
  if (++c->nest > MAX_NEST) { fail(c, "too many brackets inside each other", 0, 0); return T_VOID; }
  ty_t t;
  if (take(c, "!")) { t = unary(c); convert(c, t, T_BOOL, at); emit(c, O_NOT, 0); t = T_BOOL; }
  else if (take(c, "-")) {
    t = unary(c);
    if (t != T_INT && t != T_FLOAT) { fail_at(c, at, "'-' needs a number", 0, 0); }
    emit(c, t == T_INT ? O_NEGI : O_NEGF, 0);
  } else t = primary(c);
  c->nest--;
  return t;
}
static int prec_of(cc_t *c) {
  static const struct { const char *op; int prec; } P[] = { {"?",1},{"||",2},{"&&",3},{"==",4},{"!=",4},{"<",5},{"<=",5},{">",5},{">=",5},{"+",6},{"-",6},{"*",7},{"/",7},{"%",7} };
  if (c->k == K_OP) for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) if (!strcmp(P[i].op, c->op)) return P[i].prec;
  return 0;
}
// Both sides as the same number type. The left one is already on the stack below the right one.
static ty_t balance(cc_t *c, ty_t a, ty_t b, pos_t at, const char *op) {
  if (c->bad) return T_INT;
  bool na = a == T_INT || a == T_FLOAT, nb = b == T_INT || b == T_FLOAT;
  if (!na || !nb) { fail_at(c, at, "'%s' needs numbers on both sides", op, 0); return T_INT; }
  if (a == b) return a;
  emit(c, a == T_INT ? O_I2F2 : O_I2F, a == T_INT ? 1 : 0);
  return T_FLOAT;
}
static void arith(cc_t *c, char op, ty_t t) {
  static const char S[] = "+-*/%"; int i = (int)(strchr(S, op) - S);
  emit(c, (op_t)((t == T_INT ? O_ADDI : O_ADDF) + i), 0);
}
static ty_t expr(cc_t *c, int prec) {
  pos_t first = c->tok;
  if (++c->nest > MAX_NEST) { fail(c, "too many brackets inside each other", 0, 0); return T_VOID; }
  ty_t a = unary(c);
  for (int p; (p = prec_of(c)) > prec && !c->bad;) {
    char op[3]; strcpy(op, c->op); pos_t at = c->tok; next(c);
    pos_t right = c->tok;
    if (p == 1) {                                          // x ? a : b
      convert(c, a, T_BOOL, first);
      int no = emit(c, O_JZ, 0), d = c->depth;
      ty_t t = expr(c, 0); need(c, ":");
      // the other side decides whether an int becomes a float: a spare place for that
      int conv = emit(c, O_JMP, c->ncode + 1), done = emit(c, O_JMP, 0);
      c->depth = d; land(c, no);
      right = c->tok; ty_t f = expr(c, 0);
      if (t == T_INT && f == T_FLOAT) { c->code[conv] = INS(O_I2F, 0); t = T_FLOAT; }
      else convert(c, f, t, right);
      land(c, done); a = t;
    } else if (p <= 3) {                                   // || &&, the right side only if needed
      convert(c, a, T_BOOL, first);
      emit(c, O_DUP, 0); int j = emit(c, p == 2 ? O_JNZ : O_JZ, 0); emit(c, O_POP, 0);
      ty_t b = expr(c, p); convert(c, b, T_BOOL, right);
      land(c, j);
    } else {
      ty_t b = expr(c, p);
      if (p == 4 && a == T_BOOL && b == T_BOOL) emit(c, O_EQI, 0);
      else {
        a = balance(c, a, b, at, op);
        if (p >= 6) { arith(c, op[0], a); continue; }
        bool gt = op[0] == '>';                            // a > b is b < a
        if (gt) emit(c, O_SWAP, 0);
        op_t base = p == 4 ? O_EQI : op[1] ? O_LEI : O_LTI;
        emit(c, (op_t)(base + (a == T_FLOAT ? 3 : 0)), 0);
      }
      if (op[0] == '!') emit(c, O_NOT, 0);
      a = T_BOOL;
    }
  }
  if (is(c, "=")) fail(c, "a single = does not compare; write ==", 0, 0);
  c->nest--;
  return a;
}

// An assignment, a count up or down, a function call or print()
static void simple(cc_t *c) {
  pos_t at = c->tok;
  if (c->k != K_NAME) { fail(c, "expected a statement before %s", seen(c), 0); return; }
  char n[NAME_LEN]; strcpy(n, c->s);
  if (!strcmp(n, "print")) {
    next(c); need(c, "(");
    while (!is(c, ")") && !c->bad) {
      if (c->k == K_TEXT) { emit(c, O_PRS, c->text_at); next(c); }
      else {
        pos_t p = c->tok; ty_t t = expr(c, 0);
        if (t == T_VOID) fail_at(c, p, "this gives no value", 0, 0);
        emit(c, t == T_INT ? O_PRI : t == T_FLOAT ? O_PRF : O_PRB, 0);
      }
      if (!is(c, ")")) need(c, ",");
    }
    need(c, ")"); emit(c, O_PRN, 0); return;
  }
  sym_t *s = find(c, n);
  if (fn_index(n) >= 0 || (s && s->kind == S_FUNC)) { if (primary(c) != T_VOID) emit(c, O_POP, 0); return; }
  if (!s) { fail(c, reserved(n) ? "'%s' does not belong here" : "'%s' is not declared", n, 0); return; }
  if (s->kind == S_IN)     { fail(c, "'%s' is an input; a script can only read it", n, 0); return; }
  if (s->kind == S_CONFIG) { fail(c, "'%s' is a config setting; a script can only read it", n, 0); return; }
  if (s->kind == S_CONST)  { fail(c, "'%s' is a constant and cannot change", n, 0); return; }
  if (s->type == T_TIMER)  { fail(c, "'%s' is a timer; use it in on_delay(), reset() and the like", n, 0); return; }
  next(c);
  ty_t t = (ty_t)s->type; bool arr = s->len > 0, loc = s->kind == S_LOCAL; int addr = s->addr | (arr ? s->len << 12 : 0);
  if (arr) { if (!is(c, "[")) { fail(c, "'%s' is an array; write %s[0] = ...", n, n); return; } index_of(c); }
  char op[3]; strcpy(op, c->op);
  bool step = is(c, "++") || is(c, "--"), upd = is(c, "+=") || is(c, "-=") || is(c, "*=") || is(c, "/=");
  if (!step && !upd && !is(c, "=")) { fail(c, is(c, "==") ? "use a single = to set '%s'" : "expected = after '%s'", n, 0); return; }
  next(c);
  if (step || upd) {
    if (t != T_INT && t != T_FLOAT) { fail_at(c, at, "'%s' needs a number", op, 0); return; }
    if (arr) { emit(c, O_DUP, 0); emit(c, O_LDX, addr); } else emit(c, loc ? O_LDL : O_LDG, addr);
    if (step) { cell_t one; if (t == T_INT) one.i = 1; else one.f = 1; emit_const(c, one); } else expect(c, t);
    arith(c, op[0], t);
  } else expect(c, t);
  emit(c, arr ? O_STX : loc ? O_STL : O_STG, addr);
}

static cell_t constant(cc_t *c, ty_t want) {               // 5, -2.5, true, or the name of a const
  cell_t v = { 0 }; pos_t at = c->tok; bool neg = take(c, "-"); ty_t t = T_VOID; sym_t *s;
  if (c->k == K_INT) { t = T_INT; v = c->num; } else if (c->k == K_FLOAT) { t = T_FLOAT; v = c->num; }
  else if (word(c, "true") || word(c, "false")) { t = T_BOOL; v.i = c->s[0] == 't'; }
  else if (c->k == K_NAME && (s = find(c, c->s)) && s->kind == S_CONST) { t = (ty_t)s->type; v = s->val; }
  else { fail(c, "expected a fixed value, such as 25", 0, 0); return v; }
  if (neg) { if (t == T_INT) v.i = -v.i; else if (t == T_FLOAT) v.f = -v.f; else fail_at(c, at, "'-' needs a number", 0, 0); }
  if (t == T_INT && want == T_FLOAT) { v.f = (float)v.i; t = T_FLOAT; }
  if (t != want) fail_at(c, at, "this must be a %s value", TY[want], 0);
  next(c);
  return v;
}
static void block(cc_t *c);
static void local(cc_t *c) {                               // variables of a block
  ty_t t = type_word(c); next(c);
  if (t == T_TIMER) { fail(c, "declare a timer at the top of the script, so that it keeps its time", 0, 0); return; }
  do {
    char n[NAME_LEN]; strcpy(n, c->s); pos_t at = c->tok;
    if (c->k != K_NAME) { fail(c, "expected a name before %s", seen(c), 0); return; }
    next(c);
    if (is(c, "[")) { fail(c, "declare an array at the top of the script", 0, 0); return; }
    if (take(c, "=")) expect(c, t); else emit(c, O_PUSH, 0);
    sym_t *s = declare(c, n, at, S_LOCAL, t);
    s->addr = (uint16_t)c->nlocals++; if (c->nlocals > c->maxlocals) c->maxlocals = c->nlocals;
    emit(c, O_STL, s->addr);
  } while (take(c, ","));
}
static void close_scope(cc_t *c, int syms, int locals) { c->nsyms = syms; c->nlocals = locals; c->scope--; }

static void statement(cc_t *c) {
  if (++c->nest > MAX_NEST) { fail(c, "too many blocks inside each other", 0, 0); return; }
  int syms = c->nsyms, locals = c->nlocals;
  if (is(c, "{")) block(c);
  else if (take(c, ";")) { /* an empty statement */ }
  else if (word(c, "if")) {
    next(c); need(c, "("); expect(c, T_BOOL); need(c, ")");
    int no = emit(c, O_JZ, 0), done = -1;
    c->scope++; statement(c); close_scope(c, syms, locals);
    while (word(c, "else") && !c->bad) {                   // a chain of else if does not nest
      chain(c, &done); land(c, no); no = -1; next(c);
      bool more = word(c, "if");
      if (more) { next(c); need(c, "("); expect(c, T_BOOL); need(c, ")"); no = emit(c, O_JZ, 0); }
      c->scope++; statement(c); close_scope(c, syms, locals);
      if (!more) break;
    }
    if (no >= 0) land(c, no);
    land_all(c, done);
  } else if (word(c, "while") || word(c, "for")) {
    bool is_for = c->s[0] == 'f'; int brk = c->brk, cont = c->cont; bool il = c->in_loop, sw = c->in_switch;
    c->brk = c->cont = -1; c->in_loop = true; c->in_switch = false; c->scope++;
    next(c); need(c, "(");
    if (is_for) { if (type_word(c)) local(c); else if (!is(c, ";")) simple(c); need(c, ";"); }
    int top = c->ncode, out = -1;
    if (!is_for || !is(c, ";")) { expect(c, T_BOOL); out = emit(c, O_JZ, 0); }
    if (is_for) {
      need(c, ";");
      int body = emit(c, O_JMP, 0), stepc = c->ncode;
      if (!is(c, ")")) simple(c);
      emit(c, O_JMP, top); land(c, body); need(c, ")");
      statement(c); land_all(c, c->cont); emit(c, O_JMP, stepc);
    } else { need(c, ")"); statement(c); land_all(c, c->cont); emit(c, O_JMP, top); }
    if (out >= 0) land(c, out);
    land_all(c, c->brk);
    close_scope(c, syms, locals); c->brk = brk; c->cont = cont; c->in_loop = il; c->in_switch = sw;
  } else if (word(c, "switch")) {
    int brk = c->brk; bool sw = c->in_switch; c->brk = -1; c->in_switch = true; c->scope++;
    next(c); need(c, "("); int at = c->nlocals++; if (c->nlocals > c->maxlocals) c->maxlocals = c->nlocals;
    expect(c, T_INT); need(c, ")"); emit(c, O_STL, at); need(c, "{");
    int skip = -1, dflt = -1; bool any = false;            // skip: jump to the next test
    while (!is(c, "}") && !c->bad) {
      if (word(c, "case")) {
        next(c); int into = any ? emit(c, O_JMP, 0) : -1;  // the case above runs on into this one
        if (skip >= 0) land(c, skip);
        cell_t v = constant(c, T_INT); need(c, ":");
        emit(c, O_LDL, at); emit_const(c, v); emit(c, O_EQI, 0); skip = emit(c, O_JZ, 0);
        if (into >= 0) land(c, into);
        any = true;
      } else if (word(c, "default")) {
        if (dflt >= 0) { fail(c, "a switch can have one default", 0, 0); break; }
        next(c); need(c, ":");
        if (any) emit(c, O_JMP, c->ncode + 2);             // the case above runs on into default
        if (skip >= 0) land(c, skip);
        skip = emit(c, O_JMP, 0); dflt = c->ncode; any = true;   // the tests go past it; it is tried last
      } else if (!any) { fail(c, "expected 'case' before %s", seen(c), 0); break; }
      else statement(c);
    }
    need(c, "}");
    if (skip >= 0) { int end = emit(c, O_JMP, 0); land(c, skip); if (dflt >= 0) emit(c, O_JMP, dflt); land(c, end); }
    land_all(c, c->brk); close_scope(c, syms, locals); c->brk = brk; c->in_switch = sw;
  } else if (word(c, "break")) {
    if (!c->in_loop && !c->in_switch) fail(c, "break is only for loops and switch", 0, 0);
    next(c); chain(c, &c->brk); need(c, ";");
  } else if (word(c, "continue")) {
    if (!c->in_loop) fail(c, "continue is only for loops", 0, 0);
    next(c); chain(c, &c->cont); need(c, ";");
  } else if (word(c, "return")) {
    pos_t at = c->tok; next(c);
    if (c->ret == T_VOID) { if (!is(c, ";")) fail(c, "this function gives no value", 0, 0); emit(c, O_RET, 0); }
    else { if (is(c, ";")) fail_at(c, at, "return needs a value here", 0, 0); expect(c, (ty_t)c->ret); emit(c, O_RETV, 0); }
    need(c, ";");
  } else if (type_word(c) != T_VOID) {
    // int(x); would be a cast without use; a declaration has a name next
    local(c); need(c, ";");
  } else { simple(c); need(c, ";"); }
  c->nest--;
}
static void block(cc_t *c) {
  int syms = c->nsyms, locals = c->nlocals;
  c->scope++; need(c, "{");
  while (!is(c, "}") && !c->bad) { if (c->k == K_EOF) { fail(c, "a } is missing", 0, 0); break; } statement(c); }
  need(c, "}"); close_scope(c, syms, locals);
}

static int cells(cc_t *c, int n) {
  int at = c->ncells; c->ncells += n;
  if (c->ncells > SCRIPT_MAX_CELLS) { fail(c, "the variables need too much memory", 0, 0); return 0; }
  return at;
}
static void function(cc_t *c, ty_t type, const char *name, pos_t at, bool scan) {
  if (scan) {                                              // first pass: name, types, skip the body
    sym_t *s = declare(c, name, at, S_FUNC, type); int f = c->nfuncs;
    if (f >= MAX_FUNCS) { fail_at(c, at, "too many functions", 0, 0); return; }
    s->addr = (uint16_t)f; c->nfuncs++;
    next(c);
    while (!is(c, ")") && !c->bad) {
      if (c->sig[f].n) need(c, ",");
      ty_t t = type_word(c);
      if (t == T_VOID || t == T_TIMER) { fail(c, "expected bool, int or float before %s", seen(c), 0); return; }
      if (c->sig[f].n >= MAX_PARAMS) { fail(c, "a function can have 8 values at most", 0, 0); return; }
      c->sig[f].type[c->sig[f].n++] = t; next(c);
      if (c->k != K_NAME) { fail(c, "expected a name before %s", seen(c), 0); return; }
      next(c);
    }
    need(c, ")");
    if (by_engine(name) && (type != T_VOID || c->sig[f].n)) fail_at(c, at, "write it as: %s() { ... }", name, 0);
    if (!is(c, "{")) { fail(c, "expected '{' before %s", seen(c), 0); return; }
    int d = 0;
    pos_t open = c->tok;
    do { if (is(c, "{")) d++; else if (is(c, "}")) d--; next(c); } while (d && c->k != K_EOF);
    if (d) fail_at(c, open, "this { is never closed", 0, 0);
    return;
  }
  int f = find(c, name)->addr, syms = c->nsyms;
  c->fn = f; c->ret = type; c->nlocals = c->maxlocals = c->depth = c->maxdepth = 0; c->brk = c->cont = -1; c->in_loop = c->in_switch = false;
  c->funcs[f].pc = c->ncode; c->funcs[f].nargs = c->sig[f].n;
  c->scope++; next(c);
  while (!is(c, ")") && !c->bad) {
    take(c, ","); ty_t t = type_word(c); next(c);
    sym_t *s = declare(c, c->s, c->tok, S_LOCAL, t); s->addr = (uint16_t)c->nlocals++; next(c);
  }
  c->maxlocals = c->nlocals;
  need(c, ")"); block(c);
  if (type == T_VOID) emit(c, O_RET, 0); else { emit(c, O_PUSH, 0); emit(c, O_RETV, 0); }
  c->funcs[f].nlocals = (uint16_t)c->maxlocals; c->funcs[f].depth = (uint16_t)c->maxdepth;
  close_scope(c, syms, 0);
}

// Goes through the top level. First pass (scan): slots, variables and function heads.
// Second pass: start values and function bodies.
static void toplevel(cc_t *c, bool scan, bool bodies) {
  c->p = c->src; c->bol = c->src; c->line = 1; if (!scan) c->ntext = 1;
  next(c);
  while (c->k != K_EOF && !c->bad) {
    kind_t kind = S_VAR; bool retain = false;
    if (word(c, "input")) { kind = S_IN; next(c); } else if (word(c, "output")) { kind = S_OUT; next(c); }
    else if (word(c, "config")) { kind = S_CONFIG; next(c); } else if (word(c, "const")) { kind = S_CONST; next(c); }
    else if (word(c, "retain")) { retain = true; next(c); }
    ty_t t = type_word(c); bool vd = word(c, "void");
    bool bare = kind == S_VAR && !retain && (word(c, "start") || word(c, "change") || word(c, "loop"));
    if (t != T_VOID || vd) next(c);
    else if (!bare) { fail(c, kind == S_VAR && !retain ? "expected input, output, config, a type or a function before %s" : "expected bool, int or float before %s", seen(c), 0); return; }
    for (;;) {
      if (c->k != K_NAME) { fail(c, "expected a name before %s", seen(c), 0); return; }
      char n[NAME_LEN]; strcpy(n, c->s); pos_t at = c->tok; next(c);
      if (is(c, "(") && kind == S_VAR && !retain && t != T_TIMER) {
        if (scan || bodies) function(c, t, n, at, scan);
        else { int d = 0; while (!is(c, "{") && c->k != K_EOF) next(c); do { if (is(c, "{")) d++; else if (is(c, "}")) d--; next(c); } while (d && c->k != K_EOF); }
        break;
      }
      if (vd || bare) { fail(c, "expected '(' before %s", seen(c), 0); return; }
      bool slot = kind == S_IN || kind == S_OUT || kind == S_CONFIG;
      if (t == T_TIMER && kind != S_VAR) { fail_at(c, at, "a timer can only be a variable", 0, 0); return; }
      if (t == T_TIMER && retain) { fail_at(c, at, "a timer cannot be retained", 0, 0); return; }
      sym_t *s = scan ? declare(c, n, at, kind, t) : find(c, n);
      if (c->bad || !s) return;
      if (kind == S_CONST) { need(c, "="); cell_t v = constant(c, t); if (scan) s->val = v; }
      else if (slot) {
        cell_t v = { 0 }; if (take(c, "=")) v = constant(c, t);
        if (scan) { s->val = v; if (c->k == K_TEXT) s->doc = (uint16_t)c->text_at; }
        if (c->k == K_TEXT) next(c);
      } else {
        int len = 0;
        if (take(c, "[")) { pos_t a = c->tok; len = constant(c, T_INT).i; if (len < 1 || len > 500) { fail_at(c, a, "an array can have 1 to 500 places", 0, 0); return; } need(c, "]"); }
        if (scan) { s->retain = retain; s->len = (uint16_t)len; s->addr = (uint16_t)cells(c, (len ? len : 1) * (t == T_TIMER ? TIMER_CELLS : 1)); }
        if (is(c, "=")) {
          if (len || t == T_TIMER) { fail(c, "set the values of '%s' in start()", n, 0); return; }
          next(c);
          if (scan || bodies) while (!is(c, ";") && !is(c, ",") && c->k != K_EOF) { if (is(c, "(")) { int d = 0; do { if (is(c, "(")) d++; else if (is(c, ")")) d--; next(c); } while (d && c->k != K_EOF); } else next(c); }
          else { expect(c, t); emit(c, O_STG, s->addr); }
        }
      }
      if (take(c, ",")) continue;
      need(c, ";"); break;
    }
  }
}

static void *copy(const void *p, size_t n) { void *q = malloc(n ? n : 1); if (q && n) memcpy(q, p, n); return q; }

script_prog_t *script_compile(const char *src, script_err_t *err) {
  if (err) memset(err, 0, sizeof *err);
  if (strlen(src) > SCRIPT_MAX_SRC) { if (err) { err->line = err->col = 1; snprintf(err->msg, sizeof err->msg, "the script is longer than %d characters", SCRIPT_MAX_SRC); } return NULL; }
  cc_t *c = calloc(1, sizeof *c); script_prog_t *p = calloc(1, sizeof *p);
  if (!c || !p) { free(c); free(p); if (err) snprintf(err->msg, sizeof err->msg, "out of memory"); return NULL; }
  c->src = src; c->err = err; c->ntext = 1; c->ncells = 1;       // cell 0 is dt, text 0 is empty
  toplevel(c, true, false);

  // slots get their place: inputs, config, outputs, fault
  int n = 0, in = 0; sym_t *order[MAX_SLOTS];
  static const kind_t KIND[] = { S_IN, S_CONFIG, S_OUT }; static const slot_dir_t DIR[] = { DIR_IN, DIR_CONFIG, DIR_OUT };
  for (int k = 0; k < 3 && !c->bad; k++) for (int i = 0; i < c->nsyms && !c->bad; i++) {
    sym_t *s = &c->syms[i]; if (s->kind != KIND[k]) continue;
    if (k == 0 && ++in > SCRIPT_MAX_IN) { fail_at(c, (pos_t){ src, 1, 1 }, "a script can have 16 inputs at most", 0, 0); break; }
    if (n >= MAX_SLOTS - 1) { fail_at(c, (pos_t){ src, 1, 1 }, "a script can have 33 inputs, outputs and settings at most", 0, 0); break; }
    s->addr = (uint16_t)cells(c, 1); order[n] = s;
    strcpy(p->names[n], s->name); p->ty[n] = s->type; p->doc[n] = s->doc;
    p->slots[n] = (slot_def_t){ p->names[n], DIR[k], s->type == T_BOOL ? VT_BOOL : VT_FLOAT, s->type == T_FLOAT ? s->val.f : (float)s->val.i };
    n++;
  }
  if (!c->bad) {
    const sym_t *lp = find(c, "loop");
    if (!lp || lp->kind != S_FUNC) fail_at(c, (pos_t){ src, 1, 1 }, "a loop() { ... } is missing", 0, 0);
  }
  c->nest = 0;
  if (!c->bad) { p->init_pc = c->ncode; c->depth = c->maxdepth = 0; toplevel(c, false, false); emit(c, O_END, 0); p->init_depth = c->maxdepth; }
  if (!c->bad) toplevel(c, false, true);
  if (!c->bad) {
    strcpy(p->names[n], "fault"); p->slots[n] = (slot_def_t){ p->names[n], DIR_OUT, VT_BOOL, 0 }; p->ty[n] = T_BOOL;
    p->nslots = n + 1; p->ncells = c->ncells; p->ncode = c->ncode; p->nconsts = c->nconsts; p->nfuncs = c->nfuncs;
    int nv = n; for (int i = 0; i < c->nsyms; i++) nv += c->syms[i].kind == S_VAR;
    p->vars = calloc((size_t)nv + 1, sizeof *p->vars); p->nvars = nv;
    p->code = copy(c->code, (size_t)c->ncode * sizeof *c->code); p->line = copy(c->lines, (size_t)c->ncode * sizeof *c->lines);
    p->consts = copy(c->consts, (size_t)c->nconsts * sizeof *c->consts); p->funcs = copy(c->funcs, (size_t)c->nfuncs * sizeof *c->funcs);
    p->text = copy(c->text, (size_t)c->ntext);   // every pass reads the same texts in the same order
    if (!p->vars || !p->code || !p->line || !p->consts || !p->funcs || !p->text) { c->bad = true; if (err) snprintf(err->msg, sizeof err->msg, "out of memory"); }
    else {
      for (int i = 0; i < n; i++) { strcpy(p->vars[i].name, order[i]->name); p->vars[i].type = order[i]->type; p->vars[i].addr = order[i]->addr; }
      for (int i = 0, k = n; i < c->nsyms; i++) { const sym_t *s = &c->syms[i]; if (s->kind != S_VAR) continue;
        var_t *v = &p->vars[k++]; strcpy(v->name, s->name); v->type = s->type; v->addr = s->addr; v->len = s->len; v->retain = s->retain; }
      const sym_t *st = find(c, "start"); p->start = st && st->kind == S_FUNC ? st->addr : -1; p->loop = find(c, "loop")->addr;
      const sym_t *ch = find(c, "change"); p->change = ch && ch->kind == S_FUNC ? ch->addr : -1;
    }
  }
  bool bad = c->bad; free(c);
  if (bad) { script_free(p); return NULL; }
  return p;
}
void script_free(script_prog_t *p) { if (!p) return; free(p->vars); free(p->code); free(p->line); free(p->consts); free(p->funcs); free(p->text); free(p); }
const slot_def_t *script_slots(const script_prog_t *p, int *n) { *n = p->nslots; return p->slots; }
bool script_slot_is_int(const script_prog_t *p, int i) { return p->ty[i] == T_INT; }
const char *script_slot_doc(const script_prog_t *p, int i) { return p->doc[i] ? p->text + p->doc[i] : ""; }

// ---------------------------------------------------------------- virtual machine
struct script_inst {
  const script_prog_t *p;
  cell_t  *g;
  char    *log; int nlog;        // ring: nlog counts every character written
  uint8_t *set;                  // variables given a retained value
  cell_t  *kept;
  bool     started;
  bool     moved[MAX_SLOTS];     // inputs and settings that changed in this scan, and what they were
  cell_t   prev[MAX_SLOTS];
  char     fault[64]; int fault_line, ops;
  int64_t  up_ms;
};
static cell_t s_st[STACK];       // one script runs at a time (inside the scan)
static int    s_scan_ops;

script_inst_t *script_new(const script_prog_t *p) {
  script_inst_t *s = calloc(1, sizeof *s);
  if (!s) return NULL;
  s->p = p; s->g = calloc((size_t)p->ncells, sizeof *s->g);
  if (!s->g) { free(s); return NULL; }
  return s;
}
void script_delete(script_inst_t *s) { if (!s) return; free(s->g); free(s->log); free(s->set); free(s->kept); free(s); }
void script_scan_begin(void) { s_scan_ops = 0; }

static void put(script_inst_t *s, const char *t) {
  if (!s->log && !(s->log = calloc(1, SCRIPT_LOG))) return;
  for (; *t; t++) s->log[s->nlog++ % SCRIPT_LOG] = *t;
  if (s->nlog > 1 << 30) s->nlog = s->nlog % SCRIPT_LOG + SCRIPT_LOG;
}
void script_log(const script_inst_t *s, char *out, size_t len) {
  int n = s->nlog < SCRIPT_LOG ? s->nlog : SCRIPT_LOG; size_t k = 0;
  for (int i = s->nlog - n; s->log && i < s->nlog && k + 1 < len; i++) out[k++] = s->log[i % SCRIPT_LOG];
  out[k] = 0;
}
static float fin(float x) { return isfinite(x) ? x : 0.0f; }   // no calculation leaves a NaN or infinity behind
static int32_t to_int(float f) { return f >= 2147483520.0f ? INT32_MAX : f <= -2147483648.0f ? INT32_MIN : (int32_t)f; }

// Moist air at sea level. Vapour pressure over water in hPa (Magnus), t in C, rh in %
static float vapour(float t) { t = t < -80 ? -80 : t > 100 ? 100 : t; return 6.112f * expf(17.62f * t / (243.12f + t)); }
static float vapour_rh(float t, float rh) { return vapour(t) * (rh < 0.1f ? 0.1f : rh > 100 ? 100 : rh) / 100; }
#define AIR_HPA 1013.25f
static float wetbulb(float t, float rh) {
  const float k = 6.62e-4f * AIR_HPA;                  // psychrometer constant, moving air
  float goal = vapour_rh(t, rh) + k * t, w = t;
  for (int i = 0; i < 8; i++) { float e = vapour(w), q = 243.12f + w; w -= (e + k * w - goal) / (e * 17.62f * 243.12f / (q * q) + k); }   // Newton, from above
  return w;
}
static double get_d(const cell_t *c) { double d; memcpy(&d, c, sizeof d); return d; }           // two cells, so that small steps are not lost
static void   put_d(cell_t *c, double d) { memcpy(c, &d, sizeof d); }

// Timers: cell 0 = milliseconds, cell 1 = the input of the last call (bit 0), running (bit 1).
// The other functions with a memory use cells 1 to 3; cell 3 is 0 until the first call.
static void builtin(script_inst_t *s, int f, cell_t *a, int ms) {
  bool fl = f >= 128; if (fl) f -= 128;
  cell_t *t = FN[f].args[0] == 't' ? &s->g[a[0].i] : NULL;
#define SECS(x) ((x) > 0 ? ((x) < 2.0e6f ? (int32_t)((x) * 1000.0f + 0.5f) : 2000000000) : 0)
#define TICK() (t[0].i = t[0].i > 2000000000 ? t[0].i : t[0].i + ms)
  switch (f) {
    case F_ABS:   if (fl) a[0].f = fabsf(a[0].f); else if (a[0].i < 0) a[0].i = (int32_t)-(uint32_t)a[0].i; break;
    case F_MIN:   if (fl) a[0].f = a[1].f < a[0].f ? a[1].f : a[0].f; else if (a[1].i < a[0].i) a[0] = a[1]; break;
    case F_MAX:   if (fl) a[0].f = a[1].f > a[0].f ? a[1].f : a[0].f; else if (a[1].i > a[0].i) a[0] = a[1]; break;
    case F_CLAMP: if (fl) a[0].f = a[0].f < a[1].f ? a[1].f : a[0].f > a[2].f ? a[2].f : a[0].f; else a[0].i = a[0].i < a[1].i ? a[1].i : a[0].i > a[2].i ? a[2].i : a[0].i; break;
    case F_SCALE: { float d = a[2].f - a[1].f, k = d != 0 ? (a[0].f - a[1].f) / d : 0; k = k < 0 ? 0 : k > 1 ? 1 : k; a[0].f = fin(a[3].f + k * (a[4].f - a[3].f)); break; }
    case F_SQRT:  a[0].f = a[0].f > 0 ? sqrtf(a[0].f) : 0; break;
    case F_POW:   a[0].f = fin(powf(a[0].f, a[1].f)); break;
    case F_EXP:   a[0].f = fin(expf(a[0].f)); break;
    case F_LN:    a[0].f = a[0].f > 0 ? logf(a[0].f) : 0; break;
    case F_LOG10: a[0].f = a[0].f > 0 ? log10f(a[0].f) : 0; break;
    case F_SIN:   a[0].f = sinf(a[0].f); break;
    case F_COS:   a[0].f = cosf(a[0].f); break;
    case F_TAN:   a[0].f = fin(tanf(a[0].f)); break;
    case F_ATAN2: a[0].f = atan2f(a[0].f, a[1].f); break;
    case F_FLOOR: a[0].f = floorf(a[0].f); break;
    case F_CEIL:  a[0].f = ceilf(a[0].f); break;
    case F_ROUND: a[0].f = roundf(a[0].f); break;
    case F_ONDELAY:  if (a[1].i) TICK(); else t[0].i = 0; a[0].i = a[1].i && t[0].i >= SECS(a[2].f); break;
    // off after s seconds without the input; stays off until the input has been on once
    case F_OFFDELAY: if (a[1].i) { t[0].i = 0; t[1].i = 2; } else if (t[1].i) { TICK(); if (t[0].i >= SECS(a[2].f)) t[1].i = 0; } a[0].i = t[1].i != 0; break;
    case F_PULSE:    if (a[1].i && !(t[1].i & 1)) { t[1].i = 2; t[0].i = 0; } else if (t[1].i & 2) TICK();
                     if (t[0].i >= SECS(a[2].f)) t[1].i &= ~2;
                     t[1].i = (t[1].i & 2) | (a[1].i != 0); a[0].i = (t[1].i & 2) != 0; break;
    case F_EVERY:    TICK(); a[0].i = t[0].i >= SECS(a[1].f); if (a[0].i) { t[0].i -= SECS(a[1].f); if (t[0].i >= SECS(a[1].f)) t[0].i = 0; } break;
    case F_RISING:   { int was = t[1].i & 1; t[1].i = a[1].i != 0; a[0].i = a[1].i && !was; break; }
    case F_FALLING:  { int was = t[1].i & 1; t[1].i = a[1].i != 0; a[0].i = !a[1].i && was; break; }
    case F_ELAPSED:  a[0].f = (float)t[0].i / 1000.0f; break;
    case F_RESET:    memset(t, 0, TIMER_CELLS * sizeof *t); break;
    case F_CHANGED:  a[0].i = s->moved[a[0].i - s->p->vars[0].addr]; break;
    case F_CHANGEDBY: { int i = a[0].i - s->p->vars[0].addr; cell_t *h = &s->g[a[1].i]; bool in = s->p->ty[i] == T_INT;
                     float x = in ? (float)s->g[a[0].i].i : s->g[a[0].i].f;
                     if (!h[0].i) { h[0].i = 1; h[1].f = in ? (float)s->prev[i].i : s->prev[i].f; }
                     a[0].i = x != h[1].f && fabsf(x - h[1].f) >= a[2].f; if (a[0].i) h[1].f = x; break; }
    case F_DEWPOINT: { float x = logf(vapour_rh(a[0].f, a[1].f) / 6.112f); a[0].f = fin(243.12f * x / (17.62f - x)); break; }
    case F_WETBULB:  a[0].f = fin(wetbulb(a[0].f, a[1].f)); s->ops += 10; break;
    case F_ENTHALPY: { float e = vapour_rh(a[0].f, a[1].f); if (e > 0.9f * AIR_HPA) e = 0.9f * AIR_HPA;
                     a[0].f = fin(1.006f * a[0].f + 0.622f * e / (AIR_HPA - e) * (2501 + 1.86f * a[0].f)); break; }
    case F_MEDIAN:   if (fl) { float x = a[0].f, y = a[1].f, z = a[2].f; a[0].f = x < y ? (y < z ? y : x < z ? z : x) : (x < z ? x : y < z ? z : y); }
                     else { int32_t x = a[0].i, y = a[1].i, z = a[2].i; a[0].i = x < y ? (y < z ? y : x < z ? z : x) : (x < z ? x : y < z ? z : y); } break;
    // t, setpoint, value, kp, ti, td. The integral is an int in 0.0000001 %, so that small steps add up
    case F_PID: {    float dt = s->g[0].f, e = a[1].f - a[2].f, tf = a[5].f / 8;
                     if (!t[3].i) { t[3].i = 1; t[2].f = a[2].f; }
                     TICK();
                     float d = tf > 0 ? -a[3].f * a[5].f * (a[2].f - t[2].f) / (tf + dt) : 0;       // on the measured value, smoothed
                     t[2].f = tf > 0 ? t[2].f + (a[2].f - t[2].f) * dt / (tf + dt) : a[2].f;
                     float pd = a[3].f * e + d, step = a[4].f > 0 ? a[3].f * e * dt / a[4].f : 0, out = pd + (float)t[1].i / 1e7f;
                     if (a[4].f <= 0) t[1].i = 0;
                     else if (!(out >= 100 && step > 0) && !(out <= 0 && step < 0)) {               // no windup
                       double i = t[1].i + (double)step * 1e7; t[1].i = i < 0 ? 0 : i > 1e9 ? 1000000000 : (int32_t)lrint(i); }
                     out = fin(pd + (float)t[1].i / 1e7f); a[0].f = out < 0 ? 0 : out > 100 ? 100 : out; break; }
    // t, value, on, off: on above off for cooling, on below off for heating. Timer = time in this state
    case F_HYSTERESIS: { bool up = a[2].f >= a[3].f, on = up ? a[1].f >= a[2].f : a[1].f <= a[2].f, off = up ? a[1].f <= a[3].f : a[1].f >= a[3].f;
                     TICK(); if (on ? !t[1].i : off && t[1].i) { t[1].i = on; t[0].i = 0; } a[0].i = t[1].i; break; }
    case F_MINONOFF: TICK(); if ((a[1].i != 0) != t[1].i && t[0].i >= SECS(a[t[1].i ? 2 : 3].f)) { t[1].i = a[1].i != 0; t[0].i = 0; } a[0].i = t[1].i; break;
    case F_RAMP: {   double y = t[3].i ? get_d(t + 1) : 0, d = a[1].f - y, m = a[2].f > 0 ? (double)a[2].f * s->g[0].f : 0; t[3].i = 1; TICK();
                     y = d > m ? y + m : d < -m ? y - m : a[1].f; put_d(t + 1, y); a[0].f = (float)y; break; }
    // on at the start of each period; once off, it stays off until the next one
    case F_PWM: {    int32_t per = SECS(a[2].f); if (t[3].i) TICK(); else t[3].i = 1;
                     if (t[0].i >= per) { t[0].i = per && t[0].i - per < per ? t[0].i - per : 0; t[1].i = 0; }
                     if (a[1].f < 100 && (float)t[0].i >= a[1].f / 100 * (float)per) t[1].i = 1;
                     a[0].i = a[1].f >= 100 || !t[1].i; break; }
    case F_SMOOTH: { double y = t[3].i ? get_d(t + 1) : a[1].f, dt = s->g[0].f; t[3].i = 1; TICK();
                     y += a[2].f > 0 ? (a[1].f - y) * dt / (a[2].f + dt) : a[1].f - y; put_d(t + 1, y); a[0].f = (float)y; break; }
    case F_STALE:    if (!t[3].i || t[1].f != a[1].f) { t[3].i = 1; t[1].f = a[1].f; t[0].i = 0; } else TICK(); a[0].i = t[0].i >= SECS(a[2].f); break;
    // adds a second when a full second passes while running: exact on average, and nothing to remember but the total
    case F_RUNHOURS: { cell_t *h = &s->g[a[0].i]; int32_t n = (int32_t)(s->up_ms / 1000 - (s->up_ms - ms) / 1000);
                     if (a[1].i && h->i < INT32_MAX - n) h->i += n;
                     a[0].f = (float)h->i / 3600.0f; break; }
    case F_UPTIME:   a[0].i = (int32_t)(s->up_ms / 1000); break;
  }
}

// Runs from pc until END or the return of function f. False = fault.
static bool run(script_inst_t *s, int pc, int f, int ms) {
  const script_prog_t *p = s->p; cell_t *g = s->g, *sp = s_st, *fp = s_st;   // sp: first free place
  struct { int pc; cell_t *fp; } calls[MAX_CALLS]; int nc = 0;
  char b[24]; const char *why = NULL;
  if (f >= 0) { pc = p->funcs[f].pc; if (p->funcs[f].nlocals + p->funcs[f].depth > STACK) { why = "the script needs too much memory"; goto fault; } sp += p->funcs[f].nlocals; }
  for (;;) {
    if (++s->ops > SCRIPT_LOOP_OPS) { why = "it takes too long; look for a loop that does not end"; goto fault; }
    uint32_t w = p->code[pc++]; int a = (int)(w >> 8);
    switch ((op_t)(w & 0xff)) {
      case O_CONST: *sp++ = p->consts[a]; break;
      case O_PUSH:  (sp++)->i = a; break;
      case O_LDG:   *sp++ = g[a]; break;
      case O_STG:   g[a] = *--sp; break;
      case O_LDL:   *sp++ = fp[a]; break;
      case O_STL:   fp[a] = *--sp; break;
      case O_LDX:   if ((uint32_t)sp[-1].i >= (uint32_t)(a >> 12)) goto range; sp[-1] = g[(a & 0xfff) + sp[-1].i]; break;
      case O_STX:   if ((uint32_t)sp[-2].i >= (uint32_t)(a >> 12)) goto range; g[(a & 0xfff) + sp[-2].i] = sp[-1]; sp -= 2; break;
      case O_DUP:   *sp = sp[-1]; sp++; break;
      case O_POP:   sp--; break;
      case O_I2F:   sp[-1].f = (float)sp[-1].i; break;
      case O_I2F2:  sp[-1 - a].f = (float)sp[-1 - a].i; break;
      case O_F2I:   sp[-1].i = to_int(sp[-1].f); break;
      case O_I2B:   sp[-1].i = sp[-1].i != 0; break;
      case O_F2B:   sp[-1].i = sp[-1].f != 0; break;
#define BI(x) sp--; { uint32_t l = (uint32_t)sp[-1].i, r = (uint32_t)sp[0].i; (void)l; (void)r; sp[-1].i = (int32_t)(x); } break
#define BF(x) sp--; { float l = sp[-1].f, r = sp[0].f; sp[-1].f = fin(x); } break
#define BC(m, x) sp--; sp[-1].i = sp[-1].m x sp[0].m; break
      case O_ADDI: BI(l + r);
      case O_SUBI: BI(l - r);
      case O_MULI: BI(l * r);
      case O_DIVI: sp--; { int32_t l = sp[-1].i, r = sp[0].i; sp[-1].i = r == 0 ? 0 : r == -1 ? (int32_t)-(uint32_t)l : l / r; } break;
      case O_MODI: sp--; { int32_t l = sp[-1].i, r = sp[0].i; sp[-1].i = r == 0 || r == -1 ? 0 : l % r; } break;
      case O_NEGI: sp[-1].i = (int32_t)-(uint32_t)sp[-1].i; break;
      case O_ADDF: BF(l + r);
      case O_SUBF: BF(l - r);
      case O_MULF: BF(l * r);
      case O_DIVF: BF(r != 0 ? l / r : 0);
      case O_MODF: BF(r != 0 ? fmodf(l, r) : 0);
      case O_NEGF: sp[-1].f = -sp[-1].f; break;
      case O_LTI: BC(i, <);
      case O_LEI: BC(i, <=);
      case O_EQI: BC(i, ==);
      case O_LTF: sp--; sp[-1].i = sp[-1].f <  sp[0].f; break;
      case O_LEF: sp--; sp[-1].i = sp[-1].f <= sp[0].f; break;
      case O_EQF: sp--; sp[-1].i = sp[-1].f == sp[0].f; break;
      case O_NOT:  sp[-1].i = !sp[-1].i; break;
      case O_SWAP: { cell_t t = sp[-1]; sp[-1] = sp[-2]; sp[-2] = t; break; }
      case O_JMP:  pc = a; break;
      case O_JZ:   if (!(--sp)->i) pc = a; break;
      case O_JNZ:  if ((--sp)->i) pc = a; break;
      case O_CALL: {
        const func_t *fn = &p->funcs[a]; cell_t *base = sp - fn->nargs;
        if (nc >= MAX_CALLS || base + fn->nlocals + fn->depth > s_st + STACK) { why = "too many function calls inside each other"; goto fault; }
        calls[nc].pc = pc; calls[nc++].fp = fp; fp = base; sp = base + fn->nlocals; pc = fn->pc; break;
      }
      case O_RET:  if (!nc) return true; sp = fp; pc = calls[--nc].pc; fp = calls[nc].fp; break;
      case O_RETV: { cell_t v = sp[-1]; if (!nc) return true; sp = fp; *sp++ = v; pc = calls[--nc].pc; fp = calls[nc].fp; break; }
      case O_FN:
        if (a == 254) { sp--; if ((uint32_t)sp[-1].i >= (uint32_t)sp[0].i) goto range; break; }     // place in an array of timers
        if (a == 255) { sp--; sp[-1].i = sp[0].i + TIMER_CELLS * sp[-1].i; break; }
        if (a == 253) { sp--; sp[-1].i += sp[0].i; break; }                                          // the same for ints
        { int n = (int)strlen(FN[a & 127].args); builtin(s, a, sp - n, ms); sp += (FN[a & 127].ret == 'v' ? 0 : 1) - n; } break;
      case O_PRS: put(s, p->text + a); break;
      case O_PRI: snprintf(b, sizeof b, "%ld", (long)(--sp)->i); put(s, b); break;
      case O_PRF: snprintf(b, sizeof b, "%.6g", (double)(--sp)->f); put(s, b); break;
      case O_PRB: put(s, (--sp)->i ? "true" : "false"); break;
      case O_PRN: put(s, "\n"); break;
      case O_END: return true;
      default: why = "internal error"; goto fault;
    }
  }
range: why = "a place outside the array was used";
fault:
  snprintf(s->fault, sizeof s->fault, "%s", why);
  s->fault_line = p->line[pc > 0 ? pc - 1 : 0];
  return false;
}

void script_run(script_inst_t *s, slot_val_t *slots, float dt_s) {
  const script_prog_t *p = s->p; int n = p->nslots - 1, ms = (int)(dt_s * 1000.0f + 0.5f);
  bool ok = !s->fault[0];
  if (ok) {
    s->ops = 0;
    s->g[0].f = dt_s; bool any = false;
    for (int i = 0; i < n; i++) {                          // outputs keep the value the script gave them
      if (p->slots[i].dir == DIR_OUT && s->started) continue;
      cell_t *v = &s->g[p->vars[i].addr], was = *v;      // a script cannot write its inputs: still the last value
      if (p->slots[i].dir == DIR_OUT) { if (p->ty[i] == T_FLOAT) v->f = p->slots[i].def; else v->i = (int32_t)p->slots[i].def; }
      else if (p->ty[i] == T_BOOL) v->i = slots[i].v.b; else if (p->ty[i] == T_INT) v->i = to_int(slots[i].v.f); else v->f = slots[i].v.f;
      s->prev[i] = s->started ? was : *v;
      s->moved[i] = p->ty[i] == T_FLOAT ? s->prev[i].f != v->f : s->prev[i].i != v->i;
      if (p->slots[i].dir != DIR_OUT && s->moved[i]) any = true;
    }
    if (!s->started) {
      s->started = true;
      ok = run(s, p->init_pc, -1, ms);
      for (int i = n, k = 0; i < p->nvars; k += p->vars[i].len ? p->vars[i].len : 1, i++)
        for (int j = 0; s->set && j < (p->vars[i].len ? p->vars[i].len : 1); j++) if (s->set[k + j]) s->g[p->vars[i].addr + j] = s->kept[k + j];
      free(s->set); free(s->kept); s->set = NULL; s->kept = NULL;
      if (ok && p->start >= 0) { s->ops = 0; ok = run(s, 0, p->start, ms); }
      s->ops = 0;
    }
    s->up_ms += ms;
    if (ok && any && p->change >= 0) ok = run(s, 0, p->change, ms);
    if (ok) ok = run(s, 0, p->loop, ms);
    s_scan_ops += s->ops;
    if (ok && s_scan_ops > SCRIPT_SCAN_OPS) { snprintf(s->fault, sizeof s->fault, "all scripts together take too long"); s->fault_line = 0; ok = false; }
  }
  for (int i = 0; i < n; i++) if (p->slots[i].dir == DIR_OUT) {
    const cell_t *v = &s->g[p->vars[i].addr];
    if (p->ty[i] == T_BOOL) slots[i].v.b = ok ? v->i != 0 : p->slots[i].def != 0;
    else slots[i].v.f = !ok ? p->slots[i].def : p->ty[i] == T_INT ? (float)v->i : v->f;
  }
  slots[n].v.b = !ok;
}
const char *script_fault(const script_inst_t *s, int *line) { if (line) *line = s->fault_line; return s->fault; }
int script_ops(const script_inst_t *s) { return s->ops; }

int script_var_count(const script_prog_t *p) { return p->nvars; }
script_var_t script_var(const script_prog_t *p, int i) { const var_t *v = &p->vars[i]; return (script_var_t){ v->name, "vbift"[v->type], v->len, v->retain }; }
double script_get(const script_inst_t *s, int i, int k) {
  const var_t *v = &s->p->vars[i]; const cell_t *c = &s->g[v->addr + (v->type == T_TIMER ? TIMER_CELLS * k : k)];
  if (s->set && i >= s->p->nslots - 1) {           // a value to retain, waiting for the first run
    int at = k; for (int j = s->p->nslots - 1; j < i; j++) at += s->p->vars[j].len ? s->p->vars[j].len : 1;
    if (s->set[at]) c = &s->kept[at];
  }
  return v->type == T_FLOAT ? (double)c->f : v->type == T_TIMER ? c->i / 1000.0 : (double)c->i;
}
void script_set(script_inst_t *s, int i, int k, double x) {
  const script_prog_t *p = s->p; int n = p->nslots - 1, at = 0, all = 0;
  if (s->started || i < n || i >= p->nvars || k < 0 || k >= (p->vars[i].len ? p->vars[i].len : 1) || !isfinite(x)) return;
  for (int j = n; j < p->nvars; j++) { if (j == i) at = all; all += p->vars[j].len ? p->vars[j].len : 1; }
  if (!s->set) { s->set = calloc((size_t)all, 1); s->kept = calloc((size_t)all, sizeof *s->kept); }
  if (!s->set || !s->kept) { free(s->set); free(s->kept); s->set = NULL; s->kept = NULL; return; }
  if (p->vars[i].type == T_FLOAT) s->kept[at + k].f = fin((float)x);
  else s->kept[at + k].i = p->vars[i].type == T_BOOL ? x != 0 : fabs(x) < 2147483648.0 ? (int32_t)x : 0;
  s->set[at + k] = 1;
}
