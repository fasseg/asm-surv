/* Editing one line of text: cursor, selection, words, whole letters of UTF-8. No drawing, no keys: ui.c maps those. */
#pragma once
#include "core/base.h"

typedef struct text_edit { int cursor, anchor; } text_edit;        /* bytes. What lies between them is selected */
typedef enum text_op { TE_LEFT, TE_RIGHT, TE_WORD_LEFT, TE_WORD_RIGHT, TE_HOME, TE_END,   /* `select` keeps the anchor */
                       TE_BACKSPACE, TE_DELETE, TE_WORD_BACKSPACE, TE_WORD_DELETE, TE_ALL, TE_WORD } text_op;

/* The letters the game's fonts have. Everything else shows as '?' */
int text_printable(u32 code);
u32 text_next(const char **s);                                     /* one letter; 0xfffd for broken UTF-8, 0 at the end */

void te_fix(text_edit *e, const char *buf);                        /* back into the text and onto a letter */
int te_selection(const text_edit *e, int *from, int *to);          /* bytes selected */
int text_digits(char *out, int size, const char *text);              /* only the digits of it. How many */
int te_insert(text_edit *e, char *buf, int size, const char *text);/* replaces the selection. Unprintable letters are left out, what doesn't fit too. Bytes added */
int te_apply(text_edit *e, char *buf, text_op op, int select);     /* 1 when the text changed */
