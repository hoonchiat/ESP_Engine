// Phase-1 toolchain smoke test for the native Windows port (v1.8.1).
//
// Builds the portable expression evaluator (main/expr.c) with MSVC and checks a
// handful of formulas + limit guards. This proves the compiler and build
// invocation work, and that the portable core gives the same results on Windows
// as on the ESP targets, before the shim layer and the full soft-controller land.
#include <stdio.h>
#include <math.h>
#include "expr.h"

static int check(const char *src, float x, float y, float z, float want)
{
    char err[96];
    int col = -1;
    expr_program_t *p = expr_compile(src, err, sizeof(err), &col);
    if (!p) {
        printf("FAIL  compile \"%s\": %s (col %d)\n", src, err, col);
        return 1;
    }
    float got = expr_eval(p, x, y, z);
    expr_free(p);
    int ok = fabsf(got - want) < 1e-4f;
    printf("%s  \"%s\"  (x=%.3g y=%.3g z=%.3g) -> %.6g  (want %.6g)\n",
           ok ? "ok  " : "FAIL", src, x, y, z, got, want);
    return ok ? 0 : 1;
}

int main(void)
{
    int fails = 0;
    fails += check("x*y + z",          3, 4, 5, 17.0f);
    fails += check("(x+y+z)/3",        3, 6, 9, 6.0f);
    fails += check("clamp(x, 0, 100)", 150, 0, 0, 100.0f);
    fails += check("if(x > y, x, y)",  3, 9, 0, 9.0f);
    fails += check("x*9/5 + 32",       100, 0, 0, 212.0f);   // C -> F
    fails += check("sqrt(x*x + y*y)",  3, 4, 0, 5.0f);       // hypot
    fails += check("min(x, y)",        7, 2, 0, 2.0f);
    fails += check("1 / 0",            0, 0, 0, 0.0f);        // div-by-zero guard -> 0
    fails += check("sqrt(0 - 1)",      0, 0, 0, 0.0f);       // sqrt(<0) guard -> 0

    printf("\n%s (%d failure%s)\n",
           fails ? "SMOKE FAILED" : "SMOKE PASSED",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
