# Building the runtime faster

Two CMake options, both off by default. They change how the runtime is compiled, not the generated game code, whose
objects are used as they are (`NX_PREBUILT_MODULE_DIR`).

- `NX_PGO=generate` builds a runtime that counts what it executes. Every 900 presents it writes the counts to
  `LLVM_PROFILE_FILE` (the game is ended from outside, never by returning from main). Drive races with it, merge with
  `llvm-profdata merge -o mk8d.profdata *.profraw`, then build with `NX_PGO=<path>/mk8d.profdata`.
- `NX_LTO=ON` is ThinLTO over the runtime's files. It needs `-DCMAKE_LINKER=<lld-link>`.

A prebuilt `main` module needs `NX_PREBUILT_WIDE=ON` when it was built since NX_ULTRAWIDE exists: its build renames two
functions the runtime stands in for. Without the option such a build does not link.

Functions changed since the profile was taken are built without it, with no warning. Take a new one after larger changes.
The profile comes from running the game: it stays on this PC.

## Measured (8 players, 60 fps, one race each, 2026-12-24)

| Build | Replay of a step | Per draw |
|---|---|---|
| Release | 10.51 ms | 2.23 us |
| with the segment heap | 10.55 ms | 2.23 us |
| with the segment heap, NX_PGO and NX_LTO | 8.73 ms | 1.83 us |

The segment heap (`runtime/src/heap.manifest`) made no measurable difference.
