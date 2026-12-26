"""Run a checked program, testing every contract at run time."""
import operator

from .syntax import RppError

OPS = {"+": operator.add, "-": operator.sub, "*": operator.mul,
       "/": operator.floordiv, "%": operator.mod,
       "==": operator.eq, "!=": operator.ne, "<": operator.lt,
       "<=": operator.le, ">": operator.gt, ">=": operator.ge}


def call(functions, name, args):
    fn = functions[name]
    if fn.body is None:
        raise RppError(fn.line, f"cannot run foreign function {name}")
    params = {p: value for (p, _), value in zip(fn.params, args)}
    for clause in fn.requires:
        if not evaluate(functions, clause, params):
            raise RppError(clause[1], f"requires failed calling {name}{tuple(args)}")
    result = evaluate(functions, fn.body, params)
    after = {**params, fn.result[0]: result}
    for clause in fn.ensures:
        if not evaluate(functions, clause, after):
            raise RppError(clause[1], f"{name} broke its promise (ensures)")
    return result


def evaluate(functions, node, env):
    kind, line = node[0], node[1]
    if kind in ("int", "bool"):
        return node[2]
    if kind == "var":
        return env[node[2]]
    if kind == "not":
        return not evaluate(functions, node[2], env)
    if kind == "block":
        inner = dict(env)
        for name, value in node[2]:
            inner[name] = evaluate(functions, value, inner)
        return evaluate(functions, node[3], inner)
    if kind == "if":
        branch = node[3] if evaluate(functions, node[2], env) else node[4]
        return evaluate(functions, branch, env)
    if kind == "call":
        args = [evaluate(functions, a, env) for a in node[3]]
        return call(functions, node[2], args)
    _, _, op, left, right = node
    a = evaluate(functions, left, env)
    if op == "&&":
        return a and evaluate(functions, right, env)
    if op == "||":
        return a or evaluate(functions, right, env)
    b = evaluate(functions, right, env)
    if op in ("/", "%") and b == 0:
        raise RppError(line, "division by zero")
    value = OPS[op](a, b)
    if op in ("+", "-", "*") and not 0 <= value < 2**64:
        raise RppError(line, f"u64 overflow: {a} {op} {b}")
    return value
