"""Lexer and parser. Expressions are tuples: (kind, line, ...)."""
import os
import re
from dataclasses import dataclass


class RppError(Exception):
    def __init__(self, line, message):
        super().__init__(f"line {line}: {message}")


TOKEN = re.compile(r"""
    (?P<skip>[ \t\r]+|//[^\n]*)|(?P<nl>\n)|
    (?P<int>\d+)|(?P<name>[A-Za-z_]\w*)|(?P<str>"[^"\\\n]*")|
    (?P<op>->|=>|==|!=|<=|>=|&&|\|\||::|[-+*/%<>!=(){}\[\],.:;])
""", re.VERBOSE)

KEYWORDS = {"fn", "extern", "let", "if", "else", "true", "false",
            "requires", "ensures", "effects",
            "mut", "while", "invariant", "decreases", "struct",
            "enum", "match"}

LEVELS = [["||"], ["&&"], ["==", "!=", "<", "<=", ">", ">="],
          ["+", "-"], ["*", "/", "%"]]


# Functions the language provides: parameter types, result, effects.
BUILTINS = {
    "read_file": (["[u64]"], "[[u64]]", {"alloc", "fs"}),
    "write_file": (["[u64]", "[u64]"], "bool", {"fs"}),
    "print": (["[u64]"], "bool", {"io"}),
}
RESERVED = ("len", "push", "pop", *BUILTINS)


class Program(dict):
    """Functions by name. Also carries the declared types."""

    def __init__(self):
        super().__init__()
        self.structs = {}    # name -> [(field, type)]
        self.enums = {}      # name -> [(variant, payload type or None)]
        self.order = []      # type names as declared
        self.imports = []    # what the main file imports
        self.own = set()     # names the main file declares itself

    @property
    def types(self):
        return self.structs.keys() | self.enums.keys()


def statement_form(node):
    """The statement for an if or match that produces no value, else None."""
    if node[0] == "if":
        _, line, cond, then, other = node
        if then[3] is None and (other is None or other[3] is None):
            return ("when", line, cond, then, other)
    if node[0] == "match" and all(arm[5][3] is None for arm in node[3]):
        return ("cases", *node[1:])
    return None


@dataclass
class Function:
    name: str
    line: int
    params: list      # [(name, type)]
    result: tuple     # (name, type)
    requires: list
    ensures: list
    effects: set
    body: tuple       # None for extern functions
    decreases: tuple = None    # the measure of a recursive function


def lex(source):
    tokens, pos, line = [], 0, 1
    while pos < len(source):
        match = TOKEN.match(source, pos)
        if not match:
            raise RppError(line, f"unexpected character {source[pos]!r}")
        kind, text = match.lastgroup, match.group()
        pos = match.end()
        if kind == "nl":
            line += 1
        elif kind != "skip":
            if kind == "name" and text in KEYWORDS:
                kind = "kw"
            tokens.append((kind, text, line))
    tokens.append(("eof", "end of file", line))
    return tokens


class Parser:
    def __init__(self, source, program=None):
        self.tokens, self.i = lex(source), 0
        self.declared = Program() if program is None else program
        # Knowing every type name up front tells "Name {" apart from "if x {".
        names = [(word[1], name[1])
                 for word, name in zip(self.tokens, self.tokens[1:])
                 if word[1] in ("struct", "enum") and name[0] == "name"]
        self.struct_names = {name for word, name in names if word == "struct"}
        self.enum_names = {name for word, name in names if word == "enum"}

    @property
    def peek(self):
        return self.tokens[self.i]

    def take(self, text=None, kind=None):
        tok = self.peek
        if (text and tok[1] != text) or (kind and tok[0] != kind):
            raise RppError(tok[2], f"expected {text or kind}, found {tok[1]!r}")
        self.i += 1
        return tok

    def accept(self, text):
        if self.peek[1] == text:
            self.i += 1
            return True
        return False

    def imports(self):
        """The `import "file.rpp";` lines at the top of a file."""
        found = []
        while self.peek[1] == "import" and self.tokens[self.i + 1][0] == "str":
            self.i += 1
            _, text, line = self.take()
            self.take(";")
            found.append((text[1:-1], line))
        return found

    def program(self, imported=False):
        functions = self.declared
        self.struct_names |= functions.structs.keys()
        self.enum_names |= functions.enums.keys()
        while self.peek[0] != "eof":
            before = len(functions.order)
            if self.accept("struct"):
                self.struct()
            elif self.accept("enum"):
                self.enum()
            else:
                fn = self.function()
                if imported and fn.name == "main":
                    continue    # only the main file's main counts
                if fn.name in functions:
                    raise RppError(fn.line, f"function {fn.name} is defined twice")
                functions[fn.name] = fn
                if not imported:
                    functions.own.add(fn.name)
            if not imported:
                functions.own.update(functions.order[before:])
        return functions

    def type_name(self):
        if self.accept("["):
            inner = self.type_name()
            self.take("]")
            return f"[{inner}]"
        _, name, line = self.take(kind="name")
        if name not in {"u64", "bool"} | self.struct_names | self.enum_names:
            raise RppError(line, f"unknown type {name}")
        return name

    def typed_name(self):
        name = self.take(kind="name")[1]
        self.take(":")
        return name, self.type_name()

    def new_type(self):
        _, name, line = self.take(kind="name")
        if name in self.declared.types or name in ("u64", "bool", "_", *RESERVED):
            raise RppError(line, f"{name} cannot be declared as a type")
        self.take("{")
        return name, line

    def member_type(self, type_, owner, line):
        """Types cannot contain themselves, so members must be older."""
        type_ = type_.strip("[]")
        used = self.struct_names | self.enum_names
        if type_ in used and type_ not in self.declared.types:
            raise RppError(line, f"declare {type_} before using it in {owner}")

    def struct(self):
        name, line = self.new_type()
        fields = []
        while not self.accept("}"):
            field, type_ = self.typed_name()
            if field in dict(fields):
                raise RppError(line, f"{name} has two fields called {field}")
            self.member_type(type_, name, line)
            fields.append((field, type_))
            if not self.accept(","):
                self.take("}")
                break
        if not fields:
            raise RppError(line, f"{name} needs at least one field")
        self.declared.structs[name] = fields
        self.declared.order.append(name)

    def enum(self):
        name, line = self.new_type()
        variants = []
        while not self.accept("}"):
            variant = self.take(kind="name")[1]
            if variant in dict(variants):
                raise RppError(line, f"{name} has two variants called {variant}")
            payload = None
            if self.accept("("):
                payload = self.type_name()
                self.member_type(payload, name, line)
                self.take(")")
            variants.append((variant, payload))
            if not self.accept(","):
                self.take("}")
                break
        if not variants:
            raise RppError(line, f"{name} needs at least one variant")
        self.declared.enums[name] = variants
        self.declared.order.append(name)

    def function(self):
        extern = self.accept("extern")
        line = self.take("fn")[2]
        name = self.take(kind="name")[1]
        self.take("(")
        params = []
        while not self.accept(")"):
            params.append(self.typed_name())
            if not self.accept(","):
                self.take(")")
                break
        self.take("->")
        self.take("(")
        result = self.typed_name()
        self.take(")")

        requires, ensures, effects = [], [], None
        decreases = None
        while self.peek[1] in ("requires", "ensures", "effects", "decreases"):
            clause = self.take()[1]
            self.take("{")
            if clause == "effects":
                if effects is not None:
                    raise RppError(line, "effects listed twice")
                effects = set()
                while not self.accept("}"):
                    effects.add(self.take(kind="name")[1])
                    if not self.accept(","):
                        self.take("}")
                        break
            elif clause == "decreases":
                if decreases is not None:
                    raise RppError(line, "a function takes one decreases clause")
                decreases = self.expr()
                self.take("}")
            else:
                (requires if clause == "requires" else ensures).append(self.expr())
                self.take("}")
        if effects is None:
            raise RppError(line, f"{name} must declare effects, e.g. effects {{}}")

        body = None
        if extern:
            self.take(";")
        else:
            body = self.block()
        return Function(name, line, params, result, requires, ensures, effects,
                        body, decreases)

    def block(self):
        line = self.take("{")[2]
        statements, value = [], None
        while not self.accept("}"):
            kind, text, at = self.peek
            if self.accept("let"):
                mutable = self.accept("mut")
                name = self.take(kind="name")[1]
                annotation = self.type_name() if self.accept(":") else None
                self.take("=")
                statements.append(("let", at, name, mutable, self.expr(), annotation))
                self.take(";")
            elif self.accept("while"):
                statements.append(self.loop(at))
            elif kind == "name" and self.tokens[self.i + 1][1] == "=":
                self.i += 2
                statements.append(("assign", at, text, self.expr()))
                self.take(";")
            else:
                if text in ("if", "match"):
                    start = self.i
                    statement = statement_form(self.primary())
                    if statement:
                        statements.append(statement)
                        continue
                    self.i = start
                value = self.expr()
                if self.peek[1] == "=":
                    raise RppError(at, "only a whole variable can be assigned")
                self.take("}")
                break
        return ("block", line, statements, value)

    def loop(self, line):
        cond = self.expr()
        invariants, decreases = [], None
        while self.peek[1] in ("invariant", "decreases"):
            clause = self.take()[1]
            self.take("{")
            if clause == "invariant":
                invariants.append(self.expr())
            elif decreases is None:
                decreases = self.expr()
            else:
                raise RppError(line, "a loop takes one decreases clause")
            self.take("}")
        return ("while", line, cond, invariants, decreases, self.block())

    def expr(self, level=0):
        if level == len(LEVELS):
            return self.unary()
        left = self.expr(level + 1)
        while self.peek[1] in LEVELS[level]:
            _, op, line = self.take()
            left = ("binary", line, op, left, self.expr(level + 1))
            if level == 2:    # comparisons do not chain
                break
        return left

    def items(self, closer):
        found = []
        while not self.accept(closer):
            found.append(self.expr())
            if not self.accept(","):
                self.take(closer)
                break
        return found

    def unary(self):
        line = self.peek[2]
        if self.accept("!"):
            return ("not", line, self.unary())
        node = self.primary()
        while self.peek[1] in ("[", "."):
            _, text, line = self.take()
            if text == "[":
                node = ("index", line, node, self.expr())
                self.take("]")
            else:
                node = ("field", line, node, self.take(kind="name")[1])
        return node

    def arm(self):
        """A match arm: pattern => expression or block."""
        _, enum, line = self.take(kind="name")
        variant = binding = None
        if enum == "_":
            enum = None
        else:
            self.take("::")
            variant = self.take(kind="name")[1]
            if self.accept("("):
                binding = self.take(kind="name")[1]
                self.take(")")
        self.take("=>")
        if self.peek[1] == "{":
            body = self.block()
        else:
            body = ("block", line, [], self.expr())
            if self.peek[1] == "=":
                raise RppError(line, "put an assignment in braces")
        return ("arm", line, enum, variant, binding, body)

    def field_value(self):
        _, field, line = self.take(kind="name")
        self.take(":")
        return ("init", line, field, self.expr())

    def primary(self):
        kind, text, line = self.take()
        if kind == "str":    # "ab" is shorthand for [97, 98]
            return ("array", line, [("int", line, byte)
                                    for byte in text[1:-1].encode("utf-8")], {})
        if text == "[":
            # The dict receives the element type of an empty list.
            return ("array", line, self.items("]"), {})
        if kind == "int":
            if int(text) >= 2**64:
                raise RppError(line, "number does not fit in u64")
            return ("int", line, int(text))
        if text in ("true", "false"):
            return ("bool", line, text == "true")
        if text == "(":
            inner = self.expr()
            self.take(")")
            return inner
        if text == "if":
            cond = self.expr()
            then = self.block()
            other = None
            if self.accept("else"):
                if self.peek[1] == "if":    # else if
                    at = self.peek[2]
                    nested = self.primary()
                    statement = statement_form(nested)
                    other = ("block", at, [statement] if statement else [],
                             None if statement else nested)
                else:
                    other = self.block()
            return ("if", line, cond, then, other)
        if text == "match":
            subject = self.expr()
            self.take("{")
            arms = []
            while not self.accept("}"):
                arms.append(self.arm())
                self.accept(",")
            return ("match", line, subject, arms)
        if kind == "name":
            if text in self.enum_names and self.accept("::"):
                variant = self.take(kind="name")[1]
                payload = None
                if self.accept("("):
                    payload = self.expr()
                    self.take(")")
                return ("variant", line, text, variant, payload)
            if text in self.struct_names and self.accept("{"):
                inits = []
                while not self.accept("}"):
                    inits.append(self.field_value())
                    if not self.accept(","):
                        self.take("}")
                        break
                return ("struct", line, text, inits)
            if not self.accept("("):
                return ("var", line, text)
            return ("call", line, text, self.items(")"))
        raise RppError(line, f"unexpected {text!r}")


def calls_in(node):
    """Names of the functions called anywhere inside a piece of syntax."""
    found = set()
    if isinstance(node, tuple) and node and node[0] == "call":
        found.add(node[2])
    if isinstance(node, (tuple, list)):
        for child in node:
            found |= calls_in(child)
    return found


def cycles(functions):
    """For each function, those it can reach that can also reach it back."""
    direct = {name: calls_in([fn.body, fn.requires, fn.ensures, fn.decreases])
              & functions.keys() for name, fn in functions.items()}
    reach = {}
    for name in functions:
        seen, todo = set(), list(direct[name])
        while todo:
            callee = todo.pop()
            if callee not in seen:
                seen.add(callee)
                todo.extend(direct[callee])
        reach[name] = seen
    return {name: {other for other in reach[name] if name in reach[other]}
            for name in functions}


def parse(source, folder=None):
    """The program in source, with its imports, which are found in folder."""
    program, done = Program(), set()

    def load(text, folder, chain):
        parser = Parser(text, program)
        for name, line in parser.imports():
            if folder is None:
                raise RppError(line, "imports only work when reading a file")
            path = os.path.normpath(os.path.join(folder, name))
            if path in chain:
                raise RppError(line, f"{name} ends up importing itself")
            if not chain:
                program.imports.append(name)
            if path not in done:
                done.add(path)
                with open(path, encoding="utf-8") as handle:
                    load(handle.read(), os.path.dirname(path), chain | {path})
        parser.program(imported=bool(chain))

    load(source, folder, frozenset())
    return program
