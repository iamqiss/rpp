import unittest

from rpp.checker import check
from rpp.interp import call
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


if __name__ == "__main__":
    unittest.main()
