#ifdef __clang__    /* harmless patterns in generated code */
#pragma clang diagnostic ignored "-Wparentheses-equality"
#pragma clang diagnostic ignored "-Wtautological-compare"
#endif
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef __SIZEOF_INT128__
#error "R++ needs a 64-bit target"
#endif
typedef __int128 rt_num;    /* numbers inside contracts */

static void rt_fail(int line, const char *message) {
    fprintf(stderr, "line %d: %s\n", line, message);
    exit(1);
}

struct rt_block { struct rt_block *next; uint64_t data[]; };
static struct rt_block *rt_blocks;

static inline void *rt_alloc(size_t bytes) {
    struct rt_block *b = malloc(sizeof *b + bytes);
    if (!b) rt_fail(0, "out of memory");
    b->next = rt_blocks;
    rt_blocks = b;
    return b->data;
}

void rpp_free_all(void) {
    while (rt_blocks) {
        struct rt_block *next = rt_blocks->next;
        free(rt_blocks);
        rt_blocks = next;
    }
}

static inline uint64_t rt_add(uint64_t a, uint64_t b, int line) {
    uint64_t r;
    if (__builtin_add_overflow(a, b, &r)) rt_fail(line, "u64 overflow");
    return r;
}
static inline uint64_t rt_sub(uint64_t a, uint64_t b, int line) {
    uint64_t r;
    if (__builtin_sub_overflow(a, b, &r)) rt_fail(line, "u64 overflow");
    return r;
}
static inline uint64_t rt_mul(uint64_t a, uint64_t b, int line) {
    uint64_t r;
    if (__builtin_mul_overflow(a, b, &r)) rt_fail(line, "u64 overflow");
    return r;
}
static inline uint64_t rt_div(uint64_t a, uint64_t b, int line) {
    if (!b) rt_fail(line, "division by zero");
    return a / b;
}
static inline uint64_t rt_mod(uint64_t a, uint64_t b, int line) {
    if (!b) rt_fail(line, "division by zero");
    return a % b;
}
/* Contract arithmetic for the backend written in R++. */
static inline rt_num rt_cadd(rt_num a, rt_num b, int line) {
    rt_num r;
    if (__builtin_add_overflow(a, b, &r)) rt_fail(line, "contract number too large");
    return r;
}
static inline rt_num rt_csub(rt_num a, rt_num b, int line) {
    rt_num r;
    if (__builtin_sub_overflow(a, b, &r)) rt_fail(line, "contract number too large");
    return r;
}
static inline rt_num rt_cmul(rt_num a, rt_num b, int line) {
    rt_num r;
    if (__builtin_mul_overflow(a, b, &r)) rt_fail(line, "contract number too large");
    return r;
}
/* Contracts divide like mathematics: the quotient rounds down. */
static inline rt_num rt_floordiv(rt_num a, rt_num b, int line) {
    if (!b) rt_fail(line, "division by zero");
    return a / b - (a % b != 0 && (a < 0) != (b < 0));
}
static inline rt_num rt_floormod(rt_num a, rt_num b, int line) {
    if (!b) rt_fail(line, "division by zero");
    rt_num r = a % b;
    return r != 0 && (r < 0) != (b < 0) ? r + b : r;
}
static inline uint64_t rt_index(rt_slice s, rt_num i, int line) {
    if (i < 0 || i >= (rt_num)s.len) rt_fail(line, "index out of bounds");
    return (uint64_t)i;
}
/* A list of bytes as a C string, or 0 if it cannot be a file name. */
static inline char *rt_path(rt_slice path) {
    char *name = rt_alloc(path.len + 1);
    for (uint64_t i = 0; i < path.len; i++) {
        uint64_t byte = ((const uint64_t *)path.data)[i];
        if (byte == 0 || byte > 255) return 0;
        name[i] = (char)byte;
    }
    name[path.len] = 0;
    return name;
}
/* [] if the file cannot be read, else [its bytes]. */
static inline rt_slice rt_read_file(rt_slice path) {
    rt_slice none = {0, 0, 0};
    char *name = rt_path(path);
    FILE *file = name ? fopen(name, "rb") : 0;
    if (!file) return none;
    size_t len = 0, cap = 4096;
    uint64_t *data = rt_alloc(cap * sizeof *data);
    for (int c; (c = getc(file)) != EOF;) {
        if (len == cap) {
            uint64_t *bigger = rt_alloc(2 * cap * sizeof *data);
            memcpy(bigger, data, cap * sizeof *data);
            data = bigger;
            cap *= 2;
        }
        data[len++] = (uint64_t)c;
    }
    int failed = ferror(file);
    fclose(file);
    if (failed) return none;
    rt_slice *found = rt_alloc(sizeof *found);
    *found = (rt_slice){data, len, 0};
    return (rt_slice){found, 1, 0};
}
static inline bool rt_write_file(rt_slice path, rt_slice data) {
    char *name = rt_path(path);
    FILE *file = name ? fopen(name, "wb") : 0;
    if (!file) return false;
    for (uint64_t i = 0; i < data.len; i++)
        putc((int)(((const uint64_t *)data.data)[i] & 255), file);
    bool good = !ferror(file);
    return fclose(file) == 0 && good;
}
static inline bool rt_print(rt_slice line) {
    for (uint64_t i = 0; i < line.len; i++)
        putchar((int)(((const uint64_t *)line.data)[i] & 255));
    putchar('\n');
    return fflush(stdout) == 0;
}
static inline rt_slice rt_pop(rt_slice s, int line) {
    if (!s.len) rt_fail(line, "pop from an empty list");
    s.len--;    /* the items stay, so a later push has to copy */
    return s;
}
/* A buffer that push can grow. Items below "used" are not overwritten
   while any other list might see them. */
struct rt_list { uint64_t used, cap, data[]; };
/* Append in place only when this list is the longest view of its buffer.
   Otherwise copy, so that no other list ever sees the new item. */
static inline rt_slice rt_push(rt_slice s, const void *item, size_t size) {
    struct rt_list *l = s.list;
    if (!l || l->used != s.len || l->used == l->cap) {
        if (s.len > SIZE_MAX / 4 / size) rt_fail(0, "out of memory");
        uint64_t cap = s.len < 4 ? 8 : s.len * 2;
        l = rt_alloc(sizeof *l + cap * size);
        if (s.len) memcpy(l->data, s.data, s.len * size);
        l->used = s.len;
        l->cap = cap;
    }
    memcpy((unsigned char *)l->data + l->used * size, item, size);
    l->used++;
    return (rt_slice){l->data, s.len + 1, l};
}
static inline uint64_t rt_fit(rt_num x, int line) {
    if (x < 0 || x > (rt_num)UINT64_MAX) rt_fail(line, "value is outside u64");
    return (uint64_t)x;
}
