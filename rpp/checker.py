"""Static checks: types, names, effects, recursion."""
from .syntax import RppError

EFFECTS = {"alloc", "block", "panic", "diverge", "mmio", "spawn", "net", "fs"}


def has_statements(node):
    """Does an expression hide a loop or an assignment?"""
    if isinstance(node, list):
        return any(has_statements(n) for n in node)
    if not isinstance(node, tuple):
        return False
    return node[0] in ("while", "when", "cases", "assign") or any(map(has_statements, node))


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
    for name in names:
        if name in functions.types:
            raise RppError(fn.line, f"{name} is a type, so it cannot name a value")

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
            # Inside an expression, outer variables cannot be assigned.
            return block(node, env, set(), in_contract)
        if kind == "struct":
            _, _, name, inits = node
            fields = dict(functions.structs[name])
            if sorted(init[2] for init in inits) != sorted(fields):
                raise RppError(line, f"{name} needs each of these fields once: "
                                     f"{', '.join(fields)}")
            for _, _, field, value in inits:
                expect(value, fields[field], env, in_contract)
            return name
        if kind == "field":
            base = infer(node[2], env, in_contract)
            fields = dict(functions.structs.get(base, []))
            if node[3] not in fields:
                raise RppError(line, f"{base} has no field {node[3]}")
            return fields[node[3]]
        if kind == "variant":
            _, _, enum, variant, payload = node
            variants = dict(functions.enums[enum])
            if variant not in variants:
                raise RppError(line, f"{enum} has no variant {variant}")
            if (payload is None) != (variants[variant] is None):
                raise RppError(line, f"wrong number of values for {enum}::{variant}")
            if payload is not None:
                expect(payload, variants[variant], env, in_contract)
            return enum
        if kind == "match":
            kinds = [block(body, inner, set(), in_contract)
                     for inner, body in arms(node, env, in_contract)]
            if not kinds or None in kinds or len(set(kinds)) != 1:
                raise RppError(line, "every arm of this match needs a value "
                                     "of the same type")
            return kinds[0]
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
            if node[4] is None:
                raise RppError(line, "this if needs an else with a value")
            first = infer(node[3], env, in_contract)
            if first is None:
                raise RppError(line, "this if needs a value in each branch")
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
                if kind_of_left == "[u64]" or kind_of_left in functions.types:
                    raise RppError(line, "only numbers and bools can be compared")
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
            raise RppError(node[1], f"expected {wanted}, found {got or 'no value'}")

    def arms(node, env, in_contract):
        """Check the patterns. Returns (names in scope, body) for each arm."""
        subject = infer(node[2], env, in_contract)
        if subject not in functions.enums:
            raise RppError(node[1], f"match needs an enum, found {subject}")
        variants = dict(functions.enums[subject])
        seen, found = set(), []
        for _, line, enum, variant, binding, body in node[3]:
            if "_" in seen:
                raise RppError(line, "_ must be the last arm")
            inner = dict(env)
            if enum is None:
                seen.add("_")
            else:
                if enum != subject or variant not in variants:
                    raise RppError(line, f"{subject} has no variant {enum}::{variant}")
                if variant in seen:
                    raise RppError(line, f"{enum}::{variant} is covered twice")
                seen.add(variant)
                if (binding is None) != (variants[variant] is None):
                    raise RppError(line, f"wrong number of names for {enum}::{variant}")
                if binding not in (None, "_"):
                    if binding in env or binding in functions.types:
                        raise RppError(line, f"{binding} is already declared")
                    inner[binding] = variants[variant]
            found.append((inner, body))
        missing = [v for v in variants if v not in seen]
        if missing and "_" not in seen:
            raise RppError(node[1], f"match does not cover {subject}::{missing[0]}")
        return found

    def block(node, env, mutable, in_contract):
        env, mutable = dict(env), set(mutable)
        for statement in node[2]:
            execute(statement, env, mutable, in_contract)
        return None if node[3] is None else infer(node[3], env, in_contract)

    def execute(node, env, mutable, in_contract):
        kind, line = node[0], node[1]
        if in_contract and (kind != "let" or node[3]):
            raise RppError(line, "contracts can only use a plain let")
        if kind == "let":
            _, _, name, is_mutable, value = node
            if name in functions.types:
                raise RppError(line, f"{name} is a type, so it cannot name a value")
            if name in env:
                raise RppError(line, f"{name} is already declared")
            env[name] = infer(value, env, in_contract)
            if is_mutable:
                mutable.add(name)
        elif kind == "assign":
            _, _, name, value = node
            if name not in mutable:
                raise RppError(line, f"{name} is not a mutable variable here (an if "
                                     "or match with a value cannot change outer ones)")
            expect(value, env[name], env, in_contract)
        elif kind == "when":
            _, _, cond, then, other = node
            expect(cond, "bool", env, in_contract)
            for branch in (then, other):
                if branch:
                    block(branch, env, mutable, in_contract)
        elif kind == "cases":
            for inner, body in arms(node, env, in_contract):
                block(body, inner, mutable, in_contract)
        else:
            _, _, cond, invariants, decreases, body = node
            if has_statements(cond):
                raise RppError(line, "a loop condition cannot contain statements")
            expect(cond, "bool", env, in_contract)
            for invariant in invariants:
                expect(invariant, "bool", env, True)
            if decreases:
                expect(decreases, "u64", env, True)
            elif "diverge" not in fn.effects:
                raise RppError(line, f"this loop has no decreases, so {fn.name} "
                                     "needs the diverge effect")
            if block(body, env, mutable, in_contract) is not None:
                raise RppError(line, "a loop body cannot end in a value")

    params = dict(fn.params)
    for clause in fn.requires:
        expect(clause, "bool", params, True)
    for clause in fn.ensures:
        expect(clause, "bool", {**params, fn.result[0]: fn.result[1]}, True)
    if fn.body:
        expect(fn.body, fn.result[1], params, False)
