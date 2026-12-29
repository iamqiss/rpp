"""Parse an R++ file with the parser written in R++, and print the tree.

    python tools/parse.py examples/bank.rpp

A tree is (kind, text, children).
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from rpp.checker import check        # noqa: E402
from rpp.interp import call          # noqa: E402
from rpp.syntax import parse         # noqa: E402

# Kinds whose text carries meaning. For the rest it only marks a position.
NAMED = {"Int", "Bool", "Var", "Binary", "Call", "Field", "Struct", "Init",
         "Variant", "Name", "Arm", "Let", "LetMut", "Assign", "Type",
         "StructDecl", "FieldDecl", "EnumDecl", "VariantDecl", "Function",
         "Extern", "Param", "Result", "Import"}
# The order in which a function's parts are listed.
PARTS = ["Param", "Result", "Requires", "Ensures", "Effects", "Decreases",
         "Block", "ValueBlock"]


def load():
    source = (ROOT / "examples" / "selfparser.rpp").read_text(encoding="utf-8")
    reader = parse(source)
    assert not check(reader)
    return reader


def normal(kind, text, children, data, start, end):
    """One node, written the way the Python parser would see it."""
    if kind == "Text":      # "ab" means [97, 98]
        items = tuple(("Int", str(byte), ()) for byte in data[start + 1:end - 1])
        return ("Array", "", items)
    if kind == "Int":
        text = str(int(text))
    if kind == "Type":
        text = "".join(text.split())
    if kind in ("Function", "Extern"):
        children = sorted(children, key=lambda child: PARTS.index(child[0]))
    if kind == "Effects":
        children = sorted(set(children))
    return (kind, text if kind in NAMED else "", tuple(children))


def parse_with_rpp(reader, source):
    """The declarations of a program, or ValueError."""
    data = source.encode()
    result = call(reader, "parse_program", [tuple(data)])
    if result.name == "Error":
        raise ValueError(f"cannot parse the file at byte {result.payload}")
    nodes = [(n.fields["kind"].name, n.fields["from"], n.fields["to"],
              n.fields["count"]) for n in result.payload]
    return build(nodes, data)


def build(nodes, data):
    """Turn the list of (kind, from, to, count) back into nested trees."""
    stack = []
    for kind, start, end, count in nodes:
        children = stack[len(stack) - count:]
        del stack[len(stack) - count:]
        text = data[start:end].decode(errors="replace")
        stack.append(normal(kind, text, children, data, start, end))
    return stack


def show(tree, depth=0):
    kind, text, children = tree
    print("  " * depth + kind + (f" {text}" if text else ""))
    for child in children:
        show(child, depth + 1)


def main(argv):
    if len(argv) != 1:
        print("usage: python tools/parse.py FILE.rpp")
        return 2
    source = pathlib.Path(argv[0]).read_text(encoding="utf-8")
    for tree in parse_with_rpp(load(), source):
        show(tree)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
