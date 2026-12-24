// expr.h - tiny, dependency-free math-expression compiler + evaluator.
//
// Compiles a user-typed formula over four variables X, Y, Z, W (plus four
// tunable constants a, b, c, d) into a compact RPN program ONCE, then evaluates
// it many times with no allocation and a fixed-depth stack (safe to run from the
// control scan). Used by the Formula object. See docs/v1/reports/"v1.8.0 formula object
// scope.md".
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXPR_MAX_SRC    128   // max source length in chars (excluding NUL)
#define EXPR_MAX_TOKENS 64    // max compiled RPN tokens
#define EXPR_STACK_MAX  32    // evaluation stack depth (also compile-time cap)
#define EXPR_NPARAMS    4     // tunable constants a, b, c, d

typedef struct expr_program expr_program_t;   // opaque; heap-allocated by expr_compile

// Compile `src` into a program. Variables X/Y/Z/W (case-insensitive), constants
// pi/e, tunable params a/b/c/d, operators + - * / % ^ and comparisons
// < > <= >= == != (yield 1/0), and the functions documented in the scope.
// `params` points to EXPR_NPARAMS floats supplying a,b,c,d, substituted as
// constants at compile time; if `params` is NULL, a/b/c/d are rejected as
// unknown names. On success returns a malloc'd program (free with expr_free).
// On failure returns NULL and, if err != NULL, writes a human-readable reason;
// if errcol != NULL, the 1-based column of the problem.
expr_program_t *expr_compile(const char *src, const float *params, char *err, size_t errlen, int *errcol);

// Evaluate with the four inputs. Deterministic, no allocation, bounded stack.
// Every math edge is guarded (div/mod by 0 -> 0, domain errors -> NaN or clamp);
// a non-finite result is left for the engine's scan-level backstop to zero.
float expr_eval(const expr_program_t *p, float x, float y, float z, float w);

void expr_free(expr_program_t *p);

#ifdef __cplusplus
}
#endif
