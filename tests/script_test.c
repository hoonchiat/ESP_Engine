// Tests of the script language (main/script.c). Run: tests/run.sh
#include "script.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int bad, n;
static void ok(int c, const char *what) { n++; if (!c) { bad++; printf("FAIL %s\n", what); } }

// Runs `body` in loop() once and compares output x.
static void val(const char *body, double want) {
  char src[1000]; snprintf(src, sizeof src, "output float x; int a[4]; timer t[3]; const int K = 7;\n"
    "int add(int p, int q) { return p + q; }\nint fib(int k) { if (k < 2) return k; return fib(k-1) + fib(k-2); }\nfloat half(float v) { return v / 2; }\n"
    "loop() { %s }", body);
  script_err_t e; script_prog_t *p = script_compile(src, &e); n++;
  if (!p) { bad++; printf("FAIL %s: %d:%d %s\n", body, e.line, e.col, e.msg); return; }
  script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0};
  script_scan_begin(); script_run(s, v, 0.05f);
  if (script_fault(s, NULL)[0] || fabs(v[0].v.f - want) > 1e-4) { bad++; printf("FAIL %s = %g, want %g %s\n", body, v[0].v.f, want, script_fault(s, NULL)); }
  script_delete(s); script_free(p);
}
static void err(const char *src, int line, int col, const char *part) {
  script_err_t e; script_prog_t *p = script_compile(src, &e); n++;
  if (p || e.line != line || e.col != col || !strstr(e.msg, part)) { bad++; printf("FAIL error of <%s>: %s %d:%d %s\n", src, p ? "compiled" : "", e.line, e.col, e.msg); }
  script_free(p);
}
static void fault(const char *src, int line, const char *part) {
  script_err_t e; script_prog_t *p = script_compile(src, &e); n++;
  if (!p) { bad++; printf("FAIL %s: %s\n", src, e.msg); return; }
  script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0}; int l, c; script_slots(p, &c);
  script_scan_begin(); script_run(s, v, 0.05f);
  const char *f = script_fault(s, &l);
  if (!strstr(f, part) || !f[0] || l != line || !v[c-1].v.b) { bad++; printf("FAIL fault of <%s>: line %d %s\n", src, l, f); }
  script_delete(s); script_free(p);
}

static void fuzz(unsigned seed, int rounds) {
  static const char *const W[] = {"input","output","config","retain","const","bool","int","float","timer","void","if","else","for","while","switch","case","default","break","continue","return",
    "true","false","print","dt","start","loop","change","changed","a","b","c","f","min","clamp","on_delay","every","elapsed","scale","(",")","(",")","{","}","{","}","[","]",";",";",",","=","==","!=","<",">=","+","-","*","/","%","&&","||","!","?",":","+=","++","1","2.5","0","\"x\"","100000","3e9"};
  static const char *const SEED[] = {
    "input bool a; config float b = 2; output float c \"doc\"; timer t; int x[5]; retain float r = 1; int f(int k) { return k > 0 ? f(k-1) + 1 : 0; } change() { if (changed(a) || changed(b, 0.5)) r += 1; } start() { r = r + 1; } loop() { for (int i = 0; i < 5; i++) { x[i] += i; if (i == 3) continue; } switch (x[1]) { case 1: c = 2; break; default: c = 3; case 4: c += b; } if (on_delay(t, a, 1.5)) c = f(9); else if (a) c = 1; else c = min(1, b); print(\"v \", c, a); }" };
  srand(seed);
  for (int i = 0; i < rounds; i++) {
    char s[4000]; int len = 0;
    if (i % 3) { strcpy(s, SEED[0]); len = (int)strlen(s);
      for (int k = rand() % 4 + 1; k--;) { int at = rand() % len; const char *w = W[rand() % (sizeof W / sizeof *W)]; int cut = rand() % 8, wl = (int)strlen(w);
        if (rand() % 4) { while (at && s[at - 1] != ' ') at--; for (cut = 0; at + cut < len && s[at + cut] != ' ' && s[at + cut] != ';'; cut++) { } }   // mostly whole words
        if (cut > len - at) cut = len - at;
        memmove(s + at + wl, s + at + cut, (size_t)(len - at - cut + 1)); memcpy(s + at, w, (size_t)wl); len += wl - cut; if (len < 10) break; } }
    else { len = sprintf(s, "int a; float b; bool c; loop() { "); for (int k = rand() % 60; k--;) len += sprintf(s + len, "%s ", W[rand() % (sizeof W / sizeof *W)]); strcpy(s + len, "}"); }
    script_err_t e; script_prog_t *p = script_compile(s, &e);
    if (!p) { if (!e.line || !e.msg[0]) { bad++; printf("FAIL no message for <%s>\n", s); } continue; }
    script_inst_t *t = script_new(p); slot_val_t v[MAX_SLOTS]; memset(v, 0, sizeof v);
    for (int k = 0; k < 3; k++) { script_scan_begin(); script_run(t, v, 0.05f); }
    char log[SCRIPT_LOG + 1]; script_log(t, log, sizeof log);
    script_delete(t); script_free(p); n++;
  }
}

int main(int argc, char **argv) {
  val("x = 1 + 2 * 3;", 7); val("x = (1 + 2) * 3;", 9); val("x = 7 / 2;", 3); val("x = 7 / 2.0;", 3.5); val("x = -7 % 3;", -1); val("x = 10 - 3 - 2;", 5);
  val("x = 5.5 % 2;", 1.5); val("x = 1 / 0;", 0); val("x = 1.0 / 0;", 0); val("x = 3 > 2 ? 1 : 2.5;", 1); val("x = 3 < 2 ? 1 : 2.5;", 2.5); val("x = true ? 2.5 : 1;", 2.5);
  val("x = 1 < 2 && 2 <= 2 && !(3 > 4) && 1 != 2 && 2.0 == 2 ? 1 : 0;", 1); val("x = false || true && false ? 1 : 0;", 0); val("x = true != false ? 1 : 0;", 1);
  val("x = min(3, 2.5);", 2.5); val("x = min(2.5, 3);", 2.5); val("x = max(3, 4);", 4); val("x = clamp(15, 0, 10.5);", 10.5); val("x = clamp(5, 0, 10);", 5); val("x = abs(-3);", 3); val("x = abs(-2.5);", 2.5);
  val("x = scale(5, 0, 10, 4, 20);", 12); val("x = scale(15, 0, 10, 4, 20);", 20); val("x = scale(5, 10, 0, 0, 100);", 50); val("x = sqrt(9);", 3); val("x = sqrt(-1);", 0); val("x = pow(2, 10);", 1024);
  val("x = int(2.9) + int(true);", 3); val("x = round(2.5);", 3); val("x = bool(3) ? 1 : 0;", 1); val("x = K * 2;", 14); val("x = dt;", 0.05);
  val("int s = 0; for (int i = 0; i < 10; i++) { if (i == 3) continue; if (i == 6) break; s += i; } x = s;", 12);
  val("int i = 0; while (true) { i++; if (i < 5) continue; break; } x = i;", 5); val("int s = 0; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { if (j > i) break; s++; } x = s;", 10);
  val("for (int i = 0; i < 4; i++) a[i] = i * i; a[2] += 10; a[1]--; x = a[0] + a[1] + a[2] + a[3];", 23);
  val("int k = 2; if (k == 1) x = 1; else if (k == 2) x = 2; else if (k == 3) x = 3; else x = 4;", 2); val("int k = 9; if (k == 1) x = 1; else if (k == 2) x = 2; else x = 4;", 4); val("if (false) x = 1; else if (false) x = 2; x += 5;", 5);
  const char *sw = "int k = %d; switch (k) { case 1: x = 1; break; case 2: x = 2; case 3: x += 3; break; default: x = 9; case 5: x += 1; }";
  const char *sw2 = "int k = %d; switch (k) { default: x = 9; break; case -1: x = 1; case 2: x += 1; }"; char b[300];
  int w1[] = {10, 1, 5, 3, 10, 1}; for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, sw, i); val(b, w1[i]); }
  snprintf(b, sizeof b, sw2, -1); val(b, 2); snprintf(b, sizeof b, sw2, 2); val(b, 1); snprintf(b, sizeof b, sw2, 3); val(b, 9);
  val("for (int i = 0; i < 3; i++) { switch (i) { case 1: continue; } x += 1; }", 2);
  val("x = add(add(1, 2), 3) + half(5);", 8.5); val("x = fib(12);", 144); val("int x2 = 5; { int x2 = 7; x = x2; } x += x2;", 12); val("return; x = 5;", 0);
  val("x = every(t[1], 0.05) ? 1 : 0;", 1); val("float v = 3; v *= 2; v /= 4; v -= 1; x = v;", 0.5); val("x = 1e3 + .5;", 1000.5); val("/* a \n b */ x = 1; // end\n", 1);
  val("x = 3 - -2;", 5); val("x = 2147483647 + 1 < 0 ? 1 : 0;", 1); val("x = exp(1000);", 0); val("x = ((((((((1))))))));", 1);

  err("loop() { x = 1; }", 1, 10, "not declared"); err("output bool F;\nloop() {\n  F = 1;\n}", 3, 7, "true or false"); err("input float T; loop() { T = 1; }", 1, 25, "input");
  err("config int C; loop() { C++; }", 1, 24, "config"); err("output float x;", 1, 1, "loop()"); err("loop() { if (1) {} }", 1, 14, "true or false"); err("int i; loop() { i = 2.5; }", 1, 21, "int(");
  err("loop() { int a; int a; }", 1, 21, "already"); err("loop() {", 1, 8, "never closed"); err("float y\nloop() {}", 2, 1, "';'"); err("bool min; loop() {}", 1, 6, "word of the language");
  err("loop() { foo(); }", 1, 10, "not declared"); err("float y; loop() { y = foo(); }", 1, 23, "no function"); err("timer t; loop() { t = 1; }", 1, 19, "timer"); err("bool b; loop() { b = on_delay(b, b, 1); }", 1, 31, "needs a timer");
  err("loop() { break; }", 1, 10, "break"); err("loop() { print(\"abc); }", 1, 16, "not closed"); err("bool b; loop() { if (b = true) {} }", 1, 24, "write =="); err("int loop() { return 1; }", 1, 5, "write it as"); err("loop() { float x = max(1); }", 1, 25, "needs more");
  err("start() {} loop() { start(); }", 1, 21, "called by the engine"); err("int a[3]; loop() { a = 1; }", 1, 22, "array"); err("loop() { $ }", 1, 10, "does not belong"); err("output int fault; loop() {}", 1, 12, "word"); err("bool b; loop() { b = 1 + true; }", 1, 24, "numbers"); err("float f(int a) { return; } loop() {}", 1, 18, "needs a value");

  fault("output float x = 5;\nloop() {\n  while (true) { }\n}", 3, "too long"); fault("int a[3]; int i;\nloop() {\n  i = 3;\n  a[i] = 1;\n}", 4, "outside"); fault("int f(int a) { return f(a); }\nloop() { f(1); }", 1, "function calls"); fault("start() { while (true) { } }\nloop() { }", 1, "too long");

  { // slots, start, state between scans, fault outputs
    script_err_t e; script_prog_t *p = script_compile("output float Out = 3 \"What it does\"; input bool In; config int N = 4 \"Count\"; input float T = 21.5;\nretain float hours = 1; float seen; timer t; int runs;\n"
      "start() { seen = hours; Out = 0; }\nloop() { runs++; Out = seen * 100 + runs; hours += 1; if (on_delay(t, In, 0.15)) Out = -1; print(\"r \", runs, \" \", In, \" \", hours); }", &e);
    ok(p != NULL, "compiles"); int c; const slot_def_t *d = script_slots(p, &c);
    ok(c == 5 && !strcmp(d[0].name, "In") && !strcmp(d[1].name, "T") && !strcmp(d[2].name, "N") && !strcmp(d[3].name, "Out") && !strcmp(d[4].name, "fault"), "slot order");
    ok(d[0].dir == DIR_IN && d[2].dir == DIR_CONFIG && d[3].dir == DIR_OUT && d[0].type == VT_BOOL && d[1].def == 21.5f && d[2].def == 4 && script_slot_is_int(p, 2) && !strcmp(script_slot_doc(p, 2), "Count") && !strcmp(script_slot_doc(p, 3), "What it does") && !script_slot_doc(p, 0)[0], "slot details");
    ok(script_var_count(p) == 8 && !strcmp(script_var(p, 4).name, "hours") && script_var(p, 4).retain && script_var(p, 6).type == 't', "variables");
    script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0}; script_set(s, 4, 0, 7.5);
    script_scan_begin(); script_run(s, v, 0.05f); ok(v[3].v.f == 751, "retained value is there in start()");
    script_run(s, v, 0.05f); ok(v[3].v.f == 752, "variables stay between scans"); ok(script_get(s, 4, 0) == 9.5, "script_get");
    v[0].v.b = true; script_run(s, v, 0.05f); script_run(s, v, 0.05f); ok(v[3].v.f == 754, "on_delay waits"); script_run(s, v, 0.05f); ok(v[3].v.f == -1, "on_delay"); ok(fabs(script_get(s, 6, 0) - 0.15) < 1e-6, "timer value");
    char log[600]; script_log(s, log, sizeof log); ok(!strncmp(log, "r 1 false 8.5\nr 2 false", 23), "print"); ok(script_ops(s) > 5, "ops");
    script_delete(s); script_free(p);
  }
  { // off_delay, pulse, rising
    script_err_t e; script_prog_t *p = script_compile("input bool I; output bool A, B, C, D; timer a, b, c, d; loop() { A = off_delay(a, I, 0.1); B = pulse(b, I, 0.1); C = rising(c, I); D = falling(d, I); }", &e);
    ok(p != NULL, e.msg); script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0}; char got[64] = "";
    for (const char *i = "0110000"; *i; i++) { v[0].v.b = *i == '1'; script_run(s, v, 0.05f); int k = v[1].v.b * 8 + v[2].v.b * 4 + v[3].v.b * 2 + v[4].v.b; sprintf(got + strlen(got), "%x", k); }
    ok(!strcmp(got, "0ec9000"), got); script_delete(s); script_free(p);
  }
  { // change() before loop(), and what changed
    script_err_t e; script_prog_t *p = script_compile("input bool A; input float T = 20; input int N; config float C; output int Runs, Which, Moved, Loops;\n"
      "start() { if (changed(A)) Which = 99; }\nchange() { Runs++; Which = 0; if (changed(A)) Which += 1; if (changed(T)) Which += 2; if (changed(N)) Which += 4; if (changed(C)) Which += 8; }\n"
      "loop() { Loops++; if (changed(T, 0.5)) Moved++; if (changed(A)) print(\"A \", Runs); }", &e);
    ok(p != NULL, e.msg); script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0}; char got[200] = "", log[600];
    v[0].v.b = true; v[1].v.f = 21; v[2].v.f = 3;                       // values at the start are no change
    for (int k = 0; k < 9; k++) {
      if (k == 2) v[0].v.b = false;
      if (k == 3) { v[1].v.f = 21.3f; v[3].v.f = 5; }
      if (k == 4) v[1].v.f = 21.6f;                                     // 0.6 from the start: counts as moved
      if (k == 5) { v[1].v.f = 21.9f; v[2].v.f = 3.4f; }                // 0.3 more; the int stays 3
      if (k == 6) { v[0].v.b = true; v[2].v.f = 4; }
      if (k == 7) v[1].v.f = 21;
      script_run(s, v, 0.05f); sprintf(got + strlen(got), "%g:%g:%g ", (double)v[4].v.f, (double)v[5].v.f, (double)v[6].v.f);
    }
    ok(!strcmp(got, "0:0:0 0:0:0 1:1:0 2:10:0 3:2:1 4:2:1 5:5:1 6:2:2 6:2:2 "), got); ok(v[7].v.f == 9, "loop() runs in every scan as well");
    script_log(s, log, sizeof log); ok(!strcmp(log, "A 1\nA 5\n"), "changed() in loop(), after change()"); script_delete(s); script_free(p);
  }
  err("output bool F; loop() { F = changed(F); }", 1, 37, "name of an input"); err("input bool A; bool x; loop() { x = changed(A, 1); }", 1, 45, "true or false"); err("input int N; bool x; loop() { x = changed(N + 1); }", 1, 45, "')'");
  err("void change() { } loop() { change(); }", 1, 28, "called by the engine"); err("int change() { return 1; } loop() { }", 1, 5, "write it as"); err("bool x; loop() { x = changed(5); }", 1, 30, "name of an input");
  fault("input bool A;\nstart() { }\nloop() { while (!changed(A)) { } }", 3, "too long");
  { // many else-ifs, a full-size script and all scripts together
    char *big = malloc(9000); int len = sprintf(big, "int k; loop() { if (k == 0) k = 1;"); for (int i = 0; i < 100; i++) len += sprintf(big + len, " else if (k == %d) k = %d;", i, i + 1); strcpy(big + len, " }");
    script_err_t e; script_prog_t *p = script_compile(big, &e); ok(p != NULL, "100 else if"); script_free(p); free(big);
    p = script_compile("int i; loop() { for (i = 0; i < 1500; i++) { } }", &e); int done = 0; script_scan_begin();
    for (int i = 0; i < 20; i++) { script_inst_t *s = script_new(p); slot_val_t v[MAX_SLOTS] = {0}; script_run(s, v, 0.05f); done += !script_fault(s, NULL)[0]; script_delete(s); }
    ok(done > 4 && done < 20, "limit for all scripts"); script_free(p);
  }
  fuzz(argc > 1 ? (unsigned)atoi(argv[1]) : 1, argc > 2 ? atoi(argv[2]) : 20000);
  printf("%d checks, %d failed\n", n, bad); return bad != 0;
}
