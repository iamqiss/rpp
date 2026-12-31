# Roadmap

- [x] 0. Parser, types, effects, run-time contracts
- [x] 1. Written semantics for the core language (informal)
- [x] 2. Prove simple contracts (built-in linear prover)
- [ ] 2b. Optional SMT solver for what the built-in prover cannot settle
- [x] 3a. Read-only slices with bounds proofs
- [x] 3b. Loops with invariants and termination measures
- [x] 3c. Unproven checks require the panic effect
- [ ] 3d. Mutable slices and ownership
- [x] 4. Compile to C, so it can be called from C
- [ ] 4b. Call it from Rust
- [x] 5. A panic-free number parser (its output is tested, not proven)
- [x] 6a. Structs
- [x] 6b. Enums and `match`
- [x] 6c. Growable lists
- [x] 6d. The lexer, written in R++
- [x] 6e. An expression parser written in R++, with the tree in a list
- [x] 6f. An outline reader in R++: every declaration and statement
- [x] 6g. Recursion that is proven to end
- [x] 6h. The full parser, written in R++
- [x] 6i. Imports, and the effect checker written in R++
- [x] 6j. File access and text output
- [x] 6k. The type checker, written in R++
- [ ] 6l. The C backend, written in R++: self-hosting without the prover
- [ ] 6m. The prover, written in R++
- [ ] 6. Self-hosting: rewrite R++ in R++ (needs the steps above)

Later: the bare-metal profile, then the hosted profile.
