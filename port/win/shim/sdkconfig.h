// sdkconfig.h - minimal config for the native Windows build (v1.8.1).
// Only the CONFIG_* symbols the shared sources actually read are defined.
#pragma once

#define CONFIG_IDF_TARGET        "windows"
// One logical scheduler on Windows -> the app_cores.h macros resolve to
// tskNO_AFFINITY (the task-affinity arg is ignored by the Win32 thread shim).
#define CONFIG_FREERTOS_UNICORE  1
