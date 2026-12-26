# R++

An experimental systems language inspired by Anthropic's Rattle. This is an
independent project, not an Anthropic one.

**Status: milestone 0.** A tiny core with `u64` and `bool`, effect checking and
contracts tested at run time. Nothing is proven yet, and it does not compile to
machine code.

## Run it

Needs Python 3.8+ and no other packages.

    python -m rpp check examples/bank.rpp
    python -m rpp run examples/bank.rpp
    python -m rpp check examples/sneaky.rpp          # rejected
    python -m rpp run examples/broken_promise.rpp    # fails at run time
    python -m unittest

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md).
