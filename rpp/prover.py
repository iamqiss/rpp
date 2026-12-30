"""A small prover for linear arithmetic (Fourier-Motzkin elimination).

Sound but incomplete: "proven" means no counterexample exists. Anything it
cannot settle stays a run-time check. See docs/SEMANTICS.md.

A number is a dict {symbol: coefficient}, with the constant under "".
A formula is a tuple: ("and", ...), ("or", ...), ("le", n) meaning n <= 0,
or ("bool", symbol, wanted_value). A slice is a Slice, a struct a Record and an enum a Sum.
"""
from math import gcd

from .syntax import BUILTINS, cycles

MAX = 2**64 - 1
RECURSION = "recursive call"    # never falls back to a run-time check
TRUE, FALSE = ("and",), ("or",)


class GiveUp(Exception):
    pass


class Record:
    def __init__(self, name, fields):
        self.name, self.fields = name, fields


class Sum:
    def __init__(self, name, tag, payloads):
        self.name, self.tag, self.payloads = name, tag, payloads


class Slice:
    def __init__(self, name, elem, length, items=None, last=None):
        self.name, self.elem, self.length = name, elem, length
        self.items = items    # known contents of a literal
        self.last = last      # (index, value) that push added


def kind_of(value):
    """The R++ type of a symbolic value."""
    if isinstance(value, Slice):
        return f"[{value.elem}]"
    if isinstance(value, (Record, Sum)):
        return value.name
    return "bool" if isinstance(value, tuple) else "u64"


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
        tight = {}    # coefficients -> the strongest constraint having them
        for c in constraints:
            divisor = gcd(*(v for k, v in c.items() if k))
            if not divisor:
                if c.get("", 0) > 0:
                    return True
                continue
            # Dividing and rounding up is valid because symbols are integers.
            if divisor > 1:
                c = add({k: v // divisor for k, v in c.items() if k},
                        num(-(-c.get("", 0) // divisor)))
            key = frozenset(item for item in c.items() if item[0])
            if key not in tight or c.get("", 0) > tight[key].get("", 0):
                tight[key] = c
        constraints = list(tight.values())
        if not constraints:
            return False
        if len(constraints) > 500:
            raise GiveUp

        # Two opposite constraints can contradict, or pin down an equality
        # that removes a symbol far more cheaply than elimination does.
        equality = None
        for key, c in tight.items():
            other = tight.get(frozenset((k, -v) for k, v in key))
            if other is None:
                continue
            gap = c.get("", 0) + other.get("", 0)
            if gap > 0:
                return True
            unit = next((k for k, v in key if v in (1, -1)), None)
            if gap == 0 and unit is not None:
                equality = c, unit
                break
        if equality:
            c, var = equality
            constraints = [add(d, c, -d[var] * c[var]) if var in d else d
                           for d in constraints]
            continue

        def cost(var):
            signs = [c[var] > 0 for c in constraints if var in c]
            return sum(signs) * (len(signs) - sum(signs))

        var = min(sorted({k for c in constraints for k in c if k}), key=cost)
        upper = [c for c in constraints if c.get(var, 0) > 0]
        lower = [c for c in constraints if c.get(var, 0) < 0]
        constraints = [c for c in constraints if var not in c]
        constraints += [add(add({}, u, -l[var]), l, u[var])
                        for u in upper for l in lower]


def connected(constraints, seeds):
    """The constraints linked to the seed symbols, directly or not."""
    wanted, found, rest = set(seeds) - {""}, [], constraints
    while True:
        near = [c for c in rest if not wanted.isdisjoint(c)]
        if not near:
            return found
        rest = [c for c in rest if wanted.isdisjoint(c)]
        found += near
        wanted = wanted.union(*near) - {""}


def simplify(f):
    """Flatten and/or and settle atoms that mention no symbol."""
    if f[0] == "le" and not any(f[1]):
        return TRUE if f[1].get("", 0) <= 0 else FALSE
    if f[0] not in ("and", "or"):
        return f
    parts, settles = [], FALSE if f[0] == "and" else TRUE
    for part in f[1:]:
        part = simplify(part)
        if part == settles:
            return settles
        parts.extend(part[1:] if part[0] == f[0] else [part])
    return parts[0] if len(parts) == 1 else (f[0], *parts)


def symbols(f):
    if f[0] == "le":
        return {name for name in f[1] if name}
    if f[0] == "bool":
        return {f[1]}
    return set().union(*map(symbols, f[1:]))


def refute(formulas, budget):
    """True if the formulas cannot all hold at once."""
    def add(todo, linear, bools, choices):
        while todo:
            f = todo.pop()
            if f[0] == "and":
                todo.extend(f[1:])
            elif f[0] == "le":
                linear.append(f[1])
            elif f[0] == "bool":
                if bools.setdefault(f[1], f[2]) != f[2]:
                    return False
            else:
                choices.append(f)
        return True

    def possible(option, linear, bools):
        more, known = list(linear), dict(bools)
        if not add([option], more, known, []):
            return False
        new = more[len(linear):]
        # The old constraints are consistent, so only linked ones matter.
        return not new or not infeasible(
            new + connected(linear, set().union(*new)))

    def search(todo, linear, bools, choices):
        if not add(todo, linear, bools, choices) or infeasible(linear):
            return True    # this branch is impossible
        # Settle every choice that has only one way left, before guessing.
        open_choices = []
        for i, choice in enumerate(choices):
            options = [o for o in choice[1:] if possible(o, linear, bools)]
            if not options:
                return True
            if len(options) == 1:
                return search([options[0]], linear, bools,
                              open_choices + choices[i + 1:])
            open_choices.append(("or", *options))
        if not open_choices:
            return False
        budget[0] -= 1
        if budget[0] < 0:
            raise GiveUp
        first = min(range(len(open_choices)), key=lambda i: len(open_choices[i]))
        choice = open_choices.pop(first)
        return all(search([o], list(linear), dict(bools), list(open_choices))
                   for o in choice[1:])

    try:
        return search(list(formulas), [], {}, [])
    except GiveUp:
        return False


def prove(facts, goal, path=TRUE):
    """True only if the facts imply the goal.

    Using fewer facts is always sound, so start with those that share a symbol
    with the question and widen the circle only when that is not enough. A fact
    ("def", symbol, formula) defines a new symbol, so it only matters once
    that symbol does.
    """
    path, goal = simplify(path), simplify(goal)
    if path == FALSE or goal == TRUE:
        return True
    if goal[0] == "and":    # smaller questions are far cheaper to answer
        return all(prove(facts, part, path) for part in goal[1:])
    question = [path, simplify(neg(goal))]
    pool = []
    for fact in facts:
        if fact[0] == "def":
            pool.append((fact[1], simplify(fact[2])))
        else:
            fact = simplify(fact)
            parts = fact[1:] if fact[0] == "and" else [fact]
            pool.extend((None, part) for part in parts)
    if any(f == FALSE for _, f in pool):
        return True
    wanted = symbols(question[0]) | symbols(question[1])
    # Most checks follow from plain facts alone, with no cases to work through.
    plain = [f for key, f in pool if key is None and f[0] != "or"]
    if refute(question + [f for f in plain if symbols(f) & wanted], [20]):
        return True
    used = []
    while True:
        near = [f for key, f in pool
                if (symbols(f) & wanted if key is None else key in wanted)]
        if len(near) == len(used) and used:
            return False
        used = near
        if refute(question + used, [300 if len(used) < len(pool) else 2000]):
            return True
        if not used:
            return False
        wanted = wanted.union(*map(symbols, used))


def may_trap(node):
    """Could evaluating this contract fail? Then never call it proven."""
    if isinstance(node, list):
        return any(may_trap(n) for n in node)
    if not isinstance(node, tuple):
        return False
    if node[0] in ("array", "struct", "variant") or (node[0] == "call" and node[2] != "len"):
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
        self.groups = cycles(functions)
        self.entry = None    # this function's measure, if it has to shrink

    def symbol(self, kind):
        if kind in self.functions.enums:
            variants = self.functions.enums[kind]
            tag = self.symbol("u64")
            self.facts.append(le(tag, num(len(variants) - 1)))
            return Sum(kind, tag, {v: self.symbol(t) for v, t in variants if t})
        if kind in self.functions.structs:
            return Record(kind, {field: self.symbol(type_)
                                 for field, type_ in self.functions.structs[kind]})
        self.count += 1
        name = f"s{self.count}"
        if kind == "bool":
            return ("bool", name, True)
        if kind.startswith("["):
            return Slice(name, kind[1:-1], self.symbol("u64"))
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
        proven = not trap and prove(self.facts, goal, path)
        self.results.append((proven, line, what, self.current))

    def element(self, items, at):
        """One symbol per (slice, index), so equal reads are equal."""
        if items.items is not None and set(at) <= {""}:
            if 0 <= at.get("", 0) < len(items.items):
                return items.items[at.get("", 0)]
        if items.last and at == items.last[0]:
            return items.last[1]
        key = ("at", items.name, frozenset(at.items()))
        if key not in self.opaque:
            self.opaque[key] = self.symbol(items.elem)
        value = self.opaque[key]
        if isinstance(value, dict):    # a loop may have dropped these facts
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

    def product_fits(self, a, b, path):
        """a * b, both unknown, is shown to fit only through a known guard:
        both below 2^32, or one no bigger than MAX / the other."""
        def holds(goal):
            return prove(self.facts, goal, path)

        if not holds(("and", le(num(0), a), le(num(0), b))):
            return False
        half = num(2**32 - 1)
        if holds(("and", le(a, half), le(b, half))):
            return True
        for x, y in ((a, b), (b, a)):
            limit = self.unknown("/", frozenset(num(MAX).items()),
                                 frozenset(y.items()))
            if holds(("or", eq(y, num(0)), le(x, limit))):
                return True
        return False

    def function(self, fn):
        self.facts, self.opaque, self.current = [], {}, fn.name
        env = {name: self.symbol(kind) for name, kind in fn.params}
        if fn.name == "main":
            # No R++ caller has to prove this one.
            for clause in fn.requires:
                self.require(clause, env, TRUE, clause[1], "requires of main")
        for clause in fn.requires:
            self.assume(clause, env, TRUE)
        self.entry = None
        if (self.groups[fn.name] and fn.decreases
                and "diverge" not in fn.effects):
            self.entry = (*self.measure(fn.decreases, env, TRUE),
                          may_trap(fn.decreases))
        if fn.body is None:
            return
        kept = [not may_trap(clause) for clause in fn.ensures]

        def finish(_, way, result):
            after = {**env, fn.result[0]: result}
            for j, clause in enumerate(fn.ensures):
                truth = self.clause(clause, after, way)
                kept[j] = kept[j] and prove(self.facts, truth, way)

        self.endings(fn.body, env, TRUE, finish)
        for proven, clause in zip(kept, fn.ensures):
            self.results.append((proven, clause[1], f"ensures of {fn.name}",
                                 self.current))

    def merge(self, cond, a, b):
        """choose, without new symbols when both sides are already the same."""
        return a if a == b else self.choose(cond, a, b)

    def endings(self, node, env, path, finish):
        """Run code, splitting on an if or match that comes last, and call
        finish(names, path, value) once for each way through. Proving the ways
        one at a time is far cheaper than proving them all merged together."""
        kind = node[0]
        if kind == "block":
            _, _, statements, value = node
            env, last = dict(env), value
            if value is None and statements and statements[-1][0] in ("when", "cases"):
                statements, last = statements[:-1], statements[-1]
            for statement in statements:
                self.statement(statement, env, path, False)
            if last is None:
                finish(env, path, None)
            else:
                self.endings(last, env, path, finish)
            return
        if kind in ("if", "when"):
            _, _, test, then, other = node
            cond = self.value(test, env, path, False)
            ways = [(cond, dict(env), then), (neg(cond), dict(env), other)]
        elif kind in ("match", "cases"):
            ways = self.patterns(node, env, path, False)
        else:
            finish(env, path, self.value(node, env, path, False))
            return
        for cond, names, body in ways:
            mark = len(self.facts)    # what one way learns, others ignore
            way = ("and", path, cond)
            if body:
                self.endings(body, names, way, finish)
            else:
                finish(names, way, None)
            del self.facts[mark:]

    def patterns(self, node, env, path, spec):
        """(condition, names in scope, body) for every match arm."""
        subject = self.value(node[2], env, path, spec)
        order = [v for v, _ in self.functions.enums[subject.name]]
        listed, ways = [], []
        for _, _, enum, variant, binding, body in node[3]:
            if enum is None:
                cond = ("and", *(neg(eq(subject.tag, num(order.index(v))))
                                 for v in listed))
            else:
                cond = eq(subject.tag, num(order.index(variant)))
                listed.append(variant)
            inner = dict(env)
            if binding not in (None, "_"):
                inner[binding] = subject.payloads[variant]
            ways.append((cond, inner, body))
        return ways

    def arms(self, node, env, path, spec):
        """Run every match arm. Returns (condition, names, value) for each."""
        return [(cond, inner, self.value(body, inner, ("and", path, cond), spec))
                for cond, inner, body in self.patterns(node, env, path, spec)]

    def choose(self, cond, a, b):
        """The value that is a when cond holds and b when it does not."""
        if isinstance(a, Record):
            return Record(a.name, {f: self.merge(cond, a.fields[f], b.fields[f])
                                   for f in a.fields})
        if isinstance(a, Sum):
            return Sum(a.name, self.merge(cond, a.tag, b.tag),
                       {v: self.merge(cond, a.payloads[v], b.payloads[v])
                        for v in a.payloads})
        if isinstance(a, tuple):
            return ("or", ("and", cond, a), ("and", neg(cond), b))
        if isinstance(a, Slice):
            out = self.symbol(kind_of(a))
            self.define(out.length, cond, a.length, b.length)
            return out
        out = self.unknown("if", self.count)
        self.define(out, cond, a, b)
        return out

    def define(self, out, cond, a, b):
        """out is a when cond holds, and b when it does not."""
        name = next(iter(out))
        self.facts += [("def", name, ("or", neg(cond), eq(out, a))),
                       ("def", name, ("or", cond, eq(out, b)))]

    def havoc(self, env, names):
        """A copy of env where the named variables could hold anything."""
        out = dict(env)
        for name in sorted(names & env.keys()):
            old = env[name]
            out[name] = self.symbol(kind_of(old))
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
                env[name] = self.merge(cond, a[name], b[name])
        elif kind == "cases":
            found = self.arms(node, env, path, spec)
            for name, before in list(env.items()):
                # The arms exclude each other, so only those that assigned
                # the name need to take part in its new value.
                for cond, inner, _ in found:
                    if inner[name] is not before:
                        env[name] = self.merge(cond, inner[name], env[name])
        else:
            self.loop(node, env, path)

    def progress(self, callee, env, path, line):
        """A call that can lead back here must have a smaller measure."""
        start, safe_start, risky = self.entry
        proven = False
        if callee.decreases:
            stop, safe_stop = self.measure(callee.decreases, env, path)
            goal = ("and", le(num(0), stop), lt(stop, start), safe_start, safe_stop)
            proven = (not risky and not may_trap(callee.decreases)
                      and prove(self.facts, goal, path))
        self.results.append((proven, line, RECURSION, self.current))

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
            readable = prove(self.facts, safe, inside)
        else:
            readable = False
        kept = [not may_trap(clause) for clause in invariants]
        shrinks = [bool(decreases) and readable and not may_trap(decreases)]

        def finish(end, way, _):
            for j, clause in enumerate(invariants):
                truth = self.clause(clause, end, way)
                kept[j] = kept[j] and prove(self.facts, truth, way)
            if decreases:
                stop, safe_stop = self.measure(decreases, end, way)
                goal = ("and", le(num(0), start), lt(stop, start), safe_stop)
                shrinks[0] = shrinks[0] and prove(self.facts, goal, way)

        self.endings(body, dict(head), inside, finish)
        for proven, clause in zip(kept, invariants):
            self.results.append((proven, clause[1], "loop invariant kept",
                                 self.current))
        if decreases:
            self.results.append((shrinks[0], line, "loop measure decreases",
                                 self.current))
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
        if kind == "match":
            found = self.arms(node, env, path, spec)
            value = found[-1][2]
            for cond, _, result in reversed(found[:-1]):
                value = self.merge(cond, result, value)
            return value
        if kind == "variant":
            _, _, enum, chosen, payload = node
            variants = self.functions.enums[enum]
            given = None if payload is None else self.value(payload, env, path, spec)
            return Sum(enum, num([v for v, _ in variants].index(chosen)), {
                v: given if v == chosen else self.symbol(t)
                for v, t in variants if t})
        if kind == "struct":
            return Record(node[2], {
                field: self.value(value, env, path, spec)
                for _, _, field, value in node[3]})
        if kind == "field":
            return self.value(node[2], env, path, spec).fields[node[3]]
        if kind == "array":
            items = [self.value(e, env, path, spec) for e in node[2]]
            self.count += 1
            elem = kind_of(items[0]) if items else node[3].get("elem", "u64")
            return Slice(f"s{self.count}", elem, num(len(items)), items)
        if kind == "call" and node[2] in BUILTINS:
            for arg in node[3]:
                self.value(arg, env, path, spec)
            out = self.symbol(BUILTINS[node[2]][1])
            if node[2] == "read_file":    # nothing, or the one file
                self.facts.append(le(out.length, num(1)))
            return out
        if kind == "call" and node[2] == "pop":
            items = self.value(node[3][0], env, path, spec)
            filled = lt(num(0), items.length)
            if spec:
                self.traps.append(("or", neg(path), filled))
            else:
                self.oblige(filled, path, line, "pop from an empty list")
            # Same name: the items that are left are the very same ones.
            return Slice(items.name, items.elem, add(items.length, num(1), -1),
                         None if items.items is None else items.items[:-1],
                         items.last)
        if kind == "call" and node[2] == "push":
            items, item = [self.value(a, env, path, spec) for a in node[3]]
            self.count += 1
            return Slice(f"s{self.count}", kind_of(item), add(items.length, num(1)),
                         None if items.items is None else items.items + [item],
                         (items.length, item))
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
            # Before using what the callee promises: a promise must never
            # help to show that the call which makes it comes to an end.
            if self.entry and name in self.groups[self.current]:
                self.progress(callee, inner, path, line)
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
        elif op in ("/", "%") and set(b) <= {""} and b.get("", 0) > 0:
            c = b[""]
            quotient = self.unknown("/", frozenset(a.items()), frozenset(b.items()))
            times = add({}, quotient, c)
            self.facts += [le(times, a), le(a, add(times, num(c - 1)))]
            out = quotient if op == "/" else add(a, times, -1)
        else:
            out = self.unknown(op, frozenset(a.items()), frozenset(b.items()))
        if not spec:
            if op in ("/", "%"):
                self.oblige(neg(eq(b, {})), path, line, "division by zero")
            elif op == "*" and any(a) and any(b):
                self.results.append((self.product_fits(a, b, path), line,
                                     "overflow in *", self.current))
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
    """Unproven checks need the panic effect, and unproven recursion diverge."""
    errors = []
    for proven, line, what, name in results:
        if proven:
            continue
        if what == RECURSION:
            errors.append(f"line {line}: cannot prove this recursive call gets "
                          f"closer to the end (see decreases), so {name} needs "
                          "the diverge effect")
        elif "panic" not in functions[name].effects:
            errors.append(f"line {line}: {what} is not proven, so {name} needs "
                          "the panic effect")
    return list(dict.fromkeys(errors))
