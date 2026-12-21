# Codex workflow

These delegation instructions apply to the main agent. Subagents and dedicated `/review`
sessions complete their assigned task directly.

- Use the `code_scout` subagent for repository-wide searches, tracing unfamiliar code paths
  and locating relevant tests. Handle simple lookups directly.
- Use the `code_reviewer` subagent for requested code reviews and for a focused review of
  substantial changes before committing. Give it the relevant diff or commit range and the intended behavior.
- For 3D asset creation and editing, delegate the full asset iteration to one `asset_builder`.
  This role may edit the assigned files. Include the goal, constraints, relevant paths and accessible
  references in a short brief. Let it handle local searches, generation, previews and checks together.
  Reuse it for refinements within the task. Avoid a separate scout for the same work.
- All three roles use `gpt-6-luna`. Prefer a fresh context for new tasks. With a generic subagent tool,
  explicitly select that model and pass the corresponding instructions from `.codex/agents/`.
  If a reference is only visible to the main agent, summarize the relevant visual details.
- The main agent handles design decisions and engine changes, verifies results using concise reports,
  focused diffs and selected previews, and commits completed work in logical units. Avoid repeating
  the worker's investigation or regenerating outputs unless needed to resolve a specific issue.

## Shared project skills

Claude Code and Codex share the skill folders in `.claude/skills/` through relative links in
`.agents/skills/`. Edit the originals in `.claude/skills/`, including their scripts and references.

If a skill is missing from the Codex skill list, read the matching `.claude/skills/<name>/SKILL.md`
directly when relevant. Use `new-project` for project creation and mechanics, `pixel-art` for 2D
artwork, `pixel-animation` for motion and sprite sheets, and `pixel-attacks` for combat effects.

For automatic discovery on Windows, enable Developer Mode or use an account with permission to
create symbolic links, then clone onto NTFS with `git clone -c core.symlinks=true <repository-url>`.
With `core.symlinks=false`, Git checks out the links as plain text and the direct paths above still work.
