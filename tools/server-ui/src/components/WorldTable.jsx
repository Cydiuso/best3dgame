// Gespeicherte Welten im Weltordner des Servers; ein Klick wählt die Welt für den nächsten Start, "Neue Welt" öffnet
// das Anlegen im Formular.

import { modeName } from './ServerForm.jsx';

export default function WorldTable({ worlds, state, form, setForm, onRefresh }) {
    const running = state.status !== 'stopped';
    const liveWorld = running ? state.config?.world : null;

    return (
        <section className="panel">
            <div className="panel-head">
                <h2>Welten</h2>
                <div className="buttons tight">
                    <button
                        type="button"
                        className="small"
                        disabled={running}
                        onClick={() => setForm((f) => ({ ...f, newWorld: true, world: '', seed: '', settings: {} }))}
                    >
                        + Neue Welt
                    </button>
                    <button type="button" className="small" onClick={onRefresh}>
                        Neu laden
                    </button>
                </div>
            </div>
            {worlds.length === 0 ? (
                <p className="hint">Noch keine Welten – oben eine neue anlegen.</p>
            ) : (
                <div className="table-wrap">
                    <table className="table">
                        <thead>
                            <tr>
                                <th>Welt</th>
                                <th>Modus</th>
                                <th className="num">Seed</th>
                                <th className="num">Spielstände</th>
                                <th>Angelegt</th>
                                <th>Zuletzt gespielt</th>
                            </tr>
                        </thead>
                        <tbody>
                            {worlds.map((w) => {
                                const chosen = !form.newWorld && form.world === w.name;
                                return (
                                    <tr
                                        key={w.name}
                                        className={`${chosen ? 'chosen' : ''} ${running ? '' : 'clickable'}`}
                                        onClick={() => !running && setForm((f) => ({ ...f, world: w.name, newWorld: false }))}
                                    >
                                        <td>
                                            {w.name}
                                            {w.name === liveWorld && <span className="tag">läuft</span>}
                                        </td>
                                        <td>{modeName(w.settings)}</td>
                                        <td className="num">{w.seed}</td>
                                        <td className="num">{w.players}</td>
                                        <td>{w.created.slice(0, 10) || '–'}</td>
                                        <td>{w.lastPlayed ? w.lastPlayed.slice(0, 16) : 'nie'}</td>
                                    </tr>
                                );
                            })}
                        </tbody>
                    </table>
                </div>
            )}
        </section>
    );
}
