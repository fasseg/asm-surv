/* Console variables, commands and the console's own state. No engine dependency:
 * the UI only draws what console_* returns. */
#pragma once
#include "core/base.h"

enum { CVAR_SAVE = 1, CVAR_CHEAT = 2, CVAR_READONLY = 4, CVAR_INT = 8, CVAR_BOOL = 16 };

typedef struct cvar {
    const char *name, *help;
    float *value;                 /* storage owned by the registering module */
    float fallback, lo, hi;
    u32 flags;
    void (*changed)(void);        /* optional */
} cvar;

typedef void (*cmd_fn)(int argc, const char **argv);      /* argv[0] is the command */
typedef int (*cmd_complete_fn)(int index, const char **out); /* enumerates argument candidates, 0 at the end */

void cvar_register(const cvar *v, int count);             /* the array must stay alive */
const cvar *cvar_find(const char *name);
int cvar_set(const char *name, float value);              /* clamps, calls changed. -1 unknown */
int cvar_save(const char *path);                          /* CVAR_SAVE only, as "set name value" lines */
void cmd_register(const char *name, const char *usage, const char *help, u32 flags, cmd_fn fn, cmd_complete_fn complete);

void console_init(void);                                  /* set get reset find help exec clear echo filter alias bind */
int console_exec(const char *line);                       /* ';' separates commands, quotes group. -1 on error */
int console_exec_file(const char *path);
void console_print(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void console_cheats(int on);
/* While set, cheat commands are not run here but handed to fn as typed: the world is somebody else's to change */
void console_cheats_elsewhere(cmd_fn fn);

/* Interactive state */
typedef enum console_key { CK_ENTER, CK_BACKSPACE, CK_DELETE, CK_LEFT, CK_RIGHT, CK_HOME, CK_END, CK_UP, CK_DOWN,
                           CK_TAB, CK_PAGE_UP, CK_PAGE_DOWN, CK_WORD_BACKSPACE, CK_CLEAR_LINE } console_key;
void console_text(const char *utf8);                      /* typed text */
void console_key_press(console_key key);
const char *console_input(int *cursor);                   /* current line, cursor in bytes */
int console_lines(const char **out, int max);             /* visible scrollback, oldest first, filter and scroll applied */
int console_suggestions(const char **out, int max);       /* for the current input */
const char *console_bound(int evdev_key);                 /* command bound to a key, or 0 */
