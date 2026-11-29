#!/usr/bin/env node
// MCP server for best3dgame: the AI in the game chat.
//
// Players write "/ki TEXT" in the chat (e.g. "/ki spawn einen Gegner vor mir"). The host's game server collects these
// requests; Claude Code (or another MCP client) fetches them via this program, understands them and carries them out
// with the tools below. Answers appear in the chat for everyone. There are no extra costs: the host's Claude Code
// session does the work.
//
// Connection to the game server: UDP on 127.0.0.1, the same port as the game (8172..8191, searched; fixed with
// B3D_PORT=8172). Packets "B3DAI <no> <command> <arguments>", answer "B3DAI <no> <JSON>" – the server only accepts them
// from this machine (src/server/ServerChat.cpp).
//
// Start: in Claude Code via .mcp.json in the project folder (or: claude mcp add best3dgame -- node tools/mcp/server.mjs),
// then /game-ai. No packages, Node 18 or newer.

import dgram from 'node:dgram';
import readline from 'node:readline';

const kPorts = process.env.B3D_PORT ? [Number(process.env.B3D_PORT)] : Array.from({ length: 20 }, (_, i) => 8172 + i);
const kReplyTimeoutMs = 1500;

// ---------------------------------------------------------------------------
// Game server (UDP)
// ---------------------------------------------------------------------------
const socket = dgram.createSocket('udp4');
const waiting = new Map(); // request no -> {resolve, timer}
let nextRequest = 1;
let serverPort = null; // port that was found

socket.on('message', (data) => {
    const text = data.toString('utf8');
    const match = /^B3DAI (\d+) ([\s\S]*)$/.exec(text);
    if (!match) return;
    const entry = waiting.get(Number(match[1]));
    if (!entry) return;
    waiting.delete(Number(match[1]));
    clearTimeout(entry.timer);
    try {
        entry.resolve(JSON.parse(match[2]));
    } catch {
        entry.resolve({ ok: false, error: 'Unreadable answer of the game server.' });
    }
});
socket.bind(0, '127.0.0.1');

function request(port, command, args = '') {
    return new Promise((resolve) => {
        const id = nextRequest++;
        const timer = setTimeout(() => {
            waiting.delete(id);
            resolve(null);
        }, kReplyTimeoutMs);
        waiting.set(id, { resolve, timer });
        const packet = Buffer.from(`B3DAI ${id} ${command}${args ? ' ' + args : ''}`, 'utf8');
        socket.send(packet, port, '127.0.0.1');
    });
}

// Search the game server on this machine (the port that answers first is remembered)
async function findServer() {
    const replies = await Promise.all(kPorts.map(async (port) => ({ port, reply: await request(port, 'ping') })));
    const found = replies.find((r) => r.reply?.ok);
    serverPort = found ? found.port : null;
    return found ?? null;
}

async function command(cmd, args = '') {
    if (serverPort === null && !(await findServer()))
        return { ok: false, error: 'No game server found on this machine (ports 8172-8191). Is the game hosting or best3dgame_server running?' };
    let reply = await request(serverPort, cmd, args);
    if (reply === null && (await findServer())) reply = await request(serverPort, cmd, args); // restarted?
    return reply ?? { ok: false, error: 'The game server does not answer anymore.' };
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const oneLine = (text) => String(text ?? '').replace(/\s+/g, ' ').trim();

// ---------------------------------------------------------------------------
// Tools
// ---------------------------------------------------------------------------
const playerIdSchema = { type: 'integer', description: 'player_id from the message or from game_state' };

const tools = [
    {
        name: 'wait_for_ai_message',
        description:
            'Waits for new chat requests to the AI ("/ki TEXT" in the game) and returns them with player, player_id and ' +
            'position (x, z in m, yaw_deg: 0 = north/-z, 90 = east/+x). While you work on them, all players see ' +
            '"KI überlegt ..." (AI is thinking). Afterwards always answer with chat_reply and call this tool again.',
        inputSchema: {
            type: 'object',
            properties: { timeout_seconds: { type: 'integer', description: 'wait at most this long (default 240)' } },
        },
        run: async ({ timeout_seconds = 240 }) => {
            const until = Date.now() + Math.min(Math.max(timeout_seconds, 1), 3600) * 1000;
            for (;;) {
                const reply = await command('poll');
                if (!reply.ok) return reply;
                if (reply.messages.length > 0) return reply;
                if (Date.now() >= until) return { ok: true, messages: [], note: 'Nothing yet – simply call again.' };
                await sleep(700);
            }
        },
    },
    {
        name: 'chat_reply',
        description:
            'Writes an answer of the AI into the game chat (everyone sees it). Short and in the language of the player, ' +
            'only Latin-1 characters (no emojis). done=false keeps "KI überlegt ..." showing (intermediate state).',
        inputSchema: {
            type: 'object',
            properties: { text: { type: 'string' }, done: { type: 'boolean', description: 'default true' } },
            required: ['text'],
        },
        run: ({ text, done = true }) => command(done ? 'say' : 'sayon', oneLine(text)),
    },
    {
        name: 'game_state',
        description: 'Game mode, time of day, all players with position and health; in a match phase, start place, structures (e.g. the nexus of the defense with its health) and number of enemies (what the rules count, e.g. the round: server_command logic, its variables).',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('state'),
    },
    {
        name: 'spawn_enemies',
        description:
            'Defense game mode only: let forest creatures appear in front of a player (in the view direction, side by ' +
            'side). They attack right away, also during the preparation.',
        inputSchema: {
            type: 'object',
            properties: {
                player_id: playerIdSchema,
                count: { type: 'integer', description: '1..30, default 1' },
                distance: { type: 'number', description: 'm in front of the player, 2..60, default 6' },
            },
            required: ['player_id'],
        },
        run: ({ player_id, count = 1, distance = 6 }) => command('spawn', `${count} ${player_id} ${distance}`),
    },
    {
        name: 'kill_all_enemies',
        description: 'Defeats all enemies: forest creatures (defense) or the computer-controlled enemy (free play).',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('killall'),
    },
    {
        name: 'restart_level',
        description:
            'A match: from the start (the rules begin anew, structures as at the start - e.g. the nexus of the defense intact). Free play: all players back to ' +
            'their camp with full health.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('restart'),
    },
    {
        name: 'next_phase',
        description: 'As if the time of the current phase were up - the rules of the project decide what follows (defense: the attack begins right away; during the attack the round ends).',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('phase'),
    },
    {
        name: 'heal_players',
        description: 'Full health for one player (player_id) or everyone (without player_id).',
        inputSchema: { type: 'object', properties: { player_id: playerIdSchema } },
        run: ({ player_id = -1 }) => command('heal', String(player_id)),
    },
    {
        name: 'give_resources',
        description: '50 of every resource of the project (its items that lie in the pouch: wood, stone ...) for one player (player_id) or everyone (without player_id).',
        inputSchema: { type: 'object', properties: { player_id: playerIdSchema } },
        run: ({ player_id = -1 }) => command('resources', String(player_id)),
    },
    {
        name: 'server_commands',
        description:
            'All commands of the server API with arguments and description: queries (player, players, monsters, ' +
            'defense, world, time – health, resources, time of day, enemies, ...) and actions (teleport, give items, ' +
            'weather, wind, moon, save, ...). For everything that has no own tool above.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('help'),
    },
    {
        name: 'server_command',
        description: 'Runs a command of the server API (list: server_commands), e.g. command "teleport", args "0 10 -40".',
        inputSchema: {
            type: 'object',
            properties: {
                command: { type: 'string' },
                args: { type: 'string', description: 'separated by spaces, as in server_commands' },
            },
            required: ['command'],
        },
        run: ({ command: name, args = '' }) => command(oneLine(name).split(' ')[0], oneLine(args)),
    },
    {
        name: 'set_time',
        description: 'Sets the clock of the world for everyone (hours 0..24, e.g. 22 = night, 13 = noon).',
        inputSchema: { type: 'object', properties: { hour: { type: 'number' } }, required: ['hour'] },
        run: ({ hour }) => command('time', String(hour)),
    },
];

const kInstructions =
    'You are the AI in the game best3dgame. Players write to you in the chat with "/ki TEXT". ' +
    'Work in a loop: call wait_for_ai_message; for every message carry out the request with the tools ' +
    '("vor mir"/"in front of me" = in front of the player who wrote: their player_id); then answer briefly with ' +
    'chat_reply in the language of the message what you did (or why it is not possible); then call ' +
    'wait_for_ai_message again. Simply answer questions without a command. If there is no own tool, look into ' +
    'server_commands and use server_command. Only use tools of this server.';

// ---------------------------------------------------------------------------
// MCP over stdio (JSON-RPC 2.0, one message per line)
// ---------------------------------------------------------------------------
function reply(id, result) {
    process.stdout.write(JSON.stringify({ jsonrpc: '2.0', id, result }) + '\n');
}
function replyError(id, code, message) {
    process.stdout.write(JSON.stringify({ jsonrpc: '2.0', id, error: { code, message } }) + '\n');
}

async function handle(message) {
    const { id, method, params } = message;
    if (id === undefined) return; // notification (e.g. notifications/initialized)
    switch (method) {
    case 'initialize':
        return reply(id, {
            protocolVersion: params?.protocolVersion ?? '2024-11-05',
            capabilities: { tools: {} },
            serverInfo: { name: 'best3dgame', version: '1.0.0' },
            instructions: kInstructions,
        });
    case 'ping':
        return reply(id, {});
    case 'tools/list':
        return reply(id, {
            tools: tools.map(({ name, description, inputSchema }) => ({ name, description, inputSchema })),
        });
    case 'tools/call': {
        const tool = tools.find((t) => t.name === params?.name);
        if (!tool) return replyError(id, -32602, `Unknown tool ${params?.name}`);
        try {
            const result = await tool.run(params.arguments ?? {});
            return reply(id, {
                content: [{ type: 'text', text: JSON.stringify(result) }],
                isError: result?.ok === false,
            });
        } catch (err) {
            return reply(id, { content: [{ type: 'text', text: String(err?.message ?? err) }], isError: true });
        }
    }
    default:
        return replyError(id, -32601, `Unknown method ${method}`);
    }
}

const lines = readline.createInterface({ input: process.stdin });
lines.on('line', (line) => {
    if (!line.trim()) return;
    let message;
    try {
        message = JSON.parse(line);
    } catch {
        return replyError(null, -32700, 'Not valid JSON');
    }
    handle(message);
});
lines.on('close', () => process.exit(0));
