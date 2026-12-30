"""Run a checked program, testing every contract at run time.

Contracts use mathematical integers. Code uses u64 and stops on overflow.
"""
import operator
import sys
from dataclasses import dataclass

from .syntax import BUILTINS, RppError

# Each R++ call takes several Python frames.
sys.setrecursionlimit(max(sys.getrecursionlimit(), 10000))

OPS = {"+": operator.add, "-": operator.sub, "*": operator.mul,
       "/": operator.floordiv, "%": operator.mod,
       "==": operator.eq, "!=": operator.ne, "<": operator.lt,
       "<=": operator.le, ">": operator.gt, ">=": operator.ge}


@dataclass
class Struct:
    name: str
    fields: dict    # in declaration order


@dataclass
class Variant:
    enum: str
    name: str
    payload: object = None


def read_file(path):
    """() if the file cannot be read, else (its bytes,)."""
    try:
        with open(bytes(path), "rb") as handle:
            return (tuple(handle.read()),)
    except (OSError, ValueError):
        return ()


def write_file(path, data):
    try:
        with open(bytes(path), "wb") as handle:
            handle.write(bytes(byte % 256 for byte in data))
        return True
    except (OSError, ValueError):
        return False


def print_line(data):
    line = bytes(byte % 256 for byte in data) + b"\n"
    raw = getattr(sys.stdout, "buffer", None)
    if raw is None:
        sys.stdout.write(line.decode("utf-8", "replace"))
    else:
        sys.stdout.flush()
        raw.write(line)
        raw.flush()
    return True


NATIVE = {"read_file": read_file, "write_file": write_file, "print": print_line}
assert NATIVE.keys() == BUILTINS.keys()


def show(value):
    """A value written the way R++ source would write it."""
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, tuple):
        return f"[{', '.join(map(show, value))}]"
    if isinstance(value, Variant):
        inside = "" if value.payload is None else f"({show(value.payload)})"
        return f"{value.enum}::{value.name}{inside}"
    if isinstance(value, Struct):
        inside = ", ".join(f"{k}: {show(v)}" for k, v in value.fields.items())
        return f"{value.name} {{ {inside} }}"
    return str(value)


def call(functions, name, args):
    fn = functions[name]
    if fn.body is None:
        raise RppError(fn.line, f"cannot run foreign function {name}")
    params = {p: value for (p, _), value in zip(fn.params, args)}
    for clause in fn.requires:
        if not evaluate(functions, clause, params, True):
            raise RppError(clause[1], f"requires failed calling {name}{tuple(args)}")
    result = evaluate(functions, fn.body, params)
    after = {**params, fn.result[0]: result}
    for clause in fn.ensures:
        if not evaluate(functions, clause, after, True):
            raise RppError(clause[1], f"{name} broke its promise (ensures)")
    return result


def match(functions, node, env, spec):
    subject = evaluate(functions, node[2], env, spec)
    for _, _, enum, variant, binding, body in node[3]:
        if enum is None or variant == subject.name:
            inner = dict(env)
            if binding not in (None, "_"):
                inner[binding] = subject.payload
            result = evaluate(functions, body, inner, spec)
            for name in env:
                env[name] = inner[name]
            return result
    raise AssertionError("the checker ensures that one arm matches")


def execute(functions, node, env, spec):
    kind = node[0]
    if kind == "let":
        env[node[2]] = evaluate(functions, node[4], env, spec)
    elif kind == "assign":
        env[node[2]] = evaluate(functions, node[3], env, spec)
    elif kind == "when":
        _, _, cond, then, other = node
        branch = then if evaluate(functions, cond, env) else other
        if branch:
            evaluate(functions, branch, env)
    elif kind == "cases":
        match(functions, node, env, spec)
    else:
        loop(functions, node, env)


def loop(functions, node, env):
    _, line, cond, invariants, decreases, body = node

    def test_invariants():
        for invariant in invariants:
            if not evaluate(functions, invariant, env, True):
                raise RppError(invariant[1], "loop invariant failed")

    test_invariants()
    while evaluate(functions, cond, env):
        if decreases:
            before = evaluate(functions, decreases, env, True)
        evaluate(functions, body, env)
        test_invariants()
        if decreases:
            after = evaluate(functions, decreases, env, True)
            if not (before >= 0 and after < before):
                raise RppError(line, "loop measure did not decrease")


def evaluate(functions, node, env, spec=False):
    kind, line = node[0], node[1]
    if kind in ("int", "bool"):
        return node[2]
    if kind == "var":
        return env[node[2]]
    if kind == "not":
        return not evaluate(functions, node[2], env, spec)
    if kind == "block":
        inner = dict(env)
        for statement in node[2]:
            execute(functions, statement, inner, spec)
        result = None if node[3] is None else evaluate(functions, node[3], inner, spec)
        for name in env:
            env[name] = inner[name]
        return result
    if kind == "match":
        return match(functions, node, env, spec)
    if kind == "variant":
        _, _, enum, variant, payload = node
        value = None if payload is None else evaluate(functions, payload, env, spec)
        if type(value) is int and not 0 <= value < 2**64:
            raise RppError(line, "payload is outside u64")
        return Variant(enum, variant, value)
    if kind == "struct":
        _, _, name, inits = node
        given = {field: evaluate(functions, value, env, spec)
                 for _, _, field, value in inits}
        if any(type(v) is int and not 0 <= v < 2**64 for v in given.values()):
            raise RppError(line, "field value is outside u64")
        return Struct(name, {f: given[f] for f, _ in functions.structs[name]})
    if kind == "field":
        return evaluate(functions, node[2], env, spec).fields[node[3]]
    if kind == "array":
        items = tuple(evaluate(functions, e, env, spec) for e in node[2])
        if any(type(i) is int and not 0 <= i < 2**64 for i in items):
            raise RppError(line, "array element is outside u64")
        return items
    if kind == "index":
        items = evaluate(functions, node[2], env, spec)
        at = evaluate(functions, node[3], env, spec)
        if not 0 <= at < len(items):
            raise RppError(line, f"index {at} out of bounds, length {len(items)}")
        return items[at]
    if kind == "call" and node[2] in NATIVE:
        args = [evaluate(functions, a, env, spec) for a in node[3]]
        return NATIVE[node[2]](*args)
    if kind == "call" and node[2] == "pop":
        items = evaluate(functions, node[3][0], env, spec)
        if not items:
            raise RppError(line, "pop from an empty list")
        return items[:-1]
    if kind == "call" and node[2] == "push":
        items, item = [evaluate(functions, a, env, spec) for a in node[3]]
        return items + (item,)
    if kind == "call" and node[2] == "len":
        return len(evaluate(functions, node[3][0], env, spec))
    if kind == "if":
        branch = node[3] if evaluate(functions, node[2], env, spec) else node[4]
        return evaluate(functions, branch, env, spec)
    if kind == "call":
        args = [evaluate(functions, a, env, spec) for a in node[3]]
        if any(isinstance(a, int) and not 0 <= a < 2**64 for a in args):
            raise RppError(line, f"argument to {node[2]} is outside u64")
        return call(functions, node[2], args)
    _, _, op, left, right = node
    a = evaluate(functions, left, env, spec)
    if op == "&&":
        return a and evaluate(functions, right, env, spec)
    if op == "||":
        return a or evaluate(functions, right, env, spec)
    b = evaluate(functions, right, env, spec)
    if op in ("/", "%") and b == 0:
        raise RppError(line, "division by zero")
    value = OPS[op](a, b)
    if not spec and op in ("+", "-", "*") and not 0 <= value < 2**64:
        raise RppError(line, f"u64 overflow: {a} {op} {b}")
    return value
