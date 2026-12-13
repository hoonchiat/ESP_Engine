// headless_main.c - Phase-2 proof that the control engine runs on Windows.
//
// Starts the engine, applies a program (a built-in Ramp -> Formula demo, or a
// JSON program file given as argv[1]), then prints live slot values for a few
// seconds so you can watch the scan execute. No web server / BACnet / peer net
// (those link via stubs here); this exercises the scan loop, object evals, the
// Formula expression VM, link resolution, and NVS persistence.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "engine.h"

static const char *BUILTIN_PROGRAM =
    "{\"scan_ms\":100,\"objects\":["
      "{\"id\":1,\"type\":\"Ramp\",\"name\":\"Ramp\",\"order\":0,\"x\":40,\"y\":60,"
        "\"slots\":{\"min\":0,\"max\":100,\"periodMs\":3000,\"mode\":1,\"enable\":true}},"
      "{\"id\":2,\"type\":\"Formula\",\"name\":\"Formula\",\"order\":1,\"x\":240,\"y\":60,"
        "\"slots\":{},\"expr\":\"X*2 + 10\"}"
    "],\"links\":[{\"src\":1,\"srcSlot\":\"out\",\"dst\":2,\"dstSlot\":\"X\"}]}";

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)n, f);
    buf[rd] = '\0';
    fclose(f);
    if (out_len) *out_len = rd;
    return buf;
}

int main(int argc, char **argv) {
    printf("ESP_Engine %s - Windows soft-controller (headless scan test)\n", ESP_ENGINE_VERSION);

    nvs_flash_init();
    engine_init();   // loads any saved program and starts the scan task

    const char *json = BUILTIN_PROGRAM;
    char  *filebuf = NULL;
    size_t len = 0;
    if (argc > 1) {
        filebuf = read_file(argv[1], &len);
        if (filebuf) { json = filebuf; printf("loaded program from %s\n", argv[1]); }
        else         { printf("could not read %s; using built-in demo\n", argv[1]); }
    }
    len = strlen(json);

    char err[200] = {0};
    if (engine_apply_json(json, len, err, sizeof err) != ESP_OK) {
        printf("apply failed: %s\n", err);
        free(filebuf);
        return 1;
    }
    printf("program applied: %d object(s), scan period %u ms\n\n",
           engine_obj_count(), (unsigned)engine_get_scan_ms());

    for (int i = 0; i < 12; i++) {
        vTaskDelay(pdMS_TO_TICKS(300));
        char *live = engine_live_json();
        printf("[t=%4d ms] %s\n", (i + 1) * 300, live ? live : "(null)");
        free(live);
    }

    printf("\nheadless scan test done.\n");
    free(filebuf);
    return 0;
}
