import contextlib
import io
import os
import random
import subprocess
import tempfile
import unittest

from rpp.cgen import find_compiler, generate
from rpp.checker import check
from rpp.interp import call, show
from rpp.prover import panic_errors, verify
from rpp.syntax import RppError, parse


def load(source):
    functions = parse(source)
    return functions, check(functions)


class RppTests(unittest.TestCase):
    def run_main(self, source):
        functions, errors = load(source)
        self.assertEqual(errors, [])
        return call(functions, "main", [])

    def test_runs(self):
        self.assertEqual(self.run_main(
            "fn main() -> (r: u64) effects {} { let a = 2; a + 3 * 4 }"), 14)

    def test_effects_are_inherited(self):
        _, errors = load(
            "extern fn send() -> (r: bool) effects { net };"
            "fn f() -> (r: bool) effects {} { send() }")
        self.assertIn("does not declare: net", errors[0])

    def test_contracts_must_be_pure(self):
        _, errors = load(
            "extern fn send() -> (r: bool) effects { net };"
            "fn f() -> (r: bool) requires { send() } effects { net } { true }")
        self.assertIn("pure", errors[0])

    def test_recursion_needs_diverge(self):
        _, errors = load("fn f() -> (r: u64) effects {} { f() }")
        self.assertIn("diverge", errors[0])

    def test_requires_and_overflow(self):
        for source in (
            "fn f(x: u64) -> (r: u64) requires { x > 0 } effects {} { x }"
            "fn main() -> (r: u64) effects {} { f(0) }",
            "fn main() -> (r: u64) effects {} { 0 - 1 }",
        ):
            with self.assertRaises(RppError):
                self.run_main(source)

    def test_type_error(self):
        _, errors = load("fn f() -> (r: u64) effects {} { true }")
        self.assertIn("expected u64", errors[0])

    def proven(self, source):
        functions, errors = load(source)
        self.assertEqual(errors, [])
        return all(result[0] for result in verify(functions))

    def test_proves_guarded_subtraction(self):
        self.assertTrue(self.proven(
            "fn f(a: u64, b: u64) -> (r: u64) ensures { r <= a } effects {}"
            "{ if b <= a { a - b } else { 0 } }"))

    def test_does_not_prove_unsafe_code(self):
        for body in ("a - 1", "a + 1", "a * a", "10 / a"):
            self.assertFalse(self.proven(
                f"fn f(a: u64) -> (r: u64) effects {{}} {{ {body} }}"), body)

    def test_slice_bounds(self):
        head = "fn f(s: [u64], i: u64) -> (r: u64) effects {} "
        self.assertTrue(self.proven(
            head + "{ if i < len(s) { s[i] } else { 0 } }"))
        self.assertFalse(self.proven(head + "{ s[i] }"))
        self.assertFalse(self.proven(
            head + "{ if i <= len(s) { s[i] } else { 0 } }"))

    def test_contract_index_must_be_safe(self):
        self.assertFalse(self.proven(
            "fn f(s: [u64]) -> (r: u64) ensures { s[0] == s[0] }"
            " effects {} { 0 }"))

    def test_out_of_bounds_stops(self):
        with self.assertRaises(RppError):
            self.run_main("fn main() -> (r: u64) effects {} { [1, 2][2] }")

    LOOP = ("fn f(s: [u64]) -> (m: u64) effects {{}} {{"
            " let mut i = 0; let mut best = 0;"
            " while i < len(s) invariant {{ {inv} }} decreases {{ {dec} }} {{"
            "   if s[i] > best {{ best = s[i]; }} i = i + 1; }}"
            " best }}")

    def test_loop_is_proven(self):
        self.assertTrue(self.proven(
            self.LOOP.format(inv="i <= len(s)", dec="len(s) - i")))

    def test_wrong_invariant_is_not_proven(self):
        self.assertFalse(self.proven(
            self.LOOP.format(inv="i < len(s)", dec="len(s) - i")))

    def test_bad_measure_stops_the_loop(self):
        source = self.LOOP.format(inv="i <= len(s)", dec="i")
        self.assertFalse(self.proven(source))
        with self.assertRaises(RppError):
            self.run_main(source + "fn main() -> (r: u64) effects {} { f([1]) }")

    def test_loop_without_decreases_needs_diverge(self):
        _, errors = load("fn f() -> (r: u64) effects {} { while false {} 0 }")
        self.assertIn("diverge", errors[0])

    def test_only_mut_can_change(self):
        _, errors = load("fn f() -> (r: u64) effects {} { let x = 1; x = 2; x }")
        self.assertIn("not a mutable", errors[0])

    def test_assignment_in_if(self):
        self.assertEqual(self.run_main(
            "fn main() -> (r: u64) effects {} {"
            " let mut x = 1; if x == 1 { x = 5; } else { x = 9; } x }"), 5)

    def test_same_assignment_in_both_branches(self):
        self.assertFalse(self.proven(
            "fn f(y: u64, c: bool) -> (r: u64) ensures { r == 0 } effects {}"
            " { let mut x = 0; if c { x = y; } else { x = y; } x }"))

    def test_later_facts_cannot_justify_an_earlier_read(self):
        functions, errors = load(
            "fn f(s: [u64]) -> (r: u64) effects {} {"
            " let mut i = 0;"
            " while i < 1 decreases { s[0] } {"
            "   while false invariant { len(s) > 0 } decreases { 0 } {}"
            "   i = i + 1; } i }")
        self.assertEqual(errors, [])
        measure = [r for r in verify(functions) if "measure" in r[2]]
        self.assertFalse(measure[-1][0])

    def panics(self, source):
        functions, errors = load(source)
        self.assertEqual(errors, [])
        return panic_errors(functions, verify(functions))

    def test_unproven_check_needs_panic(self):
        source = "fn f(a: u64) -> (r: u64) effects {%s} { a + 1 }"
        self.assertIn("needs the panic effect", self.panics(source % "")[0])
        self.assertEqual(self.panics(source % "panic"), [])

    def test_callers_inherit_panic(self):
        _, errors = load(
            "fn f(a: u64) -> (r: u64) effects { panic } { a + 1 }"
            "fn g() -> (r: u64) effects {} { f(1) }")
        self.assertIn("does not declare: panic", errors[0])

    def test_main_requires_is_checked(self):
        self.assertIn("requires of main", self.panics(
            "fn main() -> (r: u64) requires { false } effects {} { 0 }")[0])

    def test_panic_free_example(self):
        with open("examples/panic_free.rpp", encoding="utf-8") as handle:
            source = handle.read()
        self.assertEqual(self.panics(source), [])
        self.assertTrue(self.proven(source))
        self.assertEqual(self.run_main(source), 60)

    def test_parser(self):
        with open("examples/parser.rpp", encoding="utf-8") as handle:
            source = handle.read()
        self.assertEqual(self.panics(source), [])
        self.assertTrue(self.proven(source))
        functions = parse(source)
        limit = 2**64
        for text in ["", "0", "007", "2026", "12a", "-1", " 1", str(limit - 1),
                     str(limit), "9" * 30]:
            fits = text.isdigit() and int(text) < limit
            result = call(functions, "main", [tuple(text.encode())])
            self.assertEqual(
                result.fields,
                {"ok": fits, "value": int(text) if fits else 0}, text)

    def test_strings_are_byte_slices(self):
        self.assertEqual(self.run_main(
            'fn main() -> (r: u64) effects {} { let s = "A//"; s[0] + len(s) }'), 68)

    def compiled(self, name, *args):
        """Build an example as C and run it."""
        with open(f"examples/{name}.rpp", encoding="utf-8") as handle:
            functions, errors = load(handle.read())
        self.assertEqual(errors, [])
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, name)
            for suffix, text in zip((".h", ".c"), generate(functions, name)):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            return subprocess.run([program, *args], capture_output=True, text=True)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_examples(self):
        for name, args, output in [
                ("bank", [], "70"), ("slices", [], "60"), ("loops", [], "60"),
                ("parser", ["2026"], "Parsed { ok: true, value: 2026 }"),
                ("parser", ["12a"], "Parsed { ok: false, value: 0 }"),
                ("calc", ["12 + 30 - 2"], "Answer::Value(40)"),
                ("calc", ["1 - 2"], "Answer::Error(4)"),
                ("descent", ["2*(3+4)*5"], "Answer::Value(70)"),
                ("tokens", ["1+2"],
                 "[Token::Number(1), Token::Plus, Token::Number(2)]")]:
            self.assertEqual(self.compiled(name, *args).stdout.strip(), output, name)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_checks_still_stop(self):
        done = self.compiled("broken_promise")
        self.assertEqual(done.returncode, 1)
        self.assertIn("line 3: double broke its promise", done.stderr)

    def test_c_backend_refuses_huge_contract_numbers(self):
        functions, errors = load(
            "fn f(a: u64) -> (r: u64) ensures { a * a >= r } effects {} { 0 }")
        self.assertEqual(errors, [])
        with self.assertRaises(RppError):
            generate(functions, "f")

    NESTED = ("struct Point { x: u64, y: u64 }"
              "struct Box { at: Point, open: bool, tags: [u64] }"
              "fn main() -> (r: Box) effects { alloc } {"
              " let mut b = Box { at: Point { y: 2, x: 1 }, open: false, tags: [] };"
              " if b.at.x < b.at.y {"
              "   b = Box { at: b.at, open: true, tags: [b.at.y] }; }"
              " b }")

    def test_structs_run_and_print(self):
        self.assertEqual(
            show(self.run_main(self.NESTED)),
            "Box { at: Point { x: 1, y: 2 }, open: true, tags: [2] }")

    def test_proofs_follow_struct_fields(self):
        head = ("struct P { x: u64 } fn f(p: P) -> (r: u64) effects {} ")
        self.assertTrue(self.proven(
            head + "{ if p.x < 9 { p.x + 1 } else { 0 } }"))
        self.assertFalse(self.proven(head + "{ p.x + 1 }"))

    def test_struct_mistakes(self):
        for body, message in [
                ("P { }.x", "needs each of these fields"),
                ("P { x: true }.x", "expected u64"),
                ("P { x: 1 }.y", "has no field y"),
                ("if P { x: 1 } == P { x: 1 } { 1 } else { 0 }", "compared")]:
            _, errors = load(
                "struct P { x: u64 } fn f() -> (r: u64) effects {} { %s }" % body)
            self.assertIn(message, errors[0], body)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_structs(self):
        functions = parse(self.NESTED)
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "boxes")
            for suffix, text in zip((".h", ".c"), generate(functions, "boxes")):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            done = subprocess.run([program], capture_output=True, text=True)
        self.assertEqual(done.stdout.strip(), show(self.run_main(self.NESTED)))

    SHAPE = ("enum Shape { Dot, Line(u64), Flag(bool) }"
             "fn size(s: Shape) -> (r: u64) ensures { r <= 10 } effects {} {"
             " match s { Shape::Dot => 0, Shape::Line(n) => if n < 10 { n } else { 10 },"
             " _ => 1 } }")

    def test_enums_run_and_print(self):
        source = self.SHAPE + (
            "fn main() -> (r: Shape) effects {} {"
            " let mut s = Shape::Line(size(Shape::Line(99)));"
            " match s { Shape::Line(n) => { s = Shape::Line(n + 1); } _ => {} }"
            " s }")
        self.assertEqual(show(self.run_main(source)), "Shape::Line(11)")
        self.assertTrue(self.proven(self.SHAPE))

    def test_match_mistakes(self):
        for arms, message in [
                ("E::A => 1", "does not cover E::B"),
                ("E::A => 1, E::A => 2, E::B(n) => n", "covered twice"),
                ("E::A => 1, E::B => 2", "wrong number of names"),
                ("_ => 1, E::A => 2", "must be the last")]:
            _, errors = load("enum E { A, B(u64) }"
                             "fn f(e: E) -> (r: u64) effects {} { match e { %s } }" % arms)
            self.assertIn(message, errors[0], arms)

    def test_calculator(self):
        with open("examples/calc.rpp", encoding="utf-8") as handle:
            source = handle.read()
        self.assertEqual(self.panics(source), [])
        functions = parse(source)
        for text, want in [("12 + 30 - 2", "Value(40)"), ("1 - 2", "Error(4)"),
                           ("12a", "Error(2)"), ("", "Error(0)"), ("1 +", "Error(3)")]:
            result = call(functions, "main", [tuple(text.encode())])
            self.assertEqual(show(result), "Answer::" + want, text)

    # b and c both grow from a, and must not see each other's items.
    FORK = ("fn main() -> (r: u64) effects { alloc, panic } {"
            " let a: [u64] = push(push([], 1), 2);"
            " let b = push(a, 10); let c = push(a, 20);"
            " b[2] * 100 + c[2] }")

    def test_push_never_changes_older_lists(self):
        self.assertEqual(self.run_main(self.FORK), 1020)

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_push_never_changes_older_lists(self):
        functions = parse(self.FORK)
        self.assertEqual(check(functions), [])
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "fork")
            for suffix, text in zip((".h", ".c"), generate(functions, "fork")):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            done = subprocess.run([program], capture_output=True, text=True)
        self.assertEqual(done.stdout.strip(), "1020")

    def test_list_mistakes(self):
        for body, effects, message in [
                ("len(push([1], 2))", "", "needs the alloc effect"),
                ("let x = 1; len([x])", "", "needs the alloc effect"),
                ("let x = []; 0", "", "write the type"),
                ("len(push([true], 2))", "alloc", "expected bool")]:
            _, errors = load(
                "fn f() -> (r: u64) effects { %s } { %s }" % (effects, body))
            self.assertIn(message, errors[0], body)

    def test_tokenizer(self):
        with open("examples/tokens.rpp", encoding="utf-8") as handle:
            source = handle.read()
        self.assertEqual(self.panics(source), [])
        functions = parse(source)
        result = call(functions, "main", [tuple(b"12 + x")])
        self.assertEqual(
            show(result), "[Token::Number(12), Token::Plus, Token::Unknown(120)]")

    def test_pop_needs_a_non_empty_list(self):
        head = "fn f(s: [u64]) -> (r: u64) effects { alloc } "
        self.assertTrue(self.proven(
            head + "{ if len(s) > 0 { len(pop(s)) } else { 0 } }"))
        self.assertFalse(self.proven(head + "{ len(pop(s)) }"))
        with self.assertRaises(RppError):
            self.run_main(
                "fn main() -> (r: u64) effects {} { len(pop(pop([1]))) }")

    def test_multiplication_needs_a_real_guard(self):
        source = ("fn f(a: u64, b: u64) -> (r: u64) effects {} {"
                  " if %s { a * b } else { 0 } }")
        limit = "18446744073709551615 / b"
        self.assertTrue(self.proven(source % f"b == 0 || a <= {limit}"))
        self.assertTrue(self.proven(source % "a < 4294967296 && b < 4294967296"))
        self.assertFalse(self.proven(source % f"b == 0 || a <= {limit} + 1"))
        self.assertFalse(self.proven(source % "a < 4294967296 || b < 4294967296"))

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_stack_reuse_keeps_other_lists(self):
        source = (
            "fn main() -> (r: u64) effects { alloc, panic } {"
            " let mut own: [u64] = []; let mut seen: [u64] = [];"
            " own = push(own, 1); own = pop(own); own = push(own, 7);"
            " seen = push(seen, 2); let before = seen;"
            " seen = pop(seen); seen = push(seen, 9);"
            " own[0] * 100 + before[0] * 10 + seen[0] }")
        functions = parse(source)
        self.assertEqual(check(functions), [])
        self.assertEqual(self.run_main(source), 729)
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "stack")
            for suffix, text in zip((".h", ".c"), generate(functions, "stack")):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            self.assertIn("v_own.list->used", text)
            self.assertNotIn("v_seen.list->used", text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            done = subprocess.run([program], capture_output=True, text=True)
        self.assertEqual(done.stdout.strip(), "729")

    COUNT = ("fn f(n: u64) -> (r: u64) %s effects {} decreases { n }"
             " { if n == 0 { 0 } else { f(%s) } }")

    def test_recursion_that_shrinks_is_accepted(self):
        self.assertEqual(self.panics(self.COUNT % ("", "n - 1")), [])

    def test_recursion_that_does_not_shrink_is_rejected(self):
        for ensures, argument in [("", "n"), ("", "n / 1"),
                                  # A false promise must not prove itself.
                                  ("ensures { false }", "n")]:
            errors = self.panics(self.COUNT % (ensures, argument))
            self.assertIn("closer to the end", errors[0], argument)

    def test_mutual_recursion(self):
        source = (
            "fn even(n: u64) -> (r: bool) effects {} decreases { 2 * n + %s }"
            " { if n == 0 { true } else { odd(n - 1) } }"
            "fn odd(n: u64) -> (r: bool) effects {} decreases { 2 * n }"
            " { if n == 0 { false } else { even(n - 1) } }")
        self.assertEqual(self.panics(source % "0"), [])
        self.assertTrue(self.panics(source % "5"))

    def test_contracts_cannot_recurse(self):
        _, errors = load(
            "fn f(n: u64) -> (r: bool) requires { f(n) } effects {}"
            " decreases { n } { true }")
        self.assertIn("leads back", errors[0])

    def test_recursive_parser(self):
        with open("examples/descent.rpp", encoding="utf-8") as handle:
            source = handle.read()
        self.assertEqual(self.panics(source), [])
        functions = parse(source)
        for text, want in [("2*(3+4)*5", "Value(70)"), (" 1 + 2 * 3 ", "Value(7)"),
                           ("(1", "Error(2)"), ("(" * 500, "Error(100)")]:
            result = call(functions, "main", [tuple(text.encode())])
            self.assertEqual(show(result), "Answer::" + want, text[:20])

    def test_each_way_through_is_proven(self):
        source = ("fn f(a: u64) -> (r: u64) ensures { r <= 10 } effects {} {"
                  " if a < 10 { a } else if a < 20 { %s } else { 10 } }")
        self.assertTrue(self.proven(source % "a - 10"))
        self.assertFalse(self.proven(source % "a"))

    def test_imports(self):
        with tempfile.TemporaryDirectory() as folder:
            def write(name, text):
                with open(os.path.join(folder, name), "w") as out:
                    out.write(text)

            write("lib.rpp", "struct P { x: u64 }"
                  "fn get(p: P) -> (r: u64) effects {} { p.x }"
                  "fn main() -> (r: u64) effects {} { 0 }")
            write("loop.rpp", 'import "loop.rpp";')
            functions = parse('import "lib.rpp";\n'
                              "fn main() -> (r: u64) effects {} { get(P { x: 42 }) }",
                              folder)
            self.assertEqual(check(functions), [])
            self.assertEqual(call(functions, "main", []), 42)
            with self.assertRaises(RppError):
                parse('import "loop.rpp";', folder)

    FILES = ('fn main(path: [u64]) -> (status: u64) effects { alloc, fs, io } {'
             ' let wrote = write_file(path, "hi");'
             ' let found = read_file(path);'
             ' let shown = len(found) == 1 && print(found[0]);'
             ' if wrote && shown { 0 } else { 7 } }')

    def test_files_and_output(self):
        functions, errors = load(self.FILES)
        self.assertEqual(errors, [])
        self.assertEqual(panic_errors(functions, verify(functions)), [])
        with tempfile.TemporaryDirectory() as folder:
            for name, status, shown in [("note", 0, "hi\n"), ("no/note", 7, "")]:
                path = os.path.join(folder, name).encode()
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    result = call(functions, "main", [tuple(path)])
                self.assertEqual((result, output.getvalue()), (status, shown))

    @unittest.skipUnless(find_compiler(), "no C compiler")
    def test_compiled_files_and_output(self):
        functions = parse(self.FILES)
        self.assertEqual(check(functions), [])
        with tempfile.TemporaryDirectory() as folder:
            program = os.path.join(folder, "files")
            for suffix, text in zip((".h", ".c"), generate(functions, "files")):
                with open(program + suffix, "w", encoding="utf-8") as out:
                    out.write(text)
            subprocess.run([find_compiler(), "-std=c11", "-o", program,
                            program + ".c"], check=True)
            for name, status, shown in [("note", 0, "hi\n"), ("no/note", 7, "")]:
                done = subprocess.run([program, os.path.join(folder, name)],
                                      capture_output=True, text=True)
                self.assertEqual((done.returncode, done.stdout), (status, shown))

    def test_output_needs_an_effect(self):
        _, errors = load('fn f() -> (r: bool) effects {} { print("x") }')
        self.assertIn("does not declare: io", errors[0])

    def test_proven_programs_never_fail(self):
        """Random programs: whatever is fully proven must run cleanly."""
        rng = random.Random(1)

        def expr(depth):
            if depth == 0 or rng.random() < 0.3:
                return rng.choice(["a", "b", "0", "1", "3"])
            x, y = expr(depth - 1), expr(depth - 1)
            if rng.random() < 0.3:
                test = rng.choice(["<", "<=", "==", "!="])
                return f"(if {x} {test} {y} {{ {expr(depth - 1)} }} else {{ {y} }})"
            return f"({x} {rng.choice('+-*')} {y})"

        verified = 0
        for _ in range(100):
            test = rng.choice(["<", "<=", "==", "!=", ">="])
            source = (
                "fn f(a: u64, b: u64) -> (r: u64) requires { a <= 4 && b <= 4 }"
                f" ensures {{ r {test} {expr(2)} }} effects {{}} {{ {expr(3)} }}")
            if self.proven(source):
                verified += 1
                functions = parse(source)
                for a in range(5):
                    for b in range(5):
                        call(functions, "f", [a, b])
        self.assertGreater(verified, 10)


if __name__ == "__main__":
    unittest.main()
