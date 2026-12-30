/* Dividing a stack: how many, and where they go. No drawing: split.c shows the box. */
#pragma once
#include "sim/sim.h"

typedef struct split { int most, n; char text[12]; } split;         /* the stack holds `most`, `n` of them go. 0: nothing sensible is typed */
void split_start(split *p, int count);                             /* half of them */
void split_typed(split *p);                                        /* `text` changed: only a number that is too high is written anew */
void split_slid(split *p, float to);
void split_count(split *p, int count);                             /* the stack itself changed */

enum { SPLIT_SLOTS = BAG_SLOTS };                                  /* no side has more */
typedef struct split_move { int slot, n; } split_move;
int split_free(const item_stack *slots, int count);                /* the first empty slot, -1: none */
/* Which slots `n` of a stack would go to: first those with the same in them, then an empty one. Returns the moves; `fits`: how many find room */
int split_over(const content *c, const item_stack *slots, int count, const item_stack *st, int n, split_move out[SPLIT_SLOTS], int *fits);
