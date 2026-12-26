import sys

from .checker import check
from .interp import call
from .prover import panic_errors, verify
from .syntax import RppError, parse


def main(argv):
    command = argv[0] if argv else None
    if not (command == "check" and len(argv) == 2
            or command == "run" and len(argv) in (2, 3)):
        print("usage: python -m rpp check FILE.rpp")
        print("       python -m rpp run FILE.rpp [INPUT]")
        return 2
    path = argv[1]
    try:
        with open(path, encoding="utf-8") as handle:
            functions = parse(handle.read())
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
        entry = functions.get("main")
        given = argv[2:]
        wanted = ["[u64]"] if given else []
        if entry is None or [kind for _, kind in entry.params] != wanted:
            print("run needs main() without INPUT, or main(x: [u64]) with INPUT")
            return 1
        args = [tuple(text.encode("utf-8", "surrogateescape")) for text in given]
        result = call(functions, "main", args)
        print(list(result) if isinstance(result, tuple) else result)
        return 0
    except RecursionError:
        print("stopped: recursion or nesting too deep for this prototype")
    except (RppError, OSError) as error:
        print(error)
    return 1


sys.exit(main(sys.argv[1:]))
