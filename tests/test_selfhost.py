"""The lexer written in R++ must agree with the Python lexer."""
import ast
import glob
import os
import random
import subprocess
import tempfile
import unittest

from rpp.cgen import find_compiler, generate
from rpp.checker import check
from rpp.interp import call, show
from rpp.prover import panic_errors, verify
from rpp.syntax import RppError, lex, parse
from tools.effects import load as load_effects
from tools.effects import messages, with_imports
from tools.outline import load as load_outline
from tools.outline import outline
from tools.parse import build, parse_with_rpp
from tools.parse import load as load_parser
from tools.pytree import declarations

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


TAGS = {"let": "Let", "assign": "Assign", "while": "While",
        "when": "If", "cases": "Match"}


def outline_from_python(source):
    """What the Python parser sees, in the form the R++ reader reports."""
    program = parse(source, "examples")
    found = [("Struct", name, len(fields), ())
             for name, fields in program.structs.items() if name in program.own]
    found += [("Enum", name, len(variants), ())
              for name, variants in program.enums.items() if name in program.own]
    for fn in program.values():
        if fn.name not in program.own:
            continue
        body = ()
        if fn.body is not None:
            _, _, statements, value = fn.body
            body = tuple(TAGS[statement[0]] for statement in statements)
            if value is not None:
                last = {"if": "If", "match": "Match"}.get(value[0], "Value")
                body += (last,)
        found.append(("Function", fn.name, len(fn.params), body))
    return sorted(found)


class OutlineTests(unittest.TestCase):
    """The outline reader written in R++ must agree with the Python parser."""

    @classmethod
    def setUpClass(cls):
        cls.reader = load_outline()
        assert check(cls.reader) == []

    def test_it_is_panic_free(self):
        self.assertEqual(panic_errors(self.reader, verify(self.reader)), [])

    def test_reads_every_example_including_itself(self):
        for path in glob.glob("examples/*.rpp"):
            source = read(path)
            self.assertEqual(sorted(outline(self.reader, source)),
                             outline_from_python(source), path)

    def test_broken_files_are_reported(self):
        for source in ["fn f( ", "struct P { x: u64", "}", "fn"]:
            with self.assertRaises(ValueError, msg=source):
                outline(self.reader, source)


# Prints every node of the tree, so it can be compared with Python's.
DRIVER = r"""#include <stdio.h>
#include <stdlib.h>
#include "selfparser.h"
int main(int argc, char **argv) {
    static uint64_t bytes[1 << 20];
    FILE *file = fopen(argv[1], "rb");
    size_t n = 0;
    for (int c; file && (c = fgetc(file)) != EOF;) bytes[n++] = (uint64_t)c;
    rpps_Output out = rpp_parse_program((rt_slice){bytes, n, 0});
    if (out.tag != rppv_Output__Tree) return 1;
    const rpps_Node *node = out.u.p_Tree.data;
    for (uint64_t i = 0; i < out.u.p_Tree.len; i++)
        printf("%d %d %d %d\n", (int)node[i].f_kind.tag, (int)node[i].f_from,
               (int)node[i].f_to, (int)node[i].f_count);
    return 0;
}
"""


class FullParserTests(unittest.TestCase):
    """The parser written in R++ must build the same trees as Python's."""

    @classmethod
    def setUpClass(cls):
        cls.parser = load_parser()

    def test_it_is_panic_free_and_always_ends(self):
        self.assertEqual(panic_errors(self.parser, verify(self.parser)), [])

    def test_interpreted(self):
        for path in ["examples/bank.rpp", "examples/loops.rpp"]:
            source = read(path)
            self.assertEqual(sorted(parse_with_rpp(self.parser, source)),
                             sorted(declarations(source)), path)
        for source in ["fn f( ", "fn f() -> (r: u64) effects {} { 1 < 2 < 3 }"]:
            with self.assertRaises(ValueError, msg=source):
                parse_with_rpp(self.parser, source)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_reads_every_example_including_itself(self):
        kinds = [name for name, _ in self.parser.enums["Kind"]]
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "selfparser")
            texts = [*generate(self.parser, "selfparser"), DRIVER]
            for suffix, text in zip((".h", ".c", "_driver.c"), texts):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-DRPP_NO_MAIN",
                            "-o", program, program + ".c",
                            program + "_driver.c"], check=True)
            whole = os.path.join(folder, "whole.rpp")
            for path in glob.glob("examples/*.rpp"):
                # "Name {" is a struct only if the parser has seen it declared,
                # so hand over the imports too, as the checker does.
                parts = with_imports(path)
                data = "\n".join(text for _, text in parts).encode()
                with open(whole, "wb") as handle:
                    handle.write(data)
                done = subprocess.run([program, whole], capture_output=True,
                                      text=True, check=True)
                nodes = [(kinds[int(k)], int(a), int(b), int(c)) for k, a, b, c
                         in map(str.split, done.stdout.splitlines())]
                wanted = [tree for name, text in parts
                          for tree in declarations(text, os.path.dirname(name))]
                self.assertEqual(sorted(build(nodes, data)), sorted(wanted), path)


def messages_from_python(source):
    found = [error.split(": ", 1) for error in check(parse(source))]
    return {(int(line.split()[1]), message) for line, message in found}


class EffectCheckerTests(unittest.TestCase):
    """The effect checker written in R++ must agree with the Python one."""

    @classmethod
    def setUpClass(cls):
        cls.checker = load_effects()

    def test_it_is_panic_free_and_always_ends(self):
        self.assertEqual(panic_errors(self.checker, verify(self.checker)), [])

    def test_agrees_with_python_on_broken_rules(self):
        head = ("extern fn send(a: u64) -> (r: u64) effects { net };\n")
        for body, effects, extra in [
                ("send(a)", "net", ""), ("send(a)", "", ""),
                ("len(push([1], a))", "", ""), ("len([a])", "alloc", ""),
                ("len([1, 2])", "", ""), ("ghost(a)", "", ""),
                ("send(a, a)", "net", ""), ("f(a)", "", ""),
                ("f(a)", "diverge", ""), ("a", "magic", ""),
                ("a", "net", " requires { send(a) == 0 }"),
                ("a", "alloc", " requires { len([a]) == 1 }")]:
            source = (head + "fn f(a: u64) -> (r: u64)%s effects { %s } { %s }\n"
                      % (extra, effects, body))
            self.assertEqual(set(messages(self.checker, source)),
                             messages_from_python(source), source)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_checker_reads_files(self):
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "effects")
            for suffix, text in zip((".h", ".c"), generate(self.checker, "effects")):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            for path, status, words in [
                    ("examples/effects.rpp", 0, "only what it declares"),
                    ("examples/sneaky.rpp", 1, "line 7: add calls upload"),
                    ("examples/no_such.rpp", 2, "cannot read")]:
                done = subprocess.run([program, path], capture_output=True, text=True)
                self.assertEqual(done.returncode, status, path)
                self.assertIn(words, done.stdout)


class CheckerTests(unittest.TestCase):
    """The checker written in R++: types and effects together."""

    @classmethod
    def setUpClass(cls):
        path = "examples/check.rpp"
        cls.checker = parse(read(path), "examples")
        assert check(cls.checker) == []
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.program = os.path.join(cls.folder.name, "check")
        if find_compiler():
            for suffix, text in zip((".h", ".c"), generate(cls.checker, "check")):
                with open(cls.program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", cls.program,
                            cls.program + ".c"], check=True)

    def run_on(self, path):
        done = subprocess.run([self.program, path], capture_output=True, text=True)
        return done.returncode, done.stdout

    def test_it_is_panic_free_and_always_ends(self):
        self.assertEqual(panic_errors(self.checker, verify(self.checker)), [])

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_every_example_but_sneaky_is_clean(self):
        for path in glob.glob("examples/*.rpp"):
            status, output = self.run_on(path)
            self.assertEqual(status, int("sneaky" in path), path + output)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_finds_the_mistakes_python_finds(self):
        head = ("struct P { x: u64 }\nenum E { A, B(u64) }\n")
        path = os.path.join(self.folder.name, "case.rpp")
        for body in [
                "a", "true", "nope", "a + true", "!a", "a < a", "P { x: 1 }.x",
                "P { }.x", "P { x: true }.x", "a.x", "a[0]", "[1, true][0]",
                "len(pop([]))", "len(push([1], true))", "let x = []; 1",
                "let x: u64 = true; x", "let x = 1; x = 2; x",
                "let mut x = 1; x = true; x", "let a = 1; a",
                "if a { 1 } else { 2 }", "if true { 1 }",
                "match E::A { E::A => 1 }", "match E::A { E::A => 1, _ => true }",
                "match E::B(a) { E::A => 1, E::B(n) => n }",
                "match E::B(a) { E::A => 1, E::B => 2 }",
                "while a { } 1", "while true { 1 } 2"]:
            source = head + ("fn f(a: u64) -> (r: u64) "
                             "effects { alloc, diverge } { %s }\n" % body)
            with open(path, "w", encoding="utf-8") as out:
                out.write(source)
            status, output = self.run_on(path)
            self.assertEqual(status, int(bool(check(parse(source)))), body + output)


if __name__ == "__main__":
    unittest.main()
