"""The lexer written in R++ must agree with the Python lexer."""
import glob
import random
import unittest

from rpp.checker import check
from rpp.interp import call
from rpp.prover import panic_errors, verify
from rpp.syntax import RppError, lex, parse

KINDS = {"Keyword": "kw", "Word": "name", "Number": "int",
         "Text": "str", "Symbol": "op"}
PIECES = ["fn", "let", "iff", "if", "decreases", "x_1", "_", "12", "0", " ", " ",
          "\n", "\t", "//", "// c $", "/", '"', '"a b"', "\\", "-", ">", "=",
          "<", "!", "&", "|", ":", ".", "(", ")", "{", "}", "[", "]", ",", ";",
          "+", "*", "%", "$", "#"]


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


if __name__ == "__main__":
    unittest.main()
