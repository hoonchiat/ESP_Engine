// Toolchain smoke test for the native Windows port.
//
// Builds the portable expression evaluator (main/expr.c) with the host C compiler
// and checks a handful of formulas + limit guards, including the 4th input W and
// the tunable params a..d (v1.8.3). This proves the compiler and build invocation
// work, and that the portable core gives the same results on Windows as on the ESP
// targets.
#include <stdio.h>
#include <math.h>
#include "expr.h"

static int check(const char *src, const float *params,
                 float x, float y, float z, float w, float want)
{
    char err[96];
    int col = -1;
    expr_program_t *p = expr_compile(src, params, err, sizeof(err), &col);
    if (!p) {
        printf("FAIL  compile \"%s\": %s (col %d)\n", src, err, col);
        return 1;
    }
    float got = expr_eval(p, x, y, z, w);
    expr_free(p);
    int ok = fabsf(got - want) < 1e-4f;
    printf("%s  \"%s\"  (x=%.3g y=%.3g z=%.3g w=%.3g) -> %.6g  (want %.6g)\n",
           ok ? "ok  " : "FAIL", src, x, y, z, w, got, want);
    return ok ? 0 : 1;
}

int main(void)
{
    int fails = 0;
    const float P[EXPR_NPARAMS] = { 2.0f, 10.0f, 0.0f, 0.0f };  // a=2, b=10, c=0, d=0

    fails += check("x*y + z",          NULL, 3, 4, 5, 0, 17.0f);
    fails += check("(x+y+z)/3",        NULL, 3, 6, 9, 0, 6.0f);
    fails += check("clamp(x, 0, 100)", NULL, 150, 0, 0, 0, 100.0f);
    fails += check("if(x > y, x, y)",  NULL, 3, 9, 0, 0, 9.0f);
    fails += check("x*9/5 + 32",       NULL, 100, 0, 0, 0, 212.0f);  // C -> F
    fails += check("sqrt(x*x + y*y)",  NULL, 3, 4, 0, 0, 5.0f);      // hypot
    fails += check("min(x, y)",        NULL, 7, 2, 0, 0, 2.0f);
    fails += check("1 / 0",            NULL, 0, 0, 0, 0, 0.0f);      // div-by-zero guard -> 0
    fails += check("sqrt(0 - 1)",      NULL, 0, 0, 0, 0, 0.0f);      // sqrt(<0) guard -> 0
    // 4th input W + tunable params a..d (v1.8.3)
    fails += check("x*y + z*w",        NULL, 3, 4, 5, 2, 22.0f);     // W input
    fails += check("if(x > y, a, b)",  P,    9, 3, 0, 0, 2.0f);      // param a=2 selected
    fails += check("a*x + b",          P,    5, 0, 0, 0, 20.0f);     // 2*5 + 10
    fails += check("w",                NULL, 0, 0, 0, 7, 7.0f);      // bare W input

    printf("\n%s (%d failure%s)\n",
           fails ? "SMOKE FAILED" : "SMOKE PASSED",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
