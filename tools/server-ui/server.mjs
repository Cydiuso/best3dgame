// best3dgame server interface – backend.
//
// Small Node server without further packages: starts and stops best3dgame_server with the options from the browser,
// shows its console live (server-sent events) and accepts console commands. The interface itself is
// React (src/), built into dist/ with "npm run build" and served from here.
//
// Usage: node server.mjs [--port 8190] [--listen 127.0.0.1] [--server PATH] [--worlds FOLDER]
//                         [--password TEXT] [--autostart]
//
//   --port       TCP port of the interface (default 8190; the game server itself uses UDP 8172)
//   --listen     address the interface listens on. Default only this machine (127.0.0.1).
//                Other addresses (e.g. 0.0.0.0) only with --password, otherwise anyone could control the server.
//   --server     path to best3dgame_server[.exe]; default: the one built last under ../../build/
//   --worlds     worlds folder; default as for the server: worlds/ next to the program
//   --password   password (the browser asks via HTTP basic login, any user name).
//                Alternatively the environment variable B3D_UI_PASSWORD.
//   --autostart  start the game server at startup with the settings used last
//
// The game server is controlled via its console (stdin): "quit" ends it cleanly, it saves while doing so.
// Players online are derived from its log lines (see parseServerLine) – if their format changes in
// src/server/Server.cpp, it must be adjusted here as well.

import { spawn } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import fsp from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, '..', '..');
const distDir = path.join(here, 'dist');
const settingsPath = path.join(here, 'settings.json');
const isWindows = process.platform === 'win32';

// Limits as in the C++ code (src/net/Protocol.h, src/server/WorldStore.h)
const kDefaultGamePort = 8172;
const kMaxPlayers = 32;
const kMaxWorldNameBytes = 24;
const kMaxServerNameBytes = 64;
const kMaxSeed = 0xffffffff;
// Settings of a new world: server option --<key> with level 0..3 or (day, night) minutes 5..720 in steps of 5
// (WorldSettings in src/world/WorldSettings.h); the same list in src/components/ServerForm.jsx (there with names)
const kWorldSettings = ['mountains', 'valley-mountains', 'lakes', 'rivers', 'trees', 'weather', 'day', 'night',
    'mode', 'area'];
// The settings a project defines for its worlds (rounds, difficulty ... – whatever it has): the form takes them as
// one line "NAME=NUMBER, NAME=NUMBER" -> one server option --setting NAME=NUMBER each. Throws for the interface
function parseMatchSettings(text) {
    const args = [];
    for (const part of String(text ?? '').split(',').map((p) => p.trim()).filter(Boolean)) {
        const equals = part.lastIndexOf('=');
        const name = equals > 0 ? part.slice(0, equals).trim() : '';
        const value = equals > 0 ? part.slice(equals + 1).trim() : '';
        if (!name || /[="\x00-\x1f\x7f]/.test(name) || !/^-?\d+(\.\d+)?$/.test(value))
            throw new Error(`Einstellungen des Projekts: "${part}" verstehe ich nicht – erwartet NAME=ZAHL, z. B. Runden=15.`);
        args.push('--setting', `${name}=${value}`);
    }
    return args;
}
const isMinutes = (key) => key === 'day' || key === 'night';
const validSetting = (key, v) =>
    Number.isInteger(v) &&
    (isMinutes(key) ? v >= 5 && v <= 720 && v % 5 === 0 : v >= 0 && v <= (key === 'mode' ? 1 : 3));
const kMaxLogLines = 2000;
const kStopTimeoutMs = 20000; // the server may take this long to save, then it is killed

// ---------------------------------------------------------------------------
// Options
// ---------------------------------------------------------------------------
function parseOptions(argv) {
    const options = {
        port: 8190,
        listen: '127.0.0.1',
        server: '',
        worlds: '',
        password: process.env.B3D_UI_PASSWORD ?? '',
        autostart: false,
    };
    for (let i = 0; i < argv.length; ++i) {
        const a = argv[i];
        const next = () => argv[++i] ?? '';
        if (a === '--port') options.port = Number(next());
        else if (a === '--listen') options.listen = next();
        else if (a === '--server') options.server = path.resolve(next());
        else if (a === '--worlds') options.worlds = path.resolve(next());
        else if (a === '--password') options.password = next();
        else if (a === '--autostart') options.autostart = true;
        else if (a === '--help' || a === '-h') {
            console.log('Usage: node server.mjs [--port 8190] [--listen 127.0.0.1] [--server PATH] [--worlds FOLDER]');
            console.log('                        [--password TEXT] [--autostart]   (details: header comment in server.mjs)');
            process.exit(0);
        } else {
            console.error(`Unknown option ${a} (--help shows all)`);
            process.exit(1);
        }
    }
    if (!Number.isInteger(options.port) || options.port < 1 || options.port > 65535) {
        console.error('Invalid --port.');
        process.exit(1);
    }
    return options;
}

const options = parseOptions(process.argv.slice(2));

function isLoopback(address) {
    return address === 'localhost' || address === '::1' || address === '[::1]' || address.startsWith('127.');
}

if (!isLoopback(options.listen) && !options.password) {
    console.error(`The interface is to listen on ${options.listen}, i.e. be reachable from other machines.`);
    console.error('That needs a password: --password TEXT or the environment variable B3D_UI_PASSWORD.');
    process.exit(1);
}

// Server program built last (Release before Debug), as long as none is given
function findServerBinary() {
    if (options.server) return fs.existsSync(options.server) ? options.server : null;
    const exe = isWindows ? 'best3dgame_server.exe' : 'best3dgame_server';
    const candidates = ['Release', 'linux-Release', 'Debug', 'linux-Debug']
        .map((dir) => path.join(repoRoot, 'build', dir, exe))
        .filter((file) => fs.existsSync(file));
    candidates.sort((a, b) => fs.statSync(b).mtimeMs - fs.statSync(a).mtimeMs);
    return candidates[0] ?? null;
}

// Like the server itself: worlds/ next to the program
function worldsDir(binary) {
    if (options.worlds) return options.worlds;
    return binary ? path.join(path.dirname(binary), 'worlds') : null;
}

// ---------------------------------------------------------------------------
// Reading worlds (file format: src/server/WorldStore.h, "key=value" per line)
// ---------------------------------------------------------------------------
async function readKeyValues(file) {
    let text;
    try {
        text = await fsp.readFile(file, 'utf8');
    } catch {
        return null;
    }
    const values = {};
    for (const raw of text.split('\n')) {
        const line = raw.replace(/\r$/, '');
        if (!line || line.startsWith('#')) continue;
        const eq = line.indexOf('=');
        if (eq >= 0) values[line.slice(0, eq)] = line.slice(eq + 1);
    }
    return values;
}

// Like WorldStore::list, additionally sorted by "last played" (newest first). Only call on request:
// reads every player file.
async function listWorlds(dir) {
    if (!dir) return [];
    let entries;
    try {
        entries = await fsp.readdir(dir, { withFileTypes: true });
    } catch {
        return [];
    }
    const worlds = [];
    for (const entry of entries) {
        if (!entry.isDirectory()) continue;
        const values = await readKeyValues(path.join(dir, entry.name, 'world.txt'));
        if (!values) continue;
        let players = 0;
        let lastPlayed = '';
        let files = [];
        try {
            files = await fsp.readdir(path.join(dir, entry.name, 'players'));
        } catch {
            // world without a players folder: never played
        }
        for (const file of files) {
            if (!file.endsWith('.txt')) continue;
            ++players;
            const player = await readKeyValues(path.join(dir, entry.name, 'players', file));
            // "YYYY-MM-DD hh:mm:ss" can be compared as text
            if (player?.lastSeen && player.lastSeen > lastPlayed) lastPlayed = player.lastSeen;
        }
        const settings = {};
        for (const key of kWorldSettings) {
            // world.txt: dayMinutes, nightMinutes, valleyMountains
            const fileKey = isMinutes(key) ? `${key}Minutes` : key === 'valley-mountains' ? 'valleyMountains' : key;
            if (/^\d+$/.test(values[fileKey] ?? '')) settings[key] = Number(values[fileKey]);
        }
        // What was chosen for the settings of its project: "setting:NAME=NUMBER"
        const match = Object.entries(values).filter(([key]) => key.startsWith('setting:')).map(([key, value]) => `${key.slice(8)} ${value}`);
        worlds.push({ name: entry.name, seed: Number(values.seed), settings, match, project: values.project ?? '',
            created: values.created ?? '', players, lastPlayed });
    }
    worlds.sort((a, b) => (a.lastPlayed !== b.lastPlayed ? (a.lastPlayed < b.lastPlayed ? 1 : -1) : a.name.localeCompare(b.name)));
    return worlds;
}

// Like checkWorldName in src/server/WorldStore.cpp: what works as a folder under Windows and Linux alike
function checkWorldName(name) {
    if (!name) return 'Bitte einen Namen für die Welt eingeben.';
    if (Buffer.byteLength(name, 'utf8') > kMaxWorldNameBytes)
        return `Der Weltname ist zu lang (höchstens ${kMaxWorldNameBytes} Zeichen).`;
    if (/[\\/:*?"<>|\x00-\x1f\x7f]/.test(name)) return 'Im Weltnamen sind \\ / : * ? " < > | nicht erlaubt.';
    if (/^[ .]|[ .]$/.test(name)) return 'Der Weltname darf nicht mit Punkt oder Leerzeichen beginnen oder enden.';
    if (/^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/i.test(name.split('.')[0]))
        return `"${name}" ist unter Windows ein reservierter Name.`;
    return null;
}

// ---------------------------------------------------------------------------
// Settings (options used last, only for this interface)
// ---------------------------------------------------------------------------
const defaultSettings = { world: 'standard', port: kDefaultGamePort, maxPlayers: 16, name: '', ai: false };

function loadSettings() {
    try {
        return { ...defaultSettings, ...JSON.parse(fs.readFileSync(settingsPath, 'utf8')) };
    } catch {
        return { ...defaultSettings };
    }
}

function saveSettings(settings) {
    try {
        fs.writeFileSync(settingsPath, JSON.stringify(settings, null, 2) + '\n');
    } catch (error) {
        uiLog(`Settings could not be saved: ${error.message}`);
    }
}

let settings = loadSettings();

// ---------------------------------------------------------------------------
// Log and live connections to the browser
// ---------------------------------------------------------------------------
const logLines = []; // {id, at, source: 'server' | 'ui', text}
let nextLogId = 1;
const eventClients = new Set();

function broadcast(event, data) {
    const message = `event: ${event}\ndata: ${JSON.stringify(data)}\n\n`;
    for (const res of eventClients) res.write(message);
}

function addLog(source, text) {
    const line = { id: nextLogId++, at: Date.now(), source, text };
    logLines.push(line);
    if (logLines.length > kMaxLogLines) logLines.splice(0, logLines.length - kMaxLogLines);
    broadcast('log', line);
}

function uiLog(text) {
    console.log(text);
    addLog('ui', text);
}

// ---------------------------------------------------------------------------
// Game server process
// ---------------------------------------------------------------------------
const game = {
    child: null,
    status: 'stopped', // stopped | starting | running | stopping
    startedAt: 0,
    config: null, // {world, newWorld, seed, port, maxPlayers, name}
    commandLine: '',
    players: new Map(), // name -> {id, name, address, since}
    maxPlayers: 0,
    lastExit: null, // {code, signal, at}
    killTimer: null,
};

function publicState() {
    const binary = findServerBinary();
    return {
        status: game.status,
        startedAt: game.startedAt,
        config: game.config,
        commandLine: game.commandLine,
        players: [...game.players.values()].sort((a, b) => a.id - b.id),
        maxPlayers: game.maxPlayers,
        lastExit: game.lastExit,
        binary,
        worldsDir: worldsDir(binary),
        settings,
        limits: { maxPlayers: kMaxPlayers, maxWorldNameBytes: kMaxWorldNameBytes, maxServerNameBytes: kMaxServerNameBytes },
    };
}

function publishState() {
    broadcast('state', publicState());
}

// Lines of the server from which the player list is made (formats from src/server/Server.cpp):
//   [12:00:00] Name (1.2.3.4:5678) joined [ID 3] - 2/16 players - Elf, ...
//   [12:00:00] Name left the server (reason) - 1/16 players
//   [12:00:00] "Server name" running on UDP port 8172 | seed 1337 | max. 16 players
const kTime = String.raw`^\[\d\d:\d\d:\d\d\] `;
// Race optional: older servers do not write it yet
const kJoinLine = new RegExp(kTime + String.raw`(.+) \((.+)\) joined \[ID (\d+)\] - \d+\/(\d+) players(?: - ([^,]+),)?`);
const kLeaveLine = new RegExp(kTime + String.raw`(.+) left the server \(.*\) - \d+\/(\d+) players$`);
const kReadyLine = new RegExp(kTime + String.raw`".*" running on UDP port \d+ \| seed \d+ \| max\. (\d+) players`);

function parseServerLine(text) {
    let m;
    if ((m = kReadyLine.exec(text))) {
        game.maxPlayers = Number(m[1]);
        game.status = 'running';
        publishState();
    } else if ((m = kJoinLine.exec(text))) {
        game.players.set(m[1], { id: Number(m[3]), name: m[1], address: m[2], race: m[5] ?? '', since: Date.now() });
        game.maxPlayers = Number(m[4]);
        publishState();
    } else if ((m = kLeaveLine.exec(text))) {
        game.players.delete(m[1]);
        publishState();
    }
}

// Read the output line by line (packets can end in the middle of a line)
function readLines(stream, onLine) {
    let buffer = '';
    stream.setEncoding('utf8');
    stream.on('data', (chunk) => {
        buffer += chunk;
        let nl;
        while ((nl = buffer.indexOf('\n')) >= 0) {
            onLine(buffer.slice(0, nl).replace(/\r$/, ''));
            buffer = buffer.slice(nl + 1);
        }
    });
    stream.on('end', () => {
        if (buffer) onLine(buffer);
    });
}

// Checks the input from the browser and builds the arguments for best3dgame_server from it.
// Throws an Error with a message for the interface (German like the rest of the interface).
async function buildLaunch(input, binary) {
    const dir = worldsDir(binary);
    const worlds = await listWorlds(dir);
    const world = String(input.world ?? '').trim();
    const newWorld = Boolean(input.newWorld);
    const existing = worlds.find((w) => (isWindows ? w.name.toLowerCase() === world.toLowerCase() : w.name === world));

    let seed = null;
    const settingArgs = [];
    if (newWorld) {
        for (const key of kWorldSettings) {
            const level = input.settings?.[key];
            if (level === undefined) continue; // default of the server
            if (!validSetting(key, level))
                throw new Error(isMinutes(key) ? `${key === 'day' ? 'Tag' : 'Nacht'}: 5 bis 720 Minuten in 5er-Schritten.`
                                               : `Ungültige Welteinstellung ${key}.`);
            settingArgs.push(`--${key}`, String(level));
        }
        if (input.settings?.mode === 1) settingArgs.push(...parseMatchSettings(input.matchSettings));
        const error = checkWorldName(world);
        if (error) throw new Error(error);
        if (existing) throw new Error(`Die Welt "${existing.name}" gibt es schon – oben auswählen oder anderen Namen nehmen.`);
        const seedText = String(input.seed ?? '').trim();
        if (seedText === '') seed = crypto.randomInt(0, kMaxSeed + 1);
        else if (/^\d{1,10}$/.test(seedText) && Number(seedText) <= kMaxSeed) seed = Number(seedText);
        else throw new Error(`Der Seed muss eine Zahl von 0 bis ${kMaxSeed} sein (leer = zufällig).`);
    } else if (!existing) {
        throw new Error(world ? `Die Welt "${world}" gibt es nicht.` : 'Bitte eine Welt auswählen.');
    }

    const port = Number(input.port);
    if (!Number.isInteger(port) || port < 1 || port > 65535) throw new Error('Der Port muss zwischen 1 und 65535 liegen.');
    const maxPlayers = Number(input.maxPlayers);
    if (!Number.isInteger(maxPlayers) || maxPlayers < 1 || maxPlayers > kMaxPlayers)
        throw new Error(`Maximal 1 bis ${kMaxPlayers} Spieler.`);
    const name = String(input.name ?? '').trim();
    if (Buffer.byteLength(name, 'utf8') > kMaxServerNameBytes)
        throw new Error(`Der Servername ist zu lang (höchstens ${kMaxServerNameBytes} Bytes).`);
    if (/[\x00-\x1f\x7f]/.test(name)) throw new Error('Der Servername enthält Steuerzeichen.');

    const worldName = existing?.name ?? world;
    // Without an own worlds folder the name is enough (the server looks for it in worlds/ next to itself), otherwise the full path
    const worldArg = options.worlds ? path.join(dir, worldName) : worldName;
    const args = ['--world', worldArg, '--port', String(port), '--max-players', String(maxPlayers)];
    if (seed !== null) args.push('--seed', String(seed), ...settingArgs);
    // Project with the rules of the match (editor, area "Logik"): only for new worlds, empty = the example
    const project = String(input.project ?? '').trim();
    if (project && seed !== null) {
        if (Buffer.byteLength(project, 'utf8') > 32 || /[\x00-\x1f\x7f/\\:*?"<>|]/.test(project))
            throw new Error('Der Projektname ist zu lang (höchstens 32 Bytes) oder enthält Zeichen, die in Ordnernamen stören.');
        args.push('--project', project);
    }
    if (name) args.push('--name', name);
    const ai = input.ai === true; // AI in the chat: "/ki ..." starts Claude Code of this machine (tools/mcp)
    if (ai) args.push('--ai');
    return { args, config: { world: worldName, newWorld, seed: seed ?? existing.seed, port, maxPlayers, name, ai } };
}

function quoteArg(arg) {
    return /[\s"]/.test(arg) ? `"${arg.replace(/"/g, '\\"')}"` : arg;
}

async function startGame(input) {
    if (game.child) throw new Error('Der Server läuft bereits.');
    const binary = findServerBinary();
    if (!binary)
        throw new Error('best3dgame_server nicht gefunden – erst bauen (build.bat bzw. ./build.sh) oder --server angeben.');
    const { args, config } = await buildLaunch(input, binary);

    const child = spawn(binary, args, { cwd: path.dirname(binary), stdio: ['pipe', 'pipe', 'pipe'], windowsHide: true });
    game.child = child;
    game.status = 'starting';
    game.startedAt = Date.now();
    game.config = config;
    game.commandLine = [path.basename(binary), ...args].map(quoteArg).join(' ');
    game.players.clear();
    game.maxPlayers = config.maxPlayers;
    uiLog(`Starting ${game.commandLine}`);

    settings = { world: config.world, port: config.port, maxPlayers: config.maxPlayers, name: config.name, ai: config.ai };
    saveSettings(settings);

    child.stdin.on('error', () => {}); // server already gone: the command goes nowhere, exit reports the rest
    const onLine = (text) => {
        addLog('server', text);
        parseServerLine(text);
    };
    readLines(child.stdout, onLine);
    readLines(child.stderr, onLine);
    child.on('error', (error) => uiLog(`Server could not be started: ${error.message}`));
    child.on('exit', (code, signal) => {
        clearTimeout(game.killTimer);
        game.child = null;
        game.status = 'stopped';
        game.players.clear();
        game.lastExit = { code, signal, at: Date.now() };
        uiLog(signal ? `Server ended (signal ${signal}).` : `Server ended (exit code ${code}).`);
        publishState();
        broadcast('worlds', null); // save states have changed: the browser reloads the list
    });
    publishState();
}

function sendCommand(line) {
    if (!game.child) throw new Error('Der Server läuft nicht.');
    game.child.stdin.write(line + '\n');
}

function stopGame() {
    if (!game.child || game.status === 'stopping') return;
    game.status = 'stopping';
    uiLog('Stopping the server (saves all save states) ...');
    sendCommand('quit');
    game.killTimer = setTimeout(() => {
        if (!game.child) return;
        uiLog(`Server has not reacted for ${kStopTimeoutMs / 1000} s – killing it.`);
        game.child.kill('SIGKILL');
    }, kStopTimeoutMs);
    publishState();
}

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------
function sendJson(res, status, data) {
    res.writeHead(status, { 'Content-Type': 'application/json; charset=utf-8', 'Cache-Control': 'no-store' });
    res.end(JSON.stringify(data));
}

// Without a password only requests to this machine: prevents a foreign web page from operating the interface via
// its own DNS name that points to 127.0.0.1 (DNS rebinding)
function hostAllowed(req) {
    if (options.password) return true;
    try {
        const host = new URL(`http://${req.headers.host ?? ''}`).hostname;
        return isLoopback(host) || host === options.listen;
    } catch {
        return false;
    }
}

const passwordHash = crypto.createHash('sha256').update(options.password).digest();

function authorized(req) {
    if (!options.password) return true;
    const header = req.headers.authorization ?? '';
    if (!header.startsWith('Basic ')) return false;
    const decoded = Buffer.from(header.slice(6), 'base64').toString('utf8');
    const given = decoded.slice(decoded.indexOf(':') + 1); // the user name does not matter
    const givenHash = crypto.createHash('sha256').update(given).digest();
    return crypto.timingSafeEqual(givenHash, passwordHash);
}

// Writing requests only as JSON and only from this page: a foreign web page then cannot slip in commands
// (a form may not send application/json, fetch needs CORS for that, which does not exist here)
function sameOriginJson(req) {
    if (!(req.headers['content-type'] ?? '').startsWith('application/json')) return false;
    const origin = req.headers.origin;
    if (!origin) return true;
    try {
        return new URL(origin).host === req.headers.host;
    } catch {
        return false;
    }
}

async function readJsonBody(req) {
    let body = '';
    for await (const chunk of req) {
        body += chunk;
        if (body.length > 16 * 1024) throw new Error('Anfrage zu groß.');
    }
    return body ? JSON.parse(body) : {};
}

async function handleApi(req, res, url) {
    const route = `${req.method} ${url.pathname}`;
    if (req.method === 'POST' && !sameOriginJson(req)) return sendJson(res, 403, { error: 'Nur von dieser Seite aus.' });

    switch (route) {
        case 'GET /api/state':
            return sendJson(res, 200, publicState());
        case 'GET /api/worlds': {
            const worlds = await listWorlds(worldsDir(findServerBinary()));
            return sendJson(res, 200, worlds);
        }
        case 'GET /api/events': {
            res.writeHead(200, {
                'Content-Type': 'text/event-stream; charset=utf-8',
                'Cache-Control': 'no-store',
                Connection: 'keep-alive',
            });
            res.write(`event: init\ndata: ${JSON.stringify({ state: publicState(), log: logLines })}\n\n`);
            eventClients.add(res);
            req.on('close', () => eventClients.delete(res));
            return;
        }
        case 'POST /api/start':
            try {
                await startGame(await readJsonBody(req));
                return sendJson(res, 200, publicState());
            } catch (error) {
                return sendJson(res, 400, { error: error.message });
            }
        case 'POST /api/stop':
            stopGame();
            return sendJson(res, 200, publicState());
        case 'POST /api/command':
            try {
                const { line } = await readJsonBody(req);
                const command = String(line ?? '').replace(/[\r\n]/g, ' ').trim().slice(0, 200);
                if (!command) throw new Error('Leerer Befehl.');
                addLog('ui', `> ${command}`);
                sendCommand(command);
                return sendJson(res, 200, { ok: true });
            } catch (error) {
                return sendJson(res, 400, { error: error.message });
            }
        default:
            return sendJson(res, 404, { error: 'Unbekannte Anfrage.' });
    }
}

const kMimeTypes = {
    '.html': 'text/html; charset=utf-8',
    '.js': 'text/javascript; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.svg': 'image/svg+xml',
    '.png': 'image/png',
    '.ico': 'image/x-icon',
    '.json': 'application/json; charset=utf-8',
    '.woff2': 'font/woff2',
};

async function serveStatic(res, pathname) {
    // Resolve the path only within dist/ (no "../")
    const file = path.resolve(distDir, '.' + decodeURIComponent(pathname));
    const inside = file === distDir || file.startsWith(distDir + path.sep);
    let target = inside ? file : null;
    if (target) {
        try {
            if ((await fsp.stat(target)).isDirectory()) target = path.join(target, 'index.html');
            await fsp.access(target);
        } catch {
            target = path.join(distDir, 'index.html'); // everything unknown shows the interface
        }
    } else {
        target = path.join(distDir, 'index.html');
    }
    try {
        const data = await fsp.readFile(target);
        res.writeHead(200, { 'Content-Type': kMimeTypes[path.extname(target)] ?? 'application/octet-stream' });
        res.end(data);
    } catch {
        res.writeHead(503, { 'Content-Type': 'text/plain; charset=utf-8' });
        res.end('Die Oberfläche ist noch nicht gebaut: im Ordner tools/server-ui "npm run build" ausführen.\n');
    }
}

const httpServer = http.createServer(async (req, res) => {
    try {
        if (!hostAllowed(req)) {
            res.writeHead(403, { 'Content-Type': 'text/plain; charset=utf-8' });
            return res.end('Nur über localhost erreichbar.\n');
        }
        if (!authorized(req)) {
            res.writeHead(401, { 'WWW-Authenticate': 'Basic realm="best3dgame Server", charset="UTF-8"' });
            return res.end();
        }
        const url = new URL(req.url ?? '/', 'http://localhost');
        if (url.pathname.startsWith('/api/')) return await handleApi(req, res, url);
        return await serveStatic(res, url.pathname);
    } catch (error) {
        if (!res.headersSent) sendJson(res, 500, { error: error.message });
        else res.end();
    }
});

// Keep the connections to the browser open (proxies close silent connections after a while otherwise)
setInterval(() => {
    for (const res of eventClients) res.write(': ping\n\n');
}, 25000).unref();

httpServer.on('error', (error) => {
    console.error(`Interface cannot start: ${error.message}`);
    process.exit(1);
});

httpServer.listen(options.port, options.listen, async () => {
    const shown = options.listen.includes(':') ? `[${options.listen}]` : options.listen;
    console.log(`best3dgame server interface: http://${shown === '0.0.0.0' ? 'localhost' : shown}:${options.port}/`);
    const binary = findServerBinary();
    console.log(binary ? `Server program: ${binary}` : 'Server program not found – build first or give --server.');
    if (!fs.existsSync(path.join(distDir, 'index.html'))) console.log('Note: interface not built yet – "npm run build".');
    if (options.autostart) {
        const exists = (await listWorlds(worldsDir(binary))).some((w) => w.name === settings.world);
        // New world as with the server without --seed: 1337, the same landscape as in the local game
        startGame({ ...settings, newWorld: !exists, seed: '1337' }).catch((error) => uiLog(`Autostart failed: ${error.message}`));
    }
});

// Ctrl+C / kill: first end the game server cleanly (it saves), then itself
let shuttingDown = false;
function shutdown() {
    if (shuttingDown || !game.child) process.exit(0); // second Ctrl+C: right away
    shuttingDown = true;
    console.log('Stopping the game server ... (Ctrl+C again aborts)');
    game.child.once('exit', () => process.exit(0));
    stopGame();
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
