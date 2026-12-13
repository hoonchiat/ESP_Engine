// esp_log.h shim - ESP_LOGx -> stdio. Uses the GNU ,##__VA_ARGS__ extension
// (gcc/clang), which this port builds with.
#pragma once

#include <stdio.h>

typedef int esp_log_level_t;
#define ESP_LOG_NONE     0
#define ESP_LOG_ERROR    1
#define ESP_LOG_WARN     2
#define ESP_LOG_INFO     3
#define ESP_LOG_DEBUG    4
#define ESP_LOG_VERBOSE  5

#define ESP_LOGE(tag, fmt, ...) fprintf(stderr, "E (%s) " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) fprintf(stderr, "W (%s) " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) fprintf(stdout, "I (%s) " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) ((void)0)
#define ESP_LOGV(tag, fmt, ...) ((void)0)

#define esp_log_level_set(tag, level) ((void)0)
