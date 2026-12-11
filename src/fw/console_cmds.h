// frank-amiga (one chip): the bench console's commands (console_cmds.cpp).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void console_cmds_init(void);          // frank_console_add() them all
void console_cmd(const char *line);    // a "~C ...~" no command took
void console_cmds_tick(void);          // the queued keys, at their pace (fw_service)
#ifdef __cplusplus
}
#endif
