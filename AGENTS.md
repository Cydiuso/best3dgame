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

Keep shared instructions, scripts and references in `.claude/skills/<name>/`.
Each `.agents/skills/<name>/SKILL.md` is a regular file with a short Codex discovery description
and a relative Markdown link to the shared instructions. Add a matching entry when adding a
shared skill. A normal Git checkout works on Windows and Linux without symbolic links.
