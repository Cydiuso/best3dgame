// best3dgame Server-Oberfläche – Backend.
//
// Kleiner Node-Server ohne weitere Pakete: startet und stoppt best3dgame_server mit den Optionen aus dem Browser,
// zeigt dessen Konsole live (Server-Sent Events) und nimmt Konsolenbefehle entgegen. Die Oberfläche selbst ist
// React (src/), mit "npm run build" nach dist/ gebaut und von hier ausgeliefert.
//
// Aufruf: node server.mjs [--port 8190] [--listen 127.0.0.1] [--server PFAD] [--worlds ORDNER]
//                         [--password TEXT] [--autostart]
//
//   --port       TCP-Port der Oberfläche (Standard 8190; der Spielserver selbst nutzt UDP 8172)
//   --listen     Adresse, auf der die Oberfläche lauscht. Standard nur dieser Rechner (127.0.0.1).
//                Andere Adressen (z. B. 0.0.0.0) nur mit --password, sonst könnte jeder den Server steuern.
//   --server     Pfad zu best3dgame_server[.exe]; Standard: der zuletzt gebaute unter ../../build/
//   --worlds     Weltordner; Standard wie beim Server: worlds/ neben dem Programm
//   --password   Passwort (Browser fragt per HTTP-Basic-Anmeldung, Benutzername beliebig).
//                Alternativ Umgebungsvariable B3D_UI_PASSWORD.
//   --autostart  Spielserver beim Start mit den zuletzt benutzten Einstellungen starten
//
// Der Spielserver wird über seine Konsole gesteuert (stdin): "quit" beendet ihn sauber, er speichert dabei.
// Spieler online werden aus seinen Protokollzeilen abgeleitet (siehe parseServerLine) – ändert sich deren Format in
// src/server/Server.cpp, muss es hier mit angepasst werden.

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

// Grenzen wie im C++-Code (src/net/Protocol.h, src/server/WorldStore.h)
const kDefaultGamePort = 8172;
const kMaxPlayers = 32;
const kMaxWorldNameBytes = 24;
const kMaxServerNameBytes = 64;
const kMaxSeed = 0xffffffff;
// Einstellungen einer neuen Welt: Server-Option --<key> mit Stufe 0..3 bzw. (day, night) Minuten 5..720 in 5er-Schritten
// (WorldSettings in src/world/WorldSettings.h); gleiche Liste in src/components/ServerForm.jsx (dort mit Namen)
const kWorldSettings = ['mountains', 'valley-mountains', 'lakes', 'rivers', 'trees', 'weather', 'day', 'night',
    'mode', 'rounds', 'difficulty', 'area', 'prepare'];
const isMinutes = (key) => key === 'day' || key === 'night';
const validSetting = (key, v) =>
    Number.isInteger(v) &&
    (isMinutes(key) ? v >= 5 && v <= 720 && v % 5 === 0 : v >= 0 && v <= (key === 'mode' ? 1 : 3));
const kMaxLogLines = 2000;
const kStopTimeoutMs = 20000; // so lange darf der Server zum Speichern brauchen, danach wird er hart beendet

// ---------------------------------------------------------------------------
// Optionen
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
            console.log('Aufruf: node server.mjs [--port 8190] [--listen 127.0.0.1] [--server PFAD] [--worlds ORDNER]');
            console.log('                        [--password TEXT] [--autostart]   (Details: Kopfkommentar in server.mjs)');
            process.exit(0);
        } else {
            console.error(`Unbekannte Option ${a} (--help zeigt alle)`);
            process.exit(1);
        }
    }
    if (!Number.isInteger(options.port) || options.port < 1 || options.port > 65535) {
        console.error('Ungültiger --port.');
        process.exit(1);
    }
    return options;
}

const options = parseOptions(process.argv.slice(2));

function isLoopback(address) {
    return address === 'localhost' || address === '::1' || address === '[::1]' || address.startsWith('127.');
}

if (!isLoopback(options.listen) && !options.password) {
    console.error(`Die Oberfläche soll auf ${options.listen} lauschen, also von anderen Rechnern erreichbar sein.`);
    console.error('Dafür ist ein Passwort nötig: --password TEXT oder Umgebungsvariable B3D_UI_PASSWORD.');
    process.exit(1);
}

// Zuletzt gebautes Server-Programm (Release vor Debug), solange keins vorgegeben ist
function findServerBinary() {
    if (options.server) return fs.existsSync(options.server) ? options.server : null;
    const exe = isWindows ? 'best3dgame_server.exe' : 'best3dgame_server';
    const candidates = ['Release', 'linux-Release', 'Debug', 'linux-Debug']
        .map((dir) => path.join(repoRoot, 'build', dir, exe))
        .filter((file) => fs.existsSync(file));
    candidates.sort((a, b) => fs.statSync(b).mtimeMs - fs.statSync(a).mtimeMs);
    return candidates[0] ?? null;
}

// Wie der Server selbst: worlds/ neben dem Programm
function worldsDir(binary) {
    if (options.worlds) return options.worlds;
    return binary ? path.join(path.dirname(binary), 'worlds') : null;
}

// ---------------------------------------------------------------------------
// Welten lesen (Dateiformat: src/server/WorldStore.h, "schlüssel=wert" je Zeile)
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

// Wie WorldStore::list, zusätzlich nach "zuletzt gespielt" sortiert (neueste zuerst). Nur auf Anfrage aufrufen:
// liest jede Spielerdatei.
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
            // Welt ohne Spielerordner: noch nie gespielt
        }
        for (const file of files) {
            if (!file.endsWith('.txt')) continue;
            ++players;
            const player = await readKeyValues(path.join(dir, entry.name, 'players', file));
            // "JJJJ-MM-TT hh:mm:ss" lässt sich als Text vergleichen
            if (player?.lastSeen && player.lastSeen > lastPlayed) lastPlayed = player.lastSeen;
        }
        const settings = {};
        for (const key of kWorldSettings) {
            // world.txt: dayMinutes, nightMinutes, valleyMountains
            const fileKey = isMinutes(key) ? `${key}Minutes` : key === 'valley-mountains' ? 'valleyMountains' : key;
            if (/^\d+$/.test(values[fileKey] ?? '')) settings[key] = Number(values[fileKey]);
        }
        worlds.push({ name: entry.name, seed: Number(values.seed), settings, created: values.created ?? '', players, lastPlayed });
    }
    worlds.sort((a, b) => (a.lastPlayed !== b.lastPlayed ? (a.lastPlayed < b.lastPlayed ? 1 : -1) : a.name.localeCompare(b.name)));
    return worlds;
}

// Wie checkWorldName in src/server/WorldStore.cpp: was unter Windows und Linux gleichermaßen als Ordner geht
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
// Einstellungen (zuletzt benutzte Optionen, nur für diese Oberfläche)
// ---------------------------------------------------------------------------
const defaultSettings = { world: 'standard', port: kDefaultGamePort, maxPlayers: 16, name: '', ki: false };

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
        uiLog(`Einstellungen konnten nicht gespeichert werden: ${error.message}`);
    }
}

let settings = loadSettings();

// ---------------------------------------------------------------------------
// Protokoll und Live-Verbindungen zum Browser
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
// Spielserver-Prozess
// ---------------------------------------------------------------------------
const game = {
    child: null,
    status: 'stopped', // stopped | starting | running | stopping
    startedAt: 0,
    config: null, // {world, newWorld, seed, port, maxPlayers, name}
    commandLine: '',
    players: new Map(), // Name -> {id, name, address, since}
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

// Zeilen des Servers, aus denen die Spielerliste entsteht (Formate aus src/server/Server.cpp):
//   [12:00:00] Name (1.2.3.4:5678) ist beigetreten [ID 3] - 2/16 Spieler - Elf, ...
//   [12:00:00] Name hat den Server verlassen (Grund) - 1/16 Spieler
//   [12:00:00] "Servername" läuft auf UDP-Port 8172 | Seed 1337 | max. 16 Spieler
const kTime = String.raw`^\[\d\d:\d\d:\d\d\] `;
// Rasse optional: ältere Server schreiben sie noch nicht
const kJoinLine = new RegExp(kTime + String.raw`(.+) \((.+)\) ist beigetreten \[ID (\d+)\] - \d+\/(\d+) Spieler(?: - ([^,]+),)?`);
const kLeaveLine = new RegExp(kTime + String.raw`(.+) hat den Server verlassen \(.*\) - \d+\/(\d+) Spieler$`);
const kReadyLine = new RegExp(kTime + String.raw`".*" läuft auf UDP-Port \d+ \| Seed \d+ \| max\. (\d+) Spieler`);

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

// Ausgabe zeilenweise lesen (Pakete können mitten in einer Zeile enden)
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

// Prüft die Eingaben aus dem Browser und baut daraus die Argumente für best3dgame_server.
// Wirft Error mit einer Meldung für die Oberfläche.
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
            if (level === undefined) continue; // Standard des Servers
            if (!validSetting(key, level))
                throw new Error(isMinutes(key) ? `${key === 'day' ? 'Tag' : 'Nacht'}: 5 bis 720 Minuten in 5er-Schritten.`
                                               : `Ungültige Welteinstellung ${key}.`);
            settingArgs.push(`--${key}`, String(level));
        }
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
    // Ohne eigenen Weltordner reicht der Name (der Server sucht ihn in worlds/ neben sich), sonst der volle Pfad
    const worldArg = options.worlds ? path.join(dir, worldName) : worldName;
    const args = ['--world', worldArg, '--port', String(port), '--max-players', String(maxPlayers)];
    if (seed !== null) args.push('--seed', String(seed), ...settingArgs);
    // Projekt mit den Regeln der Partie (Editor, Bereich "Logik"): nur für neue Welten, leer = das Beispiel
    const project = String(input.project ?? '').trim();
    if (project && seed !== null) {
        if (Buffer.byteLength(project, 'utf8') > 32 || /[\x00-\x1f\x7f/\\:*?"<>|]/.test(project))
            throw new Error('Der Projektname ist zu lang (höchstens 32 Bytes) oder enthält Zeichen, die in Ordnernamen stören.');
        args.push('--projekt', project);
    }
    if (name) args.push('--name', name);
    const ki = input.ki === true; // KI im Chat: "/ki ..." startet Claude Code dieses Rechners (tools/mcp)
    if (ki) args.push('--ki');
    return { args, config: { world: worldName, newWorld, seed: seed ?? existing.seed, port, maxPlayers, name, ki } };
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
    uiLog(`Starte ${game.commandLine}`);

    settings = { world: config.world, port: config.port, maxPlayers: config.maxPlayers, name: config.name, ki: config.ki };
    saveSettings(settings);

    child.stdin.on('error', () => {}); // Server schon weg: Befehl geht ins Leere, exit meldet den Rest
    const onLine = (text) => {
        addLog('server', text);
        parseServerLine(text);
    };
    readLines(child.stdout, onLine);
    readLines(child.stderr, onLine);
    child.on('error', (error) => uiLog(`Server konnte nicht gestartet werden: ${error.message}`));
    child.on('exit', (code, signal) => {
        clearTimeout(game.killTimer);
        game.child = null;
        game.status = 'stopped';
        game.players.clear();
        game.lastExit = { code, signal, at: Date.now() };
        uiLog(signal ? `Server beendet (Signal ${signal}).` : `Server beendet (Exit-Code ${code}).`);
        publishState();
        broadcast('worlds', null); // Spielstände haben sich geändert: Browser lädt die Liste neu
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
    uiLog('Beende Server (speichert alle Spielstände) ...');
    sendCommand('quit');
    game.killTimer = setTimeout(() => {
        if (!game.child) return;
        uiLog(`Server reagiert seit ${kStopTimeoutMs / 1000} s nicht – wird hart beendet.`);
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

// Ohne Passwort nur Anfragen an diesen Rechner: verhindert, dass eine fremde Webseite über einen eigenen
// DNS-Namen, der auf 127.0.0.1 zeigt, die Oberfläche bedient (DNS-Rebinding)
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
    const given = decoded.slice(decoded.indexOf(':') + 1); // Benutzername ist egal
    const givenHash = crypto.createHash('sha256').update(given).digest();
    return crypto.timingSafeEqual(givenHash, passwordHash);
}

// Schreibende Anfragen nur als JSON und nur von dieser Seite: eine fremde Webseite kann dann keine Befehle
// unterschieben (ein Formular darf kein application/json schicken, fetch braucht dafür CORS, das es hier nicht gibt)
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
    // Pfad nur innerhalb von dist/ auflösen (kein "../")
    const file = path.resolve(distDir, '.' + decodeURIComponent(pathname));
    const inside = file === distDir || file.startsWith(distDir + path.sep);
    let target = inside ? file : null;
    if (target) {
        try {
            if ((await fsp.stat(target)).isDirectory()) target = path.join(target, 'index.html');
            await fsp.access(target);
        } catch {
            target = path.join(distDir, 'index.html'); // alles Unbekannte zeigt die Oberfläche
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

// Verbindungen zum Browser offen halten (Proxys schließen stille Verbindungen sonst nach einer Weile)
setInterval(() => {
    for (const res of eventClients) res.write(': ping\n\n');
}, 25000).unref();

httpServer.on('error', (error) => {
    console.error(`Oberfläche kann nicht starten: ${error.message}`);
    process.exit(1);
});

httpServer.listen(options.port, options.listen, async () => {
    const shown = options.listen.includes(':') ? `[${options.listen}]` : options.listen;
    console.log(`best3dgame Server-Oberfläche: http://${shown === '0.0.0.0' ? 'localhost' : shown}:${options.port}/`);
    const binary = findServerBinary();
    console.log(binary ? `Server-Programm: ${binary}` : 'Server-Programm nicht gefunden – erst bauen oder --server angeben.');
    if (!fs.existsSync(path.join(distDir, 'index.html'))) console.log('Hinweis: Oberfläche noch nicht gebaut – "npm run build".');
    if (options.autostart) {
        const exists = (await listWorlds(worldsDir(binary))).some((w) => w.name === settings.world);
        // Neue Welt wie beim Server ohne --seed: 1337, dieselbe Landschaft wie im lokalen Spiel
        startGame({ ...settings, newWorld: !exists, seed: '1337' }).catch((error) => uiLog(`Autostart fehlgeschlagen: ${error.message}`));
    }
});

// Strg+C / kill: erst den Spielserver sauber beenden (er speichert), dann selbst
let shuttingDown = false;
function shutdown() {
    if (shuttingDown || !game.child) process.exit(0); // zweites Strg+C: sofort
    shuttingDown = true;
    console.log('Beende Spielserver ... (nochmal Strg+C bricht ab)');
    game.child.once('exit', () => process.exit(0));
    stopGame();
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
