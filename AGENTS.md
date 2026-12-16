# Codex workflow

These delegation instructions apply to the main agent. Subagents and dedicated `/review`
sessions complete their assigned task directly.

- Use the `code_scout` subagent for repository-wide searches, tracing unfamiliar code paths
  and locating relevant tests. Handle simple lookups directly.
- Use the `code_reviewer` subagent for requested code reviews and for a focused review of
  substantial changes before committing. Give it the relevant diff or commit range and the intended behavior.
- Both roles use `gpt-6-luna`. When only a generic subagent tool is available, explicitly select
  that model with a fresh context and give it the corresponding instructions from `.codex/agents/`.
- Keep delegation scoped. Skip redundant searches and reviews. The main agent verifies findings,
  makes implementation decisions, edits files, runs tests and commits completed work in logical units.
