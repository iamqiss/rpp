import os
import subprocess
import sys

from .cgen import find_compiler, generate
from .checker import check
from .interp import call, show
from .prover import panic_errors, verify
from .syntax import RppError, parse


def build(functions, path):
    """Write C into ./build and compile it if possible."""
    stem = os.path.splitext(os.path.basename(path))[0]
    header, source = generate(functions, stem)
    os.makedirs("build", exist_ok=True)
    for suffix, text in ((".h", header), (".c", source)):
        with open(os.path.join("build", stem + suffix), "w", encoding="utf-8") as out:
            out.write(text)
    print(f"wrote build/{stem}.c and build/{stem}.h")
    entry = functions.get("main")
    if entry is None or [k for _, k in entry.params] not in ([], ["[u64]"]):
        return 0
    if any(f.body is None for f in functions.values()):
        print("link it yourself with C code for the extern functions")
        return 0
    compiler = find_compiler()
    if compiler is None:
        print("no C compiler found (in Termux: pkg install clang)")
        return 1
    program = os.path.join("build", stem)
    done = subprocess.run([compiler, "-O2", "-std=c11", "-o", program, program + ".c"])
    if done.returncode:
        return 1
    print(f"built {program}")
    return 0


def main(argv):
    command = argv[0] if argv else None
    if not (command in ("check", "build") and len(argv) == 2
            or command == "run" and len(argv) in (2, 3)):
        print("usage: python -m rpp check|build FILE.rpp")
        print("       python -m rpp run FILE.rpp [INPUT]")
        return 2
    path = argv[1]
    try:
        with open(path, encoding="utf-8") as handle:
            functions = parse(handle.read(),
                              os.path.dirname(os.path.abspath(path)))
        errors = check(functions)
        if not errors:
            results = verify(functions)
            errors = panic_errors(functions, results)
        if errors:
            print("\n".join(errors))
            return 1
        if command == "check":
            unproven = [r for r in results if not r[0]]
            foreign = [f.name for f in functions.values() if f.body is None]
            print("build report")
            print(f"  proven    {len(results) - len(unproven)}")
            print(f"  checked   {len(unproven)} at run time")
            for _, line, what, _ in unproven:
                print(f"    line {line}: {what}")
            print(f"  assumed   {len(foreign)} foreign functions {' '.join(foreign)}")
            return 0
        if command == "build":
            return build(functions, path)
        entry = functions.get("main")
        given = argv[2:]
        wanted = ["[u64]"] if given else []
        if entry is None or [kind for _, kind in entry.params] != wanted:
            print("run needs main() without INPUT, or main(x: [u64]) with INPUT")
            return 1
        args = [tuple(text.encode("utf-8", "surrogateescape")) for text in given]
        result = call(functions, "main", args)
        if "io" in entry.effects and entry.result[1] in ("u64", "bool"):
            # A main that prints for itself returns the exit status.
            if entry.result[1] == "bool":
                return 0 if result else 1
            return min(result, 255)
        print(show(result))
        return 0
    except RecursionError:
        print("stopped: recursion or nesting too deep for this prototype")
    except (RppError, OSError) as error:
        print(error)
    return 1


sys.exit(main(sys.argv[1:]))
