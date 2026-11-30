/*
 * Minimal strict JSON parser (RFC 8259 subset) for UNTRUSTED input: the language-model draft that enters QNX through
 * the AI gateway. Parses into a fixed node pool; no heap, bounded depth, bounded size.
 * Rejects: trailing data, duplicate object keys, depth > TD_JSON_MAXDEPTH, more than TD_JSON_MAXNODES values,
 * control characters in strings, invalid escapes, lone surrogates, invalid UTF-8, leading zeros, NaN/Infinity.
 */
#ifndef TD_JSON_H
#define TD_JSON_H

#include <stddef.h>

#define TD_JSON_MAXNODES 256
#define TD_JSON_MAXDEPTH 8
#define TD_JSON_STRBUF   8192

typedef enum { TD_J_NULL, TD_J_BOOL, TD_J_NUM, TD_J_STR, TD_J_ARR, TD_J_OBJ } td_jtype_t;

typedef struct {
    td_jtype_t type;
    int        parent;
    int        first_child, next;   /* -1 = none; object members and array elements are children */
    const char *key;                /* for object members (points into the string buffer) */
    const char *str;                /* TD_J_STR: unescaped UTF-8, NUL-terminated */
    size_t     slen;
    double     num;                 /* TD_J_NUM */
    int        is_int;              /* the literal had no fraction or exponent */
    int        b;                   /* TD_J_BOOL */
} td_jnode_t;

typedef struct {
    td_jnode_t n[TD_JSON_MAXNODES];
    int        count;
    char       sbuf[TD_JSON_STRBUF];
    size_t     sused;
    char       err[80];             /* why parsing failed */
    size_t     err_at;              /* byte offset */
} td_json_t;

/* Parse len bytes. Returns 0 and the root at node 0, or -1 with j->err set. */
int td_json_parse(td_json_t *j, const char *text, size_t len);
/* Member of object node o with this key, or -1. */
int td_json_get(const td_json_t *j, int o, const char *key);
/* Number of children (members/elements). */
int td_json_count(const td_json_t *j, int o);

#endif
