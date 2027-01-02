# R++

An experimental systems language inspired by Anthropic's Rattle. This is an
independent project, not an Anthropic one.

**Status: early prototype.** A tiny core with `u64`, `bool`, lists, structs, enums, loops, effect checking
and a small prover for linear arithmetic. What it cannot prove is checked at run
time, and the function has to declare `panic`. It compiles to C. The rules are in
[docs/SEMANTICS.md](docs/SEMANTICS.md).

## Run it

Needs Python 3.8+ and no other packages.

    python -m rpp check examples/bank.rpp
    python -m rpp check examples/prove.rpp
    python -m rpp check examples/slices.rpp
    python -m rpp check examples/loops.rpp
    python -m rpp check examples/panic_free.rpp
    python -m rpp run examples/parser.rpp 2026
    python -m rpp run examples/bank.rpp
    python -m rpp check examples/sneaky.rpp          # rejected
    python -m rpp run examples/broken_promise.rpp    # fails at run time
    python -m unittest

## Native programs

Needs a C compiler (in Termux: `pkg install clang`).

    python -m rpp build examples/parser.rpp
    build/parser 2026
    python -m rpp build examples/calc.rpp
    build/calc "12 + 30 - 2"
    python -m rpp build examples/tokens.rpp
    build/tokens "12 + 30 - 2"

## Self-hosting

**R++ can compile itself.** `examples/compile.rpp` checks a program and writes
it as C. Its C output for its own source is saved in `bootstrap/rpp.c`, so the
compiler can be built with no Python at all:

    sh bootstrap.sh
    build/rpp examples/bank.rpp && cc build/out.c -o build/bank && build/bank

The prover is still written in Python.

The lexer and the parser are now written in R++ too. The parser builds the same
trees as the Python one, including for its own source:

    python -m rpp build examples/selfparser.rpp
    build/selfparser "$(cat examples/selfparser.rpp)"
    python tools/parse.py examples/bank.rpp    # print a tree

The effect checker is written in R++ as well, and imports the parser. Once
built, it reads files and reports problems without Python:

    python -m rpp build examples/effects.rpp
    build/effects examples/effects.rpp
    build/effects examples/sneaky.rpp

`check.rpp` adds types, so one program does both, and can check itself:

    python -m rpp build examples/check.rpp
    build/check examples/check.rpp

The lexer can lex itself:

    python -m rpp build examples/lexer.rpp
    build/lexer "$(cat examples/lexer.rpp)"

Next is an expression parser. It has no recursion, so it can take input nested
far deeper than Python's own parser accepts:

    python -m rpp build examples/tree.rpp
    build/tree "(1 + 2) * 3"

The outline reader lists every struct, enum, function and statement in a file,
its own source included:

    python tools/outline.py examples/outline.rpp

Recursion has to be proven to end. This parser does that without `diverge`:

    python -m rpp build examples/descent.rpp
    build/descent "2*(3+4)*5"

## License

[MIT](LICENSE)

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md).
