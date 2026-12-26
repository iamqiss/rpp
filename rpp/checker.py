"""Static checks: types, names, effects, recursion."""
from .syntax import RppError

EFFECTS = {"alloc", "block", "panic", "diverge", "mmio", "spawn", "net", "fs"}


def check(functions):
    """Return a list of error messages. Empty means the program passed."""
    errors, calls = [], {name: set() for name in functions}

    if "len" in functions:
        errors.append(f"line {functions['len'].line}: len is built in")

    for fn in functions.values():
        try:
            check_function(fn, functions, calls[fn.name])
        except RppError as error:
            errors.append(str(error))

    for name, fn in functions.items():
        seen, todo = set(), list(calls[name])
        while todo:
            callee = todo.pop()
            if callee not in seen:
                seen.add(callee)
                todo.extend(calls[callee])
        if name in seen and "diverge" not in fn.effects:
            errors.append(f"line {fn.line}: {name} is recursive, so it needs "
                          "the diverge effect (no termination prover yet)")
    return errors


def check_function(fn, functions, called):
    unknown = fn.effects - EFFECTS
    if unknown:
        raise RppError(fn.line, f"unknown effect: {', '.join(sorted(unknown))}")
    names = [n for n, _ in fn.params] + [fn.result[0]]
    if len(names) != len(set(names)):
        raise RppError(fn.line, "parameter and result names must be different")

    def infer(node, env, in_contract):
        kind, line = node[0], node[1]
        if kind == "int":
            return "u64"
        if kind == "bool":
            return "bool"
        if kind == "var":
            if node[2] not in env:
                raise RppError(line, f"unknown name {node[2]}")
            return env[node[2]]
        if kind == "not":
            expect(node[2], "bool", env, in_contract)
            return "bool"
        if kind == "block":
            inner = dict(env)
            for name, value in node[2]:
                inner[name] = infer(value, inner, in_contract)
            return infer(node[3], inner, in_contract)
        if kind == "array":
            for item in node[2]:
                expect(item, "u64", env, in_contract)
            return "[u64]"
        if kind == "index":
            expect(node[2], "[u64]", env, in_contract)
            expect(node[3], "u64", env, in_contract)
            return "u64"
        if kind == "if":
            expect(node[2], "bool", env, in_contract)
            first = infer(node[3], env, in_contract)
            expect(node[4], first, env, in_contract)
            return first
        if kind == "binary":
            _, _, op, left, right = node
            if op in ("&&", "||"):
                expect(left, "bool", env, in_contract)
                expect(right, "bool", env, in_contract)
                return "bool"
            if op in ("==", "!="):
                kind_of_left = infer(left, env, in_contract)
                if kind_of_left == "[u64]":
                    raise RppError(line, "slices cannot be compared")
                expect(right, kind_of_left, env, in_contract)
                return "bool"
            expect(left, "u64", env, in_contract)
            expect(right, "u64", env, in_contract)
            return "bool" if op in ("<", "<=", ">", ">=") else "u64"

        _, _, name, args = node
        if name == "len":
            if len(args) != 1:
                raise RppError(line, "len takes 1 argument")
            expect(args[0], "[u64]", env, in_contract)
            return "u64"
        callee = functions.get(name)
        if callee is None:
            raise RppError(line, f"unknown function {name}")
        if len(args) != len(callee.params):
            raise RppError(line, f"{name} takes {len(callee.params)} arguments")
        for arg, (_, wanted) in zip(args, callee.params):
            expect(arg, wanted, env, in_contract)
        called.add(name)
        if in_contract and callee.effects:
            raise RppError(line, f"contracts must be pure, but {name} has effects")
        missing = callee.effects - fn.effects
        if missing:
            raise RppError(line, f"{fn.name} calls {name} but does not declare: "
                                 f"{', '.join(sorted(missing))}")
        return callee.result[1]

    def expect(node, wanted, env, in_contract):
        got = infer(node, env, in_contract)
        if got != wanted:
            raise RppError(node[1], f"expected {wanted}, found {got}")

    params = dict(fn.params)
    for clause in fn.requires:
        expect(clause, "bool", params, True)
    for clause in fn.ensures:
        expect(clause, "bool", {**params, fn.result[0]: fn.result[1]}, True)
    if fn.body:
        expect(fn.body, fn.result[1], params, False)
