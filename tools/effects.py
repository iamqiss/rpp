"""Check effects with the checker written in R++.

    python tools/effects.py examples/sneaky.rpp
"""
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from rpp.checker import check                          # noqa: E402
from rpp.interp import call                            # noqa: E402
from rpp.syntax import Parser, parse                   # noqa: E402


def load():
    path = ROOT / "examples" / "effects.rpp"
    reader = parse(path.read_text(encoding="utf-8"), str(path.parent))
    assert not check(reader)
    return reader


def with_imports(path, done=None):
    """The source of a file and everything it imports, imports first."""
    done = set() if done is None else done
    path = os.path.normpath(path)
    if path in done:
        return []
    done.add(path)
    source = pathlib.Path(path).read_text(encoding="utf-8")
    parts = []
    for name, _ in Parser(source).imports():
        parts += with_imports(os.path.join(os.path.dirname(path), name), done)
    return parts + [(path, source)]


def messages(checker, source):
    """(line, message) for every problem the R++ checker finds."""
    data = source.encode()
    verdict = call(checker, "check_source", [tuple(data)])
    if verdict.name == "Unreadable":
        raise ValueError(f"cannot parse the program at byte {verdict.payload}")

    def text(span):
        return data[span.fields["from"]:span.fields["to"]].decode()

    found, missing = [], {}
    for problem in verdict.payload.fields["problems"]:
        f = problem.fields
        rule, line = f["rule"].name, f["line"]
        within, name, other = text(f["within"]), text(f["name"]), text(f["other"])
        if rule == "MissingEffect":    # one message for all that are missing
            missing.setdefault((line, within, name), set()).add(other)
        elif rule == "ArgumentCount":
            special = {"len": "len takes 1 argument", "pop": "pop takes 1 list",
                       "push": "push takes a list and a value"}
            found.append((line, special.get(
                name, f"{name} takes {f['count']} arguments")))
        else:
            found.append((line, {
                "UnknownFunction": f"unknown function {name}",
                "ImpureContract": f"contracts must be pure, but {name} has effects",
                "ListInContract": "contracts cannot build lists at run time",
                "NeedsAlloc": f"{within} builds a list at run time, "
                              "so it needs the alloc effect",
                "UnknownEffect": f"unknown effect: {name}",
                "Endless": f"{within} is recursive, so it needs decreases "
                           "or the diverge effect",
            }[rule]))
    for (line, within, name), effects in missing.items():
        found.append((line, f"{within} calls {name} but does not declare: "
                            f"{', '.join(sorted(effects))}"))
    return sorted(set(found))


def main(argv):
    if len(argv) != 1:
        print("usage: python tools/effects.py FILE.rpp")
        return 2
    parts = with_imports(argv[0])
    source = "\n".join(text for _, text in parts)
    found = messages(load(), source)
    for line, message in found:
        for path, text in parts:    # turn the line back into file and line
            height = text.count("\n") + 1
            if line <= height:
                where = f"{os.path.relpath(path)}: " if len(parts) > 1 else ""
                print(f"{where}line {line}: {message}")
                break
            line -= height
    if not found:
        print("every function does only what it declares")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
