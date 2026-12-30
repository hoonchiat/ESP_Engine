// ai_relay_win.c - see ai_relay_win.h. The address is fixed, so this cannot be used to reach
// anything else. The key stays in memory for one request and is never written anywhere.
#define _CRT_RAND_S
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <process.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai_relay_win.h"
#include "cJSON.h"
#include "engine.h"             // ESP_ENGINE_VERSION

#define HOST       L"opencode.ai"
#define PATH       L"/inference/openai/v1/chat/completions"
#define MAX_JOBS   4
#define MAX_ANSWER (8u << 20)
#define MAX_MS     600000       // for one answer; a model may think for minutes

typedef struct {
    uint32_t id;
    volatile LONG done;         // set last by the worker; from then on it leaves the job alone
    char  key[256];
    char *body, *out;
    int   status;
    char  error[96];
} job_t;
static job_t *s_jobs[MAX_JOBS]; // only the httpd thread is here

static void drop(int i) { free(s_jobs[i]->body); free(s_jobs[i]->out); free(s_jobs[i]); s_jobs[i] = NULL; }

static const char *why(DWORD e) {
    switch (e) {
    case ERROR_WINHTTP_TIMEOUT:           return "it did not answer in time";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "its address was not found; is this PC online?";
    case ERROR_WINHTTP_CANNOT_CONNECT:    return "no connection; is this PC online?";
    case ERROR_WINHTTP_SECURE_FAILURE:    return "its certificate was not accepted";
    case ERROR_NOT_ENOUGH_MEMORY:         return "out of memory";
    case ERROR_FILE_TOO_LARGE:            return "the answer is too large";
    default:                              return NULL;
    }
}

static bool exchange(job_t *j, HINTERNET rq, ULONGLONG until) {
    wchar_t head[400];
    swprintf(head, sizeof head / sizeof head[0], L"Content-Type: application/json\r\nAuthorization: Bearer %hs", j->key);
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, len = (DWORD)strlen(j->body);    // the key goes nowhere else
    BOOL ok = WinHttpSetOption(rq, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never) &&
              WinHttpSendRequest(rq, head, (DWORD)-1, j->body, len, len, 0) && WinHttpReceiveResponse(rq, NULL);
    DWORD e = GetLastError();
    SecureZeroMemory(head, sizeof head);
    SetLastError(e);
    DWORD status = 0, n = sizeof status;
    if (!ok || !WinHttpQueryHeaders(rq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &n, NULL)) return false;
    size_t have = 0, cap = 65536;
    j->out = malloc(cap);
    for (;;) {
        if (!j->out) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return false; }
        if (!WinHttpReadData(rq, j->out + have, (DWORD)(cap - have - 1), &n)) return false;
        if (!n) break;
        have += n;
        if (GetTickCount64() > until) { SetLastError(ERROR_WINHTTP_TIMEOUT); return false; }
        if (cap - have < 4096) {
            if (cap >= MAX_ANSWER) { SetLastError(ERROR_FILE_TOO_LARGE); return false; }
            char *more = realloc(j->out, cap *= 2);
            if (!more) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return false; }
            j->out = more;
        }
    }
    j->out[have] = '\0';
    j->status = (int)status;
    return true;
}

static unsigned __stdcall worker(void *arg) {
    job_t *j = arg;
    static const wchar_t agent[] = L"ESP_Engine/" ESP_ENGINE_VERSION;
    HINTERNET ses = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0), con = NULL, rq = NULL;
    if (!ses) ses = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);     // before Windows 8.1
    bool ok = ses && WinHttpSetTimeouts(ses, 30000, 30000, 60000, MAX_MS) &&
              (con = WinHttpConnect(ses, HOST, INTERNET_DEFAULT_HTTPS_PORT, 0)) &&
              (rq = WinHttpOpenRequest(con, L"POST", PATH, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) &&
              exchange(j, rq, GetTickCount64() + MAX_MS);
    DWORD e = ok ? 0 : GetLastError();
    if (rq)  WinHttpCloseHandle(rq);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    SecureZeroMemory(j->key, sizeof j->key);
    if (!ok) {
        const char *w = why(e);
        if (w) snprintf(j->error, sizeof j->error, "%s", w);
        else   snprintf(j->error, sizeof j->error, "Windows error %lu", (unsigned long)e);
    }
    InterlockedExchange(&j->done, 1);
    return 0;
}

const char *ai_relay_start(const char *key, const char *body, uint32_t *id) {
    static const char ok[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
    size_t n = strlen(key);
    if (n == 0 || n >= sizeof ((job_t *)0)->key || strspn(key, ok) != n) return "this is not an API key";
    int k = -1;
    for (int i = 0; i < MAX_JOBS && k < 0; i++) if (!s_jobs[i]) k = i;
    for (int i = 0; i < MAX_JOBS && k < 0; i++) if (s_jobs[i]->done) { drop(i); k = i; }      // nobody came for it
    if (k < 0) return "too many AI requests at once; wait for one to finish";
    job_t *j = calloc(1, sizeof *j);
    if (!j || !(j->body = strdup(body))) { free(j); return "out of memory"; }
    unsigned r = 0;
    do { if (rand_s(&r) != 0) r = GetTickCount(); } while (!r);
    j->id = *id = r;
    memcpy(j->key, key, n + 1);
    s_jobs[k] = j;
    HANDLE t = (HANDLE)_beginthreadex(NULL, 0, worker, j, 0, NULL);
    if (!t) { SecureZeroMemory(j->key, sizeof j->key); drop(k); return "could not start the request"; }
    CloseHandle(t);
    return NULL;
}

char *ai_relay_result(uint32_t id) {
    for (int i = 0; i < MAX_JOBS; i++) {
        job_t *j = s_jobs[i];
        if (!j || j->id != id) continue;
        bool done = InterlockedCompareExchange(&j->done, 0, 0) != 0;
        cJSON *r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "done", done);
        if (done) {
            cJSON_AddNumberToObject(r, "status", j->status);
            if (j->status) cJSON_AddStringToObject(r, "body", j->out);
            else           cJSON_AddStringToObject(r, "error", j->error);
            drop(i);
        }
        char *s = cJSON_PrintUnformatted(r);
        cJSON_Delete(r);
        return s;
    }
    return NULL;
}
