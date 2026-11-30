#include "td_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { td_json_t *j; const char *t; size_t len, i; int depth; } P;

static int fail(P *p, const char *why)
{
    if (!p->j->err[0]) { snprintf(p->j->err, sizeof(p->j->err), "%s", why); p->j->err_at = p->i; }
    return -1;
}
static void ws(P *p) { while (p->i < p->len && (p->t[p->i] == ' ' || p->t[p->i] == '\t' || p->t[p->i] == '\n' || p->t[p->i] == '\r')) p->i++; }

static int node(P *p, td_jtype_t type, int parent)
{
    if (p->j->count >= TD_JSON_MAXNODES) return fail(p, "too many values");
    td_jnode_t *n = &p->j->n[p->j->count];
    memset(n, 0, sizeof(*n));
    n->type = type; n->parent = parent; n->first_child = n->next = -1;
    return p->j->count++;
}
static int put(P *p, char c)
{
    if (p->j->sused >= TD_JSON_STRBUF - 1) return fail(p, "strings too long");
    p->j->sbuf[p->j->sused++] = c;
    return 0;
}
static int put_utf8(P *p, unsigned cp)
{
    if (cp < 0x80) return put(p, (char)cp);
    if (cp < 0x800) return put(p, (char)(0xC0 | (cp >> 6))) || put(p, (char)(0x80 | (cp & 0x3F)));
    if (cp < 0x10000) return put(p, (char)(0xE0 | (cp >> 12))) || put(p, (char)(0x80 | ((cp >> 6) & 0x3F))) || put(p, (char)(0x80 | (cp & 0x3F)));
    return put(p, (char)(0xF0 | (cp >> 18))) || put(p, (char)(0x80 | ((cp >> 12) & 0x3F))) || put(p, (char)(0x80 | ((cp >> 6) & 0x3F))) ||
           put(p, (char)(0x80 | (cp & 0x3F)));
}
static int hex4(P *p, unsigned *v)
{
    if (p->i + 4 > p->len) return fail(p, "short \\u escape");
    *v = 0;
    for (int k = 0; k < 4; k++) {
        char c = p->t[p->i++];
        *v <<= 4;
        if (c >= '0' && c <= '9') *v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') *v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') *v |= (unsigned)(c - 'A' + 10);
        else return fail(p, "bad \\u escape");
    }
    return 0;
}
/* Parses a string at p->i (on the opening quote); returns its start in sbuf via *out. */
static int string(P *p, const char **out, size_t *olen)
{
    p->i++;
    size_t start = p->j->sused;
    for (;;) {
        if (p->i >= p->len) return fail(p, "unterminated string");
        unsigned char c = (unsigned char)p->t[p->i];
        if (c == '"') { p->i++; break; }
        if (c < 0x20) return fail(p, "control character in string");
        if (c == '\\') {
            p->i++;
            if (p->i >= p->len) return fail(p, "unterminated escape");
            char e = p->t[p->i++];
            const char *map = strchr("\"\\/bfnrt", e);
            if (e == 'u') {
                unsigned cp;
                if (hex4(p, &cp)) return -1;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    unsigned lo;
                    if (p->i + 2 > p->len || p->t[p->i] != '\\' || p->t[p->i + 1] != 'u') return fail(p, "lone surrogate");
                    p->i += 2;
                    if (hex4(p, &lo)) return -1;
                    if (lo < 0xDC00 || lo > 0xDFFF) return fail(p, "lone surrogate");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) return fail(p, "lone surrogate");
                if (cp == 0) return fail(p, "NUL in string");
                if (put_utf8(p, cp)) return -1;
            } else if (map) {
                static const char rep[] = "\"\\/\b\f\n\r\t";
                if (put(p, rep[map - "\"\\/bfnrt"])) return -1;
            } else return fail(p, "invalid escape");
            continue;
        }
        /* raw UTF-8: validate the sequence length and continuation bytes */
        int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 && c >= 0xC2 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 && c <= 0xF4 ? 4 : 0;
        if (!n || p->i + (size_t)n > p->len) return fail(p, "invalid UTF-8");
        for (int k = 1; k < n; k++) if (((unsigned char)p->t[p->i + k] & 0xC0) != 0x80) return fail(p, "invalid UTF-8");
        for (int k = 0; k < n; k++) if (put(p, p->t[p->i + k])) return -1;
        p->i += (size_t)n;
    }
    if (put(p, 0)) return -1;
    *out = p->j->sbuf + start;
    *olen = p->j->sused - start - 1;
    return 0;
}
static int number(P *p, int id)
{
    size_t s = p->i;
    int is_int = 1;
    if (p->t[p->i] == '-') p->i++;
    if (p->i >= p->len) return fail(p, "bad number");
    if (p->t[p->i] == '0') { p->i++; if (p->i < p->len && p->t[p->i] >= '0' && p->t[p->i] <= '9') return fail(p, "leading zero"); }
    else if (p->t[p->i] >= '1' && p->t[p->i] <= '9') while (p->i < p->len && p->t[p->i] >= '0' && p->t[p->i] <= '9') p->i++;
    else return fail(p, "bad number");
    if (p->i < p->len && p->t[p->i] == '.') {
        is_int = 0; p->i++;
        if (p->i >= p->len || p->t[p->i] < '0' || p->t[p->i] > '9') return fail(p, "bad fraction");
        while (p->i < p->len && p->t[p->i] >= '0' && p->t[p->i] <= '9') p->i++;
    }
    if (p->i < p->len && (p->t[p->i] == 'e' || p->t[p->i] == 'E')) {
        is_int = 0; p->i++;
        if (p->i < p->len && (p->t[p->i] == '+' || p->t[p->i] == '-')) p->i++;
        if (p->i >= p->len || p->t[p->i] < '0' || p->t[p->i] > '9') return fail(p, "bad exponent");
        while (p->i < p->len && p->t[p->i] >= '0' && p->t[p->i] <= '9') p->i++;
    }
    char buf[64];
    if (p->i - s >= sizeof(buf)) return fail(p, "number too long");
    memcpy(buf, p->t + s, p->i - s); buf[p->i - s] = 0;
    p->j->n[id].num = strtod(buf, NULL);
    p->j->n[id].is_int = is_int;
    return 0;
}
static int lit(P *p, const char *w)
{
    size_t l = strlen(w);
    if (p->i + l > p->len || memcmp(p->t + p->i, w, l)) return fail(p, "unexpected token");
    p->i += l;
    return 0;
}
static int value(P *p, int parent);
static void link_child(td_json_t *j, int parent, int *last, int id)
{
    if (*last < 0) j->n[parent].first_child = id; else j->n[*last].next = id;
    *last = id;
}
static int value(P *p, int parent)
{
    ws(p);
    if (p->i >= p->len) return fail(p, "unexpected end");
    char c = p->t[p->i];
    int id;
    if (c == '{' || c == '[') {
        if (++p->depth > TD_JSON_MAXDEPTH) return fail(p, "nested too deep");
        int obj = c == '{';
        if ((id = node(p, obj ? TD_J_OBJ : TD_J_ARR, parent)) < 0) return -1;
        p->i++; ws(p);
        int last = -1;
        if (p->i < p->len && p->t[p->i] == (obj ? '}' : ']')) { p->i++; p->depth--; return id; }
        for (;;) {
            const char *key = NULL; size_t kl;
            if (obj) {
                ws(p);
                if (p->i >= p->len || p->t[p->i] != '"') return fail(p, "expected key");
                if (string(p, &key, &kl)) return -1;
                for (int k = p->j->n[id].first_child; k >= 0; k = p->j->n[k].next)
                    if (!strcmp(p->j->n[k].key, key)) return fail(p, "duplicate key");
                ws(p);
                if (p->i >= p->len || p->t[p->i] != ':') return fail(p, "expected ':'");
                p->i++;
            }
            int ch = value(p, id);
            if (ch < 0) return -1;
            p->j->n[ch].key = key;
            link_child(p->j, id, &last, ch);
            ws(p);
            if (p->i < p->len && p->t[p->i] == ',') { p->i++; continue; }
            if (p->i < p->len && p->t[p->i] == (obj ? '}' : ']')) { p->i++; break; }
            return fail(p, obj ? "expected ',' or '}'" : "expected ',' or ']'");
        }
        p->depth--;
        return id;
    }
    if (c == '"') {
        if ((id = node(p, TD_J_STR, parent)) < 0) return -1;
        const char *s; size_t l;
        if (string(p, &s, &l)) return -1;
        p->j->n[id].str = s; p->j->n[id].slen = l;
        return id;
    }
    if (c == 't' || c == 'f') {
        if ((id = node(p, TD_J_BOOL, parent)) < 0) return -1;
        p->j->n[id].b = c == 't';
        return lit(p, c == 't' ? "true" : "false") ? -1 : id;
    }
    if (c == 'n') { if ((id = node(p, TD_J_NULL, parent)) < 0) return -1; return lit(p, "null") ? -1 : id; }
    if (c == '-' || (c >= '0' && c <= '9')) { if ((id = node(p, TD_J_NUM, parent)) < 0) return -1; return number(p, id) ? -1 : id; }
    return fail(p, "unexpected character");
}

int td_json_parse(td_json_t *j, const char *text, size_t len)
{
    memset(j, 0, sizeof(*j));
    P p = { j, text, len, 0, 0 };
    if (value(&p, -1) < 0) return -1;
    ws(&p);
    if (p.i != len) { fail(&p, "trailing data"); return -1; }
    return 0;
}

int td_json_get(const td_json_t *j, int o, const char *key)
{
    if (o < 0 || o >= j->count || j->n[o].type != TD_J_OBJ) return -1;
    for (int k = j->n[o].first_child; k >= 0; k = j->n[k].next) if (!strcmp(j->n[k].key, key)) return k;
    return -1;
}

int td_json_count(const td_json_t *j, int o)
{
    int c = 0;
    if (o >= 0 && o < j->count) for (int k = j->n[o].first_child; k >= 0; k = j->n[k].next) c++;
    return c;
}
