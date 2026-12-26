# Core language semantics (informal)

## Values and evaluation
- Types are `u64` and `bool`. Values never change.
- Arguments and operands are evaluated left to right. `&&` and `||` skip the
  right side when the left side decides the answer.
- In code, `+ - *` stop the program if the result leaves the `u64` range.
  `/` and `%` stop it on division by zero.

## Contracts
- Arithmetic in `requires` and `ensures` uses mathematical integers, so it
  never wraps or overflows.
- `requires` is tested on every call and `ensures` on every return.
- Contracts may call only functions with no effects.

## Effects
- A caller must declare every effect of the functions it calls.
- Any recursive function must declare `diverge`.

## What "proven" means
- No input that satisfies `requires` can make that check fail, assuming the
  function returns at all.
- A proof may use the `ensures` of a called function, because that was either
  proven or is tested before the call returns.
- The `ensures` of an `extern` function is assumed, never verified.
- The prover handles linear arithmetic. It does not reason about products of
  two unknowns, `/` or `%`, and it never marks a contract as proven if it
  calls a function or divides by anything but a nonzero number.

## Trusted
The parser, checker, prover and Python itself. The prover has tests, but no
formal proof of its own correctness. Proven checks still run for now.
