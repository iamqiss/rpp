import sys

from .checker import check
from .interp import call
from .syntax import RppError, parse


def main(argv):
    if len(argv) != 2 or argv[0] not in ("check", "run"):
        print("usage: python -m rpp check|run FILE.rpp")
        return 2
    command, path = argv
    try:
        with open(path, encoding="utf-8") as handle:
            functions = parse(handle.read())
        errors = check(functions)
        if errors:
            print("\n".join(errors))
            return 1
        if command == "check":
            clauses = sum(len(f.requires) + len(f.ensures)
                          for f in functions.values() if f.body)
            foreign = [f.name for f in functions.values() if f.body is None]
            print("build report")
            print("  proven    0 contract clauses (no prover yet)")
            print(f"  checked   {clauses} contract clauses, at run time")
            print(f"  assumed   {len(foreign)} foreign functions {' '.join(foreign)}")
            return 0
        entry = functions.get("main")
        if entry is None or entry.params:
            print("run needs a main function with no parameters")
            return 1
        print(call(functions, "main", []))
        return 0
    except RecursionError:
        print("stopped: recursion or nesting too deep for this prototype")
    except (RppError, OSError) as error:
        print(error)
    return 1


sys.exit(main(sys.argv[1:]))
