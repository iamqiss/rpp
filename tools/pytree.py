"""The Python parser's view of a program, in the same shape as parse.py's."""
from rpp.syntax import parse


def node(kind, text="", children=()):
    return (kind, text, tuple(children))


def type_(name):
    return node("Type", name)


def expr(e):
    kind = e[0]
    if kind == "int":
        return node("Int", str(e[2]))
    if kind == "bool":
        return node("Bool", "true" if e[2] else "false")
    if kind == "var":
        return node("Var", e[2])
    if kind == "not":
        return node("Not", children=[expr(e[2])])
    if kind == "binary":
        return node("Binary", e[2], [expr(e[3]), expr(e[4])])
    if kind == "call":
        return node("Call", e[2], map(expr, e[3]))
    if kind == "array":
        return node("Array", children=map(expr, e[2]))
    if kind == "index":
        return node("Index", children=[expr(e[2]), expr(e[3])])
    if kind == "field":
        return node("Field", e[3], [expr(e[2])])
    if kind == "struct":
        return node("Struct", e[2],
                    [node("Init", field, [expr(value)])
                     for _, _, field, value in e[3]])
    if kind == "variant":
        payload = [] if e[4] is None else [expr(e[4])]
        return node("Variant", e[2], [node("Name", e[3])] + payload)
    if kind == "block":
        _, _, statements, value = e
        children = [statement(s) for s in statements]
        if value is None:
            return node("Block", children=children)
        return node("ValueBlock", children=children + [expr(value)])
    if kind in ("if", "when"):
        parts = [expr(p) for p in e[2:] if p is not None]
        return node("If" if kind == "if" else "When", children=parts)
    assert kind in ("match", "cases"), kind
    arms = []
    for _, _, enum, variant, binding, body in e[3]:
        names = [] if enum is None else [node("Name", variant)]
        if binding is not None:
            names.append(node("Name", binding))
        arms.append(node("Arm", enum or "_", names + [expr(body)]))
    return node("Match" if kind == "match" else "Cases",
                children=[expr(e[2])] + arms)


def statement(s):
    kind = s[0]
    if kind == "let":
        _, _, name, mutable, value, annotation = s
        typed = [type_(annotation)] if annotation else []
        return node("LetMut" if mutable else "Let", name, typed + [expr(value)])
    if kind == "assign":
        return node("Assign", s[2], [expr(s[3])])
    if kind == "while":
        _, _, test, invariants, decreases, body = s
        clauses = [node("Invariant", children=[expr(i)]) for i in invariants]
        if decreases:
            clauses.append(node("Decreases", children=[expr(decreases)]))
        return node("While", children=[expr(test)] + clauses + [expr(body)])
    return expr(s)    # "when" and "cases"


def declarations(source, folder=None):
    """What one file declares, leaving out what it imports."""
    program = parse(source, folder)
    found = [node("Import", f'"{name}"') for name in program.imports]
    for name, fields in program.structs.items():
        if name not in program.own:
            continue
        found.append(node("StructDecl", name,
                          [node("FieldDecl", f, [type_(t)]) for f, t in fields]))
    for name, variants in program.enums.items():
        if name not in program.own:
            continue
        found.append(node("EnumDecl", name,
                          [node("VariantDecl", v, [type_(t)] if t else [])
                           for v, t in variants]))
    for fn in program.values():
        if fn.name not in program.own:
            continue
        parts = [node("Param", n, [type_(t)]) for n, t in fn.params]
        parts.append(node("Result", fn.result[0], [type_(fn.result[1])]))
        parts += [node("Requires", children=[expr(c)]) for c in fn.requires]
        parts += [node("Ensures", children=[expr(c)]) for c in fn.ensures]
        parts.append(node("Effects", children=sorted(
            node("Name", effect) for effect in fn.effects)))
        if fn.decreases:
            parts.append(node("Decreases", children=[expr(fn.decreases)]))
        if fn.body:
            parts.append(expr(fn.body))
        found.append(node("Extern" if fn.body is None else "Function",
                          fn.name, parts))
    return found
