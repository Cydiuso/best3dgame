# Development with Codex and Claude Code

Open the trusted engine or game checkout as the working directory. Start a fresh session
after updating project instructions. Codex reads AGENTS.md. Claude Code imports the same
file from CLAUDE.md. Give a normal task such as "Fix the inventory at narrow widths."
The lead selects relevant roles and runs the applicable checks. This is agent guidance,
not an operating system watcher. Editing a file in an IDE or creating a Git commit by
hand does not start an AI session, charge tokens or run a benchmark.

## What to read

Use [the engine rules](../CLAUDE.md) for cross-platform and multiplayer constraints,
[architecture](architecture.md) for implementation boundaries, [testing](testing/)
for manual reproductions and [TODO](TODO.md) for pending work. For a game, first read
its own docs/INDEX.md when present. Keep the project's design and control decisions
there. Use its artwork references when evaluating a capture.

## Roles and model selection

The lead stays on the model selected by the user. Task descriptions and scoped prompts
are versioned under .codex/agents. Claude Code uses .claude/agents and hyphenated names.
Only delegate work with a concrete deliverable. Reuse an agent for follow-ups. Assign one
writer to a generator and all its outputs. Independent roles can run in parallel.

| Role | Codex | Claude Code |
| --- | --- | --- |
| code_scout, qa_tester | GPT-6 Luna | Haiku |
| code_reviewer | GPT-6 Luna, high effort | Sonnet |
| gameplay_designer, ui_designer, audio_designer | GPT-6.2 Sol | Sonnet |
| performance_engineer | GPT-6.2 Sol, high effort | Sonnet |
| engine_architect | GPT-6.3 Astra | Opus |
| art_director | GPT-6.3 Astra | Sonnet for review |
| asset_builder | GPT-6.3 Astra | Opus |

Graphic asset work includes 2D and 3D source edits, procedural art and textures. Each
provider makes it with its own model from the table. When the user asks for artwork by
Codex from a Claude Code session, `python tools/asset_task.py` hands a scoped brief to the
local Codex CLI. It needs the CLI on PATH, signed in with model access. Codex usage is
billed or metered separately from Claude. The bridge uses workspace-write with subagents
off, no permission bypass and no automatic retry with another model. `--dry-run` checks
the role and executable without submitting a job.
Visual generation tools can still use their own rendering or image models.

### Maintaining the definitions

Edit the native Codex TOMLs and the Claude mapping in tools/sync_agents.py. Run
`python tools/sync_agents.py` to check parity. For an opted-in game add `--project PATH`.
Review local changes first. Adding `--write` replaces the managed role files, the quality
skill and the graphics bridge. Each repository owns its AGENTS.md, CLAUDE.md and
.codex/config.toml. The sync tool leaves those files untouched. Commit the generated files in each repository.
No setup command or symlink is necessary for users cloning the committed definitions.
Other shared skills stay under .claude/skills with matching .agents/skills discovery files.

## While working

`tools/dev.py` is the short way: it builds only what changed, runs only what is asked for and says in its last line
whether it is done (`DONE ... all passed`). From the folder of a game, or with `--project PATH`:

```sh
python ../best3dgame/tools/dev.py test storyPages levelGoal   # single cases: seconds
python ../best3dgame/tools/dev.py test                        # all but the long ones, and test_project.py
python ../best3dgame/tools/dev.py test --all                  # everything, once before a commit
python ../best3dgame/tools/dev.py shot isle --scene 03 --lang de   # begins in this scene (a part of its name)
python ../best3dgame/tools/dev.py shot battle                 # the steps of a visual entry of tools/quality.json
python ../best3dgame/tools/dev.py shot run --scene S --film 200 6 8   # 8 pictures, every 6th from 200 on, as a sheet
                                                                          # (--crop X Y W H: only this part of each, enlarged)
python ../best3dgame/tools/dev.py series shop                 # a page in all its states as one sheet ("series" in quality.json)
python ../best3dgame/tools/dev.py editor levels --scene S --script "asset-tab project; wait 20"
python ../best3dgame/tools/dev.py online duo --ui "wait 200; click-at 547 234"   # dedicated server, two players
```

After a change run the cases it touches first, then the quick stage, and `--all` once at the end. In the engine folder
without a project `test` runs the tests of the engine and tools/lang.py; `--engine` adds them to those of a game. Pictures
and logs lie in build/dev/PROJECT. `--debug` takes a picture with the Debug build and its Vulkan validation. Games run on
a copy of the project with data of their own. A second test run of the same project waits for the first one (a run that
was moved to the background is still going on). Test programs are kept by the content of their sources and of the engine:
unchanged ones are not compiled again, also not by tools/quality.py. Only the headers a program includes from its folder
count, and for single cases it is compiled without optimization. They run one after the other because each uses many
threads and scripts have limits in real time.

A test program of a project can take part in the stages: `--list` prints the names of its cases, names run only those,
`--quick` leaves out the long ones and prints `Left out: ...`; for each case a line `ok NAME` or `FAIL NAME: why`. Without
the text `"--quick"` in its sources it always runs as a whole. Lines `  | ...` below a `FAIL` line (what the case saw) are shown too.

A whole run (`test`, `test --all`) of a program that has passed is left out until something it depends on changes: its
sources, the engine or a file of the project (by content, for every working copy; tools, docs and artworks do not count).
`--again` runs it all the same, and tools/quality.py always runs everything. tools/quality.json can say more:

```json
"tests": { "game_test": { "ignores": ["runes/Bay/*", "lang/*"], "variables": ["SEEDS"] } },
"series": { "shop": { "size": [1536, 1024], "lang": "de", "begin": "wait 170; key enter",
                      "shots": { "mouse": { "ui": "move-at 270 270; wait 30" }, "training": { "flags": "--setting Mode=2" } } } }
```

`ignores`: files whose content cannot change the result - only list what the program really never reads. `variables`: of the
environment, that change what it does; with one of them set it always runs. A shot of a series has the steps `ui` after
`begin`, and may bring its own `begin`, `flags`, `size`, `lang` and `frames`; `--only NAME ...` takes some of them.

## Automated checks

Use Python 3.11+ from the engine directory. Configure Release once with `./build.sh` or
`build.bat` (game, server and editor may stay open: Windows keeps the running one under another name,
the new one is there at its next start). On Windows any shell will do, the runner finds the compiler
of Visual Studio itself. Visual checks and the art tools need Pillow and NumPy: `python tools/setup.py
--project PATH_TO_GAME` puts them, and what the game lists in its tools/requirements.txt, into
build/venv, which the runner then uses by itself. Use only a trusted checkout because the
runner builds and executes its tests.

```sh
python tools/quality.py --only check
python tools/quality.py --project ../best3dgame_projects/CannonBalls
python tools/quality.py --project ../best3dgame_projects/CannonBalls --only visual perf --baseline PATH_TO_PREVIOUS_REPORT
```

With no project the runner checks the engine and renders the test world. A project may
provide tools/test_project.py and any number of tools/NAME_test.cpp. Each of the latter links
the Release build of b3d_common and Jolt and runs in the project folder. Check runs also cover
the workflow itself and seven engine targets for skeletons, glTF motion, input, ground, music,
projectile decals and finding games in the network. Independent checks and captures run at the
same time, measurements always alone.
On every push .github/workflows/linux.yml builds the engine under Linux and runs these checks and
tools/lang.py there (without a GPU, so without pictures).
Networked changes still require a dedicated server and client run per [game testing](testing/game.md).

Each run writes a fresh directory in build/quality with a JSON report, logs and any captures.
Game data, configuration and worlds use a temporary directory. Hidden screenshots use
1280 × 720. Review the PNG files and any diff images, especially when random terrain,
frame times or languages differ. Only compare matching views. Performance runs use
real time without screenshots or VSync. All automatic runs are hidden. Their timing measures
offscreen work and can use a different GPU. For a requested display benchmark, add
`--only perf --visible-perf`. This opens a window for each repetition. Compare only within
the same mode and check the reported adapter before drawing conclusions about gameplay. The report lists each GPU,
frame average and longest frame for the second half of a run. Every frame of it above 34 ms is logged
("Slow frame N: ..."); measure hitches without `--screenshot`, with it the game waits for the finished ground. The default gate checks the
median of three averages against 16.67 ms and, if supplied, a matching baseline plus 15%.
Change these via `--runs`, `--max-ms` and `--tolerance`. Compare spikes in the logs even
when the median passes. A different GPU, resolution or benchmark recipe invalidates a
timing comparison. Run without other workloads.

### Per-project recipes

Declare named `visual` entries and one `perf` entry in tools/quality.json. A scenario
accepts `frames`, `lang` and `ui` as in [the test mode](testing/game.md). Visual
entries can pair a project-relative `reference` image and a fixed `region` of
[left, top, right, bottom] with `max_error`, a mean absolute channel difference in
0–255. Pick a stable panel or HUD element so a wrong screen fails even on a random map.
Always inspect the actual image before changing thresholds. No reference is updated
automatically. Extend the scenario list when adding a screen that needs ongoing coverage.
