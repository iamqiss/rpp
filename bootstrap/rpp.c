#include <stdbool.h>
#include <stdint.h>
struct rt_list;
typedef struct { const void *data; uint64_t len; struct rt_list *list; } rt_slice;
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
typedef struct { uint64_t f_base; uint64_t f_depth; } rpps_Type;
typedef struct { rt_slice f_name; rpps_Type f_kind; bool f_typed; } rpps_Member;
typedef struct { rt_slice f_name; bool f_variants; rt_slice f_members; } rpps_TypeDecl;
typedef struct { rt_slice f_name; rt_slice f_params; rpps_Type f_result; } rpps_Sig;
typedef struct { rt_slice f_name; rpps_Type f_kind; uint64_t f_at; bool f_mutable; bool f_result; } rpps_Local;
typedef struct { uint64_t f_at; rt_slice f_message; } rpps_Issue;
typedef struct { rt_slice f_types; rt_slice f_issues; } rpps_Typed;
typedef struct { rt_slice f_s; rt_slice f_nodes; rt_slice f_first; rt_slice f_parents; rt_slice f_decls; rt_slice f_sigs; } rpps_Ctx;
typedef struct { rpps_Type f_kind; rt_slice f_issues; } rpps_Got;
enum { rppv_Rule__UnknownFunction, rppv_Rule__ArgumentCount, rppv_Rule__MissingEffect, rppv_Rule__ImpureContract, rppv_Rule__ListInContract, rppv_Rule__NeedsAlloc, rppv_Rule__UnknownEffect, rppv_Rule__Endless, };
typedef struct { uint64_t tag; } rpps_Rule;
typedef struct { uint64_t f_from; uint64_t f_to; } rpps_Span;
typedef struct { rpps_Rule f_rule; uint64_t f_at; rt_slice f_within; rt_slice f_name; rt_slice f_effect; uint64_t f_count; } rpps_Problem;
typedef struct { uint64_t f_at; rpps_Span f_name; uint64_t f_params; rt_slice f_declared; bool f_measured; } rpps_Decl;
typedef struct { uint64_t f_from; uint64_t f_to; } rpps_Edge;
typedef struct { uint64_t f_functions; rt_slice f_problems; } rpps_Summary;
enum { rppv_Verdict__Checked, rppv_Verdict__Unreadable, };
typedef struct { uint64_t tag; union { rpps_Summary p_Checked; uint64_t p_Unreadable; } u; } rpps_Verdict;
typedef struct { bool f_ok; rt_slice f_source; rt_slice f_names; rt_slice f_starts; } rpps_Loaded;
enum { rppv_Kind__Int, rppv_Kind__Text, rppv_Kind__Bool, rppv_Kind__Var, rppv_Kind__Not, rppv_Kind__Binary, rppv_Kind__Call, rppv_Kind__Array, rppv_Kind__Index, rppv_Kind__Field, rppv_Kind__Struct, rppv_Kind__Init, rppv_Kind__Variant, rppv_Kind__Name, rppv_Kind__Match, rppv_Kind__Cases, rppv_Kind__Arm, rppv_Kind__If, rppv_Kind__When, rppv_Kind__Block, rppv_Kind__ValueBlock, rppv_Kind__Let, rppv_Kind__LetMut, rppv_Kind__Assign, rppv_Kind__While, rppv_Kind__Invariant, rppv_Kind__Decreases, rppv_Kind__Type, rppv_Kind__StructDecl, rppv_Kind__FieldDecl, rppv_Kind__EnumDecl, rppv_Kind__VariantDecl, rppv_Kind__Function, rppv_Kind__Extern, rppv_Kind__Param, rppv_Kind__Result, rppv_Kind__Requires, rppv_Kind__Ensures, rppv_Kind__Effects, rppv_Kind__Import, };
typedef struct { uint64_t tag; } rpps_Kind;
typedef struct { rpps_Kind f_kind; uint64_t f_from; uint64_t f_to; uint64_t f_count; } rpps_Node;
typedef struct { uint64_t f_code; uint64_t f_from; uint64_t f_to; } rpps_Token;
typedef struct { bool f_ok; uint64_t f_next; rt_slice f_nodes; bool f_unit; } rpps_Parsed;
typedef struct { bool f_ok; uint64_t f_next; rt_slice f_nodes; uint64_t f_count; } rpps_Items;
typedef struct { bool f_ok; uint64_t f_next; } rpps_Step;
enum { rppv_Output__Tree, rppv_Output__Error, };
typedef struct { uint64_t tag; union { rt_slice p_Tree; uint64_t p_Error; } u; } rpps_Output;
typedef struct { bool f_ok; uint64_t f_items; uint64_t f_nodes; uint64_t f_error_at; } rpps_Report;
typedef struct { rpps_Ctx f_c; rt_slice f_types; rt_slice f_lines; } rpps_Gen;
rt_slice rpp_add(rt_slice v_out, rt_slice v_piece);
rt_slice rpp_line(rt_slice v_out, rt_slice v_piece);
rt_slice rpp_cat3(rt_slice v_a, rt_slice v_b, rt_slice v_c);
rt_slice rpp_quoted(rt_slice v_piece);
rt_slice rpp_tag(rt_slice v_prefix, uint64_t v_i);
rt_slice rpp_temp(uint64_t v_i);
rpps_Type rpp_type_at_node(rpps_Gen v_g, uint64_t v_i);
rt_slice rpp_line_number(rpps_Gen v_g, uint64_t v_i);
rt_slice rpp_number_lines(rt_slice v_s);
rt_slice rpp_ctype(rpps_Ctx v_c, rpps_Type v_t, bool v_spec);
bool rpp_is_number(rpps_Type v_t);
rt_slice rpp_declare_c(rpps_Ctx v_c, rpps_Type v_t, bool v_spec, rt_slice v_name, rt_slice v_value);
rt_slice rpp_value_of(rpps_Gen v_g, uint64_t v_i, bool v_spec);
rt_slice rpp_check_line(rpps_Gen v_g, uint64_t v_child, rt_slice v_message, rt_slice v_out);
uint64_t rpp_position(rpps_Ctx v_c, uint64_t v_i);
uint64_t rpp_function_of(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_param_list(rpps_Gen v_g, uint64_t v_function);
rt_slice rpp_argument_names(rpps_Gen v_g, uint64_t v_function);
uint64_t rpp_part_of(rpps_Ctx v_c, uint64_t v_parent, bool v_result);
rt_slice rpp_signature_c(rpps_Gen v_g, uint64_t v_function, rt_slice v_prefix);
rt_slice rpp_open_child(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, bool v_spec, rt_slice v_out);
rt_slice rpp_open_arm(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, uint64_t v_n, bool v_spec, rt_slice v_out);
rt_slice rpp_loop_top(rpps_Gen v_g, uint64_t v_p, rt_slice v_out);
rt_slice rpp_open_self(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_open_function(rpps_Gen v_g, uint64_t v_i, rt_slice v_out);
rt_slice rpp_emit_binary(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_call_arguments(rpps_Gen v_g, uint64_t v_i, bool v_spec, bool v_fit);
rt_slice rpp_emit_call(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
bool rpp_all_numbers(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_emit_array(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_static_list(rpps_Gen v_g, uint64_t v_i, rt_slice v_out);
rt_slice rpp_emit_text(rpps_Gen v_g, uint64_t v_i, rt_slice v_out);
rt_slice rpp_emit_index(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_emit_struct(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_emit_variant(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_emit_node(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
uint64_t rpp_last_kid(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_emit_measure(rpps_Gen v_g, uint64_t v_i, uint64_t v_loop_, rt_slice v_out);
rt_slice rpp_close_self(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
rt_slice rpp_close_function(rpps_Gen v_g, uint64_t v_i, bool v_external, rt_slice v_out);
rt_slice rpp_close_child(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, bool v_spec, rt_slice v_out);
bool rpp_is_clause(rpps_Kind v_kind);
bool rpp_is_arm_name(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_write_node(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out);
bool rpp_in_contract(rpps_Ctx v_c, uint64_t v_i);
bool rpp_skipped(rpps_Gen v_g, uint64_t v_i, uint64_t v_root_end);
bool rpp_done_already(rt_slice v_done, uint64_t v_k);
rt_slice rpp_write_type(rpps_Ctx v_c, rpps_TypeDecl v_decl, rt_slice v_out);
rt_slice rpp_write_types(rpps_Ctx v_c, rt_slice v_out);
rt_slice rpp_write_prototypes(rpps_Gen v_g, uint64_t v_root_end, rt_slice v_out);
rt_slice rpp_show(rpps_Ctx v_c, rt_slice v_code, rpps_Type v_t, uint64_t v_level_, rt_slice v_out);
rt_slice rpp_write_main(rpps_Gen v_g, uint64_t v_root_end, rt_slice v_out);
rt_slice rpp_generate(rt_slice v_s, rt_slice v_nodes, uint64_t v_root_end, rt_slice v_runtime);
uint64_t rpp_main(rt_slice v_path);
rpps_Type rpp_plain(uint64_t v_base);
rpps_Type rpp_u64_type(void);
rpps_Type rpp_bool_type(void);
rpps_Type rpp_no_type(void);
rpps_Type rpp_bad_type(void);
bool rpp_same_type(rpps_Type v_a, rpps_Type v_b);
bool rpp_fits(rpps_Type v_got, rpps_Type v_wanted);
rpps_Type rpp_list_of(rpps_Type v_item);
rpps_Type rpp_item_of(rpps_Type v_list_);
rt_slice rpp_type_name(rpps_Ctx v_c, rpps_Type v_t);
rt_slice rpp_note(rt_slice v_found, uint64_t v_at, rt_slice v_message);
rt_slice rpp_expect_type(rpps_Ctx v_c, uint64_t v_at, rpps_Type v_got, rpps_Type v_wanted, rt_slice v_found);
uint64_t rpp_where_is(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_node_text(rpps_Ctx v_c, uint64_t v_i);
rpps_Kind rpp_kind_at(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_kids(rpps_Ctx v_c, uint64_t v_parent);
uint64_t rpp_kid(rpps_Ctx v_c, uint64_t v_parent, uint64_t v_n);
rt_slice rpp_parents_of(rt_slice v_nodes);
uint64_t rpp_parent_of(rpps_Ctx v_c, uint64_t v_i);
bool rpp_under_ensures(rpps_Ctx v_c, uint64_t v_i);
bool rpp_inside_value(rpps_Ctx v_c, uint64_t v_i, uint64_t v_declared);
uint64_t rpp_find_type(rt_slice v_decls, rt_slice v_name);
rpps_Type rpp_read_type(rt_slice v_s, rpps_Node v_at, rt_slice v_decls);
rt_slice rpp_type_names(rt_slice v_s, rt_slice v_nodes);
bool rpp_is_type_decl(rpps_Kind v_kind);
rt_slice rpp_members_of(rpps_Ctx v_c, uint64_t v_decl);
rt_slice rpp_type_table(rpps_Ctx v_c);
rpps_Sig rpp_signature(rpps_Ctx v_c, uint64_t v_at);
rt_slice rpp_signatures(rpps_Ctx v_c);
uint64_t rpp_find_sig(rt_slice v_sigs, rt_slice v_name);
uint64_t rpp_find_member(rt_slice v_all, rt_slice v_name);
uint64_t rpp_find_local(rt_slice v_locals, rt_slice v_name, bool v_results);
rpps_Type rpp_of(rt_slice v_types, uint64_t v_i);
rpps_Got rpp_type_binary(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_builtin(rpps_Ctx v_c, uint64_t v_i, rt_slice v_name, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_call(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_array(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_index(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
uint64_t rpp_decl_of(rpps_Ctx v_c, rpps_Type v_t);
rpps_Got rpp_type_field(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_struct(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_type_variant(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Got rpp_either(rpps_Ctx v_c, uint64_t v_at, rpps_Type v_a, rpps_Type v_b, rt_slice v_found);
rpps_Got rpp_type_if(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, bool v_statement_, rt_slice v_found);
rpps_Got rpp_type_match(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, bool v_statement_, rt_slice v_found);
rpps_Got rpp_type_while(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found);
rpps_Type rpp_payload_type(rpps_Ctx v_c, uint64_t v_arm, rt_slice v_types);
bool rpp_is_binding(rpps_Ctx v_c, uint64_t v_i);
rt_slice rpp_declare(rt_slice v_locals, rt_slice v_name, rpps_Type v_kind, uint64_t v_at, bool v_mutable);
rpps_Typed rpp_check_types(rpps_Ctx v_c);
rt_slice rpp_leave(rpps_Ctx v_c, uint64_t v_i, rt_slice v_locals);
rpps_Got rpp_type_let(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_locals, rt_slice v_found);
rpps_Typed rpp_type_program(rt_slice v_s, rt_slice v_nodes);
uint64_t rpp_report_all(rpps_Loaded v_program, rt_slice v_path, rpps_Summary v_summary, rt_slice v_issues);
rpps_Span rpp_span_of(rpps_Node v_n);
bool rpp_same(rt_slice v_s, rpps_Span v_a, rpps_Span v_b);
bool rpp_reads(rt_slice v_s, rpps_Span v_a, rt_slice v_word);
rt_slice rpp_text(rt_slice v_s, rpps_Span v_a);
rt_slice rpp_join(rt_slice v_a, rt_slice v_b);
rt_slice rpp_digits(uint64_t v_n);
rt_slice rpp_starts(rt_slice v_nodes);
rt_slice rpp_children(rt_slice v_nodes, rt_slice v_first, uint64_t v_parent);
bool rpp_is_function(rpps_Kind v_kind);
bool rpp_is_contract(rpps_Kind v_kind);
bool rpp_is_int(rpps_Kind v_kind);
rt_slice rpp_names_in(rt_slice v_nodes, rt_slice v_first, uint64_t v_at);
rpps_Decl rpp_declaration(rt_slice v_nodes, rt_slice v_first, uint64_t v_at);
rt_slice rpp_declarations(rt_slice v_nodes, rt_slice v_first);
uint64_t rpp_find(rt_slice v_s, rt_slice v_decls, rpps_Span v_name);
bool rpp_has_effect(rt_slice v_s, rt_slice v_list, rpps_Span v_wanted);
bool rpp_allows(rt_slice v_s, rt_slice v_list, rt_slice v_word);
bool rpp_known_effect(rt_slice v_s, rpps_Span v_e);
rpps_Problem rpp_problem(rt_slice v_s, rpps_Rule v_rule, rpps_Span v_within, rpps_Span v_name, rt_slice v_effect, uint64_t v_count);
rt_slice rpp_require(rt_slice v_s, rpps_Decl v_caller, rpps_Span v_name, rt_slice v_effect, rt_slice v_found);
rt_slice rpp_arity(rt_slice v_s, rpps_Decl v_caller, rpps_Node v_call, uint64_t v_wanted, rt_slice v_found);
rt_slice rpp_check_native(rt_slice v_s, rpps_Decl v_caller, rpps_Node v_call, bool v_contract, rt_slice v_found);
rt_slice rpp_check_call(rt_slice v_s, rt_slice v_decls, rpps_Decl v_caller, rpps_Node v_call, bool v_contract, rt_slice v_found);
rt_slice rpp_contract_ranges(rt_slice v_nodes, rt_slice v_first, uint64_t v_from, uint64_t v_to);
bool rpp_inside(rt_slice v_ranges, uint64_t v_at);
bool rpp_constant(rt_slice v_nodes, rt_slice v_first, uint64_t v_at);
rt_slice rpp_check_function(rt_slice v_s, rt_slice v_nodes, rt_slice v_first, rt_slice v_decls, rpps_Decl v_me, rt_slice v_found);
rt_slice rpp_calls_of(rt_slice v_s, rt_slice v_nodes, rt_slice v_first, rt_slice v_decls);
bool rpp_contains(rt_slice v_list, uint64_t v_wanted);
bool rpp_reaches_itself(rt_slice v_edges, uint64_t v_k, uint64_t v_rounds);
rpps_Summary rpp_check_program(rt_slice v_s, rt_slice v_nodes);
rpps_Verdict rpp_check_source(rt_slice v_s);
bool rpp_equal(rt_slice v_a, rt_slice v_b);
bool rpp_listed(rt_slice v_names, rt_slice v_wanted);
rt_slice rpp_folder_of(rt_slice v_path);
rt_slice rpp_imports_of(rt_slice v_s);
rpps_Loaded rpp_load(rt_slice v_root);
rt_slice rpp_place(rpps_Loaded v_program, uint64_t v_at);
rt_slice rpp_describe(rpps_Problem v_p);
uint64_t rpp_report(rpps_Loaded v_program, rt_slice v_path, rpps_Summary v_summary);
bool rpp_is_digit(uint64_t v_c);
bool rpp_is_letter(uint64_t v_c);
bool rpp_same_text(rt_slice v_s, uint64_t v_a, uint64_t v_b, uint64_t v_c, uint64_t v_d);
bool rpp_spells(rt_slice v_s, uint64_t v_from, uint64_t v_to, rt_slice v_word);
uint64_t rpp_keyword(rt_slice v_s, uint64_t v_a, uint64_t v_b);
uint64_t rpp_pair(uint64_t v_a, uint64_t v_b);
rt_slice rpp_lex(rt_slice v_s);
rt_slice rpp_mark_structs(rt_slice v_s, rt_slice v_tokens);
uint64_t rpp_peek(rt_slice v_t, uint64_t v_at);
rpps_Step rpp_expect(rt_slice v_t, uint64_t v_at, uint64_t v_code);
bool rpp_is_name(uint64_t v_code);
rpps_Step rpp_name_at(rt_slice v_t, uint64_t v_at);
rpps_Node rpp_node(rpps_Kind v_kind, rt_slice v_t, uint64_t v_at, uint64_t v_count);
rpps_Step rpp_type_at(rt_slice v_t, uint64_t v_at);
rpps_Node rpp_type_node(rt_slice v_t, uint64_t v_at, uint64_t v_end);
rpps_Parsed rpp_fail(uint64_t v_at, rt_slice v_nodes);
rpps_Parsed rpp_leaf(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes);
uint64_t rpp_level(uint64_t v_code);
rpps_Parsed rpp_binary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_min, rt_slice v_nodes);
rpps_Parsed rpp_operators(rt_slice v_t, rpps_Parsed v_first, uint64_t v_depth, uint64_t v_min);
rpps_Parsed rpp_unary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_postfix(rt_slice v_t, rpps_Parsed v_first, uint64_t v_depth);
rpps_Parsed rpp_primary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes);
rpps_Parsed rpp_parens(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Items rpp_sequence(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_end, rt_slice v_nodes);
rpps_Parsed rpp_list(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_named(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_variant(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_literal(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_conditional(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes);
rpps_Parsed rpp_finish_if(rt_slice v_t, uint64_t v_at, bool v_statement, uint64_t v_count, bool v_unit, rpps_Parsed v_last);
rpps_Parsed rpp_matching(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes);
rpps_Parsed rpp_match_arm(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_arm_body(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_arrow, uint64_t v_names, rt_slice v_nodes);
rpps_Parsed rpp_block(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_let_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_assign_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_braced(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_while_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes);
rpps_Parsed rpp_typed_name(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes);
rpps_Items rpp_members(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, uint64_t v_end, rt_slice v_nodes);
rpps_Parsed rpp_member(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes);
rpps_Parsed rpp_type_declaration(rt_slice v_t, uint64_t v_at, rt_slice v_nodes);
rpps_Items rpp_effect_names(rt_slice v_t, uint64_t v_at, rt_slice v_nodes);
rpps_Items rpp_clauses(rt_slice v_t, uint64_t v_at, rt_slice v_nodes);
rpps_Parsed rpp_function(rt_slice v_t, uint64_t v_at, rt_slice v_nodes);
rpps_Parsed rpp_import_line(rt_slice v_t, uint64_t v_at, rt_slice v_nodes);
bool rpp_is_import(rt_slice v_s, rt_slice v_t, uint64_t v_at);
rpps_Output rpp_parse_program(rt_slice v_s);
uint64_t rpp_items(rt_slice v_nodes);
static const uint64_t s62[] = {34,};
static const uint64_t s91[] = {116,};
static const uint64_t s213[] = {117,105,110,116,54,52,95,116,};
static const uint64_t s219[] = {114,116,95,115,108,105,99,101,};
static const uint64_t s226[] = {98,111,111,108,};
static const uint64_t s242[] = {114,112,112,115,95,};
static const uint64_t s255[] = {114,116,95,110,117,109,};
static const uint64_t s302[] = {32,};
static const uint64_t s307[] = {32,61,32,};
static const uint64_t s309[] = {59,};
static const uint64_t s333[] = {85,73,78,84,54,52,95,67,40,};
static const uint64_t s338[] = {41,};
static const uint64_t s342[] = {40,40,114,116,95,110,117,109,41,};
static const uint64_t s344[] = {41,};
static const uint64_t s360[] = {118,95,};
static const uint64_t s371[] = {40,40,114,116,95,110,117,109,41,};
static const uint64_t s373[] = {41,};
static const uint64_t s405[] = {105,102,32,40,33,40,};
static const uint64_t s410[] = {41,41,32,114,116,95,102,97,105,108,40,};
static const uint64_t s417[] = {44,32,};
static const uint64_t s424[] = {41,59,};
static const uint64_t s576[] = {44,32,};
static const uint64_t s595[] = {32,118,95,};
static const uint64_t s618[] = {118,111,105,100,};
static const uint64_t s671[] = {44,32,};
static const uint64_t s677[] = {118,95,};
static const uint64_t s796[] = {32,};
static const uint64_t s801[] = {40,};
static const uint64_t s805[] = {41,};
static const uint64_t s840[] = {105,102,32,40,};
static const uint64_t s849[] = {41,32,123,};
static const uint64_t s858[] = {125,32,101,108,115,101,32,123,};
static const uint64_t s872[] = {105,102,32,40,};
static const uint64_t s881[] = {41,32,123,};
static const uint64_t s890[] = {125,32,101,108,115,101,32,123,};
static const uint64_t s909[] = {38,38,};
static const uint64_t s912[] = {124,124,};
static const uint64_t s925[] = {98,111,111,108,32,};
static const uint64_t s928[] = {32,61,32,};
static const uint64_t s934[] = {59,};
static const uint64_t s939[] = {38,38,};
static const uint64_t s941[] = {105,102,32,40,};
static const uint64_t s943[] = {105,102,32,40,33,};
static const uint64_t s951[] = {41,32,123,};
static const uint64_t s1035[] = {46,117,46,112,95,};
static const uint64_t s1039[] = {118,95,};
static const uint64_t s1121[] = {103,111,116,111,32,};
static const uint64_t s1122[] = {115,107,105,112,};
static const uint64_t s1125[] = {59,};
static const uint64_t s1130[] = {99,111,110,100,};
static const uint64_t s1133[] = {58,};
static const uint64_t s1134[] = {32,123,};
static const uint64_t s1157[] = {103,111,116,111,32,};
static const uint64_t s1158[] = {115,107,105,112,};
static const uint64_t s1161[] = {59,};
static const uint64_t s1166[] = {103,111,};
static const uint64_t s1169[] = {58,};
static const uint64_t s1170[] = {32,123,};
static const uint64_t s1256[] = {114,112,112,118,95,};
static const uint64_t s1258[] = {95,95,};
static const uint64_t s1261[] = {0};
static const uint64_t s1265[] = {46,116,97,103,32,61,61,32,};
static const uint64_t s1286[] = {123,};
static const uint64_t s1291[] = {105,102,32,40,};
static const uint64_t s1293[] = {41,32,123,};
static const uint64_t s1297[] = {125,32,101,108,115,101,32,123,};
static const uint64_t s1299[] = {125,32,101,108,115,101,32,105,102,32,40,};
static const uint64_t s1301[] = {41,32,123,};
static const uint64_t s1369[] = {103,111,116,111,32,};
static const uint64_t s1370[] = {103,111,};
static const uint64_t s1373[] = {59,};
static const uint64_t s1378[] = {97,102,116,};
static const uint64_t s1381[] = {58,};
static const uint64_t s1382[] = {32,59,};
static const uint64_t s1407[] = {32,61,32,49,59,32,103,111,116,111,32,};
static const uint64_t s1408[] = {103,111,};
static const uint64_t s1411[] = {59,32,125,32,};
static const uint64_t s1414[] = {105,102,32,40,};
static const uint64_t s1415[] = {114,97,110,};
static const uint64_t s1418[] = {41,32,123,32,};
static const uint64_t s1422[] = {112,104,97,115,101,};
static const uint64_t s1426[] = {111,110,101,};
static const uint64_t s1429[] = {58,32,59,};
static const uint64_t s1433[] = {32,61,32,50,59,32,103,111,116,111,32,};
static const uint64_t s1434[] = {103,111,};
static const uint64_t s1437[] = {59,32,};
static const uint64_t s1440[] = {112,104,97,115,101,};
static const uint64_t s1444[] = {116,119,111,};
static const uint64_t s1447[] = {58,};
static const uint64_t s1448[] = {32,59,};
static const uint64_t s1459[] = {103,111,116,111,32,};
static const uint64_t s1460[] = {99,111,110,100,};
static const uint64_t s1463[] = {59,};
static const uint64_t s1468[] = {98,111,100,121,};
static const uint64_t s1471[] = {58,};
static const uint64_t s1472[] = {32,59,};
static const uint64_t s1487[] = {114,97,110,};
static const uint64_t s1490[] = {32,61,32,116,114,117,101,59,};
static const uint64_t s1491[] = {0};
static const uint64_t s1519[] = {32,};
static const uint64_t s1522[] = {59,};
static const uint64_t s1550[] = {123,};
static const uint64_t s1557[] = {123,};
static const uint64_t s1564[] = {98,111,111,108,32,};
static const uint64_t s1565[] = {114,97,110,};
static const uint64_t s1568[] = {32,61,32,102,97,108,115,101,59,};
static const uint64_t s1573[] = {114,116,95,110,117,109,32,};
static const uint64_t s1574[] = {119,97,115,};
static const uint64_t s1577[] = {32,61,32,48,59,};
static const uint64_t s1582[] = {40,118,111,105,100,41,};
static const uint64_t s1583[] = {114,97,110,};
static const uint64_t s1586[] = {59,};
static const uint64_t s1591[] = {40,118,111,105,100,41,};
static const uint64_t s1592[] = {119,97,115,};
static const uint64_t s1595[] = {59,};
static const uint64_t s1600[] = {105,110,116,32,};
static const uint64_t s1601[] = {112,104,97,115,101,};
static const uint64_t s1604[] = {32,61,32,48,59,};
static const uint64_t s1609[] = {40,118,111,105,100,41,};
static const uint64_t s1610[] = {112,104,97,115,101,};
static const uint64_t s1613[] = {59,};
static const uint64_t s1618[] = {102,111,114,32,40,59,59,41,32,123,};
static const uint64_t s1625[] = {103,111,116,111,32,};
static const uint64_t s1626[] = {115,107,105,112,};
static const uint64_t s1629[] = {59,};
static const uint64_t s1634[] = {103,111,};
static const uint64_t s1637[] = {58,};
static const uint64_t s1638[] = {32,123,};
static const uint64_t s1656[] = {105,102,32,40,48,41,32,123,};
static const uint64_t s1713[] = {114,112,112,95,};
static const uint64_t s1715[] = {32,123,};
static const uint64_t s1716[] = {0};
static const uint64_t s1720[] = {118,95,};
static const uint64_t s1732[] = {32,};
static const uint64_t s1738[] = {59,};
static const uint64_t s1743[] = {40,118,111,105,100,41,};
static const uint64_t s1745[] = {59,};
static const uint64_t s1796[] = {43,};
static const uint64_t s1798[] = {97,100,100,};
static const uint64_t s1803[] = {45,};
static const uint64_t s1805[] = {115,117,98,};
static const uint64_t s1810[] = {42,};
static const uint64_t s1812[] = {109,117,108,};
static const uint64_t s1817[] = {47,};
static const uint64_t s1819[] = {100,105,118,};
static const uint64_t s1824[] = {37,};
static const uint64_t s1826[] = {109,111,100,};
static const uint64_t s1837[] = {114,116,95,};
static const uint64_t s1841[] = {47,};
static const uint64_t s1844[] = {37,};
static const uint64_t s1848[] = {114,116,95,102,108,111,111,114,};
static const uint64_t s1852[] = {114,116,95,99,};
static const uint64_t s1859[] = {44,32,};
static const uint64_t s1865[] = {40,};
static const uint64_t s1870[] = {44,32,};
static const uint64_t s1875[] = {41,};
static const uint64_t s1890[] = {38,38,};
static const uint64_t s1894[] = {124,124,};
static const uint64_t s1898[] = {40,};
static const uint64_t s1900[] = {32,};
static const uint64_t s1903[] = {32,};
static const uint64_t s1905[] = {41,};
static const uint64_t s1979[] = {114,116,95,102,105,116,40,};
static const uint64_t s1981[] = {44,32,};
static const uint64_t s1988[] = {41,};
static const uint64_t s1997[] = {44,32,};
static const uint64_t s2053[] = {108,101,110,};
static const uint64_t s2056[] = {40,114,116,95,110,117,109,41,};
static const uint64_t s2058[] = {46,108,101,110,};
static const uint64_t s2062[] = {46,108,101,110,};
static const uint64_t s2079[] = {112,111,112,};
static const uint64_t s2081[] = {114,116,95,112,111,112,40,};
static const uint64_t s2083[] = {44,32,};
static const uint64_t s2096[] = {41,};
static const uint64_t s2103[] = {112,117,115,104,};
static const uint64_t s2111[] = {105,116,101,109,};
static const uint64_t s2132[] = {114,116,95,112,117,115,104,40,};
static const uint64_t s2134[] = {44,32,38,};
static const uint64_t s2139[] = {44,32,115,105,122,101,111,102,32,};
static const uint64_t s2141[] = {41,};
static const uint64_t s2157[] = {114,101,97,100,95,102,105,108,101,};
static const uint64_t s2160[] = {119,114,105,116,101,95,102,105,108,101,};
static const uint64_t s2164[] = {112,114,105,110,116,};
static const uint64_t s2167[] = {114,116,95,};
static const uint64_t s2169[] = {40,};
static const uint64_t s2178[] = {41,};
static const uint64_t s2192[] = {114,112,112,95,};
static const uint64_t s2194[] = {40,};
static const uint64_t s2203[] = {41,};
static const uint64_t s2310[] = {114,116,95,115,108,105,99,101,32,};
static const uint64_t s2312[] = {32,61,32,123,48,44,32,48,44,32,48,125,59,};
static const uint64_t s2321[] = {114,116,95,115,108,105,99,101,32,};
static const uint64_t s2323[] = {32,61,32,123,};
static const uint64_t s2328[] = {115,};
static const uint64_t s2331[] = {44,32,};
static const uint64_t s2333[] = {44,32,48,125,59,};
static const uint64_t s2339[] = {97,};
static const uint64_t s2354[] = {32,42,};
static const uint64_t s2358[] = {32,61,32,114,116,95,97,108,108,111,99,40,};
static const uint64_t s2360[] = {32,42,32,115,105,122,101,111,102,32,42,};
static const uint64_t s2363[] = {41,59,};
static const uint64_t s2403[] = {114,116,95,102,105,116,40,};
static const uint64_t s2405[] = {44,32,};
static const uint64_t s2412[] = {41,};
static const uint64_t s2418[] = {91,};
static const uint64_t s2422[] = {93,32,61,32,};
static const uint64_t s2428[] = {59,};
static const uint64_t s2438[] = {114,116,95,115,108,105,99,101,32,};
static const uint64_t s2440[] = {32,61,32,123,};
static const uint64_t s2446[] = {44,32,};
static const uint64_t s2448[] = {44,32,48,125,59,};
static const uint64_t s2661[] = {44,};
static const uint64_t s2675[] = {48,};
static const uint64_t s2679[] = {115,116,97,116,105,99,32,99,111,110,115,116,32,117,105,110,116,54,52,95,116,32,};
static const uint64_t s2680[] = {115,};
static const uint64_t s2683[] = {91,93,32,61,32,123,};
static const uint64_t s2689[] = {125,59,};
static const uint64_t s2726[] = {114,116,95,115,108,105,99,101,32,};
static const uint64_t s2729[] = {32,61,32,123,};
static const uint64_t s2734[] = {115,};
static const uint64_t s2737[] = {44,32,};
static const uint64_t s2740[] = {44,32,48,125,59,};
static const uint64_t s2780[] = {97,116,};
static const uint64_t s2784[] = {117,105,110,116,54,52,95,116,32,};
static const uint64_t s2786[] = {32,61,32,114,116,95,105,110,100,101,120,40,};
static const uint64_t s2790[] = {44,32,};
static const uint64_t s2797[] = {44,32,};
static const uint64_t s2801[] = {41,59,};
static const uint64_t s2806[] = {40,40,99,111,110,115,116,32,};
static const uint64_t s2812[] = {32,42,41,};
static const uint64_t s2817[] = {46,100,97,116,97,41,91,};
static const uint64_t s2819[] = {93,};
static const uint64_t s2894[] = {114,116,95,102,105,116,40,};
static const uint64_t s2896[] = {44,32,};
static const uint64_t s2903[] = {41,};
static const uint64_t s2908[] = {46,102,95,};
static const uint64_t s2913[] = {32,61,32,};
static const uint64_t s2919[] = {44,32,};
static const uint64_t s2936[] = {32,};
static const uint64_t s2943[] = {32,61,32,123,};
static const uint64_t s2945[] = {125,59,};
static const uint64_t s2982[] = {114,112,112,118,95,};
static const uint64_t s2987[] = {95,95,};
static const uint64_t s2990[] = {0};
static const uint64_t s2994[] = {46,116,97,103,32,61,32,};
static const uint64_t s3015[] = {114,116,95,102,105,116,40,};
static const uint64_t s3017[] = {44,32,};
static const uint64_t s3024[] = {41,};
static const uint64_t s3029[] = {44,32,46,117,46,112,95,};
static const uint64_t s3031[] = {32,61,32,};
static const uint64_t s3047[] = {32,};
static const uint64_t s3054[] = {32,61,32,123,};
static const uint64_t s3056[] = {125,59,};
static const uint64_t s3163[] = {33,40,};
static const uint64_t s3165[] = {41,};
static const uint64_t s3183[] = {46,102,95,};
static const uint64_t s3207[] = {118,95,};
static const uint64_t s3233[] = {40,118,111,105,100,41,};
static const uint64_t s3235[] = {59,};
static const uint64_t s3242[] = {118,95,};
static const uint64_t s3268[] = {40,118,111,105,100,41,};
static const uint64_t s3270[] = {59,};
static const uint64_t s3277[] = {118,95,};
static const uint64_t s3295[] = {32,61,32,};
static const uint64_t s3297[] = {59,};
static const uint64_t s3310[] = {114,101,113,117,105,114,101,115,32,102,97,105,108,101,100,32,99,97,108,108,105,110,103,32,};
static const uint64_t s3339[] = {32,98,114,111,107,101,32,105,116,115,32,112,114,111,109,105,115,101,32,40,101,110,115,117,114,101,115,41,};
static const uint64_t s3361[] = {108,111,111,112,32,105,110,118,97,114,105,97,110,116,32,102,97,105,108,101,100,};
static const uint64_t s3448[] = {110,111,119,};
static const uint64_t s3452[] = {119,97,115,};
static const uint64_t s3457[] = {114,116,95,110,117,109,32,};
static const uint64_t s3459[] = {32,61,32,};
static const uint64_t s3461[] = {59,};
static const uint64_t s3466[] = {105,102,32,40,};
static const uint64_t s3467[] = {112,104,97,115,101,};
static const uint64_t s3470[] = {32,61,61,32,49,32,38,38,32,33,40,};
static const uint64_t s3474[] = {32,62,61,32,48,32,38,38,32,};
static const uint64_t s3477[] = {32,60,32,};
static const uint64_t s3481[] = {41,41,32,114,116,95,102,97,105,108,40,};
static const uint64_t s3485[] = {44,32,};
static const uint64_t s3489[] = {108,111,111,112,32,109,101,97,115,117,114,101,32,100,105,100,32,110,111,116,32,100,101,99,114,101,97,115,101,};
static const uint64_t s3491[] = {41,59,};
static const uint64_t s3503[] = {32,61,32,};
static const uint64_t s3505[] = {59,};
static const uint64_t s3541[] = {32,61,32,};
static const uint64_t s3543[] = {59,};
static const uint64_t s3549[] = {125,};
static const uint64_t s3556[] = {125,};
static const uint64_t s3563[] = {125,};
static const uint64_t s3570[] = {103,111,116,111,32,};
static const uint64_t s3571[] = {97,102,116,};
static const uint64_t s3574[] = {59,};
static const uint64_t s3579[] = {125,};
static const uint64_t s3583[] = {115,107,105,112,};
static const uint64_t s3586[] = {58,};
static const uint64_t s3587[] = {32,59,};
static const uint64_t s3605[] = {125,};
static const uint64_t s3655[] = {118,95,};
static const uint64_t s3669[] = {40,};
static const uint64_t s3673[] = {41,};
static const uint64_t s3679[] = {32,61,32,};
static const uint64_t s3681[] = {59,};
static const uint64_t s3697[] = {32,61,32,};
static const uint64_t s3699[] = {59,};
static const uint64_t s3737[] = {103,111,116,111,32,};
static const uint64_t s3738[] = {103,111,};
static const uint64_t s3741[] = {59,};
static const uint64_t s3746[] = {97,102,116,};
static const uint64_t s3749[] = {58,};
static const uint64_t s3750[] = {32,59,};
static const uint64_t s3766[] = {114,101,116,117,114,110,32,};
static const uint64_t s3768[] = {59,};
static const uint64_t s3773[] = {125,};
static const uint64_t s3831[] = {32,61,32,};
static const uint64_t s3833[] = {59,};
static const uint64_t s3846[] = {125,};
static const uint64_t s3860[] = {125,};
static const uint64_t s3877[] = {38,38,};
static const uint64_t s3880[] = {124,124,};
static const uint64_t s3892[] = {32,61,32,};
static const uint64_t s3894[] = {59,};
static const uint64_t s3900[] = {125,};
static const uint64_t s3922[] = {32,61,32,};
static const uint64_t s3924[] = {59,};
static const uint64_t s3937[] = {125,};
static const uint64_t s3951[] = {125,};
static const uint64_t s3962[] = {105,102,32,40,33,40,};
static const uint64_t s3967[] = {41,41,32,98,114,101,97,107,59,};
static const uint64_t s3975[] = {103,111,116,111,32,};
static const uint64_t s3976[] = {98,111,100,121,};
static const uint64_t s3979[] = {59,};
static const uint64_t s3984[] = {125,};
static const uint64_t s3988[] = {115,107,105,112,};
static const uint64_t s3991[] = {58,};
static const uint64_t s3992[] = {32,59,};
static const uint64_t s4004[] = {105,102,32,40,};
static const uint64_t s4005[] = {112,104,97,115,101,};
static const uint64_t s4008[] = {32,61,61,32,49,41,32,103,111,116,111,32,};
static const uint64_t s4013[] = {111,110,101,};
static const uint64_t s4016[] = {59,};
static const uint64_t s4021[] = {103,111,116,111,32,};
static const uint64_t s4022[] = {116,119,111,};
static const uint64_t s4025[] = {59,};
static const uint64_t s4032[] = {103,111,116,111,32,};
static const uint64_t s4033[] = {97,102,116,};
static const uint64_t s4036[] = {59,};
static const uint64_t s4044[] = {125,};
static const uint64_t s4048[] = {115,107,105,112,};
static const uint64_t s4051[] = {58,};
static const uint64_t s4052[] = {32,59,};
static const uint64_t s4331[] = {109,97,105,110,};
static const uint64_t s4390[] = {114,112,112,118,95,};
static const uint64_t s4393[] = {95,95,};
static const uint64_t s4397[] = {44,32,};
static const uint64_t s4408[] = {32,112,95,};
static const uint64_t s4410[] = {32,102,95,};
static const uint64_t s4426[] = {59,32,};
static const uint64_t s4443[] = {101,110,117,109,32,123,32,};
static const uint64_t s4445[] = {125,59,};
static const uint64_t s4449[] = {117,105,110,116,54,52,95,116,32,116,97,103,59,32,};
static const uint64_t s4456[] = {117,110,105,111,110,32,123,32,};
static const uint64_t s4458[] = {125,32,117,59,32,};
static const uint64_t s4466[] = {116,121,112,101,100,101,102,32,115,116,114,117,99,116,32,123,32,};
static const uint64_t s4468[] = {125,32,114,112,112,115,95,};
static const uint64_t s4475[] = {59,};
static const uint64_t s4687[] = {0};
static const uint64_t s4689[] = {59,};
static const uint64_t s4701[] = {114,112,112,95,};
static const uint64_t s4703[] = {59,};
static const uint64_t s4746[] = {47,42,32,110,101,115,116,101,100,32,116,111,111,32,100,101,101,112,108,121,32,116,111,32,112,114,105,110,116,32,42,47,};
static const uint64_t s4754[] = {105,};
static const uint64_t s4758[] = {112,117,116,99,104,97,114,40,57,49,41,59,32,102,111,114,32,40,117,105,110,116,54,52,95,116,32,};
static const uint64_t s4760[] = {32,61,32,48,59,32,};
static const uint64_t s4764[] = {32,60,32,};
static const uint64_t s4766[] = {46,108,101,110,59,32,};
static const uint64_t s4774[] = {43,43,41,32,123,};
static const uint64_t s4779[] = {105,102,32,40,};
static const uint64_t s4781[] = {41,32,123,32,112,117,116,99,104,97,114,40,52,52,41,59,32,112,117,116,99,104,97,114,40,51,50,41,59,32,125,};
static const uint64_t s4788[] = {40,40,99,111,110,115,116,32,};
static const uint64_t s4793[] = {32,42,41,};
static const uint64_t s4798[] = {46,100,97,116,97,41,91,};
static const uint64_t s4800[] = {93,};
static const uint64_t s4814[] = {125,32,112,117,116,99,104,97,114,40,57,51,41,59,};
static const uint64_t s4822[] = {112,114,105,110,116,102,40,};
static const uint64_t s4823[] = {37,108,108,117,};
static const uint64_t s4825[] = {44,32,40,117,110,115,105,103,110,101,100,32,108,111,110,103,32,108,111,110,103,41,};
static const uint64_t s4831[] = {41,59,};
static const uint64_t s4840[] = {116,114,117,101,};
static const uint64_t s4842[] = {32,58,32,};
static const uint64_t s4843[] = {102,97,108,115,101,};
static const uint64_t s4848[] = {102,112,117,116,115,40,};
static const uint64_t s4850[] = {32,63,32,};
static const uint64_t s4853[] = {44,32,115,116,100,111,117,116,41,59,};
static const uint64_t s4884[] = {32,123,32,};
static const uint64_t s4889[] = {102,112,117,116,115,40,};
static const uint64_t s4891[] = {44,32,115,116,100,111,117,116,41,59,};
static const uint64_t s4923[] = {114,112,112,118,95,};
static const uint64_t s4926[] = {95,95,};
static const uint64_t s4930[] = {41,32,123,};
static const uint64_t s4936[] = {105,102,32,40,};
static const uint64_t s4938[] = {101,108,115,101,32,105,102,32,40,};
static const uint64_t s4945[] = {46,116,97,103,32,61,61,32,};
static const uint64_t s4953[] = {58,58,};
static const uint64_t s4967[] = {102,112,117,116,115,40,};
static const uint64_t s4970[] = {44,32,115,116,100,111,117,116,41,59,};
static const uint64_t s4977[] = {46,117,46,112,95,};
static const uint64_t s4993[] = {112,117,116,99,104,97,114,40,52,49,41,59,};
static const uint64_t s4999[] = {125,};
static const uint64_t s5007[] = {112,117,116,99,104,97,114,40,52,52,41,59,32,112,117,116,99,104,97,114,40,51,50,41,59,};
static const uint64_t s5014[] = {58,32,};
static const uint64_t s5019[] = {102,112,117,116,115,40,};
static const uint64_t s5021[] = {44,32,115,116,100,111,117,116,41,59,};
static const uint64_t s5026[] = {46,102,95,};
static const uint64_t s5053[] = {102,112,117,116,115,40,};
static const uint64_t s5054[] = {32,125,};
static const uint64_t s5056[] = {44,32,115,116,100,111,117,116,41,59,};
static const uint64_t s5129[] = {109,97,105,110,};
static const uint64_t s5179[] = {105,111,};
static const uint64_t s5193[] = {105,110,116,32,109,97,105,110,40,105,110,116,32,97,114,103,99,44,32,99,104,97,114,32,42,42,97,114,103,118,41,32,123,};
static const uint64_t s5201[] = {105,102,32,40,97,114,103,99,32,33,61,32,50,41,32,114,101,116,117,114,110,32,50,59,};
static const uint64_t s5205[] = {115,105,122,101,95,116,32,110,32,61,32,115,116,114,108,101,110,40,97,114,103,118,91,49,93,41,59,};
static const uint64_t s5209[] = {117,105,110,116,54,52,95,116,32,42,98,121,116,101,115,32,61,32,114,116,95,97,108,108,111,99,40,110,32,42,32,115,105,122,101,111,102,32,42,98,121,116,101,115,41,59,};
static const uint64_t s5213[] = {102,111,114,32,40,115,105,122,101,95,116,32,105,32,61,32,48,59,32,105,32,60,32,110,59,32,105,43,43,41,32,98,121,116,101,115,91,105,93,32,61,32,40,117,110,115,105,103,110,101,100,32,99,104,97,114,41,97,114,103,118,91,49,93,91,105,93,59,};
static const uint64_t s5216[] = {40,114,116,95,115,108,105,99,101,41,123,98,121,116,101,115,44,32,110,44,32,48,125,};
static const uint64_t s5220[] = {40,118,111,105,100,41,97,114,103,99,59,32,40,118,111,105,100,41,97,114,103,118,59,};
static const uint64_t s5225[] = {114,112,112,95,109,97,105,110,40,};
static const uint64_t s5227[] = {41,};
static const uint64_t s5235[] = {114,};
static const uint64_t s5247[] = {114,112,112,95,102,114,101,101,95,97,108,108,40,41,59,};
static const uint64_t s5251[] = {114,101,116,117,114,110,32,114,32,62,32,50,53,53,32,63,32,50,53,53,32,58,32,40,105,110,116,41,114,59,};
static const uint64_t s5257[] = {114,112,112,95,102,114,101,101,95,97,108,108,40,41,59,};
static const uint64_t s5261[] = {114,101,116,117,114,110,32,114,32,63,32,48,32,58,32,49,59,};
static const uint64_t s5267[] = {114,};
static const uint64_t s5274[] = {112,117,116,99,104,97,114,40,49,48,41,59,};
static const uint64_t s5278[] = {114,112,112,95,102,114,101,101,95,97,108,108,40,41,59,};
static const uint64_t s5282[] = {114,101,116,117,114,110,32,48,59,};
static const uint64_t s5290[] = {125,};
static const uint64_t s5369[] = {35,105,110,99,108,117,100,101,32,60,115,116,100,98,111,111,108,46,104,62,};
static const uint64_t s5373[] = {35,105,110,99,108,117,100,101,32,60,115,116,100,105,110,116,46,104,62,};
static const uint64_t s5377[] = {115,116,114,117,99,116,32,114,116,95,108,105,115,116,59,};
static const uint64_t s5381[] = {116,121,112,101,100,101,102,32,115,116,114,117,99,116,32,123,32,99,111,110,115,116,32,118,111,105,100,32,42,100,97,116,97,59,32,117,105,110,116,54,52,95,116,32,108,101,110,59,32,115,116,114,117,99,116,32,114,116,95,108,105,115,116,32,42,108,105,115,116,59,32,125,32,114,116,95,115,108,105,99,101,59,};
static const uint64_t s5485[] = {114,117,110,116,105,109,101,47,114,112,112,95,114,117,110,116,105,109,101,46,99,};
static const uint64_t s5491[] = {99,97,110,110,111,116,32,114,101,97,100,32,116,104,101,32,102,105,108,101,115,32,111,102,32,};
static const uint64_t s5502[] = {99,97,110,110,111,116,32,114,101,97,100,32,114,117,110,116,105,109,101,47,114,112,112,95,114,117,110,116,105,109,101,46,99,};
static const uint64_t s5565[] = {98,117,105,108,100,47,111,117,116,46,99,};
static const uint64_t s5568[] = {119,114,111,116,101,32,98,117,105,108,100,47,111,117,116,46,99,};
static const uint64_t s5573[] = {99,97,110,110,111,116,32,119,114,105,116,101,32,98,117,105,108,100,47,111,117,116,46,99,};
static const uint64_t s5588[] = {99,97,110,110,111,116,32,112,97,114,115,101,32,116,104,105,115,};
static const uint64_t s5818[] = {63,};
static const uint64_t s5824[] = {117,54,52,};
static const uint64_t s5831[] = {98,111,111,108,};
static const uint64_t s5838[] = {110,111,32,118,97,108,117,101,};
static const uint64_t s5889[] = {91,};
static const uint64_t s5892[] = {93,};
static const uint64_t s5943[] = {101,120,112,101,99,116,101,100,32,};
static const uint64_t s5950[] = {44,32,102,111,117,110,100,32,};
static const uint64_t s6534[] = {117,54,52,};
static const uint64_t s6539[] = {98,111,111,108,};
static const uint64_t s7281[] = {38,38,};
static const uint64_t s7284[] = {124,124,};
static const uint64_t s7303[] = {61,61,};
static const uint64_t s7306[] = {33,61,};
static const uint64_t s7325[] = {111,110,108,121,32,110,117,109,98,101,114,115,32,97,110,100,32,98,111,111,108,115,32,99,97,110,32,98,101,32,99,111,109,112,97,114,101,100,};
static const uint64_t s7354[] = {43,};
static const uint64_t s7357[] = {45,};
static const uint64_t s7361[] = {42,};
static const uint64_t s7365[] = {47,};
static const uint64_t s7369[] = {37,};
static const uint64_t s7429[] = {108,101,110,};
static const uint64_t s7432[] = {112,111,112,};
static const uint64_t s7436[] = {112,117,115,104,};
static const uint64_t s7450[] = {101,120,112,101,99,116,101,100,32,97,32,108,105,115,116,};
static const uint64_t s7456[] = {108,101,110,};
static const uint64_t s7462[] = {112,111,112,};
static const uint64_t s7470[] = {97,110,32,101,109,112,116,121,32,108,105,115,116,32,104,97,115,32,110,111,116,104,105,110,103,32,116,111,32,114,101,109,111,118,101,};
static const uint64_t s7493[] = {99,97,110,110,111,116,32,116,101,108,108,32,119,104,97,116,32,116,104,105,115,32,108,105,115,116,32,104,111,108,100,115,};
static const uint64_t s7527[] = {114,101,97,100,95,102,105,108,101,};
static const uint64_t s7534[] = {119,114,105,116,101,95,102,105,108,101,};
static const uint64_t s7581[] = {108,101,110,};
static const uint64_t s7584[] = {112,111,112,};
static const uint64_t s7588[] = {112,117,115,104,};
static const uint64_t s7592[] = {114,101,97,100,95,102,105,108,101,};
static const uint64_t s7596[] = {119,114,105,116,101,95,102,105,108,101,};
static const uint64_t s7600[] = {112,114,105,110,116,};
static const uint64_t s7739[] = {99,97,110,110,111,116,32,116,101,108,108,32,119,104,97,116,32,116,104,105,115,32,108,105,115,116,32,104,111,108,100,115,};
static const uint64_t s7833[] = {97,110,32,101,109,112,116,121,32,108,105,115,116,32,104,97,115,32,110,111,116,104,105,110,103,32,116,111,32,114,101,97,100,};
static const uint64_t s7853[] = {101,120,112,101,99,116,101,100,32,97,32,108,105,115,116,};
static const uint64_t s7992[] = {116,104,101,114,101,32,105,115,32,110,111,32,102,105,101,108,100,32,};
static const uint64_t s8169[] = {32,110,101,101,100,115,32,101,97,99,104,32,111,102,32,105,116,115,32,102,105,101,108,100,115,32,111,110,99,101,};
static const uint64_t s8276[] = {119,114,111,110,103,32,110,117,109,98,101,114,32,111,102,32,118,97,108,117,101,115,32,102,111,114,32,};
static const uint64_t s8309[] = {116,104,101,114,101,32,105,115,32,110,111,32,118,97,114,105,97,110,116,32,};
static const uint64_t s8437[] = {116,104,105,115,32,105,102,32,110,101,101,100,115,32,97,110,32,101,108,115,101,32,119,105,116,104,32,97,32,118,97,108,117,101,};
static const uint64_t s8456[] = {101,118,101,114,121,32,98,114,97,110,99,104,32,110,101,101,100,115,32,97,32,118,97,108,117,101,};
static const uint64_t s8561[] = {109,97,116,99,104,32,110,101,101,100,115,32,97,110,32,101,110,117,109,};
static const uint64_t s8605[] = {95,32,109,117,115,116,32,98,101,32,116,104,101,32,108,97,115,116,32,97,114,109,};
static const uint64_t s8611[] = {95,};
static const uint64_t s8638[] = {116,104,101,114,101,32,105,115,32,110,111,32,118,97,114,105,97,110,116,32,};
static const uint64_t s8650[] = {32,105,115,32,99,111,118,101,114,101,100,32,116,119,105,99,101,};
static const uint64_t s8677[] = {119,114,111,110,103,32,110,117,109,98,101,114,32,111,102,32,110,97,109,101,115,32,102,111,114,32,};
static const uint64_t s8700[] = {101,118,101,114,121,32,97,114,109,32,111,102,32,116,104,105,115,32,109,97,116,99,104,32,110,101,101,100,115,32,97,32,118,97,108,117,101,};
static const uint64_t s8775[] = {109,97,116,99,104,32,100,111,101,115,32,110,111,116,32,99,111,118,101,114,32,};
static const uint64_t s8855[] = {97,32,108,111,111,112,32,98,111,100,121,32,99,97,110,110,111,116,32,101,110,100,32,105,110,32,97,32,118,97,108,117,101,};
static const uint64_t s9097[] = {117,110,107,110,111,119,110,32,116,121,112,101,};
static const uint64_t s9130[] = {117,110,107,110,111,119,110,32,110,97,109,101,32,};
static const uint64_t s9400[] = {32,105,115,32,97,108,114,101,97,100,121,32,100,101,99,108,97,114,101,100,};
static const uint64_t s9439[] = {32,105,115,32,97,108,114,101,97,100,121,32,100,101,99,108,97,114,101,100,};
static const uint64_t s9474[] = {32,105,115,32,97,108,114,101,97,100,121,32,100,101,99,108,97,114,101,100,};
static const uint64_t s9582[] = {32,105,115,32,110,111,116,32,97,32,109,117,116,97,98,108,101,32,118,97,114,105,97,98,108,101,32,104,101,114,101,};
static const uint64_t s9603[] = {117,110,107,110,111,119,110,32,110,97,109,101,32,};
static const uint64_t s9836[] = {32,105,115,32,97,108,114,101,97,100,121,32,100,101,99,108,97,114,101,100,};
static const uint64_t s9885[] = {119,114,105,116,101,32,116,104,101,32,116,121,112,101,32,111,102,32,};
static const uint64_t s10083[] = {58,32,110,111,32,112,114,111,98,108,101,109,115,32,102,111,117,110,100,32,40,};
static const uint64_t s10091[] = {32,102,117,110,99,116,105,111,110,115,41,};
static const uint64_t s11043[] = {97,108,108,111,99,};
static const uint64_t s11047[] = {98,108,111,99,107,};
static const uint64_t s11052[] = {112,97,110,105,99,};
static const uint64_t s11057[] = {100,105,118,101,114,103,101,};
static const uint64_t s11062[] = {109,109,105,111,};
static const uint64_t s11067[] = {115,112,97,119,110,};
static const uint64_t s11072[] = {110,101,116,};
static const uint64_t s11077[] = {102,115,};
static const uint64_t s11082[] = {105,111,};
static const uint64_t s11194[] = {0};
static const uint64_t s11223[] = {119,114,105,116,101,95,102,105,108,101,};
static const uint64_t s11246[] = {0};
static const uint64_t s11254[] = {112,114,105,110,116,};
static const uint64_t s11259[] = {105,111,};
static const uint64_t s11269[] = {97,108,108,111,99,};
static const uint64_t s11278[] = {102,115,};
static const uint64_t s11315[] = {108,101,110,};
static const uint64_t s11319[] = {112,111,112,};
static const uint64_t s11332[] = {112,117,115,104,};
static const uint64_t s11353[] = {0};
static const uint64_t s11366[] = {97,108,108,111,99,};
static const uint64_t s11376[] = {0};
static const uint64_t s11388[] = {114,101,97,100,95,102,105,108,101,};
static const uint64_t s11392[] = {119,114,105,116,101,95,102,105,108,101,};
static const uint64_t s11397[] = {112,114,105,110,116,};
static const uint64_t s11442[] = {0};
static const uint64_t s11495[] = {0};
static const uint64_t s11742[] = {0};
static const uint64_t s11837[] = {0};
static const uint64_t s11846[] = {97,108,108,111,99,};
static const uint64_t s11856[] = {0};
static const uint64_t s12198[] = {100,105,118,101,114,103,101,};
static const uint64_t s12216[] = {0};
static const uint64_t s12780[] = {58,32,108,105,110,101,32,};
static const uint64_t s12789[] = {58,32,};
static const uint64_t s12802[] = {117,110,107,110,111,119,110,32,102,117,110,99,116,105,111,110,32,};
static const uint64_t s12811[] = {32,116,97,107,101,115,32,};
static const uint64_t s12819[] = {32,97,114,103,117,109,101,110,116,115,};
static const uint64_t s12826[] = {32,99,97,108,108,115,32,};
static const uint64_t s12833[] = {32,98,117,116,32,100,111,101,115,32,110,111,116,32,100,101,99,108,97,114,101,58,32,};
static const uint64_t s12841[] = {99,111,110,116,114,97,99,116,115,32,109,117,115,116,32,98,101,32,112,117,114,101,44,32,98,117,116,32,};
static const uint64_t s12847[] = {32,104,97,115,32,101,102,102,101,99,116,115,};
static const uint64_t s12852[] = {99,111,110,116,114,97,99,116,115,32,99,97,110,110,111,116,32,98,117,105,108,100,32,108,105,115,116,115,32,97,116,32,114,117,110,32,116,105,109,101,};
static const uint64_t s12858[] = {32,98,117,105,108,100,115,32,97,32,108,105,115,116,32,97,116,32,114,117,110,32,116,105,109,101,44,32,115,111,32,105,116,32,110,101,101,100,115,32,116,104,101,32,97,108,108,111,99,32,101,102,102,101,99,116,};
static const uint64_t s12863[] = {117,110,107,110,111,119,110,32,101,102,102,101,99,116,58,32,};
static const uint64_t s12872[] = {32,105,115,32,114,101,99,117,114,115,105,118,101,44,32,115,111,32,105,116,32,110,101,101,100,115,32,100,101,99,114,101,97,115,101,115,32,111,114,32,116,104,101,32,100,105,118,101,114,103,101,32,101,102,102,101,99,116,};
static const uint64_t s12941[] = {58,32,101,118,101,114,121,32,102,117,110,99,116,105,111,110,32,100,111,101,115,32,111,110,108,121,32,119,104,97,116,32,105,116,32,100,101,99,108,97,114,101,115,32,40,};
static const uint64_t s12949[] = {32,102,117,110,99,116,105,111,110,115,41,};
static const uint64_t s13349[] = {102,110,};
static const uint64_t s13356[] = {101,120,116,101,114,110,};
static const uint64_t s13363[] = {115,116,114,117,99,116,};
static const uint64_t s13370[] = {101,110,117,109,};
static const uint64_t s13377[] = {108,101,116,};
static const uint64_t s13384[] = {109,117,116,};
static const uint64_t s13391[] = {105,102,};
static const uint64_t s13398[] = {101,108,115,101,};
static const uint64_t s13405[] = {119,104,105,108,101,};
static const uint64_t s13412[] = {109,97,116,99,104,};
static const uint64_t s13419[] = {116,114,117,101,};
static const uint64_t s13426[] = {102,97,108,115,101,};
static const uint64_t s13433[] = {114,101,113,117,105,114,101,115,};
static const uint64_t s13440[] = {101,110,115,117,114,101,115,};
static const uint64_t s13447[] = {101,102,102,101,99,116,115,};
static const uint64_t s13454[] = {105,110,118,97,114,105,97,110,116,};
static const uint64_t s13461[] = {100,101,99,114,101,97,115,101,115,};
static const uint64_t s13468[] = {95,};
static const uint64_t s19386[] = {105,109,112,111,114,116,};
rt_slice rpp_add(rt_slice v_out, rt_slice v_piece) {
rt_slice v_more;
(void)v_more;
rt_slice t19;
{
rt_slice t18 = rpp_join(v_out, v_piece);
t19 = t18;
}
v_more = t19;
return v_more;
}
rt_slice rpp_line(rt_slice v_out, rt_slice v_piece) {
rt_slice v_more;
(void)v_more;
rt_slice t36;
{
rt_slice t31 = rpp_join(v_out, v_piece);
rt_slice v_whole = t31;
(void)v_whole;
uint64_t item35 = UINT64_C(10);
rt_slice t35 = rt_push(v_whole, &item35, sizeof item35);
t36 = t35;
}
v_more = t36;
return v_more;
}
rt_slice rpp_cat3(rt_slice v_a, rt_slice v_b, rt_slice v_c) {
rt_slice v_out;
(void)v_out;
rt_slice t53;
{
rt_slice t50 = rpp_join(v_a, v_b);
rt_slice t52 = rpp_join(t50, v_c);
t53 = t52;
}
v_out = t53;
return v_out;
}
rt_slice rpp_quoted(rt_slice v_piece) {
rt_slice v_out;
(void)v_out;
rt_slice t69;
{
rt_slice t62 = {s62, 1, 0};
rt_slice t64 = rpp_join(t62, v_piece);
rt_slice v_start = t64;
(void)v_start;
uint64_t item68 = UINT64_C(34);
rt_slice t68 = rt_push(v_start, &item68, sizeof item68);
t69 = t68;
}
v_out = t69;
return v_out;
}
rt_slice rpp_tag(rt_slice v_prefix, uint64_t v_i) {
rt_slice v_out;
(void)v_out;
rt_slice t83;
{
rt_slice t81 = rpp_digits(v_i);
rt_slice t82 = rpp_join(v_prefix, t81);
t83 = t82;
}
v_out = t83;
return v_out;
}
rt_slice rpp_temp(uint64_t v_i) {
rt_slice v_out;
(void)v_out;
rt_slice t94;
{
rt_slice t91 = {s91, 1, 0};
rt_slice t93 = rpp_tag(t91, v_i);
t94 = t93;
}
v_out = t94;
return v_out;
}
rpps_Type rpp_type_at_node(rpps_Gen v_g, uint64_t v_i) {
rpps_Type v_out;
(void)v_out;
rpps_Type t107;
{
rt_slice t104 = v_g.f_types;
rpps_Type t106 = rpp_of(t104, v_i);
t107 = t106;
}
v_out = t107;
return v_out;
}
rt_slice rpp_line_number(rpps_Gen v_g, uint64_t v_i) {
rt_slice v_out;
(void)v_out;
rt_slice t138;
{
rpps_Ctx t118 = v_g.f_c;
uint64_t t120 = rpp_where_is(t118, v_i);
uint64_t v_at = t120;
(void)v_at;
uint64_t v_number = UINT64_C(0);
(void)v_number;
rt_slice t126 = v_g.f_lines;
uint64_t t127 = t126.len;
bool t128 = (v_at < t127);
if (t128) {
{
rt_slice t130 = v_g.f_lines;
uint64_t at132 = rt_index(t130, v_at, 71);
uint64_t t132 = ((const uint64_t *)t130.data)[at132];
v_number = t132;
}
}
rt_slice t137 = rpp_digits(v_number);
t138 = t137;
}
v_out = t138;
return v_out;
}
rt_slice rpp_number_lines(rt_slice v_s) {
rt_slice v_out;
(void)v_out;
rt_slice t200;
{
rt_slice t147 = {0, 0, 0};
rt_slice v_found = t147;
(void)v_found;
uint64_t v_here = UINT64_C(1);
(void)v_here;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran198 = false;
rt_num was198 = 0;
(void)ran198;
(void)was198;
int phase198 = 0;
(void)phase198;
for (;;) {
goto skip156;
cond198: {
uint64_t t155 = v_s.len;
bool t156 = (v_i < t155);
if (!(t156)) break;
goto body198;
}
skip156: ;
goto skip167;
go167: {
rt_num t159 = (rt_num)v_s.len;
bool t160 = (((rt_num)v_i) <= t159);
bool t166 = t160;
if (t166) {
rt_num t164 = rt_cadd(((rt_num)v_i), ((rt_num)UINT64_C(1)), 82);
bool t165 = (((rt_num)v_here) <= t164);
t166 = t165;
}
if (!(t166)) rt_fail(82, "loop invariant failed");
goto aft167;
}
skip167: ;
goto skip172;
go172: {
rt_num t169 = (rt_num)v_s.len;
rt_num t171 = rt_csub(t169, ((rt_num)v_i), 83);
rt_num now172 = t171;
if (phase198 == 1 && !(was198 >= 0 && now172 < was198)) rt_fail(81, "loop measure did not decrease");
was198 = now172;
if (phase198 == 1) goto one198;
goto two198;
}
skip172: ;
goto go167;
aft167: ;
if (ran198) { phase198 = 1; goto go172; } one198: ;
goto cond198;
body198: ;
phase198 = 2; goto go172; two198: ;
ran198 = true;
{
uint64_t item175 = v_here;
rt_slice t175 = rt_push(v_found, &item175, sizeof item175);
v_found = t175;
uint64_t at179 = rt_index(v_s, v_i, 86);
uint64_t t179 = ((const uint64_t *)v_s.data)[at179];
bool t181 = (t179 == UINT64_C(10));
bool t186 = t181;
if (t186) {
uint64_t t184 = v_s.len;
bool t185 = (v_here < t184);
t186 = t185;
}
if (t186) {
{
uint64_t t189 = rt_add(v_here, UINT64_C(1), 86);
v_here = t189;
}
}
uint64_t t195 = rt_add(v_i, UINT64_C(1), 87);
v_i = t195;
}
}
t200 = v_found;
}
v_out = t200;
return v_out;
}
rt_slice rpp_ctype(rpps_Ctx v_c, rpps_Type v_t, bool v_spec) {
rt_slice v_out;
(void)v_out;
rt_slice t266;
{
rt_slice t213 = {s213, 8, 0};
rt_slice v_name = t213;
(void)v_name;
uint64_t t216 = v_t.f_depth;
bool t218 = (t216 > UINT64_C(0));
if (t218) {
{
rt_slice t219 = {s219, 8, 0};
v_name = t219;
}
} else {
{
uint64_t t223 = v_t.f_base;
bool t225 = (t223 == UINT64_C(1));
if (t225) {
{
rt_slice t226 = {s226, 4, 0};
v_name = t226;
}
} else {
{
uint64_t t230 = v_t.f_base;
bool t232 = (t230 >= UINT64_C(2));
bool t241 = t232;
if (t241) {
uint64_t t234 = v_t.f_base;
uint64_t t236 = rt_sub(t234, UINT64_C(2), 100);
rt_slice t238 = v_c.f_decls;
uint64_t t239 = t238.len;
bool t240 = (t236 < t239);
t241 = t240;
}
if (t241) {
{
rt_slice t242 = {s242, 5, 0};
rt_slice t244 = v_c.f_decls;
uint64_t t246 = v_t.f_base;
uint64_t t248 = rt_sub(t246, UINT64_C(2), 101);
uint64_t at249 = rt_index(t244, t248, 101);
rpps_TypeDecl t249 = ((const rpps_TypeDecl *)t244.data)[at249];
rt_slice t250 = t249.f_name;
rt_slice t251 = rpp_join(t242, t250);
v_name = t251;
}
} else {
{
if (v_spec) {
{
rt_slice t255 = {s255, 6, 0};
v_name = t255;
}
}
}
}
}
}
}
}
t266 = v_name;
}
v_out = t266;
return v_out;
}
bool rpp_is_number(rpps_Type v_t) {
bool v_yes;
(void)v_yes;
bool t282;
{
uint64_t t274 = v_t.f_base;
bool t276 = (t274 == UINT64_C(0));
bool t281 = t276;
if (t281) {
uint64_t t278 = v_t.f_depth;
bool t280 = (t278 == UINT64_C(0));
t281 = t280;
}
t282 = t281;
}
v_yes = t282;
return v_yes;
}
rt_slice rpp_declare_c(rpps_Ctx v_c, rpps_Type v_t, bool v_spec, rt_slice v_name, rt_slice v_value) {
rt_slice v_out;
(void)v_out;
rt_slice t312;
{
rt_slice t301 = rpp_ctype(v_c, v_t, v_spec);
rt_slice t302 = {s302, 1, 0};
rt_slice t304 = rpp_cat3(t301, t302, v_name);
rt_slice v_head = t304;
(void)v_head;
rt_slice t307 = {s307, 3, 0};
rt_slice t309 = {s309, 1, 0};
rt_slice t310 = rpp_join(v_value, t309);
rt_slice t311 = rpp_cat3(v_head, t307, t310);
t312 = t311;
}
v_out = t312;
return v_out;
}
rt_slice rpp_value_of(rpps_Gen v_g, uint64_t v_i, bool v_spec) {
rt_slice v_out;
(void)v_out;
rt_slice t391;
{
rpps_Type t326 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t326;
(void)v_t;
rt_slice t390;
rpps_Ctx t329 = v_g.f_c;
rpps_Kind t331 = rpp_kind_at(t329, v_i);
if (t331.tag == rppv_Kind__Int) {
rt_slice t350;
{
rt_slice t333 = {s333, 9, 0};
rpps_Ctx t335 = v_g.f_c;
rt_slice t337 = rpp_node_text(t335, v_i);
rt_slice t338 = {s338, 1, 0};
rt_slice t339 = rpp_cat3(t333, t337, t338);
rt_slice v_number = t339;
(void)v_number;
rt_slice t349;
if (v_spec) {
rt_slice t346;
{
rt_slice t342 = {s342, 9, 0};
rt_slice t344 = {s344, 1, 0};
rt_slice t345 = rpp_cat3(t342, v_number, t344);
t346 = t345;
}
t349 = t346;
} else {
rt_slice t348;
{
t348 = v_number;
}
t349 = t348;
}
t350 = t349;
}
t390 = t350;
} else if (t331.tag == rppv_Kind__Bool) {
rt_slice t357;
{
rpps_Ctx t354 = v_g.f_c;
rt_slice t356 = rpp_node_text(t354, v_i);
t357 = t356;
}
t390 = t357;
} else if (t331.tag == rppv_Kind__Var) {
rt_slice t379;
{
rt_slice t360 = {s360, 2, 0};
rpps_Ctx t362 = v_g.f_c;
rt_slice t364 = rpp_node_text(t362, v_i);
rt_slice t365 = rpp_join(t360, t364);
rt_slice v_name = t365;
(void)v_name;
rt_slice t378;
bool t370 = v_spec;
if (t370) {
bool t369 = rpp_is_number(v_t);
t370 = t369;
}
if (t370) {
rt_slice t375;
{
rt_slice t371 = {s371, 9, 0};
rt_slice t373 = {s373, 1, 0};
rt_slice t374 = rpp_cat3(t371, v_name, t373);
t375 = t374;
}
t378 = t375;
} else {
rt_slice t377;
{
t377 = v_name;
}
t378 = t377;
}
t379 = t378;
}
t390 = t379;
} else if (t331.tag == rppv_Kind__Init) {
rt_slice t384;
{
rt_slice t383 = rpp_temp(v_i);
t384 = t383;
}
t390 = t384;
} else {
rt_slice t388;
{
rt_slice t387 = rpp_temp(v_i);
t388 = t387;
}
t390 = t388;
}
t391 = t390;
}
v_out = t391;
return v_out;
}
rt_slice rpp_check_line(rpps_Gen v_g, uint64_t v_child, rt_slice v_message, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t427;
{
rt_slice t405 = {s405, 6, 0};
rt_slice t409 = rpp_value_of(v_g, v_child, true);
rt_slice t410 = {s410, 11, 0};
rt_slice t411 = rpp_cat3(t405, t409, t410);
rt_slice v_test = t411;
(void)v_test;
rt_slice t416 = rpp_line_number(v_g, v_child);
rt_slice t417 = {s417, 2, 0};
rt_slice t418 = rpp_cat3(v_test, t416, t417);
rt_slice v_call = t418;
(void)v_call;
rt_slice t423 = rpp_quoted(v_message);
rt_slice t424 = {s424, 2, 0};
rt_slice t425 = rpp_cat3(v_call, t423, t424);
rt_slice t426 = rpp_line(v_out, t425);
t427 = t426;
}
v_more = t427;
return v_more;
}
uint64_t rpp_position(rpps_Ctx v_c, uint64_t v_i) {
uint64_t v_out;
(void)v_out;
uint64_t t477;
{
uint64_t t440 = rpp_parent_of(v_c, v_i);
rt_slice t441 = rpp_kids(v_c, t440);
rt_slice v_all = t441;
(void)v_all;
uint64_t v_found = UINT64_C(0);
(void)v_found;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran475 = false;
rt_num was475 = 0;
(void)ran475;
(void)was475;
int phase475 = 0;
(void)phase475;
for (;;) {
goto skip450;
cond475: {
uint64_t t449 = v_all.len;
bool t450 = (v_k < t449);
if (!(t450)) break;
goto body475;
}
skip450: ;
goto skip455;
go455: {
rt_num t453 = (rt_num)v_all.len;
bool t454 = (((rt_num)v_k) <= t453);
if (!(t454)) rt_fail(159, "loop invariant failed");
goto aft455;
}
skip455: ;
goto skip460;
go460: {
rt_num t457 = (rt_num)v_all.len;
rt_num t459 = rt_csub(t457, ((rt_num)v_k), 160);
rt_num now460 = t459;
if (phase475 == 1 && !(was475 >= 0 && now460 < was475)) rt_fail(158, "loop measure did not decrease");
was475 = now460;
if (phase475 == 1) goto one475;
goto two475;
}
skip460: ;
goto go455;
aft455: ;
if (ran475) { phase475 = 1; goto go460; } one475: ;
goto cond475;
body475: ;
phase475 = 2; goto go460; two475: ;
ran475 = true;
{
uint64_t at463 = rt_index(v_all, v_k, 162);
uint64_t t463 = ((const uint64_t *)v_all.data)[at463];
bool t465 = (t463 == v_i);
if (t465) {
{
v_found = v_k;
}
}
uint64_t t472 = rt_add(v_k, UINT64_C(1), 163);
v_k = t472;
}
}
t477 = v_found;
}
v_out = t477;
return v_out;
}
uint64_t rpp_function_of(rpps_Ctx v_c, uint64_t v_i) {
uint64_t v_out;
(void)v_out;
uint64_t t528;
{
uint64_t v_p = v_i;
(void)v_p;
rt_slice t489 = v_c.f_nodes;
uint64_t t490 = t489.len;
uint64_t v_steps = t490;
(void)v_steps;
rt_slice t493 = v_c.f_nodes;
uint64_t t494 = t493.len;
uint64_t v_found = t494;
(void)v_found;
bool ran526 = false;
rt_num was526 = 0;
(void)ran526;
(void)was526;
int phase526 = 0;
(void)phase526;
for (;;) {
goto skip504;
cond526: {
rt_slice t498 = v_c.f_nodes;
uint64_t t499 = t498.len;
bool t500 = (v_p < t499);
bool t504 = t500;
if (t504) {
bool t503 = (v_steps > UINT64_C(0));
t504 = t503;
}
if (!(t504)) break;
goto body526;
}
skip504: ;
goto skip506;
go506: {
rt_num now506 = ((rt_num)v_steps);
if (phase526 == 1 && !(was526 >= 0 && now506 < was526)) rt_fail(175, "loop measure did not decrease");
was526 = now506;
if (phase526 == 1) goto one526;
goto two526;
}
skip506: ;
if (ran526) { phase526 = 1; goto go506; } one526: ;
goto cond526;
body526: ;
phase526 = 2; goto go506; two526: ;
ran526 = true;
{
rt_slice t508 = v_c.f_nodes;
uint64_t at510 = rt_index(t508, v_p, 178);
rpps_Node t510 = ((const rpps_Node *)t508.data)[at510];
rpps_Kind t511 = t510.f_kind;
bool t512 = rpp_is_function(t511);
if (t512) {
{
v_found = v_p;
}
}
uint64_t t519 = rpp_parent_of(v_c, v_p);
v_p = t519;
uint64_t t523 = rt_sub(v_steps, UINT64_C(1), 180);
v_steps = t523;
}
}
t528 = v_found;
}
v_out = t528;
return v_out;
}
rt_slice rpp_param_list(rpps_Gen v_g, uint64_t v_function) {
rt_slice v_out;
(void)v_out;
rt_slice t623;
{
rpps_Ctx t539 = v_g.f_c;
rt_slice t541 = rpp_kids(t539, v_function);
rt_slice v_parts = t541;
(void)v_parts;
rt_slice t544 = {0, 0, 0};
rt_slice v_text_ = t544;
(void)v_text_;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran613 = false;
rt_num was613 = 0;
(void)ran613;
(void)was613;
int phase613 = 0;
(void)phase613;
for (;;) {
goto skip551;
cond613: {
uint64_t t550 = v_parts.len;
bool t551 = (v_i < t550);
if (!(t551)) break;
goto body613;
}
skip551: ;
goto skip556;
go556: {
rt_num t554 = (rt_num)v_parts.len;
bool t555 = (((rt_num)v_i) <= t554);
if (!(t555)) rt_fail(192, "loop invariant failed");
goto aft556;
}
skip556: ;
goto skip561;
go561: {
rt_num t558 = (rt_num)v_parts.len;
rt_num t560 = rt_csub(t558, ((rt_num)v_i), 193);
rt_num now561 = t560;
if (phase613 == 1 && !(was613 >= 0 && now561 < was613)) rt_fail(191, "loop measure did not decrease");
was613 = now561;
if (phase613 == 1) goto one613;
goto two613;
}
skip561: ;
goto go556;
aft556: ;
if (ran613) { phase613 = 1; goto go561; } one613: ;
goto cond613;
body613: ;
phase613 = 2; goto go561; two613: ;
ran613 = true;
{
uint64_t at564 = rt_index(v_parts, v_i, 195);
uint64_t t564 = ((const uint64_t *)v_parts.data)[at564];
uint64_t v_part = t564;
(void)v_part;
rpps_Ctx t567 = v_g.f_c;
rpps_Kind t569 = rpp_kind_at(t567, v_part);
if (t569.tag == rppv_Kind__Param) {
{
uint64_t t572 = v_text_.len;
bool t574 = (t572 > UINT64_C(0));
if (t574) {
{
rt_slice t576 = {s576, 2, 0};
rt_slice t577 = rpp_add(v_text_, t576);
v_text_ = t577;
}
}
rpps_Ctx t582 = v_g.f_c;
rpps_Ctx t585 = v_g.f_c;
uint64_t t588 = rpp_kid(t585, v_part, UINT64_C(0));
rpps_Type t589 = rpp_type_at_node(v_g, t588);
rt_slice t591 = rpp_ctype(t582, t589, false);
rt_slice v_type_ = t591;
(void)v_type_;
rt_slice t595 = {s595, 3, 0};
rpps_Ctx t597 = v_g.f_c;
rt_slice t599 = rpp_node_text(t597, v_part);
rt_slice t600 = rpp_cat3(v_type_, t595, t599);
rt_slice t601 = rpp_add(v_text_, t600);
v_text_ = t601;
}
} else {
{
}
}
uint64_t t610 = rt_add(v_i, UINT64_C(1), 204);
v_i = t610;
}
}
rt_slice t622;
uint64_t t615 = v_text_.len;
bool t617 = (t615 == UINT64_C(0));
if (t617) {
rt_slice t619;
{
rt_slice t618 = {s618, 4, 0};
t619 = t618;
}
t622 = t619;
} else {
rt_slice t621;
{
t621 = v_text_;
}
t622 = t621;
}
t623 = t622;
}
v_out = t623;
return v_out;
}
rt_slice rpp_argument_names(rpps_Gen v_g, uint64_t v_function) {
rt_slice v_out;
(void)v_out;
rt_slice t697;
{
rpps_Ctx t634 = v_g.f_c;
rt_slice t636 = rpp_kids(t634, v_function);
rt_slice v_parts = t636;
(void)v_parts;
rt_slice t639 = {0, 0, 0};
rt_slice v_text_ = t639;
(void)v_text_;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran695 = false;
rt_num was695 = 0;
(void)ran695;
(void)was695;
int phase695 = 0;
(void)phase695;
for (;;) {
goto skip646;
cond695: {
uint64_t t645 = v_parts.len;
bool t646 = (v_i < t645);
if (!(t646)) break;
goto body695;
}
skip646: ;
goto skip651;
go651: {
rt_num t649 = (rt_num)v_parts.len;
bool t650 = (((rt_num)v_i) <= t649);
if (!(t650)) rt_fail(216, "loop invariant failed");
goto aft651;
}
skip651: ;
goto skip656;
go656: {
rt_num t653 = (rt_num)v_parts.len;
rt_num t655 = rt_csub(t653, ((rt_num)v_i), 217);
rt_num now656 = t655;
if (phase695 == 1 && !(was695 >= 0 && now656 < was695)) rt_fail(215, "loop measure did not decrease");
was695 = now656;
if (phase695 == 1) goto one695;
goto two695;
}
skip656: ;
goto go651;
aft651: ;
if (ran695) { phase695 = 1; goto go656; } one695: ;
goto cond695;
body695: ;
phase695 = 2; goto go656; two695: ;
ran695 = true;
{
uint64_t at659 = rt_index(v_parts, v_i, 219);
uint64_t t659 = ((const uint64_t *)v_parts.data)[at659];
uint64_t v_part = t659;
(void)v_part;
rpps_Ctx t662 = v_g.f_c;
rpps_Kind t664 = rpp_kind_at(t662, v_part);
if (t664.tag == rppv_Kind__Param) {
{
uint64_t t667 = v_text_.len;
bool t669 = (t667 > UINT64_C(0));
if (t669) {
{
rt_slice t671 = {s671, 2, 0};
rt_slice t672 = rpp_add(v_text_, t671);
v_text_ = t672;
}
}
rt_slice t677 = {s677, 2, 0};
rpps_Ctx t679 = v_g.f_c;
rt_slice t681 = rpp_node_text(t679, v_part);
rt_slice t682 = rpp_join(t677, t681);
rt_slice t683 = rpp_add(v_text_, t682);
v_text_ = t683;
}
} else {
{
}
}
uint64_t t692 = rt_add(v_i, UINT64_C(1), 227);
v_i = t692;
}
}
t697 = v_text_;
}
v_out = t697;
return v_out;
}
uint64_t rpp_part_of(rpps_Ctx v_c, uint64_t v_parent, bool v_result) {
uint64_t v_out;
(void)v_out;
uint64_t t758;
{
rt_slice t711 = rpp_kids(v_c, v_parent);
rt_slice v_parts = t711;
(void)v_parts;
rt_slice t714 = v_c.f_nodes;
uint64_t t715 = t714.len;
uint64_t v_found = t715;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran756 = false;
rt_num was756 = 0;
(void)ran756;
(void)was756;
int phase756 = 0;
(void)phase756;
for (;;) {
goto skip722;
cond756: {
uint64_t t721 = v_parts.len;
bool t722 = (v_i < t721);
if (!(t722)) break;
goto body756;
}
skip722: ;
goto skip727;
go727: {
rt_num t725 = (rt_num)v_parts.len;
bool t726 = (((rt_num)v_i) <= t725);
if (!(t726)) rt_fail(240, "loop invariant failed");
goto aft727;
}
skip727: ;
goto skip732;
go732: {
rt_num t729 = (rt_num)v_parts.len;
rt_num t731 = rt_csub(t729, ((rt_num)v_i), 241);
rt_num now732 = t731;
if (phase756 == 1 && !(was756 >= 0 && now732 < was756)) rt_fail(239, "loop measure did not decrease");
was756 = now732;
if (phase756 == 1) goto one756;
goto two756;
}
skip732: ;
goto go727;
aft727: ;
if (ran756) { phase756 = 1; goto go732; } one756: ;
goto cond756;
body756: ;
phase756 = 2; goto go732; two756: ;
ran756 = true;
{
uint64_t at736 = rt_index(v_parts, v_i, 243);
uint64_t t736 = ((const uint64_t *)v_parts.data)[at736];
rpps_Kind t737 = rpp_kind_at(v_c, t736);
if (t737.tag == rppv_Kind__Result) {
{
if (v_result) {
{
uint64_t at742 = rt_index(v_parts, v_i, 244);
uint64_t t742 = ((const uint64_t *)v_parts.data)[at742];
v_found = t742;
}
}
}
} else {
{
}
}
uint64_t t753 = rt_add(v_i, UINT64_C(1), 247);
v_i = t753;
}
}
t758 = v_found;
}
v_out = t758;
return v_out;
}
rt_slice rpp_signature_c(rpps_Gen v_g, uint64_t v_function, rt_slice v_prefix) {
rt_slice v_out;
(void)v_out;
rt_slice t808;
{
rpps_Ctx t771 = v_g.f_c;
uint64_t t774 = rpp_part_of(t771, v_function, true);
uint64_t v_result = t774;
(void)v_result;
rpps_Ctx t777 = v_g.f_c;
rpps_Ctx t780 = v_g.f_c;
uint64_t t783 = rpp_kid(t780, v_result, UINT64_C(0));
rpps_Type t784 = rpp_type_at_node(v_g, t783);
rt_slice t786 = rpp_ctype(t777, t784, false);
rt_slice v_type_ = t786;
(void)v_type_;
rpps_Ctx t790 = v_g.f_c;
rt_slice t792 = rpp_node_text(t790, v_function);
rt_slice t793 = rpp_join(v_prefix, t792);
rt_slice v_name = t793;
(void)v_name;
rt_slice t796 = {s796, 1, 0};
rt_slice t798 = rpp_cat3(v_type_, t796, v_name);
rt_slice v_head = t798;
(void)v_head;
rt_slice t801 = {s801, 1, 0};
rt_slice t804 = rpp_param_list(v_g, v_function);
rt_slice t805 = {s805, 1, 0};
rt_slice t806 = rpp_join(t804, t805);
rt_slice t807 = rpp_cat3(v_head, t801, t806);
t808 = t807;
}
v_out = t808;
return v_out;
}
rt_slice rpp_open_child(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1184;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t827 = v_g.f_c;
uint64_t t829 = rpp_position(t827, v_i);
uint64_t v_n = t829;
(void)v_n;
rpps_Ctx t832 = v_g.f_c;
rpps_Kind t834 = rpp_kind_at(t832, v_p);
if (t834.tag == rppv_Kind__If) {
{
bool t838 = (v_n == UINT64_C(1));
if (t838) {
{
rt_slice t840 = {s840, 4, 0};
rpps_Ctx t843 = v_g.f_c;
uint64_t t846 = rpp_kid(t843, v_p, UINT64_C(0));
rt_slice t848 = rpp_value_of(v_g, t846, v_spec);
rt_slice t849 = {s849, 3, 0};
rt_slice t850 = rpp_cat3(t840, t848, t849);
rt_slice t851 = rpp_line(v_text_, t850);
v_text_ = t851;
}
} else {
{
bool t856 = (v_n == UINT64_C(2));
if (t856) {
{
rt_slice t858 = {s858, 8, 0};
rt_slice t859 = rpp_line(v_text_, t858);
v_text_ = t859;
}
}
}
}
}
} else if (t834.tag == rppv_Kind__When) {
{
bool t870 = (v_n == UINT64_C(1));
if (t870) {
{
rt_slice t872 = {s872, 4, 0};
rpps_Ctx t875 = v_g.f_c;
uint64_t t878 = rpp_kid(t875, v_p, UINT64_C(0));
rt_slice t880 = rpp_value_of(v_g, t878, v_spec);
rt_slice t881 = {s881, 3, 0};
rt_slice t882 = rpp_cat3(t872, t880, t881);
rt_slice t883 = rpp_line(v_text_, t882);
v_text_ = t883;
}
} else {
{
bool t888 = (v_n == UINT64_C(2));
if (t888) {
{
rt_slice t890 = {s890, 8, 0};
rt_slice t891 = rpp_line(v_text_, t890);
v_text_ = t891;
}
}
}
}
}
} else if (t834.tag == rppv_Kind__Binary) {
{
rpps_Ctx t901 = v_g.f_c;
rt_slice t903 = rpp_node_text(t901, v_p);
rt_slice v_op = t903;
(void)v_op;
bool t907 = (v_n == UINT64_C(1));
bool t915 = t907;
if (t915) {
rt_slice t909 = {s909, 2, 0};
bool t910 = rpp_equal(v_op, t909);
bool t914 = t910;
if (!t914) {
rt_slice t912 = {s912, 2, 0};
bool t913 = rpp_equal(v_op, t912);
t914 = t913;
}
t915 = t914;
}
if (t915) {
{
rpps_Ctx t918 = v_g.f_c;
uint64_t t921 = rpp_kid(t918, v_p, UINT64_C(0));
rt_slice t923 = rpp_value_of(v_g, t921, v_spec);
rt_slice v_left = t923;
(void)v_left;
rt_slice t925 = {s925, 5, 0};
rt_slice t927 = rpp_temp(v_p);
rt_slice t928 = {s928, 3, 0};
rt_slice t929 = rpp_cat3(t925, t927, t928);
rt_slice v_held = t929;
(void)v_held;
rt_slice t934 = {s934, 1, 0};
rt_slice t935 = rpp_cat3(v_held, v_left, t934);
rt_slice t936 = rpp_line(v_text_, t935);
v_text_ = t936;
rt_slice t945;
rt_slice t939 = {s939, 2, 0};
bool t940 = rpp_equal(v_op, t939);
if (t940) {
rt_slice t942;
{
rt_slice t941 = {s941, 4, 0};
t942 = t941;
}
t945 = t942;
} else {
rt_slice t944;
{
rt_slice t943 = {s943, 5, 0};
t944 = t943;
}
t945 = t944;
}
rt_slice v_start = t945;
(void)v_start;
rt_slice t950 = rpp_temp(v_p);
rt_slice t951 = {s951, 3, 0};
rt_slice t952 = rpp_cat3(v_start, t950, t951);
rt_slice t953 = rpp_line(v_text_, t952);
v_text_ = t953;
}
}
}
} else if (t834.tag == rppv_Kind__Match) {
{
bool t962 = (v_n > UINT64_C(0));
if (t962) {
{
rt_slice t969 = rpp_open_arm(v_g, v_i, v_p, v_n, v_spec, v_text_);
v_text_ = t969;
}
}
}
} else if (t834.tag == rppv_Kind__Cases) {
{
bool t978 = (v_n > UINT64_C(0));
if (t978) {
{
rt_slice t985 = rpp_open_arm(v_g, v_i, v_p, v_n, v_spec, v_text_);
v_text_ = t985;
}
}
}
} else if (t834.tag == rppv_Kind__Arm) {
{
rpps_Ctx t993 = v_g.f_c;
rt_slice t995 = rpp_kids(t993, v_p);
rt_slice v_parts = t995;
(void)v_parts;
uint64_t t998 = v_parts.len;
bool t1000 = (t998 == UINT64_C(3));
bool t1004 = t1000;
if (t1004) {
bool t1003 = (v_n == UINT64_C(2));
t1004 = t1003;
}
if (t1004) {
{
rpps_Ctx t1006 = v_g.f_c;
uint64_t t1008 = rpp_parent_of(t1006, v_p);
uint64_t v_match_ = t1008;
(void)v_match_;
rpps_Ctx t1012 = v_g.f_c;
uint64_t t1015 = rpp_kid(t1012, v_match_, UINT64_C(0));
rt_slice t1017 = rpp_value_of(v_g, t1015, v_spec);
rt_slice v_subject = t1017;
(void)v_subject;
rpps_Ctx t1020 = v_g.f_c;
rpps_Ctx t1022 = v_g.f_c;
uint64_t t1025 = rpp_kid(t1022, v_p, UINT64_C(0));
rt_slice t1026 = rpp_node_text(t1020, t1025);
rt_slice v_variant = t1026;
(void)v_variant;
rpps_Ctx t1029 = v_g.f_c;
uint64_t t1032 = rpp_kid(t1029, v_p, UINT64_C(1));
uint64_t v_binding = t1032;
(void)v_binding;
rt_slice t1035 = {s1035, 5, 0};
rt_slice t1037 = rpp_cat3(v_subject, t1035, v_variant);
rt_slice v_value = t1037;
(void)v_value;
rt_slice t1039 = {s1039, 2, 0};
rpps_Ctx t1041 = v_g.f_c;
rt_slice t1043 = rpp_node_text(t1041, v_binding);
rt_slice t1044 = rpp_join(t1039, t1043);
rt_slice v_name = t1044;
(void)v_name;
rpps_Type t1048 = rpp_type_at_node(v_g, v_p);
rpps_Type v_t = t1048;
(void)v_t;
rpps_Ctx t1052 = v_g.f_c;
uint64_t t1055 = rpp_kid(t1052, v_match_, UINT64_C(0));
rpps_Type t1056 = rpp_type_at_node(v_g, t1055);
rpps_Type v_subject_type = t1056;
(void)v_subject_type;
rpps_Ctx t1059 = v_g.f_c;
uint64_t t1061 = rpp_decl_of(t1059, v_subject_type);
uint64_t v_k = t1061;
(void)v_k;
rpps_Type v_bound = v_t;
(void)v_bound;
rpps_Ctx t1067 = v_g.f_c;
rt_slice t1068 = t1067.f_decls;
uint64_t t1069 = t1068.len;
bool t1070 = (v_k < t1069);
if (t1070) {
{
rpps_Ctx t1072 = v_g.f_c;
rt_slice t1073 = t1072.f_decls;
uint64_t at1075 = rt_index(t1073, v_k, 314);
rpps_TypeDecl t1075 = ((const rpps_TypeDecl *)t1073.data)[at1075];
rpps_TypeDecl v_decl = t1075;
(void)v_decl;
rt_slice t1078 = v_decl.f_members;
uint64_t t1080 = rpp_find_member(t1078, v_variant);
uint64_t v_m = t1080;
(void)v_m;
rt_slice t1084 = v_decl.f_members;
uint64_t t1085 = t1084.len;
bool t1086 = (v_m < t1085);
if (t1086) {
{
rt_slice t1088 = v_decl.f_members;
uint64_t at1090 = rt_index(t1088, v_m, 316);
rpps_Member t1090 = ((const rpps_Member *)t1088.data)[at1090];
rpps_Type t1091 = t1090.f_kind;
v_bound = t1091;
}
}
}
}
rpps_Ctx t1099 = v_g.f_c;
rt_slice t1104 = rpp_declare_c(t1099, v_bound, false, v_name, v_value);
rt_slice t1105 = rpp_line(v_text_, t1104);
v_text_ = t1105;
}
}
}
} else if (t834.tag == rppv_Kind__While) {
{
rpps_Ctx t1113 = v_g.f_c;
rt_slice t1115 = rpp_kids(t1113, v_p);
rt_slice v_parts = t1115;
(void)v_parts;
bool t1119 = (v_n == UINT64_C(0));
if (t1119) {
{
rt_slice t1121 = {s1121, 5, 0};
rt_slice t1122 = {s1122, 4, 0};
rt_slice t1124 = rpp_tag(t1122, v_i);
rt_slice t1125 = {s1125, 1, 0};
rt_slice t1126 = rpp_cat3(t1121, t1124, t1125);
rt_slice t1127 = rpp_line(v_text_, t1126);
v_text_ = t1127;
rt_slice t1130 = {s1130, 4, 0};
rt_slice t1132 = rpp_tag(t1130, v_p);
rt_slice t1133 = {s1133, 1, 0};
rt_slice t1134 = {s1134, 2, 0};
rt_slice t1135 = rpp_cat3(t1132, t1133, t1134);
rt_slice t1136 = rpp_line(v_text_, t1135);
v_text_ = t1136;
}
} else {
{
uint64_t t1140 = v_parts.len;
bool t1142 = (t1140 > UINT64_C(0));
bool t1149 = t1142;
if (t1149) {
uint64_t t1145 = v_parts.len;
uint64_t t1147 = rt_sub(t1145, UINT64_C(1), 326);
bool t1148 = (v_n == t1147);
t1149 = t1148;
}
if (t1149) {
{
rt_slice t1153 = rpp_loop_top(v_g, v_p, v_text_);
v_text_ = t1153;
}
} else {
{
rt_slice t1157 = {s1157, 5, 0};
rt_slice t1158 = {s1158, 4, 0};
rt_slice t1160 = rpp_tag(t1158, v_i);
rt_slice t1161 = {s1161, 1, 0};
rt_slice t1162 = rpp_cat3(t1157, t1160, t1161);
rt_slice t1163 = rpp_line(v_text_, t1162);
v_text_ = t1163;
rt_slice t1166 = {s1166, 2, 0};
rt_slice t1168 = rpp_tag(t1166, v_i);
rt_slice t1169 = {s1169, 1, 0};
rt_slice t1170 = {s1170, 2, 0};
rt_slice t1171 = rpp_cat3(t1168, t1169, t1170);
rt_slice t1172 = rpp_line(v_text_, t1171);
v_text_ = t1172;
}
}
}
}
}
} else {
{
}
}
t1184 = v_text_;
}
v_more = t1184;
return v_more;
}
rt_slice rpp_open_arm(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, uint64_t v_n, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1313;
{
rpps_Ctx t1203 = v_g.f_c;
rt_slice t1205 = rpp_kids(t1203, v_p);
rt_slice v_parts = t1205;
(void)v_parts;
rpps_Ctx t1209 = v_g.f_c;
uint64_t t1212 = rpp_kid(t1209, v_p, UINT64_C(0));
rt_slice t1214 = rpp_value_of(v_g, t1212, v_spec);
rt_slice v_subject = t1214;
(void)v_subject;
rpps_Ctx t1218 = v_g.f_c;
uint64_t t1221 = rpp_kid(t1218, v_p, UINT64_C(0));
rpps_Type t1222 = rpp_type_at_node(v_g, t1221);
rpps_Type v_t = t1222;
(void)v_t;
rpps_Ctx t1225 = v_g.f_c;
uint64_t t1227 = rpp_decl_of(t1225, v_t);
uint64_t v_k = t1227;
(void)v_k;
rt_slice t1230 = {0, 0, 0};
rt_slice v_enum_ = t1230;
(void)v_enum_;
rpps_Ctx t1234 = v_g.f_c;
rt_slice t1235 = t1234.f_decls;
uint64_t t1236 = t1235.len;
bool t1237 = (v_k < t1236);
if (t1237) {
{
rpps_Ctx t1239 = v_g.f_c;
rt_slice t1240 = t1239.f_decls;
uint64_t at1242 = rt_index(t1240, v_k, 347);
rpps_TypeDecl t1242 = ((const rpps_TypeDecl *)t1240.data)[at1242];
rt_slice t1243 = t1242.f_name;
v_enum_ = t1243;
}
}
rpps_Ctx t1248 = v_g.f_c;
rpps_Ctx t1250 = v_g.f_c;
uint64_t t1253 = rpp_kid(t1250, v_i, UINT64_C(0));
rt_slice t1254 = rpp_node_text(t1248, t1253);
rt_slice v_variant = t1254;
(void)v_variant;
rt_slice t1256 = {s1256, 5, 0};
rt_slice t1258 = {s1258, 2, 0};
rt_slice t1259 = rpp_cat3(t1256, v_enum_, t1258);
rt_slice t1261 = {s1261, 0, 0};
rt_slice t1262 = rpp_cat3(t1259, v_variant, t1261);
rt_slice v_constant_ = t1262;
(void)v_constant_;
rt_slice t1265 = {s1265, 8, 0};
rt_slice t1267 = rpp_cat3(v_subject, t1265, v_constant_);
rt_slice v_test = t1267;
(void)v_test;
uint64_t t1270 = v_parts.len;
bool t1272 = (t1270 > UINT64_C(0));
bool t1279 = t1272;
if (t1279) {
uint64_t t1275 = v_parts.len;
uint64_t t1277 = rt_sub(t1275, UINT64_C(1), 351);
bool t1278 = (v_n == t1277);
t1279 = t1278;
}
bool v_last = t1279;
(void)v_last;
rt_slice t1308;
bool t1283 = (v_n == UINT64_C(1));
bool t1285 = t1283;
if (t1285) {
t1285 = v_last;
}
if (t1285) {
rt_slice t1287;
{
rt_slice t1286 = {s1286, 1, 0};
t1287 = t1286;
}
t1308 = t1287;
} else {
rt_slice t1307;
{
rt_slice t1306;
bool t1290 = (v_n == UINT64_C(1));
if (t1290) {
rt_slice t1295;
{
rt_slice t1291 = {s1291, 4, 0};
rt_slice t1293 = {s1293, 3, 0};
rt_slice t1294 = rpp_cat3(t1291, v_test, t1293);
t1295 = t1294;
}
t1306 = t1295;
} else {
rt_slice t1305;
{
rt_slice t1304;
if (v_last) {
rt_slice t1298;
{
rt_slice t1297 = {s1297, 8, 0};
t1298 = t1297;
}
t1304 = t1298;
} else {
rt_slice t1303;
{
rt_slice t1299 = {s1299, 11, 0};
rt_slice t1301 = {s1301, 3, 0};
rt_slice t1302 = rpp_cat3(t1299, v_test, t1301);
t1303 = t1302;
}
t1304 = t1303;
}
t1305 = t1304;
}
t1306 = t1305;
}
t1307 = t1306;
}
t1308 = t1307;
}
rt_slice v_start = t1308;
(void)v_start;
rt_slice t1312 = rpp_line(v_out, v_start);
t1313 = t1312;
}
v_more = t1313;
return v_more;
}
rt_slice rpp_loop_top(rpps_Gen v_g, uint64_t v_p, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1494;
{
rpps_Ctx t1326 = v_g.f_c;
rt_slice t1328 = rpp_kids(t1326, v_p);
rt_slice v_parts = t1328;
(void)v_parts;
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t1333 = v_g.f_c;
rt_slice t1334 = t1333.f_nodes;
uint64_t t1335 = t1334.len;
uint64_t v_measure = t1335;
(void)v_measure;
uint64_t v_i = UINT64_C(1);
(void)v_i;
bool ran1394 = false;
rt_num was1394 = 0;
(void)ran1394;
(void)was1394;
int phase1394 = 0;
(void)phase1394;
for (;;) {
goto skip1349;
cond1394: {
uint64_t t1340 = v_parts.len;
bool t1342 = (t1340 > UINT64_C(0));
bool t1349 = t1342;
if (t1349) {
uint64_t t1345 = v_parts.len;
uint64_t t1347 = rt_sub(t1345, UINT64_C(1), 373);
bool t1348 = (v_i < t1347);
t1349 = t1348;
}
if (!(t1349)) break;
goto body1394;
}
skip1349: ;
goto skip1354;
go1354: {
rt_num t1351 = (rt_num)v_parts.len;
rt_num t1353 = rt_csub(t1351, ((rt_num)v_i), 374);
rt_num now1354 = t1353;
if (phase1394 == 1 && !(was1394 >= 0 && now1354 < was1394)) rt_fail(373, "loop measure did not decrease");
was1394 = now1354;
if (phase1394 == 1) goto one1394;
goto two1394;
}
skip1354: ;
if (ran1394) { phase1394 = 1; goto go1354; } one1394: ;
goto cond1394;
body1394: ;
phase1394 = 2; goto go1354; two1394: ;
ran1394 = true;
{
uint64_t at1357 = rt_index(v_parts, v_i, 376);
uint64_t t1357 = ((const uint64_t *)v_parts.data)[at1357];
uint64_t v_part = t1357;
(void)v_part;
rpps_Ctx t1360 = v_g.f_c;
rpps_Kind t1362 = rpp_kind_at(t1360, v_part);
if (t1362.tag == rppv_Kind__Decreases) {
{
v_measure = v_part;
}
} else {
{
rt_slice t1369 = {s1369, 5, 0};
rt_slice t1370 = {s1370, 2, 0};
rt_slice t1372 = rpp_tag(t1370, v_part);
rt_slice t1373 = {s1373, 1, 0};
rt_slice t1374 = rpp_cat3(t1369, t1372, t1373);
rt_slice t1375 = rpp_line(v_text_, t1374);
v_text_ = t1375;
rt_slice t1378 = {s1378, 3, 0};
rt_slice t1380 = rpp_tag(t1378, v_part);
rt_slice t1381 = {s1381, 1, 0};
rt_slice t1382 = {s1382, 2, 0};
rt_slice t1383 = rpp_cat3(t1380, t1381, t1382);
rt_slice t1384 = rpp_line(v_text_, t1383);
v_text_ = t1384;
}
}
uint64_t t1391 = rt_add(v_i, UINT64_C(1), 384);
v_i = t1391;
}
}
rt_slice t1396 = {0, 0, 0};
rt_slice v_first_visit = t1396;
(void)v_first_visit;
rt_slice t1399 = {0, 0, 0};
rt_slice v_second_visit = t1399;
(void)v_second_visit;
rpps_Ctx t1403 = v_g.f_c;
rt_slice t1404 = t1403.f_nodes;
uint64_t t1405 = t1404.len;
bool t1406 = (v_measure < t1405);
if (t1406) {
{
rt_slice t1407 = {s1407, 11, 0};
rt_slice t1408 = {s1408, 2, 0};
rt_slice t1410 = rpp_tag(t1408, v_measure);
rt_slice t1411 = {s1411, 4, 0};
rt_slice t1412 = rpp_cat3(t1407, t1410, t1411);
rt_slice v_jump = t1412;
(void)v_jump;
rt_slice t1414 = {s1414, 4, 0};
rt_slice t1415 = {s1415, 3, 0};
rt_slice t1417 = rpp_tag(t1415, v_p);
rt_slice t1418 = {s1418, 4, 0};
rt_slice t1419 = rpp_cat3(t1414, t1417, t1418);
rt_slice v_start = t1419;
(void)v_start;
rt_slice t1422 = {s1422, 5, 0};
rt_slice t1424 = rpp_tag(t1422, v_p);
rt_slice t1426 = {s1426, 3, 0};
rt_slice t1428 = rpp_tag(t1426, v_p);
rt_slice t1429 = {s1429, 3, 0};
rt_slice t1430 = rpp_cat3(v_jump, t1428, t1429);
rt_slice t1431 = rpp_cat3(v_start, t1424, t1430);
v_first_visit = t1431;
rt_slice t1433 = {s1433, 11, 0};
rt_slice t1434 = {s1434, 2, 0};
rt_slice t1436 = rpp_tag(t1434, v_measure);
rt_slice t1437 = {s1437, 2, 0};
rt_slice t1438 = rpp_cat3(t1433, t1436, t1437);
rt_slice v_again = t1438;
(void)v_again;
rt_slice t1440 = {s1440, 5, 0};
rt_slice t1442 = rpp_tag(t1440, v_p);
rt_slice t1444 = {s1444, 3, 0};
rt_slice t1446 = rpp_tag(t1444, v_p);
rt_slice t1447 = {s1447, 1, 0};
rt_slice t1448 = {s1448, 2, 0};
rt_slice t1449 = rpp_cat3(t1446, t1447, t1448);
rt_slice t1450 = rpp_cat3(t1442, v_again, t1449);
v_second_visit = t1450;
rt_slice t1454 = rpp_line(v_text_, v_first_visit);
v_text_ = t1454;
}
}
rt_slice t1459 = {s1459, 5, 0};
rt_slice t1460 = {s1460, 4, 0};
rt_slice t1462 = rpp_tag(t1460, v_p);
rt_slice t1463 = {s1463, 1, 0};
rt_slice t1464 = rpp_cat3(t1459, t1462, t1463);
rt_slice t1465 = rpp_line(v_text_, t1464);
v_text_ = t1465;
rt_slice t1468 = {s1468, 4, 0};
rt_slice t1470 = rpp_tag(t1468, v_p);
rt_slice t1471 = {s1471, 1, 0};
rt_slice t1472 = {s1472, 2, 0};
rt_slice t1473 = rpp_cat3(t1470, t1471, t1472);
rt_slice t1474 = rpp_line(v_text_, t1473);
v_text_ = t1474;
uint64_t t1477 = v_second_visit.len;
bool t1479 = (t1477 > UINT64_C(0));
if (t1479) {
{
rt_slice t1482 = rpp_line(v_text_, v_second_visit);
v_text_ = t1482;
}
}
rt_slice t1487 = {s1487, 3, 0};
rt_slice t1489 = rpp_tag(t1487, v_p);
rt_slice t1490 = {s1490, 8, 0};
rt_slice t1491 = {s1491, 0, 0};
rt_slice t1492 = rpp_cat3(t1489, t1490, t1491);
rt_slice t1493 = rpp_line(v_text_, t1492);
t1494 = t1493;
}
v_more = t1494;
return v_more;
}
rt_slice rpp_open_self(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1684;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Type t1512 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t1512;
(void)v_t;
rpps_Ctx t1515 = v_g.f_c;
rt_slice t1518 = rpp_ctype(t1515, v_t, v_spec);
rt_slice t1519 = {s1519, 1, 0};
rt_slice t1521 = rpp_temp(v_i);
rt_slice t1522 = {s1522, 1, 0};
rt_slice t1523 = rpp_join(t1521, t1522);
rt_slice t1524 = rpp_cat3(t1518, t1519, t1523);
rt_slice v_slot = t1524;
(void)v_slot;
rpps_Ctx t1527 = v_g.f_c;
rpps_Kind t1529 = rpp_kind_at(t1527, v_i);
if (t1529.tag == rppv_Kind__If) {
{
rt_slice t1533 = rpp_line(v_text_, v_slot);
v_text_ = t1533;
}
} else if (t1529.tag == rppv_Kind__Match) {
{
rt_slice t1540 = rpp_line(v_text_, v_slot);
v_text_ = t1540;
}
} else if (t1529.tag == rppv_Kind__ValueBlock) {
{
rt_slice t1547 = rpp_line(v_text_, v_slot);
v_text_ = t1547;
rt_slice t1550 = {s1550, 1, 0};
rt_slice t1551 = rpp_line(v_text_, t1550);
v_text_ = t1551;
}
} else if (t1529.tag == rppv_Kind__Block) {
{
rt_slice t1557 = {s1557, 1, 0};
rt_slice t1558 = rpp_line(v_text_, t1557);
v_text_ = t1558;
}
} else if (t1529.tag == rppv_Kind__While) {
{
rt_slice t1564 = {s1564, 5, 0};
rt_slice t1565 = {s1565, 3, 0};
rt_slice t1567 = rpp_tag(t1565, v_i);
rt_slice t1568 = {s1568, 9, 0};
rt_slice t1569 = rpp_cat3(t1564, t1567, t1568);
rt_slice t1570 = rpp_line(v_text_, t1569);
v_text_ = t1570;
rt_slice t1573 = {s1573, 7, 0};
rt_slice t1574 = {s1574, 3, 0};
rt_slice t1576 = rpp_tag(t1574, v_i);
rt_slice t1577 = {s1577, 5, 0};
rt_slice t1578 = rpp_cat3(t1573, t1576, t1577);
rt_slice t1579 = rpp_line(v_text_, t1578);
v_text_ = t1579;
rt_slice t1582 = {s1582, 6, 0};
rt_slice t1583 = {s1583, 3, 0};
rt_slice t1585 = rpp_tag(t1583, v_i);
rt_slice t1586 = {s1586, 1, 0};
rt_slice t1587 = rpp_cat3(t1582, t1585, t1586);
rt_slice t1588 = rpp_line(v_text_, t1587);
v_text_ = t1588;
rt_slice t1591 = {s1591, 6, 0};
rt_slice t1592 = {s1592, 3, 0};
rt_slice t1594 = rpp_tag(t1592, v_i);
rt_slice t1595 = {s1595, 1, 0};
rt_slice t1596 = rpp_cat3(t1591, t1594, t1595);
rt_slice t1597 = rpp_line(v_text_, t1596);
v_text_ = t1597;
rt_slice t1600 = {s1600, 4, 0};
rt_slice t1601 = {s1601, 5, 0};
rt_slice t1603 = rpp_tag(t1601, v_i);
rt_slice t1604 = {s1604, 5, 0};
rt_slice t1605 = rpp_cat3(t1600, t1603, t1604);
rt_slice t1606 = rpp_line(v_text_, t1605);
v_text_ = t1606;
rt_slice t1609 = {s1609, 6, 0};
rt_slice t1610 = {s1610, 5, 0};
rt_slice t1612 = rpp_tag(t1610, v_i);
rt_slice t1613 = {s1613, 1, 0};
rt_slice t1614 = rpp_cat3(t1609, t1612, t1613);
rt_slice t1615 = rpp_line(v_text_, t1614);
v_text_ = t1615;
rt_slice t1618 = {s1618, 10, 0};
rt_slice t1619 = rpp_line(v_text_, t1618);
v_text_ = t1619;
}
} else if (t1529.tag == rppv_Kind__Ensures) {
{
rt_slice t1625 = {s1625, 5, 0};
rt_slice t1626 = {s1626, 4, 0};
rt_slice t1628 = rpp_tag(t1626, v_i);
rt_slice t1629 = {s1629, 1, 0};
rt_slice t1630 = rpp_cat3(t1625, t1628, t1629);
rt_slice t1631 = rpp_line(v_text_, t1630);
v_text_ = t1631;
rt_slice t1634 = {s1634, 2, 0};
rt_slice t1636 = rpp_tag(t1634, v_i);
rt_slice t1637 = {s1637, 1, 0};
rt_slice t1638 = {s1638, 2, 0};
rt_slice t1639 = rpp_cat3(t1636, t1637, t1638);
rt_slice t1640 = rpp_line(v_text_, t1639);
v_text_ = t1640;
}
} else if (t1529.tag == rppv_Kind__Decreases) {
{
rpps_Ctx t1646 = v_g.f_c;
rpps_Ctx t1648 = v_g.f_c;
uint64_t t1650 = rpp_parent_of(t1648, v_i);
rpps_Kind t1651 = rpp_kind_at(t1646, t1650);
if (t1651.tag == rppv_Kind__While) {
{
}
} else {
{
rt_slice t1656 = {s1656, 8, 0};
rt_slice t1657 = rpp_line(v_text_, t1656);
v_text_ = t1657;
}
}
}
} else if (t1529.tag == rppv_Kind__Function) {
{
rt_slice t1668 = rpp_open_function(v_g, v_i, v_text_);
v_text_ = t1668;
}
} else if (t1529.tag == rppv_Kind__Extern) {
{
rt_slice t1676 = rpp_open_function(v_g, v_i, v_text_);
v_text_ = t1676;
}
} else {
{
}
}
t1684 = v_text_;
}
v_more = t1684;
return v_more;
}
rt_slice rpp_open_function(rpps_Gen v_g, uint64_t v_i, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1748;
{
rpps_Ctx t1697 = v_g.f_c;
uint64_t t1700 = rpp_part_of(t1697, v_i, true);
uint64_t v_result = t1700;
(void)v_result;
rpps_Ctx t1704 = v_g.f_c;
uint64_t t1707 = rpp_kid(t1704, v_result, UINT64_C(0));
rpps_Type t1708 = rpp_type_at_node(v_g, t1707);
rpps_Type v_t = t1708;
(void)v_t;
rt_slice t1713 = {s1713, 4, 0};
rt_slice t1714 = rpp_signature_c(v_g, v_i, t1713);
rt_slice t1715 = {s1715, 2, 0};
rt_slice t1716 = {s1716, 0, 0};
rt_slice t1717 = rpp_cat3(t1714, t1715, t1716);
rt_slice t1718 = rpp_line(v_out, t1717);
rt_slice v_text_ = t1718;
(void)v_text_;
rt_slice t1720 = {s1720, 2, 0};
rpps_Ctx t1722 = v_g.f_c;
rt_slice t1724 = rpp_node_text(t1722, v_result);
rt_slice t1725 = rpp_join(t1720, t1724);
rt_slice v_name = t1725;
(void)v_name;
rpps_Ctx t1728 = v_g.f_c;
rt_slice t1731 = rpp_ctype(t1728, v_t, false);
rt_slice t1732 = {s1732, 1, 0};
rt_slice t1734 = rpp_cat3(t1731, t1732, v_name);
rt_slice v_head = t1734;
(void)v_head;
rt_slice t1738 = {s1738, 1, 0};
rt_slice t1739 = rpp_join(v_head, t1738);
rt_slice t1740 = rpp_line(v_text_, t1739);
v_text_ = t1740;
rt_slice t1743 = {s1743, 6, 0};
rt_slice t1745 = {s1745, 1, 0};
rt_slice t1746 = rpp_cat3(t1743, v_name, t1745);
rt_slice t1747 = rpp_line(v_text_, t1746);
t1748 = t1747;
}
v_more = t1748;
return v_more;
}
rt_slice rpp_emit_binary(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t1924;
{
rpps_Ctx t1763 = v_g.f_c;
rt_slice t1765 = rpp_node_text(t1763, v_i);
rt_slice v_op = t1765;
(void)v_op;
rpps_Ctx t1769 = v_g.f_c;
uint64_t t1772 = rpp_kid(t1769, v_i, UINT64_C(0));
rt_slice t1774 = rpp_value_of(v_g, t1772, v_spec);
rt_slice v_a = t1774;
(void)v_a;
rpps_Ctx t1778 = v_g.f_c;
uint64_t t1781 = rpp_kid(t1778, v_i, UINT64_C(1));
rt_slice t1783 = rpp_value_of(v_g, t1781, v_spec);
rt_slice v_b = t1783;
(void)v_b;
rpps_Type t1787 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t1787;
(void)v_t;
rt_slice t1790 = rpp_temp(v_i);
rt_slice v_name = t1790;
(void)v_name;
rt_slice t1793 = {0, 0, 0};
rt_slice v_helper = t1793;
(void)v_helper;
rt_slice t1796 = {s1796, 1, 0};
bool t1797 = rpp_equal(v_op, t1796);
if (t1797) {
{
rt_slice t1798 = {s1798, 3, 0};
v_helper = t1798;
}
}
rt_slice t1803 = {s1803, 1, 0};
bool t1804 = rpp_equal(v_op, t1803);
if (t1804) {
{
rt_slice t1805 = {s1805, 3, 0};
v_helper = t1805;
}
}
rt_slice t1810 = {s1810, 1, 0};
bool t1811 = rpp_equal(v_op, t1810);
if (t1811) {
{
rt_slice t1812 = {s1812, 3, 0};
v_helper = t1812;
}
}
rt_slice t1817 = {s1817, 1, 0};
bool t1818 = rpp_equal(v_op, t1817);
if (t1818) {
{
rt_slice t1819 = {s1819, 3, 0};
v_helper = t1819;
}
}
rt_slice t1824 = {s1824, 1, 0};
bool t1825 = rpp_equal(v_op, t1824);
if (t1825) {
{
rt_slice t1826 = {s1826, 3, 0};
v_helper = t1826;
}
}
rt_slice v_text_ = v_out;
(void)v_text_;
uint64_t t1833 = v_helper.len;
bool t1835 = (t1833 > UINT64_C(0));
if (t1835) {
{
rt_slice t1837 = {s1837, 3, 0};
rt_slice v_prefix = t1837;
(void)v_prefix;
bool t1847 = v_spec;
if (t1847) {
rt_slice t1841 = {s1841, 1, 0};
bool t1842 = rpp_equal(v_op, t1841);
bool t1846 = t1842;
if (!t1846) {
rt_slice t1844 = {s1844, 1, 0};
bool t1845 = rpp_equal(v_op, t1844);
t1846 = t1845;
}
t1847 = t1846;
}
if (t1847) {
{
rt_slice t1848 = {s1848, 8, 0};
v_prefix = t1848;
}
} else {
{
if (v_spec) {
{
rt_slice t1852 = {s1852, 4, 0};
v_prefix = t1852;
}
}
}
}
rt_slice t1859 = {s1859, 2, 0};
rt_slice t1861 = rpp_cat3(v_a, t1859, v_b);
rt_slice v_passed = t1861;
(void)v_passed;
rt_slice t1865 = {s1865, 1, 0};
rt_slice t1866 = rpp_cat3(v_prefix, v_helper, t1865);
rt_slice v_start = t1866;
(void)v_start;
rt_slice t1870 = {s1870, 2, 0};
rt_slice t1873 = rpp_line_number(v_g, v_i);
rt_slice t1874 = rpp_cat3(v_passed, t1870, t1873);
rt_slice t1875 = {s1875, 1, 0};
rt_slice t1876 = rpp_cat3(v_start, t1874, t1875);
rt_slice v_call = t1876;
(void)v_call;
rpps_Ctx t1880 = v_g.f_c;
rt_slice t1885 = rpp_declare_c(t1880, v_t, v_spec, v_name, v_call);
rt_slice t1886 = rpp_line(v_text_, t1885);
v_text_ = t1886;
}
} else {
{
rt_slice t1890 = {s1890, 2, 0};
bool t1891 = rpp_equal(v_op, t1890);
bool t1892 = !(t1891);
bool t1897 = t1892;
if (t1897) {
rt_slice t1894 = {s1894, 2, 0};
bool t1895 = rpp_equal(v_op, t1894);
bool t1896 = !(t1895);
t1897 = t1896;
}
if (t1897) {
{
rt_slice t1898 = {s1898, 1, 0};
rt_slice t1900 = {s1900, 1, 0};
rt_slice t1901 = rpp_cat3(t1898, v_a, t1900);
rt_slice t1903 = {s1903, 1, 0};
rt_slice t1905 = {s1905, 1, 0};
rt_slice t1906 = rpp_cat3(t1903, v_b, t1905);
rt_slice t1907 = rpp_cat3(t1901, v_op, t1906);
rt_slice v_test = t1907;
(void)v_test;
rpps_Ctx t1911 = v_g.f_c;
rt_slice t1916 = rpp_declare_c(t1911, v_t, v_spec, v_name, v_test);
rt_slice t1917 = rpp_line(v_text_, t1916);
v_text_ = t1917;
}
}
}
}
t1924 = v_text_;
}
v_more = t1924;
return v_more;
}
rt_slice rpp_call_arguments(rpps_Gen v_g, uint64_t v_i, bool v_spec, bool v_fit) {
rt_slice v_out;
(void)v_out;
rt_slice t2013;
{
rpps_Ctx t1939 = v_g.f_c;
rt_slice t1941 = rpp_kids(t1939, v_i);
rt_slice v_args = t1941;
(void)v_args;
rt_slice t1944 = {0, 0, 0};
rt_slice v_text_ = t1944;
(void)v_text_;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2011 = false;
rt_num was2011 = 0;
(void)ran2011;
(void)was2011;
int phase2011 = 0;
(void)phase2011;
for (;;) {
goto skip1951;
cond2011: {
uint64_t t1950 = v_args.len;
bool t1951 = (v_k < t1950);
if (!(t1951)) break;
goto body2011;
}
skip1951: ;
goto skip1956;
go1956: {
rt_num t1954 = (rt_num)v_args.len;
bool t1955 = (((rt_num)v_k) <= t1954);
if (!(t1955)) rt_fail(497, "loop invariant failed");
goto aft1956;
}
skip1956: ;
goto skip1961;
go1961: {
rt_num t1958 = (rt_num)v_args.len;
rt_num t1960 = rt_csub(t1958, ((rt_num)v_k), 498);
rt_num now1961 = t1960;
if (phase2011 == 1 && !(was2011 >= 0 && now1961 < was2011)) rt_fail(496, "loop measure did not decrease");
was2011 = now1961;
if (phase2011 == 1) goto one2011;
goto two2011;
}
skip1961: ;
goto go1956;
aft1956: ;
if (ran2011) { phase2011 = 1; goto go1961; } one2011: ;
goto cond2011;
body2011: ;
phase2011 = 2; goto go1961; two2011: ;
ran2011 = true;
{
uint64_t at1964 = rt_index(v_args, v_k, 500);
uint64_t t1964 = ((const uint64_t *)v_args.data)[at1964];
uint64_t v_arg = t1964;
(void)v_arg;
rt_slice t1969 = rpp_value_of(v_g, v_arg, v_spec);
rt_slice v_value = t1969;
(void)v_value;
bool t1973 = v_fit;
if (t1973) {
t1973 = v_spec;
}
bool t1978 = t1973;
if (t1978) {
rpps_Type t1976 = rpp_type_at_node(v_g, v_arg);
bool t1977 = rpp_is_number(t1976);
t1978 = t1977;
}
if (t1978) {
{
rt_slice t1979 = {s1979, 7, 0};
rt_slice t1981 = {s1981, 2, 0};
rt_slice t1982 = rpp_cat3(t1979, v_value, t1981);
rt_slice v_start = t1982;
(void)v_start;
rt_slice t1987 = rpp_line_number(v_g, v_i);
rt_slice t1988 = {s1988, 1, 0};
rt_slice t1989 = rpp_cat3(v_start, t1987, t1988);
v_value = t1989;
}
}
bool t1995 = (v_k > UINT64_C(0));
if (t1995) {
{
rt_slice t1997 = {s1997, 2, 0};
rt_slice t1998 = rpp_add(v_text_, t1997);
v_text_ = t1998;
}
}
rt_slice t2004 = rpp_add(v_text_, v_value);
v_text_ = t2004;
uint64_t t2008 = rt_add(v_k, UINT64_C(1), 508);
v_k = t2008;
}
}
t2013 = v_text_;
}
v_out = t2013;
return v_out;
}
rt_slice rpp_emit_call(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2225;
{
rpps_Ctx t2028 = v_g.f_c;
rt_slice t2030 = rpp_node_text(t2028, v_i);
rt_slice v_callee = t2030;
(void)v_callee;
rpps_Type t2034 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t2034;
(void)v_t;
rt_slice t2037 = rpp_temp(v_i);
rt_slice v_name = t2037;
(void)v_name;
rpps_Ctx t2040 = v_g.f_c;
uint64_t t2043 = rpp_kid(t2040, v_i, UINT64_C(0));
uint64_t v_first_arg = t2043;
(void)v_first_arg;
rt_slice t2048 = rpp_value_of(v_g, v_first_arg, v_spec);
rt_slice v_a = t2048;
(void)v_a;
rt_slice v_text_ = v_out;
(void)v_text_;
rt_slice t2053 = {s2053, 3, 0};
bool t2054 = rpp_equal(v_callee, t2053);
if (t2054) {
{
rt_slice t2065;
if (v_spec) {
rt_slice t2060;
{
rt_slice t2056 = {s2056, 8, 0};
rt_slice t2058 = {s2058, 4, 0};
rt_slice t2059 = rpp_cat3(t2056, v_a, t2058);
t2060 = t2059;
}
t2065 = t2060;
} else {
rt_slice t2064;
{
rt_slice t2062 = {s2062, 4, 0};
rt_slice t2063 = rpp_join(v_a, t2062);
t2064 = t2063;
}
t2065 = t2064;
}
rt_slice v_count = t2065;
(void)v_count;
rpps_Ctx t2069 = v_g.f_c;
rt_slice t2074 = rpp_declare_c(t2069, v_t, v_spec, v_name, v_count);
rt_slice t2075 = rpp_line(v_text_, t2074);
v_text_ = t2075;
}
} else {
{
rt_slice t2079 = {s2079, 3, 0};
bool t2080 = rpp_equal(v_callee, t2079);
if (t2080) {
{
rt_slice t2081 = {s2081, 7, 0};
rt_slice t2083 = {s2083, 2, 0};
rt_slice t2084 = rpp_cat3(t2081, v_a, t2083);
rt_slice v_start = t2084;
(void)v_start;
rpps_Ctx t2088 = v_g.f_c;
rt_slice t2095 = rpp_line_number(v_g, v_i);
rt_slice t2096 = {s2096, 1, 0};
rt_slice t2097 = rpp_cat3(v_start, t2095, t2096);
rt_slice t2098 = rpp_declare_c(t2088, v_t, v_spec, v_name, t2097);
rt_slice t2099 = rpp_line(v_text_, t2098);
v_text_ = t2099;
}
} else {
{
rt_slice t2103 = {s2103, 4, 0};
bool t2104 = rpp_equal(v_callee, t2103);
if (t2104) {
{
rpps_Ctx t2106 = v_g.f_c;
uint64_t t2109 = rpp_kid(t2106, v_i, UINT64_C(1));
uint64_t v_item = t2109;
(void)v_item;
rt_slice t2111 = {s2111, 4, 0};
rt_slice t2113 = rpp_tag(t2111, v_i);
rt_slice v_slot = t2113;
(void)v_slot;
rpps_Type t2117 = rpp_type_at_node(v_g, v_item);
rpps_Type v_item_type = t2117;
(void)v_item_type;
rpps_Ctx t2121 = v_g.f_c;
rt_slice t2128 = rpp_value_of(v_g, v_item, v_spec);
rt_slice t2129 = rpp_declare_c(t2121, v_item_type, false, v_slot, t2128);
rt_slice t2130 = rpp_line(v_text_, t2129);
v_text_ = t2130;
rt_slice t2132 = {s2132, 8, 0};
rt_slice t2134 = {s2134, 3, 0};
rt_slice t2135 = rpp_cat3(t2132, v_a, t2134);
rt_slice v_start = t2135;
(void)v_start;
rt_slice t2139 = {s2139, 9, 0};
rt_slice t2141 = {s2141, 1, 0};
rt_slice t2142 = rpp_cat3(t2139, v_slot, t2141);
rt_slice t2143 = rpp_cat3(v_start, v_slot, t2142);
rt_slice v_call = t2143;
(void)v_call;
rpps_Ctx t2147 = v_g.f_c;
rt_slice t2152 = rpp_declare_c(t2147, v_t, v_spec, v_name, v_call);
rt_slice t2153 = rpp_line(v_text_, t2152);
v_text_ = t2153;
}
} else {
{
rt_slice t2157 = {s2157, 9, 0};
bool t2158 = rpp_equal(v_callee, t2157);
bool t2162 = t2158;
if (!t2162) {
rt_slice t2160 = {s2160, 10, 0};
bool t2161 = rpp_equal(v_callee, t2160);
t2162 = t2161;
}
bool t2166 = t2162;
if (!t2166) {
rt_slice t2164 = {s2164, 5, 0};
bool t2165 = rpp_equal(v_callee, t2164);
t2166 = t2165;
}
if (t2166) {
{
rt_slice t2167 = {s2167, 3, 0};
rt_slice t2169 = {s2169, 1, 0};
rt_slice t2170 = rpp_cat3(t2167, v_callee, t2169);
rt_slice v_start = t2170;
(void)v_start;
rt_slice t2177 = rpp_call_arguments(v_g, v_i, v_spec, false);
rt_slice t2178 = {s2178, 1, 0};
rt_slice t2179 = rpp_cat3(v_start, t2177, t2178);
rt_slice v_call = t2179;
(void)v_call;
rpps_Ctx t2183 = v_g.f_c;
rt_slice t2188 = rpp_declare_c(t2183, v_t, false, v_name, v_call);
rt_slice t2189 = rpp_line(v_text_, t2188);
v_text_ = t2189;
}
} else {
{
rt_slice t2192 = {s2192, 4, 0};
rt_slice t2194 = {s2194, 1, 0};
rt_slice t2195 = rpp_cat3(t2192, v_callee, t2194);
rt_slice v_start = t2195;
(void)v_start;
rt_slice t2202 = rpp_call_arguments(v_g, v_i, v_spec, true);
rt_slice t2203 = {s2203, 1, 0};
rt_slice t2204 = rpp_cat3(v_start, t2202, t2203);
rt_slice v_call = t2204;
(void)v_call;
rpps_Ctx t2208 = v_g.f_c;
rt_slice t2213 = rpp_declare_c(t2208, v_t, v_spec, v_name, v_call);
rt_slice t2214 = rpp_line(v_text_, t2213);
v_text_ = t2214;
}
}
}
}
}
}
}
}
t2225 = v_text_;
}
v_more = t2225;
return v_more;
}
bool rpp_all_numbers(rpps_Ctx v_c, uint64_t v_i) {
bool v_yes;
(void)v_yes;
bool t2277;
{
rt_slice t2237 = rpp_kids(v_c, v_i);
rt_slice v_parts = t2237;
(void)v_parts;
bool v_found = true;
(void)v_found;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2275 = false;
rt_num was2275 = 0;
(void)ran2275;
(void)was2275;
int phase2275 = 0;
(void)phase2275;
for (;;) {
goto skip2246;
cond2275: {
uint64_t t2245 = v_parts.len;
bool t2246 = (v_k < t2245);
if (!(t2246)) break;
goto body2275;
}
skip2246: ;
goto skip2251;
go2251: {
rt_num t2249 = (rt_num)v_parts.len;
bool t2250 = (((rt_num)v_k) <= t2249);
if (!(t2250)) rt_fail(555, "loop invariant failed");
goto aft2251;
}
skip2251: ;
goto skip2256;
go2256: {
rt_num t2253 = (rt_num)v_parts.len;
rt_num t2255 = rt_csub(t2253, ((rt_num)v_k), 556);
rt_num now2256 = t2255;
if (phase2275 == 1 && !(was2275 >= 0 && now2256 < was2275)) rt_fail(554, "loop measure did not decrease");
was2275 = now2256;
if (phase2275 == 1) goto one2275;
goto two2275;
}
skip2256: ;
goto go2251;
aft2251: ;
if (ran2275) { phase2275 = 1; goto go2256; } one2275: ;
goto cond2275;
body2275: ;
phase2275 = 2; goto go2256; two2275: ;
ran2275 = true;
{
uint64_t at2260 = rt_index(v_parts, v_k, 558);
uint64_t t2260 = ((const uint64_t *)v_parts.data)[at2260];
rpps_Kind t2261 = rpp_kind_at(v_c, t2260);
if (t2261.tag == rppv_Kind__Int) {
{
}
} else {
{
v_found = false;
}
}
uint64_t t2272 = rt_add(v_k, UINT64_C(1), 562);
v_k = t2272;
}
}
t2277 = v_found;
}
v_yes = t2277;
return v_yes;
}
rt_slice rpp_emit_array(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2458;
{
rpps_Ctx t2292 = v_g.f_c;
rt_slice t2294 = rpp_kids(t2292, v_i);
rt_slice v_parts = t2294;
(void)v_parts;
rt_slice t2297 = rpp_temp(v_i);
rt_slice v_name = t2297;
(void)v_name;
uint64_t t2300 = v_parts.len;
rt_slice t2301 = rpp_digits(t2300);
rt_slice v_count = t2301;
(void)v_count;
rt_slice v_text_ = v_out;
(void)v_text_;
uint64_t t2306 = v_parts.len;
bool t2308 = (t2306 == UINT64_C(0));
if (t2308) {
{
rt_slice t2310 = {s2310, 9, 0};
rt_slice t2312 = {s2312, 13, 0};
rt_slice t2313 = rpp_cat3(t2310, v_name, t2312);
rt_slice t2314 = rpp_line(v_text_, t2313);
v_text_ = t2314;
}
} else {
{
rpps_Ctx t2318 = v_g.f_c;
bool t2320 = rpp_all_numbers(t2318, v_i);
if (t2320) {
{
rt_slice t2321 = {s2321, 9, 0};
rt_slice t2323 = {s2323, 4, 0};
rt_slice t2324 = rpp_cat3(t2321, v_name, t2323);
rt_slice v_head = t2324;
(void)v_head;
rt_slice t2328 = {s2328, 1, 0};
rt_slice t2330 = rpp_tag(t2328, v_i);
rt_slice t2331 = {s2331, 2, 0};
rt_slice t2333 = {s2333, 5, 0};
rt_slice t2334 = rpp_cat3(t2331, v_count, t2333);
rt_slice t2335 = rpp_cat3(v_head, t2330, t2334);
rt_slice t2336 = rpp_line(v_text_, t2335);
v_text_ = t2336;
}
} else {
{
rt_slice t2339 = {s2339, 1, 0};
rt_slice t2341 = rpp_tag(t2339, v_i);
rt_slice v_buffer = t2341;
(void)v_buffer;
rpps_Ctx t2344 = v_g.f_c;
uint64_t at2348 = rt_index(v_parts, UINT64_C(0), 581);
uint64_t t2348 = ((const uint64_t *)v_parts.data)[at2348];
rpps_Type t2349 = rpp_type_at_node(v_g, t2348);
rt_slice t2351 = rpp_ctype(t2344, t2349, false);
rt_slice v_type_ = t2351;
(void)v_type_;
rt_slice t2354 = {s2354, 2, 0};
rt_slice t2356 = rpp_cat3(v_type_, t2354, v_buffer);
rt_slice v_head = t2356;
(void)v_head;
rt_slice t2358 = {s2358, 12, 0};
rt_slice t2360 = {s2360, 11, 0};
rt_slice t2361 = rpp_cat3(t2358, v_count, t2360);
rt_slice t2363 = {s2363, 2, 0};
rt_slice t2364 = rpp_cat3(t2361, v_buffer, t2363);
rt_slice v_size = t2364;
(void)v_size;
rt_slice t2369 = rpp_join(v_head, v_size);
rt_slice t2370 = rpp_line(v_text_, t2369);
v_text_ = t2370;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2437 = false;
rt_num was2437 = 0;
(void)ran2437;
(void)was2437;
int phase2437 = 0;
(void)phase2437;
for (;;) {
goto skip2377;
cond2437: {
uint64_t t2376 = v_parts.len;
bool t2377 = (v_k < t2376);
if (!(t2377)) break;
goto body2437;
}
skip2377: ;
goto skip2382;
go2382: {
rt_num t2380 = (rt_num)v_parts.len;
bool t2381 = (((rt_num)v_k) <= t2380);
if (!(t2381)) rt_fail(587, "loop invariant failed");
goto aft2382;
}
skip2382: ;
goto skip2387;
go2387: {
rt_num t2384 = (rt_num)v_parts.len;
rt_num t2386 = rt_csub(t2384, ((rt_num)v_k), 588);
rt_num now2387 = t2386;
if (phase2437 == 1 && !(was2437 >= 0 && now2387 < was2437)) rt_fail(586, "loop measure did not decrease");
was2437 = now2387;
if (phase2437 == 1) goto one2437;
goto two2437;
}
skip2387: ;
goto go2382;
aft2382: ;
if (ran2437) { phase2437 = 1; goto go2387; } one2437: ;
goto cond2437;
body2437: ;
phase2437 = 2; goto go2387; two2437: ;
ran2437 = true;
{
uint64_t at2390 = rt_index(v_parts, v_k, 590);
uint64_t t2390 = ((const uint64_t *)v_parts.data)[at2390];
uint64_t v_part = t2390;
(void)v_part;
rt_slice t2395 = rpp_value_of(v_g, v_part, v_spec);
rt_slice v_value = t2395;
(void)v_value;
bool t2402 = v_spec;
if (t2402) {
rpps_Type t2400 = rpp_type_at_node(v_g, v_part);
bool t2401 = rpp_is_number(t2400);
t2402 = t2401;
}
if (t2402) {
{
rt_slice t2403 = {s2403, 7, 0};
rt_slice t2405 = {s2405, 2, 0};
rt_slice t2406 = rpp_cat3(t2403, v_value, t2405);
rt_slice v_start = t2406;
(void)v_start;
rt_slice t2411 = rpp_line_number(v_g, v_i);
rt_slice t2412 = {s2412, 1, 0};
rt_slice t2413 = rpp_cat3(v_start, t2411, t2412);
v_value = t2413;
}
}
rt_slice t2418 = {s2418, 1, 0};
rt_slice t2420 = rpp_digits(v_k);
rt_slice t2421 = rpp_cat3(v_buffer, t2418, t2420);
rt_slice t2422 = {s2422, 4, 0};
rt_slice t2424 = rpp_cat3(t2421, t2422, v_value);
rt_slice v_slot = t2424;
(void)v_slot;
rt_slice t2428 = {s2428, 1, 0};
rt_slice t2429 = rpp_join(v_slot, t2428);
rt_slice t2430 = rpp_line(v_text_, t2429);
v_text_ = t2430;
uint64_t t2434 = rt_add(v_k, UINT64_C(1), 598);
v_k = t2434;
}
}
rt_slice t2438 = {s2438, 9, 0};
rt_slice t2440 = {s2440, 4, 0};
rt_slice t2441 = rpp_cat3(t2438, v_name, t2440);
rt_slice v_head2 = t2441;
(void)v_head2;
rt_slice t2446 = {s2446, 2, 0};
rt_slice t2448 = {s2448, 5, 0};
rt_slice t2449 = rpp_cat3(t2446, v_count, t2448);
rt_slice t2450 = rpp_cat3(v_head2, v_buffer, t2449);
rt_slice t2451 = rpp_line(v_text_, t2450);
v_text_ = t2451;
}
}
}
}
t2458 = v_text_;
}
v_more = t2458;
return v_more;
}
rt_slice rpp_static_list(rpps_Gen v_g, uint64_t v_i, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2696;
{
rt_slice t2471 = {0, 0, 0};
rt_slice v_values = t2471;
(void)v_values;
rpps_Ctx t2474 = v_g.f_c;
rpps_Kind t2476 = rpp_kind_at(t2474, v_i);
if (t2476.tag == rppv_Kind__Text) {
{
rpps_Ctx t2479 = v_g.f_c;
rt_slice t2481 = rpp_node_text(t2479, v_i);
rt_slice v_written = t2481;
(void)v_written;
uint64_t v_k = UINT64_C(1);
(void)v_k;
bool ran2512 = false;
rt_num was2512 = 0;
(void)ran2512;
(void)was2512;
int phase2512 = 0;
(void)phase2512;
for (;;) {
goto skip2495;
cond2512: {
uint64_t t2487 = v_written.len;
bool t2488 = (v_k < t2487);
bool t2495 = t2488;
if (t2495) {
uint64_t t2491 = rt_add(v_k, UINT64_C(1), 615);
uint64_t t2493 = v_written.len;
bool t2494 = (t2491 < t2493);
t2495 = t2494;
}
if (!(t2495)) break;
goto body2512;
}
skip2495: ;
goto skip2500;
go2500: {
rt_num t2497 = (rt_num)v_written.len;
rt_num t2499 = rt_csub(t2497, ((rt_num)v_k), 616);
rt_num now2500 = t2499;
if (phase2512 == 1 && !(was2512 >= 0 && now2500 < was2512)) rt_fail(615, "loop measure did not decrease");
was2512 = now2500;
if (phase2512 == 1) goto one2512;
goto two2512;
}
skip2500: ;
if (ran2512) { phase2512 = 1; goto go2500; } one2512: ;
goto cond2512;
body2512: ;
phase2512 = 2; goto go2500; two2512: ;
ran2512 = true;
{
uint64_t at2504 = rt_index(v_written, v_k, 618);
uint64_t t2504 = ((const uint64_t *)v_written.data)[at2504];
uint64_t item2505 = t2504;
rt_slice t2505 = rt_push(v_values, &item2505, sizeof item2505);
v_values = t2505;
uint64_t t2509 = rt_add(v_k, UINT64_C(1), 619);
v_k = t2509;
}
}
}
} else if (t2476.tag == rppv_Kind__Array) {
{
rpps_Ctx t2517 = v_g.f_c;
bool t2519 = rpp_all_numbers(t2517, v_i);
if (t2519) {
{
rpps_Ctx t2521 = v_g.f_c;
rt_slice t2523 = rpp_kids(t2521, v_i);
rt_slice v_parts = t2523;
(void)v_parts;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2606 = false;
rt_num was2606 = 0;
(void)ran2606;
(void)was2606;
int phase2606 = 0;
(void)phase2606;
for (;;) {
goto skip2530;
cond2606: {
uint64_t t2529 = v_parts.len;
bool t2530 = (v_k < t2529);
if (!(t2530)) break;
goto body2606;
}
skip2530: ;
goto skip2535;
go2535: {
rt_num t2533 = (rt_num)v_parts.len;
bool t2534 = (((rt_num)v_k) <= t2533);
if (!(t2534)) rt_fail(627, "loop invariant failed");
goto aft2535;
}
skip2535: ;
goto skip2540;
go2540: {
rt_num t2537 = (rt_num)v_parts.len;
rt_num t2539 = rt_csub(t2537, ((rt_num)v_k), 628);
rt_num now2540 = t2539;
if (phase2606 == 1 && !(was2606 >= 0 && now2540 < was2606)) rt_fail(626, "loop measure did not decrease");
was2606 = now2540;
if (phase2606 == 1) goto one2606;
goto two2606;
}
skip2540: ;
goto go2535;
aft2535: ;
if (ran2606) { phase2606 = 1; goto go2540; } one2606: ;
goto cond2606;
body2606: ;
phase2606 = 2; goto go2540; two2606: ;
ran2606 = true;
{
rpps_Ctx t2542 = v_g.f_c;
uint64_t at2545 = rt_index(v_parts, v_k, 630);
uint64_t t2545 = ((const uint64_t *)v_parts.data)[at2545];
rt_slice t2546 = rpp_node_text(t2542, t2545);
rt_slice v_written = t2546;
(void)v_written;
uint64_t v_number = UINT64_C(0);
(void)v_number;
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran2596 = false;
rt_num was2596 = 0;
(void)ran2596;
(void)was2596;
int phase2596 = 0;
(void)phase2596;
for (;;) {
goto skip2555;
cond2596: {
uint64_t t2554 = v_written.len;
bool t2555 = (v_j < t2554);
if (!(t2555)) break;
goto body2596;
}
skip2555: ;
goto skip2560;
go2560: {
rt_num t2558 = (rt_num)v_written.len;
bool t2559 = (((rt_num)v_j) <= t2558);
if (!(t2559)) rt_fail(634, "loop invariant failed");
goto aft2560;
}
skip2560: ;
goto skip2565;
go2565: {
rt_num t2562 = (rt_num)v_written.len;
rt_num t2564 = rt_csub(t2562, ((rt_num)v_j), 635);
rt_num now2565 = t2564;
if (phase2596 == 1 && !(was2596 >= 0 && now2565 < was2596)) rt_fail(633, "loop measure did not decrease");
was2596 = now2565;
if (phase2596 == 1) goto one2596;
goto two2596;
}
skip2565: ;
goto go2560;
aft2560: ;
if (ran2596) { phase2596 = 1; goto go2565; } one2596: ;
goto cond2596;
body2596: ;
phase2596 = 2; goto go2565; two2596: ;
ran2596 = true;
{
uint64_t at2568 = rt_index(v_written, v_j, 637);
uint64_t t2568 = ((const uint64_t *)v_written.data)[at2568];
uint64_t v_d = t2568;
(void)v_d;
bool t2572 = (v_number < UINT64_C(1000000000000000000));
bool t2576 = t2572;
if (t2576) {
bool t2575 = (v_d >= UINT64_C(48));
t2576 = t2575;
}
bool t2580 = t2576;
if (t2580) {
bool t2579 = (v_d <= UINT64_C(57));
t2580 = t2579;
}
if (t2580) {
{
uint64_t t2583 = rt_mul(v_number, UINT64_C(10), 639);
uint64_t t2586 = rt_sub(v_d, UINT64_C(48), 639);
uint64_t t2587 = rt_add(t2583, t2586, 639);
v_number = t2587;
}
}
uint64_t t2593 = rt_add(v_j, UINT64_C(1), 641);
v_j = t2593;
}
}
uint64_t item2599 = v_number;
rt_slice t2599 = rt_push(v_values, &item2599, sizeof item2599);
v_values = t2599;
uint64_t t2603 = rt_add(v_k, UINT64_C(1), 644);
v_k = t2603;
}
}
}
}
}
} else {
{
}
}
rt_slice v_text_ = v_out;
(void)v_text_;
bool t2634;
rpps_Ctx t2617 = v_g.f_c;
rpps_Kind t2619 = rpp_kind_at(t2617, v_i);
if (t2619.tag == rppv_Kind__Text) {
bool t2622;
{
t2622 = true;
}
t2634 = t2622;
} else if (t2619.tag == rppv_Kind__Array) {
bool t2629;
{
uint64_t t2626 = v_values.len;
bool t2628 = (t2626 > UINT64_C(0));
t2629 = t2628;
}
t2634 = t2629;
} else {
bool t2632;
{
t2632 = false;
}
t2634 = t2632;
}
bool v_is_list = t2634;
(void)v_is_list;
if (v_is_list) {
{
rt_slice t2638 = {0, 0, 0};
rt_slice v_body = t2638;
(void)v_body;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2670 = false;
rt_num was2670 = 0;
(void)ran2670;
(void)was2670;
int phase2670 = 0;
(void)phase2670;
for (;;) {
goto skip2645;
cond2670: {
uint64_t t2644 = v_values.len;
bool t2645 = (v_k < t2644);
if (!(t2645)) break;
goto body2670;
}
skip2645: ;
goto skip2650;
go2650: {
rt_num t2648 = (rt_num)v_values.len;
bool t2649 = (((rt_num)v_k) <= t2648);
if (!(t2649)) rt_fail(660, "loop invariant failed");
goto aft2650;
}
skip2650: ;
goto skip2655;
go2655: {
rt_num t2652 = (rt_num)v_values.len;
rt_num t2654 = rt_csub(t2652, ((rt_num)v_k), 661);
rt_num now2655 = t2654;
if (phase2670 == 1 && !(was2670 >= 0 && now2655 < was2670)) rt_fail(659, "loop measure did not decrease");
was2670 = now2655;
if (phase2670 == 1) goto one2670;
goto two2670;
}
skip2655: ;
goto go2650;
aft2650: ;
if (ran2670) { phase2670 = 1; goto go2655; } one2670: ;
goto cond2670;
body2670: ;
phase2670 = 2; goto go2655; two2670: ;
ran2670 = true;
{
uint64_t at2659 = rt_index(v_values, v_k, 663);
uint64_t t2659 = ((const uint64_t *)v_values.data)[at2659];
rt_slice t2660 = rpp_digits(t2659);
rt_slice t2661 = {s2661, 1, 0};
rt_slice t2662 = rpp_join(t2660, t2661);
rt_slice t2663 = rpp_add(v_body, t2662);
v_body = t2663;
uint64_t t2667 = rt_add(v_k, UINT64_C(1), 664);
v_k = t2667;
}
}
uint64_t t2672 = v_values.len;
bool t2674 = (t2672 == UINT64_C(0));
if (t2674) {
{
rt_slice t2675 = {s2675, 1, 0};
v_body = t2675;
}
}
rt_slice t2679 = {s2679, 22, 0};
rt_slice t2680 = {s2680, 1, 0};
rt_slice t2682 = rpp_tag(t2680, v_i);
rt_slice t2683 = {s2683, 6, 0};
rt_slice t2684 = rpp_cat3(t2679, t2682, t2683);
rt_slice v_head = t2684;
(void)v_head;
rt_slice t2689 = {s2689, 2, 0};
rt_slice t2690 = rpp_cat3(v_head, v_body, t2689);
rt_slice t2691 = rpp_line(v_text_, t2690);
v_text_ = t2691;
}
}
t2696 = v_text_;
}
v_more = t2696;
return v_more;
}
rt_slice rpp_emit_text(rpps_Gen v_g, uint64_t v_i, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2744;
{
rpps_Ctx t2709 = v_g.f_c;
rt_slice t2711 = rpp_node_text(t2709, v_i);
rt_slice v_written = t2711;
(void)v_written;
uint64_t v_count = UINT64_C(0);
(void)v_count;
uint64_t t2716 = v_written.len;
bool t2718 = (t2716 >= UINT64_C(2));
if (t2718) {
{
uint64_t t2720 = v_written.len;
uint64_t t2722 = rt_sub(t2720, UINT64_C(2), 678);
v_count = t2722;
}
}
rt_slice t2726 = {s2726, 9, 0};
rt_slice t2728 = rpp_temp(v_i);
rt_slice t2729 = {s2729, 4, 0};
rt_slice t2730 = rpp_cat3(t2726, t2728, t2729);
rt_slice v_head = t2730;
(void)v_head;
rt_slice t2734 = {s2734, 1, 0};
rt_slice t2736 = rpp_tag(t2734, v_i);
rt_slice t2737 = {s2737, 2, 0};
rt_slice t2739 = rpp_digits(v_count);
rt_slice t2740 = {s2740, 5, 0};
rt_slice t2741 = rpp_cat3(t2737, t2739, t2740);
rt_slice t2742 = rpp_cat3(v_head, t2736, t2741);
rt_slice t2743 = rpp_line(v_out, t2742);
t2744 = t2743;
}
v_more = t2744;
return v_more;
}
rt_slice rpp_emit_index(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2835;
{
rpps_Ctx t2760 = v_g.f_c;
uint64_t t2763 = rpp_kid(t2760, v_i, UINT64_C(0));
rt_slice t2765 = rpp_value_of(v_g, t2763, v_spec);
rt_slice v_base = t2765;
(void)v_base;
rpps_Ctx t2769 = v_g.f_c;
uint64_t t2772 = rpp_kid(t2769, v_i, UINT64_C(1));
rt_slice t2774 = rpp_value_of(v_g, t2772, v_spec);
rt_slice v_at = t2774;
(void)v_at;
rpps_Type t2778 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t2778;
(void)v_t;
rt_slice t2780 = {s2780, 2, 0};
rt_slice t2782 = rpp_tag(t2780, v_i);
rt_slice v_place_ = t2782;
(void)v_place_;
rt_slice t2784 = {s2784, 9, 0};
rt_slice t2786 = {s2786, 12, 0};
rt_slice t2787 = rpp_cat3(t2784, v_place_, t2786);
rt_slice v_start = t2787;
(void)v_start;
rt_slice t2790 = {s2790, 2, 0};
rt_slice t2792 = rpp_cat3(v_base, t2790, v_at);
rt_slice v_passed = t2792;
(void)v_passed;
rt_slice t2797 = {s2797, 2, 0};
rt_slice t2800 = rpp_line_number(v_g, v_i);
rt_slice t2801 = {s2801, 2, 0};
rt_slice t2802 = rpp_cat3(t2797, t2800, t2801);
rt_slice t2803 = rpp_cat3(v_start, v_passed, t2802);
rt_slice t2804 = rpp_line(v_out, t2803);
rt_slice v_text_ = t2804;
(void)v_text_;
rt_slice t2806 = {s2806, 8, 0};
rpps_Ctx t2808 = v_g.f_c;
rt_slice t2811 = rpp_ctype(t2808, v_t, false);
rt_slice t2812 = {s2812, 3, 0};
rt_slice t2813 = rpp_cat3(t2806, t2811, t2812);
rt_slice v_item = t2813;
(void)v_item;
rt_slice t2817 = {s2817, 7, 0};
rt_slice t2819 = {s2819, 1, 0};
rt_slice t2820 = rpp_cat3(t2817, v_place_, t2819);
rt_slice t2821 = rpp_cat3(v_item, v_base, t2820);
rt_slice v_read = t2821;
(void)v_read;
rpps_Ctx t2825 = v_g.f_c;
rt_slice t2829 = rpp_temp(v_i);
rt_slice t2831 = rpp_declare_c(t2825, v_t, v_spec, t2829, v_read);
rt_slice t2832 = rpp_line(v_text_, t2831);
v_text_ = t2832;
t2835 = v_text_;
}
v_more = t2835;
return v_more;
}
rt_slice rpp_emit_struct(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t2949;
{
rpps_Ctx t2850 = v_g.f_c;
rt_slice t2852 = rpp_kids(t2850, v_i);
rt_slice v_parts = t2852;
(void)v_parts;
rt_slice t2855 = {0, 0, 0};
rt_slice v_fields = t2855;
(void)v_fields;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran2928 = false;
rt_num was2928 = 0;
(void)ran2928;
(void)was2928;
int phase2928 = 0;
(void)phase2928;
for (;;) {
goto skip2862;
cond2928: {
uint64_t t2861 = v_parts.len;
bool t2862 = (v_k < t2861);
if (!(t2862)) break;
goto body2928;
}
skip2862: ;
goto skip2867;
go2867: {
rt_num t2865 = (rt_num)v_parts.len;
bool t2866 = (((rt_num)v_k) <= t2865);
if (!(t2866)) rt_fail(706, "loop invariant failed");
goto aft2867;
}
skip2867: ;
goto skip2872;
go2872: {
rt_num t2869 = (rt_num)v_parts.len;
rt_num t2871 = rt_csub(t2869, ((rt_num)v_k), 707);
rt_num now2872 = t2871;
if (phase2928 == 1 && !(was2928 >= 0 && now2872 < was2928)) rt_fail(705, "loop measure did not decrease");
was2928 = now2872;
if (phase2928 == 1) goto one2928;
goto two2928;
}
skip2872: ;
goto go2867;
aft2867: ;
if (ran2928) { phase2928 = 1; goto go2872; } one2928: ;
goto cond2928;
body2928: ;
phase2928 = 2; goto go2872; two2928: ;
ran2928 = true;
{
uint64_t at2875 = rt_index(v_parts, v_k, 709);
uint64_t t2875 = ((const uint64_t *)v_parts.data)[at2875];
uint64_t v_init = t2875;
(void)v_init;
rpps_Ctx t2878 = v_g.f_c;
uint64_t t2881 = rpp_kid(t2878, v_init, UINT64_C(0));
uint64_t v_child = t2881;
(void)v_child;
rt_slice t2886 = rpp_value_of(v_g, v_child, v_spec);
rt_slice v_value = t2886;
(void)v_value;
bool t2893 = v_spec;
if (t2893) {
rpps_Type t2891 = rpp_type_at_node(v_g, v_child);
bool t2892 = rpp_is_number(t2891);
t2893 = t2892;
}
if (t2893) {
{
rt_slice t2894 = {s2894, 7, 0};
rt_slice t2896 = {s2896, 2, 0};
rt_slice t2897 = rpp_cat3(t2894, v_value, t2896);
rt_slice v_start = t2897;
(void)v_start;
rt_slice t2902 = rpp_line_number(v_g, v_i);
rt_slice t2903 = {s2903, 1, 0};
rt_slice t2904 = rpp_cat3(v_start, t2902, t2903);
v_value = t2904;
}
}
rt_slice t2908 = {s2908, 3, 0};
rpps_Ctx t2910 = v_g.f_c;
rt_slice t2912 = rpp_node_text(t2910, v_init);
rt_slice t2913 = {s2913, 3, 0};
rt_slice t2914 = rpp_cat3(t2908, t2912, t2913);
rt_slice v_field = t2914;
(void)v_field;
rt_slice t2919 = {s2919, 2, 0};
rt_slice t2920 = rpp_cat3(v_field, v_value, t2919);
rt_slice t2921 = rpp_add(v_fields, t2920);
v_fields = t2921;
uint64_t t2925 = rt_add(v_k, UINT64_C(1), 718);
v_k = t2925;
}
}
rpps_Ctx t2930 = v_g.f_c;
rpps_Type t2933 = rpp_type_at_node(v_g, v_i);
rt_slice t2935 = rpp_ctype(t2930, t2933, v_spec);
rt_slice t2936 = {s2936, 1, 0};
rt_slice t2938 = rpp_temp(v_i);
rt_slice t2939 = rpp_cat3(t2935, t2936, t2938);
rt_slice v_head = t2939;
(void)v_head;
rt_slice t2943 = {s2943, 4, 0};
rt_slice t2945 = {s2945, 2, 0};
rt_slice t2946 = rpp_join(v_fields, t2945);
rt_slice t2947 = rpp_cat3(v_head, t2943, t2946);
rt_slice t2948 = rpp_line(v_out, t2947);
t2949 = t2948;
}
v_more = t2949;
return v_more;
}
rt_slice rpp_emit_variant(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t3060;
{
rpps_Type t2965 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t2965;
(void)v_t;
rpps_Ctx t2968 = v_g.f_c;
rpps_Ctx t2970 = v_g.f_c;
uint64_t t2973 = rpp_kid(t2970, v_i, UINT64_C(0));
rt_slice t2974 = rpp_node_text(t2968, t2973);
rt_slice v_variant = t2974;
(void)v_variant;
rpps_Ctx t2977 = v_g.f_c;
uint64_t t2980 = rpp_kid(t2977, v_i, UINT64_C(1));
uint64_t v_payload = t2980;
(void)v_payload;
rt_slice t2982 = {s2982, 5, 0};
rpps_Ctx t2984 = v_g.f_c;
rt_slice t2986 = rpp_node_text(t2984, v_i);
rt_slice t2987 = {s2987, 2, 0};
rt_slice t2988 = rpp_cat3(t2982, t2986, t2987);
rt_slice t2990 = {s2990, 0, 0};
rt_slice t2991 = rpp_cat3(t2988, v_variant, t2990);
rt_slice v_constant_ = t2991;
(void)v_constant_;
rt_slice t2994 = {s2994, 7, 0};
rt_slice t2996 = rpp_join(t2994, v_constant_);
rt_slice v_inside_ = t2996;
(void)v_inside_;
rpps_Ctx t3000 = v_g.f_c;
rt_slice t3001 = t3000.f_nodes;
uint64_t t3002 = t3001.len;
bool t3003 = (v_payload < t3002);
if (t3003) {
{
rt_slice t3007 = rpp_value_of(v_g, v_payload, v_spec);
rt_slice v_value = t3007;
(void)v_value;
bool t3014 = v_spec;
if (t3014) {
rpps_Type t3012 = rpp_type_at_node(v_g, v_payload);
bool t3013 = rpp_is_number(t3012);
t3014 = t3013;
}
if (t3014) {
{
rt_slice t3015 = {s3015, 7, 0};
rt_slice t3017 = {s3017, 2, 0};
rt_slice t3018 = rpp_cat3(t3015, v_value, t3017);
rt_slice v_start = t3018;
(void)v_start;
rt_slice t3023 = rpp_line_number(v_g, v_i);
rt_slice t3024 = {s3024, 1, 0};
rt_slice t3025 = rpp_cat3(v_start, t3023, t3024);
v_value = t3025;
}
}
rt_slice t3029 = {s3029, 7, 0};
rt_slice t3031 = {s3031, 3, 0};
rt_slice t3032 = rpp_cat3(t3029, v_variant, t3031);
rt_slice v_member_ = t3032;
(void)v_member_;
rt_slice t3037 = rpp_join(v_member_, v_value);
rt_slice t3038 = rpp_add(v_inside_, t3037);
v_inside_ = t3038;
}
}
rpps_Ctx t3043 = v_g.f_c;
rt_slice t3046 = rpp_ctype(t3043, v_t, v_spec);
rt_slice t3047 = {s3047, 1, 0};
rt_slice t3049 = rpp_temp(v_i);
rt_slice t3050 = rpp_cat3(t3046, t3047, t3049);
rt_slice v_head = t3050;
(void)v_head;
rt_slice t3054 = {s3054, 4, 0};
rt_slice t3056 = {s3056, 2, 0};
rt_slice t3057 = rpp_join(v_inside_, t3056);
rt_slice t3058 = rpp_cat3(v_head, t3054, t3057);
rt_slice t3059 = rpp_line(v_out, t3058);
t3060 = t3059;
}
v_more = t3060;
return v_more;
}
rt_slice rpp_emit_node(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t3395;
{
rpps_Type t3076 = rpp_type_at_node(v_g, v_i);
rpps_Type v_t = t3076;
(void)v_t;
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t3081 = v_g.f_c;
rpps_Kind t3083 = rpp_kind_at(t3081, v_i);
if (t3083.tag == rppv_Kind__Binary) {
{
rt_slice t3089 = rpp_emit_binary(v_g, v_i, v_spec, v_text_);
v_text_ = t3089;
}
} else if (t3083.tag == rppv_Kind__Call) {
{
rt_slice t3098 = rpp_emit_call(v_g, v_i, v_spec, v_text_);
v_text_ = t3098;
}
} else if (t3083.tag == rppv_Kind__Array) {
{
rt_slice t3107 = rpp_emit_array(v_g, v_i, v_spec, v_text_);
v_text_ = t3107;
}
} else if (t3083.tag == rppv_Kind__Text) {
{
rt_slice t3115 = rpp_emit_text(v_g, v_i, v_text_);
v_text_ = t3115;
}
} else if (t3083.tag == rppv_Kind__Index) {
{
rt_slice t3124 = rpp_emit_index(v_g, v_i, v_spec, v_text_);
v_text_ = t3124;
}
} else if (t3083.tag == rppv_Kind__Struct) {
{
rt_slice t3133 = rpp_emit_struct(v_g, v_i, v_spec, v_text_);
v_text_ = t3133;
}
} else if (t3083.tag == rppv_Kind__Variant) {
{
rt_slice t3142 = rpp_emit_variant(v_g, v_i, v_spec, v_text_);
v_text_ = t3142;
}
} else if (t3083.tag == rppv_Kind__Not) {
{
rpps_Ctx t3149 = v_g.f_c;
uint64_t t3152 = rpp_kid(t3149, v_i, UINT64_C(0));
rt_slice t3154 = rpp_value_of(v_g, t3152, v_spec);
rt_slice v_inner = t3154;
(void)v_inner;
rpps_Ctx t3158 = v_g.f_c;
rt_slice t3162 = rpp_temp(v_i);
rt_slice t3163 = {s3163, 2, 0};
rt_slice t3165 = {s3165, 1, 0};
rt_slice t3166 = rpp_cat3(t3163, v_inner, t3165);
rt_slice t3167 = rpp_declare_c(t3158, v_t, v_spec, t3162, t3166);
rt_slice t3168 = rpp_line(v_text_, t3167);
v_text_ = t3168;
}
} else if (t3083.tag == rppv_Kind__Field) {
{
rpps_Ctx t3175 = v_g.f_c;
uint64_t t3178 = rpp_kid(t3175, v_i, UINT64_C(0));
rt_slice t3180 = rpp_value_of(v_g, t3178, v_spec);
rt_slice v_base = t3180;
(void)v_base;
rt_slice t3183 = {s3183, 3, 0};
rpps_Ctx t3185 = v_g.f_c;
rt_slice t3187 = rpp_node_text(t3185, v_i);
rt_slice t3188 = rpp_cat3(v_base, t3183, t3187);
rt_slice v_read = t3188;
(void)v_read;
rpps_Ctx t3192 = v_g.f_c;
rt_slice t3196 = rpp_temp(v_i);
rt_slice t3198 = rpp_declare_c(t3192, v_t, v_spec, t3196, v_read);
rt_slice t3199 = rpp_line(v_text_, t3198);
v_text_ = t3199;
}
} else if (t3083.tag == rppv_Kind__Init) {
{
}
} else if (t3083.tag == rppv_Kind__Let) {
{
rt_slice t3207 = {s3207, 2, 0};
rpps_Ctx t3209 = v_g.f_c;
rt_slice t3211 = rpp_node_text(t3209, v_i);
rt_slice t3212 = rpp_join(t3207, t3211);
rt_slice v_name = t3212;
(void)v_name;
rpps_Ctx t3216 = v_g.f_c;
uint64_t t3218 = rpp_last_kid(t3216, v_i);
rt_slice t3220 = rpp_value_of(v_g, t3218, v_spec);
rt_slice v_value = t3220;
(void)v_value;
rpps_Ctx t3224 = v_g.f_c;
rt_slice t3229 = rpp_declare_c(t3224, v_t, v_spec, v_name, v_value);
rt_slice t3230 = rpp_line(v_text_, t3229);
v_text_ = t3230;
rt_slice t3233 = {s3233, 6, 0};
rt_slice t3235 = {s3235, 1, 0};
rt_slice t3236 = rpp_cat3(t3233, v_name, t3235);
rt_slice t3237 = rpp_line(v_text_, t3236);
v_text_ = t3237;
}
} else if (t3083.tag == rppv_Kind__LetMut) {
{
rt_slice t3242 = {s3242, 2, 0};
rpps_Ctx t3244 = v_g.f_c;
rt_slice t3246 = rpp_node_text(t3244, v_i);
rt_slice t3247 = rpp_join(t3242, t3246);
rt_slice v_name = t3247;
(void)v_name;
rpps_Ctx t3251 = v_g.f_c;
uint64_t t3253 = rpp_last_kid(t3251, v_i);
rt_slice t3255 = rpp_value_of(v_g, t3253, v_spec);
rt_slice v_value = t3255;
(void)v_value;
rpps_Ctx t3259 = v_g.f_c;
rt_slice t3264 = rpp_declare_c(t3259, v_t, v_spec, v_name, v_value);
rt_slice t3265 = rpp_line(v_text_, t3264);
v_text_ = t3265;
rt_slice t3268 = {s3268, 6, 0};
rt_slice t3270 = {s3270, 1, 0};
rt_slice t3271 = rpp_cat3(t3268, v_name, t3270);
rt_slice t3272 = rpp_line(v_text_, t3271);
v_text_ = t3272;
}
} else if (t3083.tag == rppv_Kind__Assign) {
{
rt_slice t3277 = {s3277, 2, 0};
rpps_Ctx t3279 = v_g.f_c;
rt_slice t3281 = rpp_node_text(t3279, v_i);
rt_slice t3282 = rpp_join(t3277, t3281);
rt_slice v_name = t3282;
(void)v_name;
rpps_Ctx t3286 = v_g.f_c;
uint64_t t3289 = rpp_kid(t3286, v_i, UINT64_C(0));
rt_slice t3291 = rpp_value_of(v_g, t3289, v_spec);
rt_slice v_value = t3291;
(void)v_value;
rt_slice t3295 = {s3295, 3, 0};
rt_slice t3297 = {s3297, 1, 0};
rt_slice t3298 = rpp_join(v_value, t3297);
rt_slice t3299 = rpp_cat3(v_name, t3295, t3298);
rt_slice t3300 = rpp_line(v_text_, t3299);
v_text_ = t3300;
}
} else if (t3083.tag == rppv_Kind__Requires) {
{
rpps_Ctx t3306 = v_g.f_c;
uint64_t t3308 = rpp_function_of(t3306, v_i);
uint64_t v_function = t3308;
(void)v_function;
rt_slice t3310 = {s3310, 24, 0};
rpps_Ctx t3312 = v_g.f_c;
rt_slice t3314 = rpp_node_text(t3312, v_function);
rt_slice t3315 = rpp_join(t3310, t3314);
rt_slice v_message = t3315;
(void)v_message;
rpps_Ctx t3319 = v_g.f_c;
uint64_t t3322 = rpp_kid(t3319, v_i, UINT64_C(0));
rt_slice t3325 = rpp_check_line(v_g, t3322, v_message, v_text_);
v_text_ = t3325;
}
} else if (t3083.tag == rppv_Kind__Ensures) {
{
rpps_Ctx t3331 = v_g.f_c;
uint64_t t3333 = rpp_function_of(t3331, v_i);
uint64_t v_function = t3333;
(void)v_function;
rpps_Ctx t3336 = v_g.f_c;
rt_slice t3338 = rpp_node_text(t3336, v_function);
rt_slice t3339 = {s3339, 28, 0};
rt_slice t3340 = rpp_join(t3338, t3339);
rt_slice v_message = t3340;
(void)v_message;
rpps_Ctx t3344 = v_g.f_c;
uint64_t t3347 = rpp_kid(t3344, v_i, UINT64_C(0));
rt_slice t3350 = rpp_check_line(v_g, t3347, v_message, v_text_);
v_text_ = t3350;
}
} else if (t3083.tag == rppv_Kind__Invariant) {
{
rpps_Ctx t3357 = v_g.f_c;
uint64_t t3360 = rpp_kid(t3357, v_i, UINT64_C(0));
rt_slice t3361 = {s3361, 21, 0};
rt_slice t3363 = rpp_check_line(v_g, t3360, t3361, v_text_);
v_text_ = t3363;
}
} else if (t3083.tag == rppv_Kind__Decreases) {
{
rpps_Ctx t3369 = v_g.f_c;
uint64_t t3371 = rpp_parent_of(t3369, v_i);
uint64_t v_p = t3371;
(void)v_p;
rpps_Ctx t3374 = v_g.f_c;
rpps_Kind t3376 = rpp_kind_at(t3374, v_p);
if (t3376.tag == rppv_Kind__While) {
{
rt_slice t3382 = rpp_emit_measure(v_g, v_i, v_p, v_text_);
v_text_ = t3382;
}
} else {
{
}
}
}
} else {
{
}
}
t3395 = v_text_;
}
v_more = t3395;
return v_more;
}
uint64_t rpp_last_kid(rpps_Ctx v_c, uint64_t v_i) {
uint64_t v_out;
(void)v_out;
uint64_t t3425;
{
rt_slice t3407 = rpp_kids(v_c, v_i);
rt_slice v_parts = t3407;
(void)v_parts;
uint64_t t3424;
uint64_t t3410 = v_parts.len;
bool t3412 = (t3410 > UINT64_C(0));
if (t3412) {
uint64_t t3419;
{
uint64_t t3415 = v_parts.len;
uint64_t t3417 = rt_sub(t3415, UINT64_C(1), 814);
uint64_t at3418 = rt_index(v_parts, t3417, 814);
uint64_t t3418 = ((const uint64_t *)v_parts.data)[at3418];
t3419 = t3418;
}
t3424 = t3419;
} else {
uint64_t t3423;
{
rt_slice t3421 = v_c.f_nodes;
uint64_t t3422 = t3421.len;
t3423 = t3422;
}
t3424 = t3423;
}
t3425 = t3424;
}
v_out = t3425;
return v_out;
}
rt_slice rpp_emit_measure(rpps_Gen v_g, uint64_t v_i, uint64_t v_loop_, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t3509;
{
rpps_Ctx t3441 = v_g.f_c;
uint64_t t3444 = rpp_kid(t3441, v_i, UINT64_C(0));
rt_slice t3446 = rpp_value_of(v_g, t3444, true);
rt_slice v_value = t3446;
(void)v_value;
rt_slice t3448 = {s3448, 3, 0};
rt_slice t3450 = rpp_tag(t3448, v_i);
rt_slice v_now = t3450;
(void)v_now;
rt_slice t3452 = {s3452, 3, 0};
rt_slice t3454 = rpp_tag(t3452, v_loop_);
rt_slice v_was = t3454;
(void)v_was;
rt_slice t3457 = {s3457, 7, 0};
rt_slice t3459 = {s3459, 3, 0};
rt_slice t3461 = {s3461, 1, 0};
rt_slice t3462 = rpp_cat3(t3459, v_value, t3461);
rt_slice t3463 = rpp_cat3(t3457, v_now, t3462);
rt_slice t3464 = rpp_line(v_out, t3463);
rt_slice v_text_ = t3464;
(void)v_text_;
rt_slice t3466 = {s3466, 4, 0};
rt_slice t3467 = {s3467, 5, 0};
rt_slice t3469 = rpp_tag(t3467, v_loop_);
rt_slice t3470 = {s3470, 11, 0};
rt_slice t3471 = rpp_cat3(t3466, t3469, t3470);
rt_slice v_test = t3471;
(void)v_test;
rt_slice t3474 = {s3474, 9, 0};
rt_slice t3476 = rpp_cat3(v_was, t3474, v_now);
rt_slice t3477 = {s3477, 3, 0};
rt_slice t3479 = rpp_cat3(t3476, t3477, v_was);
rt_slice v_less = t3479;
(void)v_less;
rt_slice t3481 = {s3481, 11, 0};
rt_slice t3484 = rpp_line_number(v_g, v_loop_);
rt_slice t3485 = {s3485, 2, 0};
rt_slice t3486 = rpp_cat3(t3481, t3484, t3485);
rt_slice v_fail = t3486;
(void)v_fail;
rt_slice t3489 = {s3489, 29, 0};
rt_slice t3490 = rpp_quoted(t3489);
rt_slice t3491 = {s3491, 2, 0};
rt_slice t3492 = rpp_cat3(v_fail, t3490, t3491);
rt_slice v_message = t3492;
(void)v_message;
rt_slice t3498 = rpp_cat3(v_test, v_less, v_message);
rt_slice t3499 = rpp_line(v_text_, t3498);
v_text_ = t3499;
rt_slice t3503 = {s3503, 3, 0};
rt_slice t3505 = {s3505, 1, 0};
rt_slice t3506 = rpp_join(v_now, t3505);
rt_slice t3507 = rpp_cat3(v_was, t3503, t3506);
rt_slice t3508 = rpp_line(v_text_, t3507);
t3509 = t3508;
}
v_more = t3509;
return v_more;
}
rt_slice rpp_close_self(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t3635;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t3526 = v_g.f_c;
rpps_Kind t3528 = rpp_kind_at(t3526, v_i);
if (t3528.tag == rppv_Kind__ValueBlock) {
{
rpps_Ctx t3532 = v_g.f_c;
uint64_t t3534 = rpp_last_kid(t3532, v_i);
rt_slice t3536 = rpp_value_of(v_g, t3534, v_spec);
rt_slice v_value = t3536;
(void)v_value;
rt_slice t3540 = rpp_temp(v_i);
rt_slice t3541 = {s3541, 3, 0};
rt_slice t3543 = {s3543, 1, 0};
rt_slice t3544 = rpp_join(v_value, t3543);
rt_slice t3545 = rpp_cat3(t3540, t3541, t3544);
rt_slice t3546 = rpp_line(v_text_, t3545);
v_text_ = t3546;
rt_slice t3549 = {s3549, 1, 0};
rt_slice t3550 = rpp_line(v_text_, t3549);
v_text_ = t3550;
}
} else if (t3528.tag == rppv_Kind__Block) {
{
rt_slice t3556 = {s3556, 1, 0};
rt_slice t3557 = rpp_line(v_text_, t3556);
v_text_ = t3557;
}
} else if (t3528.tag == rppv_Kind__While) {
{
rt_slice t3563 = {s3563, 1, 0};
rt_slice t3564 = rpp_line(v_text_, t3563);
v_text_ = t3564;
}
} else if (t3528.tag == rppv_Kind__Ensures) {
{
rt_slice t3570 = {s3570, 5, 0};
rt_slice t3571 = {s3571, 3, 0};
rt_slice t3573 = rpp_tag(t3571, v_i);
rt_slice t3574 = {s3574, 1, 0};
rt_slice t3575 = rpp_cat3(t3570, t3573, t3574);
rt_slice t3576 = rpp_line(v_text_, t3575);
v_text_ = t3576;
rt_slice t3579 = {s3579, 1, 0};
rt_slice t3580 = rpp_line(v_text_, t3579);
v_text_ = t3580;
rt_slice t3583 = {s3583, 4, 0};
rt_slice t3585 = rpp_tag(t3583, v_i);
rt_slice t3586 = {s3586, 1, 0};
rt_slice t3587 = {s3587, 2, 0};
rt_slice t3588 = rpp_cat3(t3585, t3586, t3587);
rt_slice t3589 = rpp_line(v_text_, t3588);
v_text_ = t3589;
}
} else if (t3528.tag == rppv_Kind__Decreases) {
{
rpps_Ctx t3595 = v_g.f_c;
rpps_Ctx t3597 = v_g.f_c;
uint64_t t3599 = rpp_parent_of(t3597, v_i);
rpps_Kind t3600 = rpp_kind_at(t3595, t3599);
if (t3600.tag == rppv_Kind__While) {
{
}
} else {
{
rt_slice t3605 = {s3605, 1, 0};
rt_slice t3606 = rpp_line(v_text_, t3605);
v_text_ = t3606;
}
}
}
} else if (t3528.tag == rppv_Kind__Function) {
{
rt_slice t3618 = rpp_close_function(v_g, v_i, false, v_text_);
v_text_ = t3618;
}
} else if (t3528.tag == rppv_Kind__Extern) {
{
rt_slice t3627 = rpp_close_function(v_g, v_i, true, v_text_);
v_text_ = t3627;
}
} else {
{
}
}
t3635 = v_text_;
}
v_more = t3635;
return v_more;
}
rt_slice rpp_close_function(rpps_Gen v_g, uint64_t v_i, bool v_external, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t3775;
{
rpps_Ctx t3650 = v_g.f_c;
uint64_t t3653 = rpp_part_of(t3650, v_i, true);
uint64_t v_result = t3653;
(void)v_result;
rt_slice t3655 = {s3655, 2, 0};
rpps_Ctx t3657 = v_g.f_c;
rt_slice t3659 = rpp_node_text(t3657, v_result);
rt_slice t3660 = rpp_join(t3655, t3659);
rt_slice v_name = t3660;
(void)v_name;
rt_slice v_text_ = v_out;
(void)v_text_;
if (v_external) {
{
rpps_Ctx t3666 = v_g.f_c;
rt_slice t3668 = rpp_node_text(t3666, v_i);
rt_slice t3669 = {s3669, 1, 0};
rt_slice t3672 = rpp_argument_names(v_g, v_i);
rt_slice t3673 = {s3673, 1, 0};
rt_slice t3674 = rpp_join(t3672, t3673);
rt_slice t3675 = rpp_cat3(t3668, t3669, t3674);
rt_slice v_call = t3675;
(void)v_call;
rt_slice t3679 = {s3679, 3, 0};
rt_slice t3681 = {s3681, 1, 0};
rt_slice t3682 = rpp_join(v_call, t3681);
rt_slice t3683 = rpp_cat3(v_name, t3679, t3682);
rt_slice t3684 = rpp_line(v_text_, t3683);
v_text_ = t3684;
}
} else {
{
rpps_Ctx t3689 = v_g.f_c;
uint64_t t3691 = rpp_last_kid(t3689, v_i);
rt_slice t3693 = rpp_value_of(v_g, t3691, false);
rt_slice v_value = t3693;
(void)v_value;
rt_slice t3697 = {s3697, 3, 0};
rt_slice t3699 = {s3699, 1, 0};
rt_slice t3700 = rpp_join(v_value, t3699);
rt_slice t3701 = rpp_cat3(v_name, t3697, t3700);
rt_slice t3702 = rpp_line(v_text_, t3701);
v_text_ = t3702;
}
}
rpps_Ctx t3707 = v_g.f_c;
rt_slice t3709 = rpp_kids(t3707, v_i);
rt_slice v_parts = t3709;
(void)v_parts;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran3764 = false;
rt_num was3764 = 0;
(void)ran3764;
(void)was3764;
int phase3764 = 0;
(void)phase3764;
for (;;) {
goto skip3716;
cond3764: {
uint64_t t3715 = v_parts.len;
bool t3716 = (v_k < t3715);
if (!(t3716)) break;
goto body3764;
}
skip3716: ;
goto skip3721;
go3721: {
rt_num t3719 = (rt_num)v_parts.len;
bool t3720 = (((rt_num)v_k) <= t3719);
if (!(t3720)) rt_fail(880, "loop invariant failed");
goto aft3721;
}
skip3721: ;
goto skip3726;
go3726: {
rt_num t3723 = (rt_num)v_parts.len;
rt_num t3725 = rt_csub(t3723, ((rt_num)v_k), 881);
rt_num now3726 = t3725;
if (phase3764 == 1 && !(was3764 >= 0 && now3726 < was3764)) rt_fail(879, "loop measure did not decrease");
was3764 = now3726;
if (phase3764 == 1) goto one3764;
goto two3764;
}
skip3726: ;
goto go3721;
aft3721: ;
if (ran3764) { phase3764 = 1; goto go3726; } one3764: ;
goto cond3764;
body3764: ;
phase3764 = 2; goto go3726; two3764: ;
ran3764 = true;
{
uint64_t at3729 = rt_index(v_parts, v_k, 883);
uint64_t t3729 = ((const uint64_t *)v_parts.data)[at3729];
uint64_t v_part = t3729;
(void)v_part;
rpps_Ctx t3732 = v_g.f_c;
rpps_Kind t3734 = rpp_kind_at(t3732, v_part);
if (t3734.tag == rppv_Kind__Ensures) {
{
rt_slice t3737 = {s3737, 5, 0};
rt_slice t3738 = {s3738, 2, 0};
rt_slice t3740 = rpp_tag(t3738, v_part);
rt_slice t3741 = {s3741, 1, 0};
rt_slice t3742 = rpp_cat3(t3737, t3740, t3741);
rt_slice t3743 = rpp_line(v_text_, t3742);
v_text_ = t3743;
rt_slice t3746 = {s3746, 3, 0};
rt_slice t3748 = rpp_tag(t3746, v_part);
rt_slice t3749 = {s3749, 1, 0};
rt_slice t3750 = {s3750, 2, 0};
rt_slice t3751 = rpp_cat3(t3748, t3749, t3750);
rt_slice t3752 = rpp_line(v_text_, t3751);
v_text_ = t3752;
}
} else {
{
}
}
uint64_t t3761 = rt_add(v_k, UINT64_C(1), 891);
v_k = t3761;
}
}
rt_slice t3766 = {s3766, 7, 0};
rt_slice t3768 = {s3768, 1, 0};
rt_slice t3769 = rpp_cat3(t3766, v_name, t3768);
rt_slice t3770 = rpp_line(v_text_, t3769);
v_text_ = t3770;
rt_slice t3773 = {s3773, 1, 0};
rt_slice t3774 = rpp_line(v_text_, t3773);
t3775 = t3774;
}
v_more = t3775;
return v_more;
}
rt_slice rpp_close_child(rpps_Gen v_g, uint64_t v_i, uint64_t v_p, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t4066;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t3794 = v_g.f_c;
uint64_t t3796 = rpp_position(t3794, v_i);
uint64_t v_n = t3796;
(void)v_n;
rpps_Ctx t3799 = v_g.f_c;
rt_slice t3801 = rpp_kids(t3799, v_p);
rt_slice v_parts = t3801;
(void)v_parts;
uint64_t t3804 = v_parts.len;
bool t3806 = (t3804 > UINT64_C(0));
bool t3813 = t3806;
if (t3813) {
uint64_t t3809 = v_parts.len;
uint64_t t3811 = rt_sub(t3809, UINT64_C(1), 903);
bool t3812 = (v_n == t3811);
t3813 = t3812;
}
bool v_last = t3813;
(void)v_last;
rpps_Ctx t3816 = v_g.f_c;
rpps_Kind t3818 = rpp_kind_at(t3816, v_p);
if (t3818.tag == rppv_Kind__If) {
{
bool t3822 = (v_n > UINT64_C(0));
if (t3822) {
{
rt_slice t3826 = rpp_value_of(v_g, v_i, v_spec);
rt_slice v_value = t3826;
(void)v_value;
rt_slice t3830 = rpp_temp(v_p);
rt_slice t3831 = {s3831, 3, 0};
rt_slice t3833 = {s3833, 1, 0};
rt_slice t3834 = rpp_join(v_value, t3833);
rt_slice t3835 = rpp_cat3(t3830, t3831, t3834);
rt_slice t3836 = rpp_line(v_text_, t3835);
v_text_ = t3836;
}
}
bool t3842 = (v_n > UINT64_C(0));
bool t3844 = t3842;
if (t3844) {
t3844 = v_last;
}
if (t3844) {
{
rt_slice t3846 = {s3846, 1, 0};
rt_slice t3847 = rpp_line(v_text_, t3846);
v_text_ = t3847;
}
}
}
} else if (t3818.tag == rppv_Kind__When) {
{
bool t3856 = (v_n > UINT64_C(0));
bool t3858 = t3856;
if (t3858) {
t3858 = v_last;
}
if (t3858) {
{
rt_slice t3860 = {s3860, 1, 0};
rt_slice t3861 = rpp_line(v_text_, t3860);
v_text_ = t3861;
}
}
}
} else if (t3818.tag == rppv_Kind__Binary) {
{
rpps_Ctx t3869 = v_g.f_c;
rt_slice t3871 = rpp_node_text(t3869, v_p);
rt_slice v_op = t3871;
(void)v_op;
bool t3875 = (v_n == UINT64_C(1));
bool t3883 = t3875;
if (t3883) {
rt_slice t3877 = {s3877, 2, 0};
bool t3878 = rpp_equal(v_op, t3877);
bool t3882 = t3878;
if (!t3882) {
rt_slice t3880 = {s3880, 2, 0};
bool t3881 = rpp_equal(v_op, t3880);
t3882 = t3881;
}
t3883 = t3882;
}
if (t3883) {
{
rt_slice t3887 = rpp_value_of(v_g, v_i, v_spec);
rt_slice v_value = t3887;
(void)v_value;
rt_slice t3891 = rpp_temp(v_p);
rt_slice t3892 = {s3892, 3, 0};
rt_slice t3894 = {s3894, 1, 0};
rt_slice t3895 = rpp_join(v_value, t3894);
rt_slice t3896 = rpp_cat3(t3891, t3892, t3895);
rt_slice t3897 = rpp_line(v_text_, t3896);
v_text_ = t3897;
rt_slice t3900 = {s3900, 1, 0};
rt_slice t3901 = rpp_line(v_text_, t3900);
v_text_ = t3901;
}
}
}
} else if (t3818.tag == rppv_Kind__Match) {
{
bool t3910 = (v_n > UINT64_C(0));
if (t3910) {
{
rpps_Ctx t3913 = v_g.f_c;
uint64_t t3915 = rpp_last_kid(t3913, v_i);
rt_slice t3917 = rpp_value_of(v_g, t3915, v_spec);
rt_slice v_value = t3917;
(void)v_value;
rt_slice t3921 = rpp_temp(v_p);
rt_slice t3922 = {s3922, 3, 0};
rt_slice t3924 = {s3924, 1, 0};
rt_slice t3925 = rpp_join(v_value, t3924);
rt_slice t3926 = rpp_cat3(t3921, t3922, t3925);
rt_slice t3927 = rpp_line(v_text_, t3926);
v_text_ = t3927;
}
}
bool t3933 = (v_n > UINT64_C(0));
bool t3935 = t3933;
if (t3935) {
t3935 = v_last;
}
if (t3935) {
{
rt_slice t3937 = {s3937, 1, 0};
rt_slice t3938 = rpp_line(v_text_, t3937);
v_text_ = t3938;
}
}
}
} else if (t3818.tag == rppv_Kind__Cases) {
{
bool t3947 = (v_n > UINT64_C(0));
bool t3949 = t3947;
if (t3949) {
t3949 = v_last;
}
if (t3949) {
{
rt_slice t3951 = {s3951, 1, 0};
rt_slice t3952 = rpp_line(v_text_, t3951);
v_text_ = t3952;
}
}
}
} else if (t3818.tag == rppv_Kind__While) {
{
bool t3961 = (v_n == UINT64_C(0));
if (t3961) {
{
rt_slice t3962 = {s3962, 6, 0};
rt_slice t3966 = rpp_value_of(v_g, v_i, v_spec);
rt_slice t3967 = {s3967, 9, 0};
rt_slice t3968 = rpp_cat3(t3962, t3966, t3967);
rt_slice v_test = t3968;
(void)v_test;
rt_slice t3972 = rpp_line(v_text_, v_test);
v_text_ = t3972;
rt_slice t3975 = {s3975, 5, 0};
rt_slice t3976 = {s3976, 4, 0};
rt_slice t3978 = rpp_tag(t3976, v_p);
rt_slice t3979 = {s3979, 1, 0};
rt_slice t3980 = rpp_cat3(t3975, t3978, t3979);
rt_slice t3981 = rpp_line(v_text_, t3980);
v_text_ = t3981;
rt_slice t3984 = {s3984, 1, 0};
rt_slice t3985 = rpp_line(v_text_, t3984);
v_text_ = t3985;
rt_slice t3988 = {s3988, 4, 0};
rt_slice t3990 = rpp_tag(t3988, v_i);
rt_slice t3991 = {s3991, 1, 0};
rt_slice t3992 = {s3992, 2, 0};
rt_slice t3993 = rpp_cat3(t3990, t3991, t3992);
rt_slice t3994 = rpp_line(v_text_, t3993);
v_text_ = t3994;
}
} else {
{
bool t3998 = !(v_last);
if (t3998) {
{
rpps_Ctx t4000 = v_g.f_c;
rpps_Kind t4002 = rpp_kind_at(t4000, v_i);
if (t4002.tag == rppv_Kind__Decreases) {
{
rt_slice t4004 = {s4004, 4, 0};
rt_slice t4005 = {s4005, 5, 0};
rt_slice t4007 = rpp_tag(t4005, v_p);
rt_slice t4008 = {s4008, 12, 0};
rt_slice t4009 = rpp_cat3(t4004, t4007, t4008);
rt_slice v_one = t4009;
(void)v_one;
rt_slice t4013 = {s4013, 3, 0};
rt_slice t4015 = rpp_tag(t4013, v_p);
rt_slice t4016 = {s4016, 1, 0};
rt_slice t4017 = rpp_cat3(v_one, t4015, t4016);
rt_slice t4018 = rpp_line(v_text_, t4017);
v_text_ = t4018;
rt_slice t4021 = {s4021, 5, 0};
rt_slice t4022 = {s4022, 3, 0};
rt_slice t4024 = rpp_tag(t4022, v_p);
rt_slice t4025 = {s4025, 1, 0};
rt_slice t4026 = rpp_cat3(t4021, t4024, t4025);
rt_slice t4027 = rpp_line(v_text_, t4026);
v_text_ = t4027;
}
} else {
{
rt_slice t4032 = {s4032, 5, 0};
rt_slice t4033 = {s4033, 3, 0};
rt_slice t4035 = rpp_tag(t4033, v_i);
rt_slice t4036 = {s4036, 1, 0};
rt_slice t4037 = rpp_cat3(t4032, t4035, t4036);
rt_slice t4038 = rpp_line(v_text_, t4037);
v_text_ = t4038;
}
}
rt_slice t4044 = {s4044, 1, 0};
rt_slice t4045 = rpp_line(v_text_, t4044);
v_text_ = t4045;
rt_slice t4048 = {s4048, 4, 0};
rt_slice t4050 = rpp_tag(t4048, v_i);
rt_slice t4051 = {s4051, 1, 0};
rt_slice t4052 = {s4052, 2, 0};
rt_slice t4053 = rpp_cat3(t4050, t4051, t4052);
rt_slice t4054 = rpp_line(v_text_, t4053);
v_text_ = t4054;
}
}
}
}
}
} else {
{
}
}
t4066 = v_text_;
}
v_more = t4066;
return v_more;
}
bool rpp_is_clause(rpps_Kind v_kind) {
bool v_yes;
(void)v_yes;
bool t4075;
{
bool t4074 = rpp_is_contract(v_kind);
t4075 = t4074;
}
v_yes = t4075;
return v_yes;
}
bool rpp_is_arm_name(rpps_Ctx v_c, uint64_t v_i) {
bool v_yes;
(void)v_yes;
bool t4097;
{
bool t4094;
rpps_Kind t4086 = rpp_kind_at(v_c, v_i);
if (t4086.tag == rppv_Kind__Name) {
bool t4089;
{
t4089 = true;
}
t4094 = t4089;
} else {
bool t4092;
{
t4092 = false;
}
t4094 = t4092;
}
bool v_name = t4094;
(void)v_name;
t4097 = v_name;
}
v_yes = t4097;
return v_yes;
}
rt_slice rpp_write_node(rpps_Gen v_g, uint64_t v_i, bool v_spec, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t4248;
{
rt_slice t4112 = {0, 0, 0};
rt_slice v_starting = t4112;
(void)v_starting;
uint64_t v_p = v_i;
(void)v_p;
rpps_Ctx t4117 = v_g.f_c;
rt_slice t4118 = t4117.f_nodes;
uint64_t t4119 = t4118.len;
uint64_t v_steps = t4119;
(void)v_steps;
bool ran4163 = false;
rt_num was4163 = 0;
(void)ran4163;
(void)was4163;
int phase4163 = 0;
(void)phase4163;
for (;;) {
goto skip4137;
cond4163: {
rpps_Ctx t4123 = v_g.f_c;
rt_slice t4124 = t4123.f_nodes;
uint64_t t4125 = t4124.len;
bool t4126 = (v_p < t4125);
bool t4133 = t4126;
if (t4133) {
rpps_Ctx t4129 = v_g.f_c;
rt_slice t4130 = t4129.f_first;
uint64_t t4131 = t4130.len;
bool t4132 = (v_p < t4131);
t4133 = t4132;
}
bool t4137 = t4133;
if (t4137) {
bool t4136 = (v_steps > UINT64_C(0));
t4137 = t4136;
}
if (!(t4137)) break;
goto body4163;
}
skip4137: ;
goto skip4139;
go4139: {
rt_num now4139 = ((rt_num)v_steps);
if (phase4163 == 1 && !(was4163 >= 0 && now4139 < was4163)) rt_fail(981, "loop measure did not decrease");
was4163 = now4139;
if (phase4163 == 1) goto one4163;
goto two4163;
}
skip4139: ;
if (ran4163) { phase4163 = 1; goto go4139; } one4163: ;
goto cond4163;
body4163: ;
phase4163 = 2; goto go4139; two4163: ;
ran4163 = true;
{
rpps_Ctx t4141 = v_g.f_c;
rt_slice t4142 = t4141.f_first;
uint64_t at4144 = rt_index(t4142, v_p, 984);
uint64_t t4144 = ((const uint64_t *)t4142.data)[at4144];
bool t4146 = (t4144 == v_i);
if (t4146) {
{
uint64_t item4149 = v_p;
rt_slice t4149 = rt_push(v_starting, &item4149, sizeof item4149);
v_starting = t4149;
}
}
rpps_Ctx t4154 = v_g.f_c;
uint64_t t4156 = rpp_parent_of(t4154, v_p);
v_p = t4156;
uint64_t t4160 = rt_sub(v_steps, UINT64_C(1), 986);
v_steps = t4160;
}
}
rt_slice v_text_ = v_out;
(void)v_text_;
uint64_t t4167 = v_starting.len;
uint64_t v_k = t4167;
(void)v_k;
bool ran4214 = false;
rt_num was4214 = 0;
(void)ran4214;
(void)was4214;
int phase4214 = 0;
(void)phase4214;
for (;;) {
goto skip4171;
cond4214: {
bool t4171 = (v_k > UINT64_C(0));
if (!(t4171)) break;
goto body4214;
}
skip4171: ;
goto skip4176;
go4176: {
rt_num t4174 = (rt_num)v_starting.len;
bool t4175 = (((rt_num)v_k) <= t4174);
if (!(t4175)) rt_fail(991, "loop invariant failed");
goto aft4176;
}
skip4176: ;
goto skip4178;
go4178: {
rt_num now4178 = ((rt_num)v_k);
if (phase4214 == 1 && !(was4214 >= 0 && now4178 < was4214)) rt_fail(990, "loop measure did not decrease");
was4214 = now4178;
if (phase4214 == 1) goto one4214;
goto two4214;
}
skip4178: ;
goto go4176;
aft4176: ;
if (ran4214) { phase4214 = 1; goto go4178; } one4214: ;
goto cond4214;
body4214: ;
phase4214 = 2; goto go4178; two4214: ;
ran4214 = true;
{
uint64_t t4181 = rt_sub(v_k, UINT64_C(1), 994);
v_k = t4181;
uint64_t at4185 = rt_index(v_starting, v_k, 995);
uint64_t t4185 = ((const uint64_t *)v_starting.data)[at4185];
uint64_t v_node_ = t4185;
(void)v_node_;
rpps_Ctx t4188 = v_g.f_c;
uint64_t t4190 = rpp_parent_of(t4188, v_node_);
uint64_t v_parent = t4190;
(void)v_parent;
rpps_Ctx t4194 = v_g.f_c;
rt_slice t4195 = t4194.f_nodes;
uint64_t t4196 = t4195.len;
bool t4197 = (v_parent < t4196);
if (t4197) {
{
rt_slice t4203 = rpp_open_child(v_g, v_node_, v_parent, v_spec, v_text_);
v_text_ = t4203;
}
}
rt_slice t4211 = rpp_open_self(v_g, v_node_, v_spec, v_text_);
v_text_ = t4211;
}
}
rt_slice t4219 = rpp_emit_node(v_g, v_i, v_spec, v_text_);
v_text_ = t4219;
rt_slice t4225 = rpp_close_self(v_g, v_i, v_spec, v_text_);
v_text_ = t4225;
rpps_Ctx t4228 = v_g.f_c;
uint64_t t4230 = rpp_parent_of(t4228, v_i);
uint64_t v_parent = t4230;
(void)v_parent;
rpps_Ctx t4234 = v_g.f_c;
rt_slice t4235 = t4234.f_nodes;
uint64_t t4236 = t4235.len;
bool t4237 = (v_parent < t4236);
if (t4237) {
{
rt_slice t4243 = rpp_close_child(v_g, v_i, v_parent, v_spec, v_text_);
v_text_ = t4243;
}
}
t4248 = v_text_;
}
v_more = t4248;
return v_more;
}
bool rpp_in_contract(rpps_Ctx v_c, uint64_t v_i) {
bool v_yes;
(void)v_yes;
bool t4297;
{
uint64_t v_p = v_i;
(void)v_p;
rt_slice t4260 = v_c.f_nodes;
uint64_t t4261 = t4260.len;
uint64_t v_steps = t4261;
(void)v_steps;
bool v_found = false;
(void)v_found;
bool ran4295 = false;
rt_num was4295 = 0;
(void)ran4295;
(void)was4295;
int phase4295 = 0;
(void)phase4295;
for (;;) {
goto skip4273;
cond4295: {
rt_slice t4267 = v_c.f_nodes;
uint64_t t4268 = t4267.len;
bool t4269 = (v_p < t4268);
bool t4273 = t4269;
if (t4273) {
bool t4272 = (v_steps > UINT64_C(0));
t4273 = t4272;
}
if (!(t4273)) break;
goto body4295;
}
skip4273: ;
goto skip4275;
go4275: {
rt_num now4275 = ((rt_num)v_steps);
if (phase4295 == 1 && !(was4295 >= 0 && now4275 < was4295)) rt_fail(1018, "loop measure did not decrease");
was4295 = now4275;
if (phase4295 == 1) goto one4295;
goto two4295;
}
skip4275: ;
if (ran4295) { phase4295 = 1; goto go4275; } one4295: ;
goto cond4295;
body4295: ;
phase4295 = 2; goto go4275; two4295: ;
ran4295 = true;
{
rt_slice t4277 = v_c.f_nodes;
uint64_t at4279 = rt_index(t4277, v_p, 1021);
rpps_Node t4279 = ((const rpps_Node *)t4277.data)[at4279];
rpps_Kind t4280 = t4279.f_kind;
bool t4281 = rpp_is_clause(t4280);
if (t4281) {
{
v_found = true;
}
}
uint64_t t4288 = rpp_parent_of(v_c, v_p);
v_p = t4288;
uint64_t t4292 = rt_sub(v_steps, UINT64_C(1), 1023);
v_steps = t4292;
}
}
t4297 = v_found;
}
v_yes = t4297;
return v_yes;
}
bool rpp_skipped(rpps_Gen v_g, uint64_t v_i, uint64_t v_root_end) {
bool v_yes;
(void)v_yes;
bool t4334;
{
rpps_Ctx t4310 = v_g.f_c;
uint64_t t4312 = rpp_function_of(t4310, v_i);
uint64_t v_function = t4312;
(void)v_function;
rpps_Ctx t4316 = v_g.f_c;
rt_slice t4317 = t4316.f_nodes;
uint64_t t4318 = t4317.len;
bool t4319 = (v_function < t4318);
bool t4326 = t4319;
if (t4326) {
rpps_Ctx t4321 = v_g.f_c;
uint64_t t4323 = rpp_where_is(t4321, v_function);
bool t4325 = (t4323 >= v_root_end);
t4326 = t4325;
}
bool t4333 = t4326;
if (t4333) {
rpps_Ctx t4328 = v_g.f_c;
rt_slice t4330 = rpp_node_text(t4328, v_function);
rt_slice t4331 = {s4331, 4, 0};
bool t4332 = rpp_equal(t4330, t4331);
t4333 = t4332;
}
t4334 = t4333;
}
v_yes = t4334;
return v_yes;
}
bool rpp_done_already(rt_slice v_done, uint64_t v_k) {
bool v_yes;
(void)v_yes;
bool t4346;
{
bool t4345 = rpp_contains(v_done, v_k);
t4346 = t4345;
}
v_yes = t4346;
return v_yes;
}
rt_slice rpp_write_type(rpps_Ctx v_c, rpps_TypeDecl v_decl, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t4478;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rt_slice t4361 = {0, 0, 0};
rt_slice v_fields = t4361;
(void)v_fields;
rt_slice t4364 = {0, 0, 0};
rt_slice v_tags = t4364;
(void)v_tags;
uint64_t v_m = UINT64_C(0);
(void)v_m;
bool ran4437 = false;
rt_num was4437 = 0;
(void)ran4437;
(void)was4437;
int phase4437 = 0;
(void)phase4437;
for (;;) {
goto skip4372;
cond4437: {
rt_slice t4370 = v_decl.f_members;
uint64_t t4371 = t4370.len;
bool t4372 = (v_m < t4371);
if (!(t4372)) break;
goto body4437;
}
skip4372: ;
goto skip4378;
go4378: {
rt_slice t4375 = v_decl.f_members;
rt_num t4376 = (rt_num)t4375.len;
bool t4377 = (((rt_num)v_m) <= t4376);
if (!(t4377)) rt_fail(1053, "loop invariant failed");
goto aft4378;
}
skip4378: ;
goto skip4384;
go4384: {
rt_slice t4380 = v_decl.f_members;
rt_num t4381 = (rt_num)t4380.len;
rt_num t4383 = rt_csub(t4381, ((rt_num)v_m), 1054);
rt_num now4384 = t4383;
if (phase4437 == 1 && !(was4437 >= 0 && now4384 < was4437)) rt_fail(1052, "loop measure did not decrease");
was4437 = now4384;
if (phase4437 == 1) goto one4437;
goto two4437;
}
skip4384: ;
goto go4378;
aft4378: ;
if (ran4437) { phase4437 = 1; goto go4384; } one4437: ;
goto cond4437;
body4437: ;
phase4437 = 2; goto go4384; two4437: ;
ran4437 = true;
{
rt_slice t4386 = v_decl.f_members;
uint64_t at4388 = rt_index(t4386, v_m, 1056);
rpps_Member t4388 = ((const rpps_Member *)t4386.data)[at4388];
rpps_Member v_member_ = t4388;
(void)v_member_;
rt_slice t4390 = {s4390, 5, 0};
rt_slice t4392 = v_decl.f_name;
rt_slice t4393 = {s4393, 2, 0};
rt_slice t4394 = rpp_cat3(t4390, t4392, t4393);
rt_slice t4396 = v_member_.f_name;
rt_slice t4397 = {s4397, 2, 0};
rt_slice t4398 = rpp_cat3(t4394, t4396, t4397);
rt_slice v_constant_ = t4398;
(void)v_constant_;
rt_slice t4402 = rpp_add(v_tags, v_constant_);
v_tags = t4402;
bool t4405 = v_member_.f_typed;
if (t4405) {
{
rt_slice t4412;
bool t4407 = v_decl.f_variants;
if (t4407) {
rt_slice t4409;
{
rt_slice t4408 = {s4408, 3, 0};
t4409 = t4408;
}
t4412 = t4409;
} else {
rt_slice t4411;
{
rt_slice t4410 = {s4410, 3, 0};
t4411 = t4410;
}
t4412 = t4411;
}
rt_slice v_prefix = t4412;
(void)v_prefix;
rpps_Type t4416 = v_member_.f_kind;
rt_slice t4418 = rpp_ctype(v_c, t4416, false);
rt_slice t4421 = v_member_.f_name;
rt_slice t4422 = rpp_cat3(t4418, v_prefix, t4421);
rt_slice v_field = t4422;
(void)v_field;
rt_slice t4426 = {s4426, 2, 0};
rt_slice t4427 = rpp_join(v_field, t4426);
rt_slice t4428 = rpp_add(v_fields, t4427);
v_fields = t4428;
}
}
uint64_t t4434 = rt_add(v_m, UINT64_C(1), 1064);
v_m = t4434;
}
}
rt_slice v_inside_ = v_fields;
(void)v_inside_;
bool t4441 = v_decl.f_variants;
if (t4441) {
{
rt_slice t4443 = {s4443, 7, 0};
rt_slice t4445 = {s4445, 2, 0};
rt_slice t4446 = rpp_cat3(t4443, v_tags, t4445);
rt_slice t4447 = rpp_line(v_text_, t4446);
v_text_ = t4447;
rt_slice t4449 = {s4449, 14, 0};
v_inside_ = t4449;
uint64_t t4452 = v_fields.len;
bool t4454 = (t4452 > UINT64_C(0));
if (t4454) {
{
rt_slice t4456 = {s4456, 8, 0};
rt_slice t4458 = {s4458, 5, 0};
rt_slice t4459 = rpp_cat3(t4456, v_fields, t4458);
rt_slice t4460 = rpp_add(v_inside_, t4459);
v_inside_ = t4460;
}
}
}
}
rt_slice t4466 = {s4466, 17, 0};
rt_slice t4468 = {s4468, 7, 0};
rt_slice t4469 = rpp_cat3(t4466, v_inside_, t4468);
rt_slice v_head = t4469;
(void)v_head;
rt_slice t4474 = v_decl.f_name;
rt_slice t4475 = {s4475, 1, 0};
rt_slice t4476 = rpp_cat3(v_head, t4474, t4475);
rt_slice t4477 = rpp_line(v_text_, t4476);
t4478 = t4477;
}
v_more = t4478;
return v_more;
}
rt_slice rpp_write_types(rpps_Ctx v_c, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t4628;
{
rt_slice v_text_ = v_out;
(void)v_text_;
rt_slice t4491 = {0, 0, 0};
rt_slice v_done = t4491;
(void)v_done;
uint64_t v_pass = UINT64_C(0);
(void)v_pass;
bool ran4626 = false;
rt_num was4626 = 0;
(void)ran4626;
(void)was4626;
int phase4626 = 0;
(void)phase4626;
for (;;) {
goto skip4499;
cond4626: {
rt_slice t4497 = v_c.f_decls;
uint64_t t4498 = t4497.len;
bool t4499 = (v_pass < t4498);
if (!(t4499)) break;
goto body4626;
}
skip4499: ;
goto skip4505;
go4505: {
rt_slice t4501 = v_c.f_decls;
rt_num t4502 = (rt_num)t4501.len;
rt_num t4504 = rt_csub(t4502, ((rt_num)v_pass), 1086);
rt_num now4505 = t4504;
if (phase4626 == 1 && !(was4626 >= 0 && now4505 < was4626)) rt_fail(1085, "loop measure did not decrease");
was4626 = now4505;
if (phase4626 == 1) goto one4626;
goto two4626;
}
skip4505: ;
if (ran4626) { phase4626 = 1; goto go4505; } one4626: ;
goto cond4626;
body4626: ;
phase4626 = 2; goto go4505; two4626: ;
ran4626 = true;
{
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran4620 = false;
rt_num was4620 = 0;
(void)ran4620;
(void)was4620;
int phase4620 = 0;
(void)phase4620;
for (;;) {
goto skip4512;
cond4620: {
rt_slice t4510 = v_c.f_decls;
uint64_t t4511 = t4510.len;
bool t4512 = (v_k < t4511);
if (!(t4512)) break;
goto body4620;
}
skip4512: ;
goto skip4518;
go4518: {
rt_slice t4515 = v_c.f_decls;
rt_num t4516 = (rt_num)t4515.len;
bool t4517 = (((rt_num)v_k) <= t4516);
if (!(t4517)) rt_fail(1090, "loop invariant failed");
goto aft4518;
}
skip4518: ;
goto skip4524;
go4524: {
rt_slice t4520 = v_c.f_decls;
rt_num t4521 = (rt_num)t4520.len;
rt_num t4523 = rt_csub(t4521, ((rt_num)v_k), 1091);
rt_num now4524 = t4523;
if (phase4620 == 1 && !(was4620 >= 0 && now4524 < was4620)) rt_fail(1089, "loop measure did not decrease");
was4620 = now4524;
if (phase4620 == 1) goto one4620;
goto two4620;
}
skip4524: ;
goto go4518;
aft4518: ;
if (ran4620) { phase4620 = 1; goto go4524; } one4620: ;
goto cond4620;
body4620: ;
phase4620 = 2; goto go4524; two4620: ;
ran4620 = true;
{
rt_slice t4526 = v_c.f_decls;
uint64_t at4528 = rt_index(t4526, v_k, 1093);
rpps_TypeDecl t4528 = ((const rpps_TypeDecl *)t4526.data)[at4528];
rpps_TypeDecl v_decl = t4528;
(void)v_decl;
bool t4532 = rpp_done_already(v_done, v_k);
bool t4533 = !(t4532);
bool v_ready = t4533;
(void)v_ready;
uint64_t v_m = UINT64_C(0);
(void)v_m;
bool ran4602 = false;
rt_num was4602 = 0;
(void)ran4602;
(void)was4602;
int phase4602 = 0;
(void)phase4602;
for (;;) {
goto skip4541;
cond4602: {
rt_slice t4539 = v_decl.f_members;
uint64_t t4540 = t4539.len;
bool t4541 = (v_m < t4540);
if (!(t4541)) break;
goto body4602;
}
skip4541: ;
goto skip4547;
go4547: {
rt_slice t4544 = v_decl.f_members;
rt_num t4545 = (rt_num)t4544.len;
bool t4546 = (((rt_num)v_m) <= t4545);
if (!(t4546)) rt_fail(1097, "loop invariant failed");
goto aft4547;
}
skip4547: ;
goto skip4553;
go4553: {
rt_slice t4549 = v_decl.f_members;
rt_num t4550 = (rt_num)t4549.len;
rt_num t4552 = rt_csub(t4550, ((rt_num)v_m), 1098);
rt_num now4553 = t4552;
if (phase4602 == 1 && !(was4602 >= 0 && now4553 < was4602)) rt_fail(1096, "loop measure did not decrease");
was4602 = now4553;
if (phase4602 == 1) goto one4602;
goto two4602;
}
skip4553: ;
goto go4547;
aft4547: ;
if (ran4602) { phase4602 = 1; goto go4553; } one4602: ;
goto cond4602;
body4602: ;
phase4602 = 2; goto go4553; two4602: ;
ran4602 = true;
{
rt_slice t4555 = v_decl.f_members;
uint64_t at4557 = rt_index(t4555, v_m, 1100);
rpps_Member t4557 = ((const rpps_Member *)t4555.data)[at4557];
rpps_Type t4558 = t4557.f_kind;
rpps_Type v_t = t4558;
(void)v_t;
rt_slice t4561 = v_decl.f_members;
uint64_t at4563 = rt_index(t4561, v_m, 1101);
rpps_Member t4563 = ((const rpps_Member *)t4561.data)[at4563];
bool t4564 = t4563.f_typed;
bool t4569 = t4564;
if (t4569) {
uint64_t t4566 = v_t.f_depth;
bool t4568 = (t4566 == UINT64_C(0));
t4569 = t4568;
}
bool t4574 = t4569;
if (t4574) {
uint64_t t4571 = v_t.f_base;
bool t4573 = (t4571 >= UINT64_C(2));
t4574 = t4573;
}
bool t4583 = t4574;
if (t4583) {
uint64_t t4576 = v_t.f_base;
uint64_t t4578 = rt_sub(t4576, UINT64_C(2), 1101);
rt_slice t4580 = v_c.f_decls;
uint64_t t4581 = t4580.len;
bool t4582 = (t4578 < t4581);
t4583 = t4582;
}
if (t4583) {
{
uint64_t t4586 = v_t.f_base;
uint64_t t4588 = rt_sub(t4586, UINT64_C(2), 1102);
bool t4589 = rpp_done_already(v_done, t4588);
bool t4590 = !(t4589);
if (t4590) {
{
v_ready = false;
}
}
}
}
uint64_t t4599 = rt_add(v_m, UINT64_C(1), 1104);
v_m = t4599;
}
}
if (v_ready) {
{
rt_slice t4607 = rpp_write_type(v_c, v_decl, v_text_);
v_text_ = t4607;
uint64_t item4611 = v_k;
rt_slice t4611 = rt_push(v_done, &item4611, sizeof item4611);
v_done = t4611;
}
}
uint64_t t4617 = rt_add(v_k, UINT64_C(1), 1110);
v_k = t4617;
}
}
uint64_t t4623 = rt_add(v_pass, UINT64_C(1), 1112);
v_pass = t4623;
}
}
t4628 = v_text_;
}
v_more = t4628;
return v_more;
}
rt_slice rpp_write_prototypes(rpps_Gen v_g, uint64_t v_root_end, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t4716;
{
rt_slice v_text_ = v_out;
(void)v_text_;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran4714 = false;
rt_num was4714 = 0;
(void)ran4714;
(void)was4714;
int phase4714 = 0;
(void)phase4714;
for (;;) {
goto skip4649;
cond4714: {
rpps_Ctx t4646 = v_g.f_c;
rt_slice t4647 = t4646.f_nodes;
uint64_t t4648 = t4647.len;
bool t4649 = (v_i < t4648);
if (!(t4649)) break;
goto body4714;
}
skip4649: ;
goto skip4656;
go4656: {
rpps_Ctx t4652 = v_g.f_c;
rt_slice t4653 = t4652.f_nodes;
rt_num t4654 = (rt_num)t4653.len;
bool t4655 = (((rt_num)v_i) <= t4654);
if (!(t4655)) rt_fail(1123, "loop invariant failed");
goto aft4656;
}
skip4656: ;
goto skip4663;
go4663: {
rpps_Ctx t4658 = v_g.f_c;
rt_slice t4659 = t4658.f_nodes;
rt_num t4660 = (rt_num)t4659.len;
rt_num t4662 = rt_csub(t4660, ((rt_num)v_i), 1124);
rt_num now4663 = t4662;
if (phase4714 == 1 && !(was4714 >= 0 && now4663 < was4714)) rt_fail(1122, "loop measure did not decrease");
was4714 = now4663;
if (phase4714 == 1) goto one4714;
goto two4714;
}
skip4663: ;
goto go4656;
aft4656: ;
if (ran4714) { phase4714 = 1; goto go4663; } one4714: ;
goto cond4714;
body4714: ;
phase4714 = 2; goto go4663; two4714: ;
ran4714 = true;
{
rpps_Ctx t4665 = v_g.f_c;
rt_slice t4666 = t4665.f_nodes;
uint64_t at4668 = rt_index(t4666, v_i, 1126);
rpps_Node t4668 = ((const rpps_Node *)t4666.data)[at4668];
rpps_Kind t4669 = t4668.f_kind;
bool t4670 = rpp_is_function(t4669);
bool t4676 = t4670;
if (t4676) {
bool t4674 = rpp_skipped(v_g, v_i, v_root_end);
bool t4675 = !(t4674);
t4676 = t4675;
}
if (t4676) {
{
rpps_Ctx t4678 = v_g.f_c;
rt_slice t4679 = t4678.f_nodes;
uint64_t at4681 = rt_index(t4679, v_i, 1127);
rpps_Node t4681 = ((const rpps_Node *)t4679.data)[at4681];
rpps_Kind t4682 = t4681.f_kind;
if (t4682.tag == rppv_Kind__Extern) {
{
rt_slice t4687 = {s4687, 0, 0};
rt_slice t4688 = rpp_signature_c(v_g, v_i, t4687);
rt_slice t4689 = {s4689, 1, 0};
rt_slice t4690 = rpp_join(t4688, t4689);
rt_slice t4691 = rpp_line(v_text_, t4690);
v_text_ = t4691;
}
} else {
{
}
}
rt_slice t4701 = {s4701, 4, 0};
rt_slice t4702 = rpp_signature_c(v_g, v_i, t4701);
rt_slice t4703 = {s4703, 1, 0};
rt_slice t4704 = rpp_join(t4702, t4703);
rt_slice t4705 = rpp_line(v_text_, t4704);
v_text_ = t4705;
}
}
uint64_t t4711 = rt_add(v_i, UINT64_C(1), 1135);
v_i = t4711;
}
}
t4716 = v_text_;
}
v_more = t4716;
return v_more;
}
rt_slice rpp_show(rpps_Ctx v_c, rt_slice v_code, rpps_Type v_t, uint64_t v_level_, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
bool t4732 = (((rt_num)v_level_) <= ((rt_num)UINT64_C(20)));
if (!(t4732)) rt_fail(1143, "requires failed calling show");
if (0) {
rt_num t4738 = rt_csub(((rt_num)UINT64_C(20)), ((rt_num)v_level_), 1145);
}
rt_slice t5073;
{
rt_slice v_text_ = v_out;
(void)v_text_;
bool t4744 = (v_level_ == UINT64_C(20));
if (t4744) {
{
rt_slice t4746 = {s4746, 32, 0};
rt_slice t4747 = rpp_line(v_text_, t4746);
v_text_ = t4747;
}
} else {
{
uint64_t t4751 = v_t.f_depth;
bool t4753 = (t4751 > UINT64_C(0));
if (t4753) {
{
rt_slice t4754 = {s4754, 1, 0};
rt_slice t4756 = rpp_tag(t4754, v_level_);
rt_slice v_index = t4756;
(void)v_index;
rt_slice t4758 = {s4758, 27, 0};
rt_slice t4760 = {s4760, 6, 0};
rt_slice t4761 = rpp_cat3(t4758, v_index, t4760);
rt_slice v_head = t4761;
(void)v_head;
rt_slice t4764 = {s4764, 3, 0};
rt_slice t4766 = {s4766, 6, 0};
rt_slice t4768 = rpp_cat3(v_code, t4766, v_index);
rt_slice t4769 = rpp_cat3(v_index, t4764, t4768);
rt_slice v_test = t4769;
(void)v_test;
rt_slice t4774 = {s4774, 5, 0};
rt_slice t4775 = rpp_cat3(v_head, v_test, t4774);
rt_slice t4776 = rpp_line(v_text_, t4775);
v_text_ = t4776;
rt_slice t4779 = {s4779, 4, 0};
rt_slice t4781 = {s4781, 31, 0};
rt_slice t4782 = rpp_cat3(t4779, v_index, t4781);
rt_slice t4783 = rpp_line(v_text_, t4782);
v_text_ = t4783;
rpps_Type t4786 = rpp_item_of(v_t);
rpps_Type v_item = t4786;
(void)v_item;
rt_slice t4788 = {s4788, 8, 0};
rt_slice t4792 = rpp_ctype(v_c, v_item, false);
rt_slice t4793 = {s4793, 3, 0};
rt_slice t4794 = rpp_cat3(t4788, t4792, t4793);
rt_slice v_cast = t4794;
(void)v_cast;
rt_slice t4798 = {s4798, 7, 0};
rt_slice t4800 = {s4800, 1, 0};
rt_slice t4801 = rpp_cat3(t4798, v_index, t4800);
rt_slice t4802 = rpp_cat3(v_cast, v_code, t4801);
rt_slice v_read = t4802;
(void)v_read;
uint64_t t4809 = rt_add(v_level_, UINT64_C(1), 1159);
rt_slice t4811 = rpp_show(v_c, v_read, v_item, t4809, v_text_);
v_text_ = t4811;
rt_slice t4814 = {s4814, 14, 0};
rt_slice t4815 = rpp_line(v_text_, t4814);
v_text_ = t4815;
}
} else {
{
uint64_t t4819 = v_t.f_base;
bool t4821 = (t4819 == UINT64_C(0));
if (t4821) {
{
rt_slice t4822 = {s4822, 7, 0};
rt_slice t4823 = {s4823, 4, 0};
rt_slice t4824 = rpp_quoted(t4823);
rt_slice t4825 = {s4825, 22, 0};
rt_slice t4826 = rpp_cat3(t4822, t4824, t4825);
rt_slice v_format = t4826;
(void)v_format;
rt_slice t4831 = {s4831, 2, 0};
rt_slice t4832 = rpp_cat3(v_format, v_code, t4831);
rt_slice t4833 = rpp_line(v_text_, t4832);
v_text_ = t4833;
}
} else {
{
uint64_t t4837 = v_t.f_base;
bool t4839 = (t4837 == UINT64_C(1));
if (t4839) {
{
rt_slice t4840 = {s4840, 4, 0};
rt_slice t4841 = rpp_quoted(t4840);
rt_slice t4842 = {s4842, 3, 0};
rt_slice t4843 = {s4843, 5, 0};
rt_slice t4844 = rpp_quoted(t4843);
rt_slice t4845 = rpp_cat3(t4841, t4842, t4844);
rt_slice v_words = t4845;
(void)v_words;
rt_slice t4848 = {s4848, 6, 0};
rt_slice t4850 = {s4850, 3, 0};
rt_slice t4851 = rpp_cat3(t4848, v_code, t4850);
rt_slice t4853 = {s4853, 10, 0};
rt_slice t4854 = rpp_cat3(t4851, v_words, t4853);
rt_slice t4855 = rpp_line(v_text_, t4854);
v_text_ = t4855;
}
} else {
{
uint64_t t4859 = v_t.f_base;
uint64_t t4861 = rt_sub(t4859, UINT64_C(2), 1167);
rt_slice t4863 = v_c.f_decls;
uint64_t t4864 = t4863.len;
bool t4865 = (t4861 < t4864);
bool t4870 = t4865;
if (t4870) {
uint64_t t4867 = v_t.f_base;
bool t4869 = (t4867 >= UINT64_C(2));
t4870 = t4869;
}
if (t4870) {
{
rt_slice t4872 = v_c.f_decls;
uint64_t t4874 = v_t.f_base;
uint64_t t4876 = rt_sub(t4874, UINT64_C(2), 1168);
uint64_t at4877 = rt_index(t4872, t4876, 1168);
rpps_TypeDecl t4877 = ((const rpps_TypeDecl *)t4872.data)[at4877];
rpps_TypeDecl v_decl = t4877;
(void)v_decl;
bool t4880 = v_decl.f_variants;
bool t4881 = !(t4880);
if (t4881) {
{
rt_slice t4883 = v_decl.f_name;
rt_slice t4884 = {s4884, 3, 0};
rt_slice t4885 = rpp_join(t4883, t4884);
rt_slice t4886 = rpp_quoted(t4885);
rt_slice v_open = t4886;
(void)v_open;
rt_slice t4889 = {s4889, 6, 0};
rt_slice t4891 = {s4891, 10, 0};
rt_slice t4892 = rpp_cat3(t4889, v_open, t4891);
rt_slice t4893 = rpp_line(v_text_, t4892);
v_text_ = t4893;
}
}
uint64_t v_m = UINT64_C(0);
(void)v_m;
bool ran5048 = false;
rt_num was5048 = 0;
(void)ran5048;
(void)was5048;
int phase5048 = 0;
(void)phase5048;
for (;;) {
goto skip4903;
cond5048: {
rt_slice t4901 = v_decl.f_members;
uint64_t t4902 = t4901.len;
bool t4903 = (v_m < t4902);
if (!(t4903)) break;
goto body5048;
}
skip4903: ;
goto skip4909;
go4909: {
rt_slice t4906 = v_decl.f_members;
rt_num t4907 = (rt_num)t4906.len;
bool t4908 = (((rt_num)v_m) <= t4907);
if (!(t4908)) rt_fail(1175, "loop invariant failed");
goto aft4909;
}
skip4909: ;
goto skip4915;
go4915: {
rt_slice t4911 = v_decl.f_members;
rt_num t4912 = (rt_num)t4911.len;
rt_num t4914 = rt_csub(t4912, ((rt_num)v_m), 1176);
rt_num now4915 = t4914;
if (phase5048 == 1 && !(was5048 >= 0 && now4915 < was5048)) rt_fail(1174, "loop measure did not decrease");
was5048 = now4915;
if (phase5048 == 1) goto one5048;
goto two5048;
}
skip4915: ;
goto go4909;
aft4909: ;
if (ran5048) { phase5048 = 1; goto go4915; } one5048: ;
goto cond5048;
body5048: ;
phase5048 = 2; goto go4915; two5048: ;
ran5048 = true;
{
rt_slice t4917 = v_decl.f_members;
uint64_t at4919 = rt_index(t4917, v_m, 1178);
rpps_Member t4919 = ((const rpps_Member *)t4917.data)[at4919];
rpps_Member v_member_ = t4919;
(void)v_member_;
bool t4922 = v_decl.f_variants;
if (t4922) {
{
rt_slice t4923 = {s4923, 5, 0};
rt_slice t4925 = v_decl.f_name;
rt_slice t4926 = {s4926, 2, 0};
rt_slice t4927 = rpp_cat3(t4923, t4925, t4926);
rt_slice t4929 = v_member_.f_name;
rt_slice t4930 = {s4930, 3, 0};
rt_slice t4931 = rpp_cat3(t4927, t4929, t4930);
rt_slice v_constant_ = t4931;
(void)v_constant_;
rt_slice t4940;
bool t4935 = (v_m == UINT64_C(0));
if (t4935) {
rt_slice t4937;
{
rt_slice t4936 = {s4936, 4, 0};
t4937 = t4936;
}
t4940 = t4937;
} else {
rt_slice t4939;
{
rt_slice t4938 = {s4938, 9, 0};
t4939 = t4938;
}
t4940 = t4939;
}
rt_slice v_start = t4940;
(void)v_start;
rt_slice t4945 = {s4945, 8, 0};
rt_slice t4947 = rpp_join(t4945, v_constant_);
rt_slice t4948 = rpp_cat3(v_start, v_code, t4947);
rt_slice t4949 = rpp_line(v_text_, t4948);
v_text_ = t4949;
rt_slice t4952 = v_decl.f_name;
rt_slice t4953 = {s4953, 2, 0};
rt_slice t4955 = v_member_.f_name;
rt_slice t4956 = rpp_cat3(t4952, t4953, t4955);
rt_slice v_label = t4956;
(void)v_label;
bool t4959 = v_member_.f_typed;
if (t4959) {
{
uint64_t item4962 = UINT64_C(40);
rt_slice t4962 = rt_push(v_label, &item4962, sizeof item4962);
v_label = t4962;
}
}
rt_slice t4967 = {s4967, 6, 0};
rt_slice t4969 = rpp_quoted(v_label);
rt_slice t4970 = {s4970, 10, 0};
rt_slice t4971 = rpp_cat3(t4967, t4969, t4970);
rt_slice t4972 = rpp_line(v_text_, t4971);
v_text_ = t4972;
bool t4975 = v_member_.f_typed;
if (t4975) {
{
rt_slice t4977 = {s4977, 5, 0};
rt_slice t4979 = v_member_.f_name;
rt_slice t4980 = rpp_cat3(v_code, t4977, t4979);
rt_slice v_read = t4980;
(void)v_read;
rpps_Type t4985 = v_member_.f_kind;
uint64_t t4988 = rt_add(v_level_, UINT64_C(1), 1188);
rt_slice t4990 = rpp_show(v_c, v_read, t4985, t4988, v_text_);
v_text_ = t4990;
rt_slice t4993 = {s4993, 12, 0};
rt_slice t4994 = rpp_line(v_text_, t4993);
v_text_ = t4994;
}
}
rt_slice t4999 = {s4999, 1, 0};
rt_slice t5000 = rpp_line(v_text_, t4999);
v_text_ = t5000;
}
} else {
{
bool t5005 = (v_m > UINT64_C(0));
if (t5005) {
{
rt_slice t5007 = {s5007, 25, 0};
rt_slice t5008 = rpp_line(v_text_, t5007);
v_text_ = t5008;
}
}
rt_slice t5013 = v_member_.f_name;
rt_slice t5014 = {s5014, 2, 0};
rt_slice t5015 = rpp_join(t5013, t5014);
rt_slice t5016 = rpp_quoted(t5015);
rt_slice v_label = t5016;
(void)v_label;
rt_slice t5019 = {s5019, 6, 0};
rt_slice t5021 = {s5021, 10, 0};
rt_slice t5022 = rpp_cat3(t5019, v_label, t5021);
rt_slice t5023 = rpp_line(v_text_, t5022);
v_text_ = t5023;
rt_slice t5026 = {s5026, 3, 0};
rt_slice t5028 = v_member_.f_name;
rt_slice t5029 = rpp_cat3(v_code, t5026, t5028);
rt_slice v_read = t5029;
(void)v_read;
rpps_Type t5034 = v_member_.f_kind;
uint64_t t5037 = rt_add(v_level_, UINT64_C(1), 1197);
rt_slice t5039 = rpp_show(v_c, v_read, t5034, t5037, v_text_);
v_text_ = t5039;
}
}
uint64_t t5045 = rt_add(v_m, UINT64_C(1), 1199);
v_m = t5045;
}
}
bool t5050 = v_decl.f_variants;
bool t5051 = !(t5050);
if (t5051) {
{
rt_slice t5053 = {s5053, 6, 0};
rt_slice t5054 = {s5054, 2, 0};
rt_slice t5055 = rpp_quoted(t5054);
rt_slice t5056 = {s5056, 10, 0};
rt_slice t5057 = rpp_cat3(t5053, t5055, t5056);
rt_slice t5058 = rpp_line(v_text_, t5057);
v_text_ = t5058;
}
}
}
}
}
}
}
}
}
}
}
}
t5073 = v_text_;
}
v_more = t5073;
return v_more;
}
rt_slice rpp_write_main(rpps_Gen v_g, uint64_t v_root_end, rt_slice v_out) {
rt_slice v_more;
(void)v_more;
rt_slice t5296;
{
rpps_Ctx t5086 = v_g.f_c;
rt_slice t5087 = t5086.f_nodes;
uint64_t t5088 = t5087.len;
uint64_t v_entry = t5088;
(void)v_entry;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran5141 = false;
rt_num was5141 = 0;
(void)ran5141;
(void)was5141;
int phase5141 = 0;
(void)phase5141;
for (;;) {
goto skip5097;
cond5141: {
rpps_Ctx t5094 = v_g.f_c;
rt_slice t5095 = t5094.f_nodes;
uint64_t t5096 = t5095.len;
bool t5097 = (v_i < t5096);
if (!(t5097)) break;
goto body5141;
}
skip5097: ;
goto skip5104;
go5104: {
rpps_Ctx t5100 = v_g.f_c;
rt_slice t5101 = t5100.f_nodes;
rt_num t5102 = (rt_num)t5101.len;
bool t5103 = (((rt_num)v_i) <= t5102);
if (!(t5103)) rt_fail(1215, "loop invariant failed");
goto aft5104;
}
skip5104: ;
goto skip5111;
go5111: {
rpps_Ctx t5106 = v_g.f_c;
rt_slice t5107 = t5106.f_nodes;
rt_num t5108 = (rt_num)t5107.len;
rt_num t5110 = rt_csub(t5108, ((rt_num)v_i), 1216);
rt_num now5111 = t5110;
if (phase5141 == 1 && !(was5141 >= 0 && now5111 < was5141)) rt_fail(1214, "loop measure did not decrease");
was5141 = now5111;
if (phase5141 == 1) goto one5141;
goto two5141;
}
skip5111: ;
goto go5104;
aft5104: ;
if (ran5141) { phase5141 = 1; goto go5111; } one5141: ;
goto cond5141;
body5141: ;
phase5141 = 2; goto go5111; two5141: ;
ran5141 = true;
{
rpps_Ctx t5113 = v_g.f_c;
rt_slice t5114 = t5113.f_nodes;
uint64_t at5116 = rt_index(t5114, v_i, 1218);
rpps_Node t5116 = ((const rpps_Node *)t5114.data)[at5116];
rpps_Kind t5117 = t5116.f_kind;
bool t5118 = rpp_is_function(t5117);
bool t5124 = t5118;
if (t5124) {
bool t5122 = rpp_skipped(v_g, v_i, v_root_end);
bool t5123 = !(t5122);
t5124 = t5123;
}
bool t5131 = t5124;
if (t5131) {
rpps_Ctx t5126 = v_g.f_c;
rt_slice t5128 = rpp_node_text(t5126, v_i);
rt_slice t5129 = {s5129, 4, 0};
bool t5130 = rpp_equal(t5128, t5129);
t5131 = t5130;
}
if (t5131) {
{
v_entry = v_i;
}
}
uint64_t t5138 = rt_add(v_i, UINT64_C(1), 1222);
v_i = t5138;
}
}
rt_slice v_text_ = v_out;
(void)v_text_;
rpps_Ctx t5146 = v_g.f_c;
rt_slice t5147 = t5146.f_nodes;
uint64_t t5148 = t5147.len;
bool t5149 = (v_entry < t5148);
if (t5149) {
{
rt_slice t5152 = rpp_argument_names(v_g, v_entry);
uint64_t t5153 = t5152.len;
bool t5155 = (t5153 > UINT64_C(0));
bool v_takes = t5155;
(void)v_takes;
rpps_Ctx t5158 = v_g.f_c;
rpps_Sig t5160 = rpp_signature(t5158, v_entry);
rpps_Sig v_sig = t5160;
(void)v_sig;
rpps_Type t5163 = v_sig.f_result;
rpps_Type v_t = t5163;
(void)v_t;
rpps_Ctx t5166 = v_g.f_c;
rt_slice t5167 = t5166.f_nodes;
rpps_Ctx t5169 = v_g.f_c;
rt_slice t5170 = t5169.f_first;
rpps_Decl t5172 = rpp_declaration(t5167, t5170, v_entry);
rpps_Decl v_effects_ = t5172;
(void)v_effects_;
rpps_Ctx t5175 = v_g.f_c;
rt_slice t5176 = t5175.f_s;
rt_slice t5178 = v_effects_.f_declared;
rt_slice t5179 = {s5179, 2, 0};
bool t5180 = rpp_allows(t5176, t5178, t5179);
bool t5185 = t5180;
if (t5185) {
uint64_t t5182 = v_t.f_depth;
bool t5184 = (t5182 == UINT64_C(0));
t5185 = t5184;
}
bool t5190 = t5185;
if (t5190) {
uint64_t t5187 = v_t.f_base;
bool t5189 = (t5187 < UINT64_C(2));
t5190 = t5189;
}
bool v_talks = t5190;
(void)v_talks;
rt_slice t5193 = {s5193, 33, 0};
rt_slice t5194 = rpp_line(v_text_, t5193);
v_text_ = t5194;
rt_slice t5197 = {0, 0, 0};
rt_slice v_passed = t5197;
(void)v_passed;
if (v_takes) {
{
rt_slice t5201 = {s5201, 24, 0};
rt_slice t5202 = rpp_line(v_text_, t5201);
v_text_ = t5202;
rt_slice t5205 = {s5205, 27, 0};
rt_slice t5206 = rpp_line(v_text_, t5205);
v_text_ = t5206;
rt_slice t5209 = {s5209, 46, 0};
rt_slice t5210 = rpp_line(v_text_, t5209);
v_text_ = t5210;
rt_slice t5213 = {s5213, 68, 0};
rt_slice t5214 = rpp_line(v_text_, t5213);
v_text_ = t5214;
rt_slice t5216 = {s5216, 23, 0};
v_passed = t5216;
}
} else {
{
rt_slice t5220 = {s5220, 23, 0};
rt_slice t5221 = rpp_line(v_text_, t5220);
v_text_ = t5221;
}
}
rt_slice t5225 = {s5225, 9, 0};
rt_slice t5227 = {s5227, 1, 0};
rt_slice t5228 = rpp_cat3(t5225, v_passed, t5227);
rt_slice v_call = t5228;
(void)v_call;
rpps_Ctx t5232 = v_g.f_c;
rt_slice t5235 = {s5235, 1, 0};
rt_slice t5237 = rpp_declare_c(t5232, v_t, false, t5235, v_call);
rt_slice t5238 = rpp_line(v_text_, t5237);
v_text_ = t5238;
bool t5245 = v_talks;
if (t5245) {
uint64_t t5242 = v_t.f_base;
bool t5244 = (t5242 == UINT64_C(0));
t5245 = t5244;
}
if (t5245) {
{
rt_slice t5247 = {s5247, 15, 0};
rt_slice t5248 = rpp_line(v_text_, t5247);
v_text_ = t5248;
rt_slice t5251 = {s5251, 30, 0};
rt_slice t5252 = rpp_line(v_text_, t5251);
v_text_ = t5252;
}
} else {
{
if (v_talks) {
{
rt_slice t5257 = {s5257, 15, 0};
rt_slice t5258 = rpp_line(v_text_, t5257);
v_text_ = t5258;
rt_slice t5261 = {s5261, 17, 0};
rt_slice t5262 = rpp_line(v_text_, t5261);
v_text_ = t5262;
}
} else {
{
rpps_Ctx t5266 = v_g.f_c;
rt_slice t5267 = {s5267, 1, 0};
rt_slice t5271 = rpp_show(t5266, t5267, v_t, UINT64_C(0), v_text_);
v_text_ = t5271;
rt_slice t5274 = {s5274, 12, 0};
rt_slice t5275 = rpp_line(v_text_, t5274);
v_text_ = t5275;
rt_slice t5278 = {s5278, 15, 0};
rt_slice t5279 = rpp_line(v_text_, t5278);
v_text_ = t5279;
rt_slice t5282 = {s5282, 9, 0};
rt_slice t5283 = rpp_line(v_text_, t5282);
v_text_ = t5283;
}
}
}
}
rt_slice t5290 = {s5290, 1, 0};
rt_slice t5291 = rpp_line(v_text_, t5290);
v_text_ = t5291;
}
}
t5296 = v_text_;
}
v_more = t5296;
return v_more;
}
rt_slice rpp_generate(rt_slice v_s, rt_slice v_nodes, uint64_t v_root_end, rt_slice v_runtime) {
rt_slice v_out;
(void)v_out;
rt_slice t5472;
{
rt_slice t5311 = rpp_starts(v_nodes);
rt_slice v_first = t5311;
(void)v_first;
rt_slice t5314 = rpp_parents_of(v_nodes);
rt_slice v_parents = t5314;
(void)v_parents;
rt_slice t5318 = rpp_type_names(v_s, v_nodes);
rt_slice v_names = t5318;
(void)v_names;
rt_slice t5330 = {0, 0, 0};
rpps_Ctx t5332 = {.f_s = v_s, .f_nodes = v_nodes, .f_first = v_first, .f_parents = v_parents, .f_decls = v_names, .f_sigs = t5330, };
rpps_Ctx v_early = t5332;
(void)v_early;
rt_slice t5335 = rpp_type_table(v_early);
rt_slice v_decls = t5335;
(void)v_decls;
rt_slice t5347 = {0, 0, 0};
rpps_Ctx t5349 = {.f_s = v_s, .f_nodes = v_nodes, .f_first = v_first, .f_parents = v_parents, .f_decls = v_decls, .f_sigs = t5347, };
rpps_Ctx v_c = t5349;
(void)v_c;
rpps_Typed t5353 = rpp_type_program(v_s, v_nodes);
rpps_Typed v_typed = t5353;
(void)v_typed;
rt_slice t5358 = v_typed.f_types;
rt_slice t5361 = rpp_number_lines(v_s);
rpps_Gen t5363 = {.f_c = v_c, .f_types = t5358, .f_lines = t5361, };
rpps_Gen v_g = t5363;
(void)v_g;
rt_slice t5366 = {0, 0, 0};
rt_slice v_text_ = t5366;
(void)v_text_;
rt_slice t5369 = {s5369, 20, 0};
rt_slice t5370 = rpp_line(v_text_, t5369);
v_text_ = t5370;
rt_slice t5373 = {s5373, 19, 0};
rt_slice t5374 = rpp_line(v_text_, t5373);
v_text_ = t5374;
rt_slice t5377 = {s5377, 15, 0};
rt_slice t5378 = rpp_line(v_text_, t5377);
v_text_ = t5378;
rt_slice t5381 = {s5381, 82, 0};
rt_slice t5382 = rpp_line(v_text_, t5381);
v_text_ = t5382;
rt_slice t5386 = rpp_add(v_text_, v_runtime);
v_text_ = t5386;
rt_slice t5390 = rpp_write_types(v_c, v_text_);
v_text_ = t5390;
rt_slice t5395 = rpp_write_prototypes(v_g, v_root_end, v_text_);
v_text_ = t5395;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran5430 = false;
rt_num was5430 = 0;
(void)ran5430;
(void)was5430;
int phase5430 = 0;
(void)phase5430;
for (;;) {
goto skip5402;
cond5430: {
uint64_t t5401 = v_nodes.len;
bool t5402 = (v_i < t5401);
if (!(t5402)) break;
goto body5430;
}
skip5402: ;
goto skip5407;
go5407: {
rt_num t5405 = (rt_num)v_nodes.len;
bool t5406 = (((rt_num)v_i) <= t5405);
if (!(t5406)) rt_fail(1283, "loop invariant failed");
goto aft5407;
}
skip5407: ;
goto skip5412;
go5412: {
rt_num t5409 = (rt_num)v_nodes.len;
rt_num t5411 = rt_csub(t5409, ((rt_num)v_i), 1284);
rt_num now5412 = t5411;
if (phase5430 == 1 && !(was5430 >= 0 && now5412 < was5430)) rt_fail(1282, "loop measure did not decrease");
was5430 = now5412;
if (phase5430 == 1) goto one5430;
goto two5430;
}
skip5412: ;
goto go5407;
aft5407: ;
if (ran5430) { phase5430 = 1; goto go5412; } one5430: ;
goto cond5430;
body5430: ;
phase5430 = 2; goto go5412; two5430: ;
ran5430 = true;
{
bool t5416 = rpp_skipped(v_g, v_i, v_root_end);
bool t5417 = !(t5416);
if (t5417) {
{
rt_slice t5421 = rpp_static_list(v_g, v_i, v_text_);
v_text_ = t5421;
}
}
uint64_t t5427 = rt_add(v_i, UINT64_C(1), 1287);
v_i = t5427;
}
}
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran5467 = false;
rt_num was5467 = 0;
(void)ran5467;
(void)was5467;
int phase5467 = 0;
(void)phase5467;
for (;;) {
goto skip5436;
cond5467: {
uint64_t t5435 = v_nodes.len;
bool t5436 = (v_j < t5435);
if (!(t5436)) break;
goto body5467;
}
skip5436: ;
goto skip5441;
go5441: {
rt_num t5439 = (rt_num)v_nodes.len;
bool t5440 = (((rt_num)v_j) <= t5439);
if (!(t5440)) rt_fail(1291, "loop invariant failed");
goto aft5441;
}
skip5441: ;
goto skip5446;
go5446: {
rt_num t5443 = (rt_num)v_nodes.len;
rt_num t5445 = rt_csub(t5443, ((rt_num)v_j), 1292);
rt_num now5446 = t5445;
if (phase5467 == 1 && !(was5467 >= 0 && now5446 < was5467)) rt_fail(1290, "loop measure did not decrease");
was5467 = now5446;
if (phase5467 == 1) goto one5467;
goto two5467;
}
skip5446: ;
goto go5441;
aft5441: ;
if (ran5467) { phase5467 = 1; goto go5446; } one5467: ;
goto cond5467;
body5467: ;
phase5467 = 2; goto go5446; two5467: ;
ran5467 = true;
{
bool t5450 = rpp_skipped(v_g, v_j, v_root_end);
bool t5451 = !(t5450);
if (t5451) {
{
bool t5456 = rpp_in_contract(v_c, v_j);
rt_slice t5458 = rpp_write_node(v_g, v_j, t5456, v_text_);
v_text_ = t5458;
}
}
uint64_t t5464 = rt_add(v_j, UINT64_C(1), 1297);
v_j = t5464;
}
}
rt_slice t5471 = rpp_write_main(v_g, v_root_end, v_text_);
t5472 = t5471;
}
v_out = t5472;
return v_out;
}
uint64_t rpp_main(rt_slice v_path) {
uint64_t v_status;
(void)v_status;
uint64_t t5600;
{
rpps_Loaded t5483 = rpp_load(v_path);
rpps_Loaded v_program = t5483;
(void)v_program;
rt_slice t5485 = {s5485, 21, 0};
rt_slice t5486 = rt_read_file(t5485);
rt_slice v_runtime = t5486;
(void)v_runtime;
uint64_t t5599;
bool t5489 = v_program.f_ok;
bool t5490 = !(t5489);
if (t5490) {
uint64_t t5497;
{
rt_slice t5491 = {s5491, 25, 0};
rt_slice t5493 = rpp_join(t5491, v_path);
bool t5494 = rt_print(t5493);
bool v_told = t5494;
(void)v_told;
t5497 = UINT64_C(2);
}
t5599 = t5497;
} else {
uint64_t t5598;
{
uint64_t t5597;
uint64_t t5499 = v_runtime.len;
bool t5501 = (t5499 != UINT64_C(1));
if (t5501) {
uint64_t t5506;
{
rt_slice t5502 = {s5502, 33, 0};
bool t5503 = rt_print(t5502);
bool v_told = t5503;
(void)v_told;
t5506 = UINT64_C(2);
}
t5597 = t5506;
} else {
uint64_t t5596;
{
uint64_t t5595;
rt_slice t5508 = v_program.f_source;
rpps_Output t5509 = rpp_parse_program(t5508);
if (t5509.tag == rppv_Output__Tree) {
rt_slice v_nodes = t5509.u.p_Tree;
uint64_t t5581;
{
rt_slice t5513 = v_program.f_source;
rpps_Summary t5515 = rpp_check_program(t5513, v_nodes);
rpps_Summary v_summary = t5515;
(void)v_summary;
rt_slice t5518 = v_program.f_source;
rpps_Typed t5520 = rpp_type_program(t5518, v_nodes);
rpps_Typed v_typed = t5520;
(void)v_typed;
uint64_t t5580;
rt_slice t5523 = v_typed.f_issues;
uint64_t t5524 = t5523.len;
bool t5526 = (t5524 > UINT64_C(0));
bool t5532 = t5526;
if (!t5532) {
rt_slice t5528 = v_summary.f_problems;
uint64_t t5529 = t5528.len;
bool t5531 = (t5529 > UINT64_C(0));
t5532 = t5531;
}
if (t5532) {
uint64_t t5539;
{
rt_slice t5537 = v_typed.f_issues;
uint64_t t5538 = rpp_report_all(v_program, v_path, v_summary, t5537);
t5539 = t5538;
}
t5580 = t5539;
} else {
uint64_t t5579;
{
uint64_t t5554;
rt_slice t5541 = v_program.f_starts;
uint64_t t5542 = t5541.len;
bool t5544 = (t5542 > UINT64_C(1));
if (t5544) {
uint64_t t5549;
{
rt_slice t5546 = v_program.f_starts;
uint64_t at5548 = rt_index(t5546, UINT64_C(1), 1322);
uint64_t t5548 = ((const uint64_t *)t5546.data)[at5548];
t5549 = t5548;
}
t5554 = t5549;
} else {
uint64_t t5553;
{
rt_slice t5551 = v_program.f_source;
uint64_t t5552 = t5551.len;
t5553 = t5552;
}
t5554 = t5553;
}
uint64_t v_root_end = t5554;
(void)v_root_end;
rt_slice t5557 = v_program.f_source;
uint64_t at5562 = rt_index(v_runtime, UINT64_C(0), 1326);
rt_slice t5562 = ((const rt_slice *)v_runtime.data)[at5562];
rt_slice t5563 = rpp_generate(t5557, v_nodes, v_root_end, t5562);
rt_slice v_code = t5563;
(void)v_code;
uint64_t t5578;
rt_slice t5565 = {s5565, 11, 0};
bool t5567 = rt_write_file(t5565, v_code);
if (t5567) {
uint64_t t5572;
{
rt_slice t5568 = {s5568, 17, 0};
bool t5569 = rt_print(t5568);
bool v_told = t5569;
(void)v_told;
t5572 = UINT64_C(0);
}
t5578 = t5572;
} else {
uint64_t t5577;
{
rt_slice t5573 = {s5573, 24, 0};
bool t5574 = rt_print(t5573);
bool v_told = t5574;
(void)v_told;
t5577 = UINT64_C(2);
}
t5578 = t5577;
}
t5579 = t5578;
}
t5580 = t5579;
}
t5581 = t5580;
}
t5595 = t5581;
} else {
uint64_t v_at = t5509.u.p_Error;
uint64_t t5593;
{
rt_slice t5587 = rpp_place(v_program, v_at);
rt_slice t5588 = {s5588, 17, 0};
rt_slice t5589 = rpp_join(t5587, t5588);
bool t5590 = rt_print(t5589);
bool v_told = t5590;
(void)v_told;
t5593 = UINT64_C(2);
}
t5595 = t5593;
}
t5596 = t5595;
}
t5597 = t5596;
}
t5598 = t5597;
}
t5599 = t5598;
}
t5600 = t5599;
}
v_status = t5600;
return v_status;
}
rpps_Type rpp_plain(uint64_t v_base) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5678;
{
rpps_Type t5677 = {.f_base = v_base, .f_depth = UINT64_C(0), };
t5678 = t5677;
}
v_out = t5678;
return v_out;
}
rpps_Type rpp_u64_type(void) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5685;
{
rpps_Type t5684 = rpp_plain(UINT64_C(0));
t5685 = t5684;
}
v_out = t5685;
return v_out;
}
rpps_Type rpp_bool_type(void) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5692;
{
rpps_Type t5691 = rpp_plain(UINT64_C(1));
t5692 = t5691;
}
v_out = t5692;
return v_out;
}
rpps_Type rpp_no_type(void) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5699;
{
rpps_Type t5698 = rpp_plain(UINT64_C(1000000));
t5699 = t5698;
}
v_out = t5699;
return v_out;
}
rpps_Type rpp_bad_type(void) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5706;
{
rpps_Type t5705 = rpp_plain(UINT64_C(1000002));
t5706 = t5705;
}
v_out = t5706;
return v_out;
}
bool rpp_same_type(rpps_Type v_a, rpps_Type v_b) {
bool v_yes;
(void)v_yes;
bool t5726;
{
uint64_t t5716 = v_a.f_base;
uint64_t t5718 = v_b.f_base;
bool t5719 = (t5716 == t5718);
bool t5725 = t5719;
if (t5725) {
uint64_t t5721 = v_a.f_depth;
uint64_t t5723 = v_b.f_depth;
bool t5724 = (t5721 == t5723);
t5725 = t5724;
}
t5726 = t5725;
}
v_yes = t5726;
return v_yes;
}
bool rpp_fits(rpps_Type v_got, rpps_Type v_wanted) {
bool v_yes;
(void)v_yes;
bool t5759;
{
bool t5737 = rpp_same_type(v_got, v_wanted);
bool t5742 = t5737;
if (!t5742) {
uint64_t t5739 = v_got.f_base;
bool t5741 = (t5739 == UINT64_C(1000002));
t5742 = t5741;
}
bool t5747 = t5742;
if (!t5747) {
uint64_t t5744 = v_wanted.f_base;
bool t5746 = (t5744 == UINT64_C(1000002));
t5747 = t5746;
}
bool t5758 = t5747;
if (!t5758) {
uint64_t t5749 = v_got.f_base;
bool t5751 = (t5749 == UINT64_C(1000001));
bool t5757 = t5751;
if (t5757) {
uint64_t t5753 = v_wanted.f_depth;
uint64_t t5755 = v_got.f_depth;
bool t5756 = (t5753 >= t5755);
t5757 = t5756;
}
t5758 = t5757;
}
t5759 = t5758;
}
v_yes = t5759;
return v_yes;
}
rpps_Type rpp_list_of(rpps_Type v_item) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5783;
{
rpps_Type t5782;
uint64_t t5767 = v_item.f_depth;
bool t5769 = (t5767 < UINT64_C(1000));
if (t5769) {
rpps_Type t5779;
{
uint64_t t5771 = v_item.f_base;
uint64_t t5774 = v_item.f_depth;
uint64_t t5776 = rt_add(t5774, UINT64_C(1), 1406);
rpps_Type t5778 = {.f_base = t5771, .f_depth = t5776, };
t5779 = t5778;
}
t5782 = t5779;
} else {
rpps_Type t5781;
{
rpps_Type t5780 = rpp_bad_type();
t5781 = t5780;
}
t5782 = t5781;
}
t5783 = t5782;
}
v_out = t5783;
return v_out;
}
rpps_Type rpp_item_of(rpps_Type v_list_) {
rpps_Type v_out;
(void)v_out;
rpps_Type t5807;
{
rpps_Type t5806;
uint64_t t5791 = v_list_.f_depth;
bool t5793 = (t5791 > UINT64_C(0));
if (t5793) {
rpps_Type t5803;
{
uint64_t t5795 = v_list_.f_base;
uint64_t t5798 = v_list_.f_depth;
uint64_t t5800 = rt_sub(t5798, UINT64_C(1), 1416);
rpps_Type t5802 = {.f_base = t5795, .f_depth = t5800, };
t5803 = t5802;
}
t5806 = t5803;
} else {
rpps_Type t5805;
{
rpps_Type t5804 = rpp_bad_type();
t5805 = t5804;
}
t5806 = t5805;
}
t5807 = t5806;
}
v_out = t5807;
return v_out;
}
rt_slice rpp_type_name(rpps_Ctx v_c, rpps_Type v_t) {
rt_slice v_out;
(void)v_out;
rt_slice t5902;
{
rt_slice t5818 = {s5818, 1, 0};
rt_slice v_name = t5818;
(void)v_name;
uint64_t t5821 = v_t.f_base;
bool t5823 = (t5821 == UINT64_C(0));
if (t5823) {
{
rt_slice t5824 = {s5824, 3, 0};
v_name = t5824;
}
} else {
{
uint64_t t5828 = v_t.f_base;
bool t5830 = (t5828 == UINT64_C(1));
if (t5830) {
{
rt_slice t5831 = {s5831, 4, 0};
v_name = t5831;
}
} else {
{
uint64_t t5835 = v_t.f_base;
bool t5837 = (t5835 == UINT64_C(1000000));
if (t5837) {
{
rt_slice t5838 = {s5838, 8, 0};
v_name = t5838;
}
} else {
{
uint64_t t5842 = v_t.f_base;
bool t5844 = (t5842 >= UINT64_C(2));
bool t5853 = t5844;
if (t5853) {
uint64_t t5846 = v_t.f_base;
uint64_t t5848 = rt_sub(t5846, UINT64_C(2), 1432);
rt_slice t5850 = v_c.f_decls;
uint64_t t5851 = t5850.len;
bool t5852 = (t5848 < t5851);
t5853 = t5852;
}
if (t5853) {
{
rt_slice t5855 = v_c.f_decls;
uint64_t t5857 = v_t.f_base;
uint64_t t5859 = rt_sub(t5857, UINT64_C(2), 1433);
uint64_t at5860 = rt_index(t5855, t5859, 1433);
rpps_TypeDecl t5860 = ((const rpps_TypeDecl *)t5855.data)[at5860];
rt_slice t5861 = t5860.f_name;
v_name = t5861;
}
}
}
}
}
}
}
}
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran5900 = false;
rt_num was5900 = 0;
(void)ran5900;
(void)was5900;
int phase5900 = 0;
(void)phase5900;
for (;;) {
goto skip5880;
cond5900: {
uint64_t t5875 = v_t.f_depth;
bool t5876 = (v_i < t5875);
bool t5880 = t5876;
if (t5880) {
bool t5879 = (v_i < UINT64_C(8));
t5880 = t5879;
}
if (!(t5880)) break;
goto body5900;
}
skip5880: ;
goto skip5884;
go5884: {
bool t5883 = (((rt_num)v_i) <= ((rt_num)UINT64_C(8)));
if (!(t5883)) rt_fail(1437, "loop invariant failed");
goto aft5884;
}
skip5884: ;
goto skip5888;
go5888: {
rt_num t5887 = rt_csub(((rt_num)UINT64_C(8)), ((rt_num)v_i), 1438);
rt_num now5888 = t5887;
if (phase5900 == 1 && !(was5900 >= 0 && now5888 < was5900)) rt_fail(1436, "loop measure did not decrease");
was5900 = now5888;
if (phase5900 == 1) goto one5900;
goto two5900;
}
skip5888: ;
goto go5884;
aft5884: ;
if (ran5900) { phase5900 = 1; goto go5888; } one5900: ;
goto cond5900;
body5900: ;
phase5900 = 2; goto go5888; two5900: ;
ran5900 = true;
{
rt_slice t5889 = {s5889, 1, 0};
rt_slice t5891 = rpp_join(t5889, v_name);
rt_slice t5892 = {s5892, 1, 0};
rt_slice t5893 = rpp_join(t5891, t5892);
v_name = t5893;
uint64_t t5897 = rt_add(v_i, UINT64_C(1), 1441);
v_i = t5897;
}
}
t5902 = v_name;
}
v_out = t5902;
return v_out;
}
rt_slice rpp_note(rt_slice v_found, uint64_t v_at, rt_slice v_message) {
rt_slice v_out;
(void)v_out;
rt_slice t5921;
{
rpps_Issue t5919 = {.f_at = v_at, .f_message = v_message, };
rpps_Issue item5920 = t5919;
rt_slice t5920 = rt_push(v_found, &item5920, sizeof item5920);
t5921 = t5920;
}
v_out = t5921;
return v_out;
}
rt_slice rpp_expect_type(rpps_Ctx v_c, uint64_t v_at, rpps_Type v_got, rpps_Type v_wanted, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t5965;
{
rt_slice v_out = v_found;
(void)v_out;
bool t5941 = rpp_fits(v_got, v_wanted);
bool t5942 = !(t5941);
if (t5942) {
{
rt_slice t5943 = {s5943, 9, 0};
rt_slice t5946 = rpp_type_name(v_c, v_wanted);
rt_slice t5947 = rpp_join(t5943, t5946);
rt_slice v_start = t5947;
(void)v_start;
rt_slice t5950 = {s5950, 8, 0};
rt_slice t5951 = rpp_join(v_start, t5950);
rt_slice t5954 = rpp_type_name(v_c, v_got);
rt_slice t5955 = rpp_join(t5951, t5954);
rt_slice v_whole = t5955;
(void)v_whole;
rt_slice t5960 = rpp_note(v_out, v_at, v_whole);
v_out = t5960;
}
}
t5965 = v_out;
}
v_out = t5965;
return v_out;
}
uint64_t rpp_where_is(rpps_Ctx v_c, uint64_t v_i) {
uint64_t v_out;
(void)v_out;
uint64_t t5988;
{
uint64_t t5987;
rt_slice t5976 = v_c.f_nodes;
uint64_t t5977 = t5976.len;
bool t5978 = (v_i < t5977);
if (t5978) {
uint64_t t5984;
{
rt_slice t5980 = v_c.f_nodes;
uint64_t at5982 = rt_index(t5980, v_i, 1472);
rpps_Node t5982 = ((const rpps_Node *)t5980.data)[at5982];
uint64_t t5983 = t5982.f_from;
t5984 = t5983;
}
t5987 = t5984;
} else {
uint64_t t5986;
{
t5986 = UINT64_C(0);
}
t5987 = t5986;
}
t5988 = t5987;
}
v_out = t5988;
return v_out;
}
rt_slice rpp_node_text(rpps_Ctx v_c, uint64_t v_i) {
rt_slice v_out;
(void)v_out;
rt_slice t6018;
{
rt_slice t5999 = {0, 0, 0};
rt_slice v_found = t5999;
(void)v_found;
rt_slice t6003 = v_c.f_nodes;
uint64_t t6004 = t6003.len;
bool t6005 = (v_i < t6004);
if (t6005) {
{
rt_slice t6007 = v_c.f_s;
rt_slice t6009 = v_c.f_nodes;
uint64_t at6011 = rt_index(t6009, v_i, 1479);
rpps_Node t6011 = ((const rpps_Node *)t6009.data)[at6011];
rpps_Span t6012 = rpp_span_of(t6011);
rt_slice t6013 = rpp_text(t6007, t6012);
v_found = t6013;
}
}
t6018 = v_found;
}
v_out = t6018;
return v_out;
}
rpps_Kind rpp_kind_at(rpps_Ctx v_c, uint64_t v_i) {
rpps_Kind v_out;
(void)v_out;
rpps_Kind t6042;
{
rpps_Kind t6041;
rt_slice t6029 = v_c.f_nodes;
uint64_t t6030 = t6029.len;
bool t6031 = (v_i < t6030);
if (t6031) {
rpps_Kind t6037;
{
rt_slice t6033 = v_c.f_nodes;
uint64_t at6035 = rt_index(t6033, v_i, 1486);
rpps_Node t6035 = ((const rpps_Node *)t6033.data)[at6035];
rpps_Kind t6036 = t6035.f_kind;
t6037 = t6036;
}
t6041 = t6037;
} else {
rpps_Kind t6040;
{
rpps_Kind t6039 = {.tag = rppv_Kind__Name};
t6040 = t6039;
}
t6041 = t6040;
}
t6042 = t6041;
}
v_out = t6042;
return v_out;
}
rt_slice rpp_kids(rpps_Ctx v_c, uint64_t v_parent) {
rt_slice v_out;
(void)v_out;
rt_slice t6088;
{
rt_slice t6053 = v_c.f_nodes;
rt_slice t6055 = v_c.f_first;
rt_slice t6057 = rpp_children(t6053, t6055, v_parent);
rt_slice v_backwards = t6057;
(void)v_backwards;
rt_slice t6060 = {0, 0, 0};
rt_slice v_found = t6060;
(void)v_found;
uint64_t t6063 = v_backwards.len;
uint64_t v_i = t6063;
(void)v_i;
bool ran6086 = false;
rt_num was6086 = 0;
(void)ran6086;
(void)was6086;
int phase6086 = 0;
(void)phase6086;
for (;;) {
goto skip6067;
cond6086: {
bool t6067 = (v_i > UINT64_C(0));
if (!(t6067)) break;
goto body6086;
}
skip6067: ;
goto skip6072;
go6072: {
rt_num t6070 = (rt_num)v_backwards.len;
bool t6071 = (((rt_num)v_i) <= t6070);
if (!(t6071)) rt_fail(1497, "loop invariant failed");
goto aft6072;
}
skip6072: ;
goto skip6074;
go6074: {
rt_num now6074 = ((rt_num)v_i);
if (phase6086 == 1 && !(was6086 >= 0 && now6074 < was6086)) rt_fail(1496, "loop measure did not decrease");
was6086 = now6074;
if (phase6086 == 1) goto one6086;
goto two6086;
}
skip6074: ;
goto go6072;
aft6072: ;
if (ran6086) { phase6086 = 1; goto go6074; } one6086: ;
goto cond6086;
body6086: ;
phase6086 = 2; goto go6074; two6086: ;
ran6086 = true;
{
uint64_t t6077 = rt_sub(v_i, UINT64_C(1), 1500);
v_i = t6077;
uint64_t at6082 = rt_index(v_backwards, v_i, 1501);
uint64_t t6082 = ((const uint64_t *)v_backwards.data)[at6082];
uint64_t item6083 = t6082;
rt_slice t6083 = rt_push(v_found, &item6083, sizeof item6083);
v_found = t6083;
}
}
t6088 = v_found;
}
v_out = t6088;
return v_out;
}
uint64_t rpp_kid(rpps_Ctx v_c, uint64_t v_parent, uint64_t v_n) {
uint64_t v_out;
(void)v_out;
uint64_t t6117;
{
rt_slice t6102 = rpp_kids(v_c, v_parent);
rt_slice v_all = t6102;
(void)v_all;
uint64_t t6116;
uint64_t t6106 = v_all.len;
bool t6107 = (v_n < t6106);
if (t6107) {
uint64_t t6111;
{
uint64_t at6110 = rt_index(v_all, v_n, 1511);
uint64_t t6110 = ((const uint64_t *)v_all.data)[at6110];
t6111 = t6110;
}
t6116 = t6111;
} else {
uint64_t t6115;
{
rt_slice t6113 = v_c.f_nodes;
uint64_t t6114 = t6113.len;
t6115 = t6114;
}
t6116 = t6115;
}
t6117 = t6116;
}
v_out = t6117;
return v_out;
}
rt_slice rpp_parents_of(rt_slice v_nodes) {
rt_slice v_out;
(void)v_out;
rt_slice t6252;
{
rt_slice t6126 = {0, 0, 0};
rt_slice v_backwards = t6126;
(void)v_backwards;
rt_slice t6129 = {0, 0, 0};
rt_slice v_owners = t6129;
(void)v_owners;
rt_slice t6132 = {0, 0, 0};
rt_slice v_left = t6132;
(void)v_left;
uint64_t t6135 = v_nodes.len;
uint64_t v_i = t6135;
(void)v_i;
bool ran6222 = false;
rt_num was6222 = 0;
(void)ran6222;
(void)was6222;
int phase6222 = 0;
(void)phase6222;
for (;;) {
goto skip6139;
cond6222: {
bool t6139 = (v_i > UINT64_C(0));
if (!(t6139)) break;
goto body6222;
}
skip6139: ;
goto skip6144;
go6144: {
rt_num t6142 = (rt_num)v_nodes.len;
bool t6143 = (((rt_num)v_i) <= t6142);
if (!(t6143)) rt_fail(1523, "loop invariant failed");
goto aft6144;
}
skip6144: ;
goto skip6146;
go6146: {
rt_num now6146 = ((rt_num)v_i);
if (phase6222 == 1 && !(was6222 >= 0 && now6146 < was6222)) rt_fail(1522, "loop measure did not decrease");
was6222 = now6146;
if (phase6222 == 1) goto one6222;
goto two6222;
}
skip6146: ;
goto go6144;
aft6144: ;
if (ran6222) { phase6222 = 1; goto go6146; } one6222: ;
goto cond6222;
body6222: ;
phase6222 = 2; goto go6146; two6222: ;
ran6222 = true;
{
uint64_t t6149 = rt_sub(v_i, UINT64_C(1), 1526);
v_i = t6149;
uint64_t t6152 = v_owners.len;
bool t6154 = (t6152 > UINT64_C(0));
bool t6159 = t6154;
if (t6159) {
uint64_t t6156 = v_left.len;
bool t6158 = (t6156 > UINT64_C(0));
t6159 = t6158;
}
if (t6159) {
{
uint64_t t6163 = v_owners.len;
uint64_t t6165 = rt_sub(t6163, UINT64_C(1), 1528);
uint64_t at6166 = rt_index(v_owners, t6165, 1528);
uint64_t t6166 = ((const uint64_t *)v_owners.data)[at6166];
uint64_t item6167 = t6166;
rt_slice t6167 = rt_push(v_backwards, &item6167, sizeof item6167);
v_backwards = t6167;
uint64_t t6171 = v_left.len;
uint64_t t6173 = rt_sub(t6171, UINT64_C(1), 1529);
uint64_t at6174 = rt_index(v_left, t6173, 1529);
uint64_t t6174 = ((const uint64_t *)v_left.data)[at6174];
uint64_t v_waiting = t6174;
(void)v_waiting;
rt_slice t6177 = rt_pop(v_left, 1530);
v_left = t6177;
bool t6181 = (v_waiting > UINT64_C(1));
if (t6181) {
{
uint64_t t6185 = rt_sub(v_waiting, UINT64_C(1), 1532);
uint64_t item6186 = t6185;
rt_slice t6186 = rt_push(v_left, &item6186, sizeof item6186);
v_left = t6186;
}
} else {
{
rt_slice t6190 = rt_pop(v_owners, 1534);
v_owners = t6190;
}
}
}
} else {
{
uint64_t t6197 = v_nodes.len;
uint64_t item6198 = t6197;
rt_slice t6198 = rt_push(v_backwards, &item6198, sizeof item6198);
v_backwards = t6198;
}
}
uint64_t at6204 = rt_index(v_nodes, v_i, 1539);
rpps_Node t6204 = ((const rpps_Node *)v_nodes.data)[at6204];
uint64_t t6205 = t6204.f_count;
bool t6207 = (t6205 > UINT64_C(0));
if (t6207) {
{
uint64_t item6210 = v_i;
rt_slice t6210 = rt_push(v_owners, &item6210, sizeof item6210);
v_owners = t6210;
uint64_t at6215 = rt_index(v_nodes, v_i, 1541);
rpps_Node t6215 = ((const rpps_Node *)v_nodes.data)[at6215];
uint64_t t6216 = t6215.f_count;
uint64_t item6217 = t6216;
rt_slice t6217 = rt_push(v_left, &item6217, sizeof item6217);
v_left = t6217;
}
}
}
}
rt_slice t6224 = {0, 0, 0};
rt_slice v_found = t6224;
(void)v_found;
uint64_t t6227 = v_backwards.len;
uint64_t v_j = t6227;
(void)v_j;
bool ran6250 = false;
rt_num was6250 = 0;
(void)ran6250;
(void)was6250;
int phase6250 = 0;
(void)phase6250;
for (;;) {
goto skip6231;
cond6250: {
bool t6231 = (v_j > UINT64_C(0));
if (!(t6231)) break;
goto body6250;
}
skip6231: ;
goto skip6236;
go6236: {
rt_num t6234 = (rt_num)v_backwards.len;
bool t6235 = (((rt_num)v_j) <= t6234);
if (!(t6235)) rt_fail(1547, "loop invariant failed");
goto aft6236;
}
skip6236: ;
goto skip6238;
go6238: {
rt_num now6238 = ((rt_num)v_j);
if (phase6250 == 1 && !(was6250 >= 0 && now6238 < was6250)) rt_fail(1546, "loop measure did not decrease");
was6250 = now6238;
if (phase6250 == 1) goto one6250;
goto two6250;
}
skip6238: ;
goto go6236;
aft6236: ;
if (ran6250) { phase6250 = 1; goto go6238; } one6250: ;
goto cond6250;
body6250: ;
phase6250 = 2; goto go6238; two6250: ;
ran6250 = true;
{
uint64_t t6241 = rt_sub(v_j, UINT64_C(1), 1550);
v_j = t6241;
uint64_t at6246 = rt_index(v_backwards, v_j, 1551);
uint64_t t6246 = ((const uint64_t *)v_backwards.data)[at6246];
uint64_t item6247 = t6246;
rt_slice t6247 = rt_push(v_found, &item6247, sizeof item6247);
v_found = t6247;
}
}
t6252 = v_found;
}
v_out = t6252;
return v_out;
}
uint64_t rpp_parent_of(rpps_Ctx v_c, uint64_t v_i) {
uint64_t v_out;
(void)v_out;
uint64_t t6276;
{
uint64_t t6275;
rt_slice t6263 = v_c.f_parents;
uint64_t t6264 = t6263.len;
bool t6265 = (v_i < t6264);
if (t6265) {
uint64_t t6270;
{
rt_slice t6267 = v_c.f_parents;
uint64_t at6269 = rt_index(t6267, v_i, 1559);
uint64_t t6269 = ((const uint64_t *)t6267.data)[at6269];
t6270 = t6269;
}
t6275 = t6270;
} else {
uint64_t t6274;
{
rt_slice t6272 = v_c.f_nodes;
uint64_t t6273 = t6272.len;
t6274 = t6273;
}
t6275 = t6274;
}
t6276 = t6275;
}
v_out = t6276;
return v_out;
}
bool rpp_under_ensures(rpps_Ctx v_c, uint64_t v_i) {
bool v_yes;
(void)v_yes;
bool t6328;
{
uint64_t t6287 = rpp_parent_of(v_c, v_i);
uint64_t v_p = t6287;
(void)v_p;
bool v_found = false;
(void)v_found;
rt_slice t6292 = v_c.f_nodes;
uint64_t t6293 = t6292.len;
uint64_t v_steps = t6293;
(void)v_steps;
bool ran6326 = false;
rt_num was6326 = 0;
(void)ran6326;
(void)was6326;
int phase6326 = 0;
(void)phase6326;
for (;;) {
goto skip6303;
cond6326: {
rt_slice t6297 = v_c.f_nodes;
uint64_t t6298 = t6297.len;
bool t6299 = (v_p < t6298);
bool t6303 = t6299;
if (t6303) {
bool t6302 = (v_steps > UINT64_C(0));
t6303 = t6302;
}
if (!(t6303)) break;
goto body6326;
}
skip6303: ;
goto skip6305;
go6305: {
rt_num now6305 = ((rt_num)v_steps);
if (phase6326 == 1 && !(was6326 >= 0 && now6305 < was6326)) rt_fail(1568, "loop measure did not decrease");
was6326 = now6305;
if (phase6326 == 1) goto one6326;
goto two6326;
}
skip6305: ;
if (ran6326) { phase6326 = 1; goto go6305; } one6326: ;
goto cond6326;
body6326: ;
phase6326 = 2; goto go6305; two6326: ;
ran6326 = true;
{
rpps_Kind t6308 = rpp_kind_at(v_c, v_p);
if (t6308.tag == rppv_Kind__Ensures) {
{
v_found = true;
}
} else {
{
}
}
uint64_t t6319 = rpp_parent_of(v_c, v_p);
v_p = t6319;
uint64_t t6323 = rt_sub(v_steps, UINT64_C(1), 1576);
v_steps = t6323;
}
}
t6328 = v_found;
}
v_yes = t6328;
return v_yes;
}
bool rpp_inside_value(rpps_Ctx v_c, uint64_t v_i, uint64_t v_declared) {
bool v_yes;
(void)v_yes;
bool t6401;
{
uint64_t t6341 = rpp_parent_of(v_c, v_i);
uint64_t v_p = t6341;
(void)v_p;
bool v_found = false;
(void)v_found;
rt_slice t6346 = v_c.f_nodes;
uint64_t t6347 = t6346.len;
uint64_t v_steps = t6347;
(void)v_steps;
bool ran6399 = false;
rt_num was6399 = 0;
(void)ran6399;
(void)was6399;
int phase6399 = 0;
(void)phase6399;
for (;;) {
goto skip6363;
cond6399: {
rt_slice t6351 = v_c.f_nodes;
uint64_t t6352 = t6351.len;
bool t6353 = (v_p < t6352);
bool t6359 = t6353;
if (t6359) {
rt_slice t6356 = v_c.f_first;
uint64_t t6357 = t6356.len;
bool t6358 = (v_p < t6357);
t6359 = t6358;
}
bool t6363 = t6359;
if (t6363) {
bool t6362 = (v_steps > UINT64_C(0));
t6363 = t6362;
}
if (!(t6363)) break;
goto body6399;
}
skip6363: ;
goto skip6365;
go6365: {
rt_num now6365 = ((rt_num)v_steps);
if (phase6399 == 1 && !(was6399 >= 0 && now6365 < was6399)) rt_fail(1588, "loop measure did not decrease");
was6399 = now6365;
if (phase6399 == 1) goto one6399;
goto two6399;
}
skip6365: ;
if (ran6399) { phase6399 = 1; goto go6365; } one6399: ;
goto cond6399;
body6399: ;
phase6399 = 2; goto go6365; two6399: ;
ran6399 = true;
{
rt_slice t6367 = v_c.f_first;
uint64_t at6369 = rt_index(t6367, v_p, 1591);
uint64_t t6369 = ((const uint64_t *)t6367.data)[at6369];
bool t6371 = (t6369 > v_declared);
if (t6371) {
{
rpps_Kind t6374 = rpp_kind_at(v_c, v_p);
if (t6374.tag == rppv_Kind__If) {
{
v_found = true;
}
} else if (t6374.tag == rppv_Kind__Match) {
{
v_found = true;
}
} else {
{
}
}
}
}
uint64_t t6392 = rpp_parent_of(v_c, v_p);
v_p = t6392;
uint64_t t6396 = rt_sub(v_steps, UINT64_C(1), 1599);
v_steps = t6396;
}
}
t6401 = v_found;
}
v_yes = t6401;
return v_yes;
}
uint64_t rpp_find_type(rt_slice v_decls, rt_slice v_name) {
uint64_t v_out;
(void)v_out;
goto skip6413;
go6413: {
rt_num t6411 = (rt_num)v_decls.len;
bool t6412 = (((rt_num)v_out) <= t6411);
if (!(t6412)) rt_fail(1608, "find_type broke its promise (ensures)");
goto aft6413;
}
skip6413: ;
uint64_t t6456;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t t6418 = v_decls.len;
uint64_t v_found = t6418;
(void)v_found;
bool ran6454 = false;
rt_num was6454 = 0;
(void)ran6454;
(void)was6454;
int phase6454 = 0;
(void)phase6454;
for (;;) {
goto skip6423;
cond6454: {
uint64_t t6422 = v_decls.len;
bool t6423 = (v_i < t6422);
if (!(t6423)) break;
goto body6454;
}
skip6423: ;
goto skip6433;
go6433: {
rt_num t6426 = (rt_num)v_decls.len;
bool t6427 = (((rt_num)v_i) <= t6426);
bool t6432 = t6427;
if (t6432) {
rt_num t6430 = (rt_num)v_decls.len;
bool t6431 = (((rt_num)v_found) <= t6430);
t6432 = t6431;
}
if (!(t6432)) rt_fail(1614, "loop invariant failed");
goto aft6433;
}
skip6433: ;
goto skip6438;
go6438: {
rt_num t6435 = (rt_num)v_decls.len;
rt_num t6437 = rt_csub(t6435, ((rt_num)v_i), 1615);
rt_num now6438 = t6437;
if (phase6454 == 1 && !(was6454 >= 0 && now6438 < was6454)) rt_fail(1613, "loop measure did not decrease");
was6454 = now6438;
if (phase6454 == 1) goto one6454;
goto two6454;
}
skip6438: ;
goto go6433;
aft6433: ;
if (ran6454) { phase6454 = 1; goto go6438; } one6454: ;
goto cond6454;
body6454: ;
phase6454 = 2; goto go6438; two6454: ;
ran6454 = true;
{
uint64_t at6441 = rt_index(v_decls, v_i, 1617);
rpps_TypeDecl t6441 = ((const rpps_TypeDecl *)v_decls.data)[at6441];
rt_slice t6442 = t6441.f_name;
bool t6444 = rpp_equal(t6442, v_name);
if (t6444) {
{
v_found = v_i;
}
}
uint64_t t6451 = rt_add(v_i, UINT64_C(1), 1618);
v_i = t6451;
}
}
t6456 = v_found;
}
v_out = t6456;
goto go6413;
aft6413: ;
return v_out;
}
rpps_Type rpp_read_type(rt_slice v_s, rpps_Node v_at, rt_slice v_decls) {
rpps_Type v_out;
(void)v_out;
rpps_Type t6568;
{
uint64_t v_depth = UINT64_C(0);
(void)v_depth;
rt_slice t6471 = {0, 0, 0};
rt_slice v_name = t6471;
(void)v_name;
uint64_t t6474 = v_at.f_from;
uint64_t v_i = t6474;
(void)v_i;
bool ran6528 = false;
rt_num was6528 = 0;
(void)ran6528;
(void)was6528;
int phase6528 = 0;
(void)phase6528;
for (;;) {
goto skip6484;
cond6528: {
uint64_t t6478 = v_at.f_to;
bool t6479 = (v_i < t6478);
bool t6484 = t6479;
if (t6484) {
uint64_t t6482 = v_s.len;
bool t6483 = (v_i < t6482);
t6484 = t6483;
}
if (!(t6484)) break;
goto body6528;
}
skip6484: ;
goto skip6488;
go6488: {
bool t6487 = (((rt_num)v_depth) <= ((rt_num)v_i));
if (!(t6487)) rt_fail(1631, "loop invariant failed");
goto aft6488;
}
skip6488: ;
goto skip6493;
go6493: {
rt_num t6490 = (rt_num)v_s.len;
rt_num t6492 = rt_csub(t6490, ((rt_num)v_i), 1632);
rt_num now6493 = t6492;
if (phase6528 == 1 && !(was6528 >= 0 && now6493 < was6528)) rt_fail(1630, "loop measure did not decrease");
was6528 = now6493;
if (phase6528 == 1) goto one6528;
goto two6528;
}
skip6493: ;
goto go6488;
aft6488: ;
if (ran6528) { phase6528 = 1; goto go6493; } one6528: ;
goto cond6528;
body6528: ;
phase6528 = 2; goto go6493; two6528: ;
ran6528 = true;
{
uint64_t at6496 = rt_index(v_s, v_i, 1634);
uint64_t t6496 = ((const uint64_t *)v_s.data)[at6496];
bool t6498 = (t6496 == UINT64_C(91));
if (t6498) {
{
uint64_t t6501 = rt_add(v_depth, UINT64_C(1), 1635);
v_depth = t6501;
}
} else {
{
uint64_t at6506 = rt_index(v_s, v_i, 1636);
uint64_t t6506 = ((const uint64_t *)v_s.data)[at6506];
bool t6507 = rpp_is_letter(t6506);
bool t6512 = t6507;
if (!t6512) {
uint64_t at6510 = rt_index(v_s, v_i, 1636);
uint64_t t6510 = ((const uint64_t *)v_s.data)[at6510];
bool t6511 = rpp_is_digit(t6510);
t6512 = t6511;
}
if (t6512) {
{
uint64_t at6516 = rt_index(v_s, v_i, 1637);
uint64_t t6516 = ((const uint64_t *)v_s.data)[at6516];
uint64_t item6517 = t6516;
rt_slice t6517 = rt_push(v_name, &item6517, sizeof item6517);
v_name = t6517;
}
}
}
}
uint64_t t6525 = rt_add(v_i, UINT64_C(1), 1639);
v_i = t6525;
}
}
uint64_t t6531 = rpp_find_type(v_decls, v_name);
uint64_t v_k = t6531;
(void)v_k;
uint64_t t6561;
rt_slice t6534 = {s6534, 3, 0};
bool t6535 = rpp_equal(v_name, t6534);
if (t6535) {
uint64_t t6537;
{
t6537 = UINT64_C(0);
}
t6561 = t6537;
} else {
uint64_t t6560;
{
uint64_t t6559;
rt_slice t6539 = {s6539, 4, 0};
bool t6540 = rpp_equal(v_name, t6539);
if (t6540) {
uint64_t t6542;
{
t6542 = UINT64_C(1);
}
t6559 = t6542;
} else {
uint64_t t6558;
{
uint64_t t6557;
uint64_t t6545 = v_decls.len;
bool t6546 = (v_k < t6545);
bool t6550 = t6546;
if (t6550) {
bool t6549 = (v_k < UINT64_C(1000));
t6550 = t6549;
}
if (t6550) {
uint64_t t6554;
{
uint64_t t6553 = rt_add(v_k, UINT64_C(2), 1647);
t6554 = t6553;
}
t6557 = t6554;
} else {
uint64_t t6556;
{
t6556 = UINT64_C(1000002);
}
t6557 = t6556;
}
t6558 = t6557;
}
t6559 = t6558;
}
t6560 = t6559;
}
t6561 = t6560;
}
uint64_t v_base = t6561;
(void)v_base;
rpps_Type t6567 = {.f_base = v_base, .f_depth = v_depth, };
t6568 = t6567;
}
v_out = t6568;
return v_out;
}
rt_slice rpp_type_names(rt_slice v_s, rt_slice v_nodes) {
rt_slice v_out;
(void)v_out;
rt_slice t6649;
{
rt_slice t6579 = {0, 0, 0};
rt_slice v_found = t6579;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran6647 = false;
rt_num was6647 = 0;
(void)ran6647;
(void)was6647;
int phase6647 = 0;
(void)phase6647;
for (;;) {
goto skip6586;
cond6647: {
uint64_t t6585 = v_nodes.len;
bool t6586 = (v_i < t6585);
if (!(t6586)) break;
goto body6647;
}
skip6586: ;
goto skip6591;
go6591: {
rt_num t6589 = (rt_num)v_nodes.len;
bool t6590 = (((rt_num)v_i) <= t6589);
if (!(t6590)) rt_fail(1661, "loop invariant failed");
goto aft6591;
}
skip6591: ;
goto skip6596;
go6596: {
rt_num t6593 = (rt_num)v_nodes.len;
rt_num t6595 = rt_csub(t6593, ((rt_num)v_i), 1662);
rt_num now6596 = t6595;
if (phase6647 == 1 && !(was6647 >= 0 && now6596 < was6647)) rt_fail(1660, "loop measure did not decrease");
was6647 = now6596;
if (phase6647 == 1) goto one6647;
goto two6647;
}
skip6596: ;
goto go6591;
aft6591: ;
if (ran6647) { phase6647 = 1; goto go6596; } one6647: ;
goto cond6647;
body6647: ;
phase6647 = 2; goto go6596; two6647: ;
ran6647 = true;
{
uint64_t at6599 = rt_index(v_nodes, v_i, 1664);
rpps_Node t6599 = ((const rpps_Node *)v_nodes.data)[at6599];
rpps_Node v_at = t6599;
(void)v_at;
rpps_Kind t6602 = v_at.f_kind;
if (t6602.tag == rppv_Kind__StructDecl) {
{
rpps_Span t6606 = rpp_span_of(v_at);
rt_slice t6607 = rpp_text(v_s, t6606);
rt_slice v_name = t6607;
(void)v_name;
rt_slice t6614 = {0, 0, 0};
rpps_TypeDecl t6616 = {.f_name = v_name, .f_variants = false, .f_members = t6614, };
rpps_TypeDecl item6617 = t6616;
rt_slice t6617 = rt_push(v_found, &item6617, sizeof item6617);
v_found = t6617;
}
} else if (t6602.tag == rppv_Kind__EnumDecl) {
{
rpps_Span t6624 = rpp_span_of(v_at);
rt_slice t6625 = rpp_text(v_s, t6624);
rt_slice v_name = t6625;
(void)v_name;
rt_slice t6632 = {0, 0, 0};
rpps_TypeDecl t6634 = {.f_name = v_name, .f_variants = true, .f_members = t6632, };
rpps_TypeDecl item6635 = t6634;
rt_slice t6635 = rt_push(v_found, &item6635, sizeof item6635);
v_found = t6635;
}
} else {
{
}
}
uint64_t t6644 = rt_add(v_i, UINT64_C(1), 1676);
v_i = t6644;
}
}
t6649 = v_found;
}
v_out = t6649;
return v_out;
}
bool rpp_is_type_decl(rpps_Kind v_kind) {
bool v_yes;
(void)v_yes;
bool t6669;
{
bool t6668;
if (v_kind.tag == rppv_Kind__StructDecl) {
bool t6659;
{
t6659 = true;
}
t6668 = t6659;
} else if (v_kind.tag == rppv_Kind__EnumDecl) {
bool t6663;
{
t6663 = true;
}
t6668 = t6663;
} else {
bool t6666;
{
t6666 = false;
}
t6668 = t6666;
}
t6669 = t6668;
}
v_yes = t6669;
return v_yes;
}
rt_slice rpp_members_of(rpps_Ctx v_c, uint64_t v_decl) {
rt_slice v_out;
(void)v_out;
rt_slice t6778;
{
rt_slice t6681 = rpp_kids(v_c, v_decl);
rt_slice v_parts = t6681;
(void)v_parts;
rt_slice t6684 = {0, 0, 0};
rt_slice v_found = t6684;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran6776 = false;
rt_num was6776 = 0;
(void)ran6776;
(void)was6776;
int phase6776 = 0;
(void)phase6776;
for (;;) {
goto skip6691;
cond6776: {
uint64_t t6690 = v_parts.len;
bool t6691 = (v_i < t6690);
if (!(t6691)) break;
goto body6776;
}
skip6691: ;
goto skip6696;
go6696: {
rt_num t6694 = (rt_num)v_parts.len;
bool t6695 = (((rt_num)v_i) <= t6694);
if (!(t6695)) rt_fail(1694, "loop invariant failed");
goto aft6696;
}
skip6696: ;
goto skip6701;
go6701: {
rt_num t6698 = (rt_num)v_parts.len;
rt_num t6700 = rt_csub(t6698, ((rt_num)v_i), 1695);
rt_num now6701 = t6700;
if (phase6776 == 1 && !(was6776 >= 0 && now6701 < was6776)) rt_fail(1693, "loop measure did not decrease");
was6776 = now6701;
if (phase6776 == 1) goto one6776;
goto two6776;
}
skip6701: ;
goto go6696;
aft6696: ;
if (ran6776) { phase6776 = 1; goto go6701; } one6776: ;
goto cond6776;
body6776: ;
phase6776 = 2; goto go6701; two6776: ;
ran6776 = true;
{
uint64_t at6704 = rt_index(v_parts, v_i, 1697);
uint64_t t6704 = ((const uint64_t *)v_parts.data)[at6704];
uint64_t v_part = t6704;
(void)v_part;
rt_slice t6708 = v_c.f_nodes;
uint64_t t6709 = t6708.len;
bool t6710 = (v_part < t6709);
if (t6710) {
{
rt_slice t6712 = v_c.f_nodes;
uint64_t at6714 = rt_index(t6712, v_part, 1699);
rpps_Node t6714 = ((const rpps_Node *)t6712.data)[at6714];
rpps_Node v_at = t6714;
(void)v_at;
uint64_t t6719 = rpp_kid(v_c, v_part, UINT64_C(0));
uint64_t v_type_node_ = t6719;
(void)v_type_node_;
uint64_t t6722 = v_at.f_count;
bool t6724 = (t6722 > UINT64_C(0));
bool t6730 = t6724;
if (t6730) {
rt_slice t6727 = v_c.f_nodes;
uint64_t t6728 = t6727.len;
bool t6729 = (v_type_node_ < t6728);
t6730 = t6729;
}
bool v_typed = t6730;
(void)v_typed;
rpps_Type t6732 = rpp_no_type();
rpps_Type v_kind = t6732;
(void)v_kind;
bool t6740 = v_typed;
if (t6740) {
rt_slice t6737 = v_c.f_nodes;
uint64_t t6738 = t6737.len;
bool t6739 = (v_type_node_ < t6738);
t6740 = t6739;
}
if (t6740) {
{
rt_slice t6742 = v_c.f_s;
rt_slice t6744 = v_c.f_nodes;
uint64_t at6746 = rt_index(t6744, v_type_node_, 1704);
rpps_Node t6746 = ((const rpps_Node *)t6744.data)[at6746];
rt_slice t6748 = v_c.f_decls;
rpps_Type t6749 = rpp_read_type(t6742, t6746, t6748);
v_kind = t6749;
}
}
rt_slice t6754 = v_c.f_s;
rpps_Span t6756 = rpp_span_of(v_at);
rt_slice t6757 = rpp_text(t6754, t6756);
rt_slice v_name = t6757;
(void)v_name;
rpps_Member t6766 = {.f_name = v_name, .f_kind = v_kind, .f_typed = v_typed, };
rpps_Member item6767 = t6766;
rt_slice t6767 = rt_push(v_found, &item6767, sizeof item6767);
v_found = t6767;
}
}
uint64_t t6773 = rt_add(v_i, UINT64_C(1), 1709);
v_i = t6773;
}
}
t6778 = v_found;
}
v_out = t6778;
return v_out;
}
rt_slice rpp_type_table(rpps_Ctx v_c) {
rt_slice v_out;
(void)v_out;
rt_slice t6860;
{
rt_slice t6787 = {0, 0, 0};
rt_slice v_found = t6787;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran6858 = false;
rt_num was6858 = 0;
(void)ran6858;
(void)was6858;
int phase6858 = 0;
(void)phase6858;
for (;;) {
goto skip6797;
cond6858: {
rt_slice t6795 = v_c.f_nodes;
uint64_t t6796 = t6795.len;
bool t6797 = (v_i < t6796);
if (!(t6797)) break;
goto body6858;
}
skip6797: ;
goto skip6807;
go6807: {
rt_slice t6800 = v_c.f_nodes;
rt_num t6801 = (rt_num)t6800.len;
bool t6802 = (((rt_num)v_i) <= t6801);
bool t6806 = t6802;
if (t6806) {
bool t6805 = (((rt_num)v_k) <= ((rt_num)v_i));
t6806 = t6805;
}
if (!(t6806)) rt_fail(1721, "loop invariant failed");
goto aft6807;
}
skip6807: ;
goto skip6813;
go6813: {
rt_slice t6809 = v_c.f_nodes;
rt_num t6810 = (rt_num)t6809.len;
rt_num t6812 = rt_csub(t6810, ((rt_num)v_i), 1722);
rt_num now6813 = t6812;
if (phase6858 == 1 && !(was6858 >= 0 && now6813 < was6858)) rt_fail(1720, "loop measure did not decrease");
was6858 = now6813;
if (phase6858 == 1) goto one6858;
goto two6858;
}
skip6813: ;
goto go6807;
aft6807: ;
if (ran6858) { phase6858 = 1; goto go6813; } one6858: ;
goto cond6858;
body6858: ;
phase6858 = 2; goto go6813; two6858: ;
ran6858 = true;
{
rt_slice t6815 = v_c.f_nodes;
uint64_t at6817 = rt_index(t6815, v_i, 1724);
rpps_Node t6817 = ((const rpps_Node *)t6815.data)[at6817];
rpps_Kind t6818 = t6817.f_kind;
bool t6819 = rpp_is_type_decl(t6818);
bool t6825 = t6819;
if (t6825) {
rt_slice t6822 = v_c.f_decls;
uint64_t t6823 = t6822.len;
bool t6824 = (v_k < t6823);
t6825 = t6824;
}
if (t6825) {
{
rt_slice t6827 = v_c.f_decls;
uint64_t at6829 = rt_index(t6827, v_k, 1725);
rpps_TypeDecl t6829 = ((const rpps_TypeDecl *)t6827.data)[at6829];
rpps_TypeDecl v_old = t6829;
(void)v_old;
rt_slice t6833 = rpp_members_of(v_c, v_i);
rt_slice v_members_ = t6833;
(void)v_members_;
rt_slice t6837 = v_old.f_name;
bool t6840 = v_old.f_variants;
rpps_TypeDecl t6844 = {.f_name = t6837, .f_variants = t6840, .f_members = v_members_, };
rpps_TypeDecl item6845 = t6844;
rt_slice t6845 = rt_push(v_found, &item6845, sizeof item6845);
v_found = t6845;
uint64_t t6849 = rt_add(v_k, UINT64_C(1), 1728);
v_k = t6849;
}
}
uint64_t t6855 = rt_add(v_i, UINT64_C(1), 1730);
v_i = t6855;
}
}
t6860 = v_found;
}
v_out = t6860;
return v_out;
}
rpps_Sig rpp_signature(rpps_Ctx v_c, uint64_t v_at) {
rpps_Sig v_out;
(void)v_out;
rt_slice t6870 = v_c.f_nodes;
rt_num t6871 = (rt_num)t6870.len;
bool t6872 = (((rt_num)v_at) < t6871);
if (!(t6872)) rt_fail(1736, "requires failed calling signature");
rpps_Sig t6981;
{
rt_slice t6878 = rpp_kids(v_c, v_at);
rt_slice v_parts = t6878;
(void)v_parts;
rt_slice t6881 = {0, 0, 0};
rt_slice v_params = t6881;
(void)v_params;
rpps_Type t6883 = rpp_no_type();
rpps_Type v_result = t6883;
(void)v_result;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran6964 = false;
rt_num was6964 = 0;
(void)ran6964;
(void)was6964;
int phase6964 = 0;
(void)phase6964;
for (;;) {
goto skip6890;
cond6964: {
uint64_t t6889 = v_parts.len;
bool t6890 = (v_i < t6889);
if (!(t6890)) break;
goto body6964;
}
skip6890: ;
goto skip6895;
go6895: {
rt_num t6893 = (rt_num)v_parts.len;
bool t6894 = (((rt_num)v_i) <= t6893);
if (!(t6894)) rt_fail(1744, "loop invariant failed");
goto aft6895;
}
skip6895: ;
goto skip6900;
go6900: {
rt_num t6897 = (rt_num)v_parts.len;
rt_num t6899 = rt_csub(t6897, ((rt_num)v_i), 1745);
rt_num now6900 = t6899;
if (phase6964 == 1 && !(was6964 >= 0 && now6900 < was6964)) rt_fail(1743, "loop measure did not decrease");
was6964 = now6900;
if (phase6964 == 1) goto one6964;
goto two6964;
}
skip6900: ;
goto go6895;
aft6895: ;
if (ran6964) { phase6964 = 1; goto go6900; } one6964: ;
goto cond6964;
body6964: ;
phase6964 = 2; goto go6900; two6964: ;
ran6964 = true;
{
uint64_t at6903 = rt_index(v_parts, v_i, 1747);
uint64_t t6903 = ((const uint64_t *)v_parts.data)[at6903];
uint64_t v_part = t6903;
(void)v_part;
uint64_t t6908 = rpp_kid(v_c, v_part, UINT64_C(0));
uint64_t v_type_node_ = t6908;
(void)v_type_node_;
rt_slice t6912 = v_c.f_nodes;
uint64_t t6913 = t6912.len;
bool t6914 = (v_part < t6913);
bool t6920 = t6914;
if (t6920) {
rt_slice t6917 = v_c.f_nodes;
uint64_t t6918 = t6917.len;
bool t6919 = (v_type_node_ < t6918);
t6920 = t6919;
}
if (t6920) {
{
rt_slice t6922 = v_c.f_nodes;
uint64_t at6924 = rt_index(t6922, v_part, 1750);
rpps_Node t6924 = ((const rpps_Node *)t6922.data)[at6924];
rpps_Kind t6925 = t6924.f_kind;
if (t6925.tag == rppv_Kind__Param) {
{
rt_slice t6929 = v_c.f_s;
rt_slice t6931 = v_c.f_nodes;
uint64_t at6933 = rt_index(t6931, v_type_node_, 1752);
rpps_Node t6933 = ((const rpps_Node *)t6931.data)[at6933];
rt_slice t6935 = v_c.f_decls;
rpps_Type t6936 = rpp_read_type(t6929, t6933, t6935);
rpps_Type item6937 = t6936;
rt_slice t6937 = rt_push(v_params, &item6937, sizeof item6937);
v_params = t6937;
}
} else if (t6925.tag == rppv_Kind__Result) {
{
rt_slice t6943 = v_c.f_s;
rt_slice t6945 = v_c.f_nodes;
uint64_t at6947 = rt_index(t6945, v_type_node_, 1755);
rpps_Node t6947 = ((const rpps_Node *)t6945.data)[at6947];
rt_slice t6949 = v_c.f_decls;
rpps_Type t6950 = rpp_read_type(t6943, t6947, t6949);
v_result = t6950;
}
} else {
{
}
}
}
}
uint64_t t6961 = rt_add(v_i, UINT64_C(1), 1760);
v_i = t6961;
}
}
rt_slice t6966 = v_c.f_s;
rt_slice t6968 = v_c.f_nodes;
uint64_t at6970 = rt_index(t6968, v_at, 1762);
rpps_Node t6970 = ((const rpps_Node *)t6968.data)[at6970];
rpps_Span t6971 = rpp_span_of(t6970);
rt_slice t6972 = rpp_text(t6966, t6971);
rt_slice v_name = t6972;
(void)v_name;
rpps_Sig t6980 = {.f_name = v_name, .f_params = v_params, .f_result = v_result, };
t6981 = t6980;
}
v_out = t6981;
return v_out;
}
rt_slice rpp_signatures(rpps_Ctx v_c) {
rt_slice v_out;
(void)v_out;
rt_slice t7032;
{
rt_slice t6990 = {0, 0, 0};
rt_slice v_found = t6990;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran7030 = false;
rt_num was7030 = 0;
(void)ran7030;
(void)was7030;
int phase7030 = 0;
(void)phase7030;
for (;;) {
goto skip6998;
cond7030: {
rt_slice t6996 = v_c.f_nodes;
uint64_t t6997 = t6996.len;
bool t6998 = (v_i < t6997);
if (!(t6998)) break;
goto body7030;
}
skip6998: ;
goto skip7004;
go7004: {
rt_slice t7001 = v_c.f_nodes;
rt_num t7002 = (rt_num)t7001.len;
bool t7003 = (((rt_num)v_i) <= t7002);
if (!(t7003)) rt_fail(1772, "loop invariant failed");
goto aft7004;
}
skip7004: ;
goto skip7010;
go7010: {
rt_slice t7006 = v_c.f_nodes;
rt_num t7007 = (rt_num)t7006.len;
rt_num t7009 = rt_csub(t7007, ((rt_num)v_i), 1773);
rt_num now7010 = t7009;
if (phase7030 == 1 && !(was7030 >= 0 && now7010 < was7030)) rt_fail(1771, "loop measure did not decrease");
was7030 = now7010;
if (phase7030 == 1) goto one7030;
goto two7030;
}
skip7010: ;
goto go7004;
aft7004: ;
if (ran7030) { phase7030 = 1; goto go7010; } one7030: ;
goto cond7030;
body7030: ;
phase7030 = 2; goto go7010; two7030: ;
ran7030 = true;
{
rt_slice t7012 = v_c.f_nodes;
uint64_t at7014 = rt_index(t7012, v_i, 1775);
rpps_Node t7014 = ((const rpps_Node *)t7012.data)[at7014];
rpps_Kind t7015 = t7014.f_kind;
bool t7016 = rpp_is_function(t7015);
if (t7016) {
{
rpps_Sig t7020 = rpp_signature(v_c, v_i);
rpps_Sig item7021 = t7020;
rt_slice t7021 = rt_push(v_found, &item7021, sizeof item7021);
v_found = t7021;
}
}
uint64_t t7027 = rt_add(v_i, UINT64_C(1), 1776);
v_i = t7027;
}
}
t7032 = v_found;
}
v_out = t7032;
return v_out;
}
uint64_t rpp_find_sig(rt_slice v_sigs, rt_slice v_name) {
uint64_t v_out;
(void)v_out;
goto skip7044;
go7044: {
rt_num t7042 = (rt_num)v_sigs.len;
bool t7043 = (((rt_num)v_out) <= t7042);
if (!(t7043)) rt_fail(1782, "find_sig broke its promise (ensures)");
goto aft7044;
}
skip7044: ;
uint64_t t7092;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t t7049 = v_sigs.len;
uint64_t v_found = t7049;
(void)v_found;
bool ran7090 = false;
rt_num was7090 = 0;
(void)ran7090;
(void)was7090;
int phase7090 = 0;
(void)phase7090;
for (;;) {
goto skip7054;
cond7090: {
uint64_t t7053 = v_sigs.len;
bool t7054 = (v_i < t7053);
if (!(t7054)) break;
goto body7090;
}
skip7054: ;
goto skip7064;
go7064: {
rt_num t7057 = (rt_num)v_sigs.len;
bool t7058 = (((rt_num)v_i) <= t7057);
bool t7063 = t7058;
if (t7063) {
rt_num t7061 = (rt_num)v_sigs.len;
bool t7062 = (((rt_num)v_found) <= t7061);
t7063 = t7062;
}
if (!(t7063)) rt_fail(1788, "loop invariant failed");
goto aft7064;
}
skip7064: ;
goto skip7069;
go7069: {
rt_num t7066 = (rt_num)v_sigs.len;
rt_num t7068 = rt_csub(t7066, ((rt_num)v_i), 1789);
rt_num now7069 = t7068;
if (phase7090 == 1 && !(was7090 >= 0 && now7069 < was7090)) rt_fail(1787, "loop measure did not decrease");
was7090 = now7069;
if (phase7090 == 1) goto one7090;
goto two7090;
}
skip7069: ;
goto go7064;
aft7064: ;
if (ran7090) { phase7090 = 1; goto go7069; } one7090: ;
goto cond7090;
body7090: ;
phase7090 = 2; goto go7069; two7090: ;
ran7090 = true;
{
uint64_t t7072 = v_sigs.len;
bool t7073 = (v_found == t7072);
bool t7080 = t7073;
if (t7080) {
uint64_t at7076 = rt_index(v_sigs, v_i, 1791);
rpps_Sig t7076 = ((const rpps_Sig *)v_sigs.data)[at7076];
rt_slice t7077 = t7076.f_name;
bool t7079 = rpp_equal(t7077, v_name);
t7080 = t7079;
}
if (t7080) {
{
v_found = v_i;
}
}
uint64_t t7087 = rt_add(v_i, UINT64_C(1), 1792);
v_i = t7087;
}
}
t7092 = v_found;
}
v_out = t7092;
goto go7044;
aft7044: ;
return v_out;
}
uint64_t rpp_find_member(rt_slice v_all, rt_slice v_name) {
uint64_t v_out;
(void)v_out;
goto skip7104;
go7104: {
rt_num t7102 = (rt_num)v_all.len;
bool t7103 = (((rt_num)v_out) <= t7102);
if (!(t7103)) rt_fail(1798, "find_member broke its promise (ensures)");
goto aft7104;
}
skip7104: ;
uint64_t t7147;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t t7109 = v_all.len;
uint64_t v_found = t7109;
(void)v_found;
bool ran7145 = false;
rt_num was7145 = 0;
(void)ran7145;
(void)was7145;
int phase7145 = 0;
(void)phase7145;
for (;;) {
goto skip7114;
cond7145: {
uint64_t t7113 = v_all.len;
bool t7114 = (v_i < t7113);
if (!(t7114)) break;
goto body7145;
}
skip7114: ;
goto skip7124;
go7124: {
rt_num t7117 = (rt_num)v_all.len;
bool t7118 = (((rt_num)v_i) <= t7117);
bool t7123 = t7118;
if (t7123) {
rt_num t7121 = (rt_num)v_all.len;
bool t7122 = (((rt_num)v_found) <= t7121);
t7123 = t7122;
}
if (!(t7123)) rt_fail(1804, "loop invariant failed");
goto aft7124;
}
skip7124: ;
goto skip7129;
go7129: {
rt_num t7126 = (rt_num)v_all.len;
rt_num t7128 = rt_csub(t7126, ((rt_num)v_i), 1805);
rt_num now7129 = t7128;
if (phase7145 == 1 && !(was7145 >= 0 && now7129 < was7145)) rt_fail(1803, "loop measure did not decrease");
was7145 = now7129;
if (phase7145 == 1) goto one7145;
goto two7145;
}
skip7129: ;
goto go7124;
aft7124: ;
if (ran7145) { phase7145 = 1; goto go7129; } one7145: ;
goto cond7145;
body7145: ;
phase7145 = 2; goto go7129; two7145: ;
ran7145 = true;
{
uint64_t at7132 = rt_index(v_all, v_i, 1807);
rpps_Member t7132 = ((const rpps_Member *)v_all.data)[at7132];
rt_slice t7133 = t7132.f_name;
bool t7135 = rpp_equal(t7133, v_name);
if (t7135) {
{
v_found = v_i;
}
}
uint64_t t7142 = rt_add(v_i, UINT64_C(1), 1808);
v_i = t7142;
}
}
t7147 = v_found;
}
v_out = t7147;
goto go7104;
aft7104: ;
return v_out;
}
uint64_t rpp_find_local(rt_slice v_locals, rt_slice v_name, bool v_results) {
uint64_t v_out;
(void)v_out;
goto skip7161;
go7161: {
rt_num t7159 = (rt_num)v_locals.len;
bool t7160 = (((rt_num)v_out) <= t7159);
if (!(t7160)) rt_fail(1815, "find_local broke its promise (ensures)");
goto aft7161;
}
skip7161: ;
uint64_t t7212;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t t7166 = v_locals.len;
uint64_t v_found = t7166;
(void)v_found;
bool ran7210 = false;
rt_num was7210 = 0;
(void)ran7210;
(void)was7210;
int phase7210 = 0;
(void)phase7210;
for (;;) {
goto skip7171;
cond7210: {
uint64_t t7170 = v_locals.len;
bool t7171 = (v_i < t7170);
if (!(t7171)) break;
goto body7210;
}
skip7171: ;
goto skip7181;
go7181: {
rt_num t7174 = (rt_num)v_locals.len;
bool t7175 = (((rt_num)v_i) <= t7174);
bool t7180 = t7175;
if (t7180) {
rt_num t7178 = (rt_num)v_locals.len;
bool t7179 = (((rt_num)v_found) <= t7178);
t7180 = t7179;
}
if (!(t7180)) rt_fail(1821, "loop invariant failed");
goto aft7181;
}
skip7181: ;
goto skip7186;
go7186: {
rt_num t7183 = (rt_num)v_locals.len;
rt_num t7185 = rt_csub(t7183, ((rt_num)v_i), 1822);
rt_num now7186 = t7185;
if (phase7210 == 1 && !(was7210 >= 0 && now7186 < was7210)) rt_fail(1820, "loop measure did not decrease");
was7210 = now7186;
if (phase7210 == 1) goto one7210;
goto two7210;
}
skip7186: ;
goto go7181;
aft7181: ;
if (ran7210) { phase7210 = 1; goto go7186; } one7210: ;
goto cond7210;
body7210: ;
phase7210 = 2; goto go7186; two7210: ;
ran7210 = true;
{
bool t7193 = v_results;
if (!t7193) {
uint64_t at7190 = rt_index(v_locals, v_i, 1824);
rpps_Local t7190 = ((const rpps_Local *)v_locals.data)[at7190];
bool t7191 = t7190.f_result;
bool t7192 = !(t7191);
t7193 = t7192;
}
bool t7200 = t7193;
if (t7200) {
uint64_t at7196 = rt_index(v_locals, v_i, 1824);
rpps_Local t7196 = ((const rpps_Local *)v_locals.data)[at7196];
rt_slice t7197 = t7196.f_name;
bool t7199 = rpp_equal(t7197, v_name);
t7200 = t7199;
}
if (t7200) {
{
v_found = v_i;
}
}
uint64_t t7207 = rt_add(v_i, UINT64_C(1), 1825);
v_i = t7207;
}
}
t7212 = v_found;
}
v_out = t7212;
goto go7161;
aft7161: ;
return v_out;
}
rpps_Type rpp_of(rt_slice v_types, uint64_t v_i) {
rpps_Type v_out;
(void)v_out;
rpps_Type t7232;
{
rpps_Type t7231;
uint64_t t7223 = v_types.len;
bool t7224 = (v_i < t7223);
if (t7224) {
rpps_Type t7228;
{
uint64_t at7227 = rt_index(v_types, v_i, 1834);
rpps_Type t7227 = ((const rpps_Type *)v_types.data)[at7227];
t7228 = t7227;
}
t7231 = t7228;
} else {
rpps_Type t7230;
{
rpps_Type t7229 = rpp_bad_type();
t7230 = t7229;
}
t7231 = t7230;
}
t7232 = t7231;
}
v_out = t7232;
return v_out;
}
rpps_Got rpp_type_binary(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t7385;
{
rt_slice t7248 = rpp_node_text(v_c, v_i);
rt_slice v_op = t7248;
(void)v_op;
uint64_t t7253 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_left = t7253;
(void)v_left;
uint64_t t7258 = rpp_kid(v_c, v_i, UINT64_C(1));
uint64_t v_right = t7258;
(void)v_right;
rpps_Type t7262 = rpp_of(v_types, v_left);
rpps_Type v_a = t7262;
(void)v_a;
rpps_Type t7266 = rpp_of(v_types, v_right);
rpps_Type v_b = t7266;
(void)v_b;
uint64_t t7270 = rpp_where_is(v_c, v_left);
uint64_t v_at_left = t7270;
(void)v_at_left;
uint64_t t7274 = rpp_where_is(v_c, v_right);
uint64_t v_at_right = t7274;
(void)v_at_right;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t7278 = rpp_bool_type();
rpps_Type v_kind = t7278;
(void)v_kind;
rt_slice t7281 = {s7281, 2, 0};
bool t7282 = rpp_equal(v_op, t7281);
bool t7286 = t7282;
if (!t7286) {
rt_slice t7284 = {s7284, 2, 0};
bool t7285 = rpp_equal(v_op, t7284);
t7286 = t7285;
}
if (t7286) {
{
rpps_Type t7290 = rpp_bool_type();
rt_slice t7292 = rpp_expect_type(v_c, v_at_left, v_a, t7290, v_issues);
v_issues = t7292;
rpps_Type t7297 = rpp_bool_type();
rt_slice t7299 = rpp_expect_type(v_c, v_at_right, v_b, t7297, v_issues);
v_issues = t7299;
}
} else {
{
rt_slice t7303 = {s7303, 2, 0};
bool t7304 = rpp_equal(v_op, t7303);
bool t7308 = t7304;
if (!t7308) {
rt_slice t7306 = {s7306, 2, 0};
bool t7307 = rpp_equal(v_op, t7306);
t7308 = t7307;
}
if (t7308) {
{
uint64_t t7310 = v_a.f_depth;
bool t7312 = (t7310 > UINT64_C(0));
bool t7322 = t7312;
if (!t7322) {
uint64_t t7314 = v_a.f_base;
bool t7316 = (t7314 >= UINT64_C(2));
bool t7321 = t7316;
if (t7321) {
uint64_t t7318 = v_a.f_base;
bool t7320 = (t7318 < UINT64_C(1000000));
t7321 = t7320;
}
t7322 = t7321;
}
if (t7322) {
{
rt_slice t7325 = {s7325, 38, 0};
rt_slice t7326 = rpp_note(v_issues, v_at_left, t7325);
v_issues = t7326;
}
} else {
{
rt_slice t7334 = rpp_expect_type(v_c, v_at_right, v_b, v_a, v_issues);
v_issues = t7334;
}
}
}
} else {
{
rpps_Type t7342 = rpp_u64_type();
rt_slice t7344 = rpp_expect_type(v_c, v_at_left, v_a, t7342, v_issues);
v_issues = t7344;
rpps_Type t7349 = rpp_u64_type();
rt_slice t7351 = rpp_expect_type(v_c, v_at_right, v_b, t7349, v_issues);
v_issues = t7351;
rt_slice t7354 = {s7354, 1, 0};
bool t7355 = rpp_equal(v_op, t7354);
bool t7359 = t7355;
if (!t7359) {
rt_slice t7357 = {s7357, 1, 0};
bool t7358 = rpp_equal(v_op, t7357);
t7359 = t7358;
}
bool t7363 = t7359;
if (!t7363) {
rt_slice t7361 = {s7361, 1, 0};
bool t7362 = rpp_equal(v_op, t7361);
t7363 = t7362;
}
bool t7367 = t7363;
if (!t7367) {
rt_slice t7365 = {s7365, 1, 0};
bool t7366 = rpp_equal(v_op, t7365);
t7367 = t7366;
}
bool t7371 = t7367;
if (!t7371) {
rt_slice t7369 = {s7369, 1, 0};
bool t7370 = rpp_equal(v_op, t7369);
t7371 = t7370;
}
if (t7371) {
{
rpps_Type t7372 = rpp_u64_type();
v_kind = t7372;
}
}
}
}
}
}
rpps_Got t7384 = {.f_kind = v_kind, .f_issues = v_issues, };
t7385 = t7384;
}
v_out = t7385;
return v_out;
}
rpps_Got rpp_type_builtin(rpps_Ctx v_c, uint64_t v_i, rt_slice v_name, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t7554;
{
uint64_t t7404 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_first_arg = t7404;
(void)v_first_arg;
rpps_Type t7408 = rpp_of(v_types, v_first_arg);
rpps_Type v_a = t7408;
(void)v_a;
uint64_t t7414 = rpp_kid(v_c, v_i, UINT64_C(1));
rpps_Type t7415 = rpp_of(v_types, t7414);
rpps_Type v_b = t7415;
(void)v_b;
uint64_t t7419 = rpp_where_is(v_c, v_first_arg);
uint64_t v_at = t7419;
(void)v_at;
rpps_Type t7421 = rpp_u64_type();
rpps_Type t7422 = rpp_list_of(t7421);
rpps_Type v_text_type = t7422;
(void)v_text_type;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t7426 = rpp_bool_type();
rpps_Type v_kind = t7426;
(void)v_kind;
rt_slice t7429 = {s7429, 3, 0};
bool t7430 = rpp_equal(v_name, t7429);
bool t7434 = t7430;
if (!t7434) {
rt_slice t7432 = {s7432, 3, 0};
bool t7433 = rpp_equal(v_name, t7432);
t7434 = t7433;
}
bool t7438 = t7434;
if (!t7438) {
rt_slice t7436 = {s7436, 4, 0};
bool t7437 = rpp_equal(v_name, t7436);
t7438 = t7437;
}
if (t7438) {
{
uint64_t t7440 = v_a.f_depth;
bool t7442 = (t7440 == UINT64_C(0));
bool t7447 = t7442;
if (t7447) {
uint64_t t7444 = v_a.f_base;
bool t7446 = (t7444 != UINT64_C(1000002));
t7447 = t7446;
}
if (t7447) {
{
rt_slice t7450 = {s7450, 15, 0};
rt_slice t7451 = rpp_note(v_issues, v_at, t7450);
v_issues = t7451;
}
}
rt_slice t7456 = {s7456, 3, 0};
bool t7457 = rpp_equal(v_name, t7456);
if (t7457) {
{
rpps_Type t7458 = rpp_u64_type();
v_kind = t7458;
}
} else {
{
rt_slice t7462 = {s7462, 3, 0};
bool t7463 = rpp_equal(v_name, t7462);
if (t7463) {
{
uint64_t t7465 = v_a.f_base;
bool t7467 = (t7465 == UINT64_C(1000001));
if (t7467) {
{
rt_slice t7470 = {s7470, 35, 0};
rt_slice t7471 = rpp_note(v_issues, v_at, t7470);
v_issues = t7471;
}
}
v_kind = v_a;
}
} else {
{
uint64_t t7479 = v_a.f_base;
bool t7481 = (t7479 == UINT64_C(1000001));
if (t7481) {
{
uint64_t t7483 = v_b.f_base;
bool t7485 = (t7483 == UINT64_C(1000000));
bool t7490 = t7485;
if (!t7490) {
uint64_t t7487 = v_b.f_base;
bool t7489 = (t7487 == UINT64_C(1000001));
t7490 = t7489;
}
if (t7490) {
{
rt_slice t7493 = {s7493, 32, 0};
rt_slice t7494 = rpp_note(v_issues, v_at, t7493);
v_issues = t7494;
}
}
rpps_Type t7499 = rpp_list_of(v_b);
v_kind = t7499;
}
} else {
{
rpps_Type t7506 = rpp_item_of(v_a);
rt_slice t7508 = rpp_expect_type(v_c, v_at, v_b, t7506, v_issues);
v_issues = t7508;
v_kind = v_a;
}
}
}
}
}
}
}
} else {
{
rt_slice t7524 = rpp_expect_type(v_c, v_at, v_a, v_text_type, v_issues);
v_issues = t7524;
rt_slice t7527 = {s7527, 9, 0};
bool t7528 = rpp_equal(v_name, t7527);
if (t7528) {
{
rpps_Type t7530 = rpp_list_of(v_text_type);
v_kind = t7530;
}
} else {
{
rt_slice t7534 = {s7534, 10, 0};
bool t7535 = rpp_equal(v_name, t7534);
if (t7535) {
{
rt_slice t7541 = rpp_expect_type(v_c, v_at, v_b, v_text_type, v_issues);
v_issues = t7541;
}
}
}
}
}
}
rpps_Got t7553 = {.f_kind = v_kind, .f_issues = v_issues, };
t7554 = t7553;
}
v_out = t7554;
return v_out;
}
rpps_Got rpp_type_call(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t7690;
{
rt_slice t7570 = rpp_node_text(v_c, v_i);
rt_slice v_name = t7570;
(void)v_name;
rt_slice t7574 = rpp_kids(v_c, v_i);
rt_slice v_args = t7574;
(void)v_args;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t7578 = rpp_bad_type();
rpps_Type v_kind = t7578;
(void)v_kind;
rt_slice t7581 = {s7581, 3, 0};
bool t7582 = rpp_equal(v_name, t7581);
bool t7586 = t7582;
if (!t7586) {
rt_slice t7584 = {s7584, 3, 0};
bool t7585 = rpp_equal(v_name, t7584);
t7586 = t7585;
}
bool t7590 = t7586;
if (!t7590) {
rt_slice t7588 = {s7588, 4, 0};
bool t7589 = rpp_equal(v_name, t7588);
t7590 = t7589;
}
bool t7594 = t7590;
if (!t7594) {
rt_slice t7592 = {s7592, 9, 0};
bool t7593 = rpp_equal(v_name, t7592);
t7594 = t7593;
}
bool t7598 = t7594;
if (!t7598) {
rt_slice t7596 = {s7596, 10, 0};
bool t7597 = rpp_equal(v_name, t7596);
t7598 = t7597;
}
bool t7602 = t7598;
if (!t7602) {
rt_slice t7600 = {s7600, 5, 0};
bool t7601 = rpp_equal(v_name, t7600);
t7602 = t7601;
}
if (t7602) {
{
rpps_Got t7608 = rpp_type_builtin(v_c, v_i, v_name, v_types, v_issues);
rpps_Got v_got = t7608;
(void)v_got;
rpps_Type t7611 = v_got.f_kind;
v_kind = t7611;
rt_slice t7614 = v_got.f_issues;
v_issues = t7614;
}
} else {
{
rt_slice t7618 = v_c.f_sigs;
uint64_t t7620 = rpp_find_sig(t7618, v_name);
uint64_t v_k = t7620;
(void)v_k;
rt_slice t7624 = v_c.f_sigs;
uint64_t t7625 = t7624.len;
bool t7626 = (v_k < t7625);
if (t7626) {
{
rt_slice t7628 = v_c.f_sigs;
uint64_t at7630 = rt_index(t7628, v_k, 1928);
rpps_Sig t7630 = ((const rpps_Sig *)t7628.data)[at7630];
rpps_Sig v_sig = t7630;
(void)v_sig;
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran7677 = false;
rt_num was7677 = 0;
(void)ran7677;
(void)was7677;
int phase7677 = 0;
(void)phase7677;
for (;;) {
goto skip7643;
cond7677: {
uint64_t t7636 = v_args.len;
bool t7637 = (v_j < t7636);
bool t7643 = t7637;
if (t7643) {
rt_slice t7640 = v_sig.f_params;
uint64_t t7641 = t7640.len;
bool t7642 = (v_j < t7641);
t7643 = t7642;
}
if (!(t7643)) break;
goto body7677;
}
skip7643: ;
goto skip7648;
go7648: {
rt_num t7646 = (rt_num)v_args.len;
bool t7647 = (((rt_num)v_j) <= t7646);
if (!(t7647)) rt_fail(1931, "loop invariant failed");
goto aft7648;
}
skip7648: ;
goto skip7653;
go7653: {
rt_num t7650 = (rt_num)v_args.len;
rt_num t7652 = rt_csub(t7650, ((rt_num)v_j), 1932);
rt_num now7653 = t7652;
if (phase7677 == 1 && !(was7677 >= 0 && now7653 < was7677)) rt_fail(1930, "loop measure did not decrease");
was7677 = now7653;
if (phase7677 == 1) goto one7677;
goto two7677;
}
skip7653: ;
goto go7648;
aft7648: ;
if (ran7677) { phase7677 = 1; goto go7653; } one7677: ;
goto cond7677;
body7677: ;
phase7677 = 2; goto go7653; two7677: ;
ran7677 = true;
{
uint64_t at7656 = rt_index(v_args, v_j, 1934);
uint64_t t7656 = ((const uint64_t *)v_args.data)[at7656];
uint64_t v_arg = t7656;
(void)v_arg;
uint64_t t7661 = rpp_where_is(v_c, v_arg);
rpps_Type t7664 = rpp_of(v_types, v_arg);
rt_slice t7666 = v_sig.f_params;
uint64_t at7668 = rt_index(t7666, v_j, 1935);
rpps_Type t7668 = ((const rpps_Type *)t7666.data)[at7668];
rt_slice t7670 = rpp_expect_type(v_c, t7661, t7664, t7668, v_issues);
v_issues = t7670;
uint64_t t7674 = rt_add(v_j, UINT64_C(1), 1936);
v_j = t7674;
}
}
rpps_Type t7679 = v_sig.f_result;
v_kind = t7679;
}
}
}
}
rpps_Got t7689 = {.f_kind = v_kind, .f_issues = v_issues, };
t7690 = t7689;
}
v_out = t7690;
return v_out;
}
rpps_Got rpp_type_array(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t7786;
{
rt_slice t7706 = rpp_kids(v_c, v_i);
rt_slice v_items_ = t7706;
(void)v_items_;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t7714 = {.f_base = UINT64_C(1000001), .f_depth = UINT64_C(1), };
rpps_Type v_kind = t7714;
(void)v_kind;
uint64_t t7717 = v_items_.len;
bool t7719 = (t7717 > UINT64_C(0));
if (t7719) {
{
uint64_t at7723 = rt_index(v_items_, UINT64_C(0), 1951);
uint64_t t7723 = ((const uint64_t *)v_items_.data)[at7723];
rpps_Type t7724 = rpp_of(v_types, t7723);
rpps_Type v_head = t7724;
(void)v_head;
uint64_t t7727 = v_head.f_base;
bool t7729 = (t7727 == UINT64_C(1000000));
bool t7734 = t7729;
if (!t7734) {
uint64_t t7731 = v_head.f_base;
bool t7733 = (t7731 == UINT64_C(1000001));
t7734 = t7733;
}
if (t7734) {
{
uint64_t t7738 = rpp_where_is(v_c, v_i);
rt_slice t7739 = {s7739, 32, 0};
rt_slice t7740 = rpp_note(v_issues, t7738, t7739);
v_issues = t7740;
}
}
uint64_t v_j = UINT64_C(1);
(void)v_j;
bool ran7775 = false;
rt_num was7775 = 0;
(void)ran7775;
(void)was7775;
int phase7775 = 0;
(void)phase7775;
for (;;) {
goto skip7749;
cond7775: {
uint64_t t7748 = v_items_.len;
bool t7749 = (v_j < t7748);
if (!(t7749)) break;
goto body7775;
}
skip7749: ;
goto skip7754;
go7754: {
rt_num t7751 = (rt_num)v_items_.len;
rt_num t7753 = rt_csub(t7751, ((rt_num)v_j), 1957);
rt_num now7754 = t7753;
if (phase7775 == 1 && !(was7775 >= 0 && now7754 < was7775)) rt_fail(1956, "loop measure did not decrease");
was7775 = now7754;
if (phase7775 == 1) goto one7775;
goto two7775;
}
skip7754: ;
if (ran7775) { phase7775 = 1; goto go7754; } one7775: ;
goto cond7775;
body7775: ;
phase7775 = 2; goto go7754; two7775: ;
ran7775 = true;
{
uint64_t at7757 = rt_index(v_items_, v_j, 1959);
uint64_t t7757 = ((const uint64_t *)v_items_.data)[at7757];
uint64_t v_item = t7757;
(void)v_item;
uint64_t t7762 = rpp_where_is(v_c, v_item);
rpps_Type t7765 = rpp_of(v_types, v_item);
rt_slice t7768 = rpp_expect_type(v_c, t7762, t7765, v_head, v_issues);
v_issues = t7768;
uint64_t t7772 = rt_add(v_j, UINT64_C(1), 1961);
v_j = t7772;
}
}
rpps_Type t7777 = rpp_list_of(v_head);
v_kind = t7777;
}
}
rpps_Got t7785 = {.f_kind = v_kind, .f_issues = v_issues, };
t7786 = t7785;
}
v_out = t7786;
return v_out;
}
rpps_Got rpp_type_index(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t7867;
{
uint64_t t7804 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t7805 = rpp_of(v_types, t7804);
rpps_Type v_base = t7805;
(void)v_base;
uint64_t t7810 = rpp_kid(v_c, v_i, UINT64_C(1));
uint64_t v_at = t7810;
(void)v_at;
uint64_t t7815 = rpp_where_is(v_c, v_at);
rpps_Type t7818 = rpp_of(v_types, v_at);
rpps_Type t7819 = rpp_u64_type();
rt_slice t7821 = rpp_expect_type(v_c, t7815, t7818, t7819, v_found);
rt_slice v_issues = t7821;
(void)v_issues;
rpps_Type t7823 = rpp_bad_type();
rpps_Type v_kind = t7823;
(void)v_kind;
uint64_t t7826 = v_base.f_base;
bool t7828 = (t7826 == UINT64_C(1000001));
if (t7828) {
{
uint64_t t7832 = rpp_where_is(v_c, v_i);
rt_slice t7833 = {s7833, 33, 0};
rt_slice t7834 = rpp_note(v_issues, t7832, t7833);
v_issues = t7834;
}
} else {
{
uint64_t t7838 = v_base.f_depth;
bool t7840 = (t7838 > UINT64_C(0));
if (t7840) {
{
rpps_Type t7842 = rpp_item_of(v_base);
v_kind = t7842;
}
} else {
{
uint64_t t7846 = v_base.f_base;
bool t7848 = (t7846 != UINT64_C(1000002));
if (t7848) {
{
uint64_t t7852 = rpp_where_is(v_c, v_i);
rt_slice t7853 = {s7853, 15, 0};
rt_slice t7854 = rpp_note(v_issues, t7852, t7853);
v_issues = t7854;
}
}
}
}
}
}
rpps_Got t7866 = {.f_kind = v_kind, .f_issues = v_issues, };
t7867 = t7866;
}
v_out = t7867;
return v_out;
}
uint64_t rpp_decl_of(rpps_Ctx v_c, rpps_Type v_t) {
uint64_t v_out;
(void)v_out;
goto skip7880;
go7880: {
rt_slice t7877 = v_c.f_decls;
rt_num t7878 = (rt_num)t7877.len;
bool t7879 = (((rt_num)v_out) <= t7878);
if (!(t7879)) rt_fail(1987, "decl_of broke its promise (ensures)");
goto aft7880;
}
skip7880: ;
uint64_t t7910;
{
uint64_t t7909;
uint64_t t7883 = v_t.f_depth;
bool t7885 = (t7883 == UINT64_C(0));
bool t7890 = t7885;
if (t7890) {
uint64_t t7887 = v_t.f_base;
bool t7889 = (t7887 >= UINT64_C(2));
t7890 = t7889;
}
bool t7899 = t7890;
if (t7899) {
uint64_t t7892 = v_t.f_base;
uint64_t t7894 = rt_sub(t7892, UINT64_C(2), 1990);
rt_slice t7896 = v_c.f_decls;
uint64_t t7897 = t7896.len;
bool t7898 = (t7894 < t7897);
t7899 = t7898;
}
if (t7899) {
uint64_t t7904;
{
uint64_t t7901 = v_t.f_base;
uint64_t t7903 = rt_sub(t7901, UINT64_C(2), 1991);
t7904 = t7903;
}
t7909 = t7904;
} else {
uint64_t t7908;
{
rt_slice t7906 = v_c.f_decls;
uint64_t t7907 = t7906.len;
t7908 = t7907;
}
t7909 = t7908;
}
t7910 = t7909;
}
v_out = t7910;
goto go7880;
aft7880: ;
return v_out;
}
rpps_Got rpp_type_field(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8004;
{
uint64_t t7928 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t7929 = rpp_of(v_types, t7928);
rpps_Type v_base = t7929;
(void)v_base;
uint64_t t7933 = rpp_decl_of(v_c, v_base);
uint64_t v_k = t7933;
(void)v_k;
rt_slice t7937 = rpp_node_text(v_c, v_i);
rt_slice v_name = t7937;
(void)v_name;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t7941 = rpp_bad_type();
rpps_Type v_kind = t7941;
(void)v_kind;
bool v_known = false;
(void)v_known;
rt_slice t7947 = v_c.f_decls;
uint64_t t7948 = t7947.len;
bool t7949 = (v_k < t7948);
if (t7949) {
{
rt_slice t7951 = v_c.f_decls;
uint64_t at7953 = rt_index(t7951, v_k, 2007);
rpps_TypeDecl t7953 = ((const rpps_TypeDecl *)t7951.data)[at7953];
rpps_TypeDecl v_decl = t7953;
(void)v_decl;
rt_slice t7956 = v_decl.f_members;
uint64_t t7958 = rpp_find_member(t7956, v_name);
uint64_t v_m = t7958;
(void)v_m;
bool t7961 = v_decl.f_variants;
bool t7962 = !(t7961);
bool t7968 = t7962;
if (t7968) {
rt_slice t7965 = v_decl.f_members;
uint64_t t7966 = t7965.len;
bool t7967 = (v_m < t7966);
t7968 = t7967;
}
if (t7968) {
{
rt_slice t7970 = v_decl.f_members;
uint64_t at7972 = rt_index(t7970, v_m, 2010);
rpps_Member t7972 = ((const rpps_Member *)t7970.data)[at7972];
rpps_Type t7973 = t7972.f_kind;
v_kind = t7973;
v_known = true;
}
}
}
}
bool t7982 = !(v_known);
bool t7987 = t7982;
if (t7987) {
uint64_t t7984 = v_base.f_base;
bool t7986 = (t7984 != UINT64_C(1000002));
t7987 = t7986;
}
if (t7987) {
{
uint64_t t7991 = rpp_where_is(v_c, v_i);
rt_slice t7992 = {s7992, 18, 0};
rt_slice t7994 = rpp_join(t7992, v_name);
rt_slice t7995 = rpp_note(v_issues, t7991, t7994);
v_issues = t7995;
}
}
rpps_Got t8003 = {.f_kind = v_kind, .f_issues = v_issues, };
t8004 = t8003;
}
v_out = t8004;
return v_out;
}
rpps_Got rpp_type_struct(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8182;
{
rt_slice t8020 = rpp_node_text(v_c, v_i);
rt_slice v_name = t8020;
(void)v_name;
rt_slice t8023 = v_c.f_decls;
uint64_t t8025 = rpp_find_type(t8023, v_name);
uint64_t v_k = t8025;
(void)v_k;
rt_slice t8029 = rpp_kids(v_c, v_i);
rt_slice v_inits = t8029;
(void)v_inits;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t8033 = rpp_bad_type();
rpps_Type v_kind = t8033;
(void)v_kind;
rt_slice t8037 = v_c.f_decls;
uint64_t t8038 = t8037.len;
bool t8039 = (v_k < t8038);
bool t8043 = t8039;
if (t8043) {
bool t8042 = (v_k < UINT64_C(1000));
t8043 = t8042;
}
if (t8043) {
{
rt_slice t8045 = v_c.f_decls;
uint64_t at8047 = rt_index(t8045, v_k, 2029);
rpps_TypeDecl t8047 = ((const rpps_TypeDecl *)t8045.data)[at8047];
rpps_TypeDecl v_decl = t8047;
(void)v_decl;
uint64_t t8051 = rt_add(v_k, UINT64_C(2), 2030);
rpps_Type t8052 = rpp_plain(t8051);
v_kind = t8052;
rt_slice t8055 = {0, 0, 0};
rt_slice v_given = t8055;
(void)v_given;
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran8117 = false;
rt_num was8117 = 0;
(void)ran8117;
(void)was8117;
int phase8117 = 0;
(void)phase8117;
for (;;) {
goto skip8062;
cond8117: {
uint64_t t8061 = v_inits.len;
bool t8062 = (v_j < t8061);
if (!(t8062)) break;
goto body8117;
}
skip8062: ;
goto skip8067;
go8067: {
rt_num t8065 = (rt_num)v_inits.len;
bool t8066 = (((rt_num)v_j) <= t8065);
if (!(t8066)) rt_fail(2034, "loop invariant failed");
goto aft8067;
}
skip8067: ;
goto skip8072;
go8072: {
rt_num t8069 = (rt_num)v_inits.len;
rt_num t8071 = rt_csub(t8069, ((rt_num)v_j), 2035);
rt_num now8072 = t8071;
if (phase8117 == 1 && !(was8117 >= 0 && now8072 < was8117)) rt_fail(2033, "loop measure did not decrease");
was8117 = now8072;
if (phase8117 == 1) goto one8117;
goto two8117;
}
skip8072: ;
goto go8067;
aft8067: ;
if (ran8117) { phase8117 = 1; goto go8072; } one8117: ;
goto cond8117;
body8117: ;
phase8117 = 2; goto go8072; two8117: ;
ran8117 = true;
{
uint64_t at8075 = rt_index(v_inits, v_j, 2037);
uint64_t t8075 = ((const uint64_t *)v_inits.data)[at8075];
uint64_t v_init = t8075;
(void)v_init;
rt_slice t8079 = rpp_node_text(v_c, v_init);
rt_slice v_field = t8079;
(void)v_field;
rt_slice item8083 = v_field;
rt_slice t8083 = rt_push(v_given, &item8083, sizeof item8083);
v_given = t8083;
rt_slice t8086 = v_decl.f_members;
uint64_t t8088 = rpp_find_member(t8086, v_field);
uint64_t v_m = t8088;
(void)v_m;
rt_slice t8092 = v_decl.f_members;
uint64_t t8093 = t8092.len;
bool t8094 = (v_m < t8093);
if (t8094) {
{
uint64_t t8098 = rpp_where_is(v_c, v_init);
rpps_Type t8101 = rpp_of(v_types, v_init);
rt_slice t8103 = v_decl.f_members;
uint64_t at8105 = rt_index(t8103, v_m, 2042);
rpps_Member t8105 = ((const rpps_Member *)t8103.data)[at8105];
rpps_Type t8106 = t8105.f_kind;
rt_slice t8108 = rpp_expect_type(v_c, t8098, t8101, t8106, v_issues);
v_issues = t8108;
}
}
uint64_t t8114 = rt_add(v_j, UINT64_C(1), 2044);
v_j = t8114;
}
}
uint64_t t8119 = v_given.len;
rt_slice t8121 = v_decl.f_members;
uint64_t t8122 = t8121.len;
bool t8123 = (t8119 == t8122);
bool v_complete = t8123;
(void)v_complete;
uint64_t v_m2 = UINT64_C(0);
(void)v_m2;
bool ran8161 = false;
rt_num was8161 = 0;
(void)ran8161;
(void)was8161;
int phase8161 = 0;
(void)phase8161;
for (;;) {
goto skip8131;
cond8161: {
rt_slice t8129 = v_decl.f_members;
uint64_t t8130 = t8129.len;
bool t8131 = (v_m2 < t8130);
if (!(t8131)) break;
goto body8161;
}
skip8131: ;
goto skip8137;
go8137: {
rt_slice t8134 = v_decl.f_members;
rt_num t8135 = (rt_num)t8134.len;
bool t8136 = (((rt_num)v_m2) <= t8135);
if (!(t8136)) rt_fail(2049, "loop invariant failed");
goto aft8137;
}
skip8137: ;
goto skip8143;
go8143: {
rt_slice t8139 = v_decl.f_members;
rt_num t8140 = (rt_num)t8139.len;
rt_num t8142 = rt_csub(t8140, ((rt_num)v_m2), 2050);
rt_num now8143 = t8142;
if (phase8161 == 1 && !(was8161 >= 0 && now8143 < was8161)) rt_fail(2048, "loop measure did not decrease");
was8161 = now8143;
if (phase8161 == 1) goto one8161;
goto two8161;
}
skip8143: ;
goto go8137;
aft8137: ;
if (ran8161) { phase8161 = 1; goto go8143; } one8161: ;
goto cond8161;
body8161: ;
phase8161 = 2; goto go8143; two8161: ;
ran8161 = true;
{
rt_slice t8146 = v_decl.f_members;
uint64_t at8148 = rt_index(t8146, v_m2, 2052);
rpps_Member t8148 = ((const rpps_Member *)t8146.data)[at8148];
rt_slice t8149 = t8148.f_name;
bool t8150 = rpp_listed(v_given, t8149);
bool t8151 = !(t8150);
if (t8151) {
{
v_complete = false;
}
}
uint64_t t8158 = rt_add(v_m2, UINT64_C(1), 2053);
v_m2 = t8158;
}
}
bool t8163 = !(v_complete);
if (t8163) {
{
uint64_t t8167 = rpp_where_is(v_c, v_i);
rt_slice t8169 = {s8169, 30, 0};
rt_slice t8170 = rpp_join(v_name, t8169);
rt_slice t8171 = rpp_note(v_issues, t8167, t8170);
v_issues = t8171;
}
}
}
}
rpps_Got t8181 = {.f_kind = v_kind, .f_issues = v_issues, };
t8182 = t8181;
}
v_out = t8182;
return v_out;
}
rpps_Got rpp_type_variant(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8321;
{
rt_slice t8198 = rpp_node_text(v_c, v_i);
rt_slice v_name = t8198;
(void)v_name;
rt_slice t8201 = v_c.f_decls;
uint64_t t8203 = rpp_find_type(t8201, v_name);
uint64_t v_k = t8203;
(void)v_k;
uint64_t t8209 = rpp_kid(v_c, v_i, UINT64_C(0));
rt_slice t8210 = rpp_node_text(v_c, t8209);
rt_slice v_label = t8210;
(void)v_label;
uint64_t t8215 = rpp_kid(v_c, v_i, UINT64_C(1));
uint64_t v_payload = t8215;
(void)v_payload;
rt_slice t8219 = v_c.f_nodes;
uint64_t t8220 = t8219.len;
bool t8221 = (v_payload < t8220);
bool v_given = t8221;
(void)v_given;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t8225 = rpp_bad_type();
rpps_Type v_kind = t8225;
(void)v_kind;
bool v_known = false;
(void)v_known;
rt_slice t8231 = v_c.f_decls;
uint64_t t8232 = t8231.len;
bool t8233 = (v_k < t8232);
bool t8237 = t8233;
if (t8237) {
bool t8236 = (v_k < UINT64_C(1000));
t8237 = t8236;
}
if (t8237) {
{
rt_slice t8239 = v_c.f_decls;
uint64_t at8241 = rt_index(t8239, v_k, 2074);
rpps_TypeDecl t8241 = ((const rpps_TypeDecl *)t8239.data)[at8241];
rpps_TypeDecl v_decl = t8241;
(void)v_decl;
rt_slice t8244 = v_decl.f_members;
uint64_t t8246 = rpp_find_member(t8244, v_label);
uint64_t v_m = t8246;
(void)v_m;
bool t8249 = v_decl.f_variants;
bool t8255 = t8249;
if (t8255) {
rt_slice t8252 = v_decl.f_members;
uint64_t t8253 = t8252.len;
bool t8254 = (v_m < t8253);
t8255 = t8254;
}
if (t8255) {
{
v_known = true;
uint64_t t8260 = rt_add(v_k, UINT64_C(2), 2078);
rpps_Type t8261 = rpp_plain(t8260);
v_kind = t8261;
rt_slice t8264 = v_decl.f_members;
uint64_t at8266 = rt_index(t8264, v_m, 2079);
rpps_Member t8266 = ((const rpps_Member *)t8264.data)[at8266];
rpps_Member v_member_ = t8266;
(void)v_member_;
bool t8269 = v_member_.f_typed;
bool t8271 = (t8269 != v_given);
if (t8271) {
{
uint64_t t8275 = rpp_where_is(v_c, v_i);
rt_slice t8276 = {s8276, 27, 0};
rt_slice t8278 = rpp_join(t8276, v_label);
rt_slice t8279 = rpp_note(v_issues, t8275, t8278);
v_issues = t8279;
}
} else {
{
if (v_given) {
{
uint64_t t8286 = rpp_where_is(v_c, v_payload);
rpps_Type t8289 = rpp_of(v_types, v_payload);
rpps_Type t8291 = v_member_.f_kind;
rt_slice t8293 = rpp_expect_type(v_c, t8286, t8289, t8291, v_issues);
v_issues = t8293;
}
}
}
}
}
}
}
}
bool t8304 = !(v_known);
if (t8304) {
{
uint64_t t8308 = rpp_where_is(v_c, v_i);
rt_slice t8309 = {s8309, 20, 0};
rt_slice t8311 = rpp_join(t8309, v_label);
rt_slice t8312 = rpp_note(v_issues, t8308, t8311);
v_issues = t8312;
}
}
rpps_Got t8320 = {.f_kind = v_kind, .f_issues = v_issues, };
t8321 = t8320;
}
v_out = t8321;
return v_out;
}
rpps_Got rpp_either(rpps_Ctx v_c, uint64_t v_at, rpps_Type v_a, rpps_Type v_b, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8374;
{
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type v_kind = v_a;
(void)v_kind;
uint64_t t8342 = v_a.f_base;
bool t8344 = (t8342 == UINT64_C(1000001));
bool t8349 = t8344;
if (!t8349) {
uint64_t t8346 = v_a.f_base;
bool t8348 = (t8346 == UINT64_C(1000002));
t8349 = t8348;
}
if (t8349) {
{
v_kind = v_b;
rt_slice t8357 = rpp_expect_type(v_c, v_at, v_a, v_b, v_issues);
v_issues = t8357;
}
} else {
{
rt_slice t8365 = rpp_expect_type(v_c, v_at, v_b, v_a, v_issues);
v_issues = t8365;
}
}
rpps_Got t8373 = {.f_kind = v_kind, .f_issues = v_issues, };
t8374 = t8373;
}
v_out = t8374;
return v_out;
}
rpps_Got rpp_type_if(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, bool v_statement_, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8488;
{
uint64_t t8393 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_test = t8393;
(void)v_test;
uint64_t t8398 = rpp_kid(v_c, v_i, UINT64_C(1));
uint64_t v_then = t8398;
(void)v_then;
uint64_t t8403 = rpp_kid(v_c, v_i, UINT64_C(2));
uint64_t v_other = t8403;
(void)v_other;
uint64_t t8408 = rpp_where_is(v_c, v_test);
rpps_Type t8411 = rpp_of(v_types, v_test);
rpps_Type t8412 = rpp_bool_type();
rt_slice t8414 = rpp_expect_type(v_c, t8408, t8411, t8412, v_found);
rt_slice v_issues = t8414;
(void)v_issues;
rpps_Type t8416 = rpp_no_type();
rpps_Type v_kind = t8416;
(void)v_kind;
bool t8419 = !(v_statement_);
if (t8419) {
{
rpps_Type t8422 = rpp_of(v_types, v_then);
rpps_Type v_a = t8422;
(void)v_a;
rpps_Type t8426 = rpp_of(v_types, v_other);
rpps_Type v_b = t8426;
(void)v_b;
rt_slice t8430 = v_c.f_nodes;
uint64_t t8431 = t8430.len;
bool t8432 = (v_other >= t8431);
if (t8432) {
{
uint64_t t8436 = rpp_where_is(v_c, v_i);
rt_slice t8437 = {s8437, 34, 0};
rt_slice t8438 = rpp_note(v_issues, t8436, t8437);
v_issues = t8438;
rpps_Type t8440 = rpp_bad_type();
v_kind = t8440;
}
} else {
{
uint64_t t8444 = v_a.f_base;
bool t8446 = (t8444 == UINT64_C(1000000));
bool t8451 = t8446;
if (!t8451) {
uint64_t t8448 = v_b.f_base;
bool t8450 = (t8448 == UINT64_C(1000000));
t8451 = t8450;
}
if (t8451) {
{
uint64_t t8455 = rpp_where_is(v_c, v_i);
rt_slice t8456 = {s8456, 26, 0};
rt_slice t8457 = rpp_note(v_issues, t8455, t8456);
v_issues = t8457;
rpps_Type t8459 = rpp_bad_type();
v_kind = t8459;
}
} else {
{
uint64_t t8465 = rpp_where_is(v_c, v_other);
rpps_Got t8469 = rpp_either(v_c, t8465, v_a, v_b, v_issues);
rpps_Got v_got = t8469;
(void)v_got;
rpps_Type t8472 = v_got.f_kind;
v_kind = t8472;
rt_slice t8475 = v_got.f_issues;
v_issues = t8475;
}
}
}
}
}
}
rpps_Got t8487 = {.f_kind = v_kind, .f_issues = v_issues, };
t8488 = t8487;
}
v_out = t8488;
return v_out;
}
rpps_Got rpp_type_match(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, bool v_statement_, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8801;
{
rt_slice t8506 = rpp_kids(v_c, v_i);
rt_slice v_parts = t8506;
(void)v_parts;
uint64_t t8512 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t8513 = rpp_of(v_types, t8512);
rpps_Type v_subject = t8513;
(void)v_subject;
uint64_t t8517 = rpp_decl_of(v_c, v_subject);
uint64_t v_k = t8517;
(void)v_k;
rt_slice v_issues = v_found;
(void)v_issues;
rt_slice t8522 = {0, 0, 0};
rt_slice v_members_ = t8522;
(void)v_members_;
rt_slice t8525 = {0, 0, 0};
rt_slice v_enum_name = t8525;
(void)v_enum_name;
bool v_is_enum = false;
(void)v_is_enum;
rt_slice t8531 = v_c.f_decls;
uint64_t t8532 = t8531.len;
bool t8533 = (v_k < t8532);
if (t8533) {
{
rt_slice t8535 = v_c.f_decls;
uint64_t at8537 = rt_index(t8535, v_k, 2145);
rpps_TypeDecl t8537 = ((const rpps_TypeDecl *)t8535.data)[at8537];
rpps_TypeDecl v_decl = t8537;
(void)v_decl;
rt_slice t8540 = v_decl.f_members;
v_members_ = t8540;
rt_slice t8543 = v_decl.f_name;
v_enum_name = t8543;
bool t8546 = v_decl.f_variants;
v_is_enum = t8546;
}
}
bool t8551 = !(v_is_enum);
bool t8556 = t8551;
if (t8556) {
uint64_t t8553 = v_subject.f_base;
bool t8555 = (t8553 != UINT64_C(1000002));
t8556 = t8555;
}
if (t8556) {
{
uint64_t t8560 = rpp_where_is(v_c, v_i);
rt_slice t8561 = {s8561, 19, 0};
rt_slice t8562 = rpp_note(v_issues, t8560, t8561);
v_issues = t8562;
}
}
rt_slice t8567 = {0, 0, 0};
rt_slice v_covered = t8567;
(void)v_covered;
bool v_wildcard = false;
(void)v_wildcard;
rpps_Type t8575 = {.f_base = UINT64_C(1000002), .f_depth = UINT64_C(0), };
rpps_Type v_kind = t8575;
(void)v_kind;
uint64_t v_j = UINT64_C(1);
(void)v_j;
bool ran8735 = false;
rt_num was8735 = 0;
(void)ran8735;
(void)was8735;
int phase8735 = 0;
(void)phase8735;
for (;;) {
goto skip8584;
cond8735: {
uint64_t t8581 = v_parts.len;
bool t8582 = (v_j < t8581);
bool t8584 = t8582;
if (t8584) {
t8584 = v_is_enum;
}
if (!(t8584)) break;
goto body8735;
}
skip8584: ;
goto skip8589;
go8589: {
rt_num t8586 = (rt_num)v_parts.len;
rt_num t8588 = rt_csub(t8586, ((rt_num)v_j), 2158);
rt_num now8589 = t8588;
if (phase8735 == 1 && !(was8735 >= 0 && now8589 < was8735)) rt_fail(2157, "loop measure did not decrease");
was8735 = now8589;
if (phase8735 == 1) goto one8735;
goto two8735;
}
skip8589: ;
if (ran8735) { phase8735 = 1; goto go8589; } one8735: ;
goto cond8735;
body8735: ;
phase8735 = 2; goto go8589; two8735: ;
ran8735 = true;
{
uint64_t at8592 = rt_index(v_parts, v_j, 2160);
uint64_t t8592 = ((const uint64_t *)v_parts.data)[at8592];
uint64_t v_arm = t8592;
(void)v_arm;
rt_slice t8596 = rpp_node_text(v_c, v_arm);
rt_slice v_pattern = t8596;
(void)v_pattern;
uint64_t t8600 = rpp_where_is(v_c, v_arm);
uint64_t v_at = t8600;
(void)v_at;
if (v_wildcard) {
{
rt_slice t8605 = {s8605, 22, 0};
rt_slice t8606 = rpp_note(v_issues, v_at, t8605);
v_issues = t8606;
}
}
rt_slice t8611 = {s8611, 1, 0};
bool t8612 = rpp_equal(v_pattern, t8611);
if (t8612) {
{
v_wildcard = true;
}
} else {
{
uint64_t t8620 = rpp_kid(v_c, v_arm, UINT64_C(0));
rt_slice t8621 = rpp_node_text(v_c, t8620);
rt_slice v_label = t8621;
(void)v_label;
uint64_t t8625 = rpp_find_member(v_members_, v_label);
uint64_t v_m = t8625;
(void)v_m;
bool t8629 = rpp_equal(v_pattern, v_enum_name);
bool t8630 = !(t8629);
bool t8635 = t8630;
if (!t8635) {
uint64_t t8633 = v_members_.len;
bool t8634 = (v_m >= t8633);
t8635 = t8634;
}
if (t8635) {
{
rt_slice t8638 = {s8638, 20, 0};
rt_slice t8640 = rpp_join(t8638, v_label);
rt_slice t8641 = rpp_note(v_issues, v_at, t8640);
v_issues = t8641;
}
} else {
{
bool t8646 = rpp_listed(v_covered, v_label);
if (t8646) {
{
rt_slice t8650 = {s8650, 17, 0};
rt_slice t8651 = rpp_join(v_label, t8650);
rt_slice t8652 = rpp_note(v_issues, v_at, t8651);
v_issues = t8652;
}
}
rt_slice item8658 = v_label;
rt_slice t8658 = rt_push(v_covered, &item8658, sizeof item8658);
v_covered = t8658;
uint64_t t8663 = rpp_kid(v_c, v_arm, UINT64_C(2));
rt_slice t8665 = v_c.f_nodes;
uint64_t t8666 = t8665.len;
bool t8667 = (t8663 < t8666);
bool v_bound = t8667;
(void)v_bound;
uint64_t at8672 = rt_index(v_members_, v_m, 2177);
rpps_Member t8672 = ((const rpps_Member *)v_members_.data)[at8672];
bool t8673 = t8672.f_typed;
bool t8674 = (v_bound != t8673);
if (t8674) {
{
rt_slice t8677 = {s8677, 26, 0};
rt_slice t8679 = rpp_join(t8677, v_label);
rt_slice t8680 = rpp_note(v_issues, v_at, t8679);
v_issues = t8680;
}
}
}
}
}
}
bool t8689 = !(v_statement_);
if (t8689) {
{
rpps_Type t8692 = rpp_of(v_types, v_arm);
rpps_Type v_t = t8692;
(void)v_t;
uint64_t t8695 = v_t.f_base;
bool t8697 = (t8695 == UINT64_C(1000000));
if (t8697) {
{
rt_slice t8700 = {s8700, 37, 0};
rt_slice t8701 = rpp_note(v_issues, v_at, t8700);
v_issues = t8701;
}
} else {
{
uint64_t t8705 = v_kind.f_base;
bool t8707 = (t8705 == UINT64_C(1000002));
if (t8707) {
{
v_kind = v_t;
}
} else {
{
rpps_Got t8716 = rpp_either(v_c, v_at, v_kind, v_t, v_issues);
rpps_Got v_got = t8716;
(void)v_got;
rpps_Type t8719 = v_got.f_kind;
v_kind = t8719;
rt_slice t8722 = v_got.f_issues;
v_issues = t8722;
}
}
}
}
}
}
uint64_t t8732 = rt_add(v_j, UINT64_C(1), 2194);
v_j = t8732;
}
}
uint64_t v_m3 = UINT64_C(0);
(void)v_m3;
bool v_missing = false;
(void)v_missing;
bool ran8790 = false;
rt_num was8790 = 0;
(void)ran8790;
(void)was8790;
int phase8790 = 0;
(void)phase8790;
for (;;) {
goto skip8743;
cond8790: {
uint64_t t8742 = v_members_.len;
bool t8743 = (v_m3 < t8742);
if (!(t8743)) break;
goto body8790;
}
skip8743: ;
goto skip8748;
go8748: {
rt_num t8746 = (rt_num)v_members_.len;
bool t8747 = (((rt_num)v_m3) <= t8746);
if (!(t8747)) rt_fail(2199, "loop invariant failed");
goto aft8748;
}
skip8748: ;
goto skip8753;
go8753: {
rt_num t8750 = (rt_num)v_members_.len;
rt_num t8752 = rt_csub(t8750, ((rt_num)v_m3), 2200);
rt_num now8753 = t8752;
if (phase8790 == 1 && !(was8790 >= 0 && now8753 < was8790)) rt_fail(2198, "loop measure did not decrease");
was8790 = now8753;
if (phase8790 == 1) goto one8790;
goto two8790;
}
skip8753: ;
goto go8748;
aft8748: ;
if (ran8790) { phase8790 = 1; goto go8753; } one8790: ;
goto cond8790;
body8790: ;
phase8790 = 2; goto go8753; two8790: ;
ran8790 = true;
{
bool t8757 = v_is_enum;
if (t8757) {
bool t8756 = !(v_wildcard);
t8757 = t8756;
}
bool t8760 = t8757;
if (t8760) {
bool t8759 = !(v_missing);
t8760 = t8759;
}
bool t8768 = t8760;
if (t8768) {
uint64_t at8764 = rt_index(v_members_, v_m3, 2202);
rpps_Member t8764 = ((const rpps_Member *)v_members_.data)[at8764];
rt_slice t8765 = t8764.f_name;
bool t8766 = rpp_listed(v_covered, t8765);
bool t8767 = !(t8766);
t8768 = t8767;
}
if (t8768) {
{
v_missing = true;
uint64_t t8774 = rpp_where_is(v_c, v_i);
rt_slice t8775 = {s8775, 21, 0};
uint64_t at8778 = rt_index(v_members_, v_m3, 2204);
rpps_Member t8778 = ((const rpps_Member *)v_members_.data)[at8778];
rt_slice t8779 = t8778.f_name;
rt_slice t8780 = rpp_join(t8775, t8779);
rt_slice t8781 = rpp_note(v_issues, t8774, t8780);
v_issues = t8781;
}
}
uint64_t t8787 = rt_add(v_m3, UINT64_C(1), 2206);
v_m3 = t8787;
}
}
if (v_statement_) {
{
rpps_Type t8792 = rpp_no_type();
v_kind = t8792;
}
}
rpps_Got t8800 = {.f_kind = v_kind, .f_issues = v_issues, };
t8801 = t8800;
}
v_out = t8801;
return v_out;
}
rpps_Got rpp_type_while(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t8870;
{
rt_slice t8817 = rpp_kids(v_c, v_i);
rt_slice v_parts = t8817;
(void)v_parts;
rt_slice v_issues = v_found;
(void)v_issues;
uint64_t t8822 = v_parts.len;
bool t8824 = (t8822 > UINT64_C(0));
if (t8824) {
{
uint64_t at8827 = rt_index(v_parts, UINT64_C(0), 2218);
uint64_t t8827 = ((const uint64_t *)v_parts.data)[at8827];
uint64_t v_test = t8827;
(void)v_test;
uint64_t t8832 = rpp_where_is(v_c, v_test);
rpps_Type t8835 = rpp_of(v_types, v_test);
rpps_Type t8836 = rpp_bool_type();
rt_slice t8838 = rpp_expect_type(v_c, t8832, t8835, t8836, v_issues);
v_issues = t8838;
uint64_t t8842 = v_parts.len;
uint64_t t8844 = rt_sub(t8842, UINT64_C(1), 2220);
uint64_t at8845 = rt_index(v_parts, t8844, 2220);
uint64_t t8845 = ((const uint64_t *)v_parts.data)[at8845];
uint64_t v_body = t8845;
(void)v_body;
rpps_Kind t8849 = rpp_kind_at(v_c, v_body);
if (t8849.tag == rppv_Kind__ValueBlock) {
{
uint64_t t8854 = rpp_where_is(v_c, v_i);
rt_slice t8855 = {s8855, 33, 0};
rt_slice t8856 = rpp_note(v_issues, t8854, t8855);
v_issues = t8856;
}
} else {
{
}
}
}
}
rpps_Type t8865 = rpp_no_type();
rpps_Got t8869 = {.f_kind = t8865, .f_issues = v_issues, };
t8870 = t8869;
}
v_out = t8870;
return v_out;
}
rpps_Type rpp_payload_type(rpps_Ctx v_c, uint64_t v_arm, rt_slice v_types) {
rpps_Type v_out;
(void)v_out;
rpps_Type t8935;
{
uint64_t t8886 = rpp_parent_of(v_c, v_arm);
uint64_t t8888 = rpp_kid(v_c, t8886, UINT64_C(0));
rpps_Type t8889 = rpp_of(v_types, t8888);
rpps_Type v_subject = t8889;
(void)v_subject;
uint64_t t8893 = rpp_decl_of(v_c, v_subject);
uint64_t v_k = t8893;
(void)v_k;
uint64_t t8899 = rpp_kid(v_c, v_arm, UINT64_C(0));
rt_slice t8900 = rpp_node_text(v_c, t8899);
rt_slice v_label = t8900;
(void)v_label;
rpps_Type t8902 = rpp_bad_type();
rpps_Type v_kind = t8902;
(void)v_kind;
rt_slice t8906 = v_c.f_decls;
uint64_t t8907 = t8906.len;
bool t8908 = (v_k < t8907);
if (t8908) {
{
rt_slice t8910 = v_c.f_decls;
uint64_t at8912 = rt_index(t8910, v_k, 2240);
rpps_TypeDecl t8912 = ((const rpps_TypeDecl *)t8910.data)[at8912];
rpps_TypeDecl v_decl = t8912;
(void)v_decl;
rt_slice t8915 = v_decl.f_members;
uint64_t t8917 = rpp_find_member(t8915, v_label);
uint64_t v_m = t8917;
(void)v_m;
rt_slice t8921 = v_decl.f_members;
uint64_t t8922 = t8921.len;
bool t8923 = (v_m < t8922);
if (t8923) {
{
rt_slice t8925 = v_decl.f_members;
uint64_t at8927 = rt_index(t8925, v_m, 2242);
rpps_Member t8927 = ((const rpps_Member *)t8925.data)[at8927];
rpps_Type t8928 = t8927.f_kind;
v_kind = t8928;
}
}
}
}
t8935 = v_kind;
}
v_out = t8935;
return v_out;
}
bool rpp_is_binding(rpps_Ctx v_c, uint64_t v_i) {
bool v_yes;
(void)v_yes;
bool t8978;
{
uint64_t t8947 = rpp_parent_of(v_c, v_i);
uint64_t v_p = t8947;
(void)v_p;
bool t8959;
rpps_Kind t8951 = rpp_kind_at(v_c, v_p);
if (t8951.tag == rppv_Kind__Arm) {
bool t8954;
{
t8954 = true;
}
t8959 = t8954;
} else {
bool t8957;
{
t8957 = false;
}
t8959 = t8957;
}
bool v_arm = t8959;
(void)v_arm;
bool t8968 = v_arm;
if (t8968) {
uint64_t t8965 = rpp_kid(v_c, v_p, UINT64_C(1));
bool t8967 = (t8965 == v_i);
t8968 = t8967;
}
bool t8977 = t8968;
if (t8977) {
uint64_t t8972 = rpp_kid(v_c, v_p, UINT64_C(2));
rt_slice t8974 = v_c.f_nodes;
uint64_t t8975 = t8974.len;
bool t8976 = (t8972 < t8975);
t8977 = t8976;
}
t8978 = t8977;
}
v_yes = t8978;
return v_yes;
}
rt_slice rpp_declare(rt_slice v_locals, rt_slice v_name, rpps_Type v_kind, uint64_t v_at, bool v_mutable) {
rt_slice v_out;
(void)v_out;
rt_slice t9007;
{
rpps_Local t9005 = {.f_name = v_name, .f_kind = v_kind, .f_at = v_at, .f_mutable = v_mutable, .f_result = false, };
rpps_Local item9006 = t9005;
rt_slice t9006 = rt_push(v_locals, &item9006, sizeof item9006);
t9007 = t9006;
}
v_out = t9007;
return v_out;
}
rpps_Typed rpp_check_types(rpps_Ctx v_c) {
rpps_Typed v_out;
(void)v_out;
rpps_Typed t9744;
{
rt_slice t9016 = {0, 0, 0};
rt_slice v_types = t9016;
(void)v_types;
rt_slice t9019 = {0, 0, 0};
rt_slice v_locals = t9019;
(void)v_locals;
rt_slice t9022 = {0, 0, 0};
rt_slice v_issues = t9022;
(void)v_issues;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran9738 = false;
rt_num was9738 = 0;
(void)ran9738;
(void)was9738;
int phase9738 = 0;
(void)phase9738;
for (;;) {
goto skip9030;
cond9738: {
rt_slice t9028 = v_c.f_nodes;
uint64_t t9029 = t9028.len;
bool t9030 = (v_i < t9029);
if (!(t9030)) break;
goto body9738;
}
skip9030: ;
goto skip9036;
go9036: {
rt_slice t9033 = v_c.f_nodes;
rt_num t9034 = (rt_num)t9033.len;
bool t9035 = (((rt_num)v_i) <= t9034);
if (!(t9035)) rt_fail(2271, "loop invariant failed");
goto aft9036;
}
skip9036: ;
goto skip9042;
go9042: {
rt_slice t9038 = v_c.f_nodes;
rt_num t9039 = (rt_num)t9038.len;
rt_num t9041 = rt_csub(t9039, ((rt_num)v_i), 2272);
rt_num now9042 = t9041;
if (phase9738 == 1 && !(was9738 >= 0 && now9042 < was9738)) rt_fail(2270, "loop measure did not decrease");
was9738 = now9042;
if (phase9738 == 1) goto one9738;
goto two9738;
}
skip9042: ;
goto go9036;
aft9036: ;
if (ran9738) { phase9738 = 1; goto go9042; } one9738: ;
goto cond9738;
body9738: ;
phase9738 = 2; goto go9042; two9738: ;
ran9738 = true;
{
rt_slice t9044 = v_c.f_nodes;
uint64_t at9046 = rt_index(t9044, v_i, 2274);
rpps_Node t9046 = ((const rpps_Node *)t9044.data)[at9046];
uint64_t t9047 = t9046.f_from;
uint64_t v_at = t9047;
(void)v_at;
rpps_Type t9049 = rpp_no_type();
rpps_Type v_kind = t9049;
(void)v_kind;
rpps_Type t9051 = rpp_no_type();
rpps_Got t9055 = {.f_kind = t9051, .f_issues = v_issues, };
rpps_Got v_got = t9055;
(void)v_got;
bool v_used = false;
(void)v_used;
rt_slice t9060 = v_c.f_nodes;
uint64_t at9062 = rt_index(t9060, v_i, 2278);
rpps_Node t9062 = ((const rpps_Node *)t9060.data)[at9062];
rpps_Kind t9063 = t9062.f_kind;
if (t9063.tag == rppv_Kind__Int) {
{
rpps_Type t9065 = rpp_u64_type();
v_kind = t9065;
}
} else if (t9063.tag == rppv_Kind__Bool) {
{
rpps_Type t9070 = rpp_bool_type();
v_kind = t9070;
}
} else if (t9063.tag == rppv_Kind__Text) {
{
rpps_Type t9075 = rpp_u64_type();
rpps_Type t9076 = rpp_list_of(t9075);
v_kind = t9076;
}
} else if (t9063.tag == rppv_Kind__Type) {
{
rt_slice t9082 = v_c.f_s;
rt_slice t9084 = v_c.f_nodes;
uint64_t at9086 = rt_index(t9084, v_i, 2283);
rpps_Node t9086 = ((const rpps_Node *)t9084.data)[at9086];
rt_slice t9088 = v_c.f_decls;
rpps_Type t9089 = rpp_read_type(t9082, t9086, t9088);
v_kind = t9089;
uint64_t t9092 = v_kind.f_base;
bool t9094 = (t9092 == UINT64_C(1000002));
if (t9094) {
{
rt_slice t9097 = {s9097, 12, 0};
rt_slice t9098 = rpp_note(v_issues, v_at, t9097);
v_issues = t9098;
}
}
}
} else if (t9063.tag == rppv_Kind__Var) {
{
rt_slice t9107 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9107;
(void)v_name;
bool t9113 = rpp_under_ensures(v_c, v_i);
uint64_t t9114 = rpp_find_local(v_locals, v_name, t9113);
uint64_t v_k = t9114;
(void)v_k;
uint64_t t9118 = v_locals.len;
bool t9119 = (v_k < t9118);
if (t9119) {
{
uint64_t at9122 = rt_index(v_locals, v_k, 2290);
rpps_Local t9122 = ((const rpps_Local *)v_locals.data)[at9122];
rpps_Type t9123 = t9122.f_kind;
v_kind = t9123;
}
} else {
{
rpps_Type t9126 = rpp_bad_type();
v_kind = t9126;
rt_slice t9130 = {s9130, 13, 0};
rt_slice t9132 = rpp_join(t9130, v_name);
rt_slice t9133 = rpp_note(v_issues, v_at, t9132);
v_issues = t9133;
}
}
}
} else if (t9063.tag == rppv_Kind__Not) {
{
uint64_t t9143 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_inner = t9143;
(void)v_inner;
uint64_t t9148 = rpp_where_is(v_c, v_inner);
rpps_Type t9151 = rpp_of(v_types, v_inner);
rpps_Type t9152 = rpp_bool_type();
rt_slice t9154 = rpp_expect_type(v_c, t9148, t9151, t9152, v_issues);
v_issues = t9154;
rpps_Type t9156 = rpp_bool_type();
v_kind = t9156;
}
} else if (t9063.tag == rppv_Kind__Init) {
{
uint64_t t9165 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t9166 = rpp_of(v_types, t9165);
v_kind = t9166;
}
} else if (t9063.tag == rppv_Kind__Binary) {
{
rpps_Got t9175 = rpp_type_binary(v_c, v_i, v_types, v_issues);
v_got = t9175;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Call) {
{
rpps_Got t9186 = rpp_type_call(v_c, v_i, v_types, v_issues);
v_got = t9186;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Array) {
{
rpps_Got t9197 = rpp_type_array(v_c, v_i, v_types, v_issues);
v_got = t9197;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Index) {
{
rpps_Got t9208 = rpp_type_index(v_c, v_i, v_types, v_issues);
v_got = t9208;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Field) {
{
rpps_Got t9219 = rpp_type_field(v_c, v_i, v_types, v_issues);
v_got = t9219;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Struct) {
{
rpps_Got t9230 = rpp_type_struct(v_c, v_i, v_types, v_issues);
v_got = t9230;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Variant) {
{
rpps_Got t9241 = rpp_type_variant(v_c, v_i, v_types, v_issues);
v_got = t9241;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__If) {
{
rpps_Got t9253 = rpp_type_if(v_c, v_i, v_types, false, v_issues);
v_got = t9253;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__When) {
{
rpps_Got t9265 = rpp_type_if(v_c, v_i, v_types, true, v_issues);
v_got = t9265;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Match) {
{
rpps_Got t9277 = rpp_type_match(v_c, v_i, v_types, false, v_issues);
v_got = t9277;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Cases) {
{
rpps_Got t9289 = rpp_type_match(v_c, v_i, v_types, true, v_issues);
v_got = t9289;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__While) {
{
rpps_Got t9300 = rpp_type_while(v_c, v_i, v_types, v_issues);
v_got = t9300;
v_used = true;
}
} else if (t9063.tag == rppv_Kind__Invariant) {
{
uint64_t t9310 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_inner = t9310;
(void)v_inner;
uint64_t t9315 = rpp_where_is(v_c, v_inner);
rpps_Type t9318 = rpp_of(v_types, v_inner);
rpps_Type t9319 = rpp_bool_type();
rt_slice t9321 = rpp_expect_type(v_c, t9315, t9318, t9319, v_issues);
v_issues = t9321;
}
} else if (t9063.tag == rppv_Kind__Requires) {
{
uint64_t t9329 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_inner = t9329;
(void)v_inner;
uint64_t t9334 = rpp_where_is(v_c, v_inner);
rpps_Type t9337 = rpp_of(v_types, v_inner);
rpps_Type t9338 = rpp_bool_type();
rt_slice t9340 = rpp_expect_type(v_c, t9334, t9337, t9338, v_issues);
v_issues = t9340;
}
} else if (t9063.tag == rppv_Kind__Ensures) {
{
uint64_t t9348 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_inner = t9348;
(void)v_inner;
uint64_t t9353 = rpp_where_is(v_c, v_inner);
rpps_Type t9356 = rpp_of(v_types, v_inner);
rpps_Type t9357 = rpp_bool_type();
rt_slice t9359 = rpp_expect_type(v_c, t9353, t9356, t9357, v_issues);
v_issues = t9359;
}
} else if (t9063.tag == rppv_Kind__Decreases) {
{
uint64_t t9367 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_inner = t9367;
(void)v_inner;
uint64_t t9372 = rpp_where_is(v_c, v_inner);
rpps_Type t9375 = rpp_of(v_types, v_inner);
rpps_Type t9376 = rpp_u64_type();
rt_slice t9378 = rpp_expect_type(v_c, t9372, t9375, t9376, v_issues);
v_issues = t9378;
}
} else if (t9063.tag == rppv_Kind__Name) {
{
bool t9385 = rpp_is_binding(v_c, v_i);
if (t9385) {
{
rt_slice t9388 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9388;
(void)v_name;
uint64_t t9393 = rpp_find_local(v_locals, v_name, false);
uint64_t t9395 = v_locals.len;
bool t9396 = (t9393 < t9395);
if (t9396) {
{
rt_slice t9400 = {s9400, 20, 0};
rt_slice t9401 = rpp_join(v_name, t9400);
rt_slice t9402 = rpp_note(v_issues, v_at, t9401);
v_issues = t9402;
}
}
uint64_t t9409 = rpp_parent_of(v_c, v_i);
rpps_Type t9411 = rpp_payload_type(v_c, t9409, v_types);
rpps_Type v_bound = t9411;
(void)v_bound;
rt_slice t9418 = rpp_declare(v_locals, v_name, v_bound, v_i, false);
v_locals = t9418;
}
}
}
} else if (t9063.tag == rppv_Kind__Param) {
{
rt_slice t9427 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9427;
(void)v_name;
uint64_t t9432 = rpp_find_local(v_locals, v_name, true);
uint64_t t9434 = v_locals.len;
bool t9435 = (t9432 < t9434);
if (t9435) {
{
rt_slice t9439 = {s9439, 20, 0};
rt_slice t9440 = rpp_join(v_name, t9439);
rt_slice t9441 = rpp_note(v_issues, v_at, t9440);
v_issues = t9441;
}
}
uint64_t t9451 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t9452 = rpp_of(v_types, t9451);
rt_slice t9455 = rpp_declare(v_locals, v_name, t9452, v_i, false);
v_locals = t9455;
}
} else if (t9063.tag == rppv_Kind__Result) {
{
rt_slice t9462 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9462;
(void)v_name;
uint64_t t9467 = rpp_find_local(v_locals, v_name, true);
uint64_t t9469 = v_locals.len;
bool t9470 = (t9467 < t9469);
if (t9470) {
{
rt_slice t9474 = {s9474, 20, 0};
rt_slice t9475 = rpp_join(v_name, t9474);
rt_slice t9476 = rpp_note(v_issues, v_at, t9475);
v_issues = t9476;
}
}
uint64_t t9484 = rpp_kid(v_c, v_i, UINT64_C(0));
rpps_Type t9485 = rpp_of(v_types, t9484);
rpps_Type v_k = t9485;
(void)v_k;
rpps_Local t9498 = {.f_name = v_name, .f_kind = v_k, .f_at = v_i, .f_mutable = false, .f_result = true, };
rpps_Local item9499 = t9498;
rt_slice t9499 = rt_push(v_locals, &item9499, sizeof item9499);
v_locals = t9499;
}
} else if (t9063.tag == rppv_Kind__Let) {
{
rpps_Got t9509 = rpp_type_let(v_c, v_i, v_types, v_locals, v_issues);
v_got = t9509;
v_used = true;
rt_slice t9516 = rpp_node_text(v_c, v_i);
rpps_Type t9518 = v_got.f_kind;
rt_slice t9521 = rpp_declare(v_locals, t9516, t9518, v_i, false);
v_locals = t9521;
}
} else if (t9063.tag == rppv_Kind__LetMut) {
{
rpps_Got t9531 = rpp_type_let(v_c, v_i, v_types, v_locals, v_issues);
v_got = t9531;
v_used = true;
rt_slice t9538 = rpp_node_text(v_c, v_i);
rpps_Type t9540 = v_got.f_kind;
rt_slice t9543 = rpp_declare(v_locals, t9538, t9540, v_i, true);
v_locals = t9543;
}
} else if (t9063.tag == rppv_Kind__Assign) {
{
rt_slice t9550 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9550;
(void)v_name;
uint64_t t9555 = rpp_kid(v_c, v_i, UINT64_C(0));
uint64_t v_value = t9555;
(void)v_value;
uint64_t t9560 = rpp_find_local(v_locals, v_name, false);
uint64_t v_k = t9560;
(void)v_k;
uint64_t t9564 = v_locals.len;
bool t9565 = (v_k < t9564);
if (t9565) {
{
uint64_t at9568 = rt_index(v_locals, v_k, 2406);
rpps_Local t9568 = ((const rpps_Local *)v_locals.data)[at9568];
rpps_Local v_local = t9568;
(void)v_local;
bool t9571 = v_local.f_mutable;
bool t9572 = !(t9571);
bool t9578 = t9572;
if (!t9578) {
uint64_t t9576 = v_local.f_at;
bool t9577 = rpp_inside_value(v_c, v_i, t9576);
t9578 = t9577;
}
if (t9578) {
{
rt_slice t9582 = {s9582, 31, 0};
rt_slice t9583 = rpp_join(v_name, t9582);
rt_slice t9584 = rpp_note(v_issues, v_at, t9583);
v_issues = t9584;
}
}
uint64_t t9591 = rpp_where_is(v_c, v_value);
rpps_Type t9594 = rpp_of(v_types, v_value);
rpps_Type t9596 = v_local.f_kind;
rt_slice t9598 = rpp_expect_type(v_c, t9591, t9594, t9596, v_issues);
v_issues = t9598;
}
} else {
{
rt_slice t9603 = {s9603, 13, 0};
rt_slice t9605 = rpp_join(t9603, v_name);
rt_slice t9606 = rpp_note(v_issues, v_at, t9605);
v_issues = t9606;
}
}
}
} else if (t9063.tag == rppv_Kind__ValueBlock) {
{
rt_slice t9615 = rpp_kids(v_c, v_i);
rt_slice v_parts = t9615;
(void)v_parts;
uint64_t t9618 = v_parts.len;
bool t9620 = (t9618 > UINT64_C(0));
if (t9620) {
{
uint64_t t9624 = v_parts.len;
uint64_t t9626 = rt_sub(t9624, UINT64_C(1), 2417);
uint64_t at9627 = rt_index(v_parts, t9626, 2417);
uint64_t t9627 = ((const uint64_t *)v_parts.data)[at9627];
rpps_Type t9628 = rpp_of(v_types, t9627);
v_kind = t9628;
}
}
rt_slice t9635 = rpp_leave(v_c, v_i, v_locals);
v_locals = t9635;
}
} else if (t9063.tag == rppv_Kind__Block) {
{
rt_slice t9643 = rpp_leave(v_c, v_i, v_locals);
v_locals = t9643;
}
} else if (t9063.tag == rppv_Kind__Arm) {
{
rt_slice t9650 = rpp_kids(v_c, v_i);
rt_slice v_parts = t9650;
(void)v_parts;
uint64_t t9653 = v_parts.len;
bool t9655 = (t9653 > UINT64_C(0));
if (t9655) {
{
uint64_t t9659 = v_parts.len;
uint64_t t9661 = rt_sub(t9659, UINT64_C(1), 2423);
uint64_t at9662 = rt_index(v_parts, t9661, 2423);
uint64_t t9662 = ((const uint64_t *)v_parts.data)[at9662];
rpps_Type t9663 = rpp_of(v_types, t9662);
v_kind = t9663;
}
}
rt_slice t9670 = rpp_leave(v_c, v_i, v_locals);
v_locals = t9670;
}
} else if (t9063.tag == rppv_Kind__Function) {
{
rt_slice t9677 = rpp_kids(v_c, v_i);
rt_slice v_parts = t9677;
(void)v_parts;
uint64_t t9680 = v_parts.len;
bool t9682 = (t9680 > UINT64_C(0));
if (t9682) {
{
uint64_t t9685 = v_parts.len;
uint64_t t9687 = rt_sub(t9685, UINT64_C(1), 2429);
uint64_t at9688 = rt_index(v_parts, t9687, 2429);
uint64_t t9688 = ((const uint64_t *)v_parts.data)[at9688];
uint64_t v_body = t9688;
(void)v_body;
rpps_Sig t9692 = rpp_signature(v_c, v_i);
rpps_Sig v_own = t9692;
(void)v_own;
uint64_t t9697 = rpp_where_is(v_c, v_body);
rpps_Type t9700 = rpp_of(v_types, v_body);
rpps_Type t9702 = v_own.f_result;
rt_slice t9704 = rpp_expect_type(v_c, t9697, t9700, t9702, v_issues);
v_issues = t9704;
}
}
rt_slice t9708 = {0, 0, 0};
v_locals = t9708;
}
} else if (t9063.tag == rppv_Kind__Extern) {
{
rt_slice t9713 = {0, 0, 0};
v_locals = t9713;
}
} else {
{
}
}
if (v_used) {
{
rpps_Type t9722 = v_got.f_kind;
v_kind = t9722;
rt_slice t9725 = v_got.f_issues;
v_issues = t9725;
}
}
rpps_Type item9731 = v_kind;
rt_slice t9731 = rt_push(v_types, &item9731, sizeof item9731);
v_types = t9731;
uint64_t t9735 = rt_add(v_i, UINT64_C(1), 2444);
v_i = t9735;
}
}
rpps_Typed t9743 = {.f_types = v_types, .f_issues = v_issues, };
t9744 = t9743;
}
v_out = t9744;
return v_out;
}
rt_slice rpp_leave(rpps_Ctx v_c, uint64_t v_i, rt_slice v_locals) {
rt_slice v_out;
(void)v_out;
rt_slice t9794;
{
rt_slice v_kept = v_locals;
(void)v_kept;
uint64_t t9769;
rt_slice t9759 = v_c.f_first;
uint64_t t9760 = t9759.len;
bool t9761 = (v_i < t9760);
if (t9761) {
uint64_t t9766;
{
rt_slice t9763 = v_c.f_first;
uint64_t at9765 = rt_index(t9763, v_i, 2454);
uint64_t t9765 = ((const uint64_t *)t9763.data)[at9765];
t9766 = t9765;
}
t9769 = t9766;
} else {
uint64_t t9768;
{
t9768 = v_i;
}
t9769 = t9768;
}
uint64_t v_begin = t9769;
(void)v_begin;
bool ran9792 = false;
rt_num was9792 = 0;
(void)ran9792;
(void)was9792;
int phase9792 = 0;
(void)phase9792;
for (;;) {
goto skip9784;
cond9792: {
uint64_t t9772 = v_kept.len;
bool t9774 = (t9772 > UINT64_C(0));
bool t9784 = t9774;
if (t9784) {
uint64_t t9777 = v_kept.len;
uint64_t t9779 = rt_sub(t9777, UINT64_C(1), 2455);
uint64_t at9780 = rt_index(v_kept, t9779, 2455);
rpps_Local t9780 = ((const rpps_Local *)v_kept.data)[at9780];
uint64_t t9781 = t9780.f_at;
bool t9783 = (t9781 >= v_begin);
t9784 = t9783;
}
if (!(t9784)) break;
goto body9792;
}
skip9784: ;
goto skip9787;
go9787: {
rt_num t9786 = (rt_num)v_kept.len;
rt_num now9787 = t9786;
if (phase9792 == 1 && !(was9792 >= 0 && now9787 < was9792)) rt_fail(2455, "loop measure did not decrease");
was9792 = now9787;
if (phase9792 == 1) goto one9792;
goto two9792;
}
skip9787: ;
if (ran9792) { phase9792 = 1; goto go9787; } one9792: ;
goto cond9792;
body9792: ;
phase9792 = 2; goto go9787; two9792: ;
ran9792 = true;
{
rt_slice t9789 = rt_pop(v_kept, 2458);
v_kept = t9789;
}
}
t9794 = v_kept;
}
v_out = t9794;
return v_out;
}
rpps_Got rpp_type_let(rpps_Ctx v_c, uint64_t v_i, rt_slice v_types, rt_slice v_locals, rt_slice v_found) {
rpps_Got v_out;
(void)v_out;
rpps_Got t9903;
{
rt_slice t9812 = rpp_kids(v_c, v_i);
rt_slice v_parts = t9812;
(void)v_parts;
rt_slice t9816 = rpp_node_text(v_c, v_i);
rt_slice v_name = t9816;
(void)v_name;
uint64_t t9820 = rpp_where_is(v_c, v_i);
uint64_t v_at = t9820;
(void)v_at;
rt_slice v_issues = v_found;
(void)v_issues;
rpps_Type t9824 = rpp_bad_type();
rpps_Type v_kind = t9824;
(void)v_kind;
uint64_t t9829 = rpp_find_local(v_locals, v_name, false);
uint64_t t9831 = v_locals.len;
bool t9832 = (t9829 < t9831);
if (t9832) {
{
rt_slice t9836 = {s9836, 20, 0};
rt_slice t9837 = rpp_join(v_name, t9836);
rt_slice t9838 = rpp_note(v_issues, v_at, t9837);
v_issues = t9838;
}
}
uint64_t t9843 = v_parts.len;
bool t9845 = (t9843 == UINT64_C(2));
if (t9845) {
{
uint64_t at9849 = rt_index(v_parts, UINT64_C(0), 2476);
uint64_t t9849 = ((const uint64_t *)v_parts.data)[at9849];
rpps_Type t9850 = rpp_of(v_types, t9849);
v_kind = t9850;
uint64_t at9857 = rt_index(v_parts, UINT64_C(1), 2477);
uint64_t t9857 = ((const uint64_t *)v_parts.data)[at9857];
rpps_Type t9858 = rpp_of(v_types, t9857);
rt_slice t9861 = rpp_expect_type(v_c, v_at, t9858, v_kind, v_issues);
v_issues = t9861;
}
} else {
{
uint64_t t9865 = v_parts.len;
bool t9867 = (t9865 == UINT64_C(1));
if (t9867) {
{
uint64_t at9871 = rt_index(v_parts, UINT64_C(0), 2479);
uint64_t t9871 = ((const uint64_t *)v_parts.data)[at9871];
rpps_Type t9872 = rpp_of(v_types, t9871);
v_kind = t9872;
uint64_t t9875 = v_kind.f_base;
bool t9877 = (t9875 == UINT64_C(1000000));
bool t9882 = t9877;
if (!t9882) {
uint64_t t9879 = v_kind.f_base;
bool t9881 = (t9879 == UINT64_C(1000001));
t9882 = t9881;
}
if (t9882) {
{
rt_slice t9885 = {s9885, 18, 0};
rt_slice t9887 = rpp_join(t9885, v_name);
rt_slice t9888 = rpp_note(v_issues, v_at, t9887);
v_issues = t9888;
rpps_Type t9890 = rpp_bad_type();
v_kind = t9890;
}
}
}
}
}
}
rpps_Got t9902 = {.f_kind = v_kind, .f_issues = v_issues, };
t9903 = t9902;
}
v_out = t9903;
return v_out;
}
rpps_Typed rpp_type_program(rt_slice v_s, rt_slice v_nodes) {
rpps_Typed v_out;
(void)v_out;
rpps_Typed t9971;
{
rt_slice t9914 = rpp_starts(v_nodes);
rt_slice v_first = t9914;
(void)v_first;
rt_slice t9917 = rpp_parents_of(v_nodes);
rt_slice v_parents = t9917;
(void)v_parents;
rt_slice t9921 = rpp_type_names(v_s, v_nodes);
rt_slice v_names = t9921;
(void)v_names;
rt_slice t9933 = {0, 0, 0};
rpps_Ctx t9935 = {.f_s = v_s, .f_nodes = v_nodes, .f_first = v_first, .f_parents = v_parents, .f_decls = v_names, .f_sigs = t9933, };
rpps_Ctx v_early = t9935;
(void)v_early;
rt_slice t9938 = rpp_type_table(v_early);
rt_slice v_decls = t9938;
(void)v_decls;
rt_slice t9950 = {0, 0, 0};
rpps_Ctx t9952 = {.f_s = v_s, .f_nodes = v_nodes, .f_first = v_first, .f_parents = v_parents, .f_decls = v_decls, .f_sigs = t9950, };
rpps_Ctx v_middle = t9952;
(void)v_middle;
rt_slice t9955 = rpp_signatures(v_middle);
rt_slice v_sigs = t9955;
(void)v_sigs;
rpps_Ctx t9969 = {.f_s = v_s, .f_nodes = v_nodes, .f_first = v_first, .f_parents = v_parents, .f_decls = v_decls, .f_sigs = v_sigs, };
rpps_Typed t9970 = rpp_check_types(t9969);
t9971 = t9970;
}
v_out = t9971;
return v_out;
}
uint64_t rpp_report_all(rpps_Loaded v_program, rt_slice v_path, rpps_Summary v_summary, rt_slice v_issues) {
uint64_t v_status;
(void)v_status;
uint64_t t10111;
{
bool v_heard = true;
(void)v_heard;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10026 = false;
rt_num was10026 = 0;
(void)ran10026;
(void)was10026;
int phase10026 = 0;
(void)phase10026;
for (;;) {
goto skip9993;
cond10026: {
uint64_t t9992 = v_issues.len;
bool t9993 = (v_i < t9992);
if (!(t9993)) break;
goto body10026;
}
skip9993: ;
goto skip9998;
go9998: {
rt_num t9996 = (rt_num)v_issues.len;
bool t9997 = (((rt_num)v_i) <= t9996);
if (!(t9997)) rt_fail(2507, "loop invariant failed");
goto aft9998;
}
skip9998: ;
goto skip10003;
go10003: {
rt_num t10000 = (rt_num)v_issues.len;
rt_num t10002 = rt_csub(t10000, ((rt_num)v_i), 2508);
rt_num now10003 = t10002;
if (phase10026 == 1 && !(was10026 >= 0 && now10003 < was10026)) rt_fail(2506, "loop measure did not decrease");
was10026 = now10003;
if (phase10026 == 1) goto one10026;
goto two10026;
}
skip10003: ;
goto go9998;
aft9998: ;
if (ran10026) { phase10026 = 1; goto go10003; } one10026: ;
goto cond10026;
body10026: ;
phase10026 = 2; goto go10003; two10026: ;
ran10026 = true;
{
uint64_t at10007 = rt_index(v_issues, v_i, 2510);
rpps_Issue t10007 = ((const rpps_Issue *)v_issues.data)[at10007];
uint64_t t10008 = t10007.f_at;
rt_slice t10009 = rpp_place(v_program, t10008);
uint64_t at10012 = rt_index(v_issues, v_i, 2510);
rpps_Issue t10012 = ((const rpps_Issue *)v_issues.data)[at10012];
rt_slice t10013 = t10012.f_message;
rt_slice t10014 = rpp_join(t10009, t10013);
rt_slice v_line = t10014;
(void)v_line;
bool t10017 = rt_print(v_line);
bool t10019 = t10017;
if (t10019) {
t10019 = v_heard;
}
v_heard = t10019;
uint64_t t10023 = rt_add(v_i, UINT64_C(1), 2512);
v_i = t10023;
}
}
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran10069 = false;
rt_num was10069 = 0;
(void)ran10069;
(void)was10069;
int phase10069 = 0;
(void)phase10069;
for (;;) {
goto skip10033;
cond10069: {
rt_slice t10031 = v_summary.f_problems;
uint64_t t10032 = t10031.len;
bool t10033 = (v_j < t10032);
if (!(t10033)) break;
goto body10069;
}
skip10033: ;
goto skip10039;
go10039: {
rt_slice t10036 = v_summary.f_problems;
rt_num t10037 = (rt_num)t10036.len;
bool t10038 = (((rt_num)v_j) <= t10037);
if (!(t10038)) rt_fail(2516, "loop invariant failed");
goto aft10039;
}
skip10039: ;
goto skip10045;
go10045: {
rt_slice t10041 = v_summary.f_problems;
rt_num t10042 = (rt_num)t10041.len;
rt_num t10044 = rt_csub(t10042, ((rt_num)v_j), 2517);
rt_num now10045 = t10044;
if (phase10069 == 1 && !(was10069 >= 0 && now10045 < was10069)) rt_fail(2515, "loop measure did not decrease");
was10069 = now10045;
if (phase10069 == 1) goto one10069;
goto two10069;
}
skip10045: ;
goto go10039;
aft10039: ;
if (ran10069) { phase10069 = 1; goto go10045; } one10069: ;
goto cond10069;
body10069: ;
phase10069 = 2; goto go10045; two10069: ;
ran10069 = true;
{
rt_slice t10047 = v_summary.f_problems;
uint64_t at10049 = rt_index(t10047, v_j, 2519);
rpps_Problem t10049 = ((const rpps_Problem *)t10047.data)[at10049];
rpps_Problem v_p = t10049;
(void)v_p;
uint64_t t10053 = v_p.f_at;
rt_slice t10054 = rpp_place(v_program, t10053);
rt_slice t10056 = rpp_describe(v_p);
rt_slice t10057 = rpp_join(t10054, t10056);
rt_slice v_line = t10057;
(void)v_line;
bool t10060 = rt_print(v_line);
bool t10062 = t10060;
if (t10062) {
t10062 = v_heard;
}
v_heard = t10062;
uint64_t t10066 = rt_add(v_j, UINT64_C(1), 2522);
v_j = t10066;
}
}
uint64_t t10071 = v_issues.len;
bool t10073 = (t10071 == UINT64_C(0));
bool t10079 = t10073;
if (t10079) {
rt_slice t10075 = v_summary.f_problems;
uint64_t t10076 = t10075.len;
bool t10078 = (t10076 == UINT64_C(0));
t10079 = t10078;
}
bool v_clean = t10079;
(void)v_clean;
if (v_clean) {
{
rt_slice t10083 = {s10083, 21, 0};
rt_slice t10084 = rpp_join(v_path, t10083);
rt_slice v_start = t10084;
(void)v_start;
uint64_t t10088 = v_summary.f_functions;
rt_slice t10089 = rpp_digits(t10088);
rt_slice t10090 = rpp_join(v_start, t10089);
rt_slice t10091 = {s10091, 11, 0};
rt_slice t10092 = rpp_join(t10090, t10091);
rt_slice v_line = t10092;
(void)v_line;
bool t10095 = rt_print(v_line);
v_heard = t10095;
}
}
uint64_t t10110;
bool t10100 = !(v_heard);
if (t10100) {
uint64_t t10102;
{
t10102 = UINT64_C(2);
}
t10110 = t10102;
} else {
uint64_t t10109;
{
uint64_t t10108;
if (v_clean) {
uint64_t t10105;
{
t10105 = UINT64_C(0);
}
t10108 = t10105;
} else {
uint64_t t10107;
{
t10107 = UINT64_C(1);
}
t10108 = t10107;
}
t10109 = t10108;
}
t10110 = t10109;
}
t10111 = t10110;
}
v_status = t10111;
return v_status;
}
rpps_Span rpp_span_of(rpps_Node v_n) {
rpps_Span v_out;
(void)v_out;
rpps_Span t10249;
{
uint64_t t10243 = v_n.f_from;
uint64_t t10246 = v_n.f_to;
rpps_Span t10248 = {.f_from = t10243, .f_to = t10246, };
t10249 = t10248;
}
v_out = t10249;
return v_out;
}
bool rpp_same(rt_slice v_s, rpps_Span v_a, rpps_Span v_b) {
bool v_yes;
(void)v_yes;
bool t10270;
{
uint64_t t10262 = v_a.f_from;
uint64_t t10264 = v_a.f_to;
uint64_t t10266 = v_b.f_from;
uint64_t t10268 = v_b.f_to;
bool t10269 = rpp_same_text(v_s, t10262, t10264, t10266, t10268);
t10270 = t10269;
}
v_yes = t10270;
return v_yes;
}
bool rpp_reads(rt_slice v_s, rpps_Span v_a, rt_slice v_word) {
bool v_yes;
(void)v_yes;
bool t10288;
{
uint64_t t10283 = v_a.f_from;
uint64_t t10285 = v_a.f_to;
bool t10287 = rpp_spells(v_s, t10283, t10285, v_word);
t10288 = t10287;
}
v_yes = t10288;
return v_yes;
}
rt_slice rpp_text(rt_slice v_s, rpps_Span v_a) {
rt_slice v_out;
(void)v_out;
rt_slice t10331;
{
rt_slice t10299 = {0, 0, 0};
rt_slice v_found = t10299;
(void)v_found;
uint64_t t10302 = v_a.f_from;
uint64_t v_i = t10302;
(void)v_i;
bool ran10329 = false;
rt_num was10329 = 0;
(void)ran10329;
(void)was10329;
int phase10329 = 0;
(void)phase10329;
for (;;) {
goto skip10312;
cond10329: {
uint64_t t10306 = v_a.f_to;
bool t10307 = (v_i < t10306);
bool t10312 = t10307;
if (t10312) {
uint64_t t10310 = v_s.len;
bool t10311 = (v_i < t10310);
t10312 = t10311;
}
if (!(t10312)) break;
goto body10329;
}
skip10312: ;
goto skip10317;
go10317: {
rt_num t10314 = (rt_num)v_s.len;
rt_num t10316 = rt_csub(t10314, ((rt_num)v_i), 2626);
rt_num now10317 = t10316;
if (phase10329 == 1 && !(was10329 >= 0 && now10317 < was10329)) rt_fail(2625, "loop measure did not decrease");
was10329 = now10317;
if (phase10329 == 1) goto one10329;
goto two10329;
}
skip10317: ;
if (ran10329) { phase10329 = 1; goto go10317; } one10329: ;
goto cond10329;
body10329: ;
phase10329 = 2; goto go10317; two10329: ;
ran10329 = true;
{
uint64_t at10321 = rt_index(v_s, v_i, 2628);
uint64_t t10321 = ((const uint64_t *)v_s.data)[at10321];
uint64_t item10322 = t10321;
rt_slice t10322 = rt_push(v_found, &item10322, sizeof item10322);
v_found = t10322;
uint64_t t10326 = rt_add(v_i, UINT64_C(1), 2629);
v_i = t10326;
}
}
t10331 = v_found;
}
v_out = t10331;
return v_out;
}
rt_slice rpp_join(rt_slice v_a, rt_slice v_b) {
rt_slice v_out;
(void)v_out;
rt_slice t10372;
{
rt_slice v_whole = v_a;
(void)v_whole;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10370 = false;
rt_num was10370 = 0;
(void)ran10370;
(void)was10370;
int phase10370 = 0;
(void)phase10370;
for (;;) {
goto skip10348;
cond10370: {
uint64_t t10347 = v_b.len;
bool t10348 = (v_i < t10347);
if (!(t10348)) break;
goto body10370;
}
skip10348: ;
goto skip10353;
go10353: {
rt_num t10351 = (rt_num)v_b.len;
bool t10352 = (((rt_num)v_i) <= t10351);
if (!(t10352)) rt_fail(2640, "loop invariant failed");
goto aft10353;
}
skip10353: ;
goto skip10358;
go10358: {
rt_num t10355 = (rt_num)v_b.len;
rt_num t10357 = rt_csub(t10355, ((rt_num)v_i), 2641);
rt_num now10358 = t10357;
if (phase10370 == 1 && !(was10370 >= 0 && now10358 < was10370)) rt_fail(2639, "loop measure did not decrease");
was10370 = now10358;
if (phase10370 == 1) goto one10370;
goto two10370;
}
skip10358: ;
goto go10353;
aft10353: ;
if (ran10370) { phase10370 = 1; goto go10358; } one10370: ;
goto cond10370;
body10370: ;
phase10370 = 2; goto go10358; two10370: ;
ran10370 = true;
{
uint64_t at10362 = rt_index(v_b, v_i, 2643);
uint64_t t10362 = ((const uint64_t *)v_b.data)[at10362];
uint64_t item10363 = t10362;
rt_slice t10363 = rt_push(v_whole, &item10363, sizeof item10363);
v_whole = t10363;
uint64_t t10367 = rt_add(v_i, UINT64_C(1), 2644);
v_i = t10367;
}
}
t10372 = v_whole;
}
v_out = t10372;
return v_out;
}
rt_slice rpp_digits(uint64_t v_n) {
rt_slice v_out;
(void)v_out;
rt_slice t10444;
{
rt_slice t10381 = {0, 0, 0};
rt_slice v_backwards = t10381;
(void)v_backwards;
uint64_t v_left = v_n;
(void)v_left;
bool v_more = true;
(void)v_more;
bool ran10414 = false;
rt_num was10414 = 0;
(void)ran10414;
(void)was10414;
int phase10414 = 0;
(void)phase10414;
for (;;) {
goto skip10387;
cond10414: {
if (!(v_more)) break;
goto body10414;
}
skip10387: ;
goto skip10396;
go10396: {
rt_num t10394;
if (v_more) {
rt_num t10391;
{
t10391 = ((rt_num)UINT64_C(1));
}
t10394 = t10391;
} else {
rt_num t10393;
{
t10393 = ((rt_num)UINT64_C(0));
}
t10394 = t10393;
}
rt_num t10395 = rt_cadd(((rt_num)v_left), t10394, 2657);
rt_num now10396 = t10395;
if (phase10414 == 1 && !(was10414 >= 0 && now10396 < was10414)) rt_fail(2656, "loop measure did not decrease");
was10414 = now10396;
if (phase10414 == 1) goto one10414;
goto two10414;
}
skip10396: ;
if (ran10414) { phase10414 = 1; goto go10396; } one10414: ;
goto cond10414;
body10414: ;
phase10414 = 2; goto go10396; two10414: ;
ran10414 = true;
{
uint64_t t10401 = rt_mod(v_left, UINT64_C(10), 2659);
uint64_t t10402 = rt_add(UINT64_C(48), t10401, 2659);
uint64_t item10403 = t10402;
rt_slice t10403 = rt_push(v_backwards, &item10403, sizeof item10403);
v_backwards = t10403;
uint64_t t10407 = rt_div(v_left, UINT64_C(10), 2660);
v_left = t10407;
bool t10411 = (v_left > UINT64_C(0));
v_more = t10411;
}
}
rt_slice t10416 = {0, 0, 0};
rt_slice v_written = t10416;
(void)v_written;
uint64_t t10419 = v_backwards.len;
uint64_t v_i = t10419;
(void)v_i;
bool ran10442 = false;
rt_num was10442 = 0;
(void)ran10442;
(void)was10442;
int phase10442 = 0;
(void)phase10442;
for (;;) {
goto skip10423;
cond10442: {
bool t10423 = (v_i > UINT64_C(0));
if (!(t10423)) break;
goto body10442;
}
skip10423: ;
goto skip10428;
go10428: {
rt_num t10426 = (rt_num)v_backwards.len;
bool t10427 = (((rt_num)v_i) <= t10426);
if (!(t10427)) rt_fail(2666, "loop invariant failed");
goto aft10428;
}
skip10428: ;
goto skip10430;
go10430: {
rt_num now10430 = ((rt_num)v_i);
if (phase10442 == 1 && !(was10442 >= 0 && now10430 < was10442)) rt_fail(2665, "loop measure did not decrease");
was10442 = now10430;
if (phase10442 == 1) goto one10442;
goto two10442;
}
skip10430: ;
goto go10428;
aft10428: ;
if (ran10442) { phase10442 = 1; goto go10430; } one10442: ;
goto cond10442;
body10442: ;
phase10442 = 2; goto go10430; two10442: ;
ran10442 = true;
{
uint64_t t10433 = rt_sub(v_i, UINT64_C(1), 2669);
v_i = t10433;
uint64_t at10438 = rt_index(v_backwards, v_i, 2670);
uint64_t t10438 = ((const uint64_t *)v_backwards.data)[at10438];
uint64_t item10439 = t10438;
rt_slice t10439 = rt_push(v_written, &item10439, sizeof item10439);
v_written = t10439;
}
}
t10444 = v_written;
}
v_out = t10444;
return v_out;
}
rt_slice rpp_starts(rt_slice v_nodes) {
rt_slice v_out;
(void)v_out;
goto skip10455;
go10455: {
rt_num t10451 = (rt_num)v_out.len;
rt_num t10453 = (rt_num)v_nodes.len;
bool t10454 = (t10451 == t10453);
if (!(t10454)) rt_fail(2679, "starts broke its promise (ensures)");
goto aft10455;
}
skip10455: ;
rt_slice t10534;
{
rt_slice t10459 = {0, 0, 0};
rt_slice v_first = t10459;
(void)v_first;
rt_slice t10462 = {0, 0, 0};
rt_slice v_waiting = t10462;
(void)v_waiting;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10532 = false;
rt_num was10532 = 0;
(void)ran10532;
(void)was10532;
int phase10532 = 0;
(void)phase10532;
for (;;) {
goto skip10469;
cond10532: {
uint64_t t10468 = v_nodes.len;
bool t10469 = (v_i < t10468);
if (!(t10469)) break;
goto body10532;
}
skip10469: ;
goto skip10479;
go10479: {
rt_num t10472 = (rt_num)v_nodes.len;
bool t10473 = (((rt_num)v_i) <= t10472);
bool t10478 = t10473;
if (t10478) {
rt_num t10475 = (rt_num)v_first.len;
bool t10477 = (t10475 == ((rt_num)v_i));
t10478 = t10477;
}
if (!(t10478)) rt_fail(2686, "loop invariant failed");
goto aft10479;
}
skip10479: ;
goto skip10484;
go10484: {
rt_num t10481 = (rt_num)v_nodes.len;
rt_num t10483 = rt_csub(t10481, ((rt_num)v_i), 2687);
rt_num now10484 = t10483;
if (phase10532 == 1 && !(was10532 >= 0 && now10484 < was10532)) rt_fail(2685, "loop measure did not decrease");
was10532 = now10484;
if (phase10532 == 1) goto one10532;
goto two10532;
}
skip10484: ;
goto go10479;
aft10479: ;
if (ran10532) { phase10532 = 1; goto go10484; } one10532: ;
goto cond10532;
body10532: ;
phase10532 = 2; goto go10484; two10532: ;
ran10532 = true;
{
uint64_t v_begin = v_i;
(void)v_begin;
uint64_t at10489 = rt_index(v_nodes, v_i, 2690);
rpps_Node t10489 = ((const rpps_Node *)v_nodes.data)[at10489];
uint64_t t10490 = t10489.f_count;
uint64_t v_left = t10490;
(void)v_left;
bool ran10518 = false;
rt_num was10518 = 0;
(void)ran10518;
(void)was10518;
int phase10518 = 0;
(void)phase10518;
for (;;) {
goto skip10499;
cond10518: {
bool t10494 = (v_left > UINT64_C(0));
bool t10499 = t10494;
if (t10499) {
uint64_t t10496 = v_waiting.len;
bool t10498 = (t10496 > UINT64_C(0));
t10499 = t10498;
}
if (!(t10499)) break;
goto body10518;
}
skip10499: ;
goto skip10502;
go10502: {
rt_num t10501 = (rt_num)v_waiting.len;
rt_num now10502 = t10501;
if (phase10518 == 1 && !(was10518 >= 0 && now10502 < was10518)) rt_fail(2691, "loop measure did not decrease");
was10518 = now10502;
if (phase10518 == 1) goto one10518;
goto two10518;
}
skip10502: ;
if (ran10518) { phase10518 = 1; goto go10502; } one10518: ;
goto cond10518;
body10518: ;
phase10518 = 2; goto go10502; two10518: ;
ran10518 = true;
{
uint64_t t10505 = v_waiting.len;
uint64_t t10507 = rt_sub(t10505, UINT64_C(1), 2694);
uint64_t at10508 = rt_index(v_waiting, t10507, 2694);
uint64_t t10508 = ((const uint64_t *)v_waiting.data)[at10508];
v_begin = t10508;
rt_slice t10511 = rt_pop(v_waiting, 2695);
v_waiting = t10511;
uint64_t t10515 = rt_sub(v_left, UINT64_C(1), 2696);
v_left = t10515;
}
}
uint64_t item10521 = v_begin;
rt_slice t10521 = rt_push(v_first, &item10521, sizeof item10521);
v_first = t10521;
uint64_t item10525 = v_begin;
rt_slice t10525 = rt_push(v_waiting, &item10525, sizeof item10525);
v_waiting = t10525;
uint64_t t10529 = rt_add(v_i, UINT64_C(1), 2700);
v_i = t10529;
}
}
t10534 = v_first;
}
v_out = t10534;
goto go10455;
aft10455: ;
return v_out;
}
rt_slice rpp_children(rt_slice v_nodes, rt_slice v_first, uint64_t v_parent) {
rt_slice v_out;
(void)v_out;
rt_slice t10595;
{
rt_slice t10547 = {0, 0, 0};
rt_slice v_found = t10547;
(void)v_found;
uint64_t t10551 = v_nodes.len;
bool t10552 = (v_parent < t10551);
if (t10552) {
{
uint64_t at10555 = rt_index(v_nodes, v_parent, 2711);
rpps_Node t10555 = ((const rpps_Node *)v_nodes.data)[at10555];
uint64_t t10556 = t10555.f_count;
uint64_t v_left = t10556;
(void)v_left;
uint64_t v_at = v_parent;
(void)v_at;
bool ran10591 = false;
rt_num was10591 = 0;
(void)ran10591;
(void)was10591;
int phase10591 = 0;
(void)phase10591;
for (;;) {
goto skip10571;
cond10591: {
bool t10562 = (v_left > UINT64_C(0));
bool t10566 = t10562;
if (t10566) {
bool t10565 = (UINT64_C(0) < v_at);
t10566 = t10565;
}
bool t10571 = t10566;
if (t10571) {
uint64_t t10569 = v_first.len;
bool t10570 = (v_at <= t10569);
t10571 = t10570;
}
if (!(t10571)) break;
goto body10591;
}
skip10571: ;
goto skip10573;
go10573: {
rt_num now10573 = ((rt_num)v_left);
if (phase10591 == 1 && !(was10591 >= 0 && now10573 < was10591)) rt_fail(2713, "loop measure did not decrease");
was10591 = now10573;
if (phase10591 == 1) goto one10591;
goto two10591;
}
skip10573: ;
if (ran10591) { phase10591 = 1; goto go10573; } one10591: ;
goto cond10591;
body10591: ;
phase10591 = 2; goto go10573; two10591: ;
ran10591 = true;
{
uint64_t t10576 = rt_sub(v_at, UINT64_C(1), 2716);
uint64_t v_child = t10576;
(void)v_child;
uint64_t item10580 = v_child;
rt_slice t10580 = rt_push(v_found, &item10580, sizeof item10580);
v_found = t10580;
uint64_t at10584 = rt_index(v_first, v_child, 2718);
uint64_t t10584 = ((const uint64_t *)v_first.data)[at10584];
v_at = t10584;
uint64_t t10588 = rt_sub(v_left, UINT64_C(1), 2719);
v_left = t10588;
}
}
}
}
t10595 = v_found;
}
v_out = t10595;
return v_out;
}
bool rpp_is_function(rpps_Kind v_kind) {
bool v_yes;
(void)v_yes;
bool t10615;
{
bool t10614;
if (v_kind.tag == rppv_Kind__Function) {
bool t10605;
{
t10605 = true;
}
t10614 = t10605;
} else if (v_kind.tag == rppv_Kind__Extern) {
bool t10609;
{
t10609 = true;
}
t10614 = t10609;
} else {
bool t10612;
{
t10612 = false;
}
t10614 = t10612;
}
t10615 = t10614;
}
v_yes = t10615;
return v_yes;
}
bool rpp_is_contract(rpps_Kind v_kind) {
bool v_yes;
(void)v_yes;
bool t10643;
{
bool t10642;
if (v_kind.tag == rppv_Kind__Requires) {
bool t10625;
{
t10625 = true;
}
t10642 = t10625;
} else if (v_kind.tag == rppv_Kind__Ensures) {
bool t10629;
{
t10629 = true;
}
t10642 = t10629;
} else if (v_kind.tag == rppv_Kind__Invariant) {
bool t10633;
{
t10633 = true;
}
t10642 = t10633;
} else if (v_kind.tag == rppv_Kind__Decreases) {
bool t10637;
{
t10637 = true;
}
t10642 = t10637;
} else {
bool t10640;
{
t10640 = false;
}
t10642 = t10640;
}
t10643 = t10642;
}
v_yes = t10643;
return v_yes;
}
bool rpp_is_int(rpps_Kind v_kind) {
bool v_yes;
(void)v_yes;
bool t10659;
{
bool t10658;
if (v_kind.tag == rppv_Kind__Int) {
bool t10653;
{
t10653 = true;
}
t10658 = t10653;
} else {
bool t10656;
{
t10656 = false;
}
t10658 = t10656;
}
t10659 = t10658;
}
v_yes = t10659;
return v_yes;
}
rt_slice rpp_names_in(rt_slice v_nodes, rt_slice v_first, uint64_t v_at) {
rt_slice v_out;
(void)v_out;
rt_slice t10719;
{
rt_slice t10674 = rpp_children(v_nodes, v_first, v_at);
rt_slice v_parts = t10674;
(void)v_parts;
rt_slice t10677 = {0, 0, 0};
rt_slice v_found = t10677;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10717 = false;
rt_num was10717 = 0;
(void)ran10717;
(void)was10717;
int phase10717 = 0;
(void)phase10717;
for (;;) {
goto skip10684;
cond10717: {
uint64_t t10683 = v_parts.len;
bool t10684 = (v_i < t10683);
if (!(t10684)) break;
goto body10717;
}
skip10684: ;
goto skip10689;
go10689: {
rt_num t10687 = (rt_num)v_parts.len;
bool t10688 = (((rt_num)v_i) <= t10687);
if (!(t10688)) rt_fail(2756, "loop invariant failed");
goto aft10689;
}
skip10689: ;
goto skip10694;
go10694: {
rt_num t10691 = (rt_num)v_parts.len;
rt_num t10693 = rt_csub(t10691, ((rt_num)v_i), 2757);
rt_num now10694 = t10693;
if (phase10717 == 1 && !(was10717 >= 0 && now10694 < was10717)) rt_fail(2755, "loop measure did not decrease");
was10717 = now10694;
if (phase10717 == 1) goto one10717;
goto two10717;
}
skip10694: ;
goto go10689;
aft10689: ;
if (ran10717) { phase10717 = 1; goto go10694; } one10717: ;
goto cond10717;
body10717: ;
phase10717 = 2; goto go10694; two10717: ;
ran10717 = true;
{
uint64_t at10697 = rt_index(v_parts, v_i, 2759);
uint64_t t10697 = ((const uint64_t *)v_parts.data)[at10697];
uint64_t v_c = t10697;
(void)v_c;
uint64_t t10701 = v_nodes.len;
bool t10702 = (v_c < t10701);
if (t10702) {
{
uint64_t at10706 = rt_index(v_nodes, v_c, 2760);
rpps_Node t10706 = ((const rpps_Node *)v_nodes.data)[at10706];
rpps_Span t10707 = rpp_span_of(t10706);
rpps_Span item10708 = t10707;
rt_slice t10708 = rt_push(v_found, &item10708, sizeof item10708);
v_found = t10708;
}
}
uint64_t t10714 = rt_add(v_i, UINT64_C(1), 2761);
v_i = t10714;
}
}
t10719 = v_found;
}
v_out = t10719;
return v_out;
}
rpps_Decl rpp_declaration(rt_slice v_nodes, rt_slice v_first, uint64_t v_at) {
rpps_Decl v_out;
(void)v_out;
rt_num t10731 = (rt_num)v_nodes.len;
bool t10732 = (((rt_num)v_at) < t10731);
if (!(t10732)) rt_fail(2767, "requires failed calling declaration");
rpps_Decl t10827;
{
rt_slice t10739 = rpp_children(v_nodes, v_first, v_at);
rt_slice v_parts = t10739;
(void)v_parts;
uint64_t v_params = UINT64_C(0);
(void)v_params;
bool v_measured = false;
(void)v_measured;
rt_slice t10746 = {0, 0, 0};
rt_slice v_effects_ = t10746;
(void)v_effects_;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10810 = false;
rt_num was10810 = 0;
(void)ran10810;
(void)was10810;
int phase10810 = 0;
(void)phase10810;
for (;;) {
goto skip10753;
cond10810: {
uint64_t t10752 = v_parts.len;
bool t10753 = (v_i < t10752);
if (!(t10753)) break;
goto body10810;
}
skip10753: ;
goto skip10762;
go10762: {
rt_num t10756 = (rt_num)v_parts.len;
bool t10757 = (((rt_num)v_i) <= t10756);
bool t10761 = t10757;
if (t10761) {
bool t10760 = (((rt_num)v_params) <= ((rt_num)v_i));
t10761 = t10760;
}
if (!(t10761)) rt_fail(2776, "loop invariant failed");
goto aft10762;
}
skip10762: ;
goto skip10767;
go10767: {
rt_num t10764 = (rt_num)v_parts.len;
rt_num t10766 = rt_csub(t10764, ((rt_num)v_i), 2777);
rt_num now10767 = t10766;
if (phase10810 == 1 && !(was10810 >= 0 && now10767 < was10810)) rt_fail(2775, "loop measure did not decrease");
was10810 = now10767;
if (phase10810 == 1) goto one10810;
goto two10810;
}
skip10767: ;
goto go10762;
aft10762: ;
if (ran10810) { phase10810 = 1; goto go10767; } one10810: ;
goto cond10810;
body10810: ;
phase10810 = 2; goto go10767; two10810: ;
ran10810 = true;
{
uint64_t at10770 = rt_index(v_parts, v_i, 2779);
uint64_t t10770 = ((const uint64_t *)v_parts.data)[at10770];
uint64_t v_c = t10770;
(void)v_c;
uint64_t t10774 = v_nodes.len;
bool t10775 = (v_c < t10774);
if (t10775) {
{
uint64_t at10778 = rt_index(v_nodes, v_c, 2781);
rpps_Node t10778 = ((const rpps_Node *)v_nodes.data)[at10778];
rpps_Kind t10779 = t10778.f_kind;
if (t10779.tag == rppv_Kind__Param) {
{
uint64_t t10783 = rt_add(v_params, UINT64_C(1), 2782);
v_params = t10783;
}
} else if (t10779.tag == rppv_Kind__Decreases) {
{
v_measured = true;
}
} else if (t10779.tag == rppv_Kind__Effects) {
{
rt_slice t10796 = rpp_names_in(v_nodes, v_first, v_c);
v_effects_ = t10796;
}
} else {
{
}
}
}
}
uint64_t t10807 = rt_add(v_i, UINT64_C(1), 2788);
v_i = t10807;
}
}
uint64_t at10813 = rt_index(v_nodes, v_at, 2790);
rpps_Node t10813 = ((const rpps_Node *)v_nodes.data)[at10813];
rpps_Span t10814 = rpp_span_of(t10813);
rpps_Span v_name = t10814;
(void)v_name;
rpps_Decl t10826 = {.f_at = v_at, .f_name = v_name, .f_params = v_params, .f_declared = v_effects_, .f_measured = v_measured, };
t10827 = t10826;
}
v_out = t10827;
return v_out;
}
rt_slice rpp_declarations(rt_slice v_nodes, rt_slice v_first) {
rt_slice v_out;
(void)v_out;
rt_slice t10877;
{
rt_slice t10838 = {0, 0, 0};
rt_slice v_found = t10838;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran10875 = false;
rt_num was10875 = 0;
(void)ran10875;
(void)was10875;
int phase10875 = 0;
(void)phase10875;
for (;;) {
goto skip10845;
cond10875: {
uint64_t t10844 = v_nodes.len;
bool t10845 = (v_i < t10844);
if (!(t10845)) break;
goto body10875;
}
skip10845: ;
goto skip10850;
go10850: {
rt_num t10848 = (rt_num)v_nodes.len;
bool t10849 = (((rt_num)v_i) <= t10848);
if (!(t10849)) rt_fail(2800, "loop invariant failed");
goto aft10850;
}
skip10850: ;
goto skip10855;
go10855: {
rt_num t10852 = (rt_num)v_nodes.len;
rt_num t10854 = rt_csub(t10852, ((rt_num)v_i), 2801);
rt_num now10855 = t10854;
if (phase10875 == 1 && !(was10875 >= 0 && now10855 < was10875)) rt_fail(2799, "loop measure did not decrease");
was10875 = now10855;
if (phase10875 == 1) goto one10875;
goto two10875;
}
skip10855: ;
goto go10850;
aft10850: ;
if (ran10875) { phase10875 = 1; goto go10855; } one10875: ;
goto cond10875;
body10875: ;
phase10875 = 2; goto go10855; two10875: ;
ran10875 = true;
{
uint64_t at10858 = rt_index(v_nodes, v_i, 2803);
rpps_Node t10858 = ((const rpps_Node *)v_nodes.data)[at10858];
rpps_Kind t10859 = t10858.f_kind;
bool t10860 = rpp_is_function(t10859);
if (t10860) {
{
rpps_Decl t10865 = rpp_declaration(v_nodes, v_first, v_i);
rpps_Decl item10866 = t10865;
rt_slice t10866 = rt_push(v_found, &item10866, sizeof item10866);
v_found = t10866;
}
}
uint64_t t10872 = rt_add(v_i, UINT64_C(1), 2806);
v_i = t10872;
}
}
t10877 = v_found;
}
v_out = t10877;
return v_out;
}
uint64_t rpp_find(rt_slice v_s, rt_slice v_decls, rpps_Span v_name) {
uint64_t v_out;
(void)v_out;
goto skip10891;
go10891: {
rt_num t10889 = (rt_num)v_decls.len;
bool t10890 = (((rt_num)v_out) <= t10889);
if (!(t10890)) rt_fail(2815, "find broke its promise (ensures)");
goto aft10891;
}
skip10891: ;
uint64_t t10940;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t t10896 = v_decls.len;
uint64_t v_found = t10896;
(void)v_found;
bool ran10938 = false;
rt_num was10938 = 0;
(void)ran10938;
(void)was10938;
int phase10938 = 0;
(void)phase10938;
for (;;) {
goto skip10901;
cond10938: {
uint64_t t10900 = v_decls.len;
bool t10901 = (v_i < t10900);
if (!(t10901)) break;
goto body10938;
}
skip10901: ;
goto skip10911;
go10911: {
rt_num t10904 = (rt_num)v_decls.len;
bool t10905 = (((rt_num)v_i) <= t10904);
bool t10910 = t10905;
if (t10910) {
rt_num t10908 = (rt_num)v_decls.len;
bool t10909 = (((rt_num)v_found) <= t10908);
t10910 = t10909;
}
if (!(t10910)) rt_fail(2821, "loop invariant failed");
goto aft10911;
}
skip10911: ;
goto skip10916;
go10916: {
rt_num t10913 = (rt_num)v_decls.len;
rt_num t10915 = rt_csub(t10913, ((rt_num)v_i), 2822);
rt_num now10916 = t10915;
if (phase10938 == 1 && !(was10938 >= 0 && now10916 < was10938)) rt_fail(2820, "loop measure did not decrease");
was10938 = now10916;
if (phase10938 == 1) goto one10938;
goto two10938;
}
skip10916: ;
goto go10911;
aft10911: ;
if (ran10938) { phase10938 = 1; goto go10916; } one10938: ;
goto cond10938;
body10938: ;
phase10938 = 2; goto go10916; two10938: ;
ran10938 = true;
{
uint64_t t10919 = v_decls.len;
bool t10920 = (v_found == t10919);
bool t10928 = t10920;
if (t10928) {
uint64_t at10924 = rt_index(v_decls, v_i, 2824);
rpps_Decl t10924 = ((const rpps_Decl *)v_decls.data)[at10924];
rpps_Span t10925 = t10924.f_name;
bool t10927 = rpp_same(v_s, t10925, v_name);
t10928 = t10927;
}
if (t10928) {
{
v_found = v_i;
}
}
uint64_t t10935 = rt_add(v_i, UINT64_C(1), 2825);
v_i = t10935;
}
}
t10940 = v_found;
}
v_out = t10940;
goto go10891;
aft10891: ;
return v_out;
}
bool rpp_has_effect(rt_slice v_s, rt_slice v_list, rpps_Span v_wanted) {
bool v_yes;
(void)v_yes;
bool t10986;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_found = false;
(void)v_found;
bool ran10984 = false;
rt_num was10984 = 0;
(void)ran10984;
(void)was10984;
int phase10984 = 0;
(void)phase10984;
for (;;) {
goto skip10958;
cond10984: {
uint64_t t10957 = v_list.len;
bool t10958 = (v_i < t10957);
if (!(t10958)) break;
goto body10984;
}
skip10958: ;
goto skip10963;
go10963: {
rt_num t10961 = (rt_num)v_list.len;
bool t10962 = (((rt_num)v_i) <= t10961);
if (!(t10962)) rt_fail(2836, "loop invariant failed");
goto aft10963;
}
skip10963: ;
goto skip10968;
go10968: {
rt_num t10965 = (rt_num)v_list.len;
rt_num t10967 = rt_csub(t10965, ((rt_num)v_i), 2837);
rt_num now10968 = t10967;
if (phase10984 == 1 && !(was10984 >= 0 && now10968 < was10984)) rt_fail(2835, "loop measure did not decrease");
was10984 = now10968;
if (phase10984 == 1) goto one10984;
goto two10984;
}
skip10968: ;
goto go10963;
aft10963: ;
if (ran10984) { phase10984 = 1; goto go10968; } one10984: ;
goto cond10984;
body10984: ;
phase10984 = 2; goto go10968; two10984: ;
ran10984 = true;
{
uint64_t at10972 = rt_index(v_list, v_i, 2839);
rpps_Span t10972 = ((const rpps_Span *)v_list.data)[at10972];
bool t10974 = rpp_same(v_s, t10972, v_wanted);
if (t10974) {
{
v_found = true;
}
}
uint64_t t10981 = rt_add(v_i, UINT64_C(1), 2840);
v_i = t10981;
}
}
t10986 = v_found;
}
v_yes = t10986;
return v_yes;
}
bool rpp_allows(rt_slice v_s, rt_slice v_list, rt_slice v_word) {
bool v_yes;
(void)v_yes;
bool t11032;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_found = false;
(void)v_found;
bool ran11030 = false;
rt_num was11030 = 0;
(void)ran11030;
(void)was11030;
int phase11030 = 0;
(void)phase11030;
for (;;) {
goto skip11004;
cond11030: {
uint64_t t11003 = v_list.len;
bool t11004 = (v_i < t11003);
if (!(t11004)) break;
goto body11030;
}
skip11004: ;
goto skip11009;
go11009: {
rt_num t11007 = (rt_num)v_list.len;
bool t11008 = (((rt_num)v_i) <= t11007);
if (!(t11008)) rt_fail(2851, "loop invariant failed");
goto aft11009;
}
skip11009: ;
goto skip11014;
go11014: {
rt_num t11011 = (rt_num)v_list.len;
rt_num t11013 = rt_csub(t11011, ((rt_num)v_i), 2852);
rt_num now11014 = t11013;
if (phase11030 == 1 && !(was11030 >= 0 && now11014 < was11030)) rt_fail(2850, "loop measure did not decrease");
was11030 = now11014;
if (phase11030 == 1) goto one11030;
goto two11030;
}
skip11014: ;
goto go11009;
aft11009: ;
if (ran11030) { phase11030 = 1; goto go11014; } one11030: ;
goto cond11030;
body11030: ;
phase11030 = 2; goto go11014; two11030: ;
ran11030 = true;
{
uint64_t at11018 = rt_index(v_list, v_i, 2854);
rpps_Span t11018 = ((const rpps_Span *)v_list.data)[at11018];
bool t11020 = rpp_reads(v_s, t11018, v_word);
if (t11020) {
{
v_found = true;
}
}
uint64_t t11027 = rt_add(v_i, UINT64_C(1), 2855);
v_i = t11027;
}
}
t11032 = v_found;
}
v_yes = t11032;
return v_yes;
}
bool rpp_known_effect(rt_slice v_s, rpps_Span v_e) {
bool v_yes;
(void)v_yes;
bool t11085;
{
rt_slice t11043 = {s11043, 5, 0};
bool t11044 = rpp_reads(v_s, v_e, t11043);
bool t11049 = t11044;
if (!t11049) {
rt_slice t11047 = {s11047, 5, 0};
bool t11048 = rpp_reads(v_s, v_e, t11047);
t11049 = t11048;
}
bool t11054 = t11049;
if (!t11054) {
rt_slice t11052 = {s11052, 5, 0};
bool t11053 = rpp_reads(v_s, v_e, t11052);
t11054 = t11053;
}
bool t11059 = t11054;
if (!t11059) {
rt_slice t11057 = {s11057, 7, 0};
bool t11058 = rpp_reads(v_s, v_e, t11057);
t11059 = t11058;
}
bool t11064 = t11059;
if (!t11064) {
rt_slice t11062 = {s11062, 4, 0};
bool t11063 = rpp_reads(v_s, v_e, t11062);
t11064 = t11063;
}
bool t11069 = t11064;
if (!t11069) {
rt_slice t11067 = {s11067, 5, 0};
bool t11068 = rpp_reads(v_s, v_e, t11067);
t11069 = t11068;
}
bool t11074 = t11069;
if (!t11074) {
rt_slice t11072 = {s11072, 3, 0};
bool t11073 = rpp_reads(v_s, v_e, t11072);
t11074 = t11073;
}
bool t11079 = t11074;
if (!t11079) {
rt_slice t11077 = {s11077, 2, 0};
bool t11078 = rpp_reads(v_s, v_e, t11077);
t11079 = t11078;
}
bool t11084 = t11079;
if (!t11084) {
rt_slice t11082 = {s11082, 2, 0};
bool t11083 = rpp_reads(v_s, v_e, t11082);
t11084 = t11083;
}
t11085 = t11084;
}
v_yes = t11085;
return v_yes;
}
rpps_Problem rpp_problem(rt_slice v_s, rpps_Rule v_rule, rpps_Span v_within, rpps_Span v_name, rt_slice v_effect, uint64_t v_count) {
rpps_Problem v_out;
(void)v_out;
rpps_Problem t11125;
{
rt_slice t11105 = rpp_text(v_s, v_within);
rt_slice v_caller = t11105;
(void)v_caller;
rt_slice t11109 = rpp_text(v_s, v_name);
rt_slice v_named = t11109;
(void)v_named;
uint64_t t11114 = v_name.f_from;
rpps_Problem t11124 = {.f_rule = v_rule, .f_at = t11114, .f_within = v_caller, .f_name = v_named, .f_effect = v_effect, .f_count = v_count, };
t11125 = t11124;
}
v_out = t11125;
return v_out;
}
rt_slice rpp_require(rt_slice v_s, rpps_Decl v_caller, rpps_Span v_name, rt_slice v_effect, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t11164;
{
rt_slice v_out = v_found;
(void)v_out;
rt_slice t11145 = v_caller.f_declared;
bool t11147 = rpp_allows(v_s, t11145, v_effect);
bool t11148 = !(t11147);
if (t11148) {
{
rpps_Rule t11152 = {.tag = rppv_Rule__MissingEffect};
rpps_Span t11154 = v_caller.f_name;
rpps_Problem t11158 = rpp_problem(v_s, t11152, t11154, v_name, v_effect, UINT64_C(0));
rpps_Problem item11159 = t11158;
rt_slice t11159 = rt_push(v_out, &item11159, sizeof item11159);
v_out = t11159;
}
}
t11164 = v_out;
}
v_out = t11164;
return v_out;
}
rt_slice rpp_arity(rt_slice v_s, rpps_Decl v_caller, rpps_Node v_call, uint64_t v_wanted, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t11202;
{
rt_slice v_out = v_found;
(void)v_out;
uint64_t t11183 = v_call.f_count;
bool t11185 = (t11183 != v_wanted);
if (t11185) {
{
rpps_Rule t11189 = {.tag = rppv_Rule__ArgumentCount};
rpps_Span t11191 = v_caller.f_name;
rpps_Span t11193 = rpp_span_of(v_call);
rt_slice t11194 = {s11194, 0, 0};
rpps_Problem t11196 = rpp_problem(v_s, t11189, t11191, t11193, t11194, v_wanted);
rpps_Problem item11197 = t11196;
rt_slice t11197 = rt_push(v_out, &item11197, sizeof item11197);
v_out = t11197;
}
}
t11202 = v_out;
}
v_out = t11202;
return v_out;
}
rt_slice rpp_check_native(rt_slice v_s, rpps_Decl v_caller, rpps_Node v_call, bool v_contract, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t11287;
{
rpps_Span t11219 = rpp_span_of(v_call);
rpps_Span v_name = t11219;
(void)v_name;
rt_slice t11223 = {s11223, 10, 0};
bool t11224 = rpp_reads(v_s, v_name, t11223);
bool v_writes = t11224;
(void)v_writes;
uint64_t t11234;
if (v_writes) {
uint64_t t11231;
{
t11231 = UINT64_C(2);
}
t11234 = t11231;
} else {
uint64_t t11233;
{
t11233 = UINT64_C(1);
}
t11234 = t11233;
}
rt_slice t11236 = rpp_arity(v_s, v_caller, v_call, t11234, v_found);
rt_slice v_out = t11236;
(void)v_out;
if (v_contract) {
{
rpps_Rule t11242 = {.tag = rppv_Rule__ImpureContract};
rpps_Span t11244 = v_caller.f_name;
rt_slice t11246 = {s11246, 0, 0};
rpps_Problem t11248 = rpp_problem(v_s, t11242, t11244, v_name, t11246, UINT64_C(0));
rpps_Problem item11249 = t11248;
rt_slice t11249 = rt_push(v_out, &item11249, sizeof item11249);
v_out = t11249;
}
} else {
{
rt_slice t11254 = {s11254, 5, 0};
bool t11255 = rpp_reads(v_s, v_name, t11254);
if (t11255) {
{
rt_slice t11259 = {s11259, 2, 0};
rt_slice t11261 = rpp_require(v_s, v_caller, v_name, t11259, v_out);
v_out = t11261;
}
} else {
{
bool t11265 = !(v_writes);
if (t11265) {
{
rt_slice t11269 = {s11269, 5, 0};
rt_slice t11271 = rpp_require(v_s, v_caller, v_name, t11269, v_out);
v_out = t11271;
}
}
rt_slice t11278 = {s11278, 2, 0};
rt_slice t11280 = rpp_require(v_s, v_caller, v_name, t11278, v_out);
v_out = t11280;
}
}
}
}
t11287 = v_out;
}
v_out = t11287;
return v_out;
}
rt_slice rpp_check_call(rt_slice v_s, rt_slice v_decls, rpps_Decl v_caller, rpps_Node v_call, bool v_contract, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t11509;
{
rpps_Span t11306 = rpp_span_of(v_call);
rpps_Span v_name = t11306;
(void)v_name;
rpps_Span t11309 = v_caller.f_name;
rpps_Span v_me = t11309;
(void)v_me;
rt_slice v_out = v_found;
(void)v_out;
rt_slice t11315 = {s11315, 3, 0};
bool t11316 = rpp_reads(v_s, v_name, t11315);
bool t11321 = t11316;
if (!t11321) {
rt_slice t11319 = {s11319, 3, 0};
bool t11320 = rpp_reads(v_s, v_name, t11319);
t11321 = t11320;
}
if (t11321) {
{
rt_slice t11327 = rpp_arity(v_s, v_caller, v_call, UINT64_C(1), v_out);
v_out = t11327;
}
} else {
{
rt_slice t11332 = {s11332, 4, 0};
bool t11333 = rpp_reads(v_s, v_name, t11332);
if (t11333) {
{
rt_slice t11339 = rpp_arity(v_s, v_caller, v_call, UINT64_C(2), v_out);
v_out = t11339;
uint64_t t11342 = v_call.f_count;
bool t11344 = (t11342 == UINT64_C(2));
bool t11346 = t11344;
if (t11346) {
t11346 = v_contract;
}
if (t11346) {
{
rpps_Rule t11350 = {.tag = rppv_Rule__ListInContract};
rt_slice t11353 = {s11353, 0, 0};
rpps_Problem t11355 = rpp_problem(v_s, t11350, v_me, v_name, t11353, UINT64_C(0));
rpps_Problem item11356 = t11355;
rt_slice t11356 = rt_push(v_out, &item11356, sizeof item11356);
v_out = t11356;
}
} else {
{
uint64_t t11360 = v_call.f_count;
bool t11362 = (t11360 == UINT64_C(2));
bool t11369 = t11362;
if (t11369) {
rt_slice t11365 = v_caller.f_declared;
rt_slice t11366 = {s11366, 5, 0};
bool t11367 = rpp_allows(v_s, t11365, t11366);
bool t11368 = !(t11367);
t11369 = t11368;
}
if (t11369) {
{
rpps_Rule t11373 = {.tag = rppv_Rule__NeedsAlloc};
rt_slice t11376 = {s11376, 0, 0};
rpps_Problem t11378 = rpp_problem(v_s, t11373, v_me, v_name, t11376, UINT64_C(0));
rpps_Problem item11379 = t11378;
rt_slice t11379 = rt_push(v_out, &item11379, sizeof item11379);
v_out = t11379;
}
}
}
}
}
} else {
{
rt_slice t11388 = {s11388, 9, 0};
bool t11389 = rpp_reads(v_s, v_name, t11388);
bool t11394 = t11389;
if (!t11394) {
rt_slice t11392 = {s11392, 10, 0};
bool t11393 = rpp_reads(v_s, v_name, t11392);
t11394 = t11393;
}
bool t11399 = t11394;
if (!t11399) {
rt_slice t11397 = {s11397, 5, 0};
bool t11398 = rpp_reads(v_s, v_name, t11397);
t11399 = t11398;
}
if (t11399) {
{
rt_slice t11405 = rpp_check_native(v_s, v_caller, v_call, v_contract, v_out);
v_out = t11405;
}
} else {
{
uint64_t t11411 = rpp_find(v_s, v_decls, v_name);
uint64_t v_j = t11411;
(void)v_j;
uint64_t t11415 = v_decls.len;
bool t11416 = (v_j < t11415);
if (t11416) {
{
uint64_t at11419 = rt_index(v_decls, v_j, 2938);
rpps_Decl t11419 = ((const rpps_Decl *)v_decls.data)[at11419];
rpps_Decl v_callee = t11419;
(void)v_callee;
uint64_t t11425 = v_callee.f_params;
rt_slice t11427 = rpp_arity(v_s, v_caller, v_call, t11425, v_out);
v_out = t11427;
bool t11435 = v_contract;
if (t11435) {
rt_slice t11431 = v_callee.f_declared;
uint64_t t11432 = t11431.len;
bool t11434 = (t11432 > UINT64_C(0));
t11435 = t11434;
}
if (t11435) {
{
rpps_Rule t11439 = {.tag = rppv_Rule__ImpureContract};
rt_slice t11442 = {s11442, 0, 0};
rpps_Problem t11444 = rpp_problem(v_s, t11439, v_me, v_name, t11442, UINT64_C(0));
rpps_Problem item11445 = t11444;
rt_slice t11445 = rt_push(v_out, &item11445, sizeof item11445);
v_out = t11445;
}
}
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran11487 = false;
rt_num was11487 = 0;
(void)ran11487;
(void)was11487;
int phase11487 = 0;
(void)phase11487;
for (;;) {
goto skip11455;
cond11487: {
rt_slice t11453 = v_callee.f_declared;
uint64_t t11454 = t11453.len;
bool t11455 = (v_k < t11454);
if (!(t11455)) break;
goto body11487;
}
skip11455: ;
goto skip11461;
go11461: {
rt_slice t11458 = v_callee.f_declared;
rt_num t11459 = (rt_num)t11458.len;
bool t11460 = (((rt_num)v_k) <= t11459);
if (!(t11460)) rt_fail(2945, "loop invariant failed");
goto aft11461;
}
skip11461: ;
goto skip11467;
go11467: {
rt_slice t11463 = v_callee.f_declared;
rt_num t11464 = (rt_num)t11463.len;
rt_num t11466 = rt_csub(t11464, ((rt_num)v_k), 2946);
rt_num now11467 = t11466;
if (phase11487 == 1 && !(was11487 >= 0 && now11467 < was11487)) rt_fail(2944, "loop measure did not decrease");
was11487 = now11467;
if (phase11487 == 1) goto one11487;
goto two11487;
}
skip11467: ;
goto go11461;
aft11461: ;
if (ran11487) { phase11487 = 1; goto go11467; } one11487: ;
goto cond11487;
body11487: ;
phase11487 = 2; goto go11467; two11487: ;
ran11487 = true;
{
rt_slice t11470 = v_callee.f_declared;
uint64_t at11472 = rt_index(t11470, v_k, 2948);
rpps_Span t11472 = ((const rpps_Span *)t11470.data)[at11472];
rt_slice t11473 = rpp_text(v_s, t11472);
rt_slice v_needed = t11473;
(void)v_needed;
rt_slice t11480 = rpp_require(v_s, v_caller, v_name, v_needed, v_out);
v_out = t11480;
uint64_t t11484 = rt_add(v_k, UINT64_C(1), 2950);
v_k = t11484;
}
}
}
} else {
{
rpps_Rule t11492 = {.tag = rppv_Rule__UnknownFunction};
rt_slice t11495 = {s11495, 0, 0};
rpps_Problem t11497 = rpp_problem(v_s, t11492, v_me, v_name, t11495, UINT64_C(0));
rpps_Problem item11498 = t11497;
rt_slice t11498 = rt_push(v_out, &item11498, sizeof item11498);
v_out = t11498;
}
}
}
}
}
}
}
}
t11509 = v_out;
}
v_out = t11509;
return v_out;
}
rt_slice rpp_contract_ranges(rt_slice v_nodes, rt_slice v_first, uint64_t v_from, uint64_t v_to) {
rt_slice v_out;
(void)v_out;
rt_slice t11574;
{
rt_slice t11524 = {0, 0, 0};
rt_slice v_found = t11524;
(void)v_found;
uint64_t v_i = v_from;
(void)v_i;
bool ran11572 = false;
rt_num was11572 = 0;
(void)ran11572;
(void)was11572;
int phase11572 = 0;
(void)phase11572;
for (;;) {
goto skip11540;
cond11572: {
bool t11530 = (v_i < v_to);
bool t11535 = t11530;
if (t11535) {
uint64_t t11533 = v_nodes.len;
bool t11534 = (v_i < t11533);
t11535 = t11534;
}
bool t11540 = t11535;
if (t11540) {
uint64_t t11538 = v_first.len;
bool t11539 = (v_i < t11538);
t11540 = t11539;
}
if (!(t11540)) break;
goto body11572;
}
skip11540: ;
goto skip11544;
go11544: {
bool t11543 = (((rt_num)v_from) <= ((rt_num)v_i));
if (!(t11543)) rt_fail(2966, "loop invariant failed");
goto aft11544;
}
skip11544: ;
goto skip11549;
go11549: {
rt_num t11546 = (rt_num)v_nodes.len;
rt_num t11548 = rt_csub(t11546, ((rt_num)v_i), 2967);
rt_num now11549 = t11548;
if (phase11572 == 1 && !(was11572 >= 0 && now11549 < was11572)) rt_fail(2965, "loop measure did not decrease");
was11572 = now11549;
if (phase11572 == 1) goto one11572;
goto two11572;
}
skip11549: ;
goto go11544;
aft11544: ;
if (ran11572) { phase11572 = 1; goto go11549; } one11572: ;
goto cond11572;
body11572: ;
phase11572 = 2; goto go11549; two11572: ;
ran11572 = true;
{
uint64_t at11552 = rt_index(v_nodes, v_i, 2969);
rpps_Node t11552 = ((const rpps_Node *)v_nodes.data)[at11552];
rpps_Kind t11553 = t11552.f_kind;
bool t11554 = rpp_is_contract(t11553);
if (t11554) {
{
uint64_t at11558 = rt_index(v_first, v_i, 2970);
uint64_t t11558 = ((const uint64_t *)v_first.data)[at11558];
rpps_Edge t11562 = {.f_from = t11558, .f_to = v_i, };
rpps_Edge item11563 = t11562;
rt_slice t11563 = rt_push(v_found, &item11563, sizeof item11563);
v_found = t11563;
}
}
uint64_t t11569 = rt_add(v_i, UINT64_C(1), 2972);
v_i = t11569;
}
}
t11574 = v_found;
}
v_out = t11574;
return v_out;
}
bool rpp_inside(rt_slice v_ranges, uint64_t v_at) {
bool v_yes;
(void)v_yes;
bool t11625;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_found = false;
(void)v_found;
bool ran11623 = false;
rt_num was11623 = 0;
(void)ran11623;
(void)was11623;
int phase11623 = 0;
(void)phase11623;
for (;;) {
goto skip11590;
cond11623: {
uint64_t t11589 = v_ranges.len;
bool t11590 = (v_i < t11589);
if (!(t11590)) break;
goto body11623;
}
skip11590: ;
goto skip11595;
go11595: {
rt_num t11593 = (rt_num)v_ranges.len;
bool t11594 = (((rt_num)v_i) <= t11593);
if (!(t11594)) rt_fail(2983, "loop invariant failed");
goto aft11595;
}
skip11595: ;
goto skip11600;
go11600: {
rt_num t11597 = (rt_num)v_ranges.len;
rt_num t11599 = rt_csub(t11597, ((rt_num)v_i), 2984);
rt_num now11600 = t11599;
if (phase11623 == 1 && !(was11623 >= 0 && now11600 < was11623)) rt_fail(2982, "loop measure did not decrease");
was11623 = now11600;
if (phase11623 == 1) goto one11623;
goto two11623;
}
skip11600: ;
goto go11595;
aft11595: ;
if (ran11623) { phase11623 = 1; goto go11600; } one11623: ;
goto cond11623;
body11623: ;
phase11623 = 2; goto go11600; two11623: ;
ran11623 = true;
{
uint64_t at11603 = rt_index(v_ranges, v_i, 2986);
rpps_Edge t11603 = ((const rpps_Edge *)v_ranges.data)[at11603];
uint64_t t11604 = t11603.f_from;
bool t11606 = (t11604 <= v_at);
bool t11613 = t11606;
if (t11613) {
uint64_t at11610 = rt_index(v_ranges, v_i, 2986);
rpps_Edge t11610 = ((const rpps_Edge *)v_ranges.data)[at11610];
uint64_t t11611 = t11610.f_to;
bool t11612 = (v_at <= t11611);
t11613 = t11612;
}
if (t11613) {
{
v_found = true;
}
}
uint64_t t11620 = rt_add(v_i, UINT64_C(1), 2987);
v_i = t11620;
}
}
t11625 = v_found;
}
v_yes = t11625;
return v_yes;
}
bool rpp_constant(rt_slice v_nodes, rt_slice v_first, uint64_t v_at) {
bool v_yes;
(void)v_yes;
bool t11686;
{
rt_slice t11640 = rpp_children(v_nodes, v_first, v_at);
rt_slice v_parts = t11640;
(void)v_parts;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_plain = true;
(void)v_plain;
bool ran11684 = false;
rt_num was11684 = 0;
(void)ran11684;
(void)was11684;
int phase11684 = 0;
(void)phase11684;
for (;;) {
goto skip11649;
cond11684: {
uint64_t t11648 = v_parts.len;
bool t11649 = (v_i < t11648);
if (!(t11649)) break;
goto body11684;
}
skip11649: ;
goto skip11654;
go11654: {
rt_num t11652 = (rt_num)v_parts.len;
bool t11653 = (((rt_num)v_i) <= t11652);
if (!(t11653)) rt_fail(3000, "loop invariant failed");
goto aft11654;
}
skip11654: ;
goto skip11659;
go11659: {
rt_num t11656 = (rt_num)v_parts.len;
rt_num t11658 = rt_csub(t11656, ((rt_num)v_i), 3001);
rt_num now11659 = t11658;
if (phase11684 == 1 && !(was11684 >= 0 && now11659 < was11684)) rt_fail(2999, "loop measure did not decrease");
was11684 = now11659;
if (phase11684 == 1) goto one11684;
goto two11684;
}
skip11659: ;
goto go11654;
aft11654: ;
if (ran11684) { phase11684 = 1; goto go11659; } one11684: ;
goto cond11684;
body11684: ;
phase11684 = 2; goto go11659; two11684: ;
ran11684 = true;
{
uint64_t at11662 = rt_index(v_parts, v_i, 3003);
uint64_t t11662 = ((const uint64_t *)v_parts.data)[at11662];
uint64_t v_c = t11662;
(void)v_c;
uint64_t t11666 = v_nodes.len;
bool t11667 = (v_c < t11666);
bool t11674 = t11667;
if (t11674) {
uint64_t at11670 = rt_index(v_nodes, v_c, 3004);
rpps_Node t11670 = ((const rpps_Node *)v_nodes.data)[at11670];
rpps_Kind t11671 = t11670.f_kind;
bool t11672 = rpp_is_int(t11671);
bool t11673 = !(t11672);
t11674 = t11673;
}
if (t11674) {
{
v_plain = false;
}
}
uint64_t t11681 = rt_add(v_i, UINT64_C(1), 3005);
v_i = t11681;
}
}
t11686 = v_plain;
}
v_yes = t11686;
return v_yes;
}
rt_slice rpp_check_function(rt_slice v_s, rt_slice v_nodes, rt_slice v_first, rt_slice v_decls, rpps_Decl v_me, rt_slice v_found) {
rt_slice v_out;
(void)v_out;
rt_slice t11879;
{
rt_slice v_out = v_found;
(void)v_out;
uint64_t v_e = UINT64_C(0);
(void)v_e;
bool ran11754 = false;
rt_num was11754 = 0;
(void)ran11754;
(void)was11754;
int phase11754 = 0;
(void)phase11754;
for (;;) {
goto skip11712;
cond11754: {
rt_slice t11710 = v_me.f_declared;
uint64_t t11711 = t11710.len;
bool t11712 = (v_e < t11711);
if (!(t11712)) break;
goto body11754;
}
skip11712: ;
goto skip11718;
go11718: {
rt_slice t11715 = v_me.f_declared;
rt_num t11716 = (rt_num)t11715.len;
bool t11717 = (((rt_num)v_e) <= t11716);
if (!(t11717)) rt_fail(3016, "loop invariant failed");
goto aft11718;
}
skip11718: ;
goto skip11724;
go11724: {
rt_slice t11720 = v_me.f_declared;
rt_num t11721 = (rt_num)t11720.len;
rt_num t11723 = rt_csub(t11721, ((rt_num)v_e), 3017);
rt_num now11724 = t11723;
if (phase11754 == 1 && !(was11754 >= 0 && now11724 < was11754)) rt_fail(3015, "loop measure did not decrease");
was11754 = now11724;
if (phase11754 == 1) goto one11754;
goto two11754;
}
skip11724: ;
goto go11718;
aft11718: ;
if (ran11754) { phase11754 = 1; goto go11724; } one11754: ;
goto cond11754;
body11754: ;
phase11754 = 2; goto go11724; two11754: ;
ran11754 = true;
{
rt_slice t11727 = v_me.f_declared;
uint64_t at11729 = rt_index(t11727, v_e, 3019);
rpps_Span t11729 = ((const rpps_Span *)t11727.data)[at11729];
bool t11730 = rpp_known_effect(v_s, t11729);
bool t11731 = !(t11730);
if (t11731) {
{
rpps_Rule t11735 = {.tag = rppv_Rule__UnknownEffect};
rpps_Span t11737 = v_me.f_name;
rt_slice t11739 = v_me.f_declared;
uint64_t at11741 = rt_index(t11739, v_e, 3020);
rpps_Span t11741 = ((const rpps_Span *)t11739.data)[at11741];
rt_slice t11742 = {s11742, 0, 0};
rpps_Problem t11744 = rpp_problem(v_s, t11735, t11737, t11741, t11742, UINT64_C(0));
rpps_Problem item11745 = t11744;
rt_slice t11745 = rt_push(v_out, &item11745, sizeof item11745);
v_out = t11745;
}
}
uint64_t t11751 = rt_add(v_e, UINT64_C(1), 3022);
v_e = t11751;
}
}
uint64_t t11768;
uint64_t t11756 = v_me.f_at;
uint64_t t11758 = v_first.len;
bool t11759 = (t11756 < t11758);
if (t11759) {
uint64_t t11764;
{
uint64_t t11762 = v_me.f_at;
uint64_t at11763 = rt_index(v_first, t11762, 3024);
uint64_t t11763 = ((const uint64_t *)v_first.data)[at11763];
t11764 = t11763;
}
t11768 = t11764;
} else {
uint64_t t11767;
{
uint64_t t11766 = v_me.f_at;
t11767 = t11766;
}
t11768 = t11767;
}
uint64_t v_begin = t11768;
(void)v_begin;
uint64_t t11774 = v_me.f_at;
rt_slice t11775 = rpp_contract_ranges(v_nodes, v_first, v_begin, t11774);
rt_slice v_ranges = t11775;
(void)v_ranges;
uint64_t v_i = v_begin;
(void)v_i;
bool ran11877 = false;
rt_num was11877 = 0;
(void)ran11877;
(void)was11877;
int phase11877 = 0;
(void)phase11877;
for (;;) {
goto skip11787;
cond11877: {
uint64_t t11781 = v_me.f_at;
bool t11782 = (v_i < t11781);
bool t11787 = t11782;
if (t11787) {
uint64_t t11785 = v_nodes.len;
bool t11786 = (v_i < t11785);
t11787 = t11786;
}
if (!(t11787)) break;
goto body11877;
}
skip11787: ;
goto skip11791;
go11791: {
bool t11790 = (((rt_num)v_begin) <= ((rt_num)v_i));
if (!(t11790)) rt_fail(3028, "loop invariant failed");
goto aft11791;
}
skip11791: ;
goto skip11796;
go11796: {
rt_num t11793 = (rt_num)v_nodes.len;
rt_num t11795 = rt_csub(t11793, ((rt_num)v_i), 3029);
rt_num now11796 = t11795;
if (phase11877 == 1 && !(was11877 >= 0 && now11796 < was11877)) rt_fail(3027, "loop measure did not decrease");
was11877 = now11796;
if (phase11877 == 1) goto one11877;
goto two11877;
}
skip11796: ;
goto go11791;
aft11791: ;
if (ran11877) { phase11877 = 1; goto go11796; } one11877: ;
goto cond11877;
body11877: ;
phase11877 = 2; goto go11796; two11877: ;
ran11877 = true;
{
uint64_t at11799 = rt_index(v_nodes, v_i, 3031);
rpps_Node t11799 = ((const rpps_Node *)v_nodes.data)[at11799];
rpps_Kind t11800 = t11799.f_kind;
if (t11800.tag == rppv_Kind__Call) {
{
uint64_t at11807 = rt_index(v_nodes, v_i, 3033);
rpps_Node t11807 = ((const rpps_Node *)v_nodes.data)[at11807];
bool t11810 = rpp_inside(v_ranges, v_i);
rt_slice t11812 = rpp_check_call(v_s, v_decls, v_me, t11807, t11810, v_out);
v_out = t11812;
}
} else if (t11800.tag == rppv_Kind__Array) {
{
bool t11820 = rpp_constant(v_nodes, v_first, v_i);
bool t11821 = !(t11820);
if (t11821) {
{
uint64_t at11824 = rt_index(v_nodes, v_i, 3037);
rpps_Node t11824 = ((const rpps_Node *)v_nodes.data)[at11824];
rpps_Span t11825 = rpp_span_of(t11824);
rpps_Span v_where_ = t11825;
(void)v_where_;
bool t11829 = rpp_inside(v_ranges, v_i);
if (t11829) {
{
rpps_Rule t11833 = {.tag = rppv_Rule__ListInContract};
rpps_Span t11835 = v_me.f_name;
rt_slice t11837 = {s11837, 0, 0};
rpps_Problem t11839 = rpp_problem(v_s, t11833, t11835, v_where_, t11837, UINT64_C(0));
rpps_Problem item11840 = t11839;
rt_slice t11840 = rt_push(v_out, &item11840, sizeof item11840);
v_out = t11840;
}
} else {
{
rt_slice t11845 = v_me.f_declared;
rt_slice t11846 = {s11846, 5, 0};
bool t11847 = rpp_allows(v_s, t11845, t11846);
bool t11848 = !(t11847);
if (t11848) {
{
rpps_Rule t11852 = {.tag = rppv_Rule__NeedsAlloc};
rpps_Span t11854 = v_me.f_name;
rt_slice t11856 = {s11856, 0, 0};
rpps_Problem t11858 = rpp_problem(v_s, t11852, t11854, v_where_, t11856, UINT64_C(0));
rpps_Problem item11859 = t11858;
rt_slice t11859 = rt_push(v_out, &item11859, sizeof item11859);
v_out = t11859;
}
}
}
}
}
}
}
} else {
{
}
}
uint64_t t11874 = rt_add(v_i, UINT64_C(1), 3047);
v_i = t11874;
}
}
t11879 = v_out;
}
v_out = t11879;
return v_out;
}
rt_slice rpp_calls_of(rt_slice v_s, rt_slice v_nodes, rt_slice v_first, rt_slice v_decls) {
rt_slice v_out;
(void)v_out;
rt_slice t11987;
{
rt_slice t11894 = {0, 0, 0};
rt_slice v_edges = t11894;
(void)v_edges;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran11985 = false;
rt_num was11985 = 0;
(void)ran11985;
(void)was11985;
int phase11985 = 0;
(void)phase11985;
for (;;) {
goto skip11901;
cond11985: {
uint64_t t11900 = v_decls.len;
bool t11901 = (v_k < t11900);
if (!(t11901)) break;
goto body11985;
}
skip11901: ;
goto skip11906;
go11906: {
rt_num t11904 = (rt_num)v_decls.len;
bool t11905 = (((rt_num)v_k) <= t11904);
if (!(t11905)) rt_fail(3060, "loop invariant failed");
goto aft11906;
}
skip11906: ;
goto skip11911;
go11911: {
rt_num t11908 = (rt_num)v_decls.len;
rt_num t11910 = rt_csub(t11908, ((rt_num)v_k), 3061);
rt_num now11911 = t11910;
if (phase11985 == 1 && !(was11985 >= 0 && now11911 < was11985)) rt_fail(3059, "loop measure did not decrease");
was11985 = now11911;
if (phase11985 == 1) goto one11985;
goto two11985;
}
skip11911: ;
goto go11906;
aft11906: ;
if (ran11985) { phase11985 = 1; goto go11911; } one11985: ;
goto cond11985;
body11985: ;
phase11985 = 2; goto go11911; two11985: ;
ran11985 = true;
{
uint64_t at11914 = rt_index(v_decls, v_k, 3063);
rpps_Decl t11914 = ((const rpps_Decl *)v_decls.data)[at11914];
uint64_t t11915 = t11914.f_at;
uint64_t v_at = t11915;
(void)v_at;
uint64_t t11927;
uint64_t t11919 = v_first.len;
bool t11920 = (v_at < t11919);
if (t11920) {
uint64_t t11924;
{
uint64_t at11923 = rt_index(v_first, v_at, 3064);
uint64_t t11923 = ((const uint64_t *)v_first.data)[at11923];
t11924 = t11923;
}
t11927 = t11924;
} else {
uint64_t t11926;
{
t11926 = v_at;
}
t11927 = t11926;
}
uint64_t v_i = t11927;
(void)v_i;
bool ran11979 = false;
rt_num was11979 = 0;
(void)ran11979;
(void)was11979;
int phase11979 = 0;
(void)phase11979;
for (;;) {
goto skip11936;
cond11979: {
bool t11931 = (v_i < v_at);
bool t11936 = t11931;
if (t11936) {
uint64_t t11934 = v_nodes.len;
bool t11935 = (v_i < t11934);
t11936 = t11935;
}
if (!(t11936)) break;
goto body11979;
}
skip11936: ;
goto skip11941;
go11941: {
rt_num t11938 = (rt_num)v_nodes.len;
rt_num t11940 = rt_csub(t11938, ((rt_num)v_i), 3066);
rt_num now11941 = t11940;
if (phase11979 == 1 && !(was11979 >= 0 && now11941 < was11979)) rt_fail(3065, "loop measure did not decrease");
was11979 = now11941;
if (phase11979 == 1) goto one11979;
goto two11979;
}
skip11941: ;
if (ran11979) { phase11979 = 1; goto go11941; } one11979: ;
goto cond11979;
body11979: ;
phase11979 = 2; goto go11941; two11979: ;
ran11979 = true;
{
uint64_t at11944 = rt_index(v_nodes, v_i, 3068);
rpps_Node t11944 = ((const rpps_Node *)v_nodes.data)[at11944];
rpps_Kind t11945 = t11944.f_kind;
if (t11945.tag == rppv_Kind__Call) {
{
uint64_t at11951 = rt_index(v_nodes, v_i, 3070);
rpps_Node t11951 = ((const rpps_Node *)v_nodes.data)[at11951];
rpps_Span t11952 = rpp_span_of(t11951);
uint64_t t11953 = rpp_find(v_s, v_decls, t11952);
uint64_t v_j = t11953;
(void)v_j;
uint64_t t11957 = v_decls.len;
bool t11958 = (v_j < t11957);
if (t11958) {
{
rpps_Edge t11964 = {.f_from = v_k, .f_to = v_j, };
rpps_Edge item11965 = t11964;
rt_slice t11965 = rt_push(v_edges, &item11965, sizeof item11965);
v_edges = t11965;
}
}
}
} else {
{
}
}
uint64_t t11976 = rt_add(v_i, UINT64_C(1), 3075);
v_i = t11976;
}
}
uint64_t t11982 = rt_add(v_k, UINT64_C(1), 3077);
v_k = t11982;
}
}
t11987 = v_edges;
}
v_out = t11987;
return v_out;
}
bool rpp_contains(rt_slice v_list, uint64_t v_wanted) {
bool v_yes;
(void)v_yes;
bool t12030;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_found = false;
(void)v_found;
bool ran12028 = false;
rt_num was12028 = 0;
(void)ran12028;
(void)was12028;
int phase12028 = 0;
(void)phase12028;
for (;;) {
goto skip12003;
cond12028: {
uint64_t t12002 = v_list.len;
bool t12003 = (v_i < t12002);
if (!(t12003)) break;
goto body12028;
}
skip12003: ;
goto skip12008;
go12008: {
rt_num t12006 = (rt_num)v_list.len;
bool t12007 = (((rt_num)v_i) <= t12006);
if (!(t12007)) rt_fail(3088, "loop invariant failed");
goto aft12008;
}
skip12008: ;
goto skip12013;
go12013: {
rt_num t12010 = (rt_num)v_list.len;
rt_num t12012 = rt_csub(t12010, ((rt_num)v_i), 3089);
rt_num now12013 = t12012;
if (phase12028 == 1 && !(was12028 >= 0 && now12013 < was12028)) rt_fail(3087, "loop measure did not decrease");
was12028 = now12013;
if (phase12028 == 1) goto one12028;
goto two12028;
}
skip12013: ;
goto go12008;
aft12008: ;
if (ran12028) { phase12028 = 1; goto go12013; } one12028: ;
goto cond12028;
body12028: ;
phase12028 = 2; goto go12013; two12028: ;
ran12028 = true;
{
uint64_t at12016 = rt_index(v_list, v_i, 3091);
uint64_t t12016 = ((const uint64_t *)v_list.data)[at12016];
bool t12018 = (t12016 == v_wanted);
if (t12018) {
{
v_found = true;
}
}
uint64_t t12025 = rt_add(v_i, UINT64_C(1), 3092);
v_i = t12025;
}
}
t12030 = v_found;
}
v_yes = t12030;
return v_yes;
}
bool rpp_reaches_itself(rt_slice v_edges, uint64_t v_k, uint64_t v_rounds) {
bool v_yes;
(void)v_yes;
bool t12138;
{
uint64_t *a12044 = rt_alloc(1 * sizeof *a12044);
a12044[0] = v_k;
rt_slice t12044 = {a12044, 1, 0};
rt_slice v_frontier = t12044;
(void)v_frontier;
rt_slice t12047 = {0, 0, 0};
rt_slice v_seen = t12047;
(void)v_seen;
bool v_found = false;
(void)v_found;
uint64_t v_round = UINT64_C(0);
(void)v_round;
bool ran12136 = false;
rt_num was12136 = 0;
(void)ran12136;
(void)was12136;
int phase12136 = 0;
(void)phase12136;
for (;;) {
goto skip12063;
cond12136: {
bool t12055 = (v_round < v_rounds);
bool t12060 = t12055;
if (t12060) {
uint64_t t12057 = v_frontier.len;
bool t12059 = (t12057 > UINT64_C(0));
t12060 = t12059;
}
bool t12063 = t12060;
if (t12063) {
bool t12062 = !(v_found);
t12063 = t12062;
}
if (!(t12063)) break;
goto body12136;
}
skip12063: ;
goto skip12067;
go12067: {
rt_num t12066 = rt_csub(((rt_num)v_rounds), ((rt_num)v_round), 3107);
rt_num now12067 = t12066;
if (phase12136 == 1 && !(was12136 >= 0 && now12067 < was12136)) rt_fail(3106, "loop measure did not decrease");
was12136 = now12067;
if (phase12136 == 1) goto one12136;
goto two12136;
}
skip12067: ;
if (ran12136) { phase12136 = 1; goto go12067; } one12136: ;
goto cond12136;
body12136: ;
phase12136 = 2; goto go12067; two12136: ;
ran12136 = true;
{
rt_slice t12069 = {0, 0, 0};
rt_slice v_further = t12069;
(void)v_further;
uint64_t v_e = UINT64_C(0);
(void)v_e;
bool ran12128 = false;
rt_num was12128 = 0;
(void)ran12128;
(void)was12128;
int phase12128 = 0;
(void)phase12128;
for (;;) {
goto skip12076;
cond12128: {
uint64_t t12075 = v_edges.len;
bool t12076 = (v_e < t12075);
if (!(t12076)) break;
goto body12128;
}
skip12076: ;
goto skip12081;
go12081: {
rt_num t12079 = (rt_num)v_edges.len;
bool t12080 = (((rt_num)v_e) <= t12079);
if (!(t12080)) rt_fail(3112, "loop invariant failed");
goto aft12081;
}
skip12081: ;
goto skip12086;
go12086: {
rt_num t12083 = (rt_num)v_edges.len;
rt_num t12085 = rt_csub(t12083, ((rt_num)v_e), 3113);
rt_num now12086 = t12085;
if (phase12128 == 1 && !(was12128 >= 0 && now12086 < was12128)) rt_fail(3111, "loop measure did not decrease");
was12128 = now12086;
if (phase12128 == 1) goto one12128;
goto two12128;
}
skip12086: ;
goto go12081;
aft12081: ;
if (ran12128) { phase12128 = 1; goto go12086; } one12128: ;
goto cond12128;
body12128: ;
phase12128 = 2; goto go12086; two12128: ;
ran12128 = true;
{
uint64_t at12089 = rt_index(v_edges, v_e, 3115);
rpps_Edge t12089 = ((const rpps_Edge *)v_edges.data)[at12089];
rpps_Edge v_edge = t12089;
(void)v_edge;
uint64_t t12093 = v_edge.f_from;
bool t12094 = rpp_contains(v_frontier, t12093);
if (t12094) {
{
uint64_t t12096 = v_edge.f_to;
bool t12098 = (t12096 == v_k);
if (t12098) {
{
v_found = true;
}
} else {
{
uint64_t t12104 = v_edge.f_to;
bool t12105 = rpp_contains(v_seen, t12104);
bool t12106 = !(t12105);
if (t12106) {
{
uint64_t t12109 = v_edge.f_to;
uint64_t item12110 = t12109;
rt_slice t12110 = rt_push(v_seen, &item12110, sizeof item12110);
v_seen = t12110;
uint64_t t12114 = v_edge.f_to;
uint64_t item12115 = t12114;
rt_slice t12115 = rt_push(v_further, &item12115, sizeof item12115);
v_further = t12115;
}
}
}
}
}
}
uint64_t t12125 = rt_add(v_e, UINT64_C(1), 3124);
v_e = t12125;
}
}
v_frontier = v_further;
uint64_t t12133 = rt_add(v_round, UINT64_C(1), 3127);
v_round = t12133;
}
}
t12138 = v_found;
}
v_yes = t12138;
return v_yes;
}
rpps_Summary rpp_check_program(rt_slice v_s, rt_slice v_nodes) {
rpps_Summary v_out;
(void)v_out;
rpps_Summary t12235;
{
rt_slice t12149 = rpp_starts(v_nodes);
rt_slice v_first = t12149;
(void)v_first;
rt_slice t12153 = rpp_declarations(v_nodes, v_first);
rt_slice v_decls = t12153;
(void)v_decls;
rt_slice t12159 = rpp_calls_of(v_s, v_nodes, v_first, v_decls);
rt_slice v_edges = t12159;
(void)v_edges;
rt_slice t12162 = {0, 0, 0};
rt_slice v_problems = t12162;
(void)v_problems;
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran12228 = false;
rt_num was12228 = 0;
(void)ran12228;
(void)was12228;
int phase12228 = 0;
(void)phase12228;
for (;;) {
goto skip12169;
cond12228: {
uint64_t t12168 = v_decls.len;
bool t12169 = (v_k < t12168);
if (!(t12169)) break;
goto body12228;
}
skip12169: ;
goto skip12174;
go12174: {
rt_num t12172 = (rt_num)v_decls.len;
bool t12173 = (((rt_num)v_k) <= t12172);
if (!(t12173)) rt_fail(3141, "loop invariant failed");
goto aft12174;
}
skip12174: ;
goto skip12179;
go12179: {
rt_num t12176 = (rt_num)v_decls.len;
rt_num t12178 = rt_csub(t12176, ((rt_num)v_k), 3142);
rt_num now12179 = t12178;
if (phase12228 == 1 && !(was12228 >= 0 && now12179 < was12228)) rt_fail(3140, "loop measure did not decrease");
was12228 = now12179;
if (phase12228 == 1) goto one12228;
goto two12228;
}
skip12179: ;
goto go12174;
aft12174: ;
if (ran12228) { phase12228 = 1; goto go12179; } one12228: ;
goto cond12228;
body12228: ;
phase12228 = 2; goto go12179; two12228: ;
ran12228 = true;
{
uint64_t at12182 = rt_index(v_decls, v_k, 3144);
rpps_Decl t12182 = ((const rpps_Decl *)v_decls.data)[at12182];
rpps_Decl v_me = t12182;
(void)v_me;
rt_slice t12190 = rpp_check_function(v_s, v_nodes, v_first, v_decls, v_me, v_problems);
v_problems = t12190;
bool t12193 = v_me.f_measured;
bool t12194 = !(t12193);
bool t12201 = t12194;
if (t12201) {
rt_slice t12197 = v_me.f_declared;
rt_slice t12198 = {s12198, 7, 0};
bool t12199 = rpp_allows(v_s, t12197, t12198);
bool t12200 = !(t12199);
t12201 = t12200;
}
bool t12207 = t12201;
if (t12207) {
uint64_t t12205 = v_decls.len;
bool t12206 = rpp_reaches_itself(v_edges, v_k, t12205);
t12207 = t12206;
}
if (t12207) {
{
rpps_Rule t12211 = {.tag = rppv_Rule__Endless};
rpps_Span t12213 = v_me.f_name;
rpps_Span t12215 = v_me.f_name;
rt_slice t12216 = {s12216, 0, 0};
rpps_Problem t12218 = rpp_problem(v_s, t12211, t12213, t12215, t12216, UINT64_C(0));
rpps_Problem item12219 = t12218;
rt_slice t12219 = rt_push(v_problems, &item12219, sizeof item12219);
v_problems = t12219;
}
}
uint64_t t12225 = rt_add(v_k, UINT64_C(1), 3150);
v_k = t12225;
}
}
uint64_t t12230 = v_decls.len;
rpps_Summary t12234 = {.f_functions = t12230, .f_problems = v_problems, };
t12235 = t12234;
}
v_out = t12235;
return v_out;
}
rpps_Verdict rpp_check_source(rt_slice v_s) {
rpps_Verdict v_out;
(void)v_out;
rpps_Verdict t12262;
{
rpps_Verdict t12261;
rpps_Output t12244 = rpp_parse_program(v_s);
if (t12244.tag == rppv_Output__Tree) {
rt_slice v_nodes = t12244.u.p_Tree;
rpps_Verdict t12252;
{
rpps_Summary t12250 = rpp_check_program(v_s, v_nodes);
rpps_Verdict t12251 = {.tag = rppv_Verdict__Checked, .u.p_Checked = t12250};
t12252 = t12251;
}
t12261 = t12252;
} else {
uint64_t v_at = t12244.u.p_Error;
rpps_Verdict t12259;
{
rpps_Verdict t12258 = {.tag = rppv_Verdict__Unreadable, .u.p_Unreadable = v_at};
t12259 = t12258;
}
t12261 = t12259;
}
t12262 = t12261;
}
v_out = t12262;
return v_out;
}
bool rpp_equal(rt_slice v_a, rt_slice v_b) {
bool v_yes;
(void)v_yes;
bool t12316;
{
uint64_t t12272 = v_a.len;
uint64_t t12274 = v_b.len;
bool t12275 = (t12272 == t12274);
bool v_same_so_far = t12275;
(void)v_same_so_far;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran12314 = false;
rt_num was12314 = 0;
(void)ran12314;
(void)was12314;
int phase12314 = 0;
(void)phase12314;
for (;;) {
goto skip12287;
cond12314: {
uint64_t t12281 = v_a.len;
bool t12282 = (v_i < t12281);
bool t12287 = t12282;
if (t12287) {
uint64_t t12285 = v_b.len;
bool t12286 = (v_i < t12285);
t12287 = t12286;
}
if (!(t12287)) break;
goto body12314;
}
skip12287: ;
goto skip12292;
go12292: {
rt_num t12290 = (rt_num)v_a.len;
bool t12291 = (((rt_num)v_i) <= t12290);
if (!(t12291)) rt_fail(3172, "loop invariant failed");
goto aft12292;
}
skip12292: ;
goto skip12297;
go12297: {
rt_num t12294 = (rt_num)v_a.len;
rt_num t12296 = rt_csub(t12294, ((rt_num)v_i), 3173);
rt_num now12297 = t12296;
if (phase12314 == 1 && !(was12314 >= 0 && now12297 < was12314)) rt_fail(3171, "loop measure did not decrease");
was12314 = now12297;
if (phase12314 == 1) goto one12314;
goto two12314;
}
skip12297: ;
goto go12292;
aft12292: ;
if (ran12314) { phase12314 = 1; goto go12297; } one12314: ;
goto cond12314;
body12314: ;
phase12314 = 2; goto go12297; two12314: ;
ran12314 = true;
{
uint64_t at12300 = rt_index(v_a, v_i, 3175);
uint64_t t12300 = ((const uint64_t *)v_a.data)[at12300];
uint64_t at12303 = rt_index(v_b, v_i, 3175);
uint64_t t12303 = ((const uint64_t *)v_b.data)[at12303];
bool t12304 = (t12300 != t12303);
if (t12304) {
{
v_same_so_far = false;
}
}
uint64_t t12311 = rt_add(v_i, UINT64_C(1), 3176);
v_i = t12311;
}
}
t12316 = v_same_so_far;
}
v_yes = t12316;
return v_yes;
}
bool rpp_listed(rt_slice v_names, rt_slice v_wanted) {
bool v_yes;
(void)v_yes;
bool t12359;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_found = false;
(void)v_found;
bool ran12357 = false;
rt_num was12357 = 0;
(void)ran12357;
(void)was12357;
int phase12357 = 0;
(void)phase12357;
for (;;) {
goto skip12332;
cond12357: {
uint64_t t12331 = v_names.len;
bool t12332 = (v_i < t12331);
if (!(t12332)) break;
goto body12357;
}
skip12332: ;
goto skip12337;
go12337: {
rt_num t12335 = (rt_num)v_names.len;
bool t12336 = (((rt_num)v_i) <= t12335);
if (!(t12336)) rt_fail(3187, "loop invariant failed");
goto aft12337;
}
skip12337: ;
goto skip12342;
go12342: {
rt_num t12339 = (rt_num)v_names.len;
rt_num t12341 = rt_csub(t12339, ((rt_num)v_i), 3188);
rt_num now12342 = t12341;
if (phase12357 == 1 && !(was12357 >= 0 && now12342 < was12357)) rt_fail(3186, "loop measure did not decrease");
was12357 = now12342;
if (phase12357 == 1) goto one12357;
goto two12357;
}
skip12342: ;
goto go12337;
aft12337: ;
if (ran12357) { phase12357 = 1; goto go12342; } one12357: ;
goto cond12357;
body12357: ;
phase12357 = 2; goto go12342; two12357: ;
ran12357 = true;
{
uint64_t at12345 = rt_index(v_names, v_i, 3190);
rt_slice t12345 = ((const rt_slice *)v_names.data)[at12345];
bool t12347 = rpp_equal(t12345, v_wanted);
if (t12347) {
{
v_found = true;
}
}
uint64_t t12354 = rt_add(v_i, UINT64_C(1), 3191);
v_i = t12354;
}
}
t12359 = v_found;
}
v_yes = t12359;
return v_yes;
}
rt_slice rpp_folder_of(rt_slice v_path) {
rt_slice v_out;
(void)v_out;
rt_slice t12413;
{
uint64_t v_end = UINT64_C(0);
(void)v_end;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran12405 = false;
rt_num was12405 = 0;
(void)ran12405;
(void)was12405;
int phase12405 = 0;
(void)phase12405;
for (;;) {
goto skip12374;
cond12405: {
uint64_t t12373 = v_path.len;
bool t12374 = (v_i < t12373);
if (!(t12374)) break;
goto body12405;
}
skip12374: ;
goto skip12383;
go12383: {
rt_num t12377 = (rt_num)v_path.len;
bool t12378 = (((rt_num)v_i) <= t12377);
bool t12382 = t12378;
if (t12382) {
bool t12381 = (((rt_num)v_end) <= ((rt_num)v_i));
t12382 = t12381;
}
if (!(t12382)) rt_fail(3203, "loop invariant failed");
goto aft12383;
}
skip12383: ;
goto skip12388;
go12388: {
rt_num t12385 = (rt_num)v_path.len;
rt_num t12387 = rt_csub(t12385, ((rt_num)v_i), 3204);
rt_num now12388 = t12387;
if (phase12405 == 1 && !(was12405 >= 0 && now12388 < was12405)) rt_fail(3202, "loop measure did not decrease");
was12405 = now12388;
if (phase12405 == 1) goto one12405;
goto two12405;
}
skip12388: ;
goto go12383;
aft12383: ;
if (ran12405) { phase12405 = 1; goto go12388; } one12405: ;
goto cond12405;
body12405: ;
phase12405 = 2; goto go12388; two12405: ;
ran12405 = true;
{
uint64_t at12391 = rt_index(v_path, v_i, 3206);
uint64_t t12391 = ((const uint64_t *)v_path.data)[at12391];
bool t12393 = (t12391 == UINT64_C(47));
if (t12393) {
{
uint64_t t12396 = rt_add(v_i, UINT64_C(1), 3206);
v_end = t12396;
}
}
uint64_t t12402 = rt_add(v_i, UINT64_C(1), 3207);
v_i = t12402;
}
}
rpps_Span t12411 = {.f_from = UINT64_C(0), .f_to = v_end, };
rt_slice t12412 = rpp_text(v_path, t12411);
t12413 = t12412;
}
v_out = t12413;
return v_out;
}
rt_slice rpp_imports_of(rt_slice v_s) {
rt_slice v_out;
(void)v_out;
rt_slice t12489;
{
rt_slice t12422 = rpp_lex(v_s);
rt_slice v_t = t12422;
(void)v_t;
rt_slice t12425 = {0, 0, 0};
rt_slice v_found = t12425;
(void)v_found;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran12487 = false;
rt_num was12487 = 0;
(void)ran12487;
(void)was12487;
int phase12487 = 0;
(void)phase12487;
for (;;) {
goto skip12432;
cond12487: {
uint64_t t12431 = v_t.len;
bool t12432 = (v_i < t12431);
if (!(t12432)) break;
goto body12487;
}
skip12432: ;
goto skip12437;
go12437: {
rt_num t12435 = (rt_num)v_t.len;
bool t12436 = (((rt_num)v_i) <= t12435);
if (!(t12436)) rt_fail(3220, "loop invariant failed");
goto aft12437;
}
skip12437: ;
goto skip12442;
go12442: {
rt_num t12439 = (rt_num)v_t.len;
rt_num t12441 = rt_csub(t12439, ((rt_num)v_i), 3221);
rt_num now12442 = t12441;
if (phase12487 == 1 && !(was12487 >= 0 && now12442 < was12487)) rt_fail(3219, "loop measure did not decrease");
was12487 = now12442;
if (phase12487 == 1) goto one12487;
goto two12487;
}
skip12442: ;
goto go12437;
aft12437: ;
if (ran12487) { phase12487 = 1; goto go12442; } one12487: ;
goto cond12487;
body12487: ;
phase12487 = 2; goto go12442; two12487: ;
ran12487 = true;
{
bool t12446 = rpp_is_import(v_s, v_t, v_i);
if (t12446) {
{
uint64_t t12450 = rt_add(v_i, UINT64_C(1), 3224);
uint64_t at12451 = rt_index(v_t, t12450, 3224);
rpps_Token t12451 = ((const rpps_Token *)v_t.data)[at12451];
rpps_Token v_quoted = t12451;
(void)v_quoted;
uint64_t t12454 = v_quoted.f_from;
uint64_t t12456 = v_quoted.f_to;
bool t12457 = (t12454 < t12456);
if (t12457) {
{
uint64_t t12459 = v_quoted.f_from;
uint64_t t12461 = rt_add(t12459, UINT64_C(1), 3226);
uint64_t t12464 = v_quoted.f_to;
uint64_t t12466 = rt_sub(t12464, UINT64_C(1), 3226);
rpps_Span t12468 = {.f_from = t12461, .f_to = t12466, };
rpps_Span v_inside = t12468;
(void)v_inside;
rt_slice t12472 = rpp_text(v_s, v_inside);
rt_slice v_path = t12472;
(void)v_path;
rt_slice item12476 = v_path;
rt_slice t12476 = rt_push(v_found, &item12476, sizeof item12476);
v_found = t12476;
}
}
}
}
uint64_t t12484 = rt_add(v_i, UINT64_C(1), 3231);
v_i = t12484;
}
}
t12489 = v_found;
}
v_out = t12489;
return v_out;
}
rpps_Loaded rpp_load(rt_slice v_root) {
rpps_Loaded v_out;
(void)v_out;
rpps_Loaded t12635;
{
rt_slice *a12500 = rt_alloc(1 * sizeof *a12500);
a12500[0] = v_root;
rt_slice t12500 = {a12500, 1, 0};
rt_slice v_names = t12500;
(void)v_names;
rt_slice t12503 = {0, 0, 0};
rt_slice v_starts_ = t12503;
(void)v_starts_;
rt_slice t12506 = {0, 0, 0};
rt_slice v_source = t12506;
(void)v_source;
bool v_ok = true;
(void)v_ok;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran12625 = false;
rt_num was12625 = 0;
(void)ran12625;
(void)was12625;
int phase12625 = 0;
(void)phase12625;
for (;;) {
goto skip12521;
cond12625: {
bool t12517 = v_ok;
if (t12517) {
uint64_t t12515 = v_names.len;
bool t12516 = (v_i < t12515);
t12517 = t12516;
}
bool t12521 = t12517;
if (t12521) {
bool t12520 = (v_i < UINT64_C(1000));
t12521 = t12520;
}
if (!(t12521)) break;
goto body12625;
}
skip12521: ;
goto skip12526;
go12526: {
rt_num t12524 = (rt_num)v_names.len;
bool t12525 = (((rt_num)v_i) <= t12524);
if (!(t12525)) rt_fail(3245, "loop invariant failed");
goto aft12526;
}
skip12526: ;
goto skip12537;
go12537: {
rt_num t12529 = rt_csub(((rt_num)UINT64_C(1000)), ((rt_num)v_i), 3246);
rt_num t12535;
if (v_ok) {
rt_num t12532;
{
t12532 = ((rt_num)UINT64_C(1));
}
t12535 = t12532;
} else {
rt_num t12534;
{
t12534 = ((rt_num)UINT64_C(0));
}
t12535 = t12534;
}
rt_num t12536 = rt_cadd(t12529, t12535, 3246);
rt_num now12537 = t12536;
if (phase12625 == 1 && !(was12625 >= 0 && now12537 < was12625)) rt_fail(3244, "loop measure did not decrease");
was12625 = now12537;
if (phase12625 == 1) goto one12625;
goto two12625;
}
skip12537: ;
goto go12526;
aft12526: ;
if (ran12625) { phase12625 = 1; goto go12537; } one12625: ;
goto cond12625;
body12625: ;
phase12625 = 2; goto go12537; two12625: ;
ran12625 = true;
{
uint64_t at12540 = rt_index(v_names, v_i, 3248);
rt_slice t12540 = ((const rt_slice *)v_names.data)[at12540];
rt_slice v_name = t12540;
(void)v_name;
rt_slice t12543 = rt_read_file(v_name);
rt_slice v_found = t12543;
(void)v_found;
uint64_t t12546 = v_found.len;
bool t12548 = (t12546 == UINT64_C(1));
if (t12548) {
{
uint64_t at12551 = rt_index(v_found, UINT64_C(0), 3251);
rt_slice t12551 = ((const rt_slice *)v_found.data)[at12551];
rt_slice v_contents = t12551;
(void)v_contents;
uint64_t t12555 = v_source.len;
uint64_t item12556 = t12555;
rt_slice t12556 = rt_push(v_starts_, &item12556, sizeof item12556);
v_starts_ = t12556;
rt_slice t12560 = rpp_join(v_source, v_contents);
v_source = t12560;
uint64_t item12564 = UINT64_C(10);
rt_slice t12564 = rt_push(v_source, &item12564, sizeof item12564);
v_source = t12564;
rt_slice t12567 = rpp_imports_of(v_contents);
rt_slice v_wanted = t12567;
(void)v_wanted;
rt_slice t12570 = rpp_folder_of(v_name);
rt_slice v_folder = t12570;
(void)v_folder;
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran12614 = false;
rt_num was12614 = 0;
(void)ran12614;
(void)was12614;
int phase12614 = 0;
(void)phase12614;
for (;;) {
goto skip12577;
cond12614: {
uint64_t t12576 = v_wanted.len;
bool t12577 = (v_j < t12576);
if (!(t12577)) break;
goto body12614;
}
skip12577: ;
goto skip12587;
go12587: {
rt_num t12580 = (rt_num)v_wanted.len;
bool t12581 = (((rt_num)v_j) <= t12580);
bool t12586 = t12581;
if (t12586) {
rt_num t12584 = (rt_num)v_names.len;
bool t12585 = (((rt_num)v_i) < t12584);
t12586 = t12585;
}
if (!(t12586)) rt_fail(3259, "loop invariant failed");
goto aft12587;
}
skip12587: ;
goto skip12592;
go12592: {
rt_num t12589 = (rt_num)v_wanted.len;
rt_num t12591 = rt_csub(t12589, ((rt_num)v_j), 3260);
rt_num now12592 = t12591;
if (phase12614 == 1 && !(was12614 >= 0 && now12592 < was12614)) rt_fail(3258, "loop measure did not decrease");
was12614 = now12592;
if (phase12614 == 1) goto one12614;
goto two12614;
}
skip12592: ;
goto go12587;
aft12587: ;
if (ran12614) { phase12614 = 1; goto go12592; } one12614: ;
goto cond12614;
body12614: ;
phase12614 = 2; goto go12592; two12614: ;
ran12614 = true;
{
uint64_t at12596 = rt_index(v_wanted, v_j, 3262);
rt_slice t12596 = ((const rt_slice *)v_wanted.data)[at12596];
rt_slice t12597 = rpp_join(v_folder, t12596);
rt_slice v_target = t12597;
(void)v_target;
bool t12601 = rpp_listed(v_names, v_target);
bool t12602 = !(t12601);
if (t12602) {
{
rt_slice item12605 = v_target;
rt_slice t12605 = rt_push(v_names, &item12605, sizeof item12605);
v_names = t12605;
}
}
uint64_t t12611 = rt_add(v_j, UINT64_C(1), 3264);
v_j = t12611;
}
}
uint64_t t12617 = rt_add(v_i, UINT64_C(1), 3266);
v_i = t12617;
}
} else {
{
v_ok = false;
}
}
}
}
rpps_Loaded t12634 = {.f_ok = v_ok, .f_source = v_source, .f_names = v_names, .f_starts = v_starts_, };
t12635 = t12634;
}
v_out = t12635;
return v_out;
}
rt_slice rpp_place(rpps_Loaded v_program, uint64_t v_at) {
rt_slice v_out;
(void)v_out;
rt_slice t12791;
{
uint64_t v_file = UINT64_C(0);
(void)v_file;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran12681 = false;
rt_num was12681 = 0;
(void)ran12681;
(void)was12681;
int phase12681 = 0;
(void)phase12681;
for (;;) {
goto skip12653;
cond12681: {
rt_slice t12651 = v_program.f_starts;
uint64_t t12652 = t12651.len;
bool t12653 = (v_i < t12652);
if (!(t12653)) break;
goto body12681;
}
skip12653: ;
goto skip12659;
go12659: {
rt_slice t12656 = v_program.f_starts;
rt_num t12657 = (rt_num)t12656.len;
bool t12658 = (((rt_num)v_i) <= t12657);
if (!(t12658)) rt_fail(3284, "loop invariant failed");
goto aft12659;
}
skip12659: ;
goto skip12665;
go12665: {
rt_slice t12661 = v_program.f_starts;
rt_num t12662 = (rt_num)t12661.len;
rt_num t12664 = rt_csub(t12662, ((rt_num)v_i), 3285);
rt_num now12665 = t12664;
if (phase12681 == 1 && !(was12681 >= 0 && now12665 < was12681)) rt_fail(3283, "loop measure did not decrease");
was12681 = now12665;
if (phase12681 == 1) goto one12681;
goto two12681;
}
skip12665: ;
goto go12659;
aft12659: ;
if (ran12681) { phase12681 = 1; goto go12665; } one12681: ;
goto cond12681;
body12681: ;
phase12681 = 2; goto go12665; two12681: ;
ran12681 = true;
{
rt_slice t12667 = v_program.f_starts;
uint64_t at12669 = rt_index(t12667, v_i, 3287);
uint64_t t12669 = ((const uint64_t *)t12667.data)[at12669];
bool t12671 = (t12669 <= v_at);
if (t12671) {
{
v_file = v_i;
}
}
uint64_t t12678 = rt_add(v_i, UINT64_C(1), 3288);
v_i = t12678;
}
}
uint64_t v_begin = UINT64_C(0);
(void)v_begin;
rt_slice t12685 = {0, 0, 0};
rt_slice v_name = t12685;
(void)v_name;
rt_slice t12689 = v_program.f_starts;
uint64_t t12690 = t12689.len;
bool t12691 = (v_file < t12690);
bool t12697 = t12691;
if (t12697) {
rt_slice t12694 = v_program.f_names;
uint64_t t12695 = t12694.len;
bool t12696 = (v_file < t12695);
t12697 = t12696;
}
if (t12697) {
{
rt_slice t12699 = v_program.f_starts;
uint64_t at12701 = rt_index(t12699, v_file, 3293);
uint64_t t12701 = ((const uint64_t *)t12699.data)[at12701];
v_begin = t12701;
rt_slice t12704 = v_program.f_names;
uint64_t at12706 = rt_index(t12704, v_file, 3294);
rt_slice t12706 = ((const rt_slice *)t12704.data)[at12706];
v_name = t12706;
}
}
uint64_t v_j = v_begin;
(void)v_j;
uint64_t v_line = UINT64_C(1);
(void)v_line;
bool ran12778 = false;
rt_num was12778 = 0;
(void)ran12778;
(void)was12778;
int phase12778 = 0;
(void)phase12778;
for (;;) {
goto skip12722;
cond12778: {
bool t12716 = (v_j < v_at);
bool t12722 = t12716;
if (t12722) {
rt_slice t12719 = v_program.f_source;
uint64_t t12720 = t12719.len;
bool t12721 = (v_j < t12720);
t12722 = t12721;
}
if (!(t12722)) break;
goto body12778;
}
skip12722: ;
goto skip12748;
go12748: {
bool t12725 = (((rt_num)v_begin) <= ((rt_num)v_j));
bool t12733 = t12725;
if (t12733) {
rt_num t12729 = rt_csub(((rt_num)v_j), ((rt_num)v_begin), 3299);
rt_num t12731 = rt_cadd(t12729, ((rt_num)UINT64_C(1)), 3299);
bool t12732 = (((rt_num)v_line) <= t12731);
t12733 = t12732;
}
bool t12739 = t12733;
if (t12739) {
rt_slice t12736 = v_program.f_source;
rt_num t12737 = (rt_num)t12736.len;
bool t12738 = (((rt_num)v_j) <= t12737);
t12739 = t12738;
}
bool t12747 = t12739;
if (!t12747) {
bool t12742 = (((rt_num)v_j) == ((rt_num)v_begin));
bool t12746 = t12742;
if (t12746) {
bool t12745 = (((rt_num)v_line) == ((rt_num)UINT64_C(1)));
t12746 = t12745;
}
t12747 = t12746;
}
if (!(t12747)) rt_fail(3299, "loop invariant failed");
goto aft12748;
}
skip12748: ;
goto skip12754;
go12754: {
rt_slice t12750 = v_program.f_source;
rt_num t12751 = (rt_num)t12750.len;
rt_num t12753 = rt_csub(t12751, ((rt_num)v_j), 3300);
rt_num now12754 = t12753;
if (phase12778 == 1 && !(was12778 >= 0 && now12754 < was12778)) rt_fail(3298, "loop measure did not decrease");
was12778 = now12754;
if (phase12778 == 1) goto one12778;
goto two12778;
}
skip12754: ;
goto go12748;
aft12748: ;
if (ran12778) { phase12778 = 1; goto go12754; } one12778: ;
goto cond12778;
body12778: ;
phase12778 = 2; goto go12754; two12778: ;
ran12778 = true;
{
rt_slice t12756 = v_program.f_source;
uint64_t at12758 = rt_index(t12756, v_j, 3302);
uint64_t t12758 = ((const uint64_t *)t12756.data)[at12758];
bool t12760 = (t12758 == UINT64_C(10));
bool t12766 = t12760;
if (t12766) {
rt_slice t12763 = v_program.f_source;
uint64_t t12764 = t12763.len;
bool t12765 = (v_line < t12764);
t12766 = t12765;
}
if (t12766) {
{
uint64_t t12769 = rt_add(v_line, UINT64_C(1), 3302);
v_line = t12769;
}
}
uint64_t t12775 = rt_add(v_j, UINT64_C(1), 3303);
v_j = t12775;
}
}
rt_slice t12780 = {s12780, 7, 0};
rt_slice t12781 = rpp_join(v_name, t12780);
rt_slice v_out = t12781;
(void)v_out;
rt_slice t12785 = rpp_digits(v_line);
rt_slice t12786 = rpp_join(v_out, t12785);
v_out = t12786;
rt_slice t12789 = {s12789, 2, 0};
rt_slice t12790 = rpp_join(v_out, t12789);
t12791 = t12790;
}
v_out = t12791;
return v_out;
}
rt_slice rpp_describe(rpps_Problem v_p) {
rt_slice v_out;
(void)v_out;
rt_slice t12877;
{
rt_slice t12876;
rpps_Rule t12800 = v_p.f_rule;
if (t12800.tag == rppv_Rule__UnknownFunction) {
rt_slice t12806;
{
rt_slice t12802 = {s12802, 17, 0};
rt_slice t12804 = v_p.f_name;
rt_slice t12805 = rpp_join(t12802, t12804);
t12806 = t12805;
}
t12876 = t12806;
} else if (t12800.tag == rppv_Rule__ArgumentCount) {
rt_slice t12821;
{
rt_slice t12810 = v_p.f_name;
rt_slice t12811 = {s12811, 7, 0};
rt_slice t12812 = rpp_join(t12810, t12811);
rt_slice v_start = t12812;
(void)v_start;
uint64_t t12816 = v_p.f_count;
rt_slice t12817 = rpp_digits(t12816);
rt_slice t12818 = rpp_join(v_start, t12817);
rt_slice t12819 = {s12819, 10, 0};
rt_slice t12820 = rpp_join(t12818, t12819);
t12821 = t12820;
}
t12876 = t12821;
} else if (t12800.tag == rppv_Rule__MissingEffect) {
rt_slice t12838;
{
rt_slice t12825 = v_p.f_within;
rt_slice t12826 = {s12826, 7, 0};
rt_slice t12827 = rpp_join(t12825, t12826);
rt_slice t12829 = v_p.f_name;
rt_slice t12830 = rpp_join(t12827, t12829);
rt_slice v_start = t12830;
(void)v_start;
rt_slice t12833 = {s12833, 23, 0};
rt_slice t12834 = rpp_join(v_start, t12833);
rt_slice t12836 = v_p.f_effect;
rt_slice t12837 = rpp_join(t12834, t12836);
t12838 = t12837;
}
t12876 = t12838;
} else if (t12800.tag == rppv_Rule__ImpureContract) {
rt_slice t12849;
{
rt_slice t12841 = {s12841, 28, 0};
rt_slice t12843 = v_p.f_name;
rt_slice t12844 = rpp_join(t12841, t12843);
rt_slice v_start = t12844;
(void)v_start;
rt_slice t12847 = {s12847, 12, 0};
rt_slice t12848 = rpp_join(v_start, t12847);
t12849 = t12848;
}
t12876 = t12849;
} else if (t12800.tag == rppv_Rule__ListInContract) {
rt_slice t12853;
{
rt_slice t12852 = {s12852, 40, 0};
t12853 = t12852;
}
t12876 = t12853;
} else if (t12800.tag == rppv_Rule__NeedsAlloc) {
rt_slice t12860;
{
rt_slice t12857 = v_p.f_within;
rt_slice t12858 = {s12858, 56, 0};
rt_slice t12859 = rpp_join(t12857, t12858);
t12860 = t12859;
}
t12876 = t12860;
} else if (t12800.tag == rppv_Rule__UnknownEffect) {
rt_slice t12867;
{
rt_slice t12863 = {s12863, 16, 0};
rt_slice t12865 = v_p.f_name;
rt_slice t12866 = rpp_join(t12863, t12865);
t12867 = t12866;
}
t12876 = t12867;
} else {
rt_slice t12874;
{
rt_slice t12871 = v_p.f_within;
rt_slice t12872 = {s12872, 58, 0};
rt_slice t12873 = rpp_join(t12871, t12872);
t12874 = t12873;
}
t12876 = t12874;
}
t12877 = t12876;
}
v_out = t12877;
return v_out;
}
uint64_t rpp_report(rpps_Loaded v_program, rt_slice v_path, rpps_Summary v_summary) {
uint64_t v_status;
(void)v_status;
uint64_t t12973;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_heard = true;
(void)v_heard;
bool ran12934 = false;
rt_num was12934 = 0;
(void)ran12934;
(void)was12934;
int phase12934 = 0;
(void)phase12934;
for (;;) {
goto skip12898;
cond12934: {
rt_slice t12896 = v_summary.f_problems;
uint64_t t12897 = t12896.len;
bool t12898 = (v_i < t12897);
if (!(t12898)) break;
goto body12934;
}
skip12898: ;
goto skip12904;
go12904: {
rt_slice t12901 = v_summary.f_problems;
rt_num t12902 = (rt_num)t12901.len;
bool t12903 = (((rt_num)v_i) <= t12902);
if (!(t12903)) rt_fail(3343, "loop invariant failed");
goto aft12904;
}
skip12904: ;
goto skip12910;
go12910: {
rt_slice t12906 = v_summary.f_problems;
rt_num t12907 = (rt_num)t12906.len;
rt_num t12909 = rt_csub(t12907, ((rt_num)v_i), 3344);
rt_num now12910 = t12909;
if (phase12934 == 1 && !(was12934 >= 0 && now12910 < was12934)) rt_fail(3342, "loop measure did not decrease");
was12934 = now12910;
if (phase12934 == 1) goto one12934;
goto two12934;
}
skip12910: ;
goto go12904;
aft12904: ;
if (ran12934) { phase12934 = 1; goto go12910; } one12934: ;
goto cond12934;
body12934: ;
phase12934 = 2; goto go12910; two12934: ;
ran12934 = true;
{
rt_slice t12912 = v_summary.f_problems;
uint64_t at12914 = rt_index(t12912, v_i, 3346);
rpps_Problem t12914 = ((const rpps_Problem *)t12912.data)[at12914];
rpps_Problem v_p = t12914;
(void)v_p;
uint64_t t12918 = v_p.f_at;
rt_slice t12919 = rpp_place(v_program, t12918);
rt_slice t12921 = rpp_describe(v_p);
rt_slice t12922 = rpp_join(t12919, t12921);
rt_slice v_line = t12922;
(void)v_line;
bool t12925 = rt_print(v_line);
bool t12927 = t12925;
if (t12927) {
t12927 = v_heard;
}
v_heard = t12927;
uint64_t t12931 = rt_add(v_i, UINT64_C(1), 3349);
v_i = t12931;
}
}
rt_slice t12936 = v_summary.f_problems;
uint64_t t12937 = t12936.len;
bool t12939 = (t12937 == UINT64_C(0));
if (t12939) {
{
rt_slice t12941 = {s12941, 45, 0};
rt_slice t12942 = rpp_join(v_path, t12941);
rt_slice v_start = t12942;
(void)v_start;
uint64_t t12946 = v_summary.f_functions;
rt_slice t12947 = rpp_digits(t12946);
rt_slice t12948 = rpp_join(v_start, t12947);
rt_slice t12949 = {s12949, 11, 0};
rt_slice t12950 = rpp_join(t12948, t12949);
rt_slice v_line = t12950;
(void)v_line;
bool t12953 = rt_print(v_line);
v_heard = t12953;
}
}
uint64_t t12972;
bool t12958 = !(v_heard);
if (t12958) {
uint64_t t12960;
{
t12960 = UINT64_C(2);
}
t12972 = t12960;
} else {
uint64_t t12971;
{
uint64_t t12970;
rt_slice t12962 = v_summary.f_problems;
uint64_t t12963 = t12962.len;
bool t12965 = (t12963 == UINT64_C(0));
if (t12965) {
uint64_t t12967;
{
t12967 = UINT64_C(0);
}
t12970 = t12967;
} else {
uint64_t t12969;
{
t12969 = UINT64_C(1);
}
t12970 = t12969;
}
t12971 = t12970;
}
t12972 = t12971;
}
t12973 = t12972;
}
v_status = t12973;
return v_status;
}
bool rpp_is_digit(uint64_t v_c) {
bool v_yes;
(void)v_yes;
bool t13148;
{
bool t13143 = (v_c >= UINT64_C(48));
bool t13147 = t13143;
if (t13147) {
bool t13146 = (v_c <= UINT64_C(57));
t13147 = t13146;
}
t13148 = t13147;
}
v_yes = t13148;
return v_yes;
}
bool rpp_is_letter(uint64_t v_c) {
bool v_yes;
(void)v_yes;
bool t13174;
{
bool t13157 = (v_c >= UINT64_C(65));
bool t13161 = t13157;
if (t13161) {
bool t13160 = (v_c <= UINT64_C(90));
t13161 = t13160;
}
bool t13169 = t13161;
if (!t13169) {
bool t13164 = (v_c >= UINT64_C(97));
bool t13168 = t13164;
if (t13168) {
bool t13167 = (v_c <= UINT64_C(122));
t13168 = t13167;
}
t13169 = t13168;
}
bool t13173 = t13169;
if (!t13173) {
bool t13172 = (v_c == UINT64_C(95));
t13173 = t13172;
}
t13174 = t13173;
}
v_yes = t13174;
return v_yes;
}
bool rpp_same_text(rt_slice v_s, uint64_t v_a, uint64_t v_b, uint64_t v_c, uint64_t v_d) {
bool v_yes;
(void)v_yes;
bool t13263;
{
bool t13262;
bool t13191 = (v_a <= v_b);
bool t13196 = t13191;
if (t13196) {
uint64_t t13194 = v_s.len;
bool t13195 = (v_b <= t13194);
t13196 = t13195;
}
bool t13200 = t13196;
if (t13200) {
bool t13199 = (v_c <= v_d);
t13200 = t13199;
}
bool t13205 = t13200;
if (t13205) {
uint64_t t13203 = v_s.len;
bool t13204 = (v_d <= t13203);
t13205 = t13204;
}
bool t13213 = t13205;
if (t13213) {
uint64_t t13208 = rt_sub(v_b, v_a, 3435);
uint64_t t13211 = rt_sub(v_d, v_c, 3435);
bool t13212 = (t13208 == t13211);
t13213 = t13212;
}
if (t13213) {
bool t13259;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_same = true;
(void)v_same;
bool ran13257 = false;
rt_num was13257 = 0;
(void)ran13257;
(void)was13257;
int phase13257 = 0;
(void)phase13257;
for (;;) {
goto skip13224;
cond13257: {
uint64_t t13221 = rt_sub(v_b, v_a, 3438);
bool t13222 = (v_i < t13221);
bool t13224 = t13222;
if (t13224) {
t13224 = v_same;
}
if (!(t13224)) break;
goto body13257;
}
skip13224: ;
goto skip13230;
go13230: {
rt_num t13228 = rt_csub(((rt_num)v_b), ((rt_num)v_a), 3439);
bool t13229 = (((rt_num)v_i) <= t13228);
if (!(t13229)) rt_fail(3439, "loop invariant failed");
goto aft13230;
}
skip13230: ;
goto skip13236;
go13236: {
rt_num t13233 = rt_csub(((rt_num)v_b), ((rt_num)v_a), 3440);
rt_num t13235 = rt_csub(t13233, ((rt_num)v_i), 3440);
rt_num now13236 = t13235;
if (phase13257 == 1 && !(was13257 >= 0 && now13236 < was13257)) rt_fail(3438, "loop measure did not decrease");
was13257 = now13236;
if (phase13257 == 1) goto one13257;
goto two13257;
}
skip13236: ;
goto go13230;
aft13230: ;
if (ran13257) { phase13257 = 1; goto go13236; } one13257: ;
goto cond13257;
body13257: ;
phase13257 = 2; goto go13236; two13257: ;
ran13257 = true;
{
uint64_t t13240 = rt_add(v_a, v_i, 3442);
uint64_t at13241 = rt_index(v_s, t13240, 3442);
uint64_t t13241 = ((const uint64_t *)v_s.data)[at13241];
uint64_t t13245 = rt_add(v_c, v_i, 3442);
uint64_t at13246 = rt_index(v_s, t13245, 3442);
uint64_t t13246 = ((const uint64_t *)v_s.data)[at13246];
bool t13247 = (t13241 != t13246);
if (t13247) {
{
v_same = false;
}
}
uint64_t t13254 = rt_add(v_i, UINT64_C(1), 3443);
v_i = t13254;
}
}
t13259 = v_same;
}
t13262 = t13259;
} else {
bool t13261;
{
t13261 = false;
}
t13262 = t13261;
}
t13263 = t13262;
}
v_yes = t13263;
return v_yes;
}
bool rpp_spells(rt_slice v_s, uint64_t v_from, uint64_t v_to, rt_slice v_word) {
bool v_yes;
(void)v_yes;
bool t13335;
{
bool t13334;
bool t13278 = (v_from <= v_to);
bool t13283 = t13278;
if (t13283) {
uint64_t t13281 = v_s.len;
bool t13282 = (v_to <= t13281);
t13283 = t13282;
}
bool t13290 = t13283;
if (t13290) {
uint64_t t13286 = rt_sub(v_to, v_from, 3454);
uint64_t t13288 = v_word.len;
bool t13289 = (t13286 == t13288);
t13290 = t13289;
}
if (t13290) {
bool t13331;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_same = true;
(void)v_same;
bool ran13329 = false;
rt_num was13329 = 0;
(void)ran13329;
(void)was13329;
int phase13329 = 0;
(void)phase13329;
for (;;) {
goto skip13300;
cond13329: {
uint64_t t13297 = v_word.len;
bool t13298 = (v_i < t13297);
bool t13300 = t13298;
if (t13300) {
t13300 = v_same;
}
if (!(t13300)) break;
goto body13329;
}
skip13300: ;
goto skip13305;
go13305: {
rt_num t13303 = (rt_num)v_word.len;
bool t13304 = (((rt_num)v_i) <= t13303);
if (!(t13304)) rt_fail(3458, "loop invariant failed");
goto aft13305;
}
skip13305: ;
goto skip13310;
go13310: {
rt_num t13307 = (rt_num)v_word.len;
rt_num t13309 = rt_csub(t13307, ((rt_num)v_i), 3459);
rt_num now13310 = t13309;
if (phase13329 == 1 && !(was13329 >= 0 && now13310 < was13329)) rt_fail(3457, "loop measure did not decrease");
was13329 = now13310;
if (phase13329 == 1) goto one13329;
goto two13329;
}
skip13310: ;
goto go13305;
aft13305: ;
if (ran13329) { phase13329 = 1; goto go13310; } one13329: ;
goto cond13329;
body13329: ;
phase13329 = 2; goto go13310; two13329: ;
ran13329 = true;
{
uint64_t t13314 = rt_add(v_from, v_i, 3461);
uint64_t at13315 = rt_index(v_s, t13314, 3461);
uint64_t t13315 = ((const uint64_t *)v_s.data)[at13315];
uint64_t at13318 = rt_index(v_word, v_i, 3461);
uint64_t t13318 = ((const uint64_t *)v_word.data)[at13318];
bool t13319 = (t13315 != t13318);
if (t13319) {
{
v_same = false;
}
}
uint64_t t13326 = rt_add(v_i, UINT64_C(1), 3462);
v_i = t13326;
}
}
t13331 = v_same;
}
t13334 = t13331;
} else {
bool t13333;
{
t13333 = false;
}
t13334 = t13333;
}
t13335 = t13334;
}
v_yes = t13335;
return v_yes;
}
uint64_t rpp_keyword(rt_slice v_s, uint64_t v_a, uint64_t v_b) {
uint64_t v_code;
(void)v_code;
uint64_t t13509;
{
uint64_t t13508;
rt_slice t13349 = {s13349, 2, 0};
bool t13350 = rpp_spells(v_s, v_a, v_b, t13349);
if (t13350) {
uint64_t t13352;
{
t13352 = UINT64_C(300);
}
t13508 = t13352;
} else {
uint64_t t13507;
{
uint64_t t13506;
rt_slice t13356 = {s13356, 6, 0};
bool t13357 = rpp_spells(v_s, v_a, v_b, t13356);
if (t13357) {
uint64_t t13359;
{
t13359 = UINT64_C(301);
}
t13506 = t13359;
} else {
uint64_t t13505;
{
uint64_t t13504;
rt_slice t13363 = {s13363, 6, 0};
bool t13364 = rpp_spells(v_s, v_a, v_b, t13363);
if (t13364) {
uint64_t t13366;
{
t13366 = UINT64_C(302);
}
t13504 = t13366;
} else {
uint64_t t13503;
{
uint64_t t13502;
rt_slice t13370 = {s13370, 4, 0};
bool t13371 = rpp_spells(v_s, v_a, v_b, t13370);
if (t13371) {
uint64_t t13373;
{
t13373 = UINT64_C(303);
}
t13502 = t13373;
} else {
uint64_t t13501;
{
uint64_t t13500;
rt_slice t13377 = {s13377, 3, 0};
bool t13378 = rpp_spells(v_s, v_a, v_b, t13377);
if (t13378) {
uint64_t t13380;
{
t13380 = UINT64_C(304);
}
t13500 = t13380;
} else {
uint64_t t13499;
{
uint64_t t13498;
rt_slice t13384 = {s13384, 3, 0};
bool t13385 = rpp_spells(v_s, v_a, v_b, t13384);
if (t13385) {
uint64_t t13387;
{
t13387 = UINT64_C(305);
}
t13498 = t13387;
} else {
uint64_t t13497;
{
uint64_t t13496;
rt_slice t13391 = {s13391, 2, 0};
bool t13392 = rpp_spells(v_s, v_a, v_b, t13391);
if (t13392) {
uint64_t t13394;
{
t13394 = UINT64_C(306);
}
t13496 = t13394;
} else {
uint64_t t13495;
{
uint64_t t13494;
rt_slice t13398 = {s13398, 4, 0};
bool t13399 = rpp_spells(v_s, v_a, v_b, t13398);
if (t13399) {
uint64_t t13401;
{
t13401 = UINT64_C(307);
}
t13494 = t13401;
} else {
uint64_t t13493;
{
uint64_t t13492;
rt_slice t13405 = {s13405, 5, 0};
bool t13406 = rpp_spells(v_s, v_a, v_b, t13405);
if (t13406) {
uint64_t t13408;
{
t13408 = UINT64_C(308);
}
t13492 = t13408;
} else {
uint64_t t13491;
{
uint64_t t13490;
rt_slice t13412 = {s13412, 5, 0};
bool t13413 = rpp_spells(v_s, v_a, v_b, t13412);
if (t13413) {
uint64_t t13415;
{
t13415 = UINT64_C(309);
}
t13490 = t13415;
} else {
uint64_t t13489;
{
uint64_t t13488;
rt_slice t13419 = {s13419, 4, 0};
bool t13420 = rpp_spells(v_s, v_a, v_b, t13419);
if (t13420) {
uint64_t t13422;
{
t13422 = UINT64_C(310);
}
t13488 = t13422;
} else {
uint64_t t13487;
{
uint64_t t13486;
rt_slice t13426 = {s13426, 5, 0};
bool t13427 = rpp_spells(v_s, v_a, v_b, t13426);
if (t13427) {
uint64_t t13429;
{
t13429 = UINT64_C(311);
}
t13486 = t13429;
} else {
uint64_t t13485;
{
uint64_t t13484;
rt_slice t13433 = {s13433, 8, 0};
bool t13434 = rpp_spells(v_s, v_a, v_b, t13433);
if (t13434) {
uint64_t t13436;
{
t13436 = UINT64_C(312);
}
t13484 = t13436;
} else {
uint64_t t13483;
{
uint64_t t13482;
rt_slice t13440 = {s13440, 7, 0};
bool t13441 = rpp_spells(v_s, v_a, v_b, t13440);
if (t13441) {
uint64_t t13443;
{
t13443 = UINT64_C(313);
}
t13482 = t13443;
} else {
uint64_t t13481;
{
uint64_t t13480;
rt_slice t13447 = {s13447, 7, 0};
bool t13448 = rpp_spells(v_s, v_a, v_b, t13447);
if (t13448) {
uint64_t t13450;
{
t13450 = UINT64_C(314);
}
t13480 = t13450;
} else {
uint64_t t13479;
{
uint64_t t13478;
rt_slice t13454 = {s13454, 9, 0};
bool t13455 = rpp_spells(v_s, v_a, v_b, t13454);
if (t13455) {
uint64_t t13457;
{
t13457 = UINT64_C(315);
}
t13478 = t13457;
} else {
uint64_t t13477;
{
uint64_t t13476;
rt_slice t13461 = {s13461, 9, 0};
bool t13462 = rpp_spells(v_s, v_a, v_b, t13461);
if (t13462) {
uint64_t t13464;
{
t13464 = UINT64_C(316);
}
t13476 = t13464;
} else {
uint64_t t13475;
{
uint64_t t13474;
rt_slice t13468 = {s13468, 1, 0};
bool t13469 = rpp_spells(v_s, v_a, v_b, t13468);
if (t13469) {
uint64_t t13471;
{
t13471 = UINT64_C(5);
}
t13474 = t13471;
} else {
uint64_t t13473;
{
t13473 = UINT64_C(1);
}
t13474 = t13473;
}
t13475 = t13474;
}
t13476 = t13475;
}
t13477 = t13476;
}
t13478 = t13477;
}
t13479 = t13478;
}
t13480 = t13479;
}
t13481 = t13480;
}
t13482 = t13481;
}
t13483 = t13482;
}
t13484 = t13483;
}
t13485 = t13484;
}
t13486 = t13485;
}
t13487 = t13486;
}
t13488 = t13487;
}
t13489 = t13488;
}
t13490 = t13489;
}
t13491 = t13490;
}
t13492 = t13491;
}
t13493 = t13492;
}
t13494 = t13493;
}
t13495 = t13494;
}
t13496 = t13495;
}
t13497 = t13496;
}
t13498 = t13497;
}
t13499 = t13498;
}
t13500 = t13499;
}
t13501 = t13500;
}
t13502 = t13501;
}
t13503 = t13502;
}
t13504 = t13503;
}
t13505 = t13504;
}
t13506 = t13505;
}
t13507 = t13506;
}
t13508 = t13507;
}
t13509 = t13508;
}
v_code = t13509;
return v_code;
}
uint64_t rpp_pair(uint64_t v_a, uint64_t v_b) {
uint64_t v_code;
(void)v_code;
uint64_t t13618;
{
uint64_t t13617;
bool t13520 = (v_a == UINT64_C(58));
bool t13524 = t13520;
if (t13524) {
bool t13523 = (v_b == UINT64_C(58));
t13524 = t13523;
}
if (t13524) {
uint64_t t13526;
{
t13526 = UINT64_C(400);
}
t13617 = t13526;
} else {
uint64_t t13616;
{
uint64_t t13615;
bool t13529 = (v_a == UINT64_C(45));
bool t13533 = t13529;
if (t13533) {
bool t13532 = (v_b == UINT64_C(62));
t13533 = t13532;
}
if (t13533) {
uint64_t t13535;
{
t13535 = UINT64_C(401);
}
t13615 = t13535;
} else {
uint64_t t13614;
{
uint64_t t13613;
bool t13538 = (v_a == UINT64_C(61));
bool t13542 = t13538;
if (t13542) {
bool t13541 = (v_b == UINT64_C(62));
t13542 = t13541;
}
if (t13542) {
uint64_t t13544;
{
t13544 = UINT64_C(402);
}
t13613 = t13544;
} else {
uint64_t t13612;
{
uint64_t t13611;
bool t13547 = (v_a == UINT64_C(61));
bool t13551 = t13547;
if (t13551) {
bool t13550 = (v_b == UINT64_C(61));
t13551 = t13550;
}
if (t13551) {
uint64_t t13553;
{
t13553 = UINT64_C(403);
}
t13611 = t13553;
} else {
uint64_t t13610;
{
uint64_t t13609;
bool t13556 = (v_a == UINT64_C(33));
bool t13560 = t13556;
if (t13560) {
bool t13559 = (v_b == UINT64_C(61));
t13560 = t13559;
}
if (t13560) {
uint64_t t13562;
{
t13562 = UINT64_C(404);
}
t13609 = t13562;
} else {
uint64_t t13608;
{
uint64_t t13607;
bool t13565 = (v_a == UINT64_C(60));
bool t13569 = t13565;
if (t13569) {
bool t13568 = (v_b == UINT64_C(61));
t13569 = t13568;
}
if (t13569) {
uint64_t t13571;
{
t13571 = UINT64_C(405);
}
t13607 = t13571;
} else {
uint64_t t13606;
{
uint64_t t13605;
bool t13574 = (v_a == UINT64_C(62));
bool t13578 = t13574;
if (t13578) {
bool t13577 = (v_b == UINT64_C(61));
t13578 = t13577;
}
if (t13578) {
uint64_t t13580;
{
t13580 = UINT64_C(406);
}
t13605 = t13580;
} else {
uint64_t t13604;
{
uint64_t t13603;
bool t13583 = (v_a == UINT64_C(38));
bool t13587 = t13583;
if (t13587) {
bool t13586 = (v_b == UINT64_C(38));
t13587 = t13586;
}
if (t13587) {
uint64_t t13589;
{
t13589 = UINT64_C(407);
}
t13603 = t13589;
} else {
uint64_t t13602;
{
uint64_t t13601;
bool t13592 = (v_a == UINT64_C(124));
bool t13596 = t13592;
if (t13596) {
bool t13595 = (v_b == UINT64_C(124));
t13596 = t13595;
}
if (t13596) {
uint64_t t13598;
{
t13598 = UINT64_C(408);
}
t13601 = t13598;
} else {
uint64_t t13600;
{
t13600 = UINT64_C(0);
}
t13601 = t13600;
}
t13602 = t13601;
}
t13603 = t13602;
}
t13604 = t13603;
}
t13605 = t13604;
}
t13606 = t13605;
}
t13607 = t13606;
}
t13608 = t13607;
}
t13609 = t13608;
}
t13610 = t13609;
}
t13611 = t13610;
}
t13612 = t13611;
}
t13613 = t13612;
}
t13614 = t13613;
}
t13615 = t13614;
}
t13616 = t13615;
}
t13617 = t13616;
}
t13618 = t13617;
}
v_code = t13618;
return v_code;
}
rt_slice rpp_lex(rt_slice v_s) {
rt_slice v_out;
(void)v_out;
rt_slice t13949;
{
rt_slice t13627 = {0, 0, 0};
rt_slice v_tokens = t13627;
(void)v_tokens;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran13947 = false;
rt_num was13947 = 0;
(void)ran13947;
(void)was13947;
int phase13947 = 0;
(void)phase13947;
for (;;) {
goto skip13634;
cond13947: {
uint64_t t13633 = v_s.len;
bool t13634 = (v_i < t13633);
if (!(t13634)) break;
goto body13947;
}
skip13634: ;
goto skip13639;
go13639: {
rt_num t13637 = (rt_num)v_s.len;
bool t13638 = (((rt_num)v_i) <= t13637);
if (!(t13638)) rt_fail(3516, "loop invariant failed");
goto aft13639;
}
skip13639: ;
goto skip13644;
go13644: {
rt_num t13641 = (rt_num)v_s.len;
rt_num t13643 = rt_csub(t13641, ((rt_num)v_i), 3517);
rt_num now13644 = t13643;
if (phase13947 == 1 && !(was13947 >= 0 && now13644 < was13947)) rt_fail(3515, "loop measure did not decrease");
was13947 = now13644;
if (phase13947 == 1) goto one13947;
goto two13947;
}
skip13644: ;
goto go13639;
aft13639: ;
if (ran13947) { phase13947 = 1; goto go13644; } one13947: ;
goto cond13947;
body13947: ;
phase13947 = 2; goto go13644; two13947: ;
ran13947 = true;
{
uint64_t at13647 = rt_index(v_s, v_i, 3519);
uint64_t t13647 = ((const uint64_t *)v_s.data)[at13647];
uint64_t v_c = t13647;
(void)v_c;
uint64_t v_start = v_i;
(void)v_start;
uint64_t t13653 = rt_add(v_i, UINT64_C(1), 3521);
v_i = t13653;
uint64_t t13665;
uint64_t t13657 = v_s.len;
bool t13658 = (v_i < t13657);
if (t13658) {
uint64_t t13662;
{
uint64_t at13661 = rt_index(v_s, v_i, 3522);
uint64_t t13661 = ((const uint64_t *)v_s.data)[at13661];
t13662 = t13661;
}
t13665 = t13662;
} else {
uint64_t t13664;
{
t13664 = UINT64_C(0);
}
t13665 = t13664;
}
uint64_t v_d = t13665;
(void)v_d;
bool t13669 = (v_c == UINT64_C(47));
bool t13673 = t13669;
if (t13673) {
bool t13672 = (v_d == UINT64_C(47));
t13673 = t13672;
}
if (t13673) {
{
bool ran13703 = false;
rt_num was13703 = 0;
(void)ran13703;
(void)was13703;
int phase13703 = 0;
(void)phase13703;
for (;;) {
goto skip13683;
cond13703: {
uint64_t t13676 = v_s.len;
bool t13677 = (v_i < t13676);
bool t13683 = t13677;
if (t13683) {
uint64_t at13680 = rt_index(v_s, v_i, 3524);
uint64_t t13680 = ((const uint64_t *)v_s.data)[at13680];
bool t13682 = (t13680 != UINT64_C(10));
t13683 = t13682;
}
if (!(t13683)) break;
goto body13703;
}
skip13683: ;
goto skip13692;
go13692: {
bool t13686 = (((rt_num)v_start) < ((rt_num)v_i));
bool t13691 = t13686;
if (t13691) {
rt_num t13689 = (rt_num)v_s.len;
bool t13690 = (((rt_num)v_i) <= t13689);
t13691 = t13690;
}
if (!(t13691)) rt_fail(3525, "loop invariant failed");
goto aft13692;
}
skip13692: ;
goto skip13697;
go13697: {
rt_num t13694 = (rt_num)v_s.len;
rt_num t13696 = rt_csub(t13694, ((rt_num)v_i), 3526);
rt_num now13697 = t13696;
if (phase13703 == 1 && !(was13703 >= 0 && now13697 < was13703)) rt_fail(3524, "loop measure did not decrease");
was13703 = now13697;
if (phase13703 == 1) goto one13703;
goto two13703;
}
skip13697: ;
goto go13692;
aft13692: ;
if (ran13703) { phase13703 = 1; goto go13697; } one13703: ;
goto cond13703;
body13703: ;
phase13703 = 2; goto go13697; two13703: ;
ran13703 = true;
{
uint64_t t13700 = rt_add(v_i, UINT64_C(1), 3528);
v_i = t13700;
}
}
}
} else {
{
bool t13706 = rpp_is_letter(v_c);
if (t13706) {
{
bool ran13740 = false;
rt_num was13740 = 0;
(void)ran13740;
(void)was13740;
int phase13740 = 0;
(void)phase13740;
for (;;) {
goto skip13720;
cond13740: {
uint64_t t13709 = v_s.len;
bool t13710 = (v_i < t13709);
bool t13720 = t13710;
if (t13720) {
uint64_t at13713 = rt_index(v_s, v_i, 3531);
uint64_t t13713 = ((const uint64_t *)v_s.data)[at13713];
bool t13714 = rpp_is_letter(t13713);
bool t13719 = t13714;
if (!t13719) {
uint64_t at13717 = rt_index(v_s, v_i, 3531);
uint64_t t13717 = ((const uint64_t *)v_s.data)[at13717];
bool t13718 = rpp_is_digit(t13717);
t13719 = t13718;
}
t13720 = t13719;
}
if (!(t13720)) break;
goto body13740;
}
skip13720: ;
goto skip13729;
go13729: {
bool t13723 = (((rt_num)v_start) < ((rt_num)v_i));
bool t13728 = t13723;
if (t13728) {
rt_num t13726 = (rt_num)v_s.len;
bool t13727 = (((rt_num)v_i) <= t13726);
t13728 = t13727;
}
if (!(t13728)) rt_fail(3532, "loop invariant failed");
goto aft13729;
}
skip13729: ;
goto skip13734;
go13734: {
rt_num t13731 = (rt_num)v_s.len;
rt_num t13733 = rt_csub(t13731, ((rt_num)v_i), 3533);
rt_num now13734 = t13733;
if (phase13740 == 1 && !(was13740 >= 0 && now13734 < was13740)) rt_fail(3531, "loop measure did not decrease");
was13740 = now13734;
if (phase13740 == 1) goto one13740;
goto two13740;
}
skip13734: ;
goto go13729;
aft13729: ;
if (ran13740) { phase13740 = 1; goto go13734; } one13740: ;
goto cond13740;
body13740: ;
phase13740 = 2; goto go13734; two13740: ;
ran13740 = true;
{
uint64_t t13737 = rt_add(v_i, UINT64_C(1), 3535);
v_i = t13737;
}
}
uint64_t t13745 = rpp_keyword(v_s, v_start, v_i);
rpps_Token t13751 = {.f_code = t13745, .f_from = v_start, .f_to = v_i, };
rpps_Token item13752 = t13751;
rt_slice t13752 = rt_push(v_tokens, &item13752, sizeof item13752);
v_tokens = t13752;
}
} else {
{
bool t13756 = rpp_is_digit(v_c);
if (t13756) {
{
bool ran13785 = false;
rt_num was13785 = 0;
(void)ran13785;
(void)was13785;
int phase13785 = 0;
(void)phase13785;
for (;;) {
goto skip13765;
cond13785: {
uint64_t t13759 = v_s.len;
bool t13760 = (v_i < t13759);
bool t13765 = t13760;
if (t13765) {
uint64_t at13763 = rt_index(v_s, v_i, 3539);
uint64_t t13763 = ((const uint64_t *)v_s.data)[at13763];
bool t13764 = rpp_is_digit(t13763);
t13765 = t13764;
}
if (!(t13765)) break;
goto body13785;
}
skip13765: ;
goto skip13774;
go13774: {
bool t13768 = (((rt_num)v_start) < ((rt_num)v_i));
bool t13773 = t13768;
if (t13773) {
rt_num t13771 = (rt_num)v_s.len;
bool t13772 = (((rt_num)v_i) <= t13771);
t13773 = t13772;
}
if (!(t13773)) rt_fail(3540, "loop invariant failed");
goto aft13774;
}
skip13774: ;
goto skip13779;
go13779: {
rt_num t13776 = (rt_num)v_s.len;
rt_num t13778 = rt_csub(t13776, ((rt_num)v_i), 3541);
rt_num now13779 = t13778;
if (phase13785 == 1 && !(was13785 >= 0 && now13779 < was13785)) rt_fail(3539, "loop measure did not decrease");
was13785 = now13779;
if (phase13785 == 1) goto one13785;
goto two13785;
}
skip13779: ;
goto go13774;
aft13774: ;
if (ran13785) { phase13785 = 1; goto go13779; } one13785: ;
goto cond13785;
body13785: ;
phase13785 = 2; goto go13779; two13785: ;
ran13785 = true;
{
uint64_t t13782 = rt_add(v_i, UINT64_C(1), 3543);
v_i = t13782;
}
}
rpps_Token t13793 = {.f_code = UINT64_C(2), .f_from = v_start, .f_to = v_i, };
rpps_Token item13794 = t13793;
rt_slice t13794 = rt_push(v_tokens, &item13794, sizeof item13794);
v_tokens = t13794;
}
} else {
{
bool t13799 = (v_c == UINT64_C(34));
if (t13799) {
{
bool ran13841 = false;
rt_num was13841 = 0;
(void)ran13841;
(void)was13841;
int phase13841 = 0;
(void)phase13841;
for (;;) {
goto skip13821;
cond13841: {
uint64_t t13802 = v_s.len;
bool t13803 = (v_i < t13802);
bool t13809 = t13803;
if (t13809) {
uint64_t at13806 = rt_index(v_s, v_i, 3547);
uint64_t t13806 = ((const uint64_t *)v_s.data)[at13806];
bool t13808 = (t13806 != UINT64_C(34));
t13809 = t13808;
}
bool t13815 = t13809;
if (t13815) {
uint64_t at13812 = rt_index(v_s, v_i, 3547);
uint64_t t13812 = ((const uint64_t *)v_s.data)[at13812];
bool t13814 = (t13812 != UINT64_C(92));
t13815 = t13814;
}
bool t13821 = t13815;
if (t13821) {
uint64_t at13818 = rt_index(v_s, v_i, 3547);
uint64_t t13818 = ((const uint64_t *)v_s.data)[at13818];
bool t13820 = (t13818 != UINT64_C(10));
t13821 = t13820;
}
if (!(t13821)) break;
goto body13841;
}
skip13821: ;
goto skip13830;
go13830: {
bool t13824 = (((rt_num)v_start) < ((rt_num)v_i));
bool t13829 = t13824;
if (t13829) {
rt_num t13827 = (rt_num)v_s.len;
bool t13828 = (((rt_num)v_i) <= t13827);
t13829 = t13828;
}
if (!(t13829)) rt_fail(3548, "loop invariant failed");
goto aft13830;
}
skip13830: ;
goto skip13835;
go13835: {
rt_num t13832 = (rt_num)v_s.len;
rt_num t13834 = rt_csub(t13832, ((rt_num)v_i), 3549);
rt_num now13835 = t13834;
if (phase13841 == 1 && !(was13841 >= 0 && now13835 < was13841)) rt_fail(3547, "loop measure did not decrease");
was13841 = now13835;
if (phase13841 == 1) goto one13841;
goto two13841;
}
skip13835: ;
goto go13830;
aft13830: ;
if (ran13841) { phase13841 = 1; goto go13835; } one13841: ;
goto cond13841;
body13841: ;
phase13841 = 2; goto go13835; two13841: ;
ran13841 = true;
{
uint64_t t13838 = rt_add(v_i, UINT64_C(1), 3551);
v_i = t13838;
}
}
uint64_t v_code = UINT64_C(0);
(void)v_code;
uint64_t t13846 = v_s.len;
bool t13847 = (v_i < t13846);
bool t13853 = t13847;
if (t13853) {
uint64_t at13850 = rt_index(v_s, v_i, 3554);
uint64_t t13850 = ((const uint64_t *)v_s.data)[at13850];
bool t13852 = (t13850 == UINT64_C(34));
t13853 = t13852;
}
if (t13853) {
{
uint64_t t13856 = rt_add(v_i, UINT64_C(1), 3555);
v_i = t13856;
v_code = UINT64_C(3);
}
}
rpps_Token t13869 = {.f_code = v_code, .f_from = v_start, .f_to = v_i, };
rpps_Token item13870 = t13869;
rt_slice t13870 = rt_push(v_tokens, &item13870, sizeof item13870);
v_tokens = t13870;
}
} else {
{
uint64_t t13875 = rpp_pair(v_c, v_d);
bool t13877 = (t13875 > UINT64_C(0));
bool t13882 = t13877;
if (t13882) {
uint64_t t13880 = v_s.len;
bool t13881 = (v_i < t13880);
t13882 = t13881;
}
if (t13882) {
{
uint64_t t13885 = rt_add(v_i, UINT64_C(1), 3560);
v_i = t13885;
uint64_t t13890 = rpp_pair(v_c, v_d);
rpps_Token t13896 = {.f_code = t13890, .f_from = v_start, .f_to = v_i, };
rpps_Token item13897 = t13896;
rt_slice t13897 = rt_push(v_tokens, &item13897, sizeof item13897);
v_tokens = t13897;
}
} else {
{
bool t13902 = (v_c != UINT64_C(32));
bool t13906 = t13902;
if (t13906) {
bool t13905 = (v_c != UINT64_C(10));
t13906 = t13905;
}
bool t13910 = t13906;
if (t13910) {
bool t13909 = (v_c != UINT64_C(9));
t13910 = t13909;
}
bool t13914 = t13910;
if (t13914) {
bool t13913 = (v_c != UINT64_C(13));
t13914 = t13913;
}
if (t13914) {
{
uint64_t t13922;
bool t13917 = (v_c < UINT64_C(32));
if (t13917) {
uint64_t t13919;
{
t13919 = UINT64_C(0);
}
t13922 = t13919;
} else {
uint64_t t13921;
{
t13921 = v_c;
}
t13922 = t13921;
}
uint64_t v_code = t13922;
(void)v_code;
rpps_Token t13931 = {.f_code = v_code, .f_from = v_start, .f_to = v_i, };
rpps_Token item13932 = t13931;
rt_slice t13932 = rt_push(v_tokens, &item13932, sizeof item13932);
v_tokens = t13932;
}
}
}
}
}
}
}
}
}
}
}
}
}
}
t13949 = v_tokens;
}
v_out = t13949;
return v_out;
}
rt_slice rpp_mark_structs(rt_slice v_s, rt_slice v_tokens) {
rt_slice v_out;
(void)v_out;
rt_slice t14102;
{
rt_slice t13960 = {0, 0, 0};
rt_slice v_names = t13960;
(void)v_names;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool ran14006 = false;
rt_num was14006 = 0;
(void)ran14006;
(void)was14006;
int phase14006 = 0;
(void)phase14006;
for (;;) {
goto skip13967;
cond14006: {
uint64_t t13966 = v_tokens.len;
bool t13967 = (v_i < t13966);
if (!(t13967)) break;
goto body14006;
}
skip13967: ;
goto skip13972;
go13972: {
rt_num t13970 = (rt_num)v_tokens.len;
bool t13971 = (((rt_num)v_i) <= t13970);
if (!(t13971)) rt_fail(3577, "loop invariant failed");
goto aft13972;
}
skip13972: ;
goto skip13977;
go13977: {
rt_num t13974 = (rt_num)v_tokens.len;
rt_num t13976 = rt_csub(t13974, ((rt_num)v_i), 3578);
rt_num now13977 = t13976;
if (phase14006 == 1 && !(was14006 >= 0 && now13977 < was14006)) rt_fail(3576, "loop measure did not decrease");
was14006 = now13977;
if (phase14006 == 1) goto one14006;
goto two14006;
}
skip13977: ;
goto go13972;
aft13972: ;
if (ran14006) { phase14006 = 1; goto go13977; } one14006: ;
goto cond14006;
body14006: ;
phase14006 = 2; goto go13977; two14006: ;
ran14006 = true;
{
uint64_t at13980 = rt_index(v_tokens, v_i, 3580);
rpps_Token t13980 = ((const rpps_Token *)v_tokens.data)[at13980];
uint64_t t13981 = t13980.f_code;
bool t13983 = (t13981 == UINT64_C(302));
bool t13990 = t13983;
if (t13990) {
uint64_t t13986 = rt_add(v_i, UINT64_C(1), 3580);
uint64_t t13988 = v_tokens.len;
bool t13989 = (t13986 < t13988);
t13990 = t13989;
}
if (t13990) {
{
uint64_t t13995 = rt_add(v_i, UINT64_C(1), 3581);
uint64_t at13996 = rt_index(v_tokens, t13995, 3581);
rpps_Token t13996 = ((const rpps_Token *)v_tokens.data)[at13996];
rpps_Token item13997 = t13996;
rt_slice t13997 = rt_push(v_names, &item13997, sizeof item13997);
v_names = t13997;
}
}
uint64_t t14003 = rt_add(v_i, UINT64_C(1), 3583);
v_i = t14003;
}
}
rt_slice t14008 = {0, 0, 0};
rt_slice v_marked = t14008;
(void)v_marked;
uint64_t v_j = UINT64_C(0);
(void)v_j;
bool ran14100 = false;
rt_num was14100 = 0;
(void)ran14100;
(void)was14100;
int phase14100 = 0;
(void)phase14100;
for (;;) {
goto skip14015;
cond14100: {
uint64_t t14014 = v_tokens.len;
bool t14015 = (v_j < t14014);
if (!(t14015)) break;
goto body14100;
}
skip14015: ;
goto skip14025;
go14025: {
rt_num t14018 = (rt_num)v_tokens.len;
bool t14019 = (((rt_num)v_j) <= t14018);
bool t14024 = t14019;
if (t14024) {
rt_num t14021 = (rt_num)v_marked.len;
bool t14023 = (t14021 == ((rt_num)v_j));
t14024 = t14023;
}
if (!(t14024)) rt_fail(3588, "loop invariant failed");
goto aft14025;
}
skip14025: ;
goto skip14030;
go14030: {
rt_num t14027 = (rt_num)v_tokens.len;
rt_num t14029 = rt_csub(t14027, ((rt_num)v_j), 3589);
rt_num now14030 = t14029;
if (phase14100 == 1 && !(was14100 >= 0 && now14030 < was14100)) rt_fail(3587, "loop measure did not decrease");
was14100 = now14030;
if (phase14100 == 1) goto one14100;
goto two14100;
}
skip14030: ;
goto go14025;
aft14025: ;
if (ran14100) { phase14100 = 1; goto go14030; } one14100: ;
goto cond14100;
body14100: ;
phase14100 = 2; goto go14030; two14100: ;
ran14100 = true;
{
uint64_t at14033 = rt_index(v_tokens, v_j, 3591);
rpps_Token t14033 = ((const rpps_Token *)v_tokens.data)[at14033];
rpps_Token v_token = t14033;
(void)v_token;
uint64_t t14036 = v_token.f_code;
uint64_t v_code = t14036;
(void)v_code;
bool t14040 = (v_code == UINT64_C(1));
if (t14040) {
{
uint64_t v_k = UINT64_C(0);
(void)v_k;
bool ran14080 = false;
rt_num was14080 = 0;
(void)ran14080;
(void)was14080;
int phase14080 = 0;
(void)phase14080;
for (;;) {
goto skip14046;
cond14080: {
uint64_t t14045 = v_names.len;
bool t14046 = (v_k < t14045);
if (!(t14046)) break;
goto body14080;
}
skip14046: ;
goto skip14051;
go14051: {
rt_num t14049 = (rt_num)v_names.len;
bool t14050 = (((rt_num)v_k) <= t14049);
if (!(t14050)) rt_fail(3596, "loop invariant failed");
goto aft14051;
}
skip14051: ;
goto skip14056;
go14056: {
rt_num t14053 = (rt_num)v_names.len;
rt_num t14055 = rt_csub(t14053, ((rt_num)v_k), 3597);
rt_num now14056 = t14055;
if (phase14080 == 1 && !(was14080 >= 0 && now14056 < was14080)) rt_fail(3595, "loop measure did not decrease");
was14080 = now14056;
if (phase14080 == 1) goto one14080;
goto two14080;
}
skip14056: ;
goto go14051;
aft14051: ;
if (ran14080) { phase14080 = 1; goto go14056; } one14080: ;
goto cond14080;
body14080: ;
phase14080 = 2; goto go14056; two14080: ;
ran14080 = true;
{
uint64_t at14059 = rt_index(v_names, v_k, 3599);
rpps_Token t14059 = ((const rpps_Token *)v_names.data)[at14059];
rpps_Token v_name = t14059;
(void)v_name;
uint64_t t14063 = v_token.f_from;
uint64_t t14065 = v_token.f_to;
uint64_t t14067 = v_name.f_from;
uint64_t t14069 = v_name.f_to;
bool t14070 = rpp_same_text(v_s, t14063, t14065, t14067, t14069);
if (t14070) {
{
v_code = UINT64_C(4);
}
}
uint64_t t14077 = rt_add(v_k, UINT64_C(1), 3601);
v_k = t14077;
}
}
}
}
uint64_t t14087 = v_token.f_from;
uint64_t t14090 = v_token.f_to;
rpps_Token t14092 = {.f_code = v_code, .f_from = t14087, .f_to = t14090, };
rpps_Token item14093 = t14092;
rt_slice t14093 = rt_push(v_marked, &item14093, sizeof item14093);
v_marked = t14093;
uint64_t t14097 = rt_add(v_j, UINT64_C(1), 3605);
v_j = t14097;
}
}
t14102 = v_marked;
}
v_out = t14102;
return v_out;
}
uint64_t rpp_peek(rt_slice v_t, uint64_t v_at) {
uint64_t v_code;
(void)v_code;
goto skip14118;
go14118: {
bool t14112 = (((rt_num)v_code) == ((rt_num)UINT64_C(0)));
bool t14117 = t14112;
if (!t14117) {
rt_num t14115 = (rt_num)v_t.len;
bool t14116 = (((rt_num)v_at) < t14115);
t14117 = t14116;
}
if (!(t14117)) rt_fail(3613, "peek broke its promise (ensures)");
goto aft14118;
}
skip14118: ;
uint64_t t14132;
{
uint64_t t14131;
uint64_t t14122 = v_t.len;
bool t14123 = (v_at < t14122);
if (t14123) {
uint64_t t14128;
{
uint64_t at14126 = rt_index(v_t, v_at, 3616);
rpps_Token t14126 = ((const rpps_Token *)v_t.data)[at14126];
uint64_t t14127 = t14126.f_code;
t14128 = t14127;
}
t14131 = t14128;
} else {
uint64_t t14130;
{
t14130 = UINT64_C(0);
}
t14131 = t14130;
}
t14132 = t14131;
}
v_code = t14132;
goto go14118;
aft14118: ;
return v_code;
}
rpps_Step rpp_expect(rt_slice v_t, uint64_t v_at, uint64_t v_code) {
rpps_Step v_out;
(void)v_out;
rt_num t14144 = (rt_num)v_t.len;
bool t14145 = (((rt_num)v_at) <= t14144);
if (!(t14145)) rt_fail(3620, "requires failed calling expect");
goto skip14157;
go14157: {
rt_num t14149 = v_out.f_next;
bool t14150 = (((rt_num)v_at) <= t14149);
bool t14156 = t14150;
if (t14156) {
rt_num t14152 = v_out.f_next;
rt_num t14154 = (rt_num)v_t.len;
bool t14155 = (t14152 <= t14154);
t14156 = t14155;
}
if (!(t14156)) rt_fail(3621, "expect broke its promise (ensures)");
goto aft14157;
}
skip14157: ;
goto skip14166;
go14166: {
bool t14159 = v_out.f_ok;
bool t14160 = !(t14159);
bool t14165 = t14160;
if (!t14165) {
rt_num t14163 = v_out.f_next;
bool t14164 = (((rt_num)v_at) < t14163);
t14165 = t14164;
}
if (!(t14165)) rt_fail(3622, "expect broke its promise (ensures)");
goto aft14166;
}
skip14166: ;
rpps_Step t14194;
{
rpps_Step t14193;
uint64_t t14170 = v_t.len;
bool t14171 = (v_at < t14170);
bool t14178 = t14171;
if (t14178) {
uint64_t at14174 = rt_index(v_t, v_at, 3625);
rpps_Token t14174 = ((const rpps_Token *)v_t.data)[at14174];
uint64_t t14175 = t14174.f_code;
bool t14177 = (t14175 == v_code);
t14178 = t14177;
}
if (t14178) {
rpps_Step t14186;
{
uint64_t t14183 = rt_add(v_at, UINT64_C(1), 3626);
rpps_Step t14185 = {.f_ok = true, .f_next = t14183, };
t14186 = t14185;
}
t14193 = t14186;
} else {
rpps_Step t14192;
{
rpps_Step t14191 = {.f_ok = false, .f_next = v_at, };
t14192 = t14191;
}
t14193 = t14192;
}
t14194 = t14193;
}
v_out = t14194;
goto go14157;
aft14157: ;
goto go14166;
aft14166: ;
return v_out;
}
bool rpp_is_name(uint64_t v_code) {
bool v_yes;
(void)v_yes;
bool t14212;
{
bool t14203 = (v_code == UINT64_C(1));
bool t14207 = t14203;
if (!t14207) {
bool t14206 = (v_code == UINT64_C(4));
t14207 = t14206;
}
bool t14211 = t14207;
if (!t14211) {
bool t14210 = (v_code == UINT64_C(5));
t14211 = t14210;
}
t14212 = t14211;
}
v_yes = t14212;
return v_yes;
}
rpps_Step rpp_name_at(rt_slice v_t, uint64_t v_at) {
rpps_Step v_out;
(void)v_out;
rt_num t14222 = (rt_num)v_t.len;
bool t14223 = (((rt_num)v_at) <= t14222);
if (!(t14223)) rt_fail(3639, "requires failed calling name_at");
goto skip14235;
go14235: {
rt_num t14227 = v_out.f_next;
bool t14228 = (((rt_num)v_at) <= t14227);
bool t14234 = t14228;
if (t14234) {
rt_num t14230 = v_out.f_next;
rt_num t14232 = (rt_num)v_t.len;
bool t14233 = (t14230 <= t14232);
t14234 = t14233;
}
if (!(t14234)) rt_fail(3640, "name_at broke its promise (ensures)");
goto aft14235;
}
skip14235: ;
goto skip14244;
go14244: {
bool t14237 = v_out.f_ok;
bool t14238 = !(t14237);
bool t14243 = t14238;
if (!t14243) {
rt_num t14241 = v_out.f_next;
bool t14242 = (((rt_num)v_at) < t14241);
t14243 = t14242;
}
if (!(t14243)) rt_fail(3641, "name_at broke its promise (ensures)");
goto aft14244;
}
skip14244: ;
rpps_Step t14271;
{
rpps_Step t14270;
uint64_t t14248 = v_t.len;
bool t14249 = (v_at < t14248);
bool t14255 = t14249;
if (t14255) {
uint64_t at14252 = rt_index(v_t, v_at, 3644);
rpps_Token t14252 = ((const rpps_Token *)v_t.data)[at14252];
uint64_t t14253 = t14252.f_code;
bool t14254 = rpp_is_name(t14253);
t14255 = t14254;
}
if (t14255) {
rpps_Step t14263;
{
uint64_t t14260 = rt_add(v_at, UINT64_C(1), 3645);
rpps_Step t14262 = {.f_ok = true, .f_next = t14260, };
t14263 = t14262;
}
t14270 = t14263;
} else {
rpps_Step t14269;
{
rpps_Step t14268 = {.f_ok = false, .f_next = v_at, };
t14269 = t14268;
}
t14270 = t14269;
}
t14271 = t14270;
}
v_out = t14271;
goto go14235;
aft14235: ;
goto go14244;
aft14244: ;
return v_out;
}
rpps_Node rpp_node(rpps_Kind v_kind, rt_slice v_t, uint64_t v_at, uint64_t v_count) {
rpps_Node v_out;
(void)v_out;
rpps_Node t14315;
{
rpps_Node t14314;
uint64_t t14286 = v_t.len;
bool t14287 = (v_at < t14286);
if (t14287) {
rpps_Node t14303;
{
uint64_t at14292 = rt_index(v_t, v_at, 3656);
rpps_Token t14292 = ((const rpps_Token *)v_t.data)[at14292];
uint64_t t14293 = t14292.f_from;
uint64_t at14297 = rt_index(v_t, v_at, 3656);
rpps_Token t14297 = ((const rpps_Token *)v_t.data)[at14297];
uint64_t t14298 = t14297.f_to;
rpps_Node t14302 = {.f_kind = v_kind, .f_from = t14293, .f_to = t14298, .f_count = v_count, };
t14303 = t14302;
}
t14314 = t14303;
} else {
rpps_Node t14313;
{
rpps_Node t14312 = {.f_kind = v_kind, .f_from = UINT64_C(0), .f_to = UINT64_C(0), .f_count = v_count, };
t14313 = t14312;
}
t14314 = t14313;
}
t14315 = t14314;
}
v_out = t14315;
return v_out;
}
rpps_Step rpp_type_at(rt_slice v_t, uint64_t v_at) {
rpps_Step v_out;
(void)v_out;
rt_num t14325 = (rt_num)v_t.len;
bool t14326 = (((rt_num)v_at) <= t14325);
if (!(t14326)) rt_fail(3664, "requires failed calling type_at");
goto skip14338;
go14338: {
rt_num t14330 = v_out.f_next;
bool t14331 = (((rt_num)v_at) <= t14330);
bool t14337 = t14331;
if (t14337) {
rt_num t14333 = v_out.f_next;
rt_num t14335 = (rt_num)v_t.len;
bool t14336 = (t14333 <= t14335);
t14337 = t14336;
}
if (!(t14337)) rt_fail(3665, "type_at broke its promise (ensures)");
goto aft14338;
}
skip14338: ;
goto skip14347;
go14347: {
bool t14340 = v_out.f_ok;
bool t14341 = !(t14340);
bool t14346 = t14341;
if (!t14346) {
rt_num t14344 = v_out.f_next;
bool t14345 = (((rt_num)v_at) < t14344);
t14346 = t14345;
}
if (!(t14346)) rt_fail(3666, "type_at broke its promise (ensures)");
goto aft14347;
}
skip14347: ;
rpps_Step t14441;
{
uint64_t v_i = v_at;
(void)v_i;
bool ran14380 = false;
rt_num was14380 = 0;
(void)ran14380;
(void)was14380;
int phase14380 = 0;
(void)phase14380;
for (;;) {
goto skip14360;
cond14380: {
uint64_t t14353 = rpp_peek(v_t, v_i);
bool t14355 = (t14353 == UINT64_C(91));
bool t14360 = t14355;
if (t14360) {
uint64_t t14358 = v_t.len;
bool t14359 = (v_i < t14358);
t14360 = t14359;
}
if (!(t14360)) break;
goto body14380;
}
skip14360: ;
goto skip14369;
go14369: {
bool t14363 = (((rt_num)v_at) <= ((rt_num)v_i));
bool t14368 = t14363;
if (t14368) {
rt_num t14366 = (rt_num)v_t.len;
bool t14367 = (((rt_num)v_i) <= t14366);
t14368 = t14367;
}
if (!(t14368)) rt_fail(3671, "loop invariant failed");
goto aft14369;
}
skip14369: ;
goto skip14374;
go14374: {
rt_num t14371 = (rt_num)v_t.len;
rt_num t14373 = rt_csub(t14371, ((rt_num)v_i), 3672);
rt_num now14374 = t14373;
if (phase14380 == 1 && !(was14380 >= 0 && now14374 < was14380)) rt_fail(3670, "loop measure did not decrease");
was14380 = now14374;
if (phase14380 == 1) goto one14380;
goto two14380;
}
skip14374: ;
goto go14369;
aft14369: ;
if (ran14380) { phase14380 = 1; goto go14374; } one14380: ;
goto cond14380;
body14380: ;
phase14380 = 2; goto go14374; two14380: ;
ran14380 = true;
{
uint64_t t14377 = rt_add(v_i, UINT64_C(1), 3674);
v_i = t14377;
}
}
rpps_Step t14383 = rpp_name_at(v_t, v_i);
rpps_Step v_name = t14383;
(void)v_name;
uint64_t t14386 = v_name.f_next;
uint64_t v_j = t14386;
(void)v_j;
uint64_t t14390 = rt_sub(v_i, v_at, 3678);
uint64_t v_open = t14390;
(void)v_open;
bool ran14430 = false;
rt_num was14430 = 0;
(void)ran14430;
(void)was14430;
int phase14430 = 0;
(void)phase14430;
for (;;) {
goto skip14405;
cond14430: {
bool t14394 = (v_open > UINT64_C(0));
bool t14400 = t14394;
if (t14400) {
uint64_t t14397 = rpp_peek(v_t, v_j);
bool t14399 = (t14397 == UINT64_C(93));
t14400 = t14399;
}
bool t14405 = t14400;
if (t14405) {
uint64_t t14403 = v_t.len;
bool t14404 = (v_j < t14403);
t14405 = t14404;
}
if (!(t14405)) break;
goto body14430;
}
skip14405: ;
goto skip14415;
go14415: {
rt_num t14407 = v_name.f_next;
bool t14409 = (t14407 <= ((rt_num)v_j));
bool t14414 = t14409;
if (t14414) {
rt_num t14412 = (rt_num)v_t.len;
bool t14413 = (((rt_num)v_j) <= t14412);
t14414 = t14413;
}
if (!(t14414)) rt_fail(3680, "loop invariant failed");
goto aft14415;
}
skip14415: ;
goto skip14420;
go14420: {
rt_num t14417 = (rt_num)v_t.len;
rt_num t14419 = rt_csub(t14417, ((rt_num)v_j), 3681);
rt_num now14420 = t14419;
if (phase14430 == 1 && !(was14430 >= 0 && now14420 < was14430)) rt_fail(3679, "loop measure did not decrease");
was14430 = now14420;
if (phase14430 == 1) goto one14430;
goto two14430;
}
skip14420: ;
goto go14415;
aft14415: ;
if (ran14430) { phase14430 = 1; goto go14420; } one14430: ;
goto cond14430;
body14430: ;
phase14430 = 2; goto go14420; two14430: ;
ran14430 = true;
{
uint64_t t14423 = rt_add(v_j, UINT64_C(1), 3683);
v_j = t14423;
uint64_t t14427 = rt_sub(v_open, UINT64_C(1), 3684);
v_open = t14427;
}
}
bool t14432 = v_name.f_ok;
bool t14436 = t14432;
if (t14436) {
bool t14435 = (v_open == UINT64_C(0));
t14436 = t14435;
}
rpps_Step t14440 = {.f_ok = t14436, .f_next = v_j, };
t14441 = t14440;
}
v_out = t14441;
goto go14338;
aft14338: ;
goto go14347;
aft14347: ;
return v_out;
}
rpps_Node rpp_type_node(rt_slice v_t, uint64_t v_at, uint64_t v_end) {
rpps_Node v_out;
(void)v_out;
rpps_Node t14496;
{
rpps_Node t14495;
uint64_t t14454 = v_t.len;
bool t14455 = (v_at < t14454);
bool t14459 = t14455;
if (t14459) {
bool t14458 = (UINT64_C(0) < v_end);
t14459 = t14458;
}
bool t14464 = t14459;
if (t14464) {
uint64_t t14462 = v_t.len;
bool t14463 = (v_end <= t14462);
t14464 = t14463;
}
if (t14464) {
rpps_Node t14483;
{
rpps_Kind t14466 = {.tag = rppv_Kind__Type};
uint64_t at14470 = rt_index(v_t, v_at, 3693);
rpps_Token t14470 = ((const rpps_Token *)v_t.data)[at14470];
uint64_t t14471 = t14470.f_from;
uint64_t t14476 = rt_sub(v_end, UINT64_C(1), 3693);
uint64_t at14477 = rt_index(v_t, t14476, 3693);
rpps_Token t14477 = ((const rpps_Token *)v_t.data)[at14477];
uint64_t t14478 = t14477.f_to;
rpps_Node t14482 = {.f_kind = t14466, .f_from = t14471, .f_to = t14478, .f_count = UINT64_C(0), };
t14483 = t14482;
}
t14495 = t14483;
} else {
rpps_Node t14494;
{
rpps_Kind t14485 = {.tag = rppv_Kind__Type};
rpps_Node t14493 = {.f_kind = t14485, .f_from = UINT64_C(0), .f_to = UINT64_C(0), .f_count = UINT64_C(0), };
t14494 = t14493;
}
t14495 = t14494;
}
t14496 = t14495;
}
v_out = t14496;
return v_out;
}
rpps_Parsed rpp_fail(uint64_t v_at, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
goto skip14512;
go14512: {
bool t14505 = v_out.f_ok;
bool t14506 = !(t14505);
bool t14511 = t14506;
if (t14511) {
rt_num t14508 = v_out.f_next;
bool t14510 = (t14508 == ((rt_num)v_at));
t14511 = t14510;
}
if (!(t14511)) rt_fail(3700, "fail broke its promise (ensures)");
goto aft14512;
}
skip14512: ;
rpps_Parsed t14523;
{
rpps_Parsed t14522 = {.f_ok = false, .f_next = v_at, .f_nodes = v_nodes, .f_unit = false, };
t14523 = t14522;
}
v_out = t14523;
goto go14512;
aft14512: ;
return v_out;
}
rpps_Parsed rpp_leaf(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t14537 = (rt_num)v_t.len;
bool t14538 = (((rt_num)v_at) < t14537);
if (!(t14538)) rt_fail(3707, "requires failed calling leaf");
goto skip14549;
go14549: {
bool t14541 = v_out.f_ok;
bool t14548 = t14541;
if (t14548) {
rt_num t14543 = v_out.f_next;
rt_num t14546 = rt_cadd(((rt_num)v_at), ((rt_num)UINT64_C(1)), 3708);
bool t14547 = (t14543 == t14546);
t14548 = t14547;
}
if (!(t14548)) rt_fail(3708, "leaf broke its promise (ensures)");
goto aft14549;
}
skip14549: ;
rpps_Parsed t14569;
{
uint64_t t14556 = rt_add(v_at, UINT64_C(1), 3711);
rpps_Node t14563 = rpp_node(v_kind, v_t, v_at, UINT64_C(0));
rpps_Node item14564 = t14563;
rt_slice t14564 = rt_push(v_nodes, &item14564, sizeof item14564);
rpps_Parsed t14568 = {.f_ok = true, .f_next = t14556, .f_nodes = t14564, .f_unit = false, };
t14569 = t14568;
}
v_out = t14569;
goto go14549;
aft14549: ;
return v_out;
}
uint64_t rpp_level(uint64_t v_code) {
uint64_t v_out;
(void)v_out;
goto skip14586;
go14586: {
bool t14577 = (((rt_num)v_out) <= ((rt_num)UINT64_C(5)));
bool t14585 = t14577;
if (t14585) {
bool t14580 = (((rt_num)v_out) == ((rt_num)UINT64_C(0)));
bool t14584 = t14580;
if (!t14584) {
bool t14583 = (((rt_num)v_code) > ((rt_num)UINT64_C(0)));
t14584 = t14583;
}
t14585 = t14584;
}
if (!(t14585)) rt_fail(3716, "level broke its promise (ensures)");
goto aft14586;
}
skip14586: ;
uint64_t t14656;
{
uint64_t t14655;
bool t14590 = (v_code == UINT64_C(408));
if (t14590) {
uint64_t t14592;
{
t14592 = UINT64_C(1);
}
t14655 = t14592;
} else {
uint64_t t14654;
{
uint64_t t14653;
bool t14595 = (v_code == UINT64_C(407));
if (t14595) {
uint64_t t14597;
{
t14597 = UINT64_C(2);
}
t14653 = t14597;
} else {
uint64_t t14652;
{
uint64_t t14651;
bool t14600 = (v_code == UINT64_C(403));
bool t14604 = t14600;
if (!t14604) {
bool t14603 = (v_code == UINT64_C(404));
t14604 = t14603;
}
bool t14608 = t14604;
if (!t14608) {
bool t14607 = (v_code == UINT64_C(60));
t14608 = t14607;
}
bool t14612 = t14608;
if (!t14612) {
bool t14611 = (v_code == UINT64_C(405));
t14612 = t14611;
}
bool t14616 = t14612;
if (!t14616) {
bool t14615 = (v_code == UINT64_C(62));
t14616 = t14615;
}
bool t14620 = t14616;
if (!t14620) {
bool t14619 = (v_code == UINT64_C(406));
t14620 = t14619;
}
if (t14620) {
uint64_t t14622;
{
t14622 = UINT64_C(3);
}
t14651 = t14622;
} else {
uint64_t t14650;
{
uint64_t t14649;
bool t14625 = (v_code == UINT64_C(43));
bool t14629 = t14625;
if (!t14629) {
bool t14628 = (v_code == UINT64_C(45));
t14629 = t14628;
}
if (t14629) {
uint64_t t14631;
{
t14631 = UINT64_C(4);
}
t14649 = t14631;
} else {
uint64_t t14648;
{
uint64_t t14647;
bool t14634 = (v_code == UINT64_C(42));
bool t14638 = t14634;
if (!t14638) {
bool t14637 = (v_code == UINT64_C(47));
t14638 = t14637;
}
bool t14642 = t14638;
if (!t14642) {
bool t14641 = (v_code == UINT64_C(37));
t14642 = t14641;
}
if (t14642) {
uint64_t t14644;
{
t14644 = UINT64_C(5);
}
t14647 = t14644;
} else {
uint64_t t14646;
{
t14646 = UINT64_C(0);
}
t14647 = t14646;
}
t14648 = t14647;
}
t14649 = t14648;
}
t14650 = t14649;
}
t14651 = t14650;
}
t14652 = t14651;
}
t14653 = t14652;
}
t14654 = t14653;
}
t14655 = t14654;
}
t14656 = t14655;
}
v_out = t14656;
goto go14586;
aft14586: ;
return v_out;
}
rpps_Parsed rpp_binary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_min, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t14672 = (rt_num)v_t.len;
bool t14673 = (((rt_num)v_at) <= t14672);
bool t14677 = t14673;
if (t14677) {
bool t14676 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t14677 = t14676;
}
bool t14681 = t14677;
if (t14681) {
bool t14680 = (((rt_num)UINT64_C(1)) <= ((rt_num)v_min));
t14681 = t14680;
}
bool t14685 = t14681;
if (t14685) {
bool t14684 = (((rt_num)v_min) <= ((rt_num)UINT64_C(6)));
t14685 = t14684;
}
if (!(t14685)) rt_fail(3734, "requires failed calling binary");
goto skip14697;
go14697: {
rt_num t14689 = v_out.f_next;
bool t14690 = (((rt_num)v_at) <= t14689);
bool t14696 = t14690;
if (t14696) {
rt_num t14692 = v_out.f_next;
rt_num t14694 = (rt_num)v_t.len;
bool t14695 = (t14692 <= t14694);
t14696 = t14695;
}
if (!(t14696)) rt_fail(3735, "binary broke its promise (ensures)");
goto aft14697;
}
skip14697: ;
goto skip14706;
go14706: {
bool t14699 = v_out.f_ok;
bool t14700 = !(t14699);
bool t14705 = t14700;
if (!t14705) {
rt_num t14703 = v_out.f_next;
bool t14704 = (((rt_num)v_at) < t14703);
t14705 = t14704;
}
if (!(t14705)) rt_fail(3736, "binary broke its promise (ensures)");
goto aft14706;
}
skip14706: ;
if (0) {
rt_num t14712 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3738);
rt_num t14713 = rt_cmul(((rt_num)UINT64_C(100)), t14712, 3738);
rt_num t14717 = rt_csub(((rt_num)UINT64_C(10)), ((rt_num)v_min), 3738);
rt_num t14718 = rt_cmul(((rt_num)UINT64_C(2)), t14717, 3738);
rt_num t14719 = rt_cadd(t14713, t14718, 3738);
rt_num t14721 = rt_cadd(t14719, ((rt_num)UINT64_C(1)), 3738);
}
rpps_Parsed t14734;
{
rpps_Parsed t14727 = rpp_unary(v_t, v_at, v_depth, v_nodes);
rpps_Parsed v_first = t14727;
(void)v_first;
rpps_Parsed t14733 = rpp_operators(v_t, v_first, v_depth, v_min);
t14734 = t14733;
}
v_out = t14734;
goto go14697;
aft14697: ;
goto go14706;
aft14706: ;
return v_out;
}
rpps_Parsed rpp_operators(rt_slice v_t, rpps_Parsed v_first, uint64_t v_depth, uint64_t v_min) {
rpps_Parsed v_out;
(void)v_out;
rt_num t14747 = v_first.f_next;
rt_num t14749 = (rt_num)v_t.len;
bool t14750 = (t14747 <= t14749);
bool t14754 = t14750;
if (t14754) {
bool t14753 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t14754 = t14753;
}
bool t14758 = t14754;
if (t14758) {
bool t14757 = (((rt_num)UINT64_C(1)) <= ((rt_num)v_min));
t14758 = t14757;
}
bool t14762 = t14758;
if (t14762) {
bool t14761 = (((rt_num)v_min) <= ((rt_num)UINT64_C(6)));
t14762 = t14761;
}
if (!(t14762)) rt_fail(3746, "requires failed calling operators");
goto skip14775;
go14775: {
rt_num t14765 = v_first.f_next;
rt_num t14767 = v_out.f_next;
bool t14768 = (t14765 <= t14767);
bool t14774 = t14768;
if (t14774) {
rt_num t14770 = v_out.f_next;
rt_num t14772 = (rt_num)v_t.len;
bool t14773 = (t14770 <= t14772);
t14774 = t14773;
}
if (!(t14774)) rt_fail(3747, "operators broke its promise (ensures)");
goto aft14775;
}
skip14775: ;
goto skip14782;
go14782: {
bool t14777 = v_out.f_ok;
bool t14778 = !(t14777);
bool t14781 = t14778;
if (!t14781) {
bool t14780 = v_first.f_ok;
t14781 = t14780;
}
if (!(t14781)) rt_fail(3748, "operators broke its promise (ensures)");
goto aft14782;
}
skip14782: ;
if (0) {
rt_num t14788 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3750);
rt_num t14789 = rt_cmul(((rt_num)UINT64_C(100)), t14788, 3750);
rt_num t14793 = rt_csub(((rt_num)UINT64_C(10)), ((rt_num)v_min), 3750);
rt_num t14794 = rt_cmul(((rt_num)UINT64_C(2)), t14793, 3750);
rt_num t14795 = rt_cadd(t14789, t14794, 3750);
}
rpps_Parsed t14908;
{
bool t14798 = v_first.f_ok;
bool v_ok = t14798;
(void)v_ok;
uint64_t t14801 = v_first.f_next;
uint64_t v_i = t14801;
(void)v_i;
rt_slice t14804 = v_first.f_nodes;
rt_slice v_nodes = t14804;
(void)v_nodes;
bool v_compared = false;
(void)v_compared;
uint64_t t14810 = rpp_peek(v_t, v_i);
uint64_t t14811 = rpp_level(t14810);
uint64_t v_rank = t14811;
(void)v_rank;
bool ran14898 = false;
rt_num was14898 = 0;
(void)ran14898;
(void)was14898;
int phase14898 = 0;
(void)phase14898;
for (;;) {
goto skip14829;
cond14898: {
bool t14817 = v_ok;
if (t14817) {
bool t14816 = (v_rank >= v_min);
t14817 = t14816;
}
bool t14824 = t14817;
if (t14824) {
bool t14822 = v_compared;
if (t14822) {
bool t14821 = (v_rank == UINT64_C(3));
t14822 = t14821;
}
bool t14823 = !(t14822);
t14824 = t14823;
}
bool t14829 = t14824;
if (t14829) {
uint64_t t14827 = v_t.len;
bool t14828 = (v_i < t14827);
t14829 = t14828;
}
if (!(t14829)) break;
goto body14898;
}
skip14829: ;
goto skip14839;
go14839: {
rt_num t14831 = v_first.f_next;
bool t14833 = (t14831 <= ((rt_num)v_i));
bool t14838 = t14833;
if (t14838) {
rt_num t14836 = (rt_num)v_t.len;
bool t14837 = (((rt_num)v_i) <= t14836);
t14838 = t14837;
}
if (!(t14838)) rt_fail(3758, "loop invariant failed");
goto aft14839;
}
skip14839: ;
goto skip14849;
go14849: {
bool t14842 = (((rt_num)v_rank) <= ((rt_num)UINT64_C(5)));
bool t14848 = t14842;
if (t14848) {
bool t14844 = !(v_ok);
bool t14847 = t14844;
if (!t14847) {
bool t14846 = v_first.f_ok;
t14847 = t14846;
}
t14848 = t14847;
}
if (!(t14848)) rt_fail(3759, "loop invariant failed");
goto aft14849;
}
skip14849: ;
goto skip14854;
go14854: {
rt_num t14851 = (rt_num)v_t.len;
rt_num t14853 = rt_csub(t14851, ((rt_num)v_i), 3760);
rt_num now14854 = t14853;
if (phase14898 == 1 && !(was14898 >= 0 && now14854 < was14898)) rt_fail(3757, "loop measure did not decrease");
was14898 = now14854;
if (phase14898 == 1) goto one14898;
goto two14898;
}
skip14854: ;
goto go14839;
aft14839: ;
goto go14849;
aft14849: ;
if (ran14898) { phase14898 = 1; goto go14854; } one14898: ;
goto cond14898;
body14898: ;
phase14898 = 2; goto go14854; two14898: ;
ran14898 = true;
{
uint64_t t14858 = rt_add(v_i, UINT64_C(1), 3762);
uint64_t t14862 = rt_add(v_rank, UINT64_C(1), 3762);
rpps_Parsed t14864 = rpp_binary(v_t, t14858, v_depth, t14862, v_nodes);
rpps_Parsed v_right = t14864;
(void)v_right;
rt_slice t14867 = v_right.f_nodes;
v_nodes = t14867;
bool t14870 = v_right.f_ok;
if (t14870) {
{
rpps_Kind t14873 = {.tag = rppv_Kind__Binary};
rpps_Node t14877 = rpp_node(t14873, v_t, v_i, UINT64_C(2));
rpps_Node item14878 = t14877;
rt_slice t14878 = rt_push(v_nodes, &item14878, sizeof item14878);
v_nodes = t14878;
}
} else {
{
v_ok = false;
}
}
bool t14887 = (v_rank == UINT64_C(3));
v_compared = t14887;
uint64_t t14890 = v_right.f_next;
v_i = t14890;
uint64_t t14894 = rpp_peek(v_t, v_i);
uint64_t t14895 = rpp_level(t14894);
v_rank = t14895;
}
}
rpps_Parsed t14907 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_nodes, .f_unit = false, };
t14908 = t14907;
}
v_out = t14908;
goto go14775;
aft14775: ;
goto go14782;
aft14782: ;
return v_out;
}
rpps_Parsed rpp_unary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t14922 = (rt_num)v_t.len;
bool t14923 = (((rt_num)v_at) <= t14922);
bool t14927 = t14923;
if (t14927) {
bool t14926 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t14927 = t14926;
}
if (!(t14927)) rt_fail(3777, "requires failed calling unary");
goto skip14939;
go14939: {
rt_num t14931 = v_out.f_next;
bool t14932 = (((rt_num)v_at) <= t14931);
bool t14938 = t14932;
if (t14938) {
rt_num t14934 = v_out.f_next;
rt_num t14936 = (rt_num)v_t.len;
bool t14937 = (t14934 <= t14936);
t14938 = t14937;
}
if (!(t14938)) rt_fail(3778, "unary broke its promise (ensures)");
goto aft14939;
}
skip14939: ;
goto skip14948;
go14948: {
bool t14941 = v_out.f_ok;
bool t14942 = !(t14941);
bool t14947 = t14942;
if (!t14947) {
rt_num t14945 = v_out.f_next;
bool t14946 = (((rt_num)v_at) < t14945);
t14947 = t14946;
}
if (!(t14947)) rt_fail(3779, "unary broke its promise (ensures)");
goto aft14948;
}
skip14948: ;
if (0) {
rt_num t14954 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3781);
rt_num t14955 = rt_cmul(((rt_num)UINT64_C(100)), t14954, 3781);
rt_num t14957 = rt_cadd(t14955, ((rt_num)UINT64_C(5)), 3781);
}
rpps_Parsed t15011;
{
rpps_Parsed t15010;
uint64_t t14961 = rpp_peek(v_t, v_at);
bool t14963 = (t14961 == UINT64_C(33));
bool t14967 = t14963;
if (t14967) {
bool t14966 = (v_depth < UINT64_C(200));
t14967 = t14966;
}
if (t14967) {
rpps_Parsed t14997;
{
uint64_t t14971 = rt_add(v_at, UINT64_C(1), 3784);
uint64_t t14974 = rt_add(v_depth, UINT64_C(1), 3784);
rpps_Parsed t14976 = rpp_unary(v_t, t14971, t14974, v_nodes);
rpps_Parsed v_inner = t14976;
(void)v_inner;
bool t14979 = v_inner.f_ok;
uint64_t t14982 = v_inner.f_next;
rt_slice t14985 = v_inner.f_nodes;
rpps_Kind t14987 = {.tag = rppv_Kind__Not};
rpps_Node t14991 = rpp_node(t14987, v_t, v_at, UINT64_C(1));
rpps_Node item14992 = t14991;
rt_slice t14992 = rt_push(t14985, &item14992, sizeof item14992);
rpps_Parsed t14996 = {.f_ok = t14979, .f_next = t14982, .f_nodes = t14992, .f_unit = false, };
t14997 = t14996;
}
t15010 = t14997;
} else {
rpps_Parsed t15009;
{
rpps_Parsed t15003 = rpp_primary(v_t, v_at, v_depth, false, v_nodes);
rpps_Parsed v_first = t15003;
(void)v_first;
rpps_Parsed t15008 = rpp_postfix(v_t, v_first, v_depth);
t15009 = t15008;
}
t15010 = t15009;
}
t15011 = t15010;
}
v_out = t15011;
goto go14939;
aft14939: ;
goto go14948;
aft14948: ;
return v_out;
}
rpps_Parsed rpp_postfix(rt_slice v_t, rpps_Parsed v_first, uint64_t v_depth) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15022 = v_first.f_next;
rt_num t15024 = (rt_num)v_t.len;
bool t15025 = (t15022 <= t15024);
bool t15029 = t15025;
if (t15029) {
bool t15028 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t15029 = t15028;
}
if (!(t15029)) rt_fail(3799, "requires failed calling postfix");
goto skip15042;
go15042: {
rt_num t15032 = v_first.f_next;
rt_num t15034 = v_out.f_next;
bool t15035 = (t15032 <= t15034);
bool t15041 = t15035;
if (t15041) {
rt_num t15037 = v_out.f_next;
rt_num t15039 = (rt_num)v_t.len;
bool t15040 = (t15037 <= t15039);
t15041 = t15040;
}
if (!(t15041)) rt_fail(3800, "postfix broke its promise (ensures)");
goto aft15042;
}
skip15042: ;
goto skip15049;
go15049: {
bool t15044 = v_out.f_ok;
bool t15045 = !(t15044);
bool t15048 = t15045;
if (!t15048) {
bool t15047 = v_first.f_ok;
t15048 = t15047;
}
if (!(t15048)) rt_fail(3801, "postfix broke its promise (ensures)");
goto aft15049;
}
skip15049: ;
if (0) {
rt_num t15055 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3803);
rt_num t15056 = rt_cmul(((rt_num)UINT64_C(100)), t15055, 3803);
rt_num t15058 = rt_cadd(t15056, ((rt_num)UINT64_C(4)), 3803);
}
rpps_Parsed t15214;
{
bool t15061 = v_first.f_ok;
bool v_ok = t15061;
(void)v_ok;
uint64_t t15064 = v_first.f_next;
uint64_t v_i = t15064;
(void)v_i;
rt_slice t15067 = v_first.f_nodes;
rt_slice v_nodes = t15067;
(void)v_nodes;
bool v_more = true;
(void)v_more;
bool ran15204 = false;
rt_num was15204 = 0;
(void)ran15204;
(void)was15204;
int phase15204 = 0;
(void)phase15204;
for (;;) {
goto skip15073;
cond15204: {
bool t15073 = v_ok;
if (t15073) {
t15073 = v_more;
}
if (!(t15073)) break;
goto body15204;
}
skip15073: ;
goto skip15083;
go15083: {
rt_num t15075 = v_first.f_next;
bool t15077 = (t15075 <= ((rt_num)v_i));
bool t15082 = t15077;
if (t15082) {
rt_num t15080 = (rt_num)v_t.len;
bool t15081 = (((rt_num)v_i) <= t15080);
t15082 = t15081;
}
if (!(t15082)) rt_fail(3810, "loop invariant failed");
goto aft15083;
}
skip15083: ;
goto skip15089;
go15089: {
bool t15085 = !(v_ok);
bool t15088 = t15085;
if (!t15088) {
bool t15087 = v_first.f_ok;
t15088 = t15087;
}
if (!(t15088)) rt_fail(3811, "loop invariant failed");
goto aft15089;
}
skip15089: ;
goto skip15103;
go15103: {
rt_num t15091 = (rt_num)v_t.len;
rt_num t15093 = rt_csub(t15091, ((rt_num)v_i), 3812);
rt_num t15101;
bool t15096 = v_ok;
if (t15096) {
t15096 = v_more;
}
if (t15096) {
rt_num t15098;
{
t15098 = ((rt_num)UINT64_C(1));
}
t15101 = t15098;
} else {
rt_num t15100;
{
t15100 = ((rt_num)UINT64_C(0));
}
t15101 = t15100;
}
rt_num t15102 = rt_cadd(t15093, t15101, 3812);
rt_num now15103 = t15102;
if (phase15204 == 1 && !(was15204 >= 0 && now15103 < was15204)) rt_fail(3809, "loop measure did not decrease");
was15204 = now15103;
if (phase15204 == 1) goto one15204;
goto two15204;
}
skip15103: ;
goto go15083;
aft15083: ;
goto go15089;
aft15089: ;
if (ran15204) { phase15204 = 1; goto go15103; } one15204: ;
goto cond15204;
body15204: ;
phase15204 = 2; goto go15103; two15204: ;
ran15204 = true;
{
uint64_t t15106 = rpp_peek(v_t, v_i);
uint64_t v_code = t15106;
(void)v_code;
bool t15110 = (v_code == UINT64_C(91));
bool t15114 = t15110;
if (t15114) {
bool t15113 = (v_depth < UINT64_C(200));
t15114 = t15113;
}
if (t15114) {
{
uint64_t t15118 = rt_add(v_i, UINT64_C(1), 3816);
uint64_t t15121 = rt_add(v_depth, UINT64_C(1), 3816);
rpps_Parsed t15124 = rpp_binary(v_t, t15118, t15121, UINT64_C(1), v_nodes);
rpps_Parsed v_index = t15124;
(void)v_index;
uint64_t t15128 = v_index.f_next;
rpps_Step t15130 = rpp_expect(v_t, t15128, UINT64_C(93));
rpps_Step v_close = t15130;
(void)v_close;
rt_slice t15133 = v_index.f_nodes;
v_nodes = t15133;
bool t15136 = v_index.f_ok;
bool t15139 = t15136;
if (t15139) {
bool t15138 = v_close.f_ok;
t15139 = t15138;
}
if (t15139) {
{
rpps_Kind t15142 = {.tag = rppv_Kind__Index};
rpps_Node t15146 = rpp_node(t15142, v_t, v_i, UINT64_C(2));
rpps_Node item15147 = t15146;
rt_slice t15147 = rt_push(v_nodes, &item15147, sizeof item15147);
v_nodes = t15147;
uint64_t t15150 = v_close.f_next;
v_i = t15150;
}
} else {
{
v_ok = false;
}
}
}
} else {
{
bool t15160 = (v_code == UINT64_C(46));
if (t15160) {
{
uint64_t t15164 = rt_add(v_i, UINT64_C(1), 3826);
rpps_Step t15165 = rpp_name_at(v_t, t15164);
rpps_Step v_field = t15165;
(void)v_field;
bool t15168 = v_field.f_ok;
if (t15168) {
{
rpps_Kind t15171 = {.tag = rppv_Kind__Field};
uint64_t t15175 = rt_add(v_i, UINT64_C(1), 3828);
rpps_Node t15177 = rpp_node(t15171, v_t, t15175, UINT64_C(1));
rpps_Node item15178 = t15177;
rt_slice t15178 = rt_push(v_nodes, &item15178, sizeof item15178);
v_nodes = t15178;
uint64_t t15181 = v_field.f_next;
v_i = t15181;
}
} else {
{
v_ok = false;
}
}
}
} else {
{
bool t15191 = (v_code == UINT64_C(91));
if (t15191) {
{
v_ok = false;
}
} else {
{
v_more = false;
}
}
}
}
}
}
}
}
rpps_Parsed t15213 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_nodes, .f_unit = false, };
t15214 = t15213;
}
v_out = t15214;
goto go15042;
aft15042: ;
goto go15049;
aft15049: ;
return v_out;
}
rpps_Parsed rpp_primary(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15230 = (rt_num)v_t.len;
bool t15231 = (((rt_num)v_at) <= t15230);
bool t15235 = t15231;
if (t15235) {
bool t15234 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t15235 = t15234;
}
if (!(t15235)) rt_fail(3844, "requires failed calling primary");
goto skip15247;
go15247: {
rt_num t15239 = v_out.f_next;
bool t15240 = (((rt_num)v_at) <= t15239);
bool t15246 = t15240;
if (t15246) {
rt_num t15242 = v_out.f_next;
rt_num t15244 = (rt_num)v_t.len;
bool t15245 = (t15242 <= t15244);
t15246 = t15245;
}
if (!(t15246)) rt_fail(3845, "primary broke its promise (ensures)");
goto aft15247;
}
skip15247: ;
goto skip15256;
go15256: {
bool t15249 = v_out.f_ok;
bool t15250 = !(t15249);
bool t15255 = t15250;
if (!t15255) {
rt_num t15253 = v_out.f_next;
bool t15254 = (((rt_num)v_at) < t15253);
t15255 = t15254;
}
if (!(t15255)) rt_fail(3846, "primary broke its promise (ensures)");
goto aft15256;
}
skip15256: ;
if (0) {
rt_num t15262 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3848);
rt_num t15263 = rt_cmul(((rt_num)UINT64_C(100)), t15262, 3848);
rt_num t15265 = rt_cadd(t15263, ((rt_num)UINT64_C(3)), 3848);
}
rpps_Parsed t15399;
{
uint64_t t15269 = rpp_peek(v_t, v_at);
uint64_t v_code = t15269;
(void)v_code;
rpps_Parsed t15398;
bool t15273 = (v_code == UINT64_C(2));
bool t15278 = t15273;
if (t15278) {
uint64_t t15276 = v_t.len;
bool t15277 = (v_at < t15276);
t15278 = t15277;
}
if (t15278) {
rpps_Parsed t15285;
{
rpps_Kind t15282 = {.tag = rppv_Kind__Int};
rpps_Parsed t15284 = rpp_leaf(v_t, v_at, t15282, v_nodes);
t15285 = t15284;
}
t15398 = t15285;
} else {
rpps_Parsed t15397;
{
rpps_Parsed t15396;
bool t15288 = (v_code == UINT64_C(3));
bool t15293 = t15288;
if (t15293) {
uint64_t t15291 = v_t.len;
bool t15292 = (v_at < t15291);
t15293 = t15292;
}
if (t15293) {
rpps_Parsed t15300;
{
rpps_Kind t15297 = {.tag = rppv_Kind__Text};
rpps_Parsed t15299 = rpp_leaf(v_t, v_at, t15297, v_nodes);
t15300 = t15299;
}
t15396 = t15300;
} else {
rpps_Parsed t15395;
{
rpps_Parsed t15394;
bool t15303 = (v_code == UINT64_C(310));
bool t15307 = t15303;
if (!t15307) {
bool t15306 = (v_code == UINT64_C(311));
t15307 = t15306;
}
bool t15312 = t15307;
if (t15312) {
uint64_t t15310 = v_t.len;
bool t15311 = (v_at < t15310);
t15312 = t15311;
}
if (t15312) {
rpps_Parsed t15319;
{
rpps_Kind t15316 = {.tag = rppv_Kind__Bool};
rpps_Parsed t15318 = rpp_leaf(v_t, v_at, t15316, v_nodes);
t15319 = t15318;
}
t15394 = t15319;
} else {
rpps_Parsed t15393;
{
rpps_Parsed t15392;
bool t15322 = (v_depth == UINT64_C(200));
bool t15327 = t15322;
if (!t15327) {
uint64_t t15325 = v_t.len;
bool t15326 = (v_at == t15325);
t15327 = t15326;
}
if (t15327) {
rpps_Parsed t15331;
{
rpps_Parsed t15330 = rpp_fail(v_at, v_nodes);
t15331 = t15330;
}
t15392 = t15331;
} else {
rpps_Parsed t15391;
{
rpps_Parsed t15390;
bool t15334 = (v_code == UINT64_C(40));
if (t15334) {
rpps_Parsed t15340;
{
rpps_Parsed t15339 = rpp_parens(v_t, v_at, v_depth, v_nodes);
t15340 = t15339;
}
t15390 = t15340;
} else {
rpps_Parsed t15389;
{
rpps_Parsed t15388;
bool t15343 = (v_code == UINT64_C(91));
if (t15343) {
rpps_Parsed t15349;
{
rpps_Parsed t15348 = rpp_list(v_t, v_at, v_depth, v_nodes);
t15349 = t15348;
}
t15388 = t15349;
} else {
rpps_Parsed t15387;
{
rpps_Parsed t15386;
bool t15352 = (v_code == UINT64_C(306));
if (t15352) {
rpps_Parsed t15359;
{
rpps_Parsed t15358 = rpp_conditional(v_t, v_at, v_depth, v_statement, v_nodes);
t15359 = t15358;
}
t15386 = t15359;
} else {
rpps_Parsed t15385;
{
rpps_Parsed t15384;
bool t15362 = (v_code == UINT64_C(309));
if (t15362) {
rpps_Parsed t15369;
{
rpps_Parsed t15368 = rpp_matching(v_t, v_at, v_depth, v_statement, v_nodes);
t15369 = t15368;
}
t15384 = t15369;
} else {
rpps_Parsed t15383;
{
rpps_Parsed t15382;
bool t15371 = rpp_is_name(v_code);
if (t15371) {
rpps_Parsed t15377;
{
rpps_Parsed t15376 = rpp_named(v_t, v_at, v_depth, v_nodes);
t15377 = t15376;
}
t15382 = t15377;
} else {
rpps_Parsed t15381;
{
rpps_Parsed t15380 = rpp_fail(v_at, v_nodes);
t15381 = t15380;
}
t15382 = t15381;
}
t15383 = t15382;
}
t15384 = t15383;
}
t15385 = t15384;
}
t15386 = t15385;
}
t15387 = t15386;
}
t15388 = t15387;
}
t15389 = t15388;
}
t15390 = t15389;
}
t15391 = t15390;
}
t15392 = t15391;
}
t15393 = t15392;
}
t15394 = t15393;
}
t15395 = t15394;
}
t15396 = t15395;
}
t15397 = t15396;
}
t15398 = t15397;
}
t15399 = t15398;
}
v_out = t15399;
goto go15247;
aft15247: ;
goto go15256;
aft15256: ;
return v_out;
}
rpps_Parsed rpp_parens(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15413 = (rt_num)v_t.len;
bool t15414 = (((rt_num)v_at) < t15413);
bool t15418 = t15414;
if (t15418) {
bool t15417 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t15418 = t15417;
}
if (!(t15418)) rt_fail(3864, "requires failed calling parens");
goto skip15430;
go15430: {
rt_num t15422 = v_out.f_next;
bool t15423 = (((rt_num)v_at) <= t15422);
bool t15429 = t15423;
if (t15429) {
rt_num t15425 = v_out.f_next;
rt_num t15427 = (rt_num)v_t.len;
bool t15428 = (t15425 <= t15427);
t15429 = t15428;
}
if (!(t15429)) rt_fail(3865, "parens broke its promise (ensures)");
goto aft15430;
}
skip15430: ;
goto skip15439;
go15439: {
bool t15432 = v_out.f_ok;
bool t15433 = !(t15432);
bool t15438 = t15433;
if (!t15438) {
rt_num t15436 = v_out.f_next;
bool t15437 = (((rt_num)v_at) < t15436);
t15438 = t15437;
}
if (!(t15438)) rt_fail(3866, "parens broke its promise (ensures)");
goto aft15439;
}
skip15439: ;
if (0) {
rt_num t15445 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3868);
rt_num t15446 = rt_cmul(((rt_num)UINT64_C(100)), t15445, 3868);
rt_num t15448 = rt_cadd(t15446, ((rt_num)UINT64_C(2)), 3868);
}
rpps_Parsed t15482;
{
uint64_t t15453 = rt_add(v_at, UINT64_C(1), 3870);
uint64_t t15456 = rt_add(v_depth, UINT64_C(1), 3870);
rpps_Parsed t15459 = rpp_binary(v_t, t15453, t15456, UINT64_C(1), v_nodes);
rpps_Parsed v_inner = t15459;
(void)v_inner;
uint64_t t15463 = v_inner.f_next;
rpps_Step t15465 = rpp_expect(v_t, t15463, UINT64_C(41));
rpps_Step v_close = t15465;
(void)v_close;
bool t15468 = v_inner.f_ok;
bool t15471 = t15468;
if (t15471) {
bool t15470 = v_close.f_ok;
t15471 = t15470;
}
uint64_t t15474 = v_close.f_next;
rt_slice t15477 = v_inner.f_nodes;
rpps_Parsed t15481 = {.f_ok = t15471, .f_next = t15474, .f_nodes = t15477, .f_unit = false, };
t15482 = t15481;
}
v_out = t15482;
goto go15430;
aft15430: ;
goto go15439;
aft15439: ;
return v_out;
}
rpps_Items rpp_sequence(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_end, rt_slice v_nodes) {
rpps_Items v_out;
(void)v_out;
rt_num t15498 = (rt_num)v_t.len;
bool t15499 = (((rt_num)v_at) <= t15498);
bool t15503 = t15499;
if (t15503) {
bool t15502 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t15503 = t15502;
}
if (!(t15503)) rt_fail(3877, "requires failed calling sequence");
goto skip15515;
go15515: {
rt_num t15507 = v_out.f_next;
bool t15508 = (((rt_num)v_at) <= t15507);
bool t15514 = t15508;
if (t15514) {
rt_num t15510 = v_out.f_next;
rt_num t15512 = (rt_num)v_t.len;
bool t15513 = (t15510 <= t15512);
t15514 = t15513;
}
if (!(t15514)) rt_fail(3878, "sequence broke its promise (ensures)");
goto aft15515;
}
skip15515: ;
goto skip15524;
go15524: {
bool t15517 = v_out.f_ok;
bool t15518 = !(t15517);
bool t15523 = t15518;
if (!t15523) {
rt_num t15521 = v_out.f_next;
bool t15522 = (((rt_num)v_at) < t15521);
t15523 = t15522;
}
if (!(t15523)) rt_fail(3879, "sequence broke its promise (ensures)");
goto aft15524;
}
skip15524: ;
goto skip15532;
go15532: {
rt_num t15526 = v_out.f_count;
rt_num t15528 = v_out.f_next;
rt_num t15530 = rt_csub(t15528, ((rt_num)v_at), 3880);
bool t15531 = (t15526 <= t15530);
if (!(t15531)) rt_fail(3880, "sequence broke its promise (ensures)");
goto aft15532;
}
skip15532: ;
if (0) {
rt_num t15538 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3882);
rt_num t15539 = rt_cmul(((rt_num)UINT64_C(100)), t15538, 3882);
rt_num t15541 = rt_cadd(t15539, ((rt_num)UINT64_C(1)), 3882);
}
rpps_Items t15682;
{
bool v_ok = true;
(void)v_ok;
bool v_more = true;
(void)v_more;
uint64_t v_i = v_at;
(void)v_i;
uint64_t v_count = UINT64_C(0);
(void)v_count;
rt_slice v_made = v_nodes;
(void)v_made;
bool ran15672 = false;
rt_num was15672 = 0;
(void)ran15672;
(void)was15672;
int phase15672 = 0;
(void)phase15672;
for (;;) {
goto skip15555;
cond15672: {
bool t15555 = v_ok;
if (t15555) {
t15555 = v_more;
}
if (!(t15555)) break;
goto body15672;
}
skip15555: ;
goto skip15570;
go15570: {
bool t15558 = (((rt_num)v_at) <= ((rt_num)v_i));
bool t15563 = t15558;
if (t15563) {
rt_num t15561 = (rt_num)v_t.len;
bool t15562 = (((rt_num)v_i) <= t15561);
t15563 = t15562;
}
bool t15569 = t15563;
if (t15569) {
rt_num t15567 = rt_csub(((rt_num)v_i), ((rt_num)v_at), 3890);
bool t15568 = (((rt_num)v_count) <= t15567);
t15569 = t15568;
}
if (!(t15569)) rt_fail(3890, "loop invariant failed");
goto aft15570;
}
skip15570: ;
goto skip15579;
go15579: {
bool t15572 = !(v_ok);
bool t15574 = t15572;
if (!t15574) {
t15574 = v_more;
}
bool t15578 = t15574;
if (!t15578) {
bool t15577 = (((rt_num)v_at) < ((rt_num)v_i));
t15578 = t15577;
}
if (!(t15578)) rt_fail(3891, "loop invariant failed");
goto aft15579;
}
skip15579: ;
goto skip15593;
go15593: {
rt_num t15581 = (rt_num)v_t.len;
rt_num t15583 = rt_csub(t15581, ((rt_num)v_i), 3892);
rt_num t15591;
bool t15586 = v_ok;
if (t15586) {
t15586 = v_more;
}
if (t15586) {
rt_num t15588;
{
t15588 = ((rt_num)UINT64_C(1));
}
t15591 = t15588;
} else {
rt_num t15590;
{
t15590 = ((rt_num)UINT64_C(0));
}
t15591 = t15590;
}
rt_num t15592 = rt_cadd(t15583, t15591, 3892);
rt_num now15593 = t15592;
if (phase15672 == 1 && !(was15672 >= 0 && now15593 < was15672)) rt_fail(3889, "loop measure did not decrease");
was15672 = now15593;
if (phase15672 == 1) goto one15672;
goto two15672;
}
skip15593: ;
goto go15570;
aft15570: ;
goto go15579;
aft15579: ;
if (ran15672) { phase15672 = 1; goto go15593; } one15672: ;
goto cond15672;
body15672: ;
phase15672 = 2; goto go15593; two15672: ;
ran15672 = true;
{
uint64_t t15596 = rpp_peek(v_t, v_i);
bool t15598 = (t15596 == v_end);
bool t15603 = t15598;
if (t15603) {
uint64_t t15601 = v_t.len;
bool t15602 = (v_i < t15601);
t15603 = t15602;
}
if (t15603) {
{
uint64_t t15606 = rt_add(v_i, UINT64_C(1), 3895);
v_i = t15606;
v_more = false;
}
} else {
{
uint64_t t15615 = rt_add(v_depth, UINT64_C(1), 3898);
rpps_Parsed t15618 = rpp_binary(v_t, v_i, t15615, UINT64_C(1), v_made);
rpps_Parsed v_item = t15618;
(void)v_item;
rt_slice t15621 = v_item.f_nodes;
v_made = t15621;
uint64_t t15625 = v_item.f_next;
rpps_Step t15627 = rpp_expect(v_t, t15625, UINT64_C(44));
rpps_Step v_comma = t15627;
(void)v_comma;
uint64_t t15631 = v_item.f_next;
rpps_Step t15633 = rpp_expect(v_t, t15631, v_end);
rpps_Step v_close = t15633;
(void)v_close;
bool t15636 = v_item.f_ok;
bool t15639 = t15636;
if (t15639) {
bool t15638 = v_comma.f_ok;
t15639 = t15638;
}
if (t15639) {
{
uint64_t t15641 = v_comma.f_next;
v_i = t15641;
uint64_t t15645 = rt_add(v_count, UINT64_C(1), 3904);
v_count = t15645;
}
} else {
{
bool t15649 = v_item.f_ok;
bool t15652 = t15649;
if (t15652) {
bool t15651 = v_close.f_ok;
t15652 = t15651;
}
if (t15652) {
{
uint64_t t15654 = v_close.f_next;
v_i = t15654;
uint64_t t15658 = rt_add(v_count, UINT64_C(1), 3907);
v_count = t15658;
v_more = false;
}
} else {
{
v_ok = false;
}
}
}
}
}
}
}
}
rpps_Items t15681 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_made, .f_count = v_count, };
t15682 = t15681;
}
v_out = t15682;
goto go15515;
aft15515: ;
goto go15524;
aft15524: ;
goto go15532;
aft15532: ;
return v_out;
}
rpps_Parsed rpp_list(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15696 = (rt_num)v_t.len;
bool t15697 = (((rt_num)v_at) < t15696);
bool t15701 = t15697;
if (t15701) {
bool t15700 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t15701 = t15700;
}
if (!(t15701)) rt_fail(3918, "requires failed calling list");
goto skip15713;
go15713: {
rt_num t15705 = v_out.f_next;
bool t15706 = (((rt_num)v_at) <= t15705);
bool t15712 = t15706;
if (t15712) {
rt_num t15708 = v_out.f_next;
rt_num t15710 = (rt_num)v_t.len;
bool t15711 = (t15708 <= t15710);
t15712 = t15711;
}
if (!(t15712)) rt_fail(3919, "list broke its promise (ensures)");
goto aft15713;
}
skip15713: ;
goto skip15722;
go15722: {
bool t15715 = v_out.f_ok;
bool t15716 = !(t15715);
bool t15721 = t15716;
if (!t15721) {
rt_num t15719 = v_out.f_next;
bool t15720 = (((rt_num)v_at) < t15719);
t15721 = t15720;
}
if (!(t15721)) rt_fail(3920, "list broke its promise (ensures)");
goto aft15722;
}
skip15722: ;
if (0) {
rt_num t15728 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3922);
rt_num t15729 = rt_cmul(((rt_num)UINT64_C(100)), t15728, 3922);
rt_num t15731 = rt_cadd(t15729, ((rt_num)UINT64_C(2)), 3922);
}
rpps_Parsed t15764;
{
uint64_t t15736 = rt_add(v_at, UINT64_C(1), 3924);
rpps_Items t15740 = rpp_sequence(v_t, t15736, v_depth, UINT64_C(93), v_nodes);
rpps_Items v_inside = t15740;
(void)v_inside;
rt_slice t15743 = v_inside.f_nodes;
rpps_Kind t15745 = {.tag = rppv_Kind__Array};
uint64_t t15749 = v_inside.f_count;
rpps_Node t15750 = rpp_node(t15745, v_t, v_at, t15749);
rpps_Node item15751 = t15750;
rt_slice t15751 = rt_push(t15743, &item15751, sizeof item15751);
rt_slice v_made = t15751;
(void)v_made;
bool t15754 = v_inside.f_ok;
uint64_t t15757 = v_inside.f_next;
rpps_Parsed t15763 = {.f_ok = t15754, .f_next = t15757, .f_nodes = v_made, .f_unit = false, };
t15764 = t15763;
}
v_out = t15764;
goto go15713;
aft15713: ;
goto go15722;
aft15722: ;
return v_out;
}
rpps_Parsed rpp_named(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15778 = (rt_num)v_t.len;
bool t15779 = (((rt_num)v_at) < t15778);
bool t15783 = t15779;
if (t15783) {
bool t15782 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t15783 = t15782;
}
if (!(t15783)) rt_fail(3931, "requires failed calling named");
goto skip15795;
go15795: {
rt_num t15787 = v_out.f_next;
bool t15788 = (((rt_num)v_at) <= t15787);
bool t15794 = t15788;
if (t15794) {
rt_num t15790 = v_out.f_next;
rt_num t15792 = (rt_num)v_t.len;
bool t15793 = (t15790 <= t15792);
t15794 = t15793;
}
if (!(t15794)) rt_fail(3932, "named broke its promise (ensures)");
goto aft15795;
}
skip15795: ;
goto skip15804;
go15804: {
bool t15797 = v_out.f_ok;
bool t15798 = !(t15797);
bool t15803 = t15798;
if (!t15803) {
rt_num t15801 = v_out.f_next;
bool t15802 = (((rt_num)v_at) < t15801);
t15803 = t15802;
}
if (!(t15803)) rt_fail(3933, "named broke its promise (ensures)");
goto aft15804;
}
skip15804: ;
if (0) {
rt_num t15810 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3935);
rt_num t15811 = rt_cmul(((rt_num)UINT64_C(100)), t15810, 3935);
rt_num t15813 = rt_cadd(t15811, ((rt_num)UINT64_C(2)), 3935);
}
rpps_Parsed t15913;
{
uint64_t t15818 = rt_add(v_at, UINT64_C(1), 3937);
uint64_t t15819 = rpp_peek(v_t, t15818);
uint64_t v_after = t15819;
(void)v_after;
rpps_Parsed t15912;
bool t15823 = (v_after == UINT64_C(400));
bool t15830 = t15823;
if (t15830) {
uint64_t t15826 = rt_add(v_at, UINT64_C(1), 3938);
uint64_t t15828 = v_t.len;
bool t15829 = (t15826 < t15828);
t15830 = t15829;
}
if (t15830) {
rpps_Parsed t15836;
{
rpps_Parsed t15835 = rpp_variant(v_t, v_at, v_depth, v_nodes);
t15836 = t15835;
}
t15912 = t15836;
} else {
rpps_Parsed t15911;
{
rpps_Parsed t15910;
uint64_t t15839 = rpp_peek(v_t, v_at);
bool t15841 = (t15839 == UINT64_C(4));
bool t15845 = t15841;
if (t15845) {
bool t15844 = (v_after == UINT64_C(123));
t15845 = t15844;
}
bool t15852 = t15845;
if (t15852) {
uint64_t t15848 = rt_add(v_at, UINT64_C(1), 3940);
uint64_t t15850 = v_t.len;
bool t15851 = (t15848 < t15850);
t15852 = t15851;
}
if (t15852) {
rpps_Parsed t15858;
{
rpps_Parsed t15857 = rpp_literal(v_t, v_at, v_depth, v_nodes);
t15858 = t15857;
}
t15910 = t15858;
} else {
rpps_Parsed t15909;
{
rpps_Parsed t15908;
bool t15861 = (v_after == UINT64_C(40));
bool t15868 = t15861;
if (t15868) {
uint64_t t15864 = rt_add(v_at, UINT64_C(1), 3942);
uint64_t t15866 = v_t.len;
bool t15867 = (t15864 < t15866);
t15868 = t15867;
}
if (t15868) {
rpps_Parsed t15900;
{
uint64_t t15872 = rt_add(v_at, UINT64_C(2), 3943);
rpps_Items t15876 = rpp_sequence(v_t, t15872, v_depth, UINT64_C(41), v_nodes);
rpps_Items v_args = t15876;
(void)v_args;
rt_slice t15879 = v_args.f_nodes;
rpps_Kind t15881 = {.tag = rppv_Kind__Call};
uint64_t t15885 = v_args.f_count;
rpps_Node t15886 = rpp_node(t15881, v_t, v_at, t15885);
rpps_Node item15887 = t15886;
rt_slice t15887 = rt_push(t15879, &item15887, sizeof item15887);
rt_slice v_made = t15887;
(void)v_made;
bool t15890 = v_args.f_ok;
uint64_t t15893 = v_args.f_next;
rpps_Parsed t15899 = {.f_ok = t15890, .f_next = t15893, .f_nodes = v_made, .f_unit = false, };
t15900 = t15899;
}
t15908 = t15900;
} else {
rpps_Parsed t15907;
{
rpps_Kind t15904 = {.tag = rppv_Kind__Var};
rpps_Parsed t15906 = rpp_leaf(v_t, v_at, t15904, v_nodes);
t15907 = t15906;
}
t15908 = t15907;
}
t15909 = t15908;
}
t15910 = t15909;
}
t15911 = t15910;
}
t15912 = t15911;
}
t15913 = t15912;
}
v_out = t15913;
goto go15795;
aft15795: ;
goto go15804;
aft15804: ;
return v_out;
}
rpps_Parsed rpp_variant(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t15927 = (rt_num)v_t.len;
bool t15928 = (((rt_num)v_at) < t15927);
bool t15935 = t15928;
if (t15935) {
rt_num t15931 = (rt_num)v_t.len;
rt_num t15933 = rt_csub(t15931, ((rt_num)v_at), 3952);
bool t15934 = (((rt_num)UINT64_C(1)) < t15933);
t15935 = t15934;
}
bool t15939 = t15935;
if (t15939) {
bool t15938 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t15939 = t15938;
}
if (!(t15939)) rt_fail(3952, "requires failed calling variant");
goto skip15951;
go15951: {
rt_num t15943 = v_out.f_next;
bool t15944 = (((rt_num)v_at) <= t15943);
bool t15950 = t15944;
if (t15950) {
rt_num t15946 = v_out.f_next;
rt_num t15948 = (rt_num)v_t.len;
bool t15949 = (t15946 <= t15948);
t15950 = t15949;
}
if (!(t15950)) rt_fail(3953, "variant broke its promise (ensures)");
goto aft15951;
}
skip15951: ;
goto skip15960;
go15960: {
bool t15953 = v_out.f_ok;
bool t15954 = !(t15953);
bool t15959 = t15954;
if (!t15959) {
rt_num t15957 = v_out.f_next;
bool t15958 = (((rt_num)v_at) < t15957);
t15959 = t15958;
}
if (!(t15959)) rt_fail(3954, "variant broke its promise (ensures)");
goto aft15960;
}
skip15960: ;
if (0) {
rt_num t15966 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3956);
rt_num t15967 = rt_cmul(((rt_num)UINT64_C(100)), t15966, 3956);
rt_num t15969 = rt_cadd(t15967, ((rt_num)UINT64_C(1)), 3956);
}
rpps_Parsed t16068;
{
uint64_t t15974 = rt_add(v_at, UINT64_C(2), 3958);
rpps_Step t15975 = rpp_name_at(v_t, t15974);
rpps_Step v_name = t15975;
(void)v_name;
rpps_Kind t15979 = {.tag = rppv_Kind__Name};
uint64_t t15983 = rt_add(v_at, UINT64_C(2), 3959);
rpps_Node t15985 = rpp_node(t15979, v_t, t15983, UINT64_C(0));
rpps_Node item15986 = t15985;
rt_slice t15986 = rt_push(v_nodes, &item15986, sizeof item15986);
rt_slice v_made = t15986;
(void)v_made;
rpps_Parsed t16067;
bool t15989 = v_name.f_ok;
bool t15996 = t15989;
if (t15996) {
uint64_t t15992 = v_name.f_next;
uint64_t t15993 = rpp_peek(v_t, t15992);
bool t15995 = (t15993 == UINT64_C(40));
t15996 = t15995;
}
bool t16002 = t15996;
if (t16002) {
uint64_t t15998 = v_name.f_next;
uint64_t t16000 = v_t.len;
bool t16001 = (t15998 < t16000);
t16002 = t16001;
}
if (t16002) {
rpps_Parsed t16045;
{
uint64_t t16005 = v_name.f_next;
uint64_t t16007 = rt_add(t16005, UINT64_C(1), 3961);
uint64_t t16010 = rt_add(v_depth, UINT64_C(1), 3961);
rpps_Parsed t16013 = rpp_binary(v_t, t16007, t16010, UINT64_C(1), v_made);
rpps_Parsed v_inner = t16013;
(void)v_inner;
uint64_t t16017 = v_inner.f_next;
rpps_Step t16019 = rpp_expect(v_t, t16017, UINT64_C(41));
rpps_Step v_close = t16019;
(void)v_close;
rt_slice t16022 = v_inner.f_nodes;
rpps_Kind t16024 = {.tag = rppv_Kind__Variant};
rpps_Node t16028 = rpp_node(t16024, v_t, v_at, UINT64_C(2));
rpps_Node item16029 = t16028;
rt_slice t16029 = rt_push(t16022, &item16029, sizeof item16029);
rt_slice v_whole = t16029;
(void)v_whole;
bool t16032 = v_inner.f_ok;
bool t16035 = t16032;
if (t16035) {
bool t16034 = v_close.f_ok;
t16035 = t16034;
}
uint64_t t16038 = v_close.f_next;
rpps_Parsed t16044 = {.f_ok = t16035, .f_next = t16038, .f_nodes = v_whole, .f_unit = false, };
t16045 = t16044;
}
t16067 = t16045;
} else {
rpps_Parsed t16066;
{
rpps_Kind t16048 = {.tag = rppv_Kind__Variant};
rpps_Node t16052 = rpp_node(t16048, v_t, v_at, UINT64_C(1));
rpps_Node item16053 = t16052;
rt_slice t16053 = rt_push(v_made, &item16053, sizeof item16053);
rt_slice v_whole = t16053;
(void)v_whole;
bool t16056 = v_name.f_ok;
uint64_t t16059 = v_name.f_next;
rpps_Parsed t16065 = {.f_ok = t16056, .f_next = t16059, .f_nodes = v_whole, .f_unit = false, };
t16066 = t16065;
}
t16067 = t16066;
}
t16068 = t16067;
}
v_out = t16068;
goto go15951;
aft15951: ;
goto go15960;
aft15960: ;
return v_out;
}
rpps_Parsed rpp_literal(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t16082 = (rt_num)v_t.len;
bool t16083 = (((rt_num)v_at) < t16082);
bool t16090 = t16083;
if (t16090) {
rt_num t16086 = (rt_num)v_t.len;
rt_num t16088 = rt_csub(t16086, ((rt_num)v_at), 3973);
bool t16089 = (((rt_num)UINT64_C(1)) < t16088);
t16090 = t16089;
}
bool t16094 = t16090;
if (t16094) {
bool t16093 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t16094 = t16093;
}
if (!(t16094)) rt_fail(3973, "requires failed calling literal");
goto skip16106;
go16106: {
rt_num t16098 = v_out.f_next;
bool t16099 = (((rt_num)v_at) <= t16098);
bool t16105 = t16099;
if (t16105) {
rt_num t16101 = v_out.f_next;
rt_num t16103 = (rt_num)v_t.len;
bool t16104 = (t16101 <= t16103);
t16105 = t16104;
}
if (!(t16105)) rt_fail(3974, "literal broke its promise (ensures)");
goto aft16106;
}
skip16106: ;
goto skip16115;
go16115: {
bool t16108 = v_out.f_ok;
bool t16109 = !(t16108);
bool t16114 = t16109;
if (!t16114) {
rt_num t16112 = v_out.f_next;
bool t16113 = (((rt_num)v_at) < t16112);
t16114 = t16113;
}
if (!(t16114)) rt_fail(3975, "literal broke its promise (ensures)");
goto aft16115;
}
skip16115: ;
if (0) {
rt_num t16121 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 3977);
rt_num t16122 = rt_cmul(((rt_num)UINT64_C(100)), t16121, 3977);
rt_num t16124 = rt_cadd(t16122, ((rt_num)UINT64_C(1)), 3977);
}
rpps_Parsed t16294;
{
uint64_t t16128 = rt_add(v_at, UINT64_C(2), 3979);
uint64_t v_start = t16128;
(void)v_start;
bool v_ok = true;
(void)v_ok;
bool v_more = true;
(void)v_more;
uint64_t v_i = v_start;
(void)v_i;
uint64_t v_count = UINT64_C(0);
(void)v_count;
rt_slice v_made = v_nodes;
(void)v_made;
bool ran16275 = false;
rt_num was16275 = 0;
(void)ran16275;
(void)was16275;
int phase16275 = 0;
(void)phase16275;
for (;;) {
goto skip16142;
cond16275: {
bool t16142 = v_ok;
if (t16142) {
t16142 = v_more;
}
if (!(t16142)) break;
goto body16275;
}
skip16142: ;
goto skip16157;
go16157: {
bool t16145 = (((rt_num)v_start) <= ((rt_num)v_i));
bool t16150 = t16145;
if (t16150) {
rt_num t16148 = (rt_num)v_t.len;
bool t16149 = (((rt_num)v_i) <= t16148);
t16150 = t16149;
}
bool t16156 = t16150;
if (t16156) {
rt_num t16154 = rt_csub(((rt_num)v_i), ((rt_num)v_start), 3986);
bool t16155 = (((rt_num)v_count) <= t16154);
t16156 = t16155;
}
if (!(t16156)) rt_fail(3986, "loop invariant failed");
goto aft16157;
}
skip16157: ;
goto skip16171;
go16171: {
rt_num t16159 = (rt_num)v_t.len;
rt_num t16161 = rt_csub(t16159, ((rt_num)v_i), 3987);
rt_num t16169;
bool t16164 = v_ok;
if (t16164) {
t16164 = v_more;
}
if (t16164) {
rt_num t16166;
{
t16166 = ((rt_num)UINT64_C(1));
}
t16169 = t16166;
} else {
rt_num t16168;
{
t16168 = ((rt_num)UINT64_C(0));
}
t16169 = t16168;
}
rt_num t16170 = rt_cadd(t16161, t16169, 3987);
rt_num now16171 = t16170;
if (phase16275 == 1 && !(was16275 >= 0 && now16171 < was16275)) rt_fail(3985, "loop measure did not decrease");
was16275 = now16171;
if (phase16275 == 1) goto one16275;
goto two16275;
}
skip16171: ;
goto go16157;
aft16157: ;
if (ran16275) { phase16275 = 1; goto go16171; } one16275: ;
goto cond16275;
body16275: ;
phase16275 = 2; goto go16171; two16275: ;
ran16275 = true;
{
uint64_t t16174 = rpp_peek(v_t, v_i);
bool t16176 = (t16174 == UINT64_C(125));
bool t16181 = t16176;
if (t16181) {
uint64_t t16179 = v_t.len;
bool t16180 = (v_i < t16179);
t16181 = t16180;
}
if (t16181) {
{
uint64_t t16184 = rt_add(v_i, UINT64_C(1), 3990);
v_i = t16184;
v_more = false;
}
} else {
{
rpps_Step t16191 = rpp_name_at(v_t, v_i);
rpps_Step v_field = t16191;
(void)v_field;
uint64_t t16195 = v_field.f_next;
rpps_Step t16197 = rpp_expect(v_t, t16195, UINT64_C(58));
rpps_Step v_colon = t16197;
(void)v_colon;
uint64_t t16201 = v_colon.f_next;
uint64_t t16204 = rt_add(v_depth, UINT64_C(1), 3995);
rpps_Parsed t16207 = rpp_binary(v_t, t16201, t16204, UINT64_C(1), v_made);
rpps_Parsed v_value = t16207;
(void)v_value;
rt_slice t16210 = v_value.f_nodes;
rpps_Kind t16212 = {.tag = rppv_Kind__Init};
rpps_Node t16216 = rpp_node(t16212, v_t, v_i, UINT64_C(1));
rpps_Node item16217 = t16216;
rt_slice t16217 = rt_push(t16210, &item16217, sizeof item16217);
v_made = t16217;
uint64_t t16221 = v_value.f_next;
rpps_Step t16223 = rpp_expect(v_t, t16221, UINT64_C(44));
rpps_Step v_comma = t16223;
(void)v_comma;
uint64_t t16227 = v_value.f_next;
rpps_Step t16229 = rpp_expect(v_t, t16227, UINT64_C(125));
rpps_Step v_close = t16229;
(void)v_close;
bool t16232 = v_field.f_ok;
bool t16235 = t16232;
if (t16235) {
bool t16234 = v_colon.f_ok;
t16235 = t16234;
}
bool t16238 = t16235;
if (t16238) {
bool t16237 = v_value.f_ok;
t16238 = t16237;
}
bool v_sound = t16238;
(void)v_sound;
bool t16243 = v_sound;
if (t16243) {
bool t16242 = v_comma.f_ok;
t16243 = t16242;
}
if (t16243) {
{
uint64_t t16245 = v_comma.f_next;
v_i = t16245;
uint64_t t16249 = rt_add(v_count, UINT64_C(1), 4002);
v_count = t16249;
}
} else {
{
bool t16255 = v_sound;
if (t16255) {
bool t16254 = v_close.f_ok;
t16255 = t16254;
}
if (t16255) {
{
uint64_t t16257 = v_close.f_next;
v_i = t16257;
uint64_t t16261 = rt_add(v_count, UINT64_C(1), 4005);
v_count = t16261;
v_more = false;
}
} else {
{
v_ok = false;
}
}
}
}
}
}
}
}
rpps_Kind t16278 = {.tag = rppv_Kind__Struct};
rpps_Node t16282 = rpp_node(t16278, v_t, v_at, v_count);
rpps_Node item16283 = t16282;
rt_slice t16283 = rt_push(v_made, &item16283, sizeof item16283);
rt_slice v_whole = t16283;
(void)v_whole;
rpps_Parsed t16293 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_whole, .f_unit = false, };
t16294 = t16293;
}
v_out = t16294;
goto go16106;
aft16106: ;
goto go16115;
aft16115: ;
return v_out;
}
rpps_Parsed rpp_conditional(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t16310 = (rt_num)v_t.len;
bool t16311 = (((rt_num)v_at) < t16310);
bool t16315 = t16311;
if (t16315) {
bool t16314 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t16315 = t16314;
}
if (!(t16315)) rt_fail(4017, "requires failed calling conditional");
goto skip16327;
go16327: {
rt_num t16319 = v_out.f_next;
bool t16320 = (((rt_num)v_at) <= t16319);
bool t16326 = t16320;
if (t16326) {
rt_num t16322 = v_out.f_next;
rt_num t16324 = (rt_num)v_t.len;
bool t16325 = (t16322 <= t16324);
t16326 = t16325;
}
if (!(t16326)) rt_fail(4018, "conditional broke its promise (ensures)");
goto aft16327;
}
skip16327: ;
goto skip16336;
go16336: {
bool t16329 = v_out.f_ok;
bool t16330 = !(t16329);
bool t16335 = t16330;
if (!t16335) {
rt_num t16333 = v_out.f_next;
bool t16334 = (((rt_num)v_at) < t16333);
t16335 = t16334;
}
if (!(t16335)) rt_fail(4019, "conditional broke its promise (ensures)");
goto aft16336;
}
skip16336: ;
if (0) {
rt_num t16342 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4021);
rt_num t16343 = rt_cmul(((rt_num)UINT64_C(100)), t16342, 4021);
rt_num t16345 = rt_cadd(t16343, ((rt_num)UINT64_C(2)), 4021);
}
rpps_Parsed t16504;
{
uint64_t t16350 = rt_add(v_at, UINT64_C(1), 4023);
uint64_t t16353 = rt_add(v_depth, UINT64_C(1), 4023);
rpps_Parsed t16356 = rpp_binary(v_t, t16350, t16353, UINT64_C(1), v_nodes);
rpps_Parsed v_test = t16356;
(void)v_test;
uint64_t t16360 = v_test.f_next;
uint64_t t16363 = rt_add(v_depth, UINT64_C(1), 4024);
rt_slice t16365 = v_test.f_nodes;
rpps_Parsed t16366 = rpp_block(v_t, t16360, t16363, t16365);
rpps_Parsed v_then = t16366;
(void)v_then;
bool t16369 = v_test.f_ok;
bool t16372 = t16369;
if (t16372) {
bool t16371 = v_then.f_ok;
t16372 = t16371;
}
bool v_good = t16372;
(void)v_good;
rpps_Parsed t16503;
bool t16381 = v_good;
if (t16381) {
uint64_t t16377 = v_then.f_next;
uint64_t t16378 = rpp_peek(v_t, t16377);
bool t16380 = (t16378 == UINT64_C(307));
t16381 = t16380;
}
bool t16387 = t16381;
if (t16387) {
uint64_t t16383 = v_then.f_next;
uint64_t t16385 = v_t.len;
bool t16386 = (t16383 < t16385);
t16387 = t16386;
}
if (t16387) {
rpps_Parsed t16482;
{
uint64_t t16389 = v_then.f_next;
uint64_t t16391 = rt_add(t16389, UINT64_C(1), 4027);
uint64_t v_after = t16391;
(void)v_after;
rpps_Parsed t16481;
uint64_t t16395 = rpp_peek(v_t, v_after);
bool t16397 = (t16395 == UINT64_C(306));
bool t16402 = t16397;
if (t16402) {
uint64_t t16400 = v_t.len;
bool t16401 = (v_after < t16400);
t16402 = t16401;
}
bool t16406 = t16402;
if (t16406) {
bool t16405 = (v_depth < UINT64_C(199));
t16406 = t16405;
}
if (t16406) {
rpps_Parsed t16459;
{
uint64_t t16411 = rt_add(v_depth, UINT64_C(1), 4029);
rt_slice t16414 = v_then.f_nodes;
rpps_Parsed t16415 = rpp_conditional(v_t, v_after, t16411, true, t16414);
rpps_Parsed v_nested = t16415;
(void)v_nested;
rpps_Kind t16425;
bool t16418 = v_nested.f_unit;
if (t16418) {
rpps_Kind t16421;
{
rpps_Kind t16420 = {.tag = rppv_Kind__Block};
t16421 = t16420;
}
t16425 = t16421;
} else {
rpps_Kind t16424;
{
rpps_Kind t16423 = {.tag = rppv_Kind__ValueBlock};
t16424 = t16423;
}
t16425 = t16424;
}
rpps_Kind v_kind = t16425;
(void)v_kind;
rt_slice t16428 = v_nested.f_nodes;
rpps_Node t16433 = rpp_node(v_kind, v_t, v_after, UINT64_C(1));
rpps_Node item16434 = t16433;
rt_slice t16434 = rt_push(t16428, &item16434, sizeof item16434);
rt_slice v_wrapped = t16434;
(void)v_wrapped;
bool t16437 = v_then.f_unit;
bool t16440 = t16437;
if (t16440) {
bool t16439 = v_nested.f_unit;
t16440 = t16439;
}
bool v_unit = t16440;
(void)v_unit;
bool t16448 = v_nested.f_ok;
uint64_t t16451 = v_nested.f_next;
rpps_Parsed t16457 = {.f_ok = t16448, .f_next = t16451, .f_nodes = v_wrapped, .f_unit = v_unit, };
rpps_Parsed t16458 = rpp_finish_if(v_t, v_at, v_statement, UINT64_C(3), v_unit, t16457);
t16459 = t16458;
}
t16481 = t16459;
} else {
rpps_Parsed t16480;
{
uint64_t t16464 = rt_add(v_depth, UINT64_C(1), 4037);
rt_slice t16466 = v_then.f_nodes;
rpps_Parsed t16467 = rpp_block(v_t, v_after, t16464, t16466);
rpps_Parsed v_other = t16467;
(void)v_other;
bool t16474 = v_then.f_unit;
bool t16477 = t16474;
if (t16477) {
bool t16476 = v_other.f_unit;
t16477 = t16476;
}
rpps_Parsed t16479 = rpp_finish_if(v_t, v_at, v_statement, UINT64_C(3), t16477, v_other);
t16480 = t16479;
}
t16481 = t16480;
}
t16482 = t16481;
}
t16503 = t16482;
} else {
rpps_Parsed t16502;
{
bool t16488 = v_then.f_unit;
uint64_t t16492 = v_then.f_next;
rt_slice t16495 = v_then.f_nodes;
bool t16498 = v_then.f_unit;
rpps_Parsed t16500 = {.f_ok = v_good, .f_next = t16492, .f_nodes = t16495, .f_unit = t16498, };
rpps_Parsed t16501 = rpp_finish_if(v_t, v_at, v_statement, UINT64_C(2), t16488, t16500);
t16502 = t16501;
}
t16503 = t16502;
}
t16504 = t16503;
}
v_out = t16504;
goto go16327;
aft16327: ;
goto go16336;
aft16336: ;
return v_out;
}
rpps_Parsed rpp_finish_if(rt_slice v_t, uint64_t v_at, bool v_statement, uint64_t v_count, bool v_unit, rpps_Parsed v_last) {
rpps_Parsed v_out;
(void)v_out;
goto skip16531;
go16531: {
bool t16521 = v_out.f_ok;
bool t16523 = v_last.f_ok;
bool t16524 = (t16521 == t16523);
bool t16530 = t16524;
if (t16530) {
rt_num t16526 = v_out.f_next;
rt_num t16528 = v_last.f_next;
bool t16529 = (t16526 == t16528);
t16530 = t16529;
}
if (!(t16530)) rt_fail(4048, "finish_if broke its promise (ensures)");
goto aft16531;
}
skip16531: ;
rpps_Parsed t16565;
{
rpps_Kind t16543;
bool t16536 = v_statement;
if (t16536) {
t16536 = v_unit;
}
if (t16536) {
rpps_Kind t16539;
{
rpps_Kind t16538 = {.tag = rppv_Kind__When};
t16539 = t16538;
}
t16543 = t16539;
} else {
rpps_Kind t16542;
{
rpps_Kind t16541 = {.tag = rppv_Kind__If};
t16542 = t16541;
}
t16543 = t16542;
}
rpps_Kind v_kind = t16543;
(void)v_kind;
rt_slice t16546 = v_last.f_nodes;
rpps_Node t16551 = rpp_node(v_kind, v_t, v_at, v_count);
rpps_Node item16552 = t16551;
rt_slice t16552 = rt_push(t16546, &item16552, sizeof item16552);
rt_slice v_made = t16552;
(void)v_made;
bool t16555 = v_last.f_ok;
uint64_t t16558 = v_last.f_next;
rpps_Parsed t16564 = {.f_ok = t16555, .f_next = t16558, .f_nodes = v_made, .f_unit = v_unit, };
t16565 = t16564;
}
v_out = t16565;
goto go16531;
aft16531: ;
return v_out;
}
rpps_Parsed rpp_matching(rt_slice v_t, uint64_t v_at, uint64_t v_depth, bool v_statement, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t16581 = (rt_num)v_t.len;
bool t16582 = (((rt_num)v_at) < t16581);
bool t16586 = t16582;
if (t16586) {
bool t16585 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t16586 = t16585;
}
if (!(t16586)) rt_fail(4057, "requires failed calling matching");
goto skip16598;
go16598: {
rt_num t16590 = v_out.f_next;
bool t16591 = (((rt_num)v_at) <= t16590);
bool t16597 = t16591;
if (t16597) {
rt_num t16593 = v_out.f_next;
rt_num t16595 = (rt_num)v_t.len;
bool t16596 = (t16593 <= t16595);
t16597 = t16596;
}
if (!(t16597)) rt_fail(4058, "matching broke its promise (ensures)");
goto aft16598;
}
skip16598: ;
goto skip16607;
go16607: {
bool t16600 = v_out.f_ok;
bool t16601 = !(t16600);
bool t16606 = t16601;
if (!t16606) {
rt_num t16604 = v_out.f_next;
bool t16605 = (((rt_num)v_at) < t16604);
t16606 = t16605;
}
if (!(t16606)) rt_fail(4059, "matching broke its promise (ensures)");
goto aft16607;
}
skip16607: ;
if (0) {
rt_num t16613 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4061);
rt_num t16614 = rt_cmul(((rt_num)UINT64_C(100)), t16613, 4061);
rt_num t16616 = rt_cadd(t16614, ((rt_num)UINT64_C(2)), 4061);
}
rpps_Parsed t16784;
{
uint64_t t16621 = rt_add(v_at, UINT64_C(1), 4063);
uint64_t t16624 = rt_add(v_depth, UINT64_C(1), 4063);
rpps_Parsed t16627 = rpp_binary(v_t, t16621, t16624, UINT64_C(1), v_nodes);
rpps_Parsed v_subject = t16627;
(void)v_subject;
uint64_t t16631 = v_subject.f_next;
rpps_Step t16633 = rpp_expect(v_t, t16631, UINT64_C(123));
rpps_Step v_open = t16633;
(void)v_open;
uint64_t t16636 = v_open.f_next;
uint64_t v_start = t16636;
(void)v_start;
bool t16639 = v_subject.f_ok;
bool t16642 = t16639;
if (t16642) {
bool t16641 = v_open.f_ok;
t16642 = t16641;
}
bool v_ok = t16642;
(void)v_ok;
uint64_t v_i = v_start;
(void)v_i;
rt_slice t16647 = v_subject.f_nodes;
rt_slice v_made = t16647;
(void)v_made;
uint64_t v_count = UINT64_C(0);
(void)v_count;
bool v_unit = true;
(void)v_unit;
bool v_more = true;
(void)v_more;
bool ran16750 = false;
rt_num was16750 = 0;
(void)ran16750;
(void)was16750;
int phase16750 = 0;
(void)phase16750;
for (;;) {
goto skip16657;
cond16750: {
bool t16657 = v_ok;
if (t16657) {
t16657 = v_more;
}
if (!(t16657)) break;
goto body16750;
}
skip16657: ;
goto skip16672;
go16672: {
bool t16660 = (((rt_num)v_start) <= ((rt_num)v_i));
bool t16665 = t16660;
if (t16665) {
rt_num t16663 = (rt_num)v_t.len;
bool t16664 = (((rt_num)v_i) <= t16663);
t16665 = t16664;
}
bool t16671 = t16665;
if (t16671) {
rt_num t16669 = rt_csub(((rt_num)v_i), ((rt_num)v_start), 4073);
bool t16670 = (((rt_num)v_count) <= t16669);
t16671 = t16670;
}
if (!(t16671)) rt_fail(4073, "loop invariant failed");
goto aft16672;
}
skip16672: ;
goto skip16681;
go16681: {
bool t16674 = !(v_ok);
bool t16680 = t16674;
if (!t16680) {
bool t16676 = v_subject.f_ok;
bool t16679 = t16676;
if (t16679) {
bool t16678 = v_open.f_ok;
t16679 = t16678;
}
t16680 = t16679;
}
if (!(t16680)) rt_fail(4074, "loop invariant failed");
goto aft16681;
}
skip16681: ;
goto skip16695;
go16695: {
rt_num t16683 = (rt_num)v_t.len;
rt_num t16685 = rt_csub(t16683, ((rt_num)v_i), 4075);
rt_num t16693;
bool t16688 = v_ok;
if (t16688) {
t16688 = v_more;
}
if (t16688) {
rt_num t16690;
{
t16690 = ((rt_num)UINT64_C(1));
}
t16693 = t16690;
} else {
rt_num t16692;
{
t16692 = ((rt_num)UINT64_C(0));
}
t16693 = t16692;
}
rt_num t16694 = rt_cadd(t16685, t16693, 4075);
rt_num now16695 = t16694;
if (phase16750 == 1 && !(was16750 >= 0 && now16695 < was16750)) rt_fail(4072, "loop measure did not decrease");
was16750 = now16695;
if (phase16750 == 1) goto one16750;
goto two16750;
}
skip16695: ;
goto go16672;
aft16672: ;
goto go16681;
aft16681: ;
if (ran16750) { phase16750 = 1; goto go16695; } one16750: ;
goto cond16750;
body16750: ;
phase16750 = 2; goto go16695; two16750: ;
ran16750 = true;
{
uint64_t t16698 = rpp_peek(v_t, v_i);
bool t16700 = (t16698 == UINT64_C(125));
bool t16705 = t16700;
if (t16705) {
uint64_t t16703 = v_t.len;
bool t16704 = (v_i < t16703);
t16705 = t16704;
}
if (t16705) {
{
uint64_t t16708 = rt_add(v_i, UINT64_C(1), 4078);
v_i = t16708;
v_more = false;
}
} else {
{
rpps_Parsed t16717 = rpp_match_arm(v_t, v_i, v_depth, v_made);
rpps_Parsed v_arm = t16717;
(void)v_arm;
rt_slice t16720 = v_arm.f_nodes;
v_made = t16720;
bool t16723 = v_arm.f_ok;
if (t16723) {
{
uint64_t t16726 = v_arm.f_next;
rpps_Step t16728 = rpp_expect(v_t, t16726, UINT64_C(44));
rpps_Step v_comma = t16728;
(void)v_comma;
uint64_t t16731 = v_comma.f_next;
v_i = t16731;
uint64_t t16735 = rt_add(v_count, UINT64_C(1), 4086);
v_count = t16735;
bool t16740 = v_unit;
if (t16740) {
bool t16739 = v_arm.f_unit;
t16740 = t16739;
}
v_unit = t16740;
}
} else {
{
v_ok = false;
}
}
}
}
}
}
rpps_Kind t16760;
bool t16753 = v_statement;
if (t16753) {
t16753 = v_unit;
}
if (t16753) {
rpps_Kind t16756;
{
rpps_Kind t16755 = {.tag = rppv_Kind__Cases};
t16756 = t16755;
}
t16760 = t16756;
} else {
rpps_Kind t16759;
{
rpps_Kind t16758 = {.tag = rppv_Kind__Match};
t16759 = t16758;
}
t16760 = t16759;
}
rpps_Kind v_kind = t16760;
(void)v_kind;
if (v_ok) {
{
uint64_t t16769 = rt_add(v_count, UINT64_C(1), 4095);
rpps_Node t16770 = rpp_node(v_kind, v_t, v_at, t16769);
rpps_Node item16771 = t16770;
rt_slice t16771 = rt_push(v_made, &item16771, sizeof item16771);
v_made = t16771;
}
}
rpps_Parsed t16783 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_made, .f_unit = v_unit, };
t16784 = t16783;
}
v_out = t16784;
goto go16598;
aft16598: ;
goto go16607;
aft16607: ;
return v_out;
}
rpps_Parsed rpp_match_arm(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t16798 = (rt_num)v_t.len;
bool t16799 = (((rt_num)v_at) <= t16798);
bool t16803 = t16799;
if (t16803) {
bool t16802 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t16803 = t16802;
}
if (!(t16803)) rt_fail(4102, "requires failed calling match_arm");
goto skip16815;
go16815: {
rt_num t16807 = v_out.f_next;
bool t16808 = (((rt_num)v_at) <= t16807);
bool t16814 = t16808;
if (t16814) {
rt_num t16810 = v_out.f_next;
rt_num t16812 = (rt_num)v_t.len;
bool t16813 = (t16810 <= t16812);
t16814 = t16813;
}
if (!(t16814)) rt_fail(4103, "match_arm broke its promise (ensures)");
goto aft16815;
}
skip16815: ;
goto skip16824;
go16824: {
bool t16817 = v_out.f_ok;
bool t16818 = !(t16817);
bool t16823 = t16818;
if (!t16823) {
rt_num t16821 = v_out.f_next;
bool t16822 = (((rt_num)v_at) < t16821);
t16823 = t16822;
}
if (!(t16823)) rt_fail(4104, "match_arm broke its promise (ensures)");
goto aft16824;
}
skip16824: ;
if (0) {
rt_num t16830 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4106);
rt_num t16831 = rt_cmul(((rt_num)UINT64_C(100)), t16830, 4106);
rt_num t16833 = rt_cadd(t16831, ((rt_num)UINT64_C(1)), 4106);
}
rpps_Parsed t16965;
{
rpps_Step t16837 = rpp_name_at(v_t, v_at);
rpps_Step v_first = t16837;
(void)v_first;
rpps_Parsed t16964;
bool t16840 = v_first.f_ok;
bool t16846 = t16840;
if (t16846) {
uint64_t t16843 = rpp_peek(v_t, v_at);
bool t16845 = (t16843 == UINT64_C(5));
t16846 = t16845;
}
if (t16846) {
rpps_Parsed t16855;
{
uint64_t t16851 = v_first.f_next;
rpps_Parsed t16854 = rpp_arm_body(v_t, v_at, v_depth, t16851, UINT64_C(0), v_nodes);
t16855 = t16854;
}
t16964 = t16855;
} else {
rpps_Parsed t16963;
{
uint64_t t16858 = v_first.f_next;
rpps_Step t16860 = rpp_expect(v_t, t16858, UINT64_C(400));
rpps_Step v_sep = t16860;
(void)v_sep;
uint64_t t16864 = v_sep.f_next;
rpps_Step t16865 = rpp_name_at(v_t, t16864);
rpps_Step v_name = t16865;
(void)v_name;
bool t16868 = v_first.f_ok;
bool t16871 = t16868;
if (t16871) {
bool t16870 = v_sep.f_ok;
t16871 = t16870;
}
bool t16874 = t16871;
if (t16874) {
bool t16873 = v_name.f_ok;
t16874 = t16873;
}
bool v_sound = t16874;
(void)v_sound;
rpps_Kind t16878 = {.tag = rppv_Kind__Name};
uint64_t t16881 = v_sep.f_next;
rpps_Node t16883 = rpp_node(t16878, v_t, t16881, UINT64_C(0));
rpps_Node item16884 = t16883;
rt_slice t16884 = rt_push(v_nodes, &item16884, sizeof item16884);
rt_slice v_made = t16884;
(void)v_made;
rpps_Parsed t16962;
bool t16893 = v_sound;
if (t16893) {
uint64_t t16889 = v_name.f_next;
uint64_t t16890 = rpp_peek(v_t, t16889);
bool t16892 = (t16890 == UINT64_C(40));
t16893 = t16892;
}
bool t16899 = t16893;
if (t16899) {
uint64_t t16895 = v_name.f_next;
uint64_t t16897 = v_t.len;
bool t16898 = (t16895 < t16897);
t16899 = t16898;
}
if (t16899) {
rpps_Parsed t16945;
{
uint64_t t16902 = v_name.f_next;
uint64_t t16904 = rt_add(t16902, UINT64_C(1), 4117);
rpps_Step t16905 = rpp_name_at(v_t, t16904);
rpps_Step v_binding = t16905;
(void)v_binding;
uint64_t t16909 = v_binding.f_next;
rpps_Step t16911 = rpp_expect(v_t, t16909, UINT64_C(41));
rpps_Step v_close = t16911;
(void)v_close;
rpps_Parsed t16944;
bool t16914 = v_binding.f_ok;
bool t16917 = t16914;
if (t16917) {
bool t16916 = v_close.f_ok;
t16917 = t16916;
}
if (t16917) {
rpps_Parsed t16938;
{
rpps_Kind t16920 = {.tag = rppv_Kind__Name};
uint64_t t16923 = v_name.f_next;
uint64_t t16925 = rt_add(t16923, UINT64_C(1), 4120);
rpps_Node t16927 = rpp_node(t16920, v_t, t16925, UINT64_C(0));
rpps_Node item16928 = t16927;
rt_slice t16928 = rt_push(v_made, &item16928, sizeof item16928);
rt_slice v_both = t16928;
(void)v_both;
uint64_t t16934 = v_close.f_next;
rpps_Parsed t16937 = rpp_arm_body(v_t, v_at, v_depth, t16934, UINT64_C(2), v_both);
t16938 = t16937;
}
t16944 = t16938;
} else {
rpps_Parsed t16943;
{
uint64_t t16940 = v_close.f_next;
rpps_Parsed t16942 = rpp_fail(t16940, v_made);
t16943 = t16942;
}
t16944 = t16943;
}
t16945 = t16944;
}
t16962 = t16945;
} else {
rpps_Parsed t16961;
{
rpps_Parsed t16960;
if (v_sound) {
rpps_Parsed t16955;
{
uint64_t t16951 = v_name.f_next;
rpps_Parsed t16954 = rpp_arm_body(v_t, v_at, v_depth, t16951, UINT64_C(1), v_made);
t16955 = t16954;
}
t16960 = t16955;
} else {
rpps_Parsed t16959;
{
rpps_Parsed t16958 = rpp_fail(v_at, v_nodes);
t16959 = t16958;
}
t16960 = t16959;
}
t16961 = t16960;
}
t16962 = t16961;
}
t16963 = t16962;
}
t16964 = t16963;
}
t16965 = t16964;
}
v_out = t16965;
goto go16815;
aft16815: ;
goto go16824;
aft16824: ;
return v_out;
}
rpps_Parsed rpp_arm_body(rt_slice v_t, uint64_t v_at, uint64_t v_depth, uint64_t v_arrow, uint64_t v_names, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
bool t16983 = (((rt_num)v_at) < ((rt_num)v_arrow));
bool t16988 = t16983;
if (t16988) {
rt_num t16986 = (rt_num)v_t.len;
bool t16987 = (((rt_num)v_arrow) <= t16986);
t16988 = t16987;
}
bool t16992 = t16988;
if (t16992) {
bool t16991 = (((rt_num)v_names) <= ((rt_num)UINT64_C(2)));
t16992 = t16991;
}
bool t16996 = t16992;
if (t16996) {
bool t16995 = (((rt_num)v_depth) < ((rt_num)UINT64_C(200)));
t16996 = t16995;
}
if (!(t16996)) rt_fail(4134, "requires failed calling arm_body");
goto skip17008;
go17008: {
rt_num t17000 = v_out.f_next;
bool t17001 = (((rt_num)v_at) <= t17000);
bool t17007 = t17001;
if (t17007) {
rt_num t17003 = v_out.f_next;
rt_num t17005 = (rt_num)v_t.len;
bool t17006 = (t17003 <= t17005);
t17007 = t17006;
}
if (!(t17007)) rt_fail(4135, "arm_body broke its promise (ensures)");
goto aft17008;
}
skip17008: ;
goto skip17017;
go17017: {
bool t17010 = v_out.f_ok;
bool t17011 = !(t17010);
bool t17016 = t17011;
if (!t17016) {
rt_num t17014 = v_out.f_next;
bool t17015 = (((rt_num)v_at) < t17014);
t17016 = t17015;
}
if (!(t17016)) rt_fail(4136, "arm_body broke its promise (ensures)");
goto aft17017;
}
skip17017: ;
if (0) {
rt_num t17023 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4138);
rt_num t17024 = rt_cmul(((rt_num)UINT64_C(100)), t17023, 4138);
}
rpps_Parsed t17131;
{
rpps_Step t17029 = rpp_expect(v_t, v_arrow, UINT64_C(402));
rpps_Step v_sign = t17029;
(void)v_sign;
rpps_Parsed t17130;
bool t17032 = v_sign.f_ok;
bool t17039 = t17032;
if (t17039) {
uint64_t t17035 = v_sign.f_next;
uint64_t t17036 = rpp_peek(v_t, t17035);
bool t17038 = (t17036 == UINT64_C(123));
t17039 = t17038;
}
if (t17039) {
rpps_Parsed t17073;
{
uint64_t t17042 = v_sign.f_next;
uint64_t t17045 = rt_add(v_depth, UINT64_C(1), 4142);
rpps_Parsed t17047 = rpp_block(v_t, t17042, t17045, v_nodes);
rpps_Parsed v_body = t17047;
(void)v_body;
rt_slice t17050 = v_body.f_nodes;
rpps_Kind t17052 = {.tag = rppv_Kind__Arm};
uint64_t t17057 = rt_add(v_names, UINT64_C(1), 4143);
rpps_Node t17058 = rpp_node(t17052, v_t, v_at, t17057);
rpps_Node item17059 = t17058;
rt_slice t17059 = rt_push(t17050, &item17059, sizeof item17059);
rt_slice v_made = t17059;
(void)v_made;
bool t17062 = v_body.f_ok;
uint64_t t17065 = v_body.f_next;
bool t17070 = v_body.f_unit;
rpps_Parsed t17072 = {.f_ok = t17062, .f_next = t17065, .f_nodes = v_made, .f_unit = t17070, };
t17073 = t17072;
}
t17130 = t17073;
} else {
rpps_Parsed t17129;
{
uint64_t t17076 = v_sign.f_next;
uint64_t t17079 = rt_add(v_depth, UINT64_C(1), 4146);
rpps_Parsed t17082 = rpp_binary(v_t, t17076, t17079, UINT64_C(1), v_nodes);
rpps_Parsed v_value = t17082;
(void)v_value;
rt_slice t17085 = v_value.f_nodes;
rpps_Kind t17087 = {.tag = rppv_Kind__ValueBlock};
uint64_t t17090 = v_sign.f_next;
rpps_Node t17092 = rpp_node(t17087, v_t, t17090, UINT64_C(1));
rpps_Node item17093 = t17092;
rt_slice t17093 = rt_push(t17085, &item17093, sizeof item17093);
rt_slice v_wrapped = t17093;
(void)v_wrapped;
rpps_Kind t17097 = {.tag = rppv_Kind__Arm};
uint64_t t17102 = rt_add(v_names, UINT64_C(1), 4148);
rpps_Node t17103 = rpp_node(t17097, v_t, v_at, t17102);
rpps_Node item17104 = t17103;
rt_slice t17104 = rt_push(v_wrapped, &item17104, sizeof item17104);
rt_slice v_made = t17104;
(void)v_made;
bool t17107 = v_sign.f_ok;
bool t17110 = t17107;
if (t17110) {
bool t17109 = v_value.f_ok;
t17110 = t17109;
}
bool t17117 = t17110;
if (t17117) {
uint64_t t17113 = v_value.f_next;
uint64_t t17114 = rpp_peek(v_t, t17113);
bool t17116 = (t17114 != UINT64_C(61));
t17117 = t17116;
}
bool v_good = t17117;
(void)v_good;
uint64_t t17122 = v_value.f_next;
rpps_Parsed t17128 = {.f_ok = v_good, .f_next = t17122, .f_nodes = v_made, .f_unit = false, };
t17129 = t17128;
}
t17130 = t17129;
}
t17131 = t17130;
}
v_out = t17131;
goto go17008;
aft17008: ;
goto go17017;
aft17017: ;
return v_out;
}
rpps_Parsed rpp_block(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17145 = (rt_num)v_t.len;
bool t17146 = (((rt_num)v_at) <= t17145);
bool t17150 = t17146;
if (t17150) {
bool t17149 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17150 = t17149;
}
if (!(t17150)) rt_fail(4157, "requires failed calling block");
goto skip17162;
go17162: {
rt_num t17154 = v_out.f_next;
bool t17155 = (((rt_num)v_at) <= t17154);
bool t17161 = t17155;
if (t17161) {
rt_num t17157 = v_out.f_next;
rt_num t17159 = (rt_num)v_t.len;
bool t17160 = (t17157 <= t17159);
t17161 = t17160;
}
if (!(t17161)) rt_fail(4158, "block broke its promise (ensures)");
goto aft17162;
}
skip17162: ;
goto skip17171;
go17171: {
bool t17164 = v_out.f_ok;
bool t17165 = !(t17164);
bool t17170 = t17165;
if (!t17170) {
rt_num t17168 = v_out.f_next;
bool t17169 = (((rt_num)v_at) < t17168);
t17170 = t17169;
}
if (!(t17170)) rt_fail(4159, "block broke its promise (ensures)");
goto aft17171;
}
skip17171: ;
if (0) {
rt_num t17177 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4161);
rt_num t17178 = rt_cmul(((rt_num)UINT64_C(100)), t17177, 4161);
rt_num t17180 = rt_cadd(t17178, ((rt_num)UINT64_C(50)), 4161);
}
rpps_Parsed t17337;
{
rpps_Step t17185 = rpp_expect(v_t, v_at, UINT64_C(123));
rpps_Step v_open = t17185;
(void)v_open;
uint64_t t17188 = v_open.f_next;
uint64_t v_start = t17188;
(void)v_start;
bool t17191 = v_open.f_ok;
bool v_ok = t17191;
(void)v_ok;
uint64_t v_i = v_start;
(void)v_i;
rt_slice v_made = v_nodes;
(void)v_made;
uint64_t v_count = UINT64_C(0);
(void)v_count;
bool v_valued = false;
(void)v_valued;
bool v_more = true;
(void)v_more;
bool ran17309 = false;
rt_num was17309 = 0;
(void)ran17309;
(void)was17309;
int phase17309 = 0;
(void)phase17309;
for (;;) {
goto skip17205;
cond17309: {
bool t17205 = v_ok;
if (t17205) {
t17205 = v_more;
}
if (!(t17205)) break;
goto body17309;
}
skip17205: ;
goto skip17220;
go17220: {
bool t17208 = (((rt_num)v_start) <= ((rt_num)v_i));
bool t17213 = t17208;
if (t17213) {
rt_num t17211 = (rt_num)v_t.len;
bool t17212 = (((rt_num)v_i) <= t17211);
t17213 = t17212;
}
bool t17219 = t17213;
if (t17219) {
rt_num t17217 = rt_csub(((rt_num)v_i), ((rt_num)v_start), 4172);
bool t17218 = (((rt_num)v_count) <= t17217);
t17219 = t17218;
}
if (!(t17219)) rt_fail(4172, "loop invariant failed");
goto aft17220;
}
skip17220: ;
goto skip17226;
go17226: {
bool t17222 = !(v_ok);
bool t17225 = t17222;
if (!t17225) {
bool t17224 = v_open.f_ok;
t17225 = t17224;
}
if (!(t17225)) rt_fail(4173, "loop invariant failed");
goto aft17226;
}
skip17226: ;
goto skip17240;
go17240: {
rt_num t17228 = (rt_num)v_t.len;
rt_num t17230 = rt_csub(t17228, ((rt_num)v_i), 4174);
rt_num t17238;
bool t17233 = v_ok;
if (t17233) {
t17233 = v_more;
}
if (t17233) {
rt_num t17235;
{
t17235 = ((rt_num)UINT64_C(1));
}
t17238 = t17235;
} else {
rt_num t17237;
{
t17237 = ((rt_num)UINT64_C(0));
}
t17238 = t17237;
}
rt_num t17239 = rt_cadd(t17230, t17238, 4174);
rt_num now17240 = t17239;
if (phase17309 == 1 && !(was17309 >= 0 && now17240 < was17309)) rt_fail(4171, "loop measure did not decrease");
was17309 = now17240;
if (phase17309 == 1) goto one17309;
goto two17309;
}
skip17240: ;
goto go17220;
aft17220: ;
goto go17226;
aft17226: ;
if (ran17309) { phase17309 = 1; goto go17240; } one17309: ;
goto cond17309;
body17309: ;
phase17309 = 2; goto go17240; two17309: ;
ran17309 = true;
{
uint64_t t17243 = rpp_peek(v_t, v_i);
bool t17245 = (t17243 == UINT64_C(125));
bool t17250 = t17245;
if (t17250) {
uint64_t t17248 = v_t.len;
bool t17249 = (v_i < t17248);
t17250 = t17249;
}
if (t17250) {
{
uint64_t t17253 = rt_add(v_i, UINT64_C(1), 4177);
v_i = t17253;
v_more = false;
}
} else {
{
rpps_Parsed t17262 = rpp_statement(v_t, v_i, v_depth, v_made);
rpps_Parsed v_one = t17262;
(void)v_one;
rt_slice t17265 = v_one.f_nodes;
v_made = t17265;
bool t17268 = v_one.f_ok;
if (t17268) {
{
uint64_t t17271 = rt_add(v_count, UINT64_C(1), 4183);
v_count = t17271;
uint64_t t17274 = v_one.f_next;
v_i = t17274;
bool t17277 = v_one.f_unit;
bool t17278 = !(t17277);
if (t17278) {
{
v_valued = true;
rpps_Step t17284 = rpp_expect(v_t, v_i, UINT64_C(125));
rpps_Step v_close = t17284;
(void)v_close;
uint64_t t17287 = v_close.f_next;
v_i = t17287;
bool t17290 = v_close.f_ok;
v_ok = t17290;
v_more = false;
}
}
}
} else {
{
v_ok = false;
uint64_t t17300 = v_one.f_next;
v_i = t17300;
v_count = UINT64_C(0);
}
}
}
}
}
}
rpps_Kind t17317;
if (v_valued) {
rpps_Kind t17313;
{
rpps_Kind t17312 = {.tag = rppv_Kind__ValueBlock};
t17313 = t17312;
}
t17317 = t17313;
} else {
rpps_Kind t17316;
{
rpps_Kind t17315 = {.tag = rppv_Kind__Block};
t17316 = t17315;
}
t17317 = t17316;
}
rpps_Kind v_kind = t17317;
(void)v_kind;
rpps_Node t17324 = rpp_node(v_kind, v_t, v_at, v_count);
rpps_Node item17325 = t17324;
rt_slice t17325 = rt_push(v_made, &item17325, sizeof item17325);
rt_slice v_whole = t17325;
(void)v_whole;
bool t17334 = !(v_valued);
rpps_Parsed t17336 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_whole, .f_unit = t17334, };
t17337 = t17336;
}
v_out = t17337;
goto go17162;
aft17162: ;
goto go17171;
aft17171: ;
return v_out;
}
rpps_Parsed rpp_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17351 = (rt_num)v_t.len;
bool t17352 = (((rt_num)v_at) <= t17351);
bool t17356 = t17352;
if (t17356) {
bool t17355 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17356 = t17355;
}
if (!(t17356)) rt_fail(4206, "requires failed calling statement");
goto skip17368;
go17368: {
rt_num t17360 = v_out.f_next;
bool t17361 = (((rt_num)v_at) <= t17360);
bool t17367 = t17361;
if (t17367) {
rt_num t17363 = v_out.f_next;
rt_num t17365 = (rt_num)v_t.len;
bool t17366 = (t17363 <= t17365);
t17367 = t17366;
}
if (!(t17367)) rt_fail(4207, "statement broke its promise (ensures)");
goto aft17368;
}
skip17368: ;
goto skip17377;
go17377: {
bool t17370 = v_out.f_ok;
bool t17371 = !(t17370);
bool t17376 = t17371;
if (!t17376) {
rt_num t17374 = v_out.f_next;
bool t17375 = (((rt_num)v_at) < t17374);
t17376 = t17375;
}
if (!(t17376)) rt_fail(4208, "statement broke its promise (ensures)");
goto aft17377;
}
skip17377: ;
if (0) {
rt_num t17383 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4210);
rt_num t17384 = rt_cmul(((rt_num)UINT64_C(100)), t17383, 4210);
rt_num t17386 = rt_cadd(t17384, ((rt_num)UINT64_C(40)), 4210);
}
rpps_Parsed t17533;
{
uint64_t t17390 = rpp_peek(v_t, v_at);
uint64_t v_code = t17390;
(void)v_code;
rpps_Parsed t17532;
bool t17394 = (v_code == UINT64_C(304));
bool t17399 = t17394;
if (t17399) {
uint64_t t17397 = v_t.len;
bool t17398 = (v_at < t17397);
t17399 = t17398;
}
if (t17399) {
rpps_Parsed t17405;
{
rpps_Parsed t17404 = rpp_let_statement(v_t, v_at, v_depth, v_nodes);
t17405 = t17404;
}
t17532 = t17405;
} else {
rpps_Parsed t17531;
{
rpps_Parsed t17530;
bool t17408 = (v_code == UINT64_C(308));
bool t17413 = t17408;
if (t17413) {
uint64_t t17411 = v_t.len;
bool t17412 = (v_at < t17411);
t17413 = t17412;
}
if (t17413) {
rpps_Parsed t17419;
{
rpps_Parsed t17418 = rpp_while_statement(v_t, v_at, v_depth, v_nodes);
t17419 = t17418;
}
t17530 = t17419;
} else {
rpps_Parsed t17529;
{
rpps_Parsed t17528;
bool t17421 = rpp_is_name(v_code);
bool t17426 = t17421;
if (t17426) {
uint64_t t17424 = v_t.len;
bool t17425 = (v_at < t17424);
t17426 = t17425;
}
bool t17434 = t17426;
if (t17434) {
uint64_t t17430 = rt_add(v_at, UINT64_C(1), 4217);
uint64_t t17431 = rpp_peek(v_t, t17430);
bool t17433 = (t17431 == UINT64_C(61));
t17434 = t17433;
}
if (t17434) {
rpps_Parsed t17440;
{
rpps_Parsed t17439 = rpp_assign_statement(v_t, v_at, v_depth, v_nodes);
t17440 = t17439;
}
t17528 = t17440;
} else {
rpps_Parsed t17527;
{
rpps_Parsed t17526;
bool t17443 = (v_code == UINT64_C(306));
bool t17447 = t17443;
if (!t17447) {
bool t17446 = (v_code == UINT64_C(309));
t17447 = t17446;
}
bool t17451 = t17447;
if (t17451) {
bool t17450 = (v_depth < UINT64_C(200));
t17451 = t17450;
}
if (t17451) {
rpps_Parsed t17498;
{
rpps_Parsed t17457 = rpp_primary(v_t, v_at, v_depth, true, v_nodes);
rpps_Parsed v_first = t17457;
(void)v_first;
rpps_Parsed t17497;
bool t17460 = v_first.f_ok;
bool t17463 = t17460;
if (t17463) {
bool t17462 = v_first.f_unit;
t17463 = t17462;
}
if (t17463) {
rpps_Parsed t17465;
{
t17465 = v_first;
}
t17497 = t17465;
} else {
rpps_Parsed t17496;
{
rpps_Parsed t17469 = rpp_postfix(v_t, v_first, v_depth);
rpps_Parsed v_indexed = t17469;
(void)v_indexed;
rpps_Parsed t17475 = rpp_operators(v_t, v_indexed, v_depth, UINT64_C(1));
rpps_Parsed v_whole = t17475;
(void)v_whole;
bool t17478 = v_whole.f_ok;
bool t17485 = t17478;
if (t17485) {
uint64_t t17481 = v_whole.f_next;
uint64_t t17482 = rpp_peek(v_t, t17481);
bool t17484 = (t17482 != UINT64_C(61));
t17485 = t17484;
}
uint64_t t17488 = v_whole.f_next;
rt_slice t17491 = v_whole.f_nodes;
rpps_Parsed t17495 = {.f_ok = t17485, .f_next = t17488, .f_nodes = t17491, .f_unit = false, };
t17496 = t17495;
}
t17497 = t17496;
}
t17498 = t17497;
}
t17526 = t17498;
} else {
rpps_Parsed t17525;
{
rpps_Parsed t17504 = rpp_binary(v_t, v_at, v_depth, UINT64_C(1), v_nodes);
rpps_Parsed v_value = t17504;
(void)v_value;
bool t17507 = v_value.f_ok;
bool t17514 = t17507;
if (t17514) {
uint64_t t17510 = v_value.f_next;
uint64_t t17511 = rpp_peek(v_t, t17510);
bool t17513 = (t17511 != UINT64_C(61));
t17514 = t17513;
}
uint64_t t17517 = v_value.f_next;
rt_slice t17520 = v_value.f_nodes;
rpps_Parsed t17524 = {.f_ok = t17514, .f_next = t17517, .f_nodes = t17520, .f_unit = false, };
t17525 = t17524;
}
t17526 = t17525;
}
t17527 = t17526;
}
t17528 = t17527;
}
t17529 = t17528;
}
t17530 = t17529;
}
t17531 = t17530;
}
t17532 = t17531;
}
t17533 = t17532;
}
v_out = t17533;
goto go17368;
aft17368: ;
goto go17377;
aft17377: ;
return v_out;
}
rpps_Parsed rpp_let_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17547 = (rt_num)v_t.len;
bool t17548 = (((rt_num)v_at) < t17547);
bool t17552 = t17548;
if (t17552) {
bool t17551 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17552 = t17551;
}
if (!(t17552)) rt_fail(4241, "requires failed calling let_statement");
goto skip17564;
go17564: {
rt_num t17556 = v_out.f_next;
bool t17557 = (((rt_num)v_at) <= t17556);
bool t17563 = t17557;
if (t17563) {
rt_num t17559 = v_out.f_next;
rt_num t17561 = (rt_num)v_t.len;
bool t17562 = (t17559 <= t17561);
t17563 = t17562;
}
if (!(t17563)) rt_fail(4242, "let_statement broke its promise (ensures)");
goto aft17564;
}
skip17564: ;
goto skip17573;
go17573: {
bool t17566 = v_out.f_ok;
bool t17567 = !(t17566);
bool t17572 = t17567;
if (!t17572) {
rt_num t17570 = v_out.f_next;
bool t17571 = (((rt_num)v_at) < t17570);
t17572 = t17571;
}
if (!(t17572)) rt_fail(4243, "let_statement broke its promise (ensures)");
goto aft17573;
}
skip17573: ;
if (0) {
rt_num t17579 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4245);
rt_num t17580 = rt_cmul(((rt_num)UINT64_C(100)), t17579, 4245);
rt_num t17582 = rt_cadd(t17580, ((rt_num)UINT64_C(30)), 4245);
}
rpps_Parsed t17716;
{
uint64_t t17587 = rt_add(v_at, UINT64_C(1), 4247);
uint64_t t17588 = rpp_peek(v_t, t17587);
bool t17590 = (t17588 == UINT64_C(305));
bool t17597 = t17590;
if (t17597) {
uint64_t t17593 = rt_add(v_at, UINT64_C(1), 4247);
uint64_t t17595 = v_t.len;
bool t17596 = (t17593 < t17595);
t17597 = t17596;
}
bool v_mutable = t17597;
(void)v_mutable;
uint64_t t17608;
if (v_mutable) {
uint64_t t17603;
{
uint64_t t17602 = rt_add(v_at, UINT64_C(2), 4248);
t17603 = t17602;
}
t17608 = t17603;
} else {
uint64_t t17607;
{
uint64_t t17606 = rt_add(v_at, UINT64_C(1), 4248);
t17607 = t17606;
}
t17608 = t17607;
}
uint64_t v_start = t17608;
(void)v_start;
rpps_Step t17612 = rpp_name_at(v_t, v_start);
rpps_Step v_name = t17612;
(void)v_name;
uint64_t t17616 = v_name.f_next;
rpps_Step t17618 = rpp_expect(v_t, t17616, UINT64_C(58));
rpps_Step v_colon = t17618;
(void)v_colon;
bool v_typed = true;
(void)v_typed;
uint64_t t17623 = v_name.f_next;
uint64_t v_after = t17623;
(void)v_after;
rt_slice v_made = v_nodes;
(void)v_made;
uint64_t v_count = UINT64_C(1);
(void)v_count;
bool t17630 = v_colon.f_ok;
if (t17630) {
{
uint64_t t17633 = v_colon.f_next;
rpps_Step t17634 = rpp_type_at(v_t, t17633);
rpps_Step v_type_ = t17634;
(void)v_type_;
bool t17637 = v_type_.f_ok;
v_typed = t17637;
uint64_t t17640 = v_type_.f_next;
v_after = t17640;
uint64_t t17645 = v_colon.f_next;
uint64_t t17647 = v_type_.f_next;
rpps_Node t17648 = rpp_type_node(v_t, t17645, t17647);
rpps_Node item17649 = t17648;
rt_slice t17649 = rt_push(v_made, &item17649, sizeof item17649);
v_made = t17649;
v_count = UINT64_C(2);
}
}
rpps_Step t17658 = rpp_expect(v_t, v_after, UINT64_C(61));
rpps_Step v_sign = t17658;
(void)v_sign;
uint64_t t17662 = v_sign.f_next;
rpps_Parsed t17666 = rpp_binary(v_t, t17662, v_depth, UINT64_C(1), v_made);
rpps_Parsed v_value = t17666;
(void)v_value;
uint64_t t17670 = v_value.f_next;
rpps_Step t17672 = rpp_expect(v_t, t17670, UINT64_C(59));
rpps_Step v_semi = t17672;
(void)v_semi;
rpps_Kind t17681;
if (v_mutable) {
rpps_Kind t17677;
{
rpps_Kind t17676 = {.tag = rppv_Kind__LetMut};
t17677 = t17676;
}
t17681 = t17677;
} else {
rpps_Kind t17680;
{
rpps_Kind t17679 = {.tag = rppv_Kind__Let};
t17680 = t17679;
}
t17681 = t17680;
}
rpps_Kind v_kind = t17681;
(void)v_kind;
rt_slice t17684 = v_value.f_nodes;
rpps_Node t17689 = rpp_node(v_kind, v_t, v_start, v_count);
rpps_Node item17690 = t17689;
rt_slice t17690 = rt_push(t17684, &item17690, sizeof item17690);
rt_slice v_whole = t17690;
(void)v_whole;
bool t17693 = v_name.f_ok;
bool t17695 = t17693;
if (t17695) {
t17695 = v_typed;
}
bool t17698 = t17695;
if (t17698) {
bool t17697 = v_sign.f_ok;
t17698 = t17697;
}
bool t17701 = t17698;
if (t17701) {
bool t17700 = v_value.f_ok;
t17701 = t17700;
}
bool t17704 = t17701;
if (t17704) {
bool t17703 = v_semi.f_ok;
t17704 = t17703;
}
bool v_good = t17704;
(void)v_good;
uint64_t t17709 = v_semi.f_next;
rpps_Parsed t17715 = {.f_ok = v_good, .f_next = t17709, .f_nodes = v_whole, .f_unit = true, };
t17716 = t17715;
}
v_out = t17716;
goto go17564;
aft17564: ;
goto go17573;
aft17573: ;
return v_out;
}
rpps_Parsed rpp_assign_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17730 = (rt_num)v_t.len;
bool t17731 = (((rt_num)v_at) < t17730);
bool t17738 = t17731;
if (t17738) {
rt_num t17734 = (rt_num)v_t.len;
rt_num t17736 = rt_csub(t17734, ((rt_num)v_at), 4272);
bool t17737 = (((rt_num)UINT64_C(1)) < t17736);
t17738 = t17737;
}
bool t17742 = t17738;
if (t17742) {
bool t17741 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17742 = t17741;
}
if (!(t17742)) rt_fail(4272, "requires failed calling assign_statement");
goto skip17754;
go17754: {
rt_num t17746 = v_out.f_next;
bool t17747 = (((rt_num)v_at) <= t17746);
bool t17753 = t17747;
if (t17753) {
rt_num t17749 = v_out.f_next;
rt_num t17751 = (rt_num)v_t.len;
bool t17752 = (t17749 <= t17751);
t17753 = t17752;
}
if (!(t17753)) rt_fail(4273, "assign_statement broke its promise (ensures)");
goto aft17754;
}
skip17754: ;
goto skip17763;
go17763: {
bool t17756 = v_out.f_ok;
bool t17757 = !(t17756);
bool t17762 = t17757;
if (!t17762) {
rt_num t17760 = v_out.f_next;
bool t17761 = (((rt_num)v_at) < t17760);
t17762 = t17761;
}
if (!(t17762)) rt_fail(4274, "assign_statement broke its promise (ensures)");
goto aft17763;
}
skip17763: ;
if (0) {
rt_num t17769 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4276);
rt_num t17770 = rt_cmul(((rt_num)UINT64_C(100)), t17769, 4276);
rt_num t17772 = rt_cadd(t17770, ((rt_num)UINT64_C(30)), 4276);
}
rpps_Parsed t17813;
{
uint64_t t17777 = rt_add(v_at, UINT64_C(2), 4278);
rpps_Parsed t17781 = rpp_binary(v_t, t17777, v_depth, UINT64_C(1), v_nodes);
rpps_Parsed v_value = t17781;
(void)v_value;
uint64_t t17785 = v_value.f_next;
rpps_Step t17787 = rpp_expect(v_t, t17785, UINT64_C(59));
rpps_Step v_semi = t17787;
(void)v_semi;
rt_slice t17790 = v_value.f_nodes;
rpps_Kind t17792 = {.tag = rppv_Kind__Assign};
rpps_Node t17796 = rpp_node(t17792, v_t, v_at, UINT64_C(1));
rpps_Node item17797 = t17796;
rt_slice t17797 = rt_push(t17790, &item17797, sizeof item17797);
rt_slice v_made = t17797;
(void)v_made;
bool t17800 = v_value.f_ok;
bool t17803 = t17800;
if (t17803) {
bool t17802 = v_semi.f_ok;
t17803 = t17802;
}
uint64_t t17806 = v_semi.f_next;
rpps_Parsed t17812 = {.f_ok = t17803, .f_next = t17806, .f_nodes = v_made, .f_unit = true, };
t17813 = t17812;
}
v_out = t17813;
goto go17754;
aft17754: ;
goto go17763;
aft17763: ;
return v_out;
}
rpps_Parsed rpp_braced(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17827 = (rt_num)v_t.len;
bool t17828 = (((rt_num)v_at) <= t17827);
bool t17832 = t17828;
if (t17832) {
bool t17831 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17832 = t17831;
}
if (!(t17832)) rt_fail(4286, "requires failed calling braced");
goto skip17844;
go17844: {
rt_num t17836 = v_out.f_next;
bool t17837 = (((rt_num)v_at) <= t17836);
bool t17843 = t17837;
if (t17843) {
rt_num t17839 = v_out.f_next;
rt_num t17841 = (rt_num)v_t.len;
bool t17842 = (t17839 <= t17841);
t17843 = t17842;
}
if (!(t17843)) rt_fail(4287, "braced broke its promise (ensures)");
goto aft17844;
}
skip17844: ;
goto skip17853;
go17853: {
bool t17846 = v_out.f_ok;
bool t17847 = !(t17846);
bool t17852 = t17847;
if (!t17852) {
rt_num t17850 = v_out.f_next;
bool t17851 = (((rt_num)v_at) < t17850);
t17852 = t17851;
}
if (!(t17852)) rt_fail(4288, "braced broke its promise (ensures)");
goto aft17853;
}
skip17853: ;
if (0) {
rt_num t17859 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4290);
rt_num t17860 = rt_cmul(((rt_num)UINT64_C(100)), t17859, 4290);
rt_num t17862 = rt_cadd(t17860, ((rt_num)UINT64_C(20)), 4290);
}
rpps_Parsed t17903;
{
rpps_Step t17867 = rpp_expect(v_t, v_at, UINT64_C(123));
rpps_Step v_open = t17867;
(void)v_open;
uint64_t t17871 = v_open.f_next;
rpps_Parsed t17875 = rpp_binary(v_t, t17871, v_depth, UINT64_C(1), v_nodes);
rpps_Parsed v_value = t17875;
(void)v_value;
uint64_t t17879 = v_value.f_next;
rpps_Step t17881 = rpp_expect(v_t, t17879, UINT64_C(125));
rpps_Step v_close = t17881;
(void)v_close;
bool t17884 = v_open.f_ok;
bool t17887 = t17884;
if (t17887) {
bool t17886 = v_value.f_ok;
t17887 = t17886;
}
bool t17890 = t17887;
if (t17890) {
bool t17889 = v_close.f_ok;
t17890 = t17889;
}
bool v_good = t17890;
(void)v_good;
uint64_t t17895 = v_close.f_next;
rt_slice t17898 = v_value.f_nodes;
rpps_Parsed t17902 = {.f_ok = v_good, .f_next = t17895, .f_nodes = t17898, .f_unit = false, };
t17903 = t17902;
}
v_out = t17903;
goto go17844;
aft17844: ;
goto go17853;
aft17853: ;
return v_out;
}
rpps_Parsed rpp_while_statement(rt_slice v_t, uint64_t v_at, uint64_t v_depth, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t17917 = (rt_num)v_t.len;
bool t17918 = (((rt_num)v_at) < t17917);
bool t17922 = t17918;
if (t17922) {
bool t17921 = (((rt_num)v_depth) <= ((rt_num)UINT64_C(200)));
t17922 = t17921;
}
if (!(t17922)) rt_fail(4300, "requires failed calling while_statement");
goto skip17934;
go17934: {
rt_num t17926 = v_out.f_next;
bool t17927 = (((rt_num)v_at) <= t17926);
bool t17933 = t17927;
if (t17933) {
rt_num t17929 = v_out.f_next;
rt_num t17931 = (rt_num)v_t.len;
bool t17932 = (t17929 <= t17931);
t17933 = t17932;
}
if (!(t17933)) rt_fail(4301, "while_statement broke its promise (ensures)");
goto aft17934;
}
skip17934: ;
goto skip17943;
go17943: {
bool t17936 = v_out.f_ok;
bool t17937 = !(t17936);
bool t17942 = t17937;
if (!t17942) {
rt_num t17940 = v_out.f_next;
bool t17941 = (((rt_num)v_at) < t17940);
t17942 = t17941;
}
if (!(t17942)) rt_fail(4302, "while_statement broke its promise (ensures)");
goto aft17943;
}
skip17943: ;
if (0) {
rt_num t17949 = rt_csub(((rt_num)UINT64_C(200)), ((rt_num)v_depth), 4304);
rt_num t17950 = rt_cmul(((rt_num)UINT64_C(100)), t17949, 4304);
rt_num t17952 = rt_cadd(t17950, ((rt_num)UINT64_C(30)), 4304);
}
rpps_Parsed t18122;
{
uint64_t t17957 = rt_add(v_at, UINT64_C(1), 4306);
rpps_Parsed t17961 = rpp_binary(v_t, t17957, v_depth, UINT64_C(1), v_nodes);
rpps_Parsed v_test = t17961;
(void)v_test;
bool t17964 = v_test.f_ok;
bool v_ok = t17964;
(void)v_ok;
uint64_t t17967 = v_test.f_next;
uint64_t v_i = t17967;
(void)v_i;
rt_slice t17970 = v_test.f_nodes;
rt_slice v_made = t17970;
(void)v_made;
uint64_t v_count = UINT64_C(1);
(void)v_count;
bool v_more = true;
(void)v_more;
bool ran18079 = false;
rt_num was18079 = 0;
(void)ran18079;
(void)was18079;
int phase18079 = 0;
(void)phase18079;
for (;;) {
goto skip17978;
cond18079: {
bool t17978 = v_ok;
if (t17978) {
t17978 = v_more;
}
if (!(t17978)) break;
goto body18079;
}
skip17978: ;
goto skip17988;
go17988: {
rt_num t17980 = v_test.f_next;
bool t17982 = (t17980 <= ((rt_num)v_i));
bool t17987 = t17982;
if (t17987) {
rt_num t17985 = (rt_num)v_t.len;
bool t17986 = (((rt_num)v_i) <= t17985);
t17987 = t17986;
}
if (!(t17987)) rt_fail(4313, "loop invariant failed");
goto aft17988;
}
skip17988: ;
goto skip18000;
go18000: {
bool t17990 = !(v_ok);
bool t17999 = t17990;
if (!t17999) {
bool t17992 = v_test.f_ok;
bool t17998 = t17992;
if (t17998) {
rt_num t17996 = rt_csub(((rt_num)v_i), ((rt_num)v_at), 4314);
bool t17997 = (((rt_num)v_count) < t17996);
t17998 = t17997;
}
t17999 = t17998;
}
if (!(t17999)) rt_fail(4314, "loop invariant failed");
goto aft18000;
}
skip18000: ;
goto skip18014;
go18014: {
rt_num t18002 = (rt_num)v_t.len;
rt_num t18004 = rt_csub(t18002, ((rt_num)v_i), 4315);
rt_num t18012;
bool t18007 = v_ok;
if (t18007) {
t18007 = v_more;
}
if (t18007) {
rt_num t18009;
{
t18009 = ((rt_num)UINT64_C(1));
}
t18012 = t18009;
} else {
rt_num t18011;
{
t18011 = ((rt_num)UINT64_C(0));
}
t18012 = t18011;
}
rt_num t18013 = rt_cadd(t18004, t18012, 4315);
rt_num now18014 = t18013;
if (phase18079 == 1 && !(was18079 >= 0 && now18014 < was18079)) rt_fail(4312, "loop measure did not decrease");
was18079 = now18014;
if (phase18079 == 1) goto one18079;
goto two18079;
}
skip18014: ;
goto go17988;
aft17988: ;
goto go18000;
aft18000: ;
if (ran18079) { phase18079 = 1; goto go18014; } one18079: ;
goto cond18079;
body18079: ;
phase18079 = 2; goto go18014; two18079: ;
ran18079 = true;
{
uint64_t t18017 = rpp_peek(v_t, v_i);
uint64_t v_code = t18017;
(void)v_code;
bool t18021 = (v_code == UINT64_C(315));
bool t18025 = t18021;
if (!t18025) {
bool t18024 = (v_code == UINT64_C(316));
t18025 = t18024;
}
bool t18030 = t18025;
if (t18030) {
uint64_t t18028 = v_t.len;
bool t18029 = (v_i < t18028);
t18030 = t18029;
}
if (t18030) {
{
uint64_t t18034 = rt_add(v_i, UINT64_C(1), 4319);
rpps_Parsed t18037 = rpp_braced(v_t, t18034, v_depth, v_made);
rpps_Parsed v_clause = t18037;
(void)v_clause;
rpps_Kind t18048;
bool t18041 = (v_code == UINT64_C(315));
if (t18041) {
rpps_Kind t18044;
{
rpps_Kind t18043 = {.tag = rppv_Kind__Invariant};
t18044 = t18043;
}
t18048 = t18044;
} else {
rpps_Kind t18047;
{
rpps_Kind t18046 = {.tag = rppv_Kind__Decreases};
t18047 = t18046;
}
t18048 = t18047;
}
rpps_Kind v_kind = t18048;
(void)v_kind;
rt_slice t18051 = v_clause.f_nodes;
rpps_Node t18056 = rpp_node(v_kind, v_t, v_i, UINT64_C(1));
rpps_Node item18057 = t18056;
rt_slice t18057 = rt_push(t18051, &item18057, sizeof item18057);
v_made = t18057;
bool t18060 = v_clause.f_ok;
if (t18060) {
{
uint64_t t18063 = rt_add(v_count, UINT64_C(1), 4323);
v_count = t18063;
}
} else {
{
v_ok = false;
}
}
uint64_t t18071 = v_clause.f_next;
v_i = t18071;
}
} else {
{
v_more = false;
}
}
}
}
rpps_Parsed t18121;
bool t18084 = v_ok;
if (t18084) {
bool t18083 = (v_depth < UINT64_C(200));
t18084 = t18083;
}
if (t18084) {
rpps_Parsed t18116;
{
uint64_t t18089 = rt_add(v_depth, UINT64_C(1), 4333);
rpps_Parsed t18091 = rpp_block(v_t, v_i, t18089, v_made);
rpps_Parsed v_body = t18091;
(void)v_body;
rt_slice t18094 = v_body.f_nodes;
rpps_Kind t18096 = {.tag = rppv_Kind__While};
uint64_t t18101 = rt_add(v_count, UINT64_C(1), 4334);
rpps_Node t18102 = rpp_node(t18096, v_t, v_at, t18101);
rpps_Node item18103 = t18102;
rt_slice t18103 = rt_push(t18094, &item18103, sizeof item18103);
rt_slice v_whole = t18103;
(void)v_whole;
bool t18106 = v_body.f_ok;
uint64_t t18109 = v_body.f_next;
rpps_Parsed t18115 = {.f_ok = t18106, .f_next = t18109, .f_nodes = v_whole, .f_unit = true, };
t18116 = t18115;
}
t18121 = t18116;
} else {
rpps_Parsed t18120;
{
rpps_Parsed t18119 = rpp_fail(v_i, v_made);
t18120 = t18119;
}
t18121 = t18120;
}
t18122 = t18121;
}
v_out = t18122;
goto go17934;
aft17934: ;
goto go17943;
aft17943: ;
return v_out;
}
rpps_Parsed rpp_typed_name(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t18136 = (rt_num)v_t.len;
bool t18137 = (((rt_num)v_at) <= t18136);
if (!(t18137)) rt_fail(4345, "requires failed calling typed_name");
goto skip18149;
go18149: {
rt_num t18141 = v_out.f_next;
bool t18142 = (((rt_num)v_at) <= t18141);
bool t18148 = t18142;
if (t18148) {
rt_num t18144 = v_out.f_next;
rt_num t18146 = (rt_num)v_t.len;
bool t18147 = (t18144 <= t18146);
t18148 = t18147;
}
if (!(t18148)) rt_fail(4346, "typed_name broke its promise (ensures)");
goto aft18149;
}
skip18149: ;
goto skip18158;
go18158: {
bool t18151 = v_out.f_ok;
bool t18152 = !(t18151);
bool t18157 = t18152;
if (!t18157) {
rt_num t18155 = v_out.f_next;
bool t18156 = (((rt_num)v_at) < t18155);
t18157 = t18156;
}
if (!(t18157)) rt_fail(4347, "typed_name broke its promise (ensures)");
goto aft18158;
}
skip18158: ;
rpps_Parsed t18210;
{
rpps_Step t18163 = rpp_name_at(v_t, v_at);
rpps_Step v_name = t18163;
(void)v_name;
uint64_t t18167 = v_name.f_next;
rpps_Step t18169 = rpp_expect(v_t, t18167, UINT64_C(58));
rpps_Step v_colon = t18169;
(void)v_colon;
uint64_t t18173 = v_colon.f_next;
rpps_Step t18174 = rpp_type_at(v_t, t18173);
rpps_Step v_type_ = t18174;
(void)v_type_;
uint64_t t18179 = v_colon.f_next;
uint64_t t18181 = v_type_.f_next;
rpps_Node t18182 = rpp_type_node(v_t, t18179, t18181);
rpps_Node item18183 = t18182;
rt_slice t18183 = rt_push(v_nodes, &item18183, sizeof item18183);
rpps_Node t18188 = rpp_node(v_kind, v_t, v_at, UINT64_C(1));
rpps_Node item18189 = t18188;
rt_slice t18189 = rt_push(t18183, &item18189, sizeof item18189);
rt_slice v_made = t18189;
(void)v_made;
bool t18192 = v_name.f_ok;
bool t18195 = t18192;
if (t18195) {
bool t18194 = v_colon.f_ok;
t18195 = t18194;
}
bool t18198 = t18195;
if (t18198) {
bool t18197 = v_type_.f_ok;
t18198 = t18197;
}
bool v_good = t18198;
(void)v_good;
uint64_t t18203 = v_type_.f_next;
rpps_Parsed t18209 = {.f_ok = v_good, .f_next = t18203, .f_nodes = v_made, .f_unit = true, };
t18210 = t18209;
}
v_out = t18210;
goto go18149;
aft18149: ;
goto go18158;
aft18158: ;
return v_out;
}
rpps_Items rpp_members(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, uint64_t v_end, rt_slice v_nodes) {
rpps_Items v_out;
(void)v_out;
rt_num t18226 = (rt_num)v_t.len;
bool t18227 = (((rt_num)v_at) <= t18226);
if (!(t18227)) rt_fail(4360, "requires failed calling members");
goto skip18239;
go18239: {
rt_num t18231 = v_out.f_next;
bool t18232 = (((rt_num)v_at) <= t18231);
bool t18238 = t18232;
if (t18238) {
rt_num t18234 = v_out.f_next;
rt_num t18236 = (rt_num)v_t.len;
bool t18237 = (t18234 <= t18236);
t18238 = t18237;
}
if (!(t18238)) rt_fail(4361, "members broke its promise (ensures)");
goto aft18239;
}
skip18239: ;
goto skip18248;
go18248: {
bool t18241 = v_out.f_ok;
bool t18242 = !(t18241);
bool t18247 = t18242;
if (!t18247) {
rt_num t18245 = v_out.f_next;
bool t18246 = (((rt_num)v_at) < t18245);
t18247 = t18246;
}
if (!(t18247)) rt_fail(4362, "members broke its promise (ensures)");
goto aft18248;
}
skip18248: ;
goto skip18256;
go18256: {
rt_num t18250 = v_out.f_count;
rt_num t18252 = v_out.f_next;
rt_num t18254 = rt_csub(t18252, ((rt_num)v_at), 4363);
bool t18255 = (t18250 <= t18254);
if (!(t18255)) rt_fail(4363, "members broke its promise (ensures)");
goto aft18256;
}
skip18256: ;
rpps_Items t18400;
{
bool v_ok = true;
(void)v_ok;
bool v_more = true;
(void)v_more;
uint64_t v_i = v_at;
(void)v_i;
uint64_t v_count = UINT64_C(0);
(void)v_count;
rt_slice v_made = v_nodes;
(void)v_made;
bool ran18390 = false;
rt_num was18390 = 0;
(void)ran18390;
(void)was18390;
int phase18390 = 0;
(void)phase18390;
for (;;) {
goto skip18271;
cond18390: {
bool t18271 = v_ok;
if (t18271) {
t18271 = v_more;
}
if (!(t18271)) break;
goto body18390;
}
skip18271: ;
goto skip18286;
go18286: {
bool t18274 = (((rt_num)v_at) <= ((rt_num)v_i));
bool t18279 = t18274;
if (t18279) {
rt_num t18277 = (rt_num)v_t.len;
bool t18278 = (((rt_num)v_i) <= t18277);
t18279 = t18278;
}
bool t18285 = t18279;
if (t18285) {
rt_num t18283 = rt_csub(((rt_num)v_i), ((rt_num)v_at), 4372);
bool t18284 = (((rt_num)v_count) <= t18283);
t18285 = t18284;
}
if (!(t18285)) rt_fail(4372, "loop invariant failed");
goto aft18286;
}
skip18286: ;
goto skip18295;
go18295: {
bool t18288 = !(v_ok);
bool t18290 = t18288;
if (!t18290) {
t18290 = v_more;
}
bool t18294 = t18290;
if (!t18294) {
bool t18293 = (((rt_num)v_at) < ((rt_num)v_i));
t18294 = t18293;
}
if (!(t18294)) rt_fail(4373, "loop invariant failed");
goto aft18295;
}
skip18295: ;
goto skip18309;
go18309: {
rt_num t18297 = (rt_num)v_t.len;
rt_num t18299 = rt_csub(t18297, ((rt_num)v_i), 4374);
rt_num t18307;
bool t18302 = v_ok;
if (t18302) {
t18302 = v_more;
}
if (t18302) {
rt_num t18304;
{
t18304 = ((rt_num)UINT64_C(1));
}
t18307 = t18304;
} else {
rt_num t18306;
{
t18306 = ((rt_num)UINT64_C(0));
}
t18307 = t18306;
}
rt_num t18308 = rt_cadd(t18299, t18307, 4374);
rt_num now18309 = t18308;
if (phase18390 == 1 && !(was18390 >= 0 && now18309 < was18390)) rt_fail(4371, "loop measure did not decrease");
was18390 = now18309;
if (phase18390 == 1) goto one18390;
goto two18390;
}
skip18309: ;
goto go18286;
aft18286: ;
goto go18295;
aft18295: ;
if (ran18390) { phase18390 = 1; goto go18309; } one18390: ;
goto cond18390;
body18390: ;
phase18390 = 2; goto go18309; two18390: ;
ran18390 = true;
{
uint64_t t18312 = rpp_peek(v_t, v_i);
bool t18314 = (t18312 == v_end);
bool t18319 = t18314;
if (t18319) {
uint64_t t18317 = v_t.len;
bool t18318 = (v_i < t18317);
t18319 = t18318;
}
if (t18319) {
{
uint64_t t18322 = rt_add(v_i, UINT64_C(1), 4377);
v_i = t18322;
v_more = false;
}
} else {
{
rpps_Parsed t18331 = rpp_member(v_t, v_i, v_kind, v_made);
rpps_Parsed v_one = t18331;
(void)v_one;
rt_slice t18334 = v_one.f_nodes;
v_made = t18334;
uint64_t t18338 = v_one.f_next;
rpps_Step t18340 = rpp_expect(v_t, t18338, UINT64_C(44));
rpps_Step v_comma = t18340;
(void)v_comma;
uint64_t t18344 = v_one.f_next;
rpps_Step t18346 = rpp_expect(v_t, t18344, v_end);
rpps_Step v_close = t18346;
(void)v_close;
bool t18349 = v_one.f_ok;
bool t18352 = t18349;
if (t18352) {
bool t18351 = v_comma.f_ok;
t18352 = t18351;
}
if (t18352) {
{
uint64_t t18354 = v_comma.f_next;
v_i = t18354;
uint64_t t18358 = rt_add(v_count, UINT64_C(1), 4386);
v_count = t18358;
}
} else {
{
bool t18362 = v_one.f_ok;
bool t18365 = t18362;
if (t18365) {
bool t18364 = v_close.f_ok;
t18365 = t18364;
}
if (t18365) {
{
uint64_t t18367 = v_close.f_next;
v_i = t18367;
uint64_t t18371 = rt_add(v_count, UINT64_C(1), 4389);
v_count = t18371;
v_more = false;
}
} else {
{
v_ok = false;
uint64_t t18379 = v_one.f_next;
v_i = t18379;
v_count = UINT64_C(0);
}
}
}
}
}
}
}
}
rpps_Items t18399 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_made, .f_count = v_count, };
t18400 = t18399;
}
v_out = t18400;
goto go18239;
aft18239: ;
goto go18248;
aft18248: ;
goto go18256;
aft18256: ;
return v_out;
}
rpps_Parsed rpp_member(rt_slice v_t, uint64_t v_at, rpps_Kind v_kind, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t18414 = (rt_num)v_t.len;
bool t18415 = (((rt_num)v_at) <= t18414);
if (!(t18415)) rt_fail(4403, "requires failed calling member");
goto skip18427;
go18427: {
rt_num t18419 = v_out.f_next;
bool t18420 = (((rt_num)v_at) <= t18419);
bool t18426 = t18420;
if (t18426) {
rt_num t18422 = v_out.f_next;
rt_num t18424 = (rt_num)v_t.len;
bool t18425 = (t18422 <= t18424);
t18426 = t18425;
}
if (!(t18426)) rt_fail(4404, "member broke its promise (ensures)");
goto aft18427;
}
skip18427: ;
goto skip18436;
go18436: {
bool t18429 = v_out.f_ok;
bool t18430 = !(t18429);
bool t18435 = t18430;
if (!t18435) {
rt_num t18433 = v_out.f_next;
bool t18434 = (((rt_num)v_at) < t18433);
t18435 = t18434;
}
if (!(t18435)) rt_fail(4405, "member broke its promise (ensures)");
goto aft18436;
}
skip18436: ;
rpps_Parsed t18540;
{
rpps_Parsed t18539;
if (v_kind.tag == rppv_Kind__VariantDecl) {
rpps_Parsed t18530;
{
rpps_Step t18443 = rpp_name_at(v_t, v_at);
rpps_Step v_name = t18443;
(void)v_name;
rpps_Parsed t18529;
uint64_t t18447 = v_name.f_next;
uint64_t t18448 = rpp_peek(v_t, t18447);
bool t18450 = (t18448 == UINT64_C(40));
bool t18456 = t18450;
if (t18456) {
uint64_t t18452 = v_name.f_next;
uint64_t t18454 = v_t.len;
bool t18455 = (t18452 < t18454);
t18456 = t18455;
}
if (t18456) {
rpps_Parsed t18508;
{
uint64_t t18459 = v_name.f_next;
uint64_t t18461 = rt_add(t18459, UINT64_C(1), 4412);
rpps_Step t18462 = rpp_type_at(v_t, t18461);
rpps_Step v_type_ = t18462;
(void)v_type_;
uint64_t t18466 = v_type_.f_next;
rpps_Step t18468 = rpp_expect(v_t, t18466, UINT64_C(41));
rpps_Step v_close = t18468;
(void)v_close;
uint64_t t18473 = v_name.f_next;
uint64_t t18475 = rt_add(t18473, UINT64_C(1), 4414);
uint64_t t18477 = v_type_.f_next;
rpps_Node t18478 = rpp_type_node(v_t, t18475, t18477);
rpps_Node item18479 = t18478;
rt_slice t18479 = rt_push(v_nodes, &item18479, sizeof item18479);
rt_slice v_inner = t18479;
(void)v_inner;
rpps_Node t18486 = rpp_node(v_kind, v_t, v_at, UINT64_C(1));
rpps_Node item18487 = t18486;
rt_slice t18487 = rt_push(v_inner, &item18487, sizeof item18487);
rt_slice v_made = t18487;
(void)v_made;
bool t18490 = v_name.f_ok;
bool t18493 = t18490;
if (t18493) {
bool t18492 = v_type_.f_ok;
t18493 = t18492;
}
bool t18496 = t18493;
if (t18496) {
bool t18495 = v_close.f_ok;
t18496 = t18495;
}
bool v_good = t18496;
(void)v_good;
uint64_t t18501 = v_close.f_next;
rpps_Parsed t18507 = {.f_ok = v_good, .f_next = t18501, .f_nodes = v_made, .f_unit = true, };
t18508 = t18507;
}
t18529 = t18508;
} else {
rpps_Parsed t18528;
{
rpps_Node t18514 = rpp_node(v_kind, v_t, v_at, UINT64_C(0));
rpps_Node item18515 = t18514;
rt_slice t18515 = rt_push(v_nodes, &item18515, sizeof item18515);
rt_slice v_made = t18515;
(void)v_made;
bool t18518 = v_name.f_ok;
uint64_t t18521 = v_name.f_next;
rpps_Parsed t18527 = {.f_ok = t18518, .f_next = t18521, .f_nodes = v_made, .f_unit = true, };
t18528 = t18527;
}
t18529 = t18528;
}
t18530 = t18529;
}
t18539 = t18530;
} else {
rpps_Parsed t18537;
{
rpps_Parsed t18536 = rpp_typed_name(v_t, v_at, v_kind, v_nodes);
t18537 = t18536;
}
t18539 = t18537;
}
t18540 = t18539;
}
v_out = t18540;
goto go18427;
aft18427: ;
goto go18436;
aft18436: ;
return v_out;
}
rpps_Parsed rpp_type_declaration(rt_slice v_t, uint64_t v_at, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t18552 = (rt_num)v_t.len;
bool t18553 = (((rt_num)v_at) < t18552);
if (!(t18553)) rt_fail(4429, "requires failed calling type_declaration");
goto skip18565;
go18565: {
rt_num t18557 = v_out.f_next;
bool t18558 = (((rt_num)v_at) <= t18557);
bool t18564 = t18558;
if (t18564) {
rt_num t18560 = v_out.f_next;
rt_num t18562 = (rt_num)v_t.len;
bool t18563 = (t18560 <= t18562);
t18564 = t18563;
}
if (!(t18564)) rt_fail(4430, "type_declaration broke its promise (ensures)");
goto aft18565;
}
skip18565: ;
goto skip18574;
go18574: {
bool t18567 = v_out.f_ok;
bool t18568 = !(t18567);
bool t18573 = t18568;
if (!t18573) {
rt_num t18571 = v_out.f_next;
bool t18572 = (((rt_num)v_at) < t18571);
t18573 = t18572;
}
if (!(t18573)) rt_fail(4431, "type_declaration broke its promise (ensures)");
goto aft18574;
}
skip18574: ;
rpps_Parsed t18652;
{
uint64_t t18579 = rpp_peek(v_t, v_at);
bool t18581 = (t18579 == UINT64_C(302));
bool v_is_struct = t18581;
(void)v_is_struct;
rpps_Kind t18590;
if (v_is_struct) {
rpps_Kind t18586;
{
rpps_Kind t18585 = {.tag = rppv_Kind__StructDecl};
t18586 = t18585;
}
t18590 = t18586;
} else {
rpps_Kind t18589;
{
rpps_Kind t18588 = {.tag = rppv_Kind__EnumDecl};
t18589 = t18588;
}
t18590 = t18589;
}
rpps_Kind v_kind = t18590;
(void)v_kind;
rpps_Kind t18599;
if (v_is_struct) {
rpps_Kind t18595;
{
rpps_Kind t18594 = {.tag = rppv_Kind__FieldDecl};
t18595 = t18594;
}
t18599 = t18595;
} else {
rpps_Kind t18598;
{
rpps_Kind t18597 = {.tag = rppv_Kind__VariantDecl};
t18598 = t18597;
}
t18599 = t18598;
}
rpps_Kind v_part = t18599;
(void)v_part;
uint64_t t18604 = rt_add(v_at, UINT64_C(1), 4437);
rpps_Step t18605 = rpp_name_at(v_t, t18604);
rpps_Step v_name = t18605;
(void)v_name;
uint64_t t18609 = v_name.f_next;
rpps_Step t18611 = rpp_expect(v_t, t18609, UINT64_C(123));
rpps_Step v_open = t18611;
(void)v_open;
uint64_t t18615 = v_open.f_next;
rpps_Items t18619 = rpp_members(v_t, t18615, v_part, UINT64_C(125), v_nodes);
rpps_Items v_inside = t18619;
(void)v_inside;
rt_slice t18622 = v_inside.f_nodes;
uint64_t t18627 = rt_add(v_at, UINT64_C(1), 4440);
uint64_t t18629 = v_inside.f_count;
rpps_Node t18630 = rpp_node(v_kind, v_t, t18627, t18629);
rpps_Node item18631 = t18630;
rt_slice t18631 = rt_push(t18622, &item18631, sizeof item18631);
rt_slice v_made = t18631;
(void)v_made;
bool t18634 = v_name.f_ok;
bool t18637 = t18634;
if (t18637) {
bool t18636 = v_open.f_ok;
t18637 = t18636;
}
bool t18640 = t18637;
if (t18640) {
bool t18639 = v_inside.f_ok;
t18640 = t18639;
}
bool v_good = t18640;
(void)v_good;
uint64_t t18645 = v_inside.f_next;
rpps_Parsed t18651 = {.f_ok = v_good, .f_next = t18645, .f_nodes = v_made, .f_unit = true, };
t18652 = t18651;
}
v_out = t18652;
goto go18565;
aft18565: ;
goto go18574;
aft18574: ;
return v_out;
}
rpps_Items rpp_effect_names(rt_slice v_t, uint64_t v_at, rt_slice v_nodes) {
rpps_Items v_out;
(void)v_out;
rt_num t18664 = (rt_num)v_t.len;
bool t18665 = (((rt_num)v_at) <= t18664);
if (!(t18665)) rt_fail(4447, "requires failed calling effect_names");
goto skip18677;
go18677: {
rt_num t18669 = v_out.f_next;
bool t18670 = (((rt_num)v_at) <= t18669);
bool t18676 = t18670;
if (t18676) {
rt_num t18672 = v_out.f_next;
rt_num t18674 = (rt_num)v_t.len;
bool t18675 = (t18672 <= t18674);
t18676 = t18675;
}
if (!(t18676)) rt_fail(4448, "effect_names broke its promise (ensures)");
goto aft18677;
}
skip18677: ;
goto skip18686;
go18686: {
bool t18679 = v_out.f_ok;
bool t18680 = !(t18679);
bool t18685 = t18680;
if (!t18685) {
rt_num t18683 = v_out.f_next;
bool t18684 = (((rt_num)v_at) < t18683);
t18685 = t18684;
}
if (!(t18685)) rt_fail(4449, "effect_names broke its promise (ensures)");
goto aft18686;
}
skip18686: ;
rpps_Items t18835;
{
rpps_Step t18692 = rpp_expect(v_t, v_at, UINT64_C(123));
rpps_Step v_open = t18692;
(void)v_open;
bool t18695 = v_open.f_ok;
bool v_ok = t18695;
(void)v_ok;
bool v_more = true;
(void)v_more;
uint64_t t18700 = v_open.f_next;
uint64_t v_i = t18700;
(void)v_i;
uint64_t v_count = UINT64_C(0);
(void)v_count;
rt_slice v_made = v_nodes;
(void)v_made;
bool ran18825 = false;
rt_num was18825 = 0;
(void)ran18825;
(void)was18825;
int phase18825 = 0;
(void)phase18825;
for (;;) {
goto skip18708;
cond18825: {
bool t18708 = v_ok;
if (t18708) {
t18708 = v_more;
}
if (!(t18708)) break;
goto body18825;
}
skip18708: ;
goto skip18725;
go18725: {
rt_num t18710 = v_open.f_next;
bool t18712 = (t18710 <= ((rt_num)v_i));
bool t18717 = t18712;
if (t18717) {
rt_num t18715 = (rt_num)v_t.len;
bool t18716 = (((rt_num)v_i) <= t18715);
t18717 = t18716;
}
bool t18724 = t18717;
if (t18724) {
rt_num t18721 = v_open.f_next;
rt_num t18722 = rt_csub(((rt_num)v_i), t18721, 4459);
bool t18723 = (((rt_num)v_count) <= t18722);
t18724 = t18723;
}
if (!(t18724)) rt_fail(4459, "loop invariant failed");
goto aft18725;
}
skip18725: ;
goto skip18731;
go18731: {
bool t18727 = !(v_ok);
bool t18730 = t18727;
if (!t18730) {
bool t18729 = v_open.f_ok;
t18730 = t18729;
}
if (!(t18730)) rt_fail(4460, "loop invariant failed");
goto aft18731;
}
skip18731: ;
goto skip18745;
go18745: {
rt_num t18733 = (rt_num)v_t.len;
rt_num t18735 = rt_csub(t18733, ((rt_num)v_i), 4461);
rt_num t18743;
bool t18738 = v_ok;
if (t18738) {
t18738 = v_more;
}
if (t18738) {
rt_num t18740;
{
t18740 = ((rt_num)UINT64_C(1));
}
t18743 = t18740;
} else {
rt_num t18742;
{
t18742 = ((rt_num)UINT64_C(0));
}
t18743 = t18742;
}
rt_num t18744 = rt_cadd(t18735, t18743, 4461);
rt_num now18745 = t18744;
if (phase18825 == 1 && !(was18825 >= 0 && now18745 < was18825)) rt_fail(4458, "loop measure did not decrease");
was18825 = now18745;
if (phase18825 == 1) goto one18825;
goto two18825;
}
skip18745: ;
goto go18725;
aft18725: ;
goto go18731;
aft18731: ;
if (ran18825) { phase18825 = 1; goto go18745; } one18825: ;
goto cond18825;
body18825: ;
phase18825 = 2; goto go18745; two18825: ;
ran18825 = true;
{
uint64_t t18748 = rpp_peek(v_t, v_i);
bool t18750 = (t18748 == UINT64_C(125));
bool t18755 = t18750;
if (t18755) {
uint64_t t18753 = v_t.len;
bool t18754 = (v_i < t18753);
t18755 = t18754;
}
if (t18755) {
{
uint64_t t18758 = rt_add(v_i, UINT64_C(1), 4464);
v_i = t18758;
v_more = false;
}
} else {
{
rpps_Step t18765 = rpp_name_at(v_t, v_i);
rpps_Step v_name = t18765;
(void)v_name;
rpps_Kind t18769 = {.tag = rppv_Kind__Name};
rpps_Node t18773 = rpp_node(t18769, v_t, v_i, UINT64_C(0));
rpps_Node item18774 = t18773;
rt_slice t18774 = rt_push(v_made, &item18774, sizeof item18774);
v_made = t18774;
uint64_t t18778 = v_name.f_next;
rpps_Step t18780 = rpp_expect(v_t, t18778, UINT64_C(44));
rpps_Step v_comma = t18780;
(void)v_comma;
uint64_t t18784 = v_name.f_next;
rpps_Step t18786 = rpp_expect(v_t, t18784, UINT64_C(125));
rpps_Step v_close = t18786;
(void)v_close;
bool t18789 = v_name.f_ok;
bool t18792 = t18789;
if (t18792) {
bool t18791 = v_comma.f_ok;
t18792 = t18791;
}
if (t18792) {
{
uint64_t t18794 = v_comma.f_next;
v_i = t18794;
uint64_t t18798 = rt_add(v_count, UINT64_C(1), 4473);
v_count = t18798;
}
} else {
{
bool t18802 = v_name.f_ok;
bool t18805 = t18802;
if (t18805) {
bool t18804 = v_close.f_ok;
t18805 = t18804;
}
if (t18805) {
{
uint64_t t18807 = v_close.f_next;
v_i = t18807;
uint64_t t18811 = rt_add(v_count, UINT64_C(1), 4476);
v_count = t18811;
v_more = false;
}
} else {
{
v_ok = false;
}
}
}
}
}
}
}
}
rpps_Items t18834 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_made, .f_count = v_count, };
t18835 = t18834;
}
v_out = t18835;
goto go18677;
aft18677: ;
goto go18686;
aft18686: ;
return v_out;
}
rpps_Items rpp_clauses(rt_slice v_t, uint64_t v_at, rt_slice v_nodes) {
rpps_Items v_out;
(void)v_out;
rt_num t18847 = (rt_num)v_t.len;
bool t18848 = (((rt_num)v_at) <= t18847);
if (!(t18848)) rt_fail(4488, "requires failed calling clauses");
goto skip18860;
go18860: {
rt_num t18852 = v_out.f_next;
bool t18853 = (((rt_num)v_at) <= t18852);
bool t18859 = t18853;
if (t18859) {
rt_num t18855 = v_out.f_next;
rt_num t18857 = (rt_num)v_t.len;
bool t18858 = (t18855 <= t18857);
t18859 = t18858;
}
if (!(t18859)) rt_fail(4489, "clauses broke its promise (ensures)");
goto aft18860;
}
skip18860: ;
goto skip18868;
go18868: {
rt_num t18862 = v_out.f_count;
rt_num t18864 = v_out.f_next;
rt_num t18866 = rt_csub(t18864, ((rt_num)v_at), 4490);
bool t18867 = (t18862 <= t18866);
if (!(t18867)) rt_fail(4490, "clauses broke its promise (ensures)");
goto aft18868;
}
skip18868: ;
rpps_Items t19042;
{
bool v_ok = true;
(void)v_ok;
bool v_more = true;
(void)v_more;
uint64_t v_i = v_at;
(void)v_i;
uint64_t v_count = UINT64_C(0);
(void)v_count;
rt_slice v_made = v_nodes;
(void)v_made;
bool ran19032 = false;
rt_num was19032 = 0;
(void)ran19032;
(void)was19032;
int phase19032 = 0;
(void)phase19032;
for (;;) {
goto skip18883;
cond19032: {
bool t18883 = v_ok;
if (t18883) {
t18883 = v_more;
}
if (!(t18883)) break;
goto body19032;
}
skip18883: ;
goto skip18898;
go18898: {
bool t18886 = (((rt_num)v_at) <= ((rt_num)v_i));
bool t18891 = t18886;
if (t18891) {
rt_num t18889 = (rt_num)v_t.len;
bool t18890 = (((rt_num)v_i) <= t18889);
t18891 = t18890;
}
bool t18897 = t18891;
if (t18897) {
rt_num t18895 = rt_csub(((rt_num)v_i), ((rt_num)v_at), 4499);
bool t18896 = (((rt_num)v_count) <= t18895);
t18897 = t18896;
}
if (!(t18897)) rt_fail(4499, "loop invariant failed");
goto aft18898;
}
skip18898: ;
goto skip18912;
go18912: {
rt_num t18900 = (rt_num)v_t.len;
rt_num t18902 = rt_csub(t18900, ((rt_num)v_i), 4500);
rt_num t18910;
bool t18905 = v_ok;
if (t18905) {
t18905 = v_more;
}
if (t18905) {
rt_num t18907;
{
t18907 = ((rt_num)UINT64_C(1));
}
t18910 = t18907;
} else {
rt_num t18909;
{
t18909 = ((rt_num)UINT64_C(0));
}
t18910 = t18909;
}
rt_num t18911 = rt_cadd(t18902, t18910, 4500);
rt_num now18912 = t18911;
if (phase19032 == 1 && !(was19032 >= 0 && now18912 < was19032)) rt_fail(4498, "loop measure did not decrease");
was19032 = now18912;
if (phase19032 == 1) goto one19032;
goto two19032;
}
skip18912: ;
goto go18898;
aft18898: ;
if (ran19032) { phase19032 = 1; goto go18912; } one19032: ;
goto cond19032;
body19032: ;
phase19032 = 2; goto go18912; two19032: ;
ran19032 = true;
{
uint64_t t18915 = rpp_peek(v_t, v_i);
uint64_t v_code = t18915;
(void)v_code;
bool t18919 = (v_code == UINT64_C(312));
bool t18923 = t18919;
if (!t18923) {
bool t18922 = (v_code == UINT64_C(313));
t18923 = t18922;
}
bool t18927 = t18923;
if (!t18927) {
bool t18926 = (v_code == UINT64_C(316));
t18927 = t18926;
}
bool t18932 = t18927;
if (t18932) {
uint64_t t18930 = v_t.len;
bool t18931 = (v_i < t18930);
t18932 = t18931;
}
if (t18932) {
{
uint64_t t18936 = rt_add(v_i, UINT64_C(1), 4504);
rpps_Parsed t18939 = rpp_braced(v_t, t18936, UINT64_C(0), v_made);
rpps_Parsed v_clause = t18939;
(void)v_clause;
rpps_Kind t18958;
bool t18943 = (v_code == UINT64_C(312));
if (t18943) {
rpps_Kind t18946;
{
rpps_Kind t18945 = {.tag = rppv_Kind__Requires};
t18946 = t18945;
}
t18958 = t18946;
} else {
rpps_Kind t18957;
{
rpps_Kind t18956;
bool t18949 = (v_code == UINT64_C(313));
if (t18949) {
rpps_Kind t18952;
{
rpps_Kind t18951 = {.tag = rppv_Kind__Ensures};
t18952 = t18951;
}
t18956 = t18952;
} else {
rpps_Kind t18955;
{
rpps_Kind t18954 = {.tag = rppv_Kind__Decreases};
t18955 = t18954;
}
t18956 = t18955;
}
t18957 = t18956;
}
t18958 = t18957;
}
rpps_Kind v_kind = t18958;
(void)v_kind;
rt_slice t18961 = v_clause.f_nodes;
rpps_Node t18966 = rpp_node(v_kind, v_t, v_i, UINT64_C(1));
rpps_Node item18967 = t18966;
rt_slice t18967 = rt_push(t18961, &item18967, sizeof item18967);
v_made = t18967;
bool t18970 = v_clause.f_ok;
if (t18970) {
{
uint64_t t18972 = v_clause.f_next;
v_i = t18972;
uint64_t t18976 = rt_add(v_count, UINT64_C(1), 4515);
v_count = t18976;
}
} else {
{
v_ok = false;
}
}
}
} else {
{
bool t18986 = (v_code == UINT64_C(314));
bool t18991 = t18986;
if (t18991) {
uint64_t t18989 = v_t.len;
bool t18990 = (v_i < t18989);
t18991 = t18990;
}
if (t18991) {
{
uint64_t t18995 = rt_add(v_i, UINT64_C(1), 4520);
rpps_Items t18997 = rpp_effect_names(v_t, t18995, v_made);
rpps_Items v_names = t18997;
(void)v_names;
rt_slice t19000 = v_names.f_nodes;
rpps_Kind t19002 = {.tag = rppv_Kind__Effects};
uint64_t t19006 = v_names.f_count;
rpps_Node t19007 = rpp_node(t19002, v_t, v_i, t19006);
rpps_Node item19008 = t19007;
rt_slice t19008 = rt_push(t19000, &item19008, sizeof item19008);
v_made = t19008;
bool t19011 = v_names.f_ok;
if (t19011) {
{
uint64_t t19013 = v_names.f_next;
v_i = t19013;
uint64_t t19017 = rt_add(v_count, UINT64_C(1), 4524);
v_count = t19017;
}
} else {
{
v_ok = false;
}
}
}
} else {
{
v_more = false;
}
}
}
}
}
}
rpps_Items t19041 = {.f_ok = v_ok, .f_next = v_i, .f_nodes = v_made, .f_count = v_count, };
t19042 = t19041;
}
v_out = t19042;
goto go18860;
aft18860: ;
goto go18868;
aft18868: ;
return v_out;
}
rpps_Parsed rpp_function(rt_slice v_t, uint64_t v_at, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t19054 = (rt_num)v_t.len;
bool t19055 = (((rt_num)v_at) < t19054);
if (!(t19055)) rt_fail(4536, "requires failed calling function");
goto skip19067;
go19067: {
rt_num t19059 = v_out.f_next;
bool t19060 = (((rt_num)v_at) <= t19059);
bool t19066 = t19060;
if (t19066) {
rt_num t19062 = v_out.f_next;
rt_num t19064 = (rt_num)v_t.len;
bool t19065 = (t19062 <= t19064);
t19066 = t19065;
}
if (!(t19066)) rt_fail(4537, "function broke its promise (ensures)");
goto aft19067;
}
skip19067: ;
goto skip19076;
go19076: {
bool t19069 = v_out.f_ok;
bool t19070 = !(t19069);
bool t19075 = t19070;
if (!t19075) {
rt_num t19073 = v_out.f_next;
bool t19074 = (((rt_num)v_at) < t19073);
t19075 = t19074;
}
if (!(t19075)) rt_fail(4538, "function broke its promise (ensures)");
goto aft19076;
}
skip19076: ;
rpps_Parsed t19267;
{
uint64_t t19081 = rpp_peek(v_t, v_at);
bool t19083 = (t19081 == UINT64_C(301));
bool v_external = t19083;
(void)v_external;
uint64_t t19092;
if (v_external) {
uint64_t t19089;
{
uint64_t t19088 = rt_add(v_at, UINT64_C(1), 4542);
t19089 = t19088;
}
t19092 = t19089;
} else {
uint64_t t19091;
{
t19091 = v_at;
}
t19092 = t19091;
}
uint64_t v_keyword_at = t19092;
(void)v_keyword_at;
rpps_Step t19097 = rpp_expect(v_t, v_keyword_at, UINT64_C(300));
rpps_Step v_word = t19097;
(void)v_word;
uint64_t t19101 = v_word.f_next;
rpps_Step t19102 = rpp_name_at(v_t, t19101);
rpps_Step v_name = t19102;
(void)v_name;
uint64_t t19106 = v_name.f_next;
rpps_Step t19108 = rpp_expect(v_t, t19106, UINT64_C(40));
rpps_Step v_open = t19108;
(void)v_open;
uint64_t t19112 = v_open.f_next;
rpps_Kind t19114 = {.tag = rppv_Kind__Param};
rpps_Items t19117 = rpp_members(v_t, t19112, t19114, UINT64_C(41), v_nodes);
rpps_Items v_params = t19117;
(void)v_params;
uint64_t t19121 = v_params.f_next;
rpps_Step t19123 = rpp_expect(v_t, t19121, UINT64_C(401));
rpps_Step v_arrow = t19123;
(void)v_arrow;
uint64_t t19127 = v_arrow.f_next;
rpps_Step t19129 = rpp_expect(v_t, t19127, UINT64_C(40));
rpps_Step v_paren = t19129;
(void)v_paren;
uint64_t t19133 = v_paren.f_next;
rpps_Kind t19135 = {.tag = rppv_Kind__Result};
rt_slice t19137 = v_params.f_nodes;
rpps_Parsed t19138 = rpp_typed_name(v_t, t19133, t19135, t19137);
rpps_Parsed v_result = t19138;
(void)v_result;
uint64_t t19142 = v_result.f_next;
rpps_Step t19144 = rpp_expect(v_t, t19142, UINT64_C(41));
rpps_Step v_close = t19144;
(void)v_close;
uint64_t t19148 = v_close.f_next;
rt_slice t19150 = v_result.f_nodes;
rpps_Items t19151 = rpp_clauses(v_t, t19148, t19150);
rpps_Items v_rest = t19151;
(void)v_rest;
bool t19154 = v_word.f_ok;
bool t19157 = t19154;
if (t19157) {
bool t19156 = v_name.f_ok;
t19157 = t19156;
}
bool t19160 = t19157;
if (t19160) {
bool t19159 = v_open.f_ok;
t19160 = t19159;
}
bool t19163 = t19160;
if (t19163) {
bool t19162 = v_params.f_ok;
t19163 = t19162;
}
bool t19166 = t19163;
if (t19166) {
bool t19165 = v_arrow.f_ok;
t19166 = t19165;
}
bool t19169 = t19166;
if (t19169) {
bool t19168 = v_paren.f_ok;
t19169 = t19168;
}
bool t19172 = t19169;
if (t19172) {
bool t19171 = v_result.f_ok;
t19172 = t19171;
}
bool t19175 = t19172;
if (t19175) {
bool t19174 = v_close.f_ok;
t19175 = t19174;
}
bool t19178 = t19175;
if (t19178) {
bool t19177 = v_rest.f_ok;
t19178 = t19177;
}
bool v_header = t19178;
(void)v_header;
rpps_Kind t19187;
if (v_external) {
rpps_Kind t19183;
{
rpps_Kind t19182 = {.tag = rppv_Kind__Extern};
t19183 = t19182;
}
t19187 = t19183;
} else {
rpps_Kind t19186;
{
rpps_Kind t19185 = {.tag = rppv_Kind__Function};
t19186 = t19185;
}
t19187 = t19186;
}
rpps_Kind v_kind = t19187;
(void)v_kind;
bool v_good = false;
(void)v_good;
uint64_t t19192 = v_rest.f_next;
uint64_t v_end = t19192;
(void)v_end;
rt_slice t19195 = v_rest.f_nodes;
rt_slice v_made = t19195;
(void)v_made;
if (v_header) {
{
uint64_t t19199 = v_params.f_count;
uint64_t t19201 = rt_add(t19199, UINT64_C(1), 4559);
uint64_t t19203 = v_rest.f_count;
uint64_t t19204 = rt_add(t19201, t19203, 4559);
uint64_t v_count = t19204;
(void)v_count;
if (v_external) {
{
uint64_t t19209 = v_rest.f_next;
rpps_Step t19211 = rpp_expect(v_t, t19209, UINT64_C(59));
rpps_Step v_semi = t19211;
(void)v_semi;
uint64_t t19214 = v_semi.f_next;
v_end = t19214;
bool t19217 = v_semi.f_ok;
v_good = t19217;
uint64_t t19223 = v_word.f_next;
rpps_Node t19225 = rpp_node(v_kind, v_t, t19223, v_count);
rpps_Node item19226 = t19225;
rt_slice t19226 = rt_push(v_made, &item19226, sizeof item19226);
v_made = t19226;
}
} else {
{
uint64_t t19231 = v_rest.f_next;
rpps_Parsed t19234 = rpp_block(v_t, t19231, UINT64_C(0), v_made);
rpps_Parsed v_body = t19234;
(void)v_body;
uint64_t t19237 = v_body.f_next;
v_end = t19237;
bool t19240 = v_body.f_ok;
v_good = t19240;
rt_slice t19243 = v_body.f_nodes;
uint64_t t19247 = v_word.f_next;
uint64_t t19250 = rt_add(v_count, UINT64_C(1), 4569);
rpps_Node t19251 = rpp_node(v_kind, v_t, t19247, t19250);
rpps_Node item19252 = t19251;
rt_slice t19252 = rt_push(t19243, &item19252, sizeof item19252);
v_made = t19252;
}
}
}
}
rpps_Parsed t19266 = {.f_ok = v_good, .f_next = v_end, .f_nodes = v_made, .f_unit = true, };
t19267 = t19266;
}
v_out = t19267;
goto go19067;
aft19067: ;
goto go19076;
aft19076: ;
return v_out;
}
rpps_Parsed rpp_import_line(rt_slice v_t, uint64_t v_at, rt_slice v_nodes) {
rpps_Parsed v_out;
(void)v_out;
rt_num t19279 = (rt_num)v_t.len;
bool t19280 = (((rt_num)v_at) < t19279);
bool t19287 = t19280;
if (t19287) {
rt_num t19283 = (rt_num)v_t.len;
rt_num t19285 = rt_csub(t19283, ((rt_num)v_at), 4577);
bool t19286 = (((rt_num)UINT64_C(1)) < t19285);
t19287 = t19286;
}
if (!(t19287)) rt_fail(4577, "requires failed calling import_line");
goto skip19299;
go19299: {
rt_num t19291 = v_out.f_next;
bool t19292 = (((rt_num)v_at) <= t19291);
bool t19298 = t19292;
if (t19298) {
rt_num t19294 = v_out.f_next;
rt_num t19296 = (rt_num)v_t.len;
bool t19297 = (t19294 <= t19296);
t19298 = t19297;
}
if (!(t19298)) rt_fail(4578, "import_line broke its promise (ensures)");
goto aft19299;
}
skip19299: ;
goto skip19308;
go19308: {
bool t19301 = v_out.f_ok;
bool t19302 = !(t19301);
bool t19307 = t19302;
if (!t19307) {
rt_num t19305 = v_out.f_next;
bool t19306 = (((rt_num)v_at) < t19305);
t19307 = t19306;
}
if (!(t19307)) rt_fail(4579, "import_line broke its promise (ensures)");
goto aft19308;
}
skip19308: ;
rpps_Parsed t19340;
{
uint64_t t19314 = rt_add(v_at, UINT64_C(2), 4582);
rpps_Step t19316 = rpp_expect(v_t, t19314, UINT64_C(59));
rpps_Step v_semi = t19316;
(void)v_semi;
rpps_Kind t19320 = {.tag = rppv_Kind__Import};
uint64_t t19324 = rt_add(v_at, UINT64_C(1), 4583);
rpps_Node t19326 = rpp_node(t19320, v_t, t19324, UINT64_C(0));
rpps_Node item19327 = t19326;
rt_slice t19327 = rt_push(v_nodes, &item19327, sizeof item19327);
rt_slice v_made = t19327;
(void)v_made;
bool t19330 = v_semi.f_ok;
uint64_t t19333 = v_semi.f_next;
rpps_Parsed t19339 = {.f_ok = t19330, .f_next = t19333, .f_nodes = v_made, .f_unit = true, };
t19340 = t19339;
}
v_out = t19340;
goto go19299;
aft19299: ;
goto go19308;
aft19308: ;
return v_out;
}
bool rpp_is_import(rt_slice v_s, rt_slice v_t, uint64_t v_at) {
bool v_yes;
(void)v_yes;
goto skip19364;
go19364: {
bool t19351 = !(v_yes);
bool t19363 = t19351;
if (!t19363) {
rt_num t19354 = (rt_num)v_t.len;
bool t19355 = (((rt_num)v_at) < t19354);
bool t19362 = t19355;
if (t19362) {
rt_num t19358 = (rt_num)v_t.len;
rt_num t19360 = rt_csub(t19358, ((rt_num)v_at), 4588);
bool t19361 = (((rt_num)UINT64_C(1)) < t19360);
t19362 = t19361;
}
t19363 = t19362;
}
if (!(t19363)) rt_fail(4588, "is_import broke its promise (ensures)");
goto aft19364;
}
skip19364: ;
bool t19401;
{
bool t19400;
uint64_t t19368 = v_t.len;
bool t19369 = (v_at < t19368);
bool t19376 = t19369;
if (t19376) {
uint64_t t19372 = v_t.len;
uint64_t t19374 = rt_sub(t19372, v_at, 4591);
bool t19375 = (UINT64_C(1) < t19374);
t19376 = t19375;
}
if (t19376) {
bool t19397;
{
uint64_t at19380 = rt_index(v_t, v_at, 4592);
rpps_Token t19380 = ((const rpps_Token *)v_t.data)[at19380];
uint64_t t19381 = t19380.f_from;
uint64_t at19384 = rt_index(v_t, v_at, 4592);
rpps_Token t19384 = ((const rpps_Token *)v_t.data)[at19384];
uint64_t t19385 = t19384.f_to;
rt_slice t19386 = {s19386, 6, 0};
bool t19387 = rpp_spells(v_s, t19381, t19385, t19386);
bool t19396 = t19387;
if (t19396) {
uint64_t t19391 = rt_add(v_at, UINT64_C(1), 4592);
uint64_t at19392 = rt_index(v_t, t19391, 4592);
rpps_Token t19392 = ((const rpps_Token *)v_t.data)[at19392];
uint64_t t19393 = t19392.f_code;
bool t19395 = (t19393 == UINT64_C(3));
t19396 = t19395;
}
t19397 = t19396;
}
t19400 = t19397;
} else {
bool t19399;
{
t19399 = false;
}
t19400 = t19399;
}
t19401 = t19400;
}
v_yes = t19401;
goto go19364;
aft19364: ;
return v_yes;
}
rpps_Output rpp_parse_program(rt_slice v_s) {
rpps_Output v_out;
(void)v_out;
rpps_Output t19521;
{
rt_slice t19411 = rpp_lex(v_s);
rt_slice t19412 = rpp_mark_structs(v_s, t19411);
rt_slice v_t = t19412;
(void)v_t;
rt_slice t19415 = {0, 0, 0};
rt_slice v_nodes = t19415;
(void)v_nodes;
uint64_t v_i = UINT64_C(0);
(void)v_i;
bool v_ok = true;
(void)v_ok;
uint64_t v_problem = UINT64_C(0);
(void)v_problem;
bool ran19510 = false;
rt_num was19510 = 0;
(void)ran19510;
(void)was19510;
int phase19510 = 0;
(void)phase19510;
for (;;) {
goto skip19428;
cond19510: {
bool t19428 = v_ok;
if (t19428) {
uint64_t t19426 = v_t.len;
bool t19427 = (v_i < t19426);
t19428 = t19427;
}
if (!(t19428)) break;
goto body19510;
}
skip19428: ;
goto skip19433;
go19433: {
rt_num t19431 = (rt_num)v_t.len;
bool t19432 = (((rt_num)v_i) <= t19431);
if (!(t19432)) rt_fail(4607, "loop invariant failed");
goto aft19433;
}
skip19433: ;
goto skip19445;
go19445: {
rt_num t19435 = (rt_num)v_t.len;
rt_num t19437 = rt_csub(t19435, ((rt_num)v_i), 4608);
rt_num t19443;
if (v_ok) {
rt_num t19440;
{
t19440 = ((rt_num)UINT64_C(1));
}
t19443 = t19440;
} else {
rt_num t19442;
{
t19442 = ((rt_num)UINT64_C(0));
}
t19443 = t19442;
}
rt_num t19444 = rt_cadd(t19437, t19443, 4608);
rt_num now19445 = t19444;
if (phase19510 == 1 && !(was19510 >= 0 && now19445 < was19510)) rt_fail(4606, "loop measure did not decrease");
was19510 = now19445;
if (phase19510 == 1) goto one19510;
goto two19510;
}
skip19445: ;
goto go19433;
aft19433: ;
if (ran19510) { phase19510 = 1; goto go19445; } one19510: ;
goto cond19510;
body19510: ;
phase19510 = 2; goto go19445; two19510: ;
ran19510 = true;
{
uint64_t t19448 = rpp_peek(v_t, v_i);
uint64_t v_code = t19448;
(void)v_code;
rpps_Parsed t19478;
bool t19453 = rpp_is_import(v_s, v_t, v_i);
if (t19453) {
rpps_Parsed t19458;
{
rpps_Parsed t19457 = rpp_import_line(v_t, v_i, v_nodes);
t19458 = t19457;
}
t19478 = t19458;
} else {
rpps_Parsed t19477;
{
rpps_Parsed t19476;
bool t19461 = (v_code == UINT64_C(302));
bool t19465 = t19461;
if (!t19465) {
bool t19464 = (v_code == UINT64_C(303));
t19465 = t19464;
}
if (t19465) {
rpps_Parsed t19470;
{
rpps_Parsed t19469 = rpp_type_declaration(v_t, v_i, v_nodes);
t19470 = t19469;
}
t19476 = t19470;
} else {
rpps_Parsed t19475;
{
rpps_Parsed t19474 = rpp_function(v_t, v_i, v_nodes);
t19475 = t19474;
}
t19476 = t19475;
}
t19477 = t19476;
}
t19478 = t19477;
}
rpps_Parsed v_item = t19478;
(void)v_item;
rt_slice t19481 = v_item.f_nodes;
v_nodes = t19481;
bool t19484 = v_item.f_ok;
if (t19484) {
{
uint64_t t19486 = v_item.f_next;
v_i = t19486;
}
} else {
{
v_ok = false;
uint64_t t19505;
uint64_t t19492 = v_item.f_next;
uint64_t t19494 = v_t.len;
bool t19495 = (t19492 < t19494);
if (t19495) {
uint64_t t19501;
{
uint64_t t19498 = v_item.f_next;
uint64_t at19499 = rt_index(v_t, t19498, 4623);
rpps_Token t19499 = ((const rpps_Token *)v_t.data)[at19499];
uint64_t t19500 = t19499.f_from;
t19501 = t19500;
}
t19505 = t19501;
} else {
uint64_t t19504;
{
uint64_t t19503 = v_s.len;
t19504 = t19503;
}
t19505 = t19504;
}
v_problem = t19505;
}
}
}
}
rpps_Output t19520;
if (v_ok) {
rpps_Output t19515;
{
rpps_Output t19514 = {.tag = rppv_Output__Tree, .u.p_Tree = v_nodes};
t19515 = t19514;
}
t19520 = t19515;
} else {
rpps_Output t19519;
{
rpps_Output t19518 = {.tag = rppv_Output__Error, .u.p_Error = v_problem};
t19519 = t19518;
}
t19520 = t19519;
}
t19521 = t19520;
}
v_out = t19521;
return v_out;
}
uint64_t rpp_items(rt_slice v_nodes) {
uint64_t v_out;
(void)v_out;
goto skip19570;
go19570: {
rt_num t19568 = (rt_num)v_nodes.len;
bool t19569 = (((rt_num)v_out) <= t19568);
if (!(t19569)) rt_fail(4640, "items broke its promise (ensures)");
goto aft19570;
}
skip19570: ;
uint64_t t19636;
{
uint64_t v_i = UINT64_C(0);
(void)v_i;
uint64_t v_found = UINT64_C(0);
(void)v_found;
bool ran19634 = false;
rt_num was19634 = 0;
(void)ran19634;
(void)was19634;
int phase19634 = 0;
(void)phase19634;
for (;;) {
goto skip19579;
cond19634: {
uint64_t t19578 = v_nodes.len;
bool t19579 = (v_i < t19578);
if (!(t19579)) break;
goto body19634;
}
skip19579: ;
goto skip19588;
go19588: {
rt_num t19582 = (rt_num)v_nodes.len;
bool t19583 = (((rt_num)v_i) <= t19582);
bool t19587 = t19583;
if (t19587) {
bool t19586 = (((rt_num)v_found) <= ((rt_num)v_i));
t19587 = t19586;
}
if (!(t19587)) rt_fail(4646, "loop invariant failed");
goto aft19588;
}
skip19588: ;
goto skip19593;
go19593: {
rt_num t19590 = (rt_num)v_nodes.len;
rt_num t19592 = rt_csub(t19590, ((rt_num)v_i), 4647);
rt_num now19593 = t19592;
if (phase19634 == 1 && !(was19634 >= 0 && now19593 < was19634)) rt_fail(4645, "loop measure did not decrease");
was19634 = now19593;
if (phase19634 == 1) goto one19634;
goto two19634;
}
skip19593: ;
goto go19588;
aft19588: ;
if (ran19634) { phase19634 = 1; goto go19593; } one19634: ;
goto cond19634;
body19634: ;
phase19634 = 2; goto go19593; two19634: ;
ran19634 = true;
{
uint64_t at19596 = rt_index(v_nodes, v_i, 4649);
rpps_Node t19596 = ((const rpps_Node *)v_nodes.data)[at19596];
rpps_Kind t19597 = t19596.f_kind;
if (t19597.tag == rppv_Kind__Function) {
{
uint64_t t19601 = rt_add(v_found, UINT64_C(1), 4650);
v_found = t19601;
}
} else if (t19597.tag == rppv_Kind__Extern) {
{
uint64_t t19608 = rt_add(v_found, UINT64_C(1), 4651);
v_found = t19608;
}
} else if (t19597.tag == rppv_Kind__StructDecl) {
{
uint64_t t19615 = rt_add(v_found, UINT64_C(1), 4652);
v_found = t19615;
}
} else if (t19597.tag == rppv_Kind__EnumDecl) {
{
uint64_t t19622 = rt_add(v_found, UINT64_C(1), 4653);
v_found = t19622;
}
} else {
{
}
}
uint64_t t19631 = rt_add(v_i, UINT64_C(1), 4656);
v_i = t19631;
}
}
t19636 = v_found;
}
v_out = t19636;
goto go19570;
aft19570: ;
return v_out;
}
int main(int argc, char **argv) {
if (argc != 2) return 2;
size_t n = strlen(argv[1]);
uint64_t *bytes = rt_alloc(n * sizeof *bytes);
for (size_t i = 0; i < n; i++) bytes[i] = (unsigned char)argv[1][i];
uint64_t r = rpp_main((rt_slice){bytes, n, 0});
rpp_free_all();
return r > 255 ? 255 : (int)r;
}
