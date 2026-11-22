// Optionen von best3dgame_server (siehe src/server/main.cpp) und Start/Stopp.

import { useState } from 'react';

import { postJson, sendCommand } from '../api.js';

const kNewWorld = '__neu__';

// Einstellungen einer neuen Welt (WorldSettings in src/world/WorldSettings.h, Server-Optionen --mountains ...): Stufen
// 0..3 bzw. Minuten (Tag, Nacht: 5..720 in 5er-Schritten), Standard wie die bisherige Welt. Gleiche Liste in server.mjs
// (kWorldSettings) zum Prüfen.
const kWorldSettings = [
    { key: 'mountains', label: 'Berge', levels: ['Hügelland', 'Mittelgebirge', 'Gebirge', 'Hochgebirge'], standard: 2 },
    { key: 'valley-mountains', label: 'Berge im Tal', levels: ['Keine', 'Hügel', 'Einzelne Berge', 'Viele Berge'], standard: 0 },
    { key: 'lakes', label: 'Seen', levels: ['Keine', 'Wenige', 'Einige', 'Viele'], standard: 0 },
    { key: 'rivers', label: 'Flüsse', levels: ['Keine', 'Bäche', 'Bäche, Flüsse', 'Mit Strom'], standard: 0 },
    { key: 'trees', label: 'Wald', levels: ['Licht', 'Normal', 'Dicht', 'Urwald'], standard: 1 },
    { key: 'weather', label: 'Wetter', levels: ['Wechselhaft', 'Meist sonnig', 'Meist trüb', 'Stürmisch'], standard: 0 },
    { key: 'day', label: 'Tag (min)', minutes: true, standard: 15 },
    { key: 'night', label: 'Nacht (min)', minutes: true, standard: 5 },
    // Spielmodus (oben im Formular als Umschalter); Verteidigung (docs/KONZEPT.md): Runden, Schwierigkeit, Gebiet,
    // Vorbereitung gelten nur dort (defense)
    { key: 'mode', label: 'Spielmodus', levels: ['Freies Spiel', 'Verteidigung'], standard: 0, mode: true },
    { key: 'rounds', label: 'Runden', levels: ['5', '10', '15', '20'], standard: 1, defense: true },
    { key: 'difficulty', label: 'Schwierigkeit', levels: ['Leicht', 'Normal', 'Schwer', 'Sehr schwer'], standard: 1, defense: true },
    { key: 'area', label: 'Gebiet', levels: ['Klein (150 m)', 'Mittel (250 m)', 'Groß (400 m)', 'Riesig (600 m)'], standard: 1, defense: true },
    { key: 'prepare', label: 'Vorbereitung', levels: ['2 min', '3 min', '4 min', '5 min'], standard: 1, defense: true },
];
const kModeSetting = kWorldSettings.find((s) => s.mode);
const kTerrainSettings = kWorldSettings.filter((s) => !s.mode && !s.defense);
const kDefenseSettings = kWorldSettings.filter((s) => s.defense);
const isDefense = (settings) => (settings?.mode ?? 0) === 1;
const settingOf = (form, s) => form.settings?.[s.key] ?? s.standard;
const valueName = (s, v) => (s.minutes ? `${v} min` : s.levels[v]);
// "Gebirge · Teich · Wald Normal · ..." für die Beschreibung einer vorhandenen Welt (Verteidigung: dazu deren Werte)
const describeSettings = (settings) =>
    kTerrainSettings.map((s) => (s.key === 'trees' ? 'Wald ' : s.key === 'day' ? 'Tag ' : s.key === 'night' ? 'Nacht ' : '') +
        valueName(s, settings?.[s.key] ?? s.standard)).join(' · ');
const describeDefense = (settings) =>
    kDefenseSettings.map((s) => `${s.label} ${valueName(s, settings?.[s.key] ?? s.standard)}`).join(' · ');
export const modeName = (settings) => kModeSetting.levels[settings?.mode ?? 0];

// So würde der Server aufgerufen – zur Orientierung, gestartet wird mit den geprüften Werten des Backends
function previewCommand(form) {
    const args = ['best3dgame_server', '--world', form.world || 'NAME', '--port', form.port, '--max-players', form.maxPlayers];
    if (form.newWorld) {
        args.push('--seed', form.seed.trim() || '<zufällig>');
        for (const s of kWorldSettings)
            if (!s.defense || isDefense(form.settings)) args.push(`--${s.key}`, settingOf(form, s));
    }
    if (form.newWorld && isDefense(form.settings) && (form.project ?? '').trim()) args.push('--projekt', form.project.trim());
    if (form.name.trim()) args.push('--name', form.name.trim());
    if (form.ki) args.push('--ki');
    return args.map((a) => (/[\s"]/.test(String(a)) ? `"${a}"` : a)).join(' ');
}

export default function ServerForm({ form, setForm, worlds, state }) {
    const [error, setError] = useState('');
    const [busy, setBusy] = useState(false);
    const running = state.status !== 'stopped';
    const selected = worlds.find((w) => w.name === form.world);
    const { limits } = state;

    const update = (patch) => {
        setForm((f) => ({ ...f, ...patch }));
        setError('');
    };

    const start = async (e) => {
        e.preventDefault();
        setBusy(true);
        setError('');
        try {
            const result = await postJson('/api/start', form);
            // Die neue Welt existiert jetzt: beim nächsten Start ganz normal auswählen
            setForm((f) => ({ ...f, world: result.config.world, newWorld: false, seed: '', settings: {} }));
        } catch (err) {
            setError(err.message);
        } finally {
            setBusy(false);
        }
    };

    const stop = () => postJson('/api/stop').catch((err) => setError(err.message));
    const save = () => sendCommand('save').catch((err) => setError(err.message));
    // Eine Auswahlzeile bzw. Minutenfeld einer Welteinstellung
    const settingField = (s) => (
        <label key={s.key} className="field">
            <span>{s.label}</span>
            {s.minutes ? (
                <input
                    type="number"
                    min={5}
                    max={720}
                    step={5}
                    value={settingOf(form, s)}
                    onChange={(e) => update({ settings: { ...form.settings, [s.key]: Number(e.target.value) } })}
                />
            ) : (
                <select
                    value={settingOf(form, s)}
                    onChange={(e) => update({ settings: { ...form.settings, [s.key]: Number(e.target.value) } })}
                >
                    {s.levels.map((name, level) => (
                        <option key={level} value={level}>
                            {name}
                        </option>
                    ))}
                </select>
            )}
        </label>
    );
    const portOutsideRange = Number(form.port) < 8172 || Number(form.port) > 8191;

    return (
        <section className="panel">
            <h2>Server starten</h2>
            <form onSubmit={start}>
                <fieldset disabled={running || busy}>
                    <label className="field">
                        <span>Welt</span>
                        <select
                            value={form.newWorld ? kNewWorld : form.world}
                            onChange={(e) =>
                                e.target.value === kNewWorld
                                    ? update({ newWorld: true, world: '' })
                                    : update({ newWorld: false, world: e.target.value })
                            }
                        >
                            {worlds.map((w) => (
                                <option key={w.name} value={w.name}>
                                    {w.name} (Seed {w.seed})
                                </option>
                            ))}
                            {!form.newWorld && form.world && !selected && <option value={form.world}>{form.world}</option>}
                            <option value={kNewWorld}>+ Neue Welt anlegen ...</option>
                        </select>
                    </label>

                    {form.newWorld ? (
                        <>
                        <div className="row">
                            <label className="field grow">
                                <span>Name der neuen Welt</span>
                                <input
                                    value={form.world}
                                    maxLength={limits.maxWorldNameBytes}
                                    placeholder="z. B. Waldwelt"
                                    autoFocus
                                    onChange={(e) => update({ world: e.target.value })}
                                />
                            </label>
                            <label className="field">
                                <span>Seed</span>
                                <input
                                    value={form.seed}
                                    inputMode="numeric"
                                    maxLength={10}
                                    placeholder="leer = zufällig"
                                    onChange={(e) => update({ seed: e.target.value })}
                                />
                            </label>
                            {isDefense(form.settings) && (
                                <label className="field">
                                    <span>Projekt (Regeln aus dem Editor)</span>
                                    <input
                                        value={form.project ?? ''}
                                        maxLength={32}
                                        placeholder="leer = Verteidigung (Beispiel)"
                                        onChange={(e) => update({ project: e.target.value })}
                                    />
                                </label>
                            )}
                        </div>
                        <div className="field">
                            <span>Spielmodus</span>
                            <div className="segments">
                                {kModeSetting.levels.map((name, level) => (
                                    <button
                                        key={level}
                                        type="button"
                                        className={settingOf(form, kModeSetting) === level ? 'segment active' : 'segment'}
                                        onClick={() => update({ settings: { ...form.settings, mode: level } })}
                                    >
                                        {name}
                                    </button>
                                ))}
                            </div>
                        </div>
                        {isDefense(form.settings) && (
                            <>
                                <h3 className="group">Verteidigung</h3>
                                <div className="row wrap">{kDefenseSettings.map(settingField)}</div>
                            </>
                        )}
                        <h3 className="group">Gelände und Wetter</h3>
                        <div className="row wrap">{kTerrainSettings.map(settingField)}</div>
                        </>
                    ) : (
                        selected && (
                            <p className="hint">
                                Seed {selected.seed} · {selected.players} Spielstände · angelegt {selected.created || '?'}
                                <br />
                                <strong>{modeName(selected.settings)}</strong>
                                {isDefense(selected.settings) && <> · {describeDefense(selected.settings)}</>}
                                <br />
                                {describeSettings(selected.settings)}
                            </p>
                        )
                    )}

                    <div className="row">
                        <label className="field">
                            <span>Port (UDP)</span>
                            <input
                                type="number"
                                min={1}
                                max={65535}
                                value={form.port}
                                onChange={(e) => update({ port: e.target.value === '' ? '' : Number(e.target.value) })}
                            />
                        </label>
                        <label className="field">
                            <span>Max. Spieler</span>
                            <input
                                type="number"
                                min={1}
                                max={limits.maxPlayers}
                                value={form.maxPlayers}
                                onChange={(e) => update({ maxPlayers: e.target.value === '' ? '' : Number(e.target.value) })}
                            />
                        </label>
                    </div>
                    {portOutsideRange && <p className="hint warn">Hinweis: außerhalb von 8172–8191 – Firewall bzw. Port-Weiterleitung prüfen.</p>}

                    <label className="field">
                        <span>Servername</span>
                        <input
                            value={form.name}
                            maxLength={limits.maxServerNameBytes}
                            placeholder="best3dgame Server"
                            onChange={(e) => update({ name: e.target.value })}
                        />
                    </label>
                    <label className="check">
                        <input type="checkbox" checked={!!form.ki} onChange={(e) => update({ ki: e.target.checked })} />
                        <span>KI im Chat: „/ki …“ startet Claude Code auf diesem Rechner (ohne Zusatzkosten)</span>
                    </label>
                </fieldset>

                <code className="command">{running ? state.commandLine : previewCommand(form)}</code>

                {error && <p className="error-text">{error}</p>}

                <div className="buttons">
                    {running ? (
                        <>
                            <button type="button" className="primary danger" onClick={stop} disabled={state.status === 'stopping'}>
                                Server stoppen
                            </button>
                            <button type="button" onClick={save} disabled={state.status !== 'running'}>
                                Jetzt speichern
                            </button>
                        </>
                    ) : (
                        <button type="submit" className="primary" disabled={busy || !state.binary}>
                            {form.newWorld ? 'Welt anlegen und starten' : 'Server starten'}
                        </button>
                    )}
                </div>
                {running && <p className="hint">Änderungen an den Optionen gelten erst beim nächsten Start.</p>}
            </form>
        </section>
    );
}
