// nvs_win.c - file-backed key/value store standing in for ESP-IDF NVS.
//
// All namespaces live in one in-memory table, loaded once from and committed to
//   %LOCALAPPDATA%\ESP_Engine\nvs.dat
// (falls back to %TEMP% then the cwd). Semantics the engine relies on:
//   - nvs_open(NVS_READONLY) of a namespace with no entries -> ESP_ERR_NVS_NOT_FOUND
//   - nvs_get_* with out==NULL fills *length with the stored size (size probe)
//   - nvs_get_* with *length too small -> ESP_ERR_NVS_INVALID_LENGTH
//   - strings are stored with their trailing NUL (length includes it)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <windows.h>

#include "nvs.h"
#include "nvs_flash.h"

#define NVS_MAX_ENTRIES 256
#define NVS_NS_MAX      16    // namespace/key names are <=15 chars in NVS
#define NVS_KEY_MAX     16
#define NVS_HANDLES     16

typedef struct {
    char     ns[NVS_NS_MAX];
    char     key[NVS_KEY_MAX];
    uint8_t *data;
    uint32_t len;
} nvs_entry_t;

typedef struct {
    char ns[NVS_NS_MAX];
    int  mode;
    int  used;
} nvs_slot_t;

static nvs_entry_t      s_entries[NVS_MAX_ENTRIES];
static int              s_count = 0;
static int              s_loaded = 0;
static nvs_slot_t       s_handles[NVS_HANDLES];
static CRITICAL_SECTION s_lock;
static int              s_lock_init = 0;

static void ensure_lock(void) {
    if (!s_lock_init) { InitializeCriticalSection(&s_lock); s_lock_init = 1; }
}

// ---- store file path -----------------------------------------------------
static void store_dir(char *out, size_t n) {
    const char *b = getenv("LOCALAPPDATA");
    if (!b) b = getenv("TEMP");
    if (!b) b = ".";
    snprintf(out, n, "%s\\ESP_Engine", b);
}
static void store_path(char *out, size_t n) {
    char d[512];
    store_dir(d, sizeof d);
    CreateDirectoryA(d, NULL);
    snprintf(out, n, "%s\\nvs.dat", d);
}

// ---- persistence ---------------------------------------------------------
// Format: [u32 count] then per entry: [u8 nslen][ns][u8 keylen][key][u32 datalen][data]
static void store_load(void) {
    if (s_loaded) return;
    s_loaded = 1;
    char path[600];
    store_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint32_t n = 0;
    if (fread(&n, 4, 1, f) != 1) { fclose(f); return; }
    for (uint32_t i = 0; i < n && s_count < NVS_MAX_ENTRIES; i++) {
        uint8_t nl = 0, kl = 0;
        uint32_t dl = 0;
        if (fread(&nl, 1, 1, f) != 1) break;
        char ns[NVS_NS_MAX] = {0};
        if (nl >= NVS_NS_MAX) nl = NVS_NS_MAX - 1;
        if (fread(ns, 1, nl, f) != nl) break;
        ns[nl] = 0;
        if (fread(&kl, 1, 1, f) != 1) break;
        char key[NVS_KEY_MAX] = {0};
        if (kl >= NVS_KEY_MAX) kl = NVS_KEY_MAX - 1;
        if (fread(key, 1, kl, f) != kl) break;
        key[kl] = 0;
        if (fread(&dl, 4, 1, f) != 1) break;
        if (dl > 16u * 1024 * 1024) break;   // sanity cap: reject a corrupted/tampered store entry
        uint8_t *d = (uint8_t *)malloc(dl ? dl : 1);
        if (!d) break;
        if (dl && fread(d, 1, dl, f) != dl) { free(d); break; }
        memcpy(s_entries[s_count].ns, ns, sizeof ns);
        memcpy(s_entries[s_count].key, key, sizeof key);
        s_entries[s_count].data = d;
        s_entries[s_count].len = dl;
        s_count++;
    }
    fclose(f);
}
// Writes a new file and then swaps it in: a full disk or a power cut leaves the old one whole.
static bool store_save(void) {
    char path[600], tmp[608];
    store_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    uint32_t n = (uint32_t)s_count;
    fwrite(&n, 4, 1, f);
    for (int i = 0; i < s_count; i++) {
        uint8_t nl = (uint8_t)strlen(s_entries[i].ns);
        uint8_t kl = (uint8_t)strlen(s_entries[i].key);
        uint32_t dl = s_entries[i].len;
        fwrite(&nl, 1, 1, f); fwrite(s_entries[i].ns, 1, nl, f);
        fwrite(&kl, 1, 1, f); fwrite(s_entries[i].key, 1, kl, f);
        fwrite(&dl, 4, 1, f); if (dl) fwrite(s_entries[i].data, 1, dl, f);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    return ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// ---- table helpers (call under s_lock) -----------------------------------
static nvs_entry_t *find_entry(const char *ns, const char *key) {
    for (int i = 0; i < s_count; i++)
        if (!strcmp(s_entries[i].ns, ns) && !strcmp(s_entries[i].key, key))
            return &s_entries[i];
    return NULL;
}
static int ns_has_entries(const char *ns) {
    for (int i = 0; i < s_count; i++)
        if (!strcmp(s_entries[i].ns, ns)) return 1;
    return 0;
}
static esp_err_t put_entry(const char *ns, const char *key, const void *data, uint32_t len) {
    nvs_entry_t *e = find_entry(ns, key);
    if (!e) {
        if (s_count >= NVS_MAX_ENTRIES) return ESP_ERR_NO_MEM;
        e = &s_entries[s_count++];
        strncpy(e->ns, ns, NVS_NS_MAX - 1);   e->ns[NVS_NS_MAX - 1] = 0;
        strncpy(e->key, key, NVS_KEY_MAX - 1); e->key[NVS_KEY_MAX - 1] = 0;
        e->data = NULL; e->len = 0;
    }
    uint8_t *nd = (uint8_t *)malloc(len ? len : 1);
    if (!nd) return ESP_ERR_NO_MEM;
    if (len) memcpy(nd, data, len);
    free(e->data);
    e->data = nd;
    e->len = len;
    return ESP_OK;
}
static const char *handle_ns(nvs_handle_t h) {
    int i = (int)h - 1;
    if (i < 0 || i >= NVS_HANDLES || !s_handles[i].used) return NULL;
    return s_handles[i].ns;
}

// ---- flash init / erase --------------------------------------------------
esp_err_t nvs_flash_init(void) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    store_load();
    LeaveCriticalSection(&s_lock);
    return ESP_OK;
}
esp_err_t nvs_flash_erase(void) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    for (int i = 0; i < s_count; i++) { free(s_entries[i].data); s_entries[i].data = NULL; }
    s_count = 0;
    char path[600]; store_path(path, sizeof path);
    DeleteFileA(path);
    LeaveCriticalSection(&s_lock);
    return ESP_OK;
}

// ---- open / close / commit ----------------------------------------------
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    store_load();
    if (mode == NVS_READONLY && !ns_has_entries(ns)) {
        LeaveCriticalSection(&s_lock);
        return ESP_ERR_NVS_NOT_FOUND;   // IDF returns NOT_FOUND opening a missing ns read-only
    }
    int slot = -1;
    for (int i = 0; i < NVS_HANDLES; i++) if (!s_handles[i].used) { slot = i; break; }
    if (slot < 0) { LeaveCriticalSection(&s_lock); return ESP_ERR_NO_MEM; }
    strncpy(s_handles[slot].ns, ns, NVS_NS_MAX - 1);
    s_handles[slot].ns[NVS_NS_MAX - 1] = 0;
    s_handles[slot].mode = mode;
    s_handles[slot].used = 1;
    *out = (nvs_handle_t)(slot + 1);
    LeaveCriticalSection(&s_lock);
    return ESP_OK;
}
void nvs_close(nvs_handle_t h) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    int i = (int)h - 1;
    if (i >= 0 && i < NVS_HANDLES) s_handles[i].used = 0;
    LeaveCriticalSection(&s_lock);
}
esp_err_t nvs_commit(nvs_handle_t h) {
    (void)h;
    ensure_lock();
    EnterCriticalSection(&s_lock);
    bool ok = store_save();
    LeaveCriticalSection(&s_lock);
    return ok ? ESP_OK : ESP_FAIL;
}

// ---- get / set -----------------------------------------------------------
static esp_err_t get_common(nvs_handle_t h, const char *key, void *out, size_t *length) {
    const char *ns = handle_ns(h);
    if (!ns) return ESP_ERR_INVALID_ARG;
    nvs_entry_t *e = find_entry(ns, key);
    if (!e) return ESP_ERR_NVS_NOT_FOUND;
    if (out == NULL) { if (length) *length = e->len; return ESP_OK; }      // size probe
    if (!length || *length < e->len) { if (length) *length = e->len; return ESP_ERR_NVS_INVALID_LENGTH; }
    memcpy(out, e->data, e->len);
    *length = e->len;
    return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *length) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    esp_err_t r = get_common(h, key, out, length);
    LeaveCriticalSection(&s_lock);
    return r;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *length) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    esp_err_t r = get_common(h, key, out, length);
    LeaveCriticalSection(&s_lock);
    return r;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    const char *ns = handle_ns(h);
    esp_err_t r = ns ? put_entry(ns, key, value, (uint32_t)strlen(value) + 1) : ESP_ERR_INVALID_ARG;
    LeaveCriticalSection(&s_lock);
    return r;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t length) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    const char *ns = handle_ns(h);
    esp_err_t r = ns ? put_entry(ns, key, value, (uint32_t)length) : ESP_ERR_INVALID_ARG;
    LeaveCriticalSection(&s_lock);
    return r;
}

// ---- erase ---------------------------------------------------------------
static void remove_index(int idx) {
    free(s_entries[idx].data);
    for (int j = idx; j < s_count - 1; j++) s_entries[j] = s_entries[j + 1];
    s_count--;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    const char *ns = handle_ns(h);
    if (!ns) { LeaveCriticalSection(&s_lock); return ESP_ERR_INVALID_ARG; }
    for (int i = 0; i < s_count; i++)
        if (!strcmp(s_entries[i].ns, ns) && !strcmp(s_entries[i].key, key)) {
            remove_index(i);
            LeaveCriticalSection(&s_lock);
            return ESP_OK;
        }
    LeaveCriticalSection(&s_lock);
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_erase_all(nvs_handle_t h) {
    ensure_lock();
    EnterCriticalSection(&s_lock);
    const char *ns = handle_ns(h);
    if (!ns) { LeaveCriticalSection(&s_lock); return ESP_ERR_INVALID_ARG; }
    for (int i = s_count - 1; i >= 0; i--)
        if (!strcmp(s_entries[i].ns, ns)) remove_index(i);
    LeaveCriticalSection(&s_lock);
    return ESP_OK;
}
