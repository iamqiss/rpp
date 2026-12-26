"""Lexer and parser. Expressions are tuples: (kind, line, ...)."""
import re
from dataclasses import dataclass


class RppError(Exception):
    def __init__(self, line, message):
        super().__init__(f"line {line}: {message}")


TOKEN = re.compile(r"""
    (?P<skip>[ \t\r]+|//[^\n]*)|(?P<nl>\n)|
    (?P<int>\d+)|(?P<name>[A-Za-z_]\w*)|(?P<str>"[^"\\\n]*")|
    (?P<op>->|==|!=|<=|>=|&&|\|\||[-+*/%<>!=(){}\[\],.:;])
""", re.VERBOSE)

KEYWORDS = {"fn", "extern", "let", "if", "else", "true", "false",
            "requires", "ensures", "effects",
            "mut", "while", "invariant", "decreases", "struct"}

LEVELS = [["||"], ["&&"], ["==", "!=", "<", "<=", ">", ">="],
          ["+", "-"], ["*", "/", "%"]]


class Program(dict):
    """Functions by name. Also carries the declared structs."""

    def __init__(self, structs):
        super().__init__()
        self.structs = structs    # name -> [(field, type)]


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
    def __init__(self, source):
        self.tokens, self.i = lex(source), 0
        self.structs = {}
        # Knowing every struct name up front tells "Name {" apart from "if x {".
        self.struct_names = {
            name[1] for word, name in zip(self.tokens, self.tokens[1:])
            if word[1] == "struct" and name[0] == "name"}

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

    def program(self):
        functions = Program(self.structs)
        while self.peek[0] != "eof":
            if self.accept("struct"):
                self.struct()
                continue
            fn = self.function()
            if fn.name in functions:
                raise RppError(fn.line, f"function {fn.name} is defined twice")
            functions[fn.name] = fn
        return functions

    def struct(self):
        kind, name, line = self.take(kind="name")
        if name in self.structs or name in ("u64", "bool", "len"):
            raise RppError(line, f"{name} cannot be declared as a struct")
        self.take("{")
        fields = []
        while not self.accept("}"):
            field, type_ = self.typed_name()
            if field in dict(fields):
                raise RppError(line, f"{name} has two fields called {field}")
            if type_ in self.struct_names and type_ not in self.structs:
                raise RppError(line, f"declare {type_} before using it in {name}")
            fields.append((field, type_))
            if not self.accept(","):
                self.take("}")
                break
        if not fields:
            raise RppError(line, f"{name} needs at least one field")
        self.structs[name] = fields

    def typed_name(self):
        name = self.take(kind="name")[1]
        self.take(":")
        if self.accept("["):
            self.take("u64")
            self.take("]")
            return name, "[u64]"
        type_tok = self.take(kind="name")
        if type_tok[1] not in {"u64", "bool"} | self.struct_names:
            raise RppError(type_tok[2], f"unknown type {type_tok[1]}")
        return name, type_tok[1]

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
        while self.peek[1] in ("requires", "ensures", "effects"):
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
        return Function(name, line, params, result, requires, ensures, effects, body)

    def block(self):
        line = self.take("{")[2]
        statements, value = [], None
        while not self.accept("}"):
            kind, text, at = self.peek
            if self.accept("let"):
                mutable = self.accept("mut")
                name = self.take(kind="name")[1]
                self.take("=")
                statements.append(("let", at, name, mutable, self.expr()))
                self.take(";")
            elif self.accept("while"):
                statements.append(self.loop(at))
            elif kind == "name" and self.tokens[self.i + 1][1] == "=":
                self.i += 2
                statements.append(("assign", at, text, self.expr()))
                self.take(";")
            else:
                if text == "if":
                    # An if whose blocks have no value is a statement.
                    start = self.i
                    _, _, cond, then, other = self.primary()
                    if then[3] is None and (other is None or other[3] is None):
                        statements.append(("when", at, cond, then, other))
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

    def field_value(self):
        _, field, line = self.take(kind="name")
        self.take(":")
        return ("init", line, field, self.expr())

    def primary(self):
        kind, text, line = self.take()
        if kind == "str":    # "ab" is shorthand for [97, 98]
            return ("array", line, [("int", line, byte)
                                    for byte in text[1:-1].encode("utf-8")])
        if text == "[":
            return ("array", line, self.items("]"))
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
            other = self.block() if self.accept("else") else None
            return ("if", line, cond, then, other)
        if kind == "name":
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


def parse(source):
    return Parser(source).program()
