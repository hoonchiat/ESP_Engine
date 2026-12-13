// expr.c - see expr.h. Shunting-yard compile (iterative, fixed stacks -> shallow
// apply-path stack) to RPN, then a fixed-depth stack VM with per-op guards.
#include "expr.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.71828182845904523536
#endif

// ---- opcodes ----------------------------------------------------------------
enum {
    OP_NUM, OP_X, OP_Y, OP_Z, OP_W,                 // push a value
    // binary (pop 2, push 1)
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW,
    OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE,
    OP_MIN, OP_MAX, OP_ATAN2,
    // unary (pop 1, push 1)
    OP_NEG, OP_ABS, OP_SQRT, OP_SIN, OP_COS, OP_TAN,
    OP_ASIN, OP_ACOS, OP_ATAN, OP_EXP, OP_LN, OP_LOG10,
    OP_FLOOR, OP_CEIL, OP_ROUND, OP_SIGN,
    // ternary (pop 3, push 1)
    OP_CLAMP, OP_IF,
    OP__COUNT
};

typedef struct { uint8_t op; float val; } tok_t;   // val used only by OP_NUM
struct expr_program { int n; tok_t code[EXPR_MAX_TOKENS]; };

// stack effect per op: +1 to push, consumed operands counted in compile sim
static int op_arity(uint8_t op) {
    if (op <= OP_W) return 0;
    if (op <= OP_ATAN2) return 2;        // OP_ADD..OP_ATAN2
    if (op <= OP_SIGN)  return 1;        // OP_NEG..OP_SIGN
    return 3;                             // OP_CLAMP, OP_IF
}

// function-name table (looked up when an identifier is followed by '(')
typedef struct { const char *name; uint8_t op; uint8_t argc; } fn_t;
static const fn_t FUNCS[] = {
    {"abs",OP_ABS,1},{"sqrt",OP_SQRT,1},{"sin",OP_SIN,1},{"cos",OP_COS,1},
    {"tan",OP_TAN,1},{"asin",OP_ASIN,1},{"acos",OP_ACOS,1},{"atan",OP_ATAN,1},
    {"exp",OP_EXP,1},{"ln",OP_LN,1},{"log10",OP_LOG10,1},{"floor",OP_FLOOR,1},
    {"ceil",OP_CEIL,1},{"round",OP_ROUND,1},{"sign",OP_SIGN,1},
    {"min",OP_MIN,2},{"max",OP_MAX,2},{"pow",OP_POW,2},{"atan2",OP_ATAN2,2},{"mod",OP_MOD,2},
    {"clamp",OP_CLAMP,3},{"if",OP_IF,3},
};

// ---- compile (shunting-yard) ------------------------------------------------
// operator-stack entry kinds
enum { K_OP, K_LPAREN, K_FUNC };
typedef struct { uint8_t kind; uint8_t op; uint8_t argc; } ostk_t;

static int bin_prec(uint8_t op) {
    switch (op) {
        case OP_LT: case OP_GT: case OP_LE: case OP_GE: case OP_EQ: case OP_NE: return 1;
        case OP_ADD: case OP_SUB: return 2;
        case OP_MUL: case OP_DIV: case OP_MOD: return 3;
        case OP_NEG: return 4;      // unary minus (right-assoc)
        case OP_POW: return 5;      // right-assoc
        default: return 0;
    }
}
static bool right_assoc(uint8_t op) { return op == OP_POW || op == OP_NEG; }

#define FAIL(msg) do { \
    if (err && errlen) { size_t _l = strlen(msg); if (_l >= errlen) { _l = errlen-1; } memcpy(err,(msg),_l); err[_l]=0; } \
    if (errcol) { *errcol = (int)(s - src) + 1; } \
    expr_free(p); return NULL; } while (0)

expr_program_t *expr_compile(const char *src, const float *params, char *err, size_t errlen, int *errcol) {
    if (err && errlen) err[0] = 0;
    if (errcol) *errcol = 0;
    if (!src) return NULL;
    if (strlen(src) > EXPR_MAX_SRC) { if (err&&errlen) snprintf(err,errlen,"formula too long (max %d)",EXPR_MAX_SRC); if(errcol)*errcol=EXPR_MAX_SRC; return NULL; }

    expr_program_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;

    ostk_t ops[EXPR_MAX_TOKENS]; int on = 0;
    const char *s = src;
    bool expect_operand = true;     // true at start and right after an operator / '(' / ','
    int depth = 0, max_depth = 24;

    #define EMIT(OPC, V) do { if (p->n >= EXPR_MAX_TOKENS) { FAIL("formula too complex"); } \
                              p->code[p->n].op=(OPC); p->code[p->n].val=(V); p->n++; } while(0)
    #define PUSHOP(K,O,A) do { if (on >= EXPR_MAX_TOKENS) { FAIL("formula too complex"); } \
                               ops[on].kind=(K); ops[on].op=(O); ops[on].argc=(A); on++; } while(0)

    while (*s) {
        if (isspace((unsigned char)*s)) { s++; continue; }
        char c = *s;

        // ---- number ----
        if (isdigit((unsigned char)c) || (c=='.' && isdigit((unsigned char)s[1]))) {
            char *end; float v = strtof(s, &end);
            if (end == s) FAIL("bad number");
            EMIT(OP_NUM, v); s = end; expect_operand = false; continue;
        }

        // ---- identifier: variable, constant, or function ----
        if (isalpha((unsigned char)c) || c=='_') {
            const char *b = s; while (isalnum((unsigned char)*s) || *s=='_') s++;
            size_t len = (size_t)(s - b);
            char name[16]; if (len >= sizeof name) { s=b; FAIL("name too long"); }
            for (size_t i=0;i<len;i++) { name[i]=(char)tolower((unsigned char)b[i]); } name[len]=0;

            if (len==1 && (name[0]=='x'||name[0]=='y'||name[0]=='z'||name[0]=='w')) {
                uint8_t vop = name[0]=='x'?OP_X : name[0]=='y'?OP_Y : name[0]=='z'?OP_Z : OP_W;
                EMIT(vop, 0); expect_operand=false; continue;
            }
            if (!strcmp(name,"pi")) { EMIT(OP_NUM,(float)M_PI); expect_operand=false; continue; }
            if (!strcmp(name,"e"))  { EMIT(OP_NUM,(float)M_E);  expect_operand=false; continue; }
            // tunable params a,b,c,d -> substituted as constants at compile time
            if (params && len==1 && name[0]>='a' && name[0]<='d') {
                EMIT(OP_NUM, params[name[0]-'a']); expect_operand=false; continue;
            }
            // function: must be followed by '('
            const fn_t *fn=NULL; for (size_t i=0;i<sizeof FUNCS/sizeof FUNCS[0];i++) if(!strcmp(name,FUNCS[i].name)){fn=&FUNCS[i];break;}
            if (!fn) { s=b; FAIL("unknown name"); }
            while (isspace((unsigned char)*s)) s++;
            if (*s != '(') { FAIL("expected '(' after function"); }
            s++;                                   // consume '('
            if (++depth > max_depth) FAIL("formula nested too deep");
            PUSHOP(K_FUNC, fn->op, 1);             // argc counts commas+1
            expect_operand = true; continue;
        }

        // ---- '(' grouping ----
        if (c=='(') { s++; if (++depth>max_depth) { FAIL("formula nested too deep"); } PUSHOP(K_LPAREN,0,0); expect_operand=true; continue; }

        // ---- ',' argument separator ----
        if (c==',') {
            s++;
            while (on>0 && ops[on-1].kind==K_OP) EMIT(ops[--on].op,0);
            if (on==0 || ops[on-1].kind!=K_FUNC) FAIL("unexpected ','");
            ops[on-1].argc++;
            expect_operand=true; continue;
        }

        // ---- ')' ----
        if (c==')') {
            s++;
            while (on>0 && ops[on-1].kind==K_OP) EMIT(ops[--on].op,0);
            if (on==0) FAIL("mismatched ')'");
            ostk_t top = ops[--on];                // the matching paren/func
            depth--;
            if (top.kind==K_FUNC) {
                const fn_t *fn=NULL; for (size_t i=0;i<sizeof FUNCS/sizeof FUNCS[0];i++) if(FUNCS[i].op==top.op){fn=&FUNCS[i];break;}
                if (fn && top.argc != fn->argc) FAIL("wrong number of arguments");
                EMIT(top.op,0);
            }
            expect_operand=false; continue;
        }

        // ---- operators ----
        uint8_t op=0; int adv=1;
        if (c=='+' && expect_operand) { s++; continue; }      // unary plus: no-op
        else if (c=='-' && expect_operand) op=OP_NEG;         // unary minus
        else if (c=='+') op=OP_ADD;
        else if (c=='-') op=OP_SUB;
        else if (c=='*') op=OP_MUL;
        else if (c=='/') op=OP_DIV;
        else if (c=='%') op=OP_MOD;
        else if (c=='^') op=OP_POW;
        else if (c=='<') { if (s[1]=='='){op=OP_LE;adv=2;} else op=OP_LT; }
        else if (c=='>') { if (s[1]=='='){op=OP_GE;adv=2;} else op=OP_GT; }
        else if (c=='=') { if (s[1]=='='){op=OP_EQ;adv=2;} else FAIL("use '==' for equality"); }
        else if (c=='!') { if (s[1]=='='){op=OP_NE;adv=2;} else FAIL("unexpected '!'"); }
        else FAIL("unexpected character");

        if (op!=OP_NEG && expect_operand) FAIL("unexpected operator");
        while (on>0 && ops[on-1].kind==K_OP) {
            uint8_t t=ops[on-1].op; int pt=bin_prec(t), po=bin_prec(op);
            if ((!right_assoc(op) && pt>=po) || (right_assoc(op) && pt>po)) EMIT(ops[--on].op,0);
            else break;
        }
        PUSHOP(K_OP, op, 0);
        s += adv; expect_operand = (op!=0);   // always expect an operand after an operator
    }

    while (on>0) { if (ops[on-1].kind!=K_OP) FAIL("mismatched '('"); EMIT(ops[--on].op,0); }
    if (p->n==0) FAIL("empty formula");

    // validate stack balance + depth without evaluating (so the VM needs no runtime bounds test)
    int d=0;
    for (int i=0;i<p->n;i++) {
        int a=op_arity(p->code[i].op);
        d -= a; if (d<0) { s=src; FAIL("malformed formula"); }
        d += 1; if (d>EXPR_STACK_MAX) { s=src; FAIL("formula too complex"); }
    }
    if (d!=1) { s=src; FAIL("malformed formula"); }
    return p;
}

void expr_free(expr_program_t *p) { free(p); }

// ---- evaluate ---------------------------------------------------------------
float expr_eval(const expr_program_t *p, float x, float y, float z, float w) {
    if (!p || p->n==0) return NAN;
    float st[EXPR_STACK_MAX]; int sp=0;
    for (int i=0;i<p->n;i++) {
        uint8_t op = p->code[i].op;
        switch (op) {
            case OP_NUM: st[sp++]=p->code[i].val; break;
            case OP_X:   st[sp++]=x; break;
            case OP_Y:   st[sp++]=y; break;
            case OP_Z:   st[sp++]=z; break;
            case OP_W:   st[sp++]=w; break;
            // unary
            case OP_NEG:   st[sp-1]=-st[sp-1]; break;
            case OP_ABS:   st[sp-1]=fabsf(st[sp-1]); break;
            case OP_SQRT:  { float a=st[sp-1]; st[sp-1]=(a<0.0f)?0.0f:sqrtf(a); } break;
            case OP_SIN:   st[sp-1]=sinf(st[sp-1]); break;
            case OP_COS:   st[sp-1]=cosf(st[sp-1]); break;
            case OP_TAN:   st[sp-1]=tanf(st[sp-1]); break;
            case OP_ASIN:  { float a=st[sp-1]; a=a<-1?-1:a>1?1:a; st[sp-1]=asinf(a); } break;
            case OP_ACOS:  { float a=st[sp-1]; a=a<-1?-1:a>1?1:a; st[sp-1]=acosf(a); } break;
            case OP_ATAN:  st[sp-1]=atanf(st[sp-1]); break;
            case OP_EXP:   st[sp-1]=expf(st[sp-1]); break;
            case OP_LN:    { float a=st[sp-1]; st[sp-1]=(a<=0.0f)?NAN:logf(a); } break;
            case OP_LOG10: { float a=st[sp-1]; st[sp-1]=(a<=0.0f)?NAN:log10f(a); } break;
            case OP_FLOOR: st[sp-1]=floorf(st[sp-1]); break;
            case OP_CEIL:  st[sp-1]=ceilf(st[sp-1]); break;
            case OP_ROUND: st[sp-1]=roundf(st[sp-1]); break;
            case OP_SIGN:  { float a=st[sp-1]; st[sp-1]=(a>0.0f)-(a<0.0f); } break;
            // binary
            case OP_ADD: sp--; st[sp-1]=st[sp-1]+st[sp]; break;
            case OP_SUB: sp--; st[sp-1]=st[sp-1]-st[sp]; break;
            case OP_MUL: sp--; st[sp-1]=st[sp-1]*st[sp]; break;
            case OP_DIV: sp--; st[sp-1]=(st[sp]==0.0f)?0.0f:st[sp-1]/st[sp]; break;    // /0 -> 0 (matches Div block)
            case OP_MOD: sp--; st[sp-1]=(st[sp]==0.0f)?0.0f:fmodf(st[sp-1],st[sp]); break;
            case OP_POW: sp--; { float a=st[sp-1],b=st[sp]; st[sp-1]=(a<0.0f && b!=floorf(b))?NAN:powf(a,b); } break;
            case OP_LT:  sp--; st[sp-1]=(st[sp-1] <  st[sp])?1.0f:0.0f; break;
            case OP_GT:  sp--; st[sp-1]=(st[sp-1] >  st[sp])?1.0f:0.0f; break;
            case OP_LE:  sp--; st[sp-1]=(st[sp-1] <= st[sp])?1.0f:0.0f; break;
            case OP_GE:  sp--; st[sp-1]=(st[sp-1] >= st[sp])?1.0f:0.0f; break;
            case OP_EQ:  sp--; st[sp-1]=(st[sp-1] == st[sp])?1.0f:0.0f; break;
            case OP_NE:  sp--; st[sp-1]=(st[sp-1] != st[sp])?1.0f:0.0f; break;
            case OP_MIN: sp--; st[sp-1]=fminf(st[sp-1],st[sp]); break;
            case OP_MAX: sp--; st[sp-1]=fmaxf(st[sp-1],st[sp]); break;
            case OP_ATAN2: sp--; st[sp-1]=atan2f(st[sp-1],st[sp]); break;
            // ternary
            case OP_CLAMP: sp-=2; { float v=st[sp-1],lo=st[sp],hi=st[sp+1]; st[sp-1]=fminf(fmaxf(v,lo),hi); } break;
            case OP_IF:    sp-=2; { float c=st[sp-1],a=st[sp],b=st[sp+1]; st[sp-1]=(c!=0.0f)?a:b; } break;
            default: return NAN;
        }
    }
    return (sp==1) ? st[0] : NAN;
}
