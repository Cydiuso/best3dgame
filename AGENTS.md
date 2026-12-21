# Development workflow for Codex and Claude Code

Use this workflow for ordinary tasks without waiting for a separate request. Honor explicit
user constraints. Only the lead delegates and commits. Subagents and dedicated review sessions
complete their assignment directly. Keep responses in the user's language. Use English for
source, docs and commits, and localize player-facing strings.

## Start with the right repository

- Check Git status and recent commits in each affected checkout. Preserve other work. In the
  engine follow the project rules in CLAUDE.md and consult docs/architecture.md by topic.
  For a game read its AGENTS.md if different and the relevant pages linked from docs/INDEX.md
  when present. Resolve the real project path before editing a generated or installed copy.
- Keep gameplay, artwork, tuning and test scenarios in the project. Engine features must be
  reusable. Maintain server authority, editor support, saves, Windows and Linux.
- Change generators first, regenerate only their outputs and review the source diff.
  Update the relevant knowledge page when behavior, controls or known limitations change.

## Delegate by task

These are explicit instructions to use subagents when the conditions apply. Use the role names
below in Codex. Claude Code uses the same names with hyphens instead of underscores.
Use fresh context, short briefs, scoped paths and acceptance checks. Reuse an agent for follow-ups.
When independent work exists, run it in parallel with disjoint file ownership. Tell workers that
others are working too and to preserve their edits. One writer owns each generator and its outputs.
Run benchmarks apart from builds. Do simple lookups and small obvious fixes directly.

- Use code_scout for repository-wide searches, unfamiliar paths and locating tests.
- Use code_reviewer for requested reviews and a focused review of substantial changes before
  committing. Supply the intended behavior and scoped diff or commit range.
- Delegate graphic asset creation and editing to one asset_builder: gpt-6.3-astra in Codex, Opus in Claude Code.
  This includes sprites, UI graphics, textures, animation, materials, 3D models and generators.
  Give it the references or a visual brief and the entire iteration including previews and checks.
  Avoid a duplicate scout. In Claude Code the asset-builder makes the artwork itself.
  Use the Codex CLI through tools/asset_task.py only when the user asks for it. Do not
  silently substitute another model for asset creation.
- Use gameplay_designer for substantial mechanics, controls, AI or balancing work.
- Use ui_designer for substantial HUD, menu, navigation or accessibility work.
- Use audio_designer for sound creation, music, voice or mixing work.
- Use art_director for visual comparison of changed artwork or layouts against captured frames
  and references. Include paths and desired visual changes.
- Use qa_tester for independent reproduction, multi-step gameplay regressions and complex test coverage.
- Use performance_engineer for frame spikes, profiling and expensive runtime changes.
- Use engine_architect for new cross-system engine capabilities or compatibility decisions.

Use the configured models. With a generic subagent tool use the corresponding role prompt and
model in .codex/agents or .claude/agents for that provider. If a non-graphics specialist is unavailable,
perform its work directly and mention any verification gap. Keep logs and binary data out of
agent replies. Ask for paths, findings and key measurements.

## Verify and finish

For game or engine changes use the shared game-quality skill in .claude/skills/game-quality/SKILL.md
automatically. Run applicable checks, inspect captures, fix failures and repeat affected checks.
Verify networked changes with the dedicated server too. Keep generated reports outside source control.
The lead owns engine edits, integration and decisions. Commit completed work in logical units in
each affected repository. Stage only owned paths. Report what passed and what remains unverified.

## Shared project skills

Keep shared instructions, scripts and references in `.claude/skills/<name>/`.
Each `.agents/skills/<name>/SKILL.md` is a regular file with a short Codex discovery description
and a relative Markdown link to the shared instructions. Add a matching entry when adding a
shared skill. A normal Git checkout works on Windows and Linux without symbolic links.
