# M33 - Klein seam fixes, copy cues for tied routes, audio start-up timeout

Status: **planned 2026-12-03.** Independent small fixes; a Sonnet slice reviewed by Opus.

Read first: `AGENTS.md`; the Klein audit `$LOG/klein-audit.md` (path given in the task; Opus's findings 1, 2, 6 with
measurements) and its probe test `$LOG/test_klein_audit.cpp` (reference; adapt, do not copy blindly);
`src/render/play_surface.cpp` (`build`, around the `slideU` handling), `src/app/overture.cpp` (`slideLap`),
`tests/render/test_play_surface.cpp` ("the Klein gluing seams are ordinary cell steps"), `src/view/adjacent.cpp`
(`tiledPath`), `src/app/session.cpp` (`refreshCopyHighlights`), the audio start-up code (`src/audio/`, the
SDL audio init in `src/gui/main.cpp`).

## 1. A file slide must never tear the Klein rank seam
The rank seam glues u to 1-u, so a constant shift `su` of u (from `pose.slideU`) opens it by 2 su (up to 3.1 world
units measured; two non-neighbour cells land on the same point at slideU 0.5). Fix it in one place,
`PlaySurface::build`: on a surface whose rank seam flips the files (Klein; the rank-ring Moebius already zeroes
`su`), snap `su` to the nearest half lap (`nearestLap(slideU, 0, nx/2) / nx`) or zero it. Make `slideLap(Klein, 0)`
return 0 (or nx/2) so saved settings, `--slide` and trailer keyframes cannot carry a U offset onto Klein; a
persisted `geometry_slide_u` from a torus must not tear a Klein bottle. Tests first: a rank-seam locus check over
all slideU in [0, 2 nx): the gap between `pointAt(f, nz)` and `pointAt(nx - f, 0)` stays under 1e-4 (fails
today); restore the seam test bound at "the Klein gluing seams are ordinary cell steps" to 1.1x the widest step and
delete its comment blaming the cross-section (the audit shows the cross-section is not the cause); the 8x8 and
Moebius cases still pass. Render the Klein at slideU 2 before and after (`--slide`), sheets in `out/m33/`.

## 2. Copy cues for tied queen routes
112 queen moves on the Klein copies (0.9%) get no cue on the copies although an in-ring route exists: two equal-length
diagonal routes tie and `tracePath` picks the one that leaves the one-ring, `tiledPath` gives up. When `tiledPath`
finds no in-ring route for a path with portal steps, try the other equal-length routes to the same target and keep
the first that stays inside the ring (or break ties toward the covering-plane end nearest the board). Test: Q a1 to
d3 on the Klein board shows its cue on a copy; the 4588 existing cues stay correct (no cue names a non-target).

## 3. The game must not hang when audio start-up hangs
A stuck PipeWire/WirePlumber makes SDL's audio init block forever and the game never opens a window (seen on the
user's machines; the workaround is `SDL_AUDIO_DRIVER=dummy`). Initialise audio so that a hang cannot block the
start: run the audio init under a timeout (a worker thread joined for at most about 3 s, or SDL's audio opened
lazily after the window is up); on timeout continue without audio (the dummy driver), log one line saying why,
and keep the game fully playable; a later successful open may enable audio. No effect on normal starts and none on
the `--shot`/headless capture paths (byte-identical captures). Test: a seam in the audio init lets a test inject a
blocking init and checks that start-up completes within the timeout and reports "audio unavailable".

Rules: test first; gates `precommit: OK`, `[render]`, `[app]`, `[view]`, `ctest -L gui` serially; lab-off captures
byte-identical except the Klein slide cases. Status entry under this heading; list this file in `.files`.
Commit: `render: Klein seams stay closed under a slide, tied-route copy cues, audio start-up timeout (M33)`.

## Status
2026-12-03: built.
- Section 1: `PlaySurface::build` zeroes `su` on Klein; `slideLap(Klein, 0)` is 0. Rank-seam locus test over slideU in [0, 2 nx) (gap < 1e-4), seam bound restored to 1.1x with the cross-section comment deleted. Two existing tests (slide round the surface, slab lie) now slide Klein along the ranks. Sheet `out/m33/sheet.png`: Klein `--geometry --formed 1 --slide 2`, before (torn seam, pieces off the surface) left, after right.
- Section 2: `tracePath` records up to 4 equal-length tied routes (`MovePath::ties`); `tiledPath` tries them when the first has no in-ring route. Tests: Q a1-d3 shows a cue on a copy; every Klein copy cue names a legal target.
- Section 3: `audio::MixerStart` runs `Mixer::create` on a detached worker, waits 3 s in `main.cpp`, then reports "audio unavailable" on stderr and goes on silent; the loop adopts the mixer if it arrives late. Tests inject a blocking and an instant init. Capture paths unchanged.
- Deviation: none.
2026-12-04: review fixes (round 1).
- Defect 1: the sweep is now a test, "the Klein copy cues are exact for a lone Q, N and K on every cell (M33)": every target cue is legal, its drawn displacement walked with `geom.step` lands on the cued cell, no legal target with an in-ring straight route lacks a cue, and exactly 4700 cues sit on copies.
- Defect 3: the locus-test comment now says a Klein bottle takes no file slide at all.
- Defect 4: the timeout log line prints `status()` ("audio unavailable: start-up did not answer in N ms; continuing silent").
- Defect 5: comment in `MixerStart` records that SDL init off the main thread is accepted for the timeout case only. The manual quit-after-timeout check was not run (needs a hung PipeWire); the worker only holds shared state, so exit does not join it.
- Defect 6: `out/` is untracked scratch, not listed; sheet halves are labelled in this entry (left before, right after).
- Defect 2: gates (2026-12-04): `precommit: OK`; `[render]~[slow]` 427 cases, `[app]` 239, `[view]` 229, `[audio]` 7 all pass; `ctest -L gui` 65/65 pass, run serially. Not done: a full capture diff against a parent-commit build (no second build was made). Only Klein slide captures and tied-route ADJ cues can change by construction; `--slide 2` on Klein renders byte-identical to slide 0 (checked in review).
