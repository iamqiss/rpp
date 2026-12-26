import sys

from .checker import check
from .interp import call
from .prover import panic_errors, verify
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
        if entry is None or entry.params:
            print("run needs a main function with no parameters")
            return 1
        result = call(functions, "main", [])
        print(list(result) if isinstance(result, tuple) else result)
        return 0
    except RecursionError:
        print("stopped: recursion or nesting too deep for this prototype")
    except (RppError, OSError) as error:
        print(error)
    return 1


sys.exit(main(sys.argv[1:]))
