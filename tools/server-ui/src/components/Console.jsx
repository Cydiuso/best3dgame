// Konsole des Servers: Ausgabe live, Befehle wie in der Konsole von best3dgame_server (status, save, kick, help,
// neustart).

import { useLayoutEffect, useRef, useState } from 'react';

import { sendCommand } from '../api.js';

// neustart: nur in Verteidigungswelten (Partie von vorn), sonst meldet der Server einen unbekannten Befehl
const kQuickCommands = ['status', 'save', 'help', 'neustart'];

function lineClass(line) {
    if (line.source === 'ui') return 'ui';
    if (line.text.includes('FEHLER')) return 'error';
    if (line.text.includes('ist beigetreten')) return 'ok';
    if (line.text.includes('hat den Server verlassen')) return 'dim';
    return '';
}

export default function Console({ log, running }) {
    const [input, setInput] = useState('');
    const [history, setHistory] = useState([]);
    const [historyIndex, setHistoryIndex] = useState(-1); // -1 = neue Eingabe
    const [error, setError] = useState('');
    const outputRef = useRef(null);
    const stickToBottom = useRef(true); // nur mitscrollen, wenn man nicht gerade weiter oben liest

    useLayoutEffect(() => {
        const el = outputRef.current;
        if (el && stickToBottom.current) el.scrollTop = el.scrollHeight;
    }, [log]);

    const onScroll = () => {
        const el = outputRef.current;
        stickToBottom.current = el.scrollHeight - el.scrollTop - el.clientHeight < 40;
    };

    const run = (command) => {
        const line = command.trim();
        if (!line) return;
        setError('');
        setHistory((h) => [line, ...h.filter((x) => x !== line)].slice(0, 50));
        setHistoryIndex(-1);
        stickToBottom.current = true;
        sendCommand(line).catch((err) => setError(err.message));
    };

    const onKeyDown = (e) => {
        if (e.key === 'ArrowUp' || e.key === 'ArrowDown') {
            e.preventDefault();
            const next = Math.max(-1, Math.min(history.length - 1, historyIndex + (e.key === 'ArrowUp' ? 1 : -1)));
            setHistoryIndex(next);
            setInput(next < 0 ? '' : history[next]);
        }
    };

    return (
        <section className="panel console-panel">
            <div className="panel-head">
                <h2>Konsole</h2>
                <div className="quick">
                    {kQuickCommands.map((c) => (
                        <button key={c} type="button" className="small" disabled={!running} onClick={() => run(c)}>
                            {c}
                        </button>
                    ))}
                </div>
            </div>
            <div className="console" ref={outputRef} onScroll={onScroll}>
                {log.length === 0 && <div className="dim">Noch keine Ausgabe.</div>}
                {log.map((line) => (
                    <div key={line.id} className={lineClass(line)}>
                        {line.text}
                    </div>
                ))}
            </div>
            <form
                className="console-input"
                onSubmit={(e) => {
                    e.preventDefault();
                    run(input);
                    setInput('');
                }}
            >
                <span className="prompt">&gt;</span>
                <input
                    value={input}
                    disabled={!running}
                    placeholder={running ? 'Befehl, z. B. status oder kick 3   (Pfeiltasten: frühere Befehle)' : 'Server läuft nicht'}
                    onChange={(e) => setInput(e.target.value)}
                    onKeyDown={onKeyDown}
                />
            </form>
            {error && <p className="error-text">{error}</p>}
        </section>
    );
}
