# Race record backing: fifth-player blocker

This research applies only to MK8D v4.0.0, main build ID
`2C336A9BCF79C3040CE506CDD391B578`. Offsets below are relative to the
loaded main module. The active 155-record patch deliberately leaves the M4
scene capacity at four; it has been tested in a four-viewport race. No
eight-player race is verified.

The owner allocator at `+0x425B04` requests `0xD30` bytes at `+0x425B7C`.
Its constructor at `+0x42FB18` builds four rows at stride `0x138`, beginning
at backing `+0x568`. The constructor loop ends at displacement `0x3A8`,
which is four iterations. The owner stores the backing pointer at `+0x70`.

The record's pointer field is at row `+0x08`, or backing
`+0x570 + index * 0x138`. A GDB write watchpoint on the first field caught
main `+0x4298CC` storing x0 to `[x20+8]`: its `x20` was backing
`+0x568`, and the pointer changed from zero to a nonzero allocation. The
producer is the call to `+0x890BD8` at `+0x4298C4`. The row virtual
initializer resolves to `+0x42CC54`; it consumes that pointer, allocates
a `0x278` layout object, and does not create the pointer.

Changing the M4 scene count at `+0x4BCB04` beyond four with the earlier
patch crashes at address `0xC0` in the fifth-player path. A later live
breakpoint corrected the initial interpretation of that fault: main
`+0x13D234` tail-calls `+0x147F18` with `x0=0`, `w1=4` because its player
table count at `+0xC0` is still four. The crash occurs at the caller's
load of `[x19+0xC0]` (`+0x147F4C`), before the call to `+0x42752C` and
the indexed row reader `+0x430CEC`. The latter remains an independent
high-player storage risk, not a proven cause of this first crash. The
count-eight test patch was removed from the safe branch.

Growing the backing allocation alone is unsafe. Four additional rows
would extend through backing `+0xF20`, but the original allocation has
different native subobjects at `+0xA48`, `+0xB30`, and `+0xC18`, and other
code uses its original tail. High-player records need independent storage
and audited access paths (or a full owner-layout redesign) after the
earlier player-table blocker is solved. The record writer at `+0x4298CC`
and its callers are the next places to trace for a sidecar approach;
replaying the virtual initializer alone cannot create the pointer.

The isolated runtime's diagnostic JSON (`analysis/record-writer.json` in the local test profile) is kept locally.
It contains process-specific virtual addresses, so it is not used by the
patch generator.
