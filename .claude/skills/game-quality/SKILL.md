---
name: game-quality
description: Verify best3dgame changes with gameplay tests, visual comparisons and frame measurements. Use for changes to games, engine behavior, presentation, input, audio or performance.
---

# Game quality

Find the engine root containing CMakeLists.txt and tools/quality.py. Run the following from
there with Python 3.11+ and the normal Release build configured. For an engine-only run omit
`--project PATH`. Use the trusted checkout being edited as PATH. In this workspace a game
normally lives under `../best3dgame_projects/`. Do not test a different installed version.

- For a page of the interface use `dev.py series NAME` (all its states on one sheet) instead of single pictures.
- While working use `python tools/dev.py` ("While working" in docs/quality.md): `test CASE ...` for the
  cases a change touches (seconds), `test` for all but the long ones, `test --all` once before the commit.
  `shot`, `editor` and `online` take pictures of the game, the editor and two players on a dedicated server.
  Wait for its line `DONE`. Do not start everything after each small step or a second run beside a first.
- Run `python tools/quality.py --project PATH --only check` for rule, input, audio, code and
  generator changes. This builds the engine checks and runs the project's Python and C++
  suites when present. Add a targeted failing case for a bug before fixing it when practical.
- For presentation changes capture the affected state before editing whenever available.
  Run `python tools/quality.py --project PATH --only visual` and repeat after with
  `--baseline PREVIOUS_REPORT_DIRECTORY`. Inspect the PNGs, differences and matching
  artwork from tools/quality.json. Check the actual state, silhouettes, clipping, contrast,
  translations and focus. Reproduce changes outside the presets with an appropriate UI script
  or camera from docs/testing. Use neighboring frames for animation. Fix visible issues and
  capture again. A small pixel difference alone cannot establish that the scene looks right.
- For performance-sensitive work run `python tools/quality.py --project PATH --only perf`
  before and after with the same arguments and machine. Pass `--baseline PREVIOUS_REPORT_DIRECTORY`
  on the second run. Keep other workloads idle. Check the GPU,
  median and worst frame in report.json. Investigate spikes separately. Record if no display
  or suitable GPU is available. Default checks are hidden and measure only offscreen work.
  Never compare that with displayed performance. Add `--visible-perf` only if the user requests
  an on-screen benchmark. Leave screenshot runs hidden.
- For broad changes run the combined command without `--only`. Network or persistence changes
  also need a dedicated-server round trip and a reload. Use the engine testing guides.
  For audio verify event count and signal levels and distinguish those checks from listening.

Read the short report first. Run focused follow-ups for missed states or failed checks.
Preserve isolated worlds and config for manual reproductions only in temporary test directories.
