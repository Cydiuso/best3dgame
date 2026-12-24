# AI in the game chat (MCP server)

Players write `/ki TEXT` in the chat (Enter), e.g. `/ki spawn zwei Gegner vor mir`, `/ki töte alle`,
`/ki starte das Level neu`. Everyone on the server sees the line. The AI of the **host** – their Claude Code session –
fetches the request via this MCP server, carries it out and answers in the chat (in the language of the request).
While it works, the chat shows "KI überlegt ..." (AI is thinking) for everyone. There are no extra costs (no API
key, the host's session does the work).

## Using it (host)

**Easiest from the game:** when hosting, "KI im Chat (Claude Code)" is on in the pause menu (the setting stays saved);
dedicated server: `--ai` or the checkbox in the web interface, console `ai on|off`. When a `/ki` request comes in, the
server starts Claude Code itself without a window (`claude -p`, `src/server/AiRunner.cpp`) – only with this MCP server
as a tool, without files and shell. Claude works through the requests, answers and exits. Needed: Claude Code (logged
in) and Node.js. `claude` is found in the PATH, under `~/.local/bin`, `~/.claude/local` or in the VS Code extension;
fixed with `B3D_CLAUDE=/path/to/claude`, model with `B3D_CLAUDE_MODEL=sonnet`. The output is in `ai.log` in the world
folder.

**Or by hand** in an open Claude Code session (then it stays connected permanently):

1. Host a game (Mehrspieler → Spiel hosten, also the single-player game with a match) or start `best3dgame_server`
   on this machine.
2. Start `claude` in the project folder. The `.mcp.json` there registers the server `best3dgame` (confirm the first
   time). Without the project folder: `claude mcp add best3dgame -- node /path/to/tools/mcp/server.mjs`.
3. Enter `/game-ai`: Claude then waits in a loop for `/ki` messages and works through them.
   Interrupt with Esc.

The MCP server looks for the game server on 127.0.0.1, ports 8172–8191 (fixed: environment variable `B3D_PORT`).

## Tools

| Tool | Effect |
|---|---|
| `wait_for_ai_message` | waits for `/ki` requests (with player, `player_id`, position, view direction) |
| `chat_reply` | answer into the chat (`done: false` keeps "KI überlegt" showing) |
| `game_state` | mode, time of day, players; match: phase, start place, structures (the nexus), enemies (the round: `server_command logic`) |
| `spawn_enemies` | a match: enemies in front of a player (count, distance) |
| `kill_all_enemies` | defeat all forest creatures or the NPC |
| `restart_level` | the match from the start or all players back to the camp |
| `next_phase` | a match: as if the time of the phase were up |
| `heal_players`, `give_resources` | for one player or everyone |
| `set_time` | time of day of the world (hours) |
| `server_commands`, `server_command` | the whole server API: list with descriptions or run one command |

## Technology

Server API: admin packets over the UDP port of the game, `B3DAI <no> <command> <arguments>`, answer
`B3DAI <no> <JSON>` (table `Server::adminCommands` in `src/server/ServerChat.cpp`; JSON keys in English, errors as
`{"ok":false,"error":...}`). The server only accepts them from this machine (127.0.0.1 or ::1). Queries:
`player ID`, `players`, `monsters`, `guards` (guards of the map, `guards reset` puts them back), `match`, `world`,
`time` (without a number), `plants` (by the names of their templates), `pieces` (of chopped trunks), `state`, `items`. `help` lists all commands with arguments and
description – enter new commands there, then the AI (via `server_command`) and later a mod can use them right away.

Trying it without Claude: `printf 'B3DAI 1 state' | nc -u -w1 127.0.0.1 8172`.
