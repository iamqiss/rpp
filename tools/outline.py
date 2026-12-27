"""Print the outline of an R++ file, using the reader written in R++.

    python tools/outline.py examples/lexer.rpp
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from rpp.interp import call          # noqa: E402
from rpp.syntax import parse         # noqa: E402

WORDS = {"Struct": ("struct", "fields"), "Enum": ("enum", "variants"),
         "Function": ("fn", "parameters")}


def load():
    path = ROOT / "examples" / "outline.rpp"
    return parse(path.read_text(encoding="utf-8"))


def outline(reader, source):
    """(kind, name, members, statement kinds) for each item, or an error."""
    data = source.encode()
    result = call(reader, "main", [tuple(data)])
    if result.name == "Error":
        raise ValueError(f"cannot read the file near byte {result.payload}")
    items = []
    for item in result.payload:
        f = item.fields
        name = data[f["from"]:f["to"]].decode()
        body = tuple(statement.name for statement in f["body"])
        items.append((f["kind"].name, name, f["members"], body))
    return items


def main(argv):
    if len(argv) != 1:
        print("usage: python tools/outline.py FILE.rpp")
        return 2
    source = pathlib.Path(argv[0]).read_text(encoding="utf-8")
    for kind, name, members, body in outline(load(), source):
        word, things = WORDS[kind]
        print(f"{word} {name}  ({members} {things})")
        if body:
            print("    " + " ".join(s.lower() for s in body))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
