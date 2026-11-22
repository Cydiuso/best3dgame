# KI im Spiel-Chat (MCP-Server)

Spieler schreiben im Chat (Enter) `/ki TEXT`, z. B. `/ki spawn zwei Gegner vor mir`, `/ki töte alle`,
`/ki starte das Level neu`. Alle auf dem Server sehen die Zeile. Die KI des **Hosts** – seine Claude-Code-Sitzung –
holt den Wunsch über diesen MCP-Server ab, führt ihn aus und antwortet im Chat. Solange sie arbeitet, zeigt der Chat
bei allen „KI überlegt ...“. Es entstehen keine zusätzlichen Kosten (kein API-Schlüssel, es arbeitet die Sitzung des
Hosts).

## Benutzen (Host)

**Am einfachsten aus dem Spiel:** beim Hosten ist „KI im Chat (Claude Code)“ im Pausemenü an (Einstellung bleibt
gespeichert); dedizierter Server: `--ki` bzw. Kästchen in der Weboberfläche, Konsole `ki an|aus`. Kommt ein `/ki`-Wunsch,
startet der Server selbst Claude Code ohne Fenster (`claude -p`, `src/server/KiRunner.cpp`) – nur mit diesem MCP-Server
als Werkzeug, ohne Dateien und Shell. Claude arbeitet die Wünsche ab, antwortet und beendet sich. Nötig: Claude Code
(angemeldet) und Node.js. Gefunden wird `claude` im PATH, unter `~/.local/bin`, `~/.claude/local` oder in der VS-Code-
Erweiterung; fest mit `B3D_CLAUDE=/pfad/zu/claude`, Modell mit `B3D_CLAUDE_MODEL=sonnet`. Die Ausgabe steht in
`ki.log` im Weltordner.

**Oder von Hand** in einer offenen Claude-Code-Sitzung (dann bleibt sie dauerhaft verbunden):

1. Spiel hosten (Mehrspieler → Spiel hosten, auch das Einzelspiel im Verteidigungsmodus) oder `best3dgame_server`
   auf diesem Rechner starten.
2. Im Projektordner `claude` starten. Die `.mcp.json` dort meldet den Server `best3dgame` an (beim ersten Mal
   bestätigen). Ohne Projektordner: `claude mcp add best3dgame -- node /pfad/zu/tools/mcp/server.mjs`.
3. `/spiel-ki` eingeben: Claude wartet dann in einer Schleife auf `/ki`-Nachrichten und arbeitet sie ab.
   Mit Esc unterbrechen.

Der MCP-Server sucht den Spielserver auf 127.0.0.1, Ports 8172–8191 (fest: Umgebungsvariable `B3D_PORT`).

## Werkzeuge

| Werkzeug | Wirkung |
|---|---|
| `warte_auf_ki_nachricht` | wartet auf `/ki`-Wünsche (mit Spieler, `spieler_id`, Position, Blickrichtung) |
| `chat_antworten` | Antwort in den Chat (`fertig: false` lässt „KI überlegt“ stehen) |
| `spielzustand` | Modus, Uhrzeit, Spieler; Verteidigung: Phase, Runde, Nexus, Gegner |
| `gegner_spawnen` | Verteidigung: Waldwesen vor einem Spieler (Anzahl, Abstand) |
| `alle_gegner_toeten` | alle Waldwesen bzw. den NPC besiegen |
| `level_neu_starten` | Verteidigung von vorn bzw. alle Spieler zurück ins Lager |
| `naechste_phase` | Verteidigung: Angriff starten bzw. beenden |
| `spieler_heilen`, `rohstoffe_geben` | für einen Spieler oder alle |
| `uhrzeit_setzen` | Uhrzeit der Welt (Stunden) |
| `server_befehle`, `server_befehl` | die ganze Server-API: Liste mit Beschreibungen bzw. einen Befehl ausführen |

## Technik

Server-API: Admin-Pakete über den UDP-Port des Spiels, `B3DKI <Nr> <Befehl> <Argumente>`, Antwort
`B3DKI <Nr> <JSON>` (Tabelle `Server::adminCommands` in `src/server/ServerChat.cpp`). Der Server nimmt sie nur von
diesem Rechner an (127.0.0.1 bzw. ::1). Abfragen: `player ID`, `players`, `monsters`, `guards` (Wachen der Karte, `guards reset` stellt sie neu auf), `defense`, `world`, `time` (ohne Zahl), `billets` (Holzscheite), `state`, `items`.
`help` listet alle Befehle mit Argumenten und Beschreibung – neue Befehle dort
eintragen, dann kann die KI (über `server_befehl`) und später ein Mod sie sofort benutzen.

Ausprobieren ohne Claude: `printf 'B3DKI 1 state' | nc -u -w1 127.0.0.1 8172`.
