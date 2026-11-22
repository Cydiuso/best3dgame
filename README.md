# best3dgame

First-Person-Spiel durch eine Graslandschaft mit Wald und Teich – allein oder im Mehrspieler über einen
dedizierten Server. Bäume lassen sich mit der Axt fällen, das Holz landet in der Tasche, Ausrüstung wird in
der Charakteransicht angelegt.

Eigene Engine in C++20 mit **Vulkan 1.3** (Dynamic Rendering, Synchronization2); Sonnenschatten per
**Raytracing** (Ray Queries, falls die GPU es kann) oder **Shadow Maps**. Läuft unter **Windows** und **Linux** (X11 und Wayland).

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

Das Hauptmenü hat links die Punkte **Einzelspieler** (Welt wählen oder neu anlegen), **Mehrspieler** (Serveradresse
eingeben und **Verbinden** oder **Spiel hosten ...**), **Charakter** (Name und Rasse), **Optionen** (Kantenglättung, Schatten, Wasserspiegelung, Wolken, Lichtstrahlen, Lautstärke), **Modelle**
(Modellbetrachter: Figuren jeder Rasse mit Animationen und Ausrüstung, Baumarten, Lagerbanner, Waldwesen, Nexus; Maus
ziehen dreht) und
**Beenden**.

### Welten

**Einzelspieler** zeigt deine Welten (die zuletzt gespielte oben); jede ist ein eigener Spielstand mit gefällten
Bäumen, Tageszeit und deiner Figur (Position, Ausrüstung, Tasche). Gespeichert wird jede Minute und beim Verlassen.
**Neue Welt ...** legt eine an: Name, Seed (leer = zufällige Landschaft, gleicher Seed und gleiche Einstellungen =
gleiche Welt) und

| Einstellung | Stufen                                                   |
|-------------|----------------------------------------------------------|
| Berge       | Hügelland, Mittelgebirge, **Gebirge**, Hochgebirge       |
| Berge im Tal | **keine**, Hügel, einzelne Berge, viele Berge (Massive mit Nebengipfeln) |
| Seen        | **keine**, wenige, einige, viele (einer groß bis ~450 m, die übrigen gemischt; der Teich am Start bleibt immer) |
| Flüsse      | **keine**, Bäche, Bäche und Flüsse („Bäche, Flüsse“), dazu ein großer Strom („Mit Strom“) (vom Talrand in Seen, andere Flüsse oder quer durchs Tal) |
| Wald        | licht, **normal**, dicht, Urwald (kostet etwas Leistung) |
| Wetter      | **wechselhaft**, meist sonnig, meist trüb, stürmisch     |
| Tag / Nacht | 5 min bis 12 h in 5-min-Schritten (Schieberegler); **15** min Tag, **5** min Nacht |

Fett ist der Standard (so sah jede Welt vor diesen Einstellungen aus); „Neue Welt“ schlägt wenige Seen und Bäche
vor. Einstellungen gelten nur beim Anlegen. Im tiefen Wasser schwimmt man (halbes Tempo, mit Shift schneller auf
Kosten der Ausdauer, kein Springen); an flachen Ufern watet man hinaus, steile Böschungen sind wie an Land zu steil.
Dieselben Welten stehen unter **Mehrspieler → Spiel hosten ...** – eine Einzelspieler-Welt lässt sich also mit
Freunden weiterspielen, dein Spielstand darin bleibt derselbe.

### Verteidigung

Beim Anlegen einer Welt wählt **Spielmodus** zwischen dem freien Spiel und **Verteidigung** (Konzept:
[docs/KONZEPT.md](docs/KONZEPT.md)): Alle Spieler verteidigen gemeinsam einen **Nexus** (100 Leben) gegen Wellen von
**Waldwesen**. Dazu kommen

| Einstellung   | Stufen                                         |
|---------------|------------------------------------------------|
| Runden        | 5, **10**, 15, 20                              |
| Schwierigkeit | leicht, **normal**, schwer, sehr schwer        |
| Gebiet        | klein (150 m), **mittel** (250 m), groß (400 m), riesig (600 m) Radius um die Mitte – eine unsichtbare Grenze |
| Vorbereitung  | 2, **3**, 4, 5 min zwischen den Runden         |

Man beginnt ohne Ausrüstung. Mit **E** hebt man Äste (Holz) und lose Steine auf; daraus entstehen im Charakterfenster
(**C**, links „Herstellen“) die ersten Werkzeuge: **Steinaxt** (3 Holz, 2 Stein – fällt Bäume) und **Steinspitzhacke**
(3 Holz, 3 Stein – baut Felsen und rostrote **Erzadern** ab, mehrere Hiebe je Stelle), dazu Fackeln. Eisenwerkzeuge,
Rüstung und die Streitaxt gibt es an einer Werkbank (Eisenerz, teils Gold). Was abgebaut ist, wächst nach einigen
Minuten nach.

**G** schaltet den **Baumodus**: Teile rasten auf einem 2-m-Raster ein, eine Vorschau zeigt grün (geht) bzw. rot
(geht nicht – der Grund steht unten). **Tab** wählt das Teil, **R** dreht, Linksklick baut, Rechtsklick reißt ab (nicht
im Angriff, halbe Kosten zurück):

| Teil      | Kosten          | Haltbarkeit | Wirkung                                    |
|-----------|-----------------|-------------|--------------------------------------------|
| Holzboden | 2 Holz          | –           | Boden fürs Lager                           |
| Holzwand  | 4 Holz          | 150         | hält auf                                   |
| Steinwand | 6 Stein         | 400         | hält lange auf                             |
| Tür       | 4 Holz          | 120         | Spieler gehen hindurch, Gegner nicht       |
| Palisade  | 3 Holz          | 100         | angespitzte Pfähle auf einem Feld          |
| Werkbank  | 6 Holz, 3 Stein | 200         | Eisenwerkzeuge, Rüstung (höchstens vier)   |

Vor der ersten Runde ist Zeit ohne Limit. Jeder stellt mit **B** sein **Bett** auf (2 m vor sich; erneut drücken
versetzt es) – dort beginnt man jede Runde und wacht nach dem Tod auf. **N** (zweimal) versetzt den Nexus vor die
eigene Figur, das geht nur vor der ersten Runde und nur einmal. **V** stimmt „bereit“ (erst mit Bett) – sind alle
bereit, beginnt der Angriff (später auch nach Ablauf der Vorbereitung). Die Waldwesen kommen aus einem Dorf hinter der Grenze, greifen Spieler in ihrer Nähe an und
ziehen sonst zum Nexus – um Mauern herum, wenn es einen Weg gibt; ist der Nexus eingemauert, schlagen sie sich durch
die schwächste Stelle. Durch Wände trifft kein Hieb, weder von ihnen noch von Spielern. Eine Runde endet, wenn alle besiegt sind oder nach 10 Minuten (übrige verschwinden); danach
sind alle geheilt. Jede Runde bringt mehr Gegner mit mehr Leben und Schaden, und sie werden schneller (anfangs
gemächlich). Besiegte Waldwesen lassen Gold fallen. Wer fällt, steht nach 10 s am Bett wieder auf. Übersteht der
Nexus alle Runden, ist die Partie gewonnen; fällt er, ist sie verloren. Oben in der Mitte stehen Runde, Phase, Zeit,
Gegner bzw. Abstimmung und das Leben des Nexus. Im Einzelspiel läuft eine Verteidigungswelt über einen Server im Spiel
(wie „Spiel hosten“, nur für dich).

### Ton

Alle Klänge (Axt, fallende Bäume, Kampf, Schritte, Wind, Vögel, Teich, Menü) werden beim Start prozedural erzeugt –
es gibt keine Sounddateien. Wer eigene Aufnahmen möchte, legt WAV-Dateien (PCM oder Float, Mono oder Stereo) in
einen Ordner `sounds/` neben dem Programm; eine Datei ersetzt die gleichnamige Abwandlung, z. B. `axt_holz_1.wav`
bis `axt_holz_4.wav`, `schritt_1.wav` … `schritt_6.wav` oder `wind.wav` (`sturm.wav`, `laubrauschen.wav` für starken Wind und Laub). Die Namen stehen in `src/audio/SoundBank.cpp`.
Windows gibt den Ton über WASAPI aus, Linux über SDL3 (PipeWire/PulseAudio).

Die Bodentexturen liegen in `textures/terrain/` neben dem Programm (Fotoscans von [ambientCG](https://ambientcg.com),
CC0, Liste in `assets/terrain/QUELLEN.txt`). Eigene Bilder mit gleichem Namen (1024², Normalen im OpenGL-Format)
ersetzen sie; fehlt eine Datei, erzeugt das Spiel das Material selbst.

### Rassen

Unter **Charakter** im Hauptmenü wählst du die Rasse per Klick auf ihre Karte:

| Rasse  | Aussehen                                                     | Vorteil                                         |
|--------|--------------------------------------------------------------|-------------------------------------------------|
| Mensch | die bekannte Figur                                           | +1 Holz je gefälltem Baum                       |
| Elf    | schlank, etwas größer, lange Spitzohren, langes Haar         | 10 % schneller, springt höher                   |
| Orc    | breit, leicht gebeugt, grüne Haut, Hauer, Irokesenkamm       | kräftigere Hiebe: Bäume fallen nach ⅔ der Hiebe |
| Moosling | klein (~1,15 m), großer Kopf, Rindenhaut, Kapuze aus Moos mit Zweigen | Ausdauer kommt 1,5-mal so schnell zurück |

Die Rasse wird beim **ersten Betreten einer Welt** im Spielstand gespeichert (allein wie auf einem Server) und bleibt dort fest – wer in einer Welt schon einmal war, behält seine Rasse, auch wenn im Menü inzwischen
eine andere eingestellt ist. Spielstände von vor den Rassen sind Menschen.

### Fraktionen und Kampf

Unter **Charakter** wählst du neben der Rasse eine **Fraktion**: Hainbund (Lager im Norden), Eisenwacht
(Südosten) oder Glutklan (Südwesten). Jedes Lager hat ein Banner in der Fraktionsfarbe. Dort beginnst du und dort
wirst du nach dem Tod wiederbelebt (nach 5 s). Die Fraktion gilt bei jedem Betreten einer Welt neu.

- Spieler **anderer** Fraktionen kannst du angreifen (Linksklick, wenn das Fadenkreuz rot wird), Spieler der
  eigenen Fraktion nicht. Gegner haben rötliche Namen; unter jedem Namen steht das Leben.
- **Leben**: 100 + 10 je Punkt *Ausdauer* der Ausrüstung. Nach 8 s ohne Treffer heilt es langsam.
- **Schaden**: Waffe in der Hand (Faust 4, Holzfälleraxt 12, Streitaxt 18) × (1 + 6 % je Punkt *Stärke*),
  geteilt durch die Rüstung des Ziels (40 Rüstung halbiert den Schaden).
- **Angriffstempo**: +3 % je Punkt *Geschick*.
- **Ausdauer** (goldener Balken): Sprinten und Springen kosten sie, sonst lädt sie sich auf.
- **Schnellleiste**: die oberste Reihe der Tasche, Tasten **1–6** legen den Gegenstand an (die Streitaxt liegt
  am Anfang auf 1). Bäume fällt nur die Holzfälleraxt.

Leben und Treffer entscheidet allein der Server (im lokalen Spiel das Spiel selbst, mit denselben Regeln).
Nach der Wiederbelebung bist du 5 s unverwundbar.

Treffer sieht man: Blut spritzt in Schlagrichtung und bleibt eine Weile am Boden liegen, der Getroffene zuckt
zurück, über eigenen Treffern steigen Schadenszahlen auf (golden beim tödlichen), und wer getroffen wird, dem wackelt
kurz das Bild (unter **Optionen** abschaltbar).

### Kollision und gefällte Bäume

Figuren (Spieler und NPC) können nicht durcheinander hindurchlaufen. Ein gefällter Baum kippt um seinen Stumpf,
schlägt auf dem Gelände auf, federt kurz zurück und bleibt dann **60 s liegen** – als echtes Hindernis: über den
Stamm vor der Krone steigt man (dünne) oder springt man (dicke), oben auf ihm kann man laufen; durch das Astwerk
der Krone kommt man nicht hindurch, man muss außen herum. Wer im Weg steht, wenn der Baum aufschlägt, wird
beiseitegeschoben. Danach verschwindet der Stamm, der Stumpf bleibt, bis der Baum nachwächst.

### NPC-Gegner

Sobald jemand spielt, erscheint im Lager einer **gegnerischen Fraktion** ein computergesteuerter Krieger
(z. B. „Eisenwacht-Krieger“). Er läuft zum nächsten Gegner, schlägt in Reichweite zu und kehrt ohne Ziel in sein
Lager zurück. Er hat dieselbe Startausrüstung und dieselben Regeln wie ein Spieler, stirbt also auch und wird
in seinem Lager wiederbelebt. Lokal und online gibt es je einen; online verschwindet er, wenn niemand mehr da ist.

**Debug:** Vorerst steht der NPC anfangs still (lokal und auf jedem Server). In der Debug-Leiste (oder mit **F9**)
lässt er sich weiterlaufen lassen und wieder anhalten. Online gilt der Schalter für alle Spieler; oben links steht
„Debug: NPC angehalten“, solange er still steht.

### Die Welt

Ein bewaldetes Tal von gut 2 × 2 km mit dem Teich in der Mitte, ringsum Berge bis knapp 2 km hoch – Grate,
Schneefelder, Wälder an den unteren Hängen –, sichtbar bis zum Horizont (etwa 8 km). Alles entsteht aus dem Seed;
Spiel und Server rechnen dasselbe. Steile Hänge (über ~42°) kommt man nicht hinauf, an flacheren Stellen schon.
Über dem Tal ziehen Wolken; die Bewölkung wechselt etwa alle Viertelstunde zwischen klar und bedeckt (für alle
Spieler gleich), Wolken werfen Schatten. Haufenwolken hängen an den Bergen, hoch darüber ziehen Schleierwolken (eigenes Wetter: wechseln etwa alle 20 min,
manchmal ist der Himmel dort oben frei).

Wind: eine gemeinsame Windrichtung für Wolken, Bäume, Gras, Nebel und Laub. Die Stärke wechselt etwa alle 12 min
(meist eine Brise, selten Flaute oder Sturm), die Richtung dreht langsam und pendelt leicht. Die Wolken ziehen
je nach Stärke mit 3 m/s (Flaute) bis 25 m/s (Sturm) – ganz stehen sie nie. Böen ziehen als Flecken
über das Land: Gras und Bäume beugen sich nacheinander, fallendes Laub treibt mit, ab mittlerem Wind wirbeln Böen
Blätter vom Boden auf, starker Wind weht den Nebel fort; auf dem Teich laufen Wellen in Windrichtung (bei Flaute
spiegelglatt, im Sturm leicht kabbelig). Durch flaches Wasser sieht man den Grund, von den Wellen verzerrt; am Ufer
läuft das Wasser weich aus, der Boden knapp darüber ist nass und glänzt. Der Ton folgt dem Wind am Hörer (Rauschen, Heulen im
Sturm, Laubrauschen unter Laubbäumen). Alles aus Serverzeit und Seed, also bei allen Spielern gleich; die Stärke lässt
sich in der Debug-Leiste (F2) oder mit `--wind` festlegen (online stellt sie der Server für alle ein).

### Tag und Nacht

Die Sonne wandert: ein Durchlauf dauert 20 Minuten (15 min Tag von 6 bis 20 Uhr, 5 min Nacht). Morgens und
abends färben sich Himmel und Licht warm, nachts leuchten Sterne und der Mond – sein Licht wirft schwache, kühle
Schatten und hängt von der Phase ab, die mit jeder Nacht um ein Zehntel weiterrückt. Die Uhr führt der Server und
speichert sie mit der Welt (`sky.txt`); alle Spieler sehen denselben Himmel.

**Atmosphäre:** Morgens und nachts ziehen Nebelschwaden durch Senken und über den Teich, von Laubbäumen fallen
Blätter, tagsüber fliegen Vogelschwärme vorbei, über der Wiese gaukeln Schmetterlinge, am Teich tanzen Mücken,
nachts leuchten Glühwürmchen. Alles ergibt sich aus Ort und Serverzeit – andere Spieler sehen dasselbe, ohne dass
dafür etwas übertragen wird.

**Debug-Leiste (F2):** schmal am rechten Rand, das Spiel läuft sichtbar weiter. Darin Uhrzeit, Mondphase und
Bewölkung als Schieberegler, Wetter fest oder wechselnd, Zeit anhalten (alles online für alle Spieler), NPC anhalten
(F9), Kamera-Koordinaten (F3, kopiert sie samt Weltcode als Startbefehl) und
Schweben (F4: die Figur fliegt durch Gelände und Bäume, auch online sichtbar; ausgeschaltet fällt sie dort zu Boden) und Ambiente an/aus (mit der Zahl der Teilchen im Bild).
F2 oder Esc schließt sie wieder. Oben links steht der Weltcode (Seed und Einstellungen, z. B. `1337-200010-15-5`):
`best3dgame --welt CODE` spielt genau diese Welt nach, ohne Spielstand – damit lassen sich Fehler an einer Stelle
melden und nachstellen.

## Eigene Spielmodi ohne Programmieren

Im Editor (`best3dgame_editor`) entwickelt man ein **Projekt**: die Regeln einer Partie und die Dinge darin – ohne C++.
Oben links wechselt man zwischen den Bereichen:

- **Logik** – die Regeln als Graph aus **Knoten**, die man verbindet (wie Blueprints in Unreal). Eine Regel beginnt an
  einem *Ereignis* (rot: "Phase beginnt", "Gegner wurde besiegt", "Zeitgeber läuft ab" ...), der weiße Ablauf führt
  durch *Aktionen* ("Welle starten", "Gegenstand geben", "Phase wechseln"), farbige Leitungen liefern Werte
  (grün = Zahl, gold = Vorlage ...). Knoten links anklicken fügt sie ein; von Anschluss zu Anschluss ziehen verbindet,
  Rechtsklick trennt; feste Werte trägt man rechts ein. Dazu gehören **Variablen** (z. B. die Runde) und die
  **Phasen** der Partie. Fehler stehen sofort unten und rot am Knoten.
- **Vorlagen** – Assets mit **Eigenschaften**: ein Gegner mit so und so viel Leben, Schaden, Tempo, Reichweite. Eigene
  Eigenschaften (z. B. "Gold") kann die Logik lesen. Dazu das **Aussehen**: Größe, Breite, Geweih und drei Farben
  (Körper, Bewuchs, Augen) – die Vorschau daneben zeigt den Gegner sofort, wie er im Spiel geht und zuschlägt. Wer ein
  eigenes Modell hat, legt es als `.glb` (Blender: glTF Binary, 1 = 1 m, Fußpunkt im Ursprung) in den Ordner `modelle`
  des Projekts und wählt es unter "Modell"; es bewegt sich als Ganzes (noch ohne Skelett-Animation).
- **Szene** – Karten bauen (Gelände, Bäume, Objekte). Unter *Logik* (nichts angeklickt, rechts "Karte") wählt man eine
  Szene als **Karte des Projekts**: Die Partie spielt dann dort statt im Tal aus dem Seed – mit dem Gelände, den Bäumen,
  Sammelstellen und Bauteilen wie gesetzt. Der *Nexus* steht, wo man ihn hinstellt, Spieler starten an den
  *Spawnpunkten*, und die Gegner ziehen aus den gesetzten *Gegnerdörfern* los (Runde 1 aus dem ersten, dann reihum).
  Im Asset-Browser stehen unter **Vorlagen** die Gegner des Projekts: anklicken und in die Szene setzen. So ein Gegner
  ist eine **Wache** – er zieht nicht zum Nexus, sondern bleibt an seinem Platz, greift an, wer ihm zu nahe kommt
  (roter Kreis = "Aufmerksamkeit" der Vorlage), verfolgt bis 30 m um seinen Platz und geht dann zurück und erholt sich.
  Wachen zählen nicht zur Welle, bleiben über die Runden stehen und sind nach einer Niederlage erst in der nächsten
  Partie wieder da (oder früher über den Knoten "Wachen neu aufstellen"). Höchstens 30 je Karte.

**Jump-and-Run:** Ein Projekt kann statt der freien 3D-Ansicht die **Spielart Seitenansicht** wählen (*Logik*, nichts
angeklickt, rechts "Spielart") – laufen und springen in einer Ebene, die Kamera schaut von der Seite, wie in alten
2D-Spielen. Gesteuert wird mit A/D oder den Pfeiltasten, gesprungen mit Leertaste oder W: kurz tippen = kleiner Hüpfer,
halten = volle Höhe. Die Bewegung ist nachsichtig gebaut, wie man es von guten Plattformern kennt: kurz nach einer
Kante geht der Sprung noch ("Kojotenzeit"), kurz vor der Landung gedrückt zählt er auch, und wer eine Ecke nur
streift, rutscht vorbei. Lauftempo, Sprunghöhe, Sprungdauer und die übrigen Werte stellt man unter "Regeln der
Bewegung" ein. Das Level baut man in der *Szene* aus **Blöcken** (Reiter "Sprunglauf": Grasblock, Steinblock – 2 m
groß, sie rasten ein und stapeln sich), dazu Spawnpunkt, Gegner aus den Vorlagen (sie laufen Streife; von oben
draufspringen besiegt sie, sonst tun sie weh), die **Sprungfeder** zum Aufsammeln und der Nexus als Ziel. Was beim
Abstürzen, Aufsammeln oder im Ziel passiert, bestimmt die Logik (Ereignisse "Spieler ist abgestürzt", "Spieler sammelt
etwas auf", "Spieler erreicht den Nexus"). Das mitgelieferte Projekt **Sprunglauf** zeigt alles an einem fertigen Level:
unter *Neue Welt* im Modus Verteidigung das Projekt "Sprunglauf" wählen (oder `--verteidigung --projekt Sprunglauf`).
Zu Beginn wählt man seine **Figur** – Mensch (ausgewogen), Elf (springt am höchsten), Orc (am schnellsten, springt
flach), Moosling (wendig, sinkt langsam) oder den Sprößling (flink und leichtfüßig); **C** wechselt sie später.

**Speichern** legt das Projekt unter `projekte/NAME` im Benutzerordner ab, **Spielen (F5)** startet eine Testwelt damit.
Beim Anlegen einer Welt im Modus Verteidigung wählt man das **Projekt** (bzw. `--projekt NAME`); der mitgelieferte
Modus *Verteidigung* ist selbst so ein Projekt und dient als Beispiel – im Editor öffnen, ändern, speichern.

Die Regeln kosten im Spiel praktisch nichts: Der Graph wird beim Laden in ein kleines Programm übersetzt, das nur auf
dem Server läuft und nur, wenn ein Ereignis eintritt (eine Runde mit allem Drum und Dran: rund 100 Anweisungen, unter
0,2 ms insgesamt). Was ständig rechnen muss – Gegner, Wegfindung, Kampf –, bleibt fester Teil des Spiels und wird von
den Knoten nur angestoßen. Noch offen: eigenes HUD, weitere Arten von Vorlagen (Bauteile, Gegenstände).

Mitspieler brauchen die Dateien nicht: Wer sich verbindet, lädt Karte und Vorlagen vom Server (auch die größte Karte in
wenigen Sekunden). Nur der Rechner, auf dem der Server läuft, braucht den Projektordner (`projekte/NAME`) und die Szene
(`szenen/NAME`).

## Mit Freunden spielen

**Spiel hosten** startet einen Server direkt im Spiel, du spielst selbst mit. Vorher wählst du eine gespeicherte
Welt (dieselben wie unter Einzelspieler, siehe [Welten](#welten)) oder legst eine neue an. Das Pausemenü (Esc) zeigt die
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
- Jede Welt bleibt erhalten (gefällte Bäume, Spielstände der Freunde), ein Ordner pro Welt:
  `~/.local/share/best3dgame/worlds/NAME` bzw. `%LOCALAPPDATA%\best3dgame\worlds\NAME`.
  Löschen oder Umbenennen geht dort direkt im Dateimanager (nicht, während die Welt gehostet wird).
- Beendet der Host, wird gespeichert und alle anderen landen mit einer Meldung im Hauptmenü.
- Für Spiele ohne Host-Rechner, der dauerhaft läuft, gibt es den eigenen Server (unten).

| Taste            | Aktion                                       |
|------------------|----------------------------------------------|
| W A S D          | laufen                                       |
| Maus             | umsehen                                      |
| Shift            | sprinten (kostet Ausdauer)                   |
| Leertaste        | springen (kostet Ausdauer)                   |
| Linksklick       | angreifen bzw. Baum fällen (gehalten: immer wieder) |
| 1 – 6            | Schnellleiste: Gegenstand anlegen            |
| F2               | Debug-Leiste (Uhrzeit, Mond, Wolken, NPC)    |
| F3 / F4 / F9     | Debug: Koordinaten / Schweben / NPC anhalten |
| C                | Charakter: Ausrüstung und Tasche             |
| Tab              | Spielerliste (online)                        |
| Esc              | Pausemenü                                    |

Das Pausemenü öffnet unter **Optionen** dieselbe Seite wie das Hauptmenü: Kantenglättung (MSAA), Schatten
(Raytracing mit passender GPU, sonst Shadow Maps, oder aus),
Wasserspiegelung (hoch: mit Figuren; einfach: nur Umgebung, etwas schneller; aus: nur Himmel), Wolken (hoch:
schärfer und detailreicher; niedrig: schneller, vor allem bei großen Fenstern), Lichtstrahlen (einfach: Strahlen durch
Wolkenlücken und an Bäumen vorbei, wenn die Sonne im Bild steht; hoch: zusätzlich Lichtschächte im Wald aus jeder
Richtung, teurer – vor allem mit Raytracing-Schatten), Bildschirmwackeln und Lautstärke. Einstellungen, Name und
Spielerschlüssel liegen unter `~/.config/best3dgame/settings.txt` bzw. `%LOCALAPPDATA%\best3dgame\settings.txt`.

### Chat und KI

Im Mehrspielerspiel (auch beim Hosten) öffnet **Enter** den Chat; alle auf dem Server sehen die Zeilen. Mit
`/ki TEXT` spricht man die KI an, z. B. `/ki spawn zwei Gegner vor mir`, `/ki töte alle`, `/ki starte das Level neu`.
Die KI ist Claude Code auf dem Rechner des Hosts (keine Zusatzkosten): beim Hosten startet der Server es selbst, sobald
jemand `/ki` schreibt (Pausemenü: „KI im Chat“; dedizierter Server: `--ki`). Nötig sind ein angemeldetes Claude Code und
Node.js – Einzelheiten in [tools/mcp/README.md](tools/mcp/README.md). Solange sie an einem Wunsch arbeitet, zeigt der
Chat „KI überlegt ...“.

## Eigener Server

```sh
./build/linux-Release/best3dgame_server [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "Mein Server"]
```

- Eine neue Welt lässt sich mit `--mountains`, `--valley-mountains`, `--lakes`, `--rivers`, `--trees`, `--weather` (je
  Stufe 0–3 wie in der Tabelle unter
  [Welten](#welten)) und `--day`, `--night` (Minuten, 5–720 in 5er-Schritten) einstellen, z. B.
  `--mountains 3 --lakes 2 --rivers 3 --day 60` für Hochgebirge mit Seen, Strom und einstündigem Tag.

- Welten liegen unter `worlds/NAME` neben dem Server-Programm (oder ein Pfad bei `--world`).
  Eine Welt enthält Seed, gefällte Bäume und die Spielstände (Position, Ausrüstung, Tasche) als Textdateien.
- Konsolenbefehle: `status`, `save`, `kick <id|name>`, `quit`. Strg+C speichert und beendet ebenfalls.
- Port **8172/UDP** in der Firewall freigeben. Im Spiel z. B. `192.168.0.10:8172` eintragen.
- `--list-worlds` zeigt die vorhandenen Welten.

### Server im Browser steuern

`tools/server-ui` ist eine Web-Oberfläche (Node.js ≥ 20.19 + React) für den eigenen Server: Welt wählen oder neu
anlegen, Port, Spielerzahl und Name einstellen, starten und stoppen, Spieler online sehen und entfernen, Konsole
live mitlesen und Befehle eingeben.

```sh
cd tools/server-ui
npm install          # einmalig
npm run build        # Oberfläche bauen (nach Änderungen an src/)
npm start            # -> http://127.0.0.1:8190/
```

- Benutzt den zuletzt gebauten `best3dgame_server` unter `build/`; anderer Pfad mit `npm start -- --server PFAD`.
- Stoppen schickt dem Server `quit`, er speichert also wie gewohnt. Strg+C in der Oberfläche beendet auch ihn sauber.
- Standardmäßig nur auf diesem Rechner erreichbar. Von anderen Rechnern aus:
  `npm start -- --listen 0.0.0.0 --password GEHEIM` (Browser fragt nach dem Passwort, Benutzername beliebig).
  Das Passwort geht ohne HTTPS unverschlüsselt durchs Netz – nur im Heimnetz oder über ein VPN nutzen.
- `--autostart` startet den Server gleich mit den zuletzt benutzten Einstellungen (z. B. als Dienst).
- Entwickeln mit Hot Reload: `npm start` und zusätzlich `npm run dev` (-> http://localhost:8191/).

## Entwickler-Optionen

```text
--connect HOST[:PORT]   direkt verbinden          --name NAME          Spielername
--host                  direkt ein Spiel hosten   --world NAME|PFAD    Welt allein spielen, mit --host hosten
--seed N                Seed für neue Welt        --host-menu          mit der Weltauswahl (Hosten) starten
--race RASSE            mensch/elf/orc/moosling   --page SEITE          Hauptmenü-Seite (einzelspieler, neue-welt,
                                                  mehrspieler, charakter, optionen)
                                                  bzw. lokal mit Pausemenü (pause, pause-optionen) oder
                                                  Debug-Leiste (debug)
--faction NAME          hainbund|eisenwacht|glutklan  --attack      zum Gegner drehen, ständig angreifen
--run-npcs              NPC laufen lassen (steht sonst still)   --stop-npcs   NPC anhalten (falls online an)
--walk                  stur geradeaus laufen
--viewer [MODELL]       Modellbetrachter (mensch, elf, orc, moosling, sproessling, eiche, birke, fichte, kiefer, banner,
                        waldwesen, nexus)
--anim NAME             Animation dort: stehen, gehen, rennen, springen, hieb, treffer, sterben
--verteidigung          neue Welten (--world, --host) im Spielmodus Verteidigung
--ready                 Verteidigung: gleich "bereit" stimmen   --debug-defense N   1 Phase weiter, 2 alle besiegen, 3 neu
--gather                Verteidigung: alles in Reichweite aufheben   --craft N   Rezept N herstellen, sobald es geht
--build N               Verteidigung: Bauteil N (0 Boden, 1 Holzwand, 2 Steinwand, 3 Tür, 4 Palisade, 5 Werkbank)
                        vor die Figur setzen; --debug-defense 4 gibt je 50 Holz, Stein, Erz und Gold
--studio                dort nur das Modell vor Weiß (ohne Welt und Leisten); --zoom F näher/weiter
--frames N              N Frames rendern, beenden (Testmodus, Fehler auf stderr, Exit-Code 2 bei Validation-Fehlern)
--screenshot DATEI      letzten Frame als BMP     --menu               im Testmodus Menüs zeigen
--bot                   Figur läuft selbst        --chop               ständig Axthiebe
--character             Charakteransicht offen    --equip ID,ID,...    Gegenstände an-/ablegen
--aa 1|2|4              MSAA                      --shadows 0|1|2      Schatten aus/Raytracing/Shadow Maps
--reflections 0|1|2     Wasserspiegelung aus/einfach/hoch    --no-ambience   ohne Nebel, Laub, Vögel, Insekten
--time STUNDEN          Uhrzeit (z. B. 22.5)      --moon PHASE         Mondphase 0..1 (0.5 Vollmond)
--clouds B              Bewölkung 0..1 fest, -1 = Wetter wechselt
--cloud-quality 0|1|2   Wolken niedrig/mittel/hoch
--shafts 0|1|2          Lichtstrahlen aus/einfach/hoch
--cirrus M              Schleierwolken 0..1 fest, -1 = wechseln von selbst
--wind S                Windstärke 0..1 fest (0 still, 0.3 Brise, 1 Sturm), -1 = wechselt mit dem Wetter
                        (online: beim Server einstellen, wie mit der Debug-Leiste)
--novsync               Bildrate nicht begrenzen  --key HEX32          Spielerschlüssel
--pos X Z               Startposition             --view YAW PITCH     Blickrichtung
--sound                 Ton auch im Testmodus     --audio-out DATEI    Ton als WAV aufnehmen statt ausgeben
--testwelt              lokal: Bäume an festen Stellen (Tests)   --cam X Y Z YAW PITCH   freie Kamera (Tests)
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
src/platform/   Fenster, Eingabe und Tonausgabe: Window.cpp/AudioDevice.cpp (Win32/WASAPI), *Sdl.cpp (Linux/SDL3)
src/audio/      Mischpult (räumlicher Klang), prozedurale Klänge, WAV-Dateien
src/net/        UDP-Sockets, Protokoll, Client-Verbindung
src/world/      Welt aus dem Seed (Gelände, Berge, Bäume, Gras), Bäumefällen, Tageszeit } gemeinsam mit
src/rules/      Spielregeln: Bewegung, Kampf, Ausrüstung, Fraktionen, Rassen, NPC-KI    } dem Server
src/game/       Spiel: Hauptschleife, Menüs, Spieler, Vorhersage, Ton-Ereignisse
src/ui/         Oberflächen-Bausteine, Charakteransicht, Gegenstandssymbole
src/models/     prozedurale Modelle (Figuren, Bäume)
src/effects/    rein optische Effekte (Kampf, fallende Bäume)
src/renderer/   Vulkan-Renderer: vulkan/ (Grundlagen), passes/ (Gelände, Bäume, Gras, Himmel, Wolken, Figuren, HUD),
                lighting/ (Schatten per Raytracing oder Shadow Maps, Wasserspiegelung), overlay/ (2D-Text)
src/server/     dedizierter Server und Speichern der Welten
shaders/        GLSL-Shader (werden in das Programm einkompiliert)
```

Mehr Details zur Architektur und zu den Regeln für Änderungen stehen in [CLAUDE.md](CLAUDE.md).
