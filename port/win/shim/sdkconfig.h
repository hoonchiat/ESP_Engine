// sdkconfig.h - minimal config for the native Windows build (v1.8.2).
// Only the CONFIG_* symbols the shared sources actually read are defined.
#pragma once

#define CONFIG_IDF_TARGET        "windows"
// One logical scheduler on Windows -> the app_cores.h macros resolve to
// tskNO_AFFINITY (the task-affinity arg is ignored by the Win32 thread shim).
#define CONFIG_FREERTOS_UNICORE  1

// Host soft-controller marker. The shared sources are built for a PC that
// simulates all peripherals, so objects.c selects a chip-agnostic UNION of every
// supported board's valid GPIO/ADC pins -- a program or user-library group backed
// up from ANY chip (C6/WROOM/S3) restores and runs unchanged. No ESP target ever
// defines this, so all three firmware builds are byte-identical.
#define ESP_ENGINE_HOST_PORT     1
