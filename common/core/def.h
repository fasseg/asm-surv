/* Text definition files.
 *
 *   # comment
 *   item iron_ingot {
 *     name "Iron ingot"
 *     class metal ingot
 *     hardness 5.5
 *   }
 *
 * One key per line, then values separated by blanks. A key may repeat. */
#pragma once
#include "core/base.h"

enum { DEF_MAX_VALUES = 16 };

typedef struct def_key { const char *name; const char *value[DEF_MAX_VALUES]; int count; int line; } def_key;
typedef struct def_block { const char *kind, *id; const def_key *keys; int key_count; int line; } def_block;
typedef struct def_file {
    const char *path;
    def_block *blocks;
    int block_count;
    char error[256];     /* "file:line: message" when parsing failed */
    void *memory[3];
} def_file;

int def_parse(def_file *out, const char *path, const char *text, size_t size); /* 0, or -1 with error set. Never crashes on bad input */
int def_load(def_file *out, const char *path);
void def_free(def_file *f);

const def_key *def_find(const def_block *b, const char *key);            /* first match or 0 */
const char *def_str(const def_block *b, const char *key, const char *fallback);
float def_num(const def_block *b, const char *key, float fallback);
int def_num_ok(const char *text, float *out);                            /* strict number parse */
