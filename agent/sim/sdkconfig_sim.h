// Force-included for the simulator build. Single-core, like the Windows build.
#pragma once
#define CONFIG_IDF_TARGET "sim"
#define CONFIG_FREERTOS_UNICORE 1
#define ENGINE_SIM 1
