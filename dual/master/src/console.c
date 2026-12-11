/*
 * frank-amiga — line console on the master's UART0.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Every command answers with a final line starting "OK" or "ERR" so a host
 * script can wait for completion without knowing the command's output.
 */
#include "console.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#define LINE_MAX 256
#define ARGS_MAX 12

static void run_line(const console_cmd_t *cmds, char *line) {
    char *argv[ARGS_MAX];
    int argc = 0;
    /* Words, or "quoted strings" (file names with spaces). */
    for (char *p = line; *p && argc < ARGS_MAX;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *end;
        if (*p == '"') {
            argv[argc++] = ++p;
            end = strchr(p, '"');
        } else {
            argv[argc++] = p;
            end = p + strcspn(p, " \t");
        }
        if (!end || !*end) break;
        *end = 0;
        p = end + 1;
    }
    if (!argc)
        return;
    if (!strcmp(argv[0], "help")) {
        for (const console_cmd_t *c = cmds; c->name; c++)
            printf("  %-8s %s\n", c->name, c->help);
        printf("OK\n");
        return;
    }
    for (const console_cmd_t *c = cmds; c->name; c++) {
        if (!strcmp(argv[0], c->name)) {
            c->fn(argc, argv);
            printf("OK %s\n", c->name);
            return;
        }
    }
    printf("ERR unknown command '%s'\n", argv[0]);
}

/* Received characters: frank-sdk's console (stdio on the board's UART), whose
 * protocol (~BOOT~, ~RST~, ~C name~) is taken out of the stream on the way
 * (frank_console_wrap_getchar in CMake). */
void console_rx_poll(void) {}

static int console_getc(uint32_t timeout_us) {
    return getchar_timeout_us(timeout_us);
}

static const console_cmd_t *the_cmds;
static char line[LINE_MAX];
static size_t line_n;

/* One received character into the line; a complete line runs. */
static void console_char(int ch) {
    if (ch == '\r' || ch == '\n') {
        line[line_n] = 0;
        printf("\n");
        const size_t n = line_n;
        line_n = 0;
        if (n) run_line(the_cmds, line);
        printf("> ");
    } else if ((ch == 8 || ch == 127) && line_n) {
        line_n--;
    } else if (ch >= 32 && line_n < LINE_MAX - 1) {
        line[line_n++] = (char)ch;
    }
}

/* frank-amiga: the characters received so far, without waiting (a modal
 * screen's own loop, ui/menu.c, keeps the console going so). A command
 * that runs from here must not call this again. */
void console_service(void) {
    static bool busy;
    if (!the_cmds || busy) return;
    busy = true;
    for (int ch; (ch = console_getc(0)) != PICO_ERROR_TIMEOUT; )
        console_char(ch);
    busy = false;
}

void console_run(const console_cmd_t *cmds, void (*idle)(void)) {
    the_cmds = cmds;
    printf("> ");
    for (;;) {
        const int ch = console_getc(1000);
        if (ch == PICO_ERROR_TIMEOUT) {
            if (idle) idle();
            continue;
        }
        console_char(ch);
    }
}
