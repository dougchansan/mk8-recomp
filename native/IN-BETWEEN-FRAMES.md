# In-between frames: up to 240 fps from a game that steps 60 times a second

`NX_FRAME_RATE=120`, `180` or `240` (off by default; `NX_FRAME_DOUBLE=1` is 120). The game is not made faster: raising
`NX_DISPLAY_HZ` does that, and everything then moves too fast. The code is `runtime/src/nvn/nvn_tween.*`,
`nvn_pacer.*` and `frame_run_again` in `nvn_frames.cpp`; without the switch none of it runs.

## Recorded once, run once per picture

- Each submit is recorded once, with its uniform blocks moved back to the time of the first picture. The same command
  buffers then run again for each further picture. A small command buffer in front of each run sets the image layouts
  and counters back and copies in the blocks for that picture's time. The last run is the game's own frame, unchanged.
- The first version replayed the submit twice, which cost the CPU twice and stopped at 120.
- A thread of its own (`nvn_pacer.cpp`) shows the pictures at even times.
- Copies a dispatch writes begin each run with the bytes they had before.
- A camera that jumped shows no in-between picture. A submit that cannot run again is replayed.

## What is blended

- The game keeps each object's uniform block in two copies used in turn. An address therefore holds the same object as
  two submits ago, and half a step back is a quarter of the way there. Camera, objects and bones all use the same two
  steps, so they stay together.
- Directions keep their length and are not blended once they turn too far; words that are not floats stay current.
- The camera's block is rebuilt from the blended orientation, so its inverse and its screen matrices still fit, and
  matrices other blocks derived from it (view to shadow map) follow.
- The spheres that light the racers are drawn in an order that changes when racers pass each other. An address then
  holds another racer's sphere than before; blended with that one, the kart was black. Each is paired with the nearest
  sphere of two steps ago instead.
- These stay current, because blending them was seen as flicker: the blocks of 2D pictures (menus, cursors), the lights
  under the karts, very large blocks, and fragment blocks other than the camera and its copies.
- With three or more players the game itself draws its first four views in turns, two in each step. Those move in steps
  of 1/30 s at any rate, unless all are drawn (`NX_ALL_VIEWS`, below).

## The game's syncs

With `NX_PIPELINED`, the syncs the game waits for pass once its submit is replayed. They waited for a GPU fence queued
behind the extra pictures of the step before, 10 to 12 ms a step. This relies on the game not reading memory the GPU
wrote other than what is written back at replay. `NX_SYNC_GPU=1` brings the fence back.

## When it runs

- `Pace` (nvn_tween.h) goes from 1 to 2 to 4 pictures a step, up after 30 frames in which the replay, the runs and 2 ms
  would have fitted a period. It goes down when the game loses more than 6 frames of 120, and stays there for 120
  frames, twice as long each further time (960 at most).
- `NX_FRAME_FORCE=1` (or `NX_FRAME_DOUBLE=2`) keeps all pictures on, whatever it costs. For measuring: a game that
  cannot keep up then runs slow.
- A frame drawn in several submits gets no in-between pictures.

## Measured (RX 9070 XT, Ryzen 9 9950X3D, 2026-12-24)

- All pictures forced on and saved, 60 in a row while driving: no black karts with 3 to 8 players after the sphere fix
  (1 and 2 players had none before it). In-between pictures lie in order between the game's own; mean brightness is
  within 1 of 255.
- Forced on, the presents per second while driving: 240 with 3 and 4 players, 142 to 186 with 5, 164 to 197 with 6,
  122 to 142 with 7, 118 to 130 with 8. From 5 players on the game itself runs slow then, which `Pace` prevents.
- Not forced, as it is played (tuned build, full screen 5120x1440, wide view, Mario Kart Stadium, 40 s of driving,
  2026-12-24). Steps a second (60 is full speed), lowest reading of 60 presents, pictures a second:
  - 5 players: 57.5, 30, 121 at up to 240; 59.5, 54, 119 at up to 120.
  - 6 players: 57.6, 33, 126 at up to 240; 59.9, 54, 120 at up to 120.
  - 7 players: 59.6, 57, 60 at up to 240; 59.5, 43, 72 at up to 120.
  - 8 players: 59.0 and 59.2, 41 and 43, 61 and 91 at up to 240; 59.5 and 59.9, 48 and 52, 63 and 61 at up to 120;
    59.7, 56, 60 at 60. The build before (120, no wide view): 59.6, 55, 60.
  Each try of a level there is no time for costs up to a second of slow game. So play.pyw asks for 120 at most with 5
  and 6 players and for 60 with 7 and 8. Other tracks were not measured.
- Left to `Pace` at 240: 240 with 1 and 4 players, 240 with one drop of a few seconds with 2, 60 with stretches of 100
  to 120 with 8.

### 2026-12-25: visibility tests

Of 7.8 ms GPU time a picture with 8 players, 2.7 went into copying occlusion query results, each copy waiting for the
draws before it. The game resets the sample count, draws one small box, asks for a report, and does so up to five times
a view; what it draws afterwards (glow, lights, the display) was counted too, although a reset or only timestamps follow.
- Draws are counted only if a report of samples comes before the next reset (`replay_next_counter`). At the end of a
  submit the next one decides: after eight submits in a row that began with a reset, a reset is assumed. If that is
  wrong once, one report misses the samples from before its submit. `NX_COUNTER_ALL=1`: everything is counted.
- Resets and reports stay inside the render pass; the records are written together before anything reads one
  (`settle_reports`). `NX_COUNTER_BATCH=0`: one by one.
- Compared at the same moments of the race (`../tween/align.py`; plain averages mislead, a faster build is further on in
  the race when it is measured): 7.7 to 4.6 ms a picture. The reports have the same values (24% zero; 24 and 29% before).
- `Pace` kept the time of the last picture after a drop to one a step, often the slow one that caused it, and never went
  back up. It is forgotten now. Shown by native_tween_test; no race with the fix happened to drop.

Full screen 5120x1440, wide view, Mario Kart Stadium, not forced; steps, lowest reading, pictures a second:
  - 2 and 4 players at 240: 60.0, 58, 240; 59.9, 53, 240.
  - 5 and 6 players at 240: 58.9, 43, 177; 59.0, 39, 169 (files were being moved meanwhile). Not steady: 120 stays.
  - 7 players at 120: 59.2, 48, 115 (before the `Pace` fix).
  - 8 players at 120: 59.7, 53, 119; 59.3, 39, 119; at 1.5 times the resolution 59.5, 53, 119. So pixels are not the limit.
  - 8 players at 240: 57.4, 29, 121. A picture takes 4.0 to 7.2 ms of GPU time by scene, and 4.2 is what there is.
  play.pyw asked for 120 at most from 5 players on; since all views are drawn, from 3 on; with the submit thread (below),
  from 5 on again.

## All views in every step

`NX_ALL_VIEWS=1` (mk8_views.cpp; play.pyw sets it above 60 with three or more players) has all views drawn in every step
while there is time: in turns once a step's replay takes more than 13 ms on average, all again under 10 ms if they would fit
going by what they took before, at least five seconds between changes. A jump past 15 ms goes to turns within half a
second, before pictures in between are given up. `NX_ALL_VIEWS=2`: always, for measuring.

Measured 2026-12-25, full screen 5120x1440, wide view, Mario Kart Stadium, 40 s of driving, not forced, one race each;
steps, lowest reading, pictures a second:
  - 3 players at 120: 59.9, 58, 120. 4 at 120: 59.7, 52, 119. 5: 59.4, 54, 119. 6: 59.4, 50, 119. 7: 58.9, 53, 113.
  - 8 players at 120: 59.4, 51, 110; 59.2, 51, 108. In turns throughout: 59.3, 46, 116; 57.5, 43, 103. All throughout: about
    57.8, 36 to 45, 64 to 84.
  - 4 players at 240: 57.3, 30, 159, against 59.8, 50, 239 in turns. Not steady, hence 120.
  - `NX_FRAME_RATE=180`, 3 and 4 players: 45 steps, so the game runs slow. Not to be used; the cause was not looked for.

Drawing the small light pictures once a step instead of in every run was tried and dropped. It gained nothing clear, and
its first version left out the time stamp at the start of a submit. The game measures its GPU time with that and lowers the
scene's resolution by it, so the size kept changing and memory grew to the limit.

## Less GPU time for each picture

Two switches, off by default; play.pyw sets both above 60. Both need parallel replay (`NX_PARALLEL_REPLAY`).

- `NX_REPORTS_ONCE=1`: the records of the counter reports (visibility) are written by a submit's first run only
  (`parallel::first_run_only`) and are not put back before the later ones, which find them as the first left them.
  Conditions are therefore decided by the first run only too, and the later ones use its predicates: in split screen a
  racer's record is reported again for each view, so a later run read the last view's value for every view, left out the
  light drawn around racers and showed them solid black. `NX_CONDITIONS_ONCE=0` brings that back, for comparison. The
  path of `NX_CONDITION_REUSE=0` has one predicate for all conditions and still has the fault: not with this switch.
- `NX_PASS_BARRIER_LATE=1`: the end of a pass records no barrier. One comes before the first pass that needs it: a full one
  if it samples what a pass since the last barrier wrote, a light one (attachments only) if it only shares a target with
  such a pass or draws over what one sampled. What a pass samples is known only while its draws are planned, so the place
  before it is kept free (`parallel::late_command`). Any copy, clear, dispatch or barrier outside passes, and the end of a
  part, gets a full one first (`pass_settle`). The full barrier in all these cases saved nothing: 9 of 10 passes needed one.
  `NX_PASS_BARRIER_NARROW=1` made pictures 0.4 ms slower.

`NX_GPU_TRIAL=1` switches between them every 30 submits within one race and logs the time of the last run, so all see the same
road. 8 players, all views, 240 forced, Mario Kart Stadium, mean of five rounds: 6.63 ms as before, 5.57 reports once, 5.42
late barriers, 4.32 both; 5.07 with no pass barriers at all (wrong, for comparison). The first run costs more.

Not forced, `NX_ALL_VIEWS=1`, 25 s, one race each; steps, lowest reading, pictures a second:
  - 4 players at 240: 58.8, 40, 223 without; 59.5, 45, 238 and 59.6, 49, 238 with both. 3 players: 59.2, 48, 237 with both.
  - 8 players at 120: 58.2, 43, 105 and 58.8, 51, 118 without; 59.7, 47, 112; 59.1, 51, 118; 59.1, 51, 111 with both. At 240:
    58.2, 42, 121 with both.

A missing wait need not show on this card. The Vulkan synchronization validation has not been run; other cards and tracks
have not been tried.

## A thread for vkQueueSubmit

`NX_SUBMIT_THREAD=1` (nvn_pacer.cpp; off by default, play.pyw sets it above 60). At four pictures a step the driver holds
each submit for 1 to 2 ms, and the replay thread had to wait for it. The submits now go to a thread, in order. What went
wrong on the way, all of it seen in races:

- Two of three race loads hung: a wait for a new fence that begins before the fence's first submit never ends on AMD's
  Windows driver, and Vulkan does not allow it. Waits now hold until that submit went out (`fences_out`).
  `native_device_fixture --submit-thread` tests it; `--submit-thread-unguarded` leaves the rule out and must fail.
- The submit thread kept the queue from the presents. Pictures were shown up to seconds after they were drawn, hundreds
  waiting although there are 6 screen images, and one race froze for good on an image that never came free (that the backlog
  caused it is likely, not shown). A present now goes first (`QueueLock`), and no more pictures wait than a step has.
- `per frame over 60: ... fps` counts pictures drawn. What counts is `nvn pacer: over 600 pictures: ... shown a second`, and how
  long after they were handed over (`../tween/shown.py`). The two differed by up to a factor of two while the backlog lasted.

Full screen 5120x1440, wide view, Mario Kart Stadium, not forced, `NX_ALL_VIEWS=1`, 25 s, one race each, 2026-12-26; steps, lowest
reading, pictures *shown* a second, ms from hand-over to shown (mean, most):
  - 3 players at 240: 59.8, 53, 239, 10 (24). 4 at 240: 59.9, 58, 240, 10 (22); with a window popping up in front: 59.9, 57, 240.
  - 6 at 240: 58.6, 45, 159: comes and goes. 8 at 240: 58.8, 42, 130; 59.4, 49, 149; without the thread 58.1, 39, 119.
  - 5 at 120: 59.5, 54, 119, 12 (20). 8 at 120: 59.2, 52, 119, 11 (18).
  So 240 up to 4 players and 120 from 5 on, until the changes of the next section, which has 5 to 8 at 240.

Tried without gain: `NX_PICTURES_WAIT=6` (more pictures may wait), 8 players: 145 and 188 shown but 59.0 and 58.0 steps and 5 ms
later on the screen. `NX_ALL_VIEWS_MS=14.5` (all views kept longer), before the backlog was fixed: no better.

## Where a picture's data lies, and which half of the processor

Both are off by default; play.pyw sets both above 60. With them 5 to 8 players hold 240, and play.pyw no longer limits them.

- `NX_RING_DEVICE=1` (`upload_memory_type`, nvn_caps.cpp): the upload ring in the GPU's own memory. It was in the host's, so
  every view of every picture fetched its vertices, indices and constants over the bus. Found with `NX_GPU_TRIAL` variants
  (since removed): of 3.5 ms a picture with 8 players, 3.2 stayed with next to no pixels drawn, 1.25 with no triangles. With the
  ring moved the same parts of the race take about 1.5 to 2 ms. It needs resizable BAR (a heap of 2 GB or more that the CPU
  sees); without it, or when the allocation fails, the ring stays where it was, and so does the speed.
- `NX_CACHE_GROUP=1` (entry_win.cpp, Windows): where the L3 caches differ in size (9950X3D: 96 and 32 MB) the game keeps to the
  threads of the largest. The replay of 8 players takes 6 to 10 ms a step there, 11 to 24 spread over both. Left alone:
  processors with even caches, fewer than 12 threads on the largest, more than one group of 64, or a mask already set.

Full screen 5120x1440, wide view, Mario Kart Stadium, not forced, `NX_ALL_VIEWS=1` from 3 players, 25 s, one race each,
2026-12-26; steps, lowest reading, pictures shown a second (lowest of ten readings):
  - 8 players: 60.0, 58, 240 (239). 7: 59.8, 53, 239 (237). 6: 60.0, 59, 240 (240). 4: 60.0, 57, 240 (239). 3: 59.8, 53, 239 (237).
  - The build before, without the single read in `apply_write_back`: 8 players 59.9, 57, 240 (238); 59.9, 58, 240 (237). 7: 59.5,
    42, 238 (228). 5: 59.7, 52, 238 (234). 1 and 2: 60.0, 60, 240 (240).
  - Without `NX_CACHE_GROUP`: 8 players 57.9, 41, 207 (140); 7: 58.7, 47, 206 (138); 6: 59.3, 44, 237; 5: 58.5, 48, 234.
  - Without `NX_RING_DEVICE`, kept to the one half: 8 players 155 and 165, up to 182 in earlier races.
Other tracks, other graphics cards and processors, and items in heavy use were not measured.

Forty pictures in a row each with 8 and 5 players: no black shapes. In-between pictures lie in order with 5; with 8 the stretch
of road gave the tool too few places to tell. The blending is the same code as before.

Tried and dropped once these two were in: glow and other small pictures drawn once a step, visibility counts from the step before,
and pass barriers that hold back only the stages that sample. Each changed the picture or gained 2 to 3% at most.

## A picture that is a little late

The numbers above are for a picture of 1920x1080 (`NX_RES_SCALE` not set), stretched to the 5120x1440 screen. At 1440p and 4K
8 players fell short: 232 (188) and 235 (230) shown, steps 59.7 and 58.7. The graphics card was busy for 3 of 4.17 ms a picture.

The driver holds the queue for a submit, 2 to 3 ms on average and up to 5, and a present waits for it. Each picture late for
that reason began the time anew (`Schedule::next`), so every delay stayed: up to 120 ms in 600 pictures. Now a picture up to
4 ms late keeps its time and those after it are shown sooner. `NX_PACER_BEHIND=<us>` sets the limit; 0 is the old rule.

Same race and settings as above, 8 players, 2026-12-27; steps, lowest reading, shown (lowest of ten readings):
  - 4K: 60.0, 58, 240 (239); again 60.0, 59, 240 (240). Same build without it: 59.1, 56, 217 (128).
  - 1440p: 60.0, 59, 240 (239). 1080p: 60.0, 59, 240 (238). One race each.
  - A picture was shown 8 to 9 ms after it was handed over, 14.6 without it.
What it costs: 1 to 4% of the pictures go out within 2 ms of the one before (up to 7% without it, usually fewer than with it).
"Shown" counts presents; the present mode is IMMEDIATE, so the screen may show such a pair torn or one of them hardly at all.

Tried and dropped: 5 or 6 pictures waiting (`NX_PICTURES_WAIT`; 4K: 192 and 235 shown, 1440p: 239, later pictures), and jobs
four times as large, which gives the driver about 28 command buffers a picture in place of 47 (4K: 219).
The log line "nvn pacer: of those 600" has the late pictures, the time lost and where a present waited.

## The full-screen stop

In full screen the game could stop for good: draw work waited for a picture that was still on the screen, queued ahead of
the present that would have released it. `acquire()` (nvn_pacer.cpp) now waits on a fence until the picture is free.

## The glow flicker found on the way

It was there without in-between frames too, worst with eight views: lit signs and the whole picture jumped in
brightness. Every blur of a view's glow goes through one scratch texture struct, re-initialized in place at four sizes
within one submit. A pool slot was resolved to the struct as it was *last* initialized, so a blur read the 7x8 texture,
which still held another view's glow, instead of the 60x68 one just drawn. A slot now resolves to the texture as it was
registered whenever the struct's size or memory changed since (`lookup_handle`, nvn_sets.cpp).
`NX_SNAPSHOT_SHAPE=0` brings the old rule back. It was made for another game, Super Mario Bros. Wonder, whose course
flowers needed it; this was not tried there again.

## Tools

- `NX_TWEEN_PROBE=<file>` records the uniform data of eight submits once `<file>.go` exists.
- `NX_TWEEN_KEEP=<file>`: blocks listed in it as `size:slot` stay current; read again every 30 submits, so one race can
  try several. This found the spheres.
- The log says `tween: ...` when the number of pictures changes, and totals every 300 submits.
- `../tween/races.ps1 -counts '2,4,8' -tag NAME` drives a menu-to-race run per player count and saves consecutive
  pictures. `../tween/black.py C R DIR` lists black shapes per view, `../tween/between_n.py` where each picture lies
  between the game's own, `../tween/series.py DIR` the brightness of fixed spots, which shows flicker.
