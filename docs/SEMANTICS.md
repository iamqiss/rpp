# Core language semantics (informal)

## Values and evaluation
- Types are `u64`, `bool`, lists, structs and enums. Values never change,
  but a variable declared with `let mut` can be given a new one.
- A name cannot be declared again while it is in scope.
- Arguments and operands are evaluated left to right. `&&` and `||` skip the
  right side when the left side decides the answer.
- In code, `+ - *` stop the program if the result leaves the `u64` range.
  `/` and `%` stop it on division by zero.

## Lists
- `[T]` is a list of any type. `[1, 2, 3]` makes one, and an empty one needs a
  type: `let x: [u64] = [];`.
- `"abc"` is shorthand for the list of its UTF-8 bytes. No escapes yet.
- `len(s)` is its length and `s[i]` reads an item. Reading outside the list
  stops the program, in code and in contracts alike.
- `push(s, item)` is `s` with one more item. `s` itself never changes, so no
  ownership rules are needed. When it is safe, the item is added in place.
- `pop(s)` is `s` without its last item. `s` must not be empty.
- A list that only one variable ever sees can reuse popped space in compiled
  code. Otherwise a `push` after a `pop` copies the list.
- `push`, and a list literal with anything but plain numbers, need the `alloc`
  effect. Contracts cannot do either.
- The prover tracks lengths, and the items of literals and the last `push`.

## Structs
- `struct P { x: u64, ok: bool }`, made with `P { x: 1, ok: true }` and read
  with `p.x`. A field can be a `u64`, `bool`, slice or earlier struct.
- Structs cannot be compared, and one field cannot be assigned on its own:
  give a `mut` variable a whole new struct.
- A variable cannot share its name with a struct.

## Enums
- `enum T { Number(u64), End }`, made with `T::Number(1)` or `T::End`. A
  variant carries at most one value; use a struct to carry more.
- `match t { T::Number(n) => .., T::End => .. }` must cover every variant or
  end with `_`. Its arms are either all values or all statements.
- Enums cannot be compared with `==` or contain themselves.

## Recursion
- `decreases { n }` before the body gives a function's measure.
- Every call that can lead back to the function must have a smaller measure
  than the one the function started with, and not below zero.
- This is proven or the program is rejected. There is no run-time fallback.
- Contracts cannot call a function that leads back to their own.
- Ending is not the same as fitting on the stack, so keep the depth bounded,
  as `examples/descent.rpp` does. `extern` functions are assumed never to call
  back into R++.

## Loops
- `while cond invariant { .. } decreases { .. } { body }`
- Each `invariant` must hold before the first test and after every iteration.
- `decreases` must be zero or more when an iteration starts and get smaller
  during it, so the loop ends. A loop without it needs `diverge`.
- Both are proven where possible and otherwise tested while running.
- After a loop, a proof knows only the invariants and that `cond` is false
  about the variables the loop assigns.
- An `if` without a value is a statement. Outer variables can be assigned in
  statements, not inside an `if` that produces a value.

## Imports
- `import "file.rpp";` at the top of a file brings in that file's functions and
  types, but not its `main`. The path is relative to the importing file.
- All names share one space, so no two files may declare the same one.

## Contracts
- Arithmetic in `requires` and `ensures` uses mathematical integers, so it
  never wraps or overflows.
- `requires` is tested on every call and `ensures` on every return.
- Contracts may call only functions with no effects.

## Effects
- A caller must declare every effect of the functions it calls.
- A recursive function must declare `decreases` or `diverge`.

## What "proven" means
- No input that satisfies `requires` can make that check fail, assuming the
  function returns at all.
- A proof may use the `ensures` of a called function, because that was either
  proven or is tested before the call returns.
- The `ensures` of an `extern` function is assumed, never verified.
- The prover handles linear arithmetic. Apart from the cases below, it does
  not reason about products of two unknowns, `/` or `%`. It never marks a
  contract as proven if it calls a function or divides by anything but a
  nonzero number.
- Dividing by a positive number is understood: the quotient and remainder are
  bounded.
- `a * b` with two unknowns is proven to fit only when both are below
  4294967296, or after `b == 0 || a <= 18446744073709551615 / b`.

## Panic
- A function with any check that is not proven must declare `panic`. This
  covers arithmetic, division, indexing, `requires` at a call, `ensures`,
  invariants and loop measures. Callers inherit the effect.
- So a function without `panic` never stops on a failed check.
- A contract that calls a function, builds a slice or divides by anything but
  a nonzero number is never proven, so it needs `panic`.
- This does not cover running out of stack or memory: deep recursion can
  still crash. It also relies on every `extern` declaration being true.

## Files and output
- `read_file(path)` gives `[]` if the file cannot be read, else a list holding
  its bytes. It needs `alloc` and `fs`.
- `write_file(path, bytes)` needs `fs`. `print(bytes)` writes a line and needs
  `io`. Both return false if they fail.
- Contracts cannot do input or output.

## Program input and exit
- `run FILE INPUT` and compiled programs pass the bytes of `INPUT` to
  `main(x: [u64])`. No caller proves anything about `main`, so its `requires`
  is a check like any other.
- A `main` that declares `io` and returns a `u64` or `bool` prints nothing by
  itself: the result is the exit status.

## The compiler written in R++
`examples/compile.rpp` compiles itself. It differs from the Python one:
- It has no prover yet, so it proves nothing and does not ask for `panic` or
  prove that recursion ends. Every run-time check is still in the output.
- A contract whose numbers pass 128 bits stops the program.
- It enforces the type and effect rules, but not yet a few rarer ones, such as
  two functions with the same name.

## Trusted
The parser, checker, prover, C backend, C compiler and Python itself. The prover has tests, but no
formal proof of its own correctness. Proven checks still run for now.
