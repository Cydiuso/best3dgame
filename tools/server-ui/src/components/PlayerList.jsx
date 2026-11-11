// Spieler online (aus dem Protokoll des Servers abgeleitet) mit "Entfernen" (Konsolenbefehl kick <id>).

import { useState } from 'react';

import { formatDuration, sendCommand, useNow } from '../api.js';

export default function PlayerList({ state }) {
    const now = useNow();
    const [error, setError] = useState('');
    const live = state.status === 'running';

    const kick = (player) => {
        if (!window.confirm(`${player.name} vom Server entfernen? Der Spielstand bleibt erhalten.`)) return;
        sendCommand(`kick ${player.id}`).catch((err) => setError(err.message));
    };

    return (
        <section className="panel">
            <div className="panel-head">
                <h2>Spieler online</h2>
                {live && (
                    <span className="hint">
                        {state.players.length} / {state.maxPlayers}
                    </span>
                )}
            </div>
            {!live ? (
                <p className="hint">Der Server läuft nicht.</p>
            ) : state.players.length === 0 ? (
                <p className="hint">Noch niemand da. Im Spiel unter „Server“ die Adresse dieses Rechners und Port {state.config.port} eintragen.</p>
            ) : (
                <ul className="players">
                    {state.players.map((p) => (
                        <li key={p.id}>
                            <span className="player-id">#{p.id}</span>
                            <span className="player-name">{p.name}</span>
                            {p.race && <span className="race">{p.race}</span>}
                            <span className="player-meta">
                                {p.address} · seit {formatDuration(now - p.since)}
                            </span>
                            <button type="button" className="small danger" onClick={() => kick(p)}>
                                Entfernen
                            </button>
                        </li>
                    ))}
                </ul>
            )}
            {error && <p className="error-text">{error}</p>}
        </section>
    );
}
