"""A small prover for linear arithmetic (Fourier-Motzkin elimination).

Sound but incomplete: "proven" means no counterexample exists. Anything it
cannot settle stays a run-time check. See docs/SEMANTICS.md.

A number is a dict {symbol: coefficient}, with the constant under "".
A formula is a tuple: ("and", ...), ("or", ...), ("le", n) meaning n <= 0,
or ("bool", symbol, wanted_value). A slice is a Slice and a struct a Record.
"""
from math import gcd

MAX = 2**64 - 1
TRUE, FALSE = ("and",), ("or",)


class GiveUp(Exception):
    pass


class Record:
    def __init__(self, name, fields):
        self.name, self.fields = name, fields


class Slice:
    def __init__(self, name, length, items=None):
        self.name, self.length, self.items = name, length, items


def num(value):
    return {"": value} if value else {}


def add(a, b, scale=1):
    out = dict(a)
    for key, coef in b.items():
        out[key] = out.get(key, 0) + scale * coef
        if not out[key]:
            del out[key]
    return out


def le(a, b):
    return ("le", add(a, b, -1))


def lt(a, b):
    return le(add(a, num(1)), b)


def eq(a, b):
    return ("and", le(a, b), le(b, a))


def neg(f):
    if f[0] == "le":
        return ("le", add(num(1), f[1], -1))
    if f[0] == "bool":
        return ("bool", f[1], not f[2])
    return ("or" if f[0] == "and" else "and", *map(neg, f[1:]))


def infeasible(constraints):
    """True if the constraints (each n <= 0) cannot all hold."""
    while True:
        unique = {}
        for c in constraints:
            divisor = gcd(*(v for k, v in c.items() if k))
            if not divisor:
                if c.get("", 0) > 0:
                    return True
                continue
            # Dividing and rounding up is valid because symbols are integers.
            c = add({k: v // divisor for k, v in c.items() if k},
                    num(-(-c.get("", 0) // divisor)))
            unique[frozenset(c.items())] = c
        constraints = list(unique.values())
        if not constraints:
            return False
        if len(constraints) > 500:
            raise GiveUp

        def cost(var):
            signs = [c[var] > 0 for c in constraints if var in c]
            return sum(signs) * (len(signs) - sum(signs))

        var = min(sorted({k for c in constraints for k in c if k}), key=cost)
        upper = [c for c in constraints if c.get(var, 0) > 0]
        lower = [c for c in constraints if c.get(var, 0) < 0]
        constraints = [c for c in constraints if var not in c]
        constraints += [add(add({}, u, -l[var]), l, u[var])
                        for u in upper for l in lower]


def prove(facts, goal):
    """True only if the facts imply the goal."""
    budget = [2000]

    def contradiction(todo, linear, bools):
        choices = []
        while todo:
            f = todo.pop()
            if f[0] == "and":
                todo.extend(f[1:])
            elif f[0] == "le":
                linear.append(f[1])
            elif f[0] == "bool":
                if bools.setdefault(f[1], f[2]) != f[2]:
                    return True
            else:
                choices.append(f)
        if infeasible(linear):    # also prunes dead branches early
            return True
        if not choices:
            return False
        budget[0] -= 1
        if budget[0] < 0:
            raise GiveUp
        return all(contradiction(choices[1:] + [option], list(linear), dict(bools))
                   for option in choices[0][1:])

    try:
        return contradiction(facts + [neg(goal)], [], {})
    except GiveUp:
        return False


def may_trap(node):
    """Could evaluating this contract fail? Then never call it proven."""
    if isinstance(node, list):
        return any(may_trap(n) for n in node)
    if not isinstance(node, tuple):
        return False
    if node[0] in ("array", "struct") or (node[0] == "call" and node[2] != "len"):
        return True
    if node[0] == "binary" and node[2] in ("/", "%"):
        right = node[4]
        if right[0] != "int" or right[2] == 0:
            return True
    return any(may_trap(n) for n in node[2:])


def assigned(node):
    """Names assigned anywhere inside a piece of syntax."""
    found = set()
    if isinstance(node, tuple) and node[0] == "assign":
        found.add(node[2])
    if isinstance(node, (tuple, list)):
        for child in node:
            found |= assigned(child)
    return found


class Prover:
    def __init__(self, functions):
        self.functions = functions
        self.results = []    # (proven, line, description, function)
        self.current = None
        self.facts, self.count, self.opaque = [], 0, {}
        self.traps = []      # bounds a contract needs in order not to fail

    def symbol(self, kind):
        if kind in self.functions.structs:
            return Record(kind, {field: self.symbol(type_)
                                 for field, type_ in self.functions.structs[kind]})
        self.count += 1
        name = f"s{self.count}"
        if kind == "bool":
            return ("bool", name, True)
        if kind == "[u64]":
            return Slice(name, self.symbol("u64"))
        value = {name: 1}
        self.facts += [le(num(0), value), le(value, num(MAX))]
        return value

    def unknown(self, *key):
        """One symbol per distinct non-linear operation, with no bounds."""
        if key not in self.opaque:
            self.count += 1
            self.opaque[key] = {f"s{self.count}": 1}
        return self.opaque[key]

    def oblige(self, goal, path, line, what, trap=False):
        proven = not trap and prove(self.facts + [path], goal)
        self.results.append((proven, line, what, self.current))

    def element(self, items, at):
        """One symbol per (slice, index), so equal reads are equal."""
        if items.items is not None and set(at) <= {""}:
            if 0 <= at.get("", 0) < len(items.items):
                return items.items[at.get("", 0)]
        value = self.unknown("at", items.name, frozenset(at.items()))
        self.facts += [le(num(0), value), le(value, num(MAX))]
        return value

    def clause(self, node, env, path):
        """A contract's truth, plus the bounds needed to evaluate it."""
        self.traps = []
        truth = self.value(node, env, path, True)
        return ("and", truth, *self.traps)

    def assume(self, node, env, path):
        self.facts.append(("or", neg(path), self.clause(node, env, path)))

    def require(self, node, env, path, line, what):
        goal = self.clause(node, env, path)
        self.oblige(goal, path, line, what, may_trap(node))

    def function(self, fn):
        self.facts, self.opaque, self.current = [], {}, fn.name
        env = {name: self.symbol(kind) for name, kind in fn.params}
        if fn.name == "main":
            # No R++ caller has to prove this one.
            for clause in fn.requires:
                self.require(clause, env, TRUE, clause[1], "requires of main")
        for clause in fn.requires:
            self.assume(clause, env, TRUE)
        if fn.body is None:
            return
        result = self.value(fn.body, env, TRUE, False)
        after = {**env, fn.result[0]: result}
        for clause in fn.ensures:
            self.require(clause, after, TRUE, clause[1], f"ensures of {fn.name}")

    def choose(self, cond, a, b):
        """The value that is a when cond holds and b when it does not."""
        if isinstance(a, Record):
            return Record(a.name, {
                f: a.fields[f] if a.fields[f] is b.fields[f]
                else self.choose(cond, a.fields[f], b.fields[f])
                for f in a.fields})
        if isinstance(a, tuple):
            return ("or", ("and", cond, a), ("and", neg(cond), b))
        if isinstance(a, Slice):
            out = self.symbol("[u64]")
            self.facts += [("or", neg(cond), eq(out.length, a.length)),
                           ("or", cond, eq(out.length, b.length))]
            return out
        out = self.unknown("if", self.count)
        self.facts += [("or", neg(cond), eq(out, a)),
                       ("or", cond, eq(out, b))]
        return out

    def havoc(self, env, names):
        """A copy of env where the named variables could hold anything."""
        out = dict(env)
        for name in sorted(names & env.keys()):
            old = env[name]
            out[name] = self.symbol(old.name if isinstance(old, Record) else
                                    "[u64]" if isinstance(old, Slice) else
                                    "bool" if isinstance(old, tuple) else "u64")
        return out

    def statement(self, node, env, path, spec):
        kind = node[0]
        if kind == "let":
            env[node[2]] = self.value(node[4], env, path, spec)
        elif kind == "assign":
            env[node[2]] = self.value(node[3], env, path, spec)
        elif kind == "when":
            _, _, expr, then, other = node
            cond = self.value(expr, env, path, spec)
            a, b = dict(env), dict(env)
            self.value(then, a, ("and", path, cond), spec)
            if other:
                self.value(other, b, ("and", path, neg(cond)), spec)
            for name in env:
                env[name] = (a[name] if a[name] is b[name]
                             else self.choose(cond, a[name], b[name]))
        else:
            self.loop(node, env, path)

    def measure(self, node, env, path):
        self.traps = []
        number = self.value(node, env, path, True)
        return number, ("and", *self.traps)

    def loop(self, node, env, path):
        _, line, cond, invariants, decreases, body = node
        for clause in invariants:
            self.require(clause, env, path, clause[1], "loop invariant on entry")
        changed = assigned(body)

        # One arbitrary iteration. The invariant can be assumed because it
        # is proven or tested before every iteration.
        mark = len(self.facts)
        head = self.havoc(env, changed)
        for clause in invariants:
            self.assume(clause, head, path)
        inside = ("and", path, self.value(cond, head, path, False))
        if decreases:
            start, safe = self.measure(decreases, head, inside)
            # Reading the measure happens now, so later facts must not help.
            readable = prove(self.facts + [inside], safe)
        end = dict(head)
        self.value(body, end, inside, False)
        for clause in invariants:
            self.require(clause, end, inside, clause[1], "loop invariant kept")
        if decreases:
            stop, safe_stop = self.measure(decreases, end, inside)
            goal = ("and", le(num(0), start), lt(stop, start), safe_stop)
            self.oblige(goal, inside, line, "loop measure decreases",
                        may_trap(decreases) or not readable)
        del self.facts[mark:]

        # After the loop: the invariant holds and the condition is false.
        after = self.havoc(env, changed)
        for clause in invariants:
            self.assume(clause, after, path)
        done = neg(self.value(cond, after, path, True))
        self.facts.append(("or", neg(path), done))
        env.update(after)

    def value(self, node, env, path, spec):
        """Symbolic value of an expression. spec=True inside contracts."""
        kind, line = node[0], node[1]
        if kind == "int":
            return num(node[2])
        if kind == "bool":
            return TRUE if node[2] else FALSE
        if kind == "var":
            return env[node[2]]
        if kind == "not":
            return neg(self.value(node[2], env, path, spec))
        if kind == "block":
            inner = dict(env)
            for statement in node[2]:
                self.statement(statement, inner, path, spec)
            out = None if node[3] is None else self.value(node[3], inner, path, spec)
            for name in env:
                env[name] = inner[name]
            return out
        if kind == "struct":
            return Record(node[2], {
                field: self.value(value, env, path, spec)
                for _, _, field, value in node[3]})
        if kind == "field":
            return self.value(node[2], env, path, spec).fields[node[3]]
        if kind == "array":
            items = [self.value(e, env, path, spec) for e in node[2]]
            self.count += 1
            return Slice(f"s{self.count}", num(len(items)), items)
        if kind == "index":
            items = self.value(node[2], env, path, spec)
            at = self.value(node[3], env, path, spec)
            inside = ("and", le(num(0), at), lt(at, items.length))
            if spec:
                self.traps.append(("or", neg(path), inside))
            else:
                self.oblige(inside, path, line, "index out of bounds")
            return self.element(items, at)
        if kind == "call" and node[2] == "len":
            return self.value(node[3][0], env, path, spec).length
        if kind == "if":
            cond = self.value(node[2], env, path, spec)
            a = self.value(node[3], env, ("and", path, cond), spec)
            b = self.value(node[4], env, ("and", path, neg(cond)), spec)
            return self.choose(cond, a, b)
        if kind == "call":
            _, _, name, args = node
            callee = self.functions[name]
            values = [self.value(a, env, path, spec) for a in args]
            if spec:
                return self.symbol(callee.result[1])
            inner = {p: v for (p, _), v in zip(callee.params, values)}
            for clause in callee.requires:
                self.require(clause, inner, path, line, f"requires of {name}")
            out = self.symbol(callee.result[1])
            after = {**inner, callee.result[0]: out}
            for clause in callee.ensures:
                # Callers may rely on this only on paths that made the call.
                self.assume(clause, after, path)
            return out

        _, _, op, left, right = node
        a = self.value(left, env, path, spec)
        if op in ("&&", "||"):
            taken = a if op == "&&" else neg(a)
            b = self.value(right, env, ("and", path, taken), spec)
            return ("and" if op == "&&" else "or", a, b)
        b = self.value(right, env, path, spec)
        if op in ("==", "!="):
            if isinstance(a, tuple):
                same = ("or", ("and", a, b), ("and", neg(a), neg(b)))
            else:
                same = eq(a, b)
            return same if op == "==" else neg(same)
        if op in ("<", "<=", ">", ">="):
            if op[0] == ">":
                a, b = b, a
            return le(a, b) if "=" in op else lt(a, b)

        if op in ("+", "-"):
            out = add(a, b, 1 if op == "+" else -1)
        elif op == "*" and set(a) <= {""}:
            out = add({}, b, a.get("", 0))
        elif op == "*" and set(b) <= {""}:
            out = add({}, a, b.get("", 0))
        else:
            out = self.unknown(op, frozenset(a.items()), frozenset(b.items()))
        if not spec:
            if op in ("/", "%"):
                self.oblige(neg(eq(b, {})), path, line, "division by zero")
            else:
                self.oblige(("and", le({}, out), le(out, num(MAX))), path, line,
                            f"overflow in {op}")
        return out


def verify(functions):
    prover = Prover(functions)
    for fn in functions.values():
        prover.function(fn)
    return prover.results


def panic_errors(functions, results):
    """A function that can stop on a failed check must say so."""
    return list(dict.fromkeys(
        f"line {line}: {what} is not proven, so {name} needs the panic effect"
        for proven, line, what, name in results
        if not proven and "panic" not in functions[name].effects))
