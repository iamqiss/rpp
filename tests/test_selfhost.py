"""The lexer written in R++ must agree with the Python lexer."""
import ast
import glob
import random
import unittest

from rpp.checker import check
from rpp.interp import call, show
from rpp.prover import panic_errors, verify
from rpp.syntax import RppError, lex, parse

KINDS = {"Keyword": "kw", "Word": "name", "Number": "int",
         "Text": "str", "Symbol": "op"}
PIECES = ["fn", "let", "iff", "if", "decreases", "x_1", "_", "12", "0", " ", " ",
          "\n", "\t", "//", "// c $", "/", '"', '"a b"', "\\", "-", ">", "=",
          "<", "!", "&", "|", ":", ".", "(", ")", "{", "}", "[", "]", ",", ";",
          "+", "*", "%", "$", "#"]


OPERATORS = {ast.Add: "Add", ast.Sub: "Sub", ast.Mult: "Mul"}


def postorder(node):
    """Python's tree for a sum, in the order the R++ parser lists nodes."""
    if isinstance(node, ast.Constant):
        return [f"Node::Number({node.value})"], node.value
    left, a = postorder(node.left)
    right, b = postorder(node.right)
    name = OPERATORS[type(node.op)]
    value = {"Add": a + b, "Sub": a - b, "Mul": a * b}[name] if None not in (a, b) else None
    if value is not None and not 0 <= value < 2**64:
        value = None
    return left + right + [f"Node::Apply(Op::{name})"], value


def read(path):
    with open(path, encoding="utf-8") as handle:
        return handle.read()


class SelfHostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lexer = parse(read("examples/lexer.rpp"))
        assert check(cls.lexer) == []

    def lex_with_rpp(self, source):
        data = source.encode()
        return [(KINDS.get(t.fields["kind"].name, "unknown"),
                 data[t.fields["from"]:t.fields["to"]].decode(errors="replace"),
                 t.fields["line"])
                for t in call(self.lexer, "lex", [tuple(data)])]

    def test_it_is_panic_free(self):
        self.assertEqual(panic_errors(self.lexer, verify(self.lexer)), [])

    def test_lexes_every_example_including_itself(self):
        paths = glob.glob("examples/*.rpp")
        self.assertIn("examples/lexer.rpp", [p.replace("\\", "/") for p in paths])
        for path in paths:
            source = read(path)
            self.assertEqual(self.lex_with_rpp(source), lex(source)[:-1], path)

    def test_random_input(self):
        rng = random.Random(11)
        for _ in range(300):
            source = "".join(rng.choice(PIECES) for _ in range(rng.randint(0, 14)))
            found = self.lex_with_rpp(source)
            try:
                wanted = lex(source)[:-1]
            except RppError:    # Python stops, R++ marks the byte and goes on
                self.assertIn("unknown", [kind for kind, _, _ in found], source)
                continue
            self.assertEqual(found, wanted, repr(source))


class ParserTests(unittest.TestCase):
    """The parser written in R++ must build the tree Python builds."""

    @classmethod
    def setUpClass(cls):
        cls.parser = parse(read("examples/tree.rpp"))
        assert check(cls.parser) == []

    def parse_with_rpp(self, text):
        return show(call(self.parser, "main", [tuple(text.encode())]))

    def test_it_is_panic_free(self):
        self.assertEqual(panic_errors(self.parser, verify(self.parser)), [])

    def test_agrees_with_python(self):
        rng = random.Random(5)

        def expression(depth):
            if depth == 0 or rng.random() < .3:
                return rng.choice(["0", "1", "2", "9", "4294967296"])
            if rng.random() < .2:
                return f"({expression(depth - 1)})"
            return f"{expression(depth - 1)} {rng.choice('+-*')} {expression(depth - 1)}"

        for _ in range(200):
            text = expression(4)
            nodes, value = postorder(ast.parse(text, mode="eval").body)
            value = "Impossible" if value is None else f"Is({value})"
            self.assertEqual(
                self.parse_with_rpp(text),
                f"Output::Tree(Tree {{ nodes: [{', '.join(nodes)}], "
                f"value: Value::{value} }})", text)

    def test_mistakes_are_located(self):
        for text, at in [("", 0), ("1 +", 3), ("1 2", 2), ("(1", 0), ("1)", 1)]:
            self.assertEqual(self.parse_with_rpp(text), f"Output::Error({at})", text)

    def test_deep_nesting(self):
        text = "(" * 2000 + "7" + ")" * 2000
        self.assertIn("value: Value::Is(7)", self.parse_with_rpp(text))


if __name__ == "__main__":
    unittest.main()
