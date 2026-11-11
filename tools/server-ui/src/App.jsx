// Hauptseite: Kopfzeile mit Status, links Optionen und Welten, rechts Spieler und Konsole.

import { useCallback, useEffect, useState } from 'react';

import { formatDuration, getJson, useNow, useServerEvents } from './api.js';
import Console from './components/Console.jsx';
import PlayerList from './components/PlayerList.jsx';
import ServerForm from './components/ServerForm.jsx';
import WorldTable from './components/WorldTable.jsx';

const kStatusText = {
    stopped: 'Gestoppt',
    starting: 'Startet ...',
    running: 'Läuft',
    stopping: 'Wird beendet ...',
};

export default function App() {
    const [worlds, setWorlds] = useState(null); // null = noch nicht geladen
    const refreshWorlds = useCallback(() => {
        getJson('/api/worlds')
            .then(setWorlds)
            .catch(() => setWorlds((w) => w ?? []));
    }, []);
    const { state, log, connected } = useServerEvents(refreshWorlds);
    const [form, setForm] = useState(null);

    useEffect(() => refreshWorlds(), [refreshWorlds]);
    // Beim Hochfahren legt der Server eine neue Welt an, beim Beenden speichert er: Liste neu lesen
    const status = state?.status;
    useEffect(() => {
        if (status === 'running' || status === 'stopped') refreshWorlds();
    }, [status, refreshWorlds]);

    // Formular einmal mit den zuletzt benutzten Einstellungen füllen, sobald Zustand und Welten da sind
    useEffect(() => {
        if (form || !state || worlds === null) return;
        const { world, port, maxPlayers, name } = state.settings;
        const exists = worlds.some((w) => w.name === world);
        setForm({ world: exists ? world : worlds[0]?.name ?? world, newWorld: worlds.length === 0, seed: '', port, maxPlayers, name });
    }, [form, state, worlds]);

    if (!state || !form) {
        return <div className="loading">{connected ? 'Lade ...' : 'Verbinde mit der Oberfläche ...'}</div>;
    }

    return (
        <div className="page">
            <Header state={state} />
            {!connected && <div className="banner error">Verbindung zur Oberfläche unterbrochen – verbinde neu ...</div>}
            {!state.binary && (
                <div className="banner error">
                    best3dgame_server wurde nicht gefunden. Erst bauen (build.bat bzw. ./build.sh) oder die Oberfläche mit
                    <code>--server PFAD</code> starten.
                </div>
            )}
            <main className="layout">
                <div className="column">
                    <ServerForm form={form} setForm={setForm} worlds={worlds} state={state} />
                    <WorldTable worlds={worlds} state={state} form={form} setForm={setForm} onRefresh={refreshWorlds} />
                </div>
                <div className="column">
                    <PlayerList state={state} />
                    <Console log={log} running={state.status === 'running'} />
                </div>
            </main>
            <footer className="footer">
                <span>Programm: {state.binary ?? '–'}</span>
                <span>Welten: {state.worldsDir ?? '–'}</span>
            </footer>
        </div>
    );
}

function Header({ state }) {
    const now = useNow();
    const { status, config } = state;
    const live = status !== 'stopped';
    const exit = state.lastExit;
    return (
        <header className="header">
            <div className="title">
                <h1>best3dgame</h1>
                <span className="subtitle">Dedizierter Server</span>
            </div>
            <div className="header-info">
                <span className={`pill ${status}`}>{kStatusText[status]}</span>
                {live && config && (
                    <>
                        <Fact label="Welt" value={config.world} />
                        <Fact label="Port" value={`${config.port} UDP`} />
                        <Fact label="Spieler" value={`${state.players.length} / ${state.maxPlayers}`} />
                        <Fact label="Laufzeit" value={formatDuration(now - state.startedAt)} />
                    </>
                )}
                {!live && exit && exit.code !== 0 && (
                    <span className="warn">
                        Zuletzt beendet mit {exit.signal ? `Signal ${exit.signal}` : `Exit-Code ${exit.code}`} – siehe Konsole
                    </span>
                )}
            </div>
        </header>
    );
}

function Fact({ label, value }) {
    return (
        <span className="fact">
            <span className="fact-label">{label}</span> {value}
        </span>
    );
}
