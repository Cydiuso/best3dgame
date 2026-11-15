#!/usr/bin/env node
// MCP-Server für best3dgame: die KI im Spiel-Chat.
//
// Spieler schreiben im Chat "/ki TEXT" (z. B. "/ki spawn einen Gegner vor mir"). Der Spielserver des Hosts sammelt
// diese Wünsche; Claude Code (oder ein anderer MCP-Client) holt sie über dieses Programm ab, versteht sie und führt sie
// mit den Werkzeugen unten aus. Antworten erscheinen im Chat für alle. Kosten entstehen keine zusätzlich: es arbeitet die
// Claude-Code-Sitzung des Hosts.
//
// Verbindung zum Spielserver: UDP auf 127.0.0.1, derselbe Port wie das Spiel (8172..8191, wird gesucht; fest mit
// B3D_PORT=8172). Pakete "B3DKI <Nr> <Befehl> <Argumente>", Antwort "B3DKI <Nr> <JSON>" – der Server nimmt sie nur von
// diesem Rechner an (src/server/ServerChat.cpp).
//
// Start: in Claude Code über .mcp.json im Projektordner (oder: claude mcp add best3dgame -- node tools/mcp/server.mjs),
// dann /spiel-ki. Ohne Pakete, Node 18 oder neuer.

import dgram from 'node:dgram';
import readline from 'node:readline';

const kPorts = process.env.B3D_PORT ? [Number(process.env.B3D_PORT)] : Array.from({ length: 20 }, (_, i) => 8172 + i);
const kReplyTimeoutMs = 1500;

// ---------------------------------------------------------------------------
// Spielserver (UDP)
// ---------------------------------------------------------------------------
const socket = dgram.createSocket('udp4');
const waiting = new Map(); // Anfrage-Nr -> {resolve, timer}
let nextRequest = 1;
let serverPort = null; // gefundener Port

socket.on('message', (data) => {
    const text = data.toString('utf8');
    const match = /^B3DKI (\d+) ([\s\S]*)$/.exec(text);
    if (!match) return;
    const entry = waiting.get(Number(match[1]));
    if (!entry) return;
    waiting.delete(Number(match[1]));
    clearTimeout(entry.timer);
    try {
        entry.resolve(JSON.parse(match[2]));
    } catch {
        entry.resolve({ ok: false, fehler: 'Unverständliche Antwort des Spielservers.' });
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
        const packet = Buffer.from(`B3DKI ${id} ${command}${args ? ' ' + args : ''}`, 'utf8');
        socket.send(packet, port, '127.0.0.1');
    });
}

// Spielserver auf diesem Rechner suchen (der zuerst antwortende Port wird gemerkt)
async function findServer() {
    const replies = await Promise.all(kPorts.map(async (port) => ({ port, reply: await request(port, 'ping') })));
    const found = replies.find((r) => r.reply?.ok);
    serverPort = found ? found.port : null;
    return found ?? null;
}

async function command(cmd, args = '') {
    if (serverPort === null && !(await findServer()))
        return { ok: false, fehler: 'Kein Spielserver auf diesem Rechner gefunden (Ports 8172-8191). Läuft das Spiel als Host bzw. best3dgame_server?' };
    let reply = await request(serverPort, cmd, args);
    if (reply === null && (await findServer())) reply = await request(serverPort, cmd, args); // neu gestartet?
    return reply ?? { ok: false, fehler: 'Der Spielserver antwortet nicht mehr.' };
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const oneLine = (text) => String(text ?? '').replace(/\s+/g, ' ').trim();

// ---------------------------------------------------------------------------
// Werkzeuge
// ---------------------------------------------------------------------------
const playerIdSchema = { type: 'integer', description: 'spieler_id aus der Nachricht bzw. aus spielzustand' };

const tools = [
    {
        name: 'warte_auf_ki_nachricht',
        description:
            'Wartet auf neue Chat-Wünsche an die KI ("/ki TEXT" im Spiel) und liefert sie mit Spieler, spieler_id und ' +
            'Position (x, z in m, blick_grad: 0 = Norden/-z, 90 = Osten/+x). Solange du daran arbeitest, sehen alle ' +
            'Spieler "KI überlegt ...". Danach immer mit chat_antworten antworten und wieder dieses Werkzeug aufrufen.',
        inputSchema: {
            type: 'object',
            properties: { timeout_sekunden: { type: 'integer', description: 'höchstens so lange warten (Standard 240)' } },
        },
        run: async ({ timeout_sekunden = 240 }) => {
            const until = Date.now() + Math.min(Math.max(timeout_sekunden, 1), 3600) * 1000;
            for (;;) {
                const reply = await command('poll');
                if (!reply.ok) return reply;
                if (reply.nachrichten.length > 0) return reply;
                if (Date.now() >= until) return { ok: true, nachrichten: [], hinweis: 'Noch nichts – einfach erneut aufrufen.' };
                await sleep(700);
            }
        },
    },
    {
        name: 'chat_antworten',
        description:
            'Schreibt eine Antwort der KI in den Spiel-Chat (alle sehen sie). Kurz und auf Deutsch, nur Zeichen aus ' +
            'Latin-1 (keine Emojis). fertig=false lässt "KI überlegt ..." stehen (Zwischenstand).',
        inputSchema: {
            type: 'object',
            properties: { text: { type: 'string' }, fertig: { type: 'boolean', description: 'Standard true' } },
            required: ['text'],
        },
        run: ({ text, fertig = true }) => command(fertig ? 'say' : 'sayon', oneLine(text)),
    },
    {
        name: 'spielzustand',
        description: 'Spielmodus, Uhrzeit, alle Spieler mit Position und Leben; im Verteidigungsmodus Phase, Runde, Nexus und Zahl der Gegner.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('state'),
    },
    {
        name: 'gegner_spawnen',
        description:
            'Nur Spielmodus Verteidigung: Waldwesen vor einem Spieler erscheinen lassen (in Blickrichtung, nebeneinander). ' +
            'Sie greifen sofort an, auch in der Vorbereitung.',
        inputSchema: {
            type: 'object',
            properties: {
                spieler_id: playerIdSchema,
                anzahl: { type: 'integer', description: '1..30, Standard 1' },
                abstand: { type: 'number', description: 'm vor dem Spieler, 2..60, Standard 6' },
            },
            required: ['spieler_id'],
        },
        run: ({ spieler_id, anzahl = 1, abstand = 6 }) => command('spawn', `${anzahl} ${spieler_id} ${abstand}`),
    },
    {
        name: 'alle_gegner_toeten',
        description: 'Besiegt alle Gegner: Waldwesen (Verteidigung) bzw. den computergesteuerten Gegner (freies Spiel).',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('killall'),
    },
    {
        name: 'level_neu_starten',
        description:
            'Verteidigung: Partie von vorn (Runde 1, Nexus, Bauten und Betten zurückgesetzt). Freies Spiel: alle Spieler ' +
            'mit vollem Leben zurück in ihr Lager.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('restart'),
    },
    {
        name: 'naechste_phase',
        description: 'Nur Verteidigung: in der Vorbereitung den Angriff sofort starten, im Angriff die Runde beenden.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('phase'),
    },
    {
        name: 'spieler_heilen',
        description: 'Volles Leben für einen Spieler (spieler_id) oder alle (ohne spieler_id).',
        inputSchema: { type: 'object', properties: { spieler_id: playerIdSchema } },
        run: ({ spieler_id = -1 }) => command('heal', String(spieler_id)),
    },
    {
        name: 'rohstoffe_geben',
        description: 'Je 50 Holz, Stein, Eisenerz und Gold für einen Spieler (spieler_id) oder alle (ohne spieler_id).',
        inputSchema: { type: 'object', properties: { spieler_id: playerIdSchema } },
        run: ({ spieler_id = -1 }) => command('resources', String(spieler_id)),
    },
    {
        name: 'server_befehle',
        description:
            'Alle Befehle der Server-API mit Argumenten und Beschreibung: Abfragen (player, players, monsters, defense, ' +
            'world, time – Leben, Rohstoffe, Uhrzeit, Gegner, ...) und Aktionen (Teleport, Gegenstände geben, Wetter, ' +
            'Wind, Mond, Speichern, ...). Für alles, wofür es oben kein eigenes Werkzeug gibt.',
        inputSchema: { type: 'object', properties: {} },
        run: () => command('help'),
    },
    {
        name: 'server_befehl',
        description: 'Führt einen Befehl der Server-API aus (Liste: server_befehle), z. B. befehl "teleport", argumente "0 10 -40".',
        inputSchema: {
            type: 'object',
            properties: {
                befehl: { type: 'string' },
                argumente: { type: 'string', description: 'durch Leerzeichen getrennt, wie in server_befehle' },
            },
            required: ['befehl'],
        },
        run: ({ befehl, argumente = '' }) => command(oneLine(befehl).split(' ')[0], oneLine(argumente)),
    },
    {
        name: 'uhrzeit_setzen',
        description: 'Stellt die Uhr der Welt für alle (Stunden 0..24, z. B. 22 = Nacht, 13 = Mittag).',
        inputSchema: { type: 'object', properties: { stunde: { type: 'number' } }, required: ['stunde'] },
        run: ({ stunde }) => command('time', String(stunde)),
    },
];

const kInstructions =
    'Du bist die KI im Spiel best3dgame (deutschsprachig). Spieler schreiben dir im Chat mit "/ki TEXT". ' +
    'Arbeite in einer Schleife: warte_auf_ki_nachricht aufrufen; für jede Nachricht den Wunsch mit den Werkzeugen ' +
    'ausführen ("vor mir" = vor dem Spieler, der geschrieben hat: seine spieler_id); dann mit chat_antworten kurz ' +
    'antworten, was du getan hast (oder warum es nicht geht); danach wieder warte_auf_ki_nachricht. Bei Fragen ohne ' +
    'Befehl einfach antworten. Gibt es kein eigenes Werkzeug, in server_befehle nachsehen und server_befehl benutzen. ' +
    'Nur Werkzeuge dieses Servers benutzen.';

// ---------------------------------------------------------------------------
// MCP über stdio (JSON-RPC 2.0, eine Nachricht je Zeile)
// ---------------------------------------------------------------------------
function reply(id, result) {
    process.stdout.write(JSON.stringify({ jsonrpc: '2.0', id, result }) + '\n');
}
function replyError(id, code, message) {
    process.stdout.write(JSON.stringify({ jsonrpc: '2.0', id, error: { code, message } }) + '\n');
}

async function handle(message) {
    const { id, method, params } = message;
    if (id === undefined) return; // Benachrichtigung (z. B. notifications/initialized)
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
        if (!tool) return replyError(id, -32602, `Unbekanntes Werkzeug ${params?.name}`);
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
        return replyError(id, -32601, `Unbekannte Methode ${method}`);
    }
}

const lines = readline.createInterface({ input: process.stdin });
lines.on('line', (line) => {
    if (!line.trim()) return;
    let message;
    try {
        message = JSON.parse(line);
    } catch {
        return replyError(null, -32700, 'Kein gültiges JSON');
    }
    handle(message);
});
lines.on('close', () => process.exit(0));
