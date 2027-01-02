"""Translate a checked program to C11.

Every check stays in the output, proven or not, so a mistake in the prover
cannot turn into memory corruption. Each step gets its own C statement, which
keeps R++'s left-to-right order.
"""
import os
import re
import shutil

from .syntax import BUILTINS, RppError

U64 = 2**64 - 1
LIMIT = 2**126    # contract numbers must stay inside C's signed 128 bits

RUNTIME = r"""#ifdef __clang__    /* harmless patterns in generated code */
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

void FREE_ALL(void) {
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
"""


def private_lists(body):
    """Names of lists that only their own variable can ever see.

    Such a list starts empty, and is only indexed, measured, or replaced by
    its own push or pop. No other list can share its buffer, so push may
    write over popped items instead of copying.
    """
    made, shared = set(), set()

    def is_var(node):
        return isinstance(node, tuple) and node[0] == "var"

    def walk(node):
        if isinstance(node, list):
            for child in node:
                walk(child)
            return
        if not isinstance(node, tuple) or not node:
            return
        kind = node[0]
        if kind == "var":
            shared.add(node[2])    # the whole list is handed to someone
        elif kind == "let":
            _, _, name, mutable, value, _ = node
            empty = value[0] == "array" and not value[2]
            (made if mutable and empty else shared).add(name)
            walk(value)
        elif kind == "assign":
            _, _, name, value = node
            own = (value[0] == "call" and value[2] in ("push", "pop")
                   and is_var(value[3][0]) and value[3][0][2] == name)
            if own:
                walk(value[3][1:])
            else:
                shared.add(name)
                walk(value)
        elif kind == "index" and is_var(node[2]):
            walk(node[3])
        elif not (kind == "call" and node[2] == "len" and is_var(node[3][0])):
            for child in node[1:]:
                walk(child)

    walk(body)
    return made - shared


class Value:
    def __init__(self, code, kind, bound=U64):
        self.code, self.kind, self.bound = code, kind, bound


class Writer:
    def __init__(self, functions):
        self.functions = functions
        self.lines, self.statics, self.count = [], [], 0
        self.private = set()

    def emit(self, line):
        self.lines.append(line)

    def name(self):
        self.count += 1
        return f"rt_t{self.count}"

    def capture(self, work):
        """Run work() and hand back the C lines it produced."""
        outer, self.lines = self.lines, []
        result = work()
        inner, self.lines = self.lines, outer
        return inner, result

    def hold(self, code, kind, spec, bound=U64):
        """Store a result in a temporary so it happens here and only once."""
        temp = self.name()
        self.emit(f"{ctype(kind, spec)} {temp} = {code};")
        return Value(temp, kind, bound)

    def number(self, code, line, bound):
        if bound > LIMIT:
            raise RppError(line, "contract arithmetic is too large for the C backend")
        return Value(code, "u64", bound)

    def expr(self, node, env, spec):
        kind, line = node[0], node[1]
        if kind == "int":
            code = f"UINT64_C({node[2]})"
            return Value(f"((rt_num){code})" if spec else code, "u64", node[2])
        if kind == "bool":
            return Value("true" if node[2] else "false", "bool")
        if kind == "var":
            type_, bound = env[node[2]]
            code = f"v_{node[2]}"
            if spec and type_ == "u64":
                code = f"((rt_num){code})"
            return Value(code, type_, bound)
        if kind == "not":
            return Value(f"(!{self.expr(node[2], env, spec).code})", "bool")
        if kind == "block":
            return self.block_value(node, env, spec)
        if kind == "if":
            return self.branch(node, env, spec)
        if kind == "match":
            return self.match_value(node, env, spec)
        if kind == "variant":
            _, _, enum, variant, payload = node
            parts = f".tag = rppv_{enum}__{variant}"
            if payload is not None:
                value = self.expr(payload, env, spec)
                fit = spec and value.kind == "u64"
                code = f"rt_fit({value.code}, {line})" if fit else value.code
                parts += f", .u.p_{variant} = {code}"
            return self.hold(f"(rpps_{enum}){{{parts}}}", enum, spec)
        if kind == "struct":
            _, _, name, inits = node
            parts = []
            for _, _, field, expr in inits:
                value = self.expr(expr, env, spec)
                fit = spec and value.kind == "u64"
                code = f"rt_fit({value.code}, {line})" if fit else value.code
                parts.append(f".f_{field} = {code}")
            return self.hold(f"(rpps_{name}){{{', '.join(parts)}}}", name, spec)
        if kind == "field":
            base = self.expr(node[2], env, spec)
            type_ = dict(self.functions.structs[base.kind])[node[3]]
            code = f"{base.code}.f_{node[3]}"
            if spec and type_ == "u64":
                code = f"((rt_num){code})"
            return Value(code, type_)
        if kind == "array":
            return self.array(node, env, spec)
        if kind == "index":
            items = self.expr(node[2], env, spec)
            at = self.expr(node[3], env, spec)
            position = self.hold(f"rt_index({items.code}, {at.code}, {line})",
                                 "u64", False)
            elem = items.kind[1:-1]
            read = self.hold(f"((const {ctype(elem, False)} *){items.code}.data)"
                             f"[{position.code}]", elem, False)
            if spec and elem == "u64":
                return Value(f"((rt_num){read.code})", elem)
            return read
        if kind == "call":
            return self.call(node, env, spec)

        _, _, op, left, right = node
        a = self.expr(left, env, spec)
        if op in ("&&", "||"):
            result = self.hold(a.code, "bool", spec)
            self.emit(f"if ({'' if op == '&&' else '!'}{result.code}) {{")
            b = self.expr(right, env, spec)
            self.emit(f"{result.code} = {b.code};")
            self.emit("}")
            return result
        b = self.expr(right, env, spec)
        if op in ("==", "!=", "<", "<=", ">", ">="):
            return Value(f"({a.code} {op} {b.code})", "bool")
        if not spec:
            helper = {"+": "add", "-": "sub", "*": "mul", "/": "div", "%": "mod"}[op]
            return self.hold(f"rt_{helper}({a.code}, {b.code}, {line})", "u64", spec)
        if op in ("/", "%"):
            helper = "floordiv" if op == "/" else "floormod"
            held = self.hold(f"rt_{helper}({a.code}, {b.code}, {line})", "u64", spec)
            return self.number(held.code, line, a.bound if op == "/" else b.bound)
        bound = a.bound * b.bound if op == "*" else a.bound + b.bound
        return self.number(f"({a.code} {op} {b.code})", line, bound)

    def array(self, node, env, spec):
        _, line, items, info = node
        if not items:
            return Value("((rt_slice){0, 0, 0})", f"[{info.get('elem', 'u64')}]")
        name = self.name()
        if all(item[0] == "int" for item in items):
            elem = "u64"
            body = ", ".join(f"UINT64_C({item[2]})" for item in items)
            self.statics.append(f"static const uint64_t {name}[] = {{{body}}};")
        else:
            values = [self.expr(item, env, spec) for item in items]
            elem = values[0].kind
            self.emit(f"{ctype(elem, False)} *{name} = "
                      f"rt_alloc({len(items)} * sizeof *{name});")
            for i, value in enumerate(values):
                fit = spec and elem == "u64"
                code = f"rt_fit({value.code}, {line})" if fit else value.code
                self.emit(f"{name}[{i}] = {code};")
        return Value(f"((rt_slice){{{name}, {len(items)}, 0}})", f"[{elem}]")

    def call(self, node, env, spec):
        _, line, name, args = node
        values = [self.expr(arg, env, spec) for arg in args]
        if name == "len":
            code = f"{values[0].code}.len"
            return Value(f"((rt_num){code})" if spec else code, "u64")
        if name in BUILTINS:
            passed = ", ".join(v.code for v in values)
            helper = "rt_print" if name == "print" else f"rt_{name}"
            return self.hold(f"{helper}({passed})", BUILTINS[name][1], False)
        if name == "pop":
            return self.hold(f"rt_pop({values[0].code}, {line})", values[0].kind,
                             False)
        if name == "push":
            items, item = values
            slot = self.hold(item.code, item.kind, False)
            return self.hold(f"rt_push({items.code}, &{slot.code}, sizeof {slot.code})",
                             f"[{item.kind}]", False)
        callee = self.functions[name]
        passed = [f"rt_fit({v.code}, {line})" if spec and v.kind == "u64" else v.code
                  for v in values]
        return self.hold(f"rpp_{name}({', '.join(passed)})", callee.result[1], spec)

    def block(self, node, env, spec):
        """Emit a block's statements. Returns its value, if it has one."""
        env = dict(env)
        for statement in node[2]:
            self.statement(statement, env, spec)
        return None if node[3] is None else self.expr(node[3], env, spec)

    def block_value(self, node, env, spec):
        temp = self.name()

        def work():
            value = self.block(node, env, spec)
            self.emit(f"{temp} = {value.code};")
            return value

        lines, value = self.capture(work)
        self.emit(f"{ctype(value.kind, spec)} {temp};")
        self.lines += ["{", *lines, "}"]
        return Value(temp, value.kind, value.bound)

    def branch(self, node, env, spec):
        _, _, cond, then, other = node
        test = self.expr(cond, env, spec)
        temp = self.name()

        def work(block):
            value = self.block(block, env, spec)
            self.emit(f"{temp} = {value.code};")
            return value

        first_lines, first = self.capture(lambda: work(then))
        second_lines, second = self.capture(lambda: work(other))
        self.emit(f"{ctype(first.kind, spec)} {temp};")
        self.lines += [f"if ({test.code}) {{", *first_lines, "} else {",
                       *second_lines, "}"]
        return Value(temp, first.kind, max(first.bound, second.bound))

    def match(self, node, env, spec, finish):
        """An if/else chain on the tag. finish() ends each arm's block."""
        value = self.expr(node[2], env, spec)
        enum = value.kind
        subject = self.hold(value.code, enum, spec).code
        payloads = dict(self.functions.enums[enum])
        chain = []
        for _, _, name, variant, binding, body in node[3]:
            def work():
                inner = dict(env)
                if binding not in (None, "_"):
                    kind = payloads[variant]
                    inner[binding] = (kind, U64)
                    self.emit(f"{ctype(kind, False)} v_{binding} = "
                              f"{subject}.u.p_{variant};")
                finish(self.block(body, inner, spec))
            lines, _ = self.capture(work)
            test = name and f"{subject}.tag == rppv_{enum}__{variant}"
            chain.append((test, lines))
        for i, (test, lines) in enumerate(chain):
            last = i == len(chain) - 1    # the arms are exhaustive
            if i == 0:
                self.emit("{" if last else f"if ({test}) {{")
            else:
                self.emit("} else {" if last else f"}} else if ({test}) {{")
            self.lines += lines
        self.emit("}")

    def match_value(self, node, env, spec):
        temp, values = self.name(), []

        def finish(value):
            values.append(value)
            self.emit(f"{temp} = {value.code};")

        lines, _ = self.capture(lambda: self.match(node, env, spec, finish))
        self.emit(f"{ctype(values[0].kind, spec)} {temp};")
        self.lines += lines
        return Value(temp, values[0].kind, max(v.bound for v in values))

    def statement(self, node, env, spec):
        kind = node[0]
        if kind == "let":
            _, _, name, _, expr, _ = node
            value = self.expr(expr, env, spec)
            env[name] = (value.kind, value.bound)
            self.emit(f"{ctype(value.kind, spec)} v_{name} = {value.code};")
            self.emit(f"(void)v_{name};")    # it may go unused
        elif kind == "assign":
            _, _, name, expr = node
            if name in self.private and expr[2] == "push":
                # Nothing else sees this buffer, so the slot is free to reuse.
                self.emit(f"if (v_{name}.list) v_{name}.list->used = v_{name}.len;")
            value = self.expr(expr, env, spec)
            self.emit(f"v_{name} = {value.code};")
        elif kind == "when":
            _, _, cond, then, other = node
            test = self.expr(cond, env, spec)
            self.emit(f"if ({test.code}) {{")
            self.block(then, env, spec)
            if other:
                self.emit("} else {")
                self.block(other, env, spec)
            self.emit("}")
        elif kind == "cases":
            self.match(node, env, spec, lambda value: None)
        else:
            self.loop(node, env)

    def check(self, clause, env, message, line=None):
        """Test a contract clause and stop if it is false."""
        self.emit("{")
        value = self.expr(clause, env, True)
        self.emit(f"if (!({value.code})) rt_fail({line or clause[1]}, \"{message}\");")
        self.emit("}")

    def loop(self, node, env):
        _, line, cond, invariants, decreases, body = node

        def test_invariants():
            for clause in invariants:
                self.check(clause, env, "loop invariant failed")

        test_invariants()
        self.emit("for (;;) {")
        test = self.expr(cond, env, False)
        self.emit(f"if (!({test.code})) break;")
        if decreases:
            before = self.hold(self.expr(decreases, env, True).code, "u64", True)
        self.emit("{")
        self.block(body, env, False)
        self.emit("}")
        test_invariants()
        if decreases:
            after = self.expr(decreases, env, True)
            self.emit(f"if (!({before.code} >= 0 && {after.code} < {before.code})) "
                      f"rt_fail({line}, \"loop measure did not decrease\");")
        self.emit("}")

    def function(self, fn):
        self.private = private_lists(fn.body)
        env = {name: (kind, U64) for name, kind in fn.params}
        result_name, result_kind = fn.result
        self.emit(signature(fn) + " {")
        for clause in fn.requires:
            self.check(clause, env, f"requires failed calling {fn.name}")
        temp = self.name()
        self.emit(f"{ctype(result_kind, False)} {temp};")
        self.emit("{")
        if fn.body:
            value = self.block(fn.body, env, False)
            self.emit(f"{temp} = {value.code};")
        else:    # a C function: test what it returns
            passed = ", ".join(f"v_{name}" for name, _ in fn.params)
            self.emit(f"{temp} = {fn.name}({passed});")
        self.emit("}")
        self.emit(f"{ctype(result_kind, False)} v_{result_name} = {temp};")
        after = {**env, result_name: (result_kind, U64)}
        for clause in fn.ensures:
            self.check(clause, after, f"{fn.name} broke its promise (ensures)")
        self.emit(f"return v_{result_name};")
        self.emit("}")


def ctype(kind, spec):
    if kind == "u64":
        return "rt_num" if spec else "uint64_t"
    if kind == "bool":
        return "bool"
    if kind.startswith("["):
        return "rt_slice"
    return f"rpps_{kind}"


def signature(fn, name=None):
    params = ", ".join(f"{ctype(k, False)} v_{n}" for n, k in fn.params) or "void"
    return f"{ctype(fn.result[1], False)} {name or 'rpp_' + fn.name}({params})"


def find_compiler():
    return os.environ.get("CC") or next(
        filter(shutil.which, ("clang", "gcc", "cc")), None)


def c_show(code, kind, program, depth=0):
    """C statements that print a value the way the interpreter does."""
    if kind == "u64":
        return [f'printf("%" PRIu64, {code});']
    if kind == "bool":
        return [f'fputs({code} ? "true" : "false", stdout);']
    if kind.startswith("["):
        elem, i = kind[1:-1], f"i{depth}"
        item = f"((const {ctype(elem, False)} *){code}.data)[{i}]"
        return ["putchar('[');",
                f"for (uint64_t {i} = 0; {i} < {code}.len; {i}++) {{",
                f'if ({i}) fputs(", ", stdout);',
                *c_show(item, elem, program, depth + 1),
                "}", "putchar(']');"]
    if kind in program.enums:
        lines = []
        for i, (variant, payload) in enumerate(program.enums[kind]):
            lines.append(("else " if i else "")
                         + f"if ({code}.tag == rppv_{kind}__{variant}) {{")
            opening = "(" if payload else ""
            lines.append(f'fputs("{kind}::{variant}{opening}", stdout);')
            if payload:
                lines += c_show(f"{code}.u.p_{variant}", payload, program, depth)
                lines.append("putchar(')');")
            lines.append("}")
        return lines
    lines = [f'fputs("{kind} {{ ", stdout);']
    for i, (field, type_) in enumerate(program.structs[kind]):
        lines.append(f'fputs("{", " if i else ""}{field}: ", stdout);')
        lines += c_show(f"{code}.f_{field}", type_, program, depth)
    return lines + ['fputs(" }", stdout);']


def c_main(entry, free_all, program):
    kinds = [kind for _, kind in entry.params]
    if kinds not in ([], ["[u64]"]):
        return []
    result = entry.result[1]
    lines = ["#ifndef RPP_NO_MAIN", "int main(int argc, char **argv) {"]
    if kinds:
        lines += [
            'if (argc != 2) { fprintf(stderr, "usage: %s INPUT\\n", argv[0]); return 2; }',
            "size_t n = strlen(argv[1]);",
            "uint64_t *bytes = rt_alloc(n * sizeof *bytes);",
            "for (size_t i = 0; i < n; i++) bytes[i] = (unsigned char)argv[1][i];",
            f"{ctype(result, False)} r = rpp_main((rt_slice){{bytes, n, 0}});"]
    else:
        lines += ["(void)argc; (void)argv;",
                  f"{ctype(result, False)} r = rpp_main();"]
    if "io" in entry.effects and result in ("u64", "bool"):
        # A main that prints for itself returns the exit status.
        status = "r > 255 ? 255 : (int)r" if result == "u64" else "r ? 0 : 1"
        return lines + [f"{free_all}();", f"return {status};", "}", "#endif"]
    lines += c_show("r", result, program)
    return lines + ["putchar('\\n');", f"{free_all}();", "return 0;", "}", "#endif"]


def generate(functions, stem):
    """Return (header, source) text for a program that passed every check."""
    safe = re.sub(r"\W", "_", stem)
    guard = "RPP_" + safe.upper() + "_H"
    free_all = f"{safe}_free_all"
    header = [f"#ifndef {guard}", f"#define {guard}",
              "#include <stdbool.h>", "#include <stdint.h>", "",
              "#ifndef RT_SLICE", "#define RT_SLICE",
              "struct rt_list;    /* NULL unless push made the list */",
              "typedef struct { const void *data; uint64_t len; "
              "struct rt_list *list; } rt_slice;",
              "#endif",
              f"void {free_all}(void);    /* frees every slice R++ allocated */", ""]
    for name in functions.order:
        if name in functions.structs:
            inside = " ".join(f"{ctype(kind, False)} f_{f};"
                              for f, kind in functions.structs[name])
        else:
            variants = functions.enums[name]
            tags = ", ".join(f"rppv_{name}__{v}" for v, _ in variants)
            header.append(f"enum {{ {tags} }};")
            union = " ".join(f"{ctype(kind, False)} p_{v};"
                             for v, kind in variants if kind)
            inside = "uint64_t tag;" + (f" union {{ {union} }} u;" if union else "")
        header.append(f"typedef struct {{ {inside} }} rpps_{name};")
    for fn in functions.values():
        if fn.body is None:
            header.append(signature(fn, fn.name) + ";    /* you provide this */")
        header.append(signature(fn) + ";")
    header.append("#endif")

    writer = Writer(functions)
    for fn in functions.values():
        writer.function(fn)
    entry = functions.get("main")
    source = [f'#include "{stem}.h"', RUNTIME.replace("FREE_ALL", free_all),
              *writer.statics, *writer.lines,
              *(c_main(entry, free_all, functions) if entry else [])]
    return "\n".join(header) + "\n", "\n".join(source) + "\n"
