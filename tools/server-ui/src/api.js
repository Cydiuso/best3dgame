// Zugriff auf das Backend (server.mjs). Schreibende Anfragen immer als JSON – das Backend lehnt andere ab.

import { useEffect, useState } from 'react';

const kMaxLogLines = 2000; // wie im Backend

async function parse(res) {
    const data = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(data.error || `Fehler ${res.status}`);
    return data;
}

export async function getJson(path) {
    return parse(await fetch(path, { cache: 'no-store' }));
}

export async function postJson(path, body = {}) {
    return parse(
        await fetch(path, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(body),
        }),
    );
}

export const sendCommand = (line) => postJson('/api/command', { line });

// Live-Zustand und Konsole über Server-Sent Events. Nach einem Verbindungsabbruch verbindet sich der Browser
// selbst neu und bekommt mit "init" wieder den vollständigen Stand.
export function useServerEvents(onWorldsChanged) {
    const [state, setState] = useState(null);
    const [log, setLog] = useState([]);
    const [connected, setConnected] = useState(false);

    useEffect(() => {
        const events = new EventSource('/api/events');
        events.addEventListener('init', (e) => {
            const data = JSON.parse(e.data);
            setState(data.state);
            setLog(data.log);
            setConnected(true);
        });
        events.addEventListener('state', (e) => setState(JSON.parse(e.data)));
        events.addEventListener('log', (e) => {
            const line = JSON.parse(e.data);
            setLog((lines) => [...(lines.length >= kMaxLogLines ? lines.slice(1) : lines), line]);
        });
        events.addEventListener('worlds', () => onWorldsChanged?.());
        events.onerror = () => setConnected(false);
        return () => events.close();
    }, [onWorldsChanged]);

    return { state, log, connected };
}

// Aktuelle Zeit, jede Sekunde neu (für Laufzeiten)
export function useNow() {
    const [now, setNow] = useState(Date.now());
    useEffect(() => {
        const timer = setInterval(() => setNow(Date.now()), 1000);
        return () => clearInterval(timer);
    }, []);
    return now;
}

export function formatDuration(ms) {
    const s = Math.max(0, Math.floor(ms / 1000));
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const sec = s % 60;
    if (h > 0) return `${h} h ${String(m).padStart(2, '0')} min`;
    if (m > 0) return `${m} min ${String(sec).padStart(2, '0')} s`;
    return `${sec} s`;
}
