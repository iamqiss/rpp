"""The compiler written in R++ must be able to compile itself."""
import os
import shutil
import subprocess
import tempfile
import unittest

from rpp.cgen import RUNTIME, find_compiler, generate
from rpp.checker import check
from rpp.prover import panic_errors, verify
from rpp.syntax import parse


def load():
    with open("examples/compile.rpp", encoding="utf-8") as handle:
        program = parse(handle.read(), "examples")
    assert check(program) == []
    return program


class CompilerTests(unittest.TestCase):
    def test_runtime_file_matches_the_python_compiler(self):
        with open("runtime/rpp_runtime.c", encoding="utf-8") as handle:
            self.assertEqual(handle.read(),
                             RUNTIME.replace("FREE_ALL", "rpp_free_all"))

    def test_it_is_panic_free_and_always_ends(self):
        program = load()
        self.assertEqual(panic_errors(program, verify(program)), [])


@unittest.skipUnless(find_compiler(), "no C compiler")
class BootstrapTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        program = load()
        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.folder = cls.temporary.name
        for part in ("examples", "runtime"):
            shutil.copytree(part, os.path.join(cls.folder, part))
        os.mkdir(os.path.join(cls.folder, "build"))
        # Stage 0 is built by the Python compiler.
        for suffix, text in zip((".h", ".c"), generate(program, "stage0")):
            with open(os.path.join(cls.folder, "build", "stage0" + suffix),
                      "w", encoding="utf-8") as out:
                out.write(text)
        cls.cc("build/stage0.c", "build/stage0")
        # Stage 1 is the compiler compiled by itself.
        cls.first = cls.compile("build/stage0", "examples/compile.rpp")
        cls.cc("build/out.c", "build/stage1")

    @classmethod
    def cc(cls, source, output):
        subprocess.run([find_compiler(), "-std=c11", "-w", "-o", output, source],
                       cwd=cls.folder, check=True)

    @classmethod
    def compile(cls, compiler, path):
        subprocess.run([os.path.join(cls.folder, compiler), path], cwd=cls.folder,
                       check=True, capture_output=True)
        with open(os.path.join(cls.folder, "build", "out.c"), "rb") as handle:
            return handle.read()

    def run_program(self, source, *args):
        with open(os.path.join(self.folder, "case.rpp"), "w") as out:
            out.write(source)
        self.compile("build/stage1", "case.rpp")
        self.cc("build/out.c", "build/case")
        done = subprocess.run([os.path.join(self.folder, "build", "case"), *args],
                              capture_output=True, text=True)
        return done.returncode, done.stdout.strip()

    def test_compiling_itself_reaches_a_fixed_point(self):
        second = self.compile("build/stage1", "examples/compile.rpp")
        self.assertTrue(second == self.first, "stage 1 and stage 2 differ")

    def test_examples_behave_as_before(self):
        for name, args, output in [
                ("bank", [], "70"), ("loops", [], "60"),
                ("calc", ["12+30-2"], "Answer::Value(40)"),
                ("parser", ["12a"], "Parsed { ok: false, value: 0 }")]:
            with open(f"examples/{name}.rpp", encoding="utf-8") as handle:
                self.assertEqual(self.run_program(handle.read(), *args),
                                 (0, output), name)

    def test_measure_is_only_read_when_the_loop_runs(self):
        source = ("fn f(s: [u64]) -> (r: u64) effects {} {"
                  " while false decreases { s[9] } { } 1 }"
                  "fn main() -> (r: u64) effects {} { f([]) }")
        self.assertEqual(self.run_program(source), (0, "1"))


if __name__ == "__main__":
    unittest.main()
