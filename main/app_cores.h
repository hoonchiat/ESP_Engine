// app_cores.h - FreeRTOS core assignment for the control engine vs. the network
// stack.
//
// On the ESP32-S3 the real-time scan runs ALONE on
// APP_CPU (core 1) while Wi-Fi / lwIP / httpd / the /ws push task / BACnet share
// PRO_CPU (core 0, where the Wi-Fi task lives by default). A burst of network
// work then can never preempt a scan cycle, so the scan period stays
// deterministic under load.
//
// In the single-core builds (Windows, the AI simulator) both macros resolve to
// tskNO_AFFINITY, so one source serves all of them with no #ifdef at the call sites.
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_FREERTOS_UNICORE
  #define CORE_ENGINE  tskNO_AFFINITY   // single-core: scheduler default
  #define CORE_NET     tskNO_AFFINITY
#else
  #define CORE_ENGINE  1                // APP_CPU: isolated real-time scan
  #define CORE_NET     0                // PRO_CPU: Wi-Fi / lwIP / httpd / ws / BACnet
#endif
