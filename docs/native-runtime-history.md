# Native runtime history

Revision notes moved from the README on 2026-12-01, unchanged. Newer results are in
[native runtime progress](native-runtime-progress.md). Links below were written relative to the
repository root; they are rewritten here to point from `docs/`.

The current source recipe reduces [retained texture admission work](native-texture-snapshot-admission.md)
and fixes a tested pending-cancellation race. Its 57 native regression suites and
existing GPU controls pass. A balanced stationary gameplay comparison observes
17.81% less main-thread CPU work, with substantial process variance; presentation
remains near 16.67 ms. Independent rendering and the 8 ms/4 ms targets remain open.

**Release policy:** Public game-linked binaries are prohibited. Full native compatibility does not authorize downloadable game-linked executables. Audited authored source and game-free tooling only may be published after provenance review. Existing foundations prereleases, download assets and tags were removed; private development builds stay local. See [LEGAL.md](../LEGAL.md), [distribution audit](distribution-audit.md) and [build notes](native-builds.md).

The [MK8 native runtime integration](../integrations/belmante-runtime/README.md) uses static CPU modules and native Vulkan. R201 completes all three laps, the FINISH sequence and the results table without a fatal error. The native game commits its post-race save; a fresh process reloads an exact copy and reaches mode selection. A measured 11,280-frame racing window averages about 25 FPS (26.5 ms median interval), with profiling disabled and sparse readbacks enabled. Forty component suites, 2,327 native GPU checks and separate 300-check sync/cutoff regressions pass. The offline cache held 7,365 stages at the time (see R276 below for current coverage). No native release, tag or download is available. See [native runtime progress](native-runtime-progress.md) for the remaining verification gates.

R202 repeats the full race with the real native audio device processing at zero gain: first place, 15 points, over 129,000 completed audio packets and no reported mixer drops or underruns. Its observed racing window averages about 29 FPS; sustained full speed and subjective listening remain unverified.

A later repeat exposed another descriptor timing failure. R205 fixes a regression-backed stale empty-handle cache entry; the repeat race now finishes first with 15 points. Advancing results exposes a missing texture readback operation. R207 verifies the actual 480×270 native readback and reaches loading. R210/R212 address further replay-cache lifetime failures with regressions; actual second-course validation remains in progress. The successful races do not establish full gameplay stability.

R212 passes a 24,000-frame run through Stadium results and Water Park lap 2/3. A same-build control with frame-signature hashing off and sparse captures observes about 38.5 FPS over 3,900 course presentations; sustained 60 FPS, complete-cup coverage and human audio/control checks remain open. The chunked-submission experiment reaches the unchanged memory guard and is rejected.

R218 enables precise-query grouping by default after a verified R217 Stadium win and Water Park lap. Racing averages are 50.02 and 53.52 FPS, with median reporting windows near 59 FPS; sustained smooth 60 remains open. Exact sample-count and clear-exclusion regressions pass, and `NX_COALESCE_SAMPLE_QUERIES=0` retains the diagnostic fallback.

R220 fixes coarse Windows sleep timing and adds actual frame-delivery attribution
and reusable local driver-cache support. Same-executable tests reduce timer
overshoot, while racing remains variable around 47–50 FPS in the latest short
controls. Smooth 60 and correct 120 FPS gameplay remain performance goals.

R221 reduces focus-check contention; R222 shares fully revalidated positive
texture identities across descriptor copies. The latest clean R221 short course
control averages 52.36 FPS, with late windows at 60. The first R222 timing run was
affected by an unrelated build; its longer flight now verifies Stadium first and
Water Park lap 2/3. R223 reduces diagnostic readback stalls using cached coherent
memory and passes a 6,000-target game check; that course window averages 53.93 FPS.
R235 removes a 64 KiB allocation tail from exact 16-byte counter bindings and
strengthens timestamp-result visibility. The measured report uses 512 rather
than 66,048 upload bytes, with exact padded GPU-read regressions. Both allocation
modes pass 6,000-presentation game controls; course averages of 51.87 and 50.80
FPS show no demonstrated speed gain. The source recipe reconstructs 200 generic
files. R245 fixes worker-handle leaks and native thread descriptions, synchronizes
priority metadata and expands validation to 42 suites. Its default scheduling
control averages 57.28 FPS; optional native priority mapping remains off after
showing no demonstrated speed gain. R248 adds opt-in pipeline recipes that
prewarm the graphics pipelines a previous local flight used: with a covering
recipe file, draw-path pipeline creation falls from 0.7-1.1 s (warm driver cache)
or 12.9 s (cold) to 116 ms, and the worst course-load presentation from about
1.2 s to 0.5 s. No steady-FPS gain is established. The default source recipe now
reconstructs 210 files. `NX_OVERLAY=1` shows an FPS/frame-time overlay. Sustained smooth 60 and correct 120 remain unverified.

R284 reduces single-thread focus-gate overhead while preserving every ownership
and visibility check, and records minimum presentation intervals for future
course reports. See [main-thread measurements and per-course FPS](native-main-thread-focus.md).

R299 imports a prior local pipeline catalog without sharing mutable caches.
With a covering private capture, Sweet Sweet Canyon and Thwomp Ruins entry
peaks fall from 3.0–3.4 s and 2.7–3.3 s to 417 ms and 319 ms. This moves known
compilation ahead of course entry; it is not a steady-FPS gain. See
[catalog measurements and current racing readings](native-pipeline-catalogs.md).

R300 adds opt-in individual frame intervals, submission IDs, asynchronous GPU
execution records and timed hitch events. A short Stadium run verifies the
measurement streams; no performance improvement is claimed. See
[native timing measurements](native-timing-measurements.md) for the
plain/GPU comparison and separate diagnostic profiles.

R304 moves recipe-history filtering and merging to the existing saver thread,
while capturing owned inputs under the engine lock. In the measured save events,
presentation-thread preparation falls from 22.16 ms to 3.36 ms. See
[recipe-save preparation measurements](native-recipe-save-performance.md)
for correctness checks and limits; this is a periodic-pause reduction.

R308 removes stable-policy read-lock contention while retaining live display
ownership, generation and visibility queries on every enabled gate call.
Unprofiled gate benchmarks improve; the two gameplay runs have mixed
per-course results. See [focus revision measurements](native-focus-revision-performance.md).

R313 reduces RTTI work in copied-texture registry lookups while preserving the
first matching owner and complete identity validation. The isolated fixture
improves by 47.2%; a separate racing diagnostic also measures lower lookup cost.
Four-course presentation results remain mixed. See
[texture registry measurements](native-texture-registry-performance.md).

R330 reduces repeated locking in native command recording. A 24-process authored
benchmark reduces recording time by 13.96%; four normal 60 Hz Stadium controls
observe lower sampled draw-recording callback time while presentation remains
16.67 ms. The 220-file recipe passes 48 component suites, 3,253 native GPU checks
and the existing sync/readback controls. See [recording results and limits](native-command-recording-performance.md)
and [bounded main-loop profiling](native-main-loop-profiler.md). True normal-speed
125/250 FPS remains open.

R324 removes a measured GPU query-resolution stall by collecting actual completed
queries after existing full retirement. Normal-speed four-course averages improve
from 53.25-57.80 to 59.50-59.96 FPS in the observed controls; paths vary. See
[counter measurements and correctness](native-counter-retirement-performance.md),
[asynchronous GPU phases](native-gpu-phase-profile.md) and the
[simulation-clock audit](native-frame-clock-audit.md). Raising the display
override accelerates the race clock, so older uncapped readings do not establish
normal-speed high refresh. That R324 recipe contained 214 generic files.

R282 moves optional diagnostics out of ordinary CPU dispatch. Authored alternating
benchmarks show lower dispatch overhead, with all 44 suites and 3,212 GPU checks
passing. See [dispatch measurements and sweep limits](native-dispatch-optimization.md);
the microbenchmark improvement is not a whole-game FPS claim.

R249-R280 (October 2026) turn to what the game looks like and how it is played.
R249/R250 attribute slow presentations: late frames wait on the title's main
thread, not on GPU work. R252 adds a metrics overlay (FPS, frames shown, frame
time, render size) and whole-frame draw traces. R264 renders each target into
the storage it was recorded with, so the environment cube that character
materials reflect is no longer black. R274 fixes the dark characters and the
white bloom (glider glow, glowing kart lamps, lights shining through walls): the
game's CPU-written lighting tables are linear in memory and had been untiled as
block-linear, which zeroed most of the specular table and produced NaN in the
light pass. Compared side by side with suyu on the same save and course, kart
select and the race now match. R275 reads wired Switch-layout USB pads directly
(PowerA, HORI) alongside XInput and the keyboard. Offline shader coverage now
includes every course effect file and every compressed archive (karts, drivers,
courses, UI): 14,046 translated stages in all. R276 adds an opt-in
`NX_SKIP_MISSING_SHADERS=1` for collection sessions, which skips the draws of a
shader still missing and dumps it for translation instead of stopping. An
unattended 200cc sweep of every cup found two stops: R278 reads a uniform block
that runs past its memory pool (Sweet Sweet Canyon), and R280 samples an R32F
texture through a shadow sampler via a D32F copy with the same bits (Shy Guy
Falls). R279 can place the window on a second monitor and take scripted input
without keyboard focus. All 44 suites and 3,212 GPU checks pass. The default
source recipe reconstructs 212 files. Sustained smooth 60, first-visit pipeline hitches on courses outside the
recorded flights, and full gameplay verification remain open.

The following figures describe the earlier guarded-runtime research track; the current native race result is the Belmante integration above.

Private CPU bring-up passes 12,017 checks across 16 fresh processes for genuine SDK bootstrap, the title's 24 MiB allocator, installed allocation/free hooks, aligned-pointer handling and finalization. One captured game background now draws through native Vulkan and reaches 45 successful, independently retired native presentations without copying pixels through the CPU. All 2,073,600 packed source pixels remain exact. Live native Device integration, complete game frames, audio, controls and save/restart remain pending.

A separate private Device-coordinator CPU model passes 22,824 checks across 76 fresh cases for callback returns, cancellation, stale identities and teardown. Native Device creation for an actual MK8D request remains an integration gate.

The complete guarded static CPU build now passes independent review: 74 objects form the four title-module libraries and one shared runtime. The source covers 1,076,832 blocks and 4,832,474 instruction entries, retaining 42 explicit unsupported sites that halt. The standalone guarded Host now passes all 24 strict C++ compilations and fresh stopped controls. Its latest original-entry run executes 12,614,619 fenced blocks across 3,478 slices and 90 SVC calls before the missing `pctl:s` service. All four execution and memory bindings clear before storage teardown.

Native `aoc:u`, `pctl` and all three restricted `pctl:s`, `pctl:a` and `pctl:r` ports now participate in actual startup with distinct owned interfaces. The primary child completes Initialize; the restricted children are created and retired without method calls. Fifteen CPU suites pass, including 112 filesystem process-binding checks and the existing core, priority, process-policy and whole-heap tests. A fresh game boot completes its heap and thread setup, connects to native `fsp-srv`, converts to a domain, clones the session and successfully initializes FSP. It next stops at `GetGlobalAccessLogMode` (1005) after 12,783,762 blocks, 9,078 slices and 188 SVC calls. The cloned handle shares the original domain and endpoint state; the binding commits once after its reply write. Root directly reviewed the startup, and its exact binary is retained in the 31-entry local index. The explicit native disabled logging policy is being integrated. Native content reads, Device creation and a live game frame remain pending.

The new SDK and shared-runtime archives also pass compiled compatibility review with the 57 retained title objects. Their canonical Device callback descriptor is present in compiled data. Linking and exercising that path in the native game consumer remains pending.

The native Vulkan Device bridge passes 42 CPU rejection checks and 43 actual Vulkan component checks: factory creation, identity and buffer validation, an exact readback, same-device presentation, revocation after submission, and one final drain/destruction. A fresh build of all 35 static-runtime C++ units, including 19 matching Sirit units, passes independent compiled-artifact review. All eight runtime fixtures now pass, covering the Device component, GPU copies, drawing, persistent images, state, presentation conversion and retirement. The resource fixture now checks that access is denied after parent retirement and explicit lease release. These component results do not yet establish an MK8D Device request or a native game frame. Audio, controls and save/restart remain pending.
