# best3dgame

First-Person-Spiel durch eine Graslandschaft mit Wald und Teich – allein oder im Mehrspieler über einen
dedizierten Server. Bäume lassen sich mit der Axt fällen, das Holz landet in der Tasche, Ausrüstung wird in
der Charakteransicht angelegt.

Eigene Engine in C++20 mit **Vulkan 1.3** (Dynamic Rendering, Synchronization2), optional mit
**Raytracing-Schatten** (Ray Queries). Läuft unter **Windows** und **Linux** (X11 und Wayland).

## Bauen

### Linux

Pakete (Arch/CachyOS):

```sh
sudo pacman -S --needed base-devel cmake ninja vulkan-headers vulkan-icd-loader shaderc sdl3 freetype2 fontconfig
# optional für Debug-Builds mit Validation:
sudo pacman -S --needed vulkan-validation-layers
```

Debian/Ubuntu: `build-essential cmake ninja-build libvulkan-dev glslc libsdl3-dev libfreetype-dev libfontconfig-dev`

```sh
./build.sh            # Release -> build/linux-Release/
./build.sh Debug      # Debug   -> build/linux-Debug/
```

### Windows

Voraussetzungen: Visual Studio 2022 (C++-Workload, enthält CMake und Ninja) und das
[Vulkan SDK](https://vulkan.lunarg.com/).

```bat
build.bat             :: Release -> build\Release\
build.bat Debug       :: Debug   -> build\Debug\
```

Die Shader werden beim Bauen mit `glslc` übersetzt und direkt in das Programm einkompiliert – es gibt keine
Dateien, die neben der ausführbaren Datei liegen müssen.

## Spielen

```sh
./build/linux-Release/best3dgame          # Windows: build\Release\best3dgame.exe
```

Im Hauptmenü **Lokal spielen**, **Spiel hosten** oder Serveradresse und Namen eingeben und **Verbinden**.

## Mit Freunden spielen

**Spiel hosten** startet einen Server direkt im Spiel, du spielst selbst mit. Das Pausemenü (Esc) zeigt die
Adressen, die deine Freunde unter „Server“ eintragen:

- **Internet (IPv6)**, z. B. `[2001:db8::1]:8172` – der einfachste Weg über das Internet, ohne NAT und
  Port-Weiterleitung. Dafür brauchen beide Seiten IPv6 (prüfen auf test-ipv6.com), und der Host muss eingehende
  Verbindungen erlauben: im Router (FritzBox: „Freigaben → IPv6“ für diesen Rechner, UDP 8172) und in der
  Firewall des Rechners (z. B. `sudo ufw allow 8172/udp`, Windows fragt beim ersten Hosten selbst).
- **Heimnetz (IPv4)**, z. B. `192.168.0.10:8172` – im selben Netz klappt das sofort. Über das Internet nur mit
  Port-Weiterleitung von **UDP 8172** im Router und der öffentlichen IPv4 (geht nicht bei DS-Lite/CGNAT).
- Ohne beides: ein VPN wie Tailscale, dann die Tailscale-Adresse des Hosts eintragen.
- Die Adresseingabe versteht `host`, `host:port`, `1.2.3.4:8172`, `2001:db8::1` und `[2001:db8::1]:8172`.
  Ohne Port gilt 8172.
- Die gehostete Welt bleibt erhalten (gefällte Bäume, Spielstände der Freunde):
  `~/.local/share/best3dgame/worlds/gehostet` bzw. `%LOCALAPPDATA%\best3dgame\worlds\gehostet`.
- Beendet der Host, wird gespeichert und alle anderen landen mit einer Meldung im Hauptmenü.
- Für Spiele ohne Host-Rechner, der dauerhaft läuft, gibt es den eigenen Server (unten).

| Taste            | Aktion                                       |
|------------------|----------------------------------------------|
| W A S D          | laufen                                       |
| Maus             | umsehen                                      |
| Shift            | sprinten                                     |
| Leertaste        | springen                                     |
| Linksklick       | Axthieb (gehalten: immer wieder)             |
| C                | Charakter: Ausrüstung und Tasche             |
| Tab              | Spielerliste (online)                        |
| Esc              | Pausemenü                                    |

Im Pausemenü lassen sich Kantenglättung (MSAA) und Raytracing-Schatten umschalten. Einstellungen, Name und
Spielerschlüssel liegen unter `~/.config/best3dgame/settings.txt` bzw. `%LOCALAPPDATA%\best3dgame\settings.txt`.

## Eigener Server

```sh
./build/linux-Release/best3dgame_server [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "Mein Server"]
```

- Welten liegen unter `worlds/NAME` neben dem Server-Programm (oder ein Pfad bei `--world`).
  Eine Welt enthält Seed, gefällte Bäume und die Spielstände (Position, Ausrüstung, Tasche) als Textdateien.
- Konsolenbefehle: `status`, `save`, `kick <id|name>`, `quit`. Strg+C speichert und beendet ebenfalls.
- Port **8172/UDP** in der Firewall freigeben. Im Spiel z. B. `192.168.0.10:8172` eintragen.
- `--list-worlds` zeigt die vorhandenen Welten.

## Entwickler-Optionen

```text
--connect HOST[:PORT]   direkt verbinden          --name NAME          Spielername
--host                  direkt ein Spiel hosten
--frames N              N Frames rendern, beenden (Testmodus, Fehler auf stderr, Exit-Code 2 bei Validation-Fehlern)
--screenshot DATEI      letzten Frame als BMP     --menu               im Testmodus Menüs zeigen
--bot                   Figur läuft selbst        --chop               ständig Axthiebe
--character             Charakteransicht offen    --equip ID,ID,...    Gegenstände anlegen
--aa 1|2|4              MSAA                      --shadows 0|1        Raytracing-Schatten
--novsync               Bildrate nicht begrenzen  --key HEX32          Spielerschlüssel
--pos X Z               Startposition             --view YAW PITCH     Blickrichtung
```

Beispiel für einen schnellen Netzwerktest:

```sh
./build/linux-Release/best3dgame_server --world /tmp/testwelt --port 27999 &
./build/linux-Release/best3dgame --connect 127.0.0.1:27999 --bot --frames 400
```

## Projektaufbau

```text
src/core/       Logging, Kommandozeile, Betriebssystem-Hilfen (System.h)
src/math/       Vektoren/Matrizen, Rauschen, Zufall
src/platform/   Fenster und Eingabe: Window.cpp (Win32), WindowSdl.cpp (Linux/SDL3), Keys.h
src/net/        UDP-Sockets, Protokoll, Client-Verbindung
src/game/       Spiellogik, Welt, Spieler, Bäume, Inventar, Oberfläche
src/renderer/   Vulkan-Renderer (Gelände, Bäume, Gras, Himmel, Figuren, HUD, Raytracing-Schatten)
src/server/     dedizierter Server und Speichern der Welten
shaders/        GLSL-Shader (werden in das Programm einkompiliert)
```

Mehr Details zur Architektur und zu den Regeln für Änderungen stehen in [CLAUDE.md](CLAUDE.md).
