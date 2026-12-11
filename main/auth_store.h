// auth_store.h - shared device/cluster bearer token (v1.7).
//
// A single token gates the state-changing HTTP endpoints. When no token is set the
// API is OPEN (first-run / existing deployments keep working); once a token is
// provisioned (serial console `auth set`, or the batch flasher) it is REQUIRED on
// writes. Peer units present the SAME token as a shared "cluster key" on their
// device-to-device writes, so a fleet flashed with one token interoperates.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#define AUTH_TOKEN_MAXLEN  64
#define AUTH_TOKEN_MINLEN  8     // shorter non-empty tokens are rejected
#define AUTH_TOKEN_MINUNIQ 4     // reject tokens with fewer distinct characters (e.g. "aaaaaaaa")

// Load the stored token from NVS into the RAM cache. Call once at boot (after NVS init).
void auth_store_init(void);

// Returns a short, human-readable reason a token is too weak to accept (too short,
// too long, or too few distinct characters), or NULL if it is acceptable. An empty
// token ("" / NULL) returns NULL (callers treat empty as "clear"). Used by `auth set`
// (serial console + batch flasher) to refuse trivially weak cluster keys.
const char *auth_weak_reason(const char *token);

// True if a token is configured (auth enforced on writes). False => endpoints open.
bool auth_enabled(void);

// Copy the current token into out (NUL-terminated). Returns its length (0 if none).
size_t auth_get(char *out, size_t out_len);

// True if auth is disabled (no token) OR presented matches the stored token.
bool auth_match(const char *presented);

// Store a new token (<= AUTH_TOKEN_MAXLEN); "" / NULL clears it (disables auth).
esp_err_t auth_set(const char *token);

// Clear the stored token (disables auth).
esp_err_t auth_clear(void);
