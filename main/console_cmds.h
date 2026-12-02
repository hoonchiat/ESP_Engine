// console_cmds.h - register the wifi_* REPL commands.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Register all wifi_* console commands with esp_console.
void console_register_commands(void);

#ifdef __cplusplus
}
#endif
