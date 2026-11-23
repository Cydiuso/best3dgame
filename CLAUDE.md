# CLAUDE.md – Leitfaden für best3dgame

Eigene Engine in C++20 + Vulkan 1.3, Spiel und dedizierter Server, Windows und Linux.
Code, Kommentare, Logs und Oberfläche sind **auf Deutsch**. Für Nutzer siehe [README.md](README.md).

## Projektregeln (immer einhalten)

1. **Multiplayer in jedem Feature.** Alles, was den Spielzustand ändert, muss online funktionieren:
   der Server ist autoritativ, der Client sagt voraus und gleicht ab. Ein Feature ist erst fertig, wenn es
   lokal *und* mit `best3dgame_server` läuft (Protokoll, Server-Logik, Speichern im `WorldStore`).
   Reine Optik (Partikel, Animation) darf clientseitig bleiben, muss aber bei allen Spielern gleich aussehen.
2. **Windows und Linux müssen beide funktionieren.** Bevorzugt Standard-C++ und Funktionen, die es auf
   beiden Plattformen gibt (`std::filesystem`, `std::chrono`, `std::thread`, Vulkan ohne Plattform-Extensions).
   Plattformcode nur, wo es nicht anders geht – dann gekapselt (`core/System`, `platform/Window*`,
   `net/Socket`) und mit `#ifdef _WIN32` beide Zweige vollständig. Keine neuen Abhängigkeiten ohne Rückfrage;
   unter Linux gibt es bisher nur SDL3, FreeType, fontconfig; dazu stb_image (third_party/stb, eine Header-Datei,
   gemeinfrei) zum Lesen von Bilddateien und Jolt Physics (MIT, per CMake FetchContent v5.5.0 geladen, in b3d_common:
   Physik gefällter Stämme, world/LogPhysics).
3. **Verständlich für Menschen.** Klare Namen, kurze Funktionen, Kommentare erklären das *Warum* und Einheiten
   (m, s, Bogenmaß). Kein Trick-Code ohne Erklärung. Stil der vorhandenen Dateien übernehmen.
4. **Performance muss immer gut sein.** Ziel: deutlich unter 16 ms pro Frame auch auf Mittelklasse-GPUs,
   Server-Tick (60 Hz) ohne Spitzen, Pakete ≤ `kMaxPacketSize` (1400 B).
   **Warnen**, bevor etwas eingebaut wird, das spürbar Leistung kosten kann (z. B. pro Frame neu erzeugte
   Geometrie, viele Draw Calls, große Allokationen im Frame, Overdraw, O(n²) über Spieler/Bäume,
   mehr Netzwerkverkehr), und Alternativen nennen. Nach Änderungen am Renderer mit `--frames` messen.
5. **Stimmiges optisches Design.** Neue Inhalte müssen zum Rest passen: Farben, Licht, Nebel, Proportionen,
   UI-Farben aus `UiColor` (src/ui/Ui.h).
6. **Art Design:** stilisiert, comichaft, ein bisschen wie Diablo 3 – aber etwas ernster. Kräftige, aber nicht
   grelle Farben, klare Silhouetten, handgemalt wirkende Flächen statt Fotorealismus, leicht übertriebene
   Proportionen bei Ausrüstung, satte Schatten. Kein Kitsch, kein Neon. Die Farben dürfen kräftig, abwechslungsreich
   und phantasievoll sein (Palette etwa wie Valheim: goldene Lichter, blaugrüne Schatten, blauer Dunst in der Ferne,
   violette Abende, tiefblaue Nächte – über die Farbabstimmung je Tageszeit, ColorGrading).
7. **Die Oberfläche ist skalierbar.** Alle Maße der UI in Einheiten von `uiScale()` (stufenlos: Fensterhöhe / 720 mal
   Einstellung "Oberflächengröße" 50–130 %, nie größer als das Layout ins Fenster passt – 960 x 540 Einheiten). Neue
   Seiten bei 50 % und 130 % prüfen (`--ui "next Oberflächengröße; ..."`), nichts darf über Panels laufen; keine
   festen Pixelgrößen, keine Annahme ganzzahliger Maßstäbe.
8. **Server-API für alles.** Was der Server kann (Spielmechanik, Debug-Funktion, Einstellung) und was er weiß (Leben,
   Rohstoffe, Uhrzeit, Gegner, Partie ...), bekommt nach Möglichkeit einen Befehl bzw. eine Abfrage in der Server-API (Tabelle `Server::adminCommands` in src/server/ServerChat.cpp, mit Argumenten und
   Beschreibung). So kann ihn die KI im Chat (tools/mcp, Werkzeug `server_befehl`) und später ein Mod benutzen.

## Bauen und testen

```sh
./build.sh                 # Linux Release -> build/linux-Release/  (build.bat unter Windows)
./build.sh Debug           # mit Vulkan-Validation, falls installiert
build-android.bat          # Android-APK bauen, aufs Handy installieren und starten (./build-android.sh; android/README.md)
```

Automatische Tests gibt es nicht; geprüft wird mit dem Testmodus (läuft headless ohne Eingabe):

```sh
B=build/linux-Release
$B/best3dgame --frames 200 --screenshot /tmp/shot.bmp      # lokal; Exit 2 = Validation-Fehler
$B/best3dgame --frames 60 --menu --screenshot /tmp/menu.bmp
$B/best3dgame --frames 60 --menu --page charakter --screenshot /tmp/seite.bmp  # auch mehrspieler, optionen
                                                                    # (Reiter: optionen-anzeige, optionen-steuerung)
$B/best3dgame --frames 60 --menu --page pause-optionen --screenshot /tmp/p.bmp # lokal, Pausemenü (auch: pause,
                                                                                # debug = Debug-Leiste rechts)
# Tageszeit: --time STUNDEN (z. B. 22.5), --moon PHASE (0..1), --clouds B (0..1 fest, -1 = Wetter wechselt),
# --cirrus M (Schleierwolken 0..1 fest, -1 = wechseln), --wind S (Windstärke 0..1 fest, 1 = Sturm, -1 = Wetter); mit
# --connect stellt es der Server für alle ein
# Berge und Weitsicht: freie Kamera über dem Tal, z. B. Blick über Wald zu den Bergen bzw. am Bergfuß
$B/best3dgame --frames 120 --novsync --stop-npcs --time 13 --clouds 0.5 --cam 0 60 200 0 8 --screenshot /tmp/tal.bmp
$B/best3dgame --frames 120 --novsync --stop-npcs --time 14 --cam 700 40 -700 40 2 --screenshot /tmp/fuss.bmp
# Grafikstufen für einen Lauf: --aa 1|2|4, --shadows 0|1|2|3 (aus/Raytracing/Shadow Maps/Shadow Maps niedrig),
# --render-scale P (Renderauflösung 40..100 %, 0 = automatisch: Szene ~0,75 MPixel, wird hochgerechnet + geschärft),
# --reflections 0|1|2 (Wasserspiegelung aus/einfach/hoch), --cloud-quality 0|1|2 (Wolken niedrig/mittel/hoch),
# --shafts 0|1|2 (Lichtstrahlen aus/einfach/hoch; morgens --time 8 gegen die Sonne schauen)
# Nachbearbeitung: --bloom 0|1, --ssao 0|1 (Umgebungsverdeckung), --grading 0|1 (Farbabstimmung/LUT); einzeln ansehen
# mit --post-view 1 (nur Verdeckung) bzw. 2 (nur Bloom), auch Debug-Leiste "Bild". Bloom nachts an Testfackeln:
$B/best3dgame --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -5 --lights 16 --screenshot /tmp/b.bmp
# Farbtabellen bearbeiten: --grading-export ORDNER schreibt die eingebauten je Stimmung als Streifen (1024x32:
# grading.bmp = Tag, grading-goldstunde.bmp, grading-nacht.bmp); im Bildprogramm mit einem Spielbild zusammen abstimmen,
# als textures/<gleicher Name>.png|.bmp neben das Programm legen; das Log nennt beim Start, welche Tabellen gelten.
# Stimmungen über den Tag vergleichen: --time 6.8 (Morgen), 13, 19.3 (Abend, --view -80 3 gegen die Sonne), 22.5
$B/best3dgame_server --world /tmp/testwelt --port 27999 &  # Netzwerktest
$B/best3dgame --connect 127.0.0.1:27999 --bot --frames 400 # meldet Vorhersage-Korrekturen und Ping
# Kampf: zwei Fraktionen nebeneinander, einer greift an (Server meldet "... hat ... besiegt")
$B/best3dgame --connect 127.0.0.1:27999 --faction hainbund --pos 0 0 --frames 1500 &
$B/best3dgame --connect 127.0.0.1:27999 --faction eisenwacht --pos 1.2 0 --view -90 0 --attack --frames 1300
# Stammphysik: Baum 1916 am Hang fällen (fällt entlang der Höhenlinie, rollt ~11 m hinab, ab Frame ~800 still); die
# Ausgabe nennt je liegendem Stamm unteres Ende, Abstand zum Stumpf, Neigung, und jedes Scheit mit Lage und Höhe über
# dem Boden (8/9 = aus der Krone). Scheite vom Zerhacken: Baum 501 (--pos -11.76 -8.4 --view -90 5 --chop, Frame 700).
# Bäume fällen Bäume (Testwelt): --testwelt --pos 28.8 5 --view 90 5 --chop (Fichte fällt zwei Kiefern um, Ausgabe
# "Baum 8 trifft beim Fallen Baum ..."), --pos 28.8 16 (Birke bleibt an der Eiche hängen); am Hang (Baum 1916) stößt
# der rollende Stamm Baum 2057 um ("Physik: rollender Stamm ... fällt Baum ...").
# Lokal mit --screenshot läuft auch die
# Spielzeit in festen 1/60 s (reproduzierbar); online echte Zeit (--frames 5500 ohne --novsync o. ä.)
$B/best3dgame --pos 83.66 -1095.6 --view 60 0 --chop --stop-npcs --frames 700 --novsync --time 13 \
  --cam 96 137 -1074 -30 -14 --screenshot /tmp/stamm.bmp
# Kollision: Baum 501 fällen, zweiter Spieler läuft auf den Stamm zu (bleibt bei z ≈ -6,3 an der Krone hängen)
$B/best3dgame --connect 127.0.0.1:27999 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --frames 1500 &
sleep 6; $B/best3dgame --connect 127.0.0.1:27999 --pos -16 -1 --view 0 0 --walk --frames 700
# Verteidigung (docs/KONZEPT.md): --verteidigung legt neue Welten in diesem Modus an, --ready stimmt sofort "bereit"
# (Angriff beginnt), --debug-defense 1|2|3 (Phase weiter, alle Gegner besiegen, Partie neu); die Ausgabe am Ende nennt
# Phase, Runde, Nexus, Gold/Holz/Stein/Erz und jedes Waldwesen. --gather hebt alles in Reichweite auf, --craft N stellt
# Rezept N her (mit --key über mehrere Läufe sammeln), --build N setzt Bauteil N vor die Figur, --debug-defense 4 gibt
# Rohstoffe (auch Debug-Leiste F2). Bauen und dagegen laufen: --debug-defense 4 --build 1 --pos 10 -55 --view 0 -5 --walk
# Mehrere Befehle: --debug-defense 5,1,6 mauert den Nexus ein (5), startet den Angriff (1) und holt die Gegner auf 40 m
# heran (6) – die Ausgabe nennt zerstörte Bauteile und das Leben des Nexus (Wegfindung prüfen, ~90 s Echtzeit);
# --debug-defense 1,8 ruft zehn Gegner 40 m vor den Nexus (Verteilung und Kollision der Gruppe prüfen);
# 7 halbiert das eigene Leben (Heilung prüfen). Im Bett liegen: --rest legt sich ins eigene Bett, sobald es in Reichweite
# ist (mit --ready gleich danach); die Ausgabe nennt "Bett bei ..., liegt darin" und das Leben, z. B.
# --world H --verteidigung --ready --rest --debug-defense 7 --frames 480 (im Bett wieder voll, ohne --rest noch ~50) Kampf gegen die erste Welle (Dorf liegt bei Seed 1337 um (-292, -39)):
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --world V --verteidigung --ready --pos -245 -36 --view -90 0 --attack --frames 2500 --novsync
$B/best3dgame_server --world /tmp/vwelt --port 27999 --mode 1 &   # dedizierter Server im Verteidigungsmodus
# Chat und KI (tools/mcp): --chat TEXT schickt nach dem Verbinden eine Chatzeile, empfangene stehen als "Chat: ..." in
# der Ausgabe. Admin-Befehle direkt: printf 'B3DKI 1 state' | nc -u -w1 127.0.0.1 27999 (auch spawn/killall/say ...)
$B/best3dgame --connect 127.0.0.1:27999 --chat "/ki spawn zwei Gegner vor mir" --frames 900
# NPC: steht vorerst anfangs still (Debug-Schalter, F9); --run-npcs lässt ihn laufen, dann kommt er nach ~20 s aus dem
# gegnerischen Lager. Ausgabe am Ende nennt sein Leben (lokal genauso ohne --connect)
$B/best3dgame --frames 3000 --attack --run-npcs   # gegen den NPC kämpfen
# Testwelt mit bekannten Positionen (nur lokal): Bäume fest um den Teich (Tabelle placeTestTrees in Trees.cpp),
# Teich Mitte (4, -32), Radius ~13 m. --cam X Y Z YAW PITCH zeigt das Bild von einer freien Kamera (m, Grad;
# Boden dort bei y ~ -1,5) – z. B. Wasserspiegelung mit Eichenkrone im Vordergrund:
$B/best3dgame --testwelt --frames 30 --novsync --stop-npcs --cam 3 2.5 -7 10 -12 --screenshot /tmp/teich.bmp
# Modelle einzeln ansehen (Modellbetrachter, auch im Hauptmenü unter "Modelle"): Figur je Rasse mit Animation,
# Baumart (frei stehender echter Baum der Welt), Lagerbanner oder Bett (--viewer bett) – neue Modelle dort prüfen
$B/best3dgame --frames 40 --novsync --time 14 --viewer moosling --anim hieb --screenshot /tmp/modell.bmp
# nur das Modell vor Weiß (--studio), Blickwinkel --view GIER NEIGUNG (0 0 = von vorn), --zoom < 1 näher (Gesicht)
$B/best3dgame --frames 20 --novsync --time 13 --viewer sproessling --studio --view 15 -2 --zoom 0.22 --screenshot /tmp/g.bmp
# Wasser untersuchen: --water-view 1|2|3|4 zeigt auf dem Teich nur Fresnel (grau), Normalen (Farbe), nur die Spiegelung
# bzw. woher sie kommt (grün SSR bzw. planar, rot Probe/Himmel)
# (auch Debug-Leiste "Wasser"), z. B. --pos 4 -20.3 --view 0 -8 --water-view 1
# Boden ohne Gras ansehen (Bodentexturen): --no-grass, z. B. Waldboden und Wiese am Lager
$B/best3dgame --frames 60 --novsync --stop-npcs --time 15 --pos -16 37 --view 0 -25 --no-grass --screenshot /tmp/boden.bmp
# Atmosphäre: die Ausgabe am Ende zählt die Teilchen je Art ("Ambiente: Nebel ..., Laub ..."); --no-ambience schaltet
# sie ab (Leistung vergleichen). Nebel morgens/nachts (--time 6), Leuchtkäfer nachts (--time 23)
# Fackeln und Punktlichter: --equip 28 legt die Fackel an (auch online), --lights N stellt N Testfackeln im 7-m-Raster
# um den Startpunkt (Leistung messen: 0/16/64/256); Ausgabe nennt "Punktlichter: N"
$B/best3dgame --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -12 --equip 28 --screenshot /tmp/f.bmp
# Ton: Testläufe sind stumm; --audio-out nimmt die Mischung als WAV auf (prüfen ohne Lautsprecher),
# --sound gibt sie wirklich aus. Ausgabe nennt Länge und Spitzenpegel (< 1 = nichts übersteuert)
$B/best3dgame --frames 400 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --audio-out /tmp/ton.wav
# Welten (Einzelspieler und Hosten): Testläufe immer mit XDG_DATA_HOME in einen Testordner, sonst landen Testwelten bei
# den echten. Testläufe haben je Lauf einen neuen Spielerschlüssel – zum Weiterspielen --key 32HEX angeben.
# Seiten: --page einzelspieler | neue-welt; --world NAME spielt eine Welt allein (legt sie mit --seed an, falls neu)
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 400 --menu --ui "click Einzelspieler; click Neue Welt ...; click Name; \
  type Bergsee; next Berge; next Wasser; click Erstellen und spielen"
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 60 --world Bergsee --key 0123456789abcdef0123456789abcdef
# Gewässer: die Ausgabe beim Laden nennt jeden See und Fluss mit Lage ("See bei (454, -614), Radius 214 m ...") – damit
# --cam/--pos gezielt setzen. Beliebige Welt ohne Spielstand: --welt CODE (oben links im Spiel als "Welt SEED-BTSFWW-
# TAG-NACHT": Seed, Stufen Berge/Berge im Tal/Seen/Flüsse/Wald/Wetter, Minuten), z. B. --welt 1337-223310-15-5. Ohne --screenshot laufen Frames in
# Echtzeit (Wege mit --walk dann kürzer) – Bewegung immer mit --screenshot messen
# Gehostetes Spiel (Server im Spiel), Welt in einen Testordner statt ins Benutzerverzeichnis:
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --host --frames 1500 &
$B/best3dgame --connect 127.0.0.1 --bot --frames 500
```

Editor (Szenen in einen Testordner: XDG_DATA_HOME): --neu eigen|seed legt eine Szene an, --szene NAME öffnet,
--skript "setze ASSET X Z; setze gegner X Z VORLAGE; kategorie REITER; formen heben|senken|glaetten|ebnen X Z RADIUS S; eltern ID ELTERN; drehe ID GRAD;
groesse ID F; hoehe ID M; boden ID 0|1; waehle ID; gizmo verschieben|drehen|skalieren; leiste links|rechts|unten MASS; speichern;
spielen" bearbeitet (spielen = F5: startet das Spiel als eigenes Fenster, Ausgabe in editor/spiel.log – danach beenden;
ist die Szene die Karte des geladenen Projekts, als Partie mit dessen Spielart, sonst als Szene allein; beim Öffnen
einer Szene lädt der Editor das Projekt, dessen Karte sie ist) (je Schritt 3 Frames); die Ausgabe listet am Ende den Szenenbaum.
```sh
XDG_DATA_HOME=/tmp/ed $B/best3dgame_editor --neu eigen --frames 90 --novsync --cam 0 22 45 0 -20 \
  --skript "formen heben 0 -10 25 6; setze baum.eiche -8 -4; setze licht.fackel 2 16; speichern" --screenshot /tmp/e.bmp
XDG_DATA_HOME=/tmp/ed $B/best3dgame --szene Testkarte --frames 60 --novsync --cam 0 32 28 0 -32 --screenshot /tmp/s.bmp
```

Projekt (visuelle Logik und Vorlagen, src/logic): Editor mit `--bereich logik|vorlagen` und `--projekt NAME` (lädt es
bzw. beginnt eine Kopie des Beispiels unter diesem Namen). Skriptschritte: `bereich szene|logik|vorlagen`, `projekt NAME`,
`knoten ART X Y [VARIABLE]` (neue Knoten zählen ab der höchsten Nummer + 1, im Beispiel ab 79), `wert NR "ANSCHLUSS" WERT`,
`ablauf VON "AUSGANG" NACH`, `daten VON "AUSGANG" NACH "EINGANG"` (wie in modus.txt), `knoten-loeschen NR`,
`waehle-knoten NR`, `ansicht X Y STUFE`, `vorlage NAME` (anlegen bzw. wählen), `eigenschaft VORLAGE NAME WERT` (Farben
als `#RRGGBB`, `Modell DATEI.glb` bzw. `-`), `karte SZENE` (Karte des Projekts, `-` = Tal aus Seed), `projekt-speichern`. Die Ausgabe
nennt am Ende Knoten, Bytecode, Regeln, Fehler und alle Vorlagen. Ein Skript braucht 3 Frames je Schritt (--frames reichlich
wählen, sonst fehlt das Speichern). Projekte liegen in userDataDir()/best3dgame/projekte – Testprojekte danach löschen.
```sh
$B/best3dgame_editor --bereich logik --frames 60 --novsync --skript 'projekt Probe; vorlage Brocken; eigenschaft Brocken \
  Leben 200; wert 18 Vorlage Brocken; wert 36 Vorlage Brocken; wert 26 B 5; projekt-speichern' --screenshot /tmp/l.bmp
$B/best3dgame --world /tmp/w --verteidigung --projekt Probe --debug-defense 1 --frames 600 --novsync  # "5 Brocken ... Leben 200"
```
Der Server nennt beim Laden das Projekt und die Größe des Programms, bei Fehlern im Graphen jeden Fehler (dann gilt das
eingebaute Beispiel) und beim Beenden "Logik: N Ereignisse, M Anweisungen, x ms insgesamt". Admin-Befehle `logic`
(Projekt, Karte, Phasen, Variablen, Aufwand) und `variable NAME WERT`.

Aussehen der Gegner (Vorlage: Größe, Breite, Geweih, Farben, eigenes Modell): `--bereich vorlagen` zeigt rechts die
Vorschau der gewählten Vorlage (echter Renderer, Studio) – Bild mit `--screenshot`. Ein Testmodell schreibt
`python tools/testmodell.py ORDNER/best3dgame/projekte/NAME/modelle/golem.glb` (Golem aus Quadern, 8 KB). Im Spiel nennt
die Ausgabe am Ende jeden Gegner mit dem Namen seiner Vorlage; der Server "Inhalte für die Clients: N Vorlagen, M
Modelle"; ein Client ohne die Dateien lädt das Modell vom Server (Ordner cache/modelle).
```sh
$B/best3dgame_editor --bereich vorlagen --frames 160 --novsync --skript 'projekt Probe; vorlage Brocken; eigenschaft \
  Brocken Größe 1.6; eigenschaft Brocken "Farbe Körper" #2B2B30; eigenschaft Brocken Geweih 0; vorlage Golem; eigenschaft \
  Golem Modell golem.glb; wert 18 Vorlage Golem; wert 36 Vorlage Golem; projekt-speichern' --screenshot /tmp/v.bmp
$B/best3dgame --world /tmp/w --verteidigung --projekt Probe --debug-defense 1,6 --frames 470 --cam -5 4 -74 -49 -10 \
  --time 13 --screenshot /tmp/g.bmp   # 6 holt das Dorf auf 40 m heran: die Gegner laufen durchs Bild
```

Wachen (Gegner aus einer Vorlage auf die Karte gesetzt): `setze gegner X Z VORLAGE` (Projekt vorher mit `projekt NAME`
laden bzw. anlegen; `kategorie Vorlagen` zeigt die Karten der Vorlagen im Asset-Browser), Szene als Karte des Projekts.
Der Server nennt "N Wachen aus der Karte aufgestellt (M besiegt)", die Ausgabe des Spiels am Ende jede Wache mit Leben und
Platz ("0 Gegner uebrig": sie zählen nicht zur Welle). Kampf: neben die Wache stellen und `--attack`; besiegte stehen in
defense.txt (`guardsDefeated=`). Server-API: `guards` (Liste), `guards reset`, `monsters` nennt "wache".
```sh
$B/best3dgame_editor --neu eigen --frames 400 --novsync --cam 0 18 34 0 -24 --skript 'projekt Wacht; vorlage Brocken; \
  eigenschaft Brocken Leben 120; setze modell.nexus 0 0; setze spawn 4 4; setze dorf 90 0; setze gegner 14 -6 Brocken; \
  kategorie Vorlagen; waehle 4; speichern; bereich logik; karte Testkarte; projekt-speichern; bereich szene' --screenshot /tmp/w.bmp
$B/best3dgame --world /tmp/w --verteidigung --projekt Wacht --frames 5000 --novsync --pos 9 -5 --view 100 0 --attack \
  --screenshot /tmp/k.bmp   # "... hat ein Brocken besiegt"; ohne --attack und weiter weg bleibt die Wache stehen
```

Jump-and-Run (Spielart Seitenansicht, rules/SideScroller.h): das eingebaute Beispielprojekt "Sprunglauf" bringt sein
Level mit (Szene "Sprunglauf", erzeugt von `python tools/sprunglauf_level.py` nach assets/szenen/sprunglauf – danach
neu bauen, die Szene ist eingebettet). `--bot` läuft dort nach rechts und springt über Lücken, Stufen und Gegner (mit
Doppelsprung auch über die hohe Wand): schafft er das Ziel, ist das Level spielbar. Der Server rechnet in Echtzeit –
Bewegung online deshalb mit `--echtzeit` prüfen (echte Zeit je Frame auch mit --screenshot, ohne --novsync), sonst läuft
der Client dem Server davon und die Vorhersage wird korrigiert. Die Ausgabe nennt "Seitenansicht: Figur bei x ..., Höhe
..., Fähigkeiten, aufgesammelt", der Server "... ist auf ein Wurzelwicht gesprungen", "Chat: ... Ziel erreicht!".
Absturz prüfen: `B3DKI 1 teleport 0 -53 0` (in die Grube) setzt die Figur über die Regel zurück an den Start.
Figurenwahl (beim Betreten, C wechselt): Testläufe überspringen sie und nehmen `--figur mensch|elf|orc|moosling|sproessling`
(bzw. --race); mit `--ui` bleibt sie offen (`--ui "wait 4; key left"` zeigt den Sprößling gewählt, `key up` bestätigt).
Die Ausgabe nennt "Figur gewählt: ...", der Server "... spielt jetzt als ...".
Eigenes Level im Editor: Reiter "Sprunglauf" (Grasblock, Steinblock, Sprungfeder; `setze block.gras X Z` stapelt in
der Spalte, alles andere landet auf dem obersten Block), Projekt mit `spielart seite` und `regel NAME WERT`.
```sh
$B/best3dgame --world /tmp/j --verteidigung --projekt Sprunglauf --bot --echtzeit --frames 1700 --screenshot /tmp/j.bmp
$B/best3dgame_editor --projekt Sprunglauf --szene Sprunglauf --frames 200 --novsync --cam -60 12 34 0 -8 \
  --skript 'kategorie Sprunglauf' --screenshot /tmp/e.bmp
$B/best3dgame_editor --neu eigen --frames 300 --novsync --skript 'projekt MeinLauf; spielart seite; setze block.gras \
  -1 0; setze block.gras 1 0; setze block.gras 3 0; setze spawn -1 0; setze gegner 3 0 Waldwesen; setze modell.nexus \
  1 0; speichern; bereich logik; karte Testkarte; projekt-speichern'
```

Karte im Projekt (Szene als Welt der Partie): Szene bauen und speichern, im Projekt als Karte setzen, Welt mit dem Projekt
anlegen. Der Server nennt "Karte: Szene ... N Bäume, Spawnpunkte, Gegnerdörfer, Nexus", "Inhalte für die Clients: ... KB"
und "Bauteile aus der Karte"; der Client "Karte ... vom Server geladen (KB in s)" – er braucht die Dateien nicht (Probe:
Client mit anderem Datenordner). Unter Windows ersetzt `LOCALAPPDATA=ORDNER` das XDG_DATA_HOME der Beispiele (nur für
Spiel, Server und Editor setzen, nicht für die ganze Shell – sonst richten sich auch andere Programme dort ein).
```sh
XDG_DATA_HOME=/tmp/k $B/best3dgame_editor --neu eigen --frames 1000 --novsync --skript "formen heben 40 -40 25 6; \
  setze modell.nexus 0 0; setze spawn 6 6; setze dorf 90 0; setze dorf -90 20; setze baum.eiche -8 -4; setze sammeln.fels \
  10 4; setze bau.holzwand 5 0; speichern; bereich logik; projekt Arena; karte Testkarte; projekt-speichern"
XDG_DATA_HOME=/tmp/k $B/best3dgame --world /tmp/k/w --verteidigung --projekt Arena --debug-defense 1 --frames 900 --novsync
XDG_DATA_HOME=/tmp/k $B/best3dgame_server --world /tmp/k/w2 --port 8180 --mode 1 --projekt Arena &
XDG_DATA_HOME=/tmp/leer $B/best3dgame --connect 127.0.0.1:8180 --frames 700   # lädt Karte und Vorlagen vom Server
```

- Die Ausgabe nennt ms pro Frame (zweite Hälfte) und die GPU-Zeit (Zeitstempel) – vor/nach einer Änderung
  vergleichen. "GPU je Abschnitt" teilt sie auf (Schatten, Szene, Kopie, Wolken, ...; Zeitstempel nur zwischen
  Renderdurchgängen). --skip sky,trees,far,props,figures,grass,terrain,water,particles lässt Objektarten weg (Anteil
  messen; gilt auch in den Shadow Maps – Abschnitt "Schatten"); "Echte Baeume im letzten Bild" nennt Anzahl und Dreiecke (auch Gelände-Knoten, Grasbüschel, Kleinkram);
  --fullscreen misst im randlosen Vollbild statt im 1280x720-Fenster; bei --render-scale 40 gegen 100 zeigt sich, ob etwas an Pixeln oder an Geometrie hängt. --shading 0|1:
  Shaderdetail einfach/voll (Spezialisierungskonstante kSimpleShading; Gelände mit eigenem kompaktem Pfad
  simpleTerrain – große Shader mit Arrays je Material werden auf Handy-GPUs ~5x langsamer; Bäume ab 120 m als Bild). Auf einer integrierten GPU ohne gespeicherte Grafikstufen (also auch in jedem Testlauf) wählt das Spiel
  sparsame Stufen (Game::chooseIntegratedGpuPreset: Shadow Maps niedrig, Spiegelung einfach, Wolken niedrig, ohne
  MSAA, Renderauflösung automatisch) – für Vergleiche mit anderen Rechnern die Stufen ausdrücklich angeben. Testläufe zeigen ein 1280x720-Fenster; dort begrenzt oft die CPU, für den Renderer zählt die GPU-Zeit.
- Auf dem Handy messen: `adb shell am start -n org.best3dgame.spiel/.B3dActivity --es args "--frames 300 --novsync
  --stop-npcs --time 13 --pos -16 37 --view 0 -5 --render-scale 100"`, Ergebnis mit `adb logcat -d -s best3dgame`
  (Zeilen "GPU je Abschnitt", "Frames,"). Zwischen Läufen die App beenden und ~30 s warten (Drosselung).
- Testläufe übernehmen die gespeicherten Grafikstufen des Nutzers (settings.txt) – für Vergleiche Shaderdetail,
  Schatten und Renderauflösung immer ausdrücklich angeben (--shading, --shadows, --render-scale).
  Weitere Schalter zum Messen: --prepass 0|1 (Tiefen-Vorabdurchgang der Bäume), --vrs 0|1, --hdr32 0|1, --mobile 0|1.
- Optionslisten in Schleifen nicht als `$o` an das Spiel geben: das Bash-Werkzeug läuft unter zsh, dort wird nicht an
  Leerzeichen zerlegt ("--ssao 0" käme als ein unbekanntes Argument an) – solche Schleifen in `bash -c` schreiben.
- **Gezielt testen nur reproduzierbar:** Soll etwas Bestimmtes geprüft werden (z. B. ein Grafikfehler an einer
  Stelle), keine zufälligen oder geratenen Positionen im Zufallswald durchprobieren. Die nötige Szene in der Testwelt
  aufbauen (`--testwelt`, Tabelle `placeTestTrees` in src/world/Trees.cpp, bei Bedarf erweitern) und mit
  `--cam X Y Z YAW PITCH` gezielt hinschauen. Vorher/Nachher mit denselben Befehlen vergleichen.
  Kollision ansehen: `--collision` (Debug-Leiste "Kollision zeigen") zeichnet Stämme (Zylinder am Hauptstamm des Modells,
  treeTrunkShapes), liegende Stämme, Bauteile und Figuren leuchtend in die Szene.
  Im Spiel: **F2** Debug-Leiste rechts (Uhrzeit, Mond, Wolken, NPC, Kamera, Schweben – neue Debug-Werkzeuge dort
  einordnen), **F4** schweben/Noclip (WASD, Leertaste/Q hoch/runter, Shift schnell; die Figur selbst fliegt, auch online – kButtonFly in simulatePlayer; Test: `--fly`, mit `--walk` in Blickrichtung), **F3** zeigt die Kamera als
  `--welt CODE --cam ...`-Befehl, kopiert ihn und schreibt ihn in die Ausgabe – so kann ein Nutzer eine Stelle exakt weitergeben.
- Nachbilder und Unruhe bei Bewegung (zeitliche Effekte wie die Wolken): `--cam ... --cam-turn GRAD` dreht die freie
  Kamera gleichmäßig (Grad pro Sekunde); das Bild am Ende mit dem Standbild beim Endwinkel vergleichen.
- Screenshots (BMP) ansehen, um Optik zu prüfen (z. B. mit Python/PIL nach PNG wandeln). Läufe mit `--screenshot`
  rechnen mit festen 1/60 s je Frame: gleicher Befehl = pixelgleiches Bild (Wind, Gras, Uhr). Unruhe/Flackern messen:
  drei Bilder mit leicht versetzter `--time` (z. B. 17.000/17.002/17.004), Maß |c - 2b + a| je Pixel.
- Server mit SIGINT/SIGTERM beenden, nicht mit `pkill -f` (trifft sonst die eigene Shell).
- Menüs per Skript bedienen (`--ui`): Schritte mit `;` getrennt, je einer alle 6 Frames – `click`, `next`, `prev`
  (Pfeile einer Auswahlzeile) mit der Beschriftung wie angezeigt, `type TEXT`, `clear`, `key left|right|up|down|enter|
  esc|tab`, `wait N`. Am Ende stehen alle Widgets mit Wert im Log (`UI: Beschriftung = Wert`), Einstellungen werden
  in Testläufen nicht gespeichert:
  `$B/best3dgame --frames 80 --menu --page optionen --ui "prev Wolken; click Anzeige; click Max. FPS; type 90"`
- Echte Tastatur, Maus im Spiel (Steuerung) und Fensterverhalten lassen sich im Testmodus nicht prüfen – nach
  Änderungen daran den Nutzer bitten.

## Architektur

```text
src/core/      Log (logInfo/fatal mit std::format), CommandLine (UTF-8-Argumente), System (Zeit, Pfade, Benutzer)
src/math/      Math.h (Vec3, Mat4, ...), Noise.h, Random.h – deterministisch, auf Client und Server gleich
src/platform/  Window.h: eine Schnittstelle; Window.cpp = Win32 + Raw Input, WindowSdl.cpp = SDL3 (Linux)
               Input.h: Tastenzustand mit Windows-VK-Codes; Keys.h liefert VK_* auch unter Linux
               AudioDevice.h: Tonausgabe 48 kHz Stereo; AudioDevice.cpp = WASAPI, AudioDeviceSdl.cpp = SDL3
src/audio/     Mixer (Stimmen, räumlich: Entfernung/Richtung/Dumpfheit; Audio-Thread), SoundBank + SoundSynth
               (alle Klänge prozedural, sounds/*.wav neben dem Programm ersetzt sie), WavFile
src/net/       Socket (UDP, nicht blockierend), Protocol (Nachrichten + Serialisierung), NetClient, Content (Inhalte,
               die nicht aus dem Seed kommen: Vorlagen des Projekts, ihre Modelldateien und die Karte als ein Block –
               ContentPack; das
               Welcome nennt Größe und Prüfsumme, der NetClient lädt ihn in Stücken zu 1200 B, bevor er das Welcome
               weiterreicht: ContentRequest/Content, Fenster von 32 Stücken, Fehlendes nach 0,4 s erneut; größte
               Karte ±1200 m = 3,6 MB, lokal ~1,6 s)
--- gemeinsam (b3d_common, auch im Server) ---
src/world/     World/Terrain/Trees/Grass (aus Seed erzeugt), OcclusionMap, Forest (Bäumefällen in Hiebpunkten, liegenden Stamm mit kLogChops Hieben zerhacken -> Holzscheite (bis 10 je Baum: 0..7 vom Zerhacken, 8..9 aus der Krone; Bitmaske 16 Bit in ForestMsg::billets; Startpunkt Forest::billetStart überall gleich, dann Physik; aufheben mit E, Aktion PickBillet; geben das meiste Holz, Fällen nur 1),
               Fallphysik fallTilt bis zum ersten Aufschlag (Forest::impactSeconds); dort zerfällt die Krone (TreeEffects
               breakCrown: Laub und Rinde stieben auf; 1-2 Scheite, spawnCrownBillets) und world/LogPhysics übernimmt:
               der Stamm allein als Jolt-Körper, eine Kette verjüngter Kapseln entlang seiner krummen Mittellinie
               (World::trunkPath aus dem Baumskelett, logLocalPath) – prallt auf, rollt, stößt an Bäume (ebenso krumm),
               Stümpfe, Felsen, Bauteile; Scheite sind Quader. Bäume fällen Bäume: beim Fällen plant die Autorität
               (Forest::planFallHits) die Treffer der Fallkurve auf Nachbarstämme (bis kTrunkColliderHeight),
               Hiebpunkte aus ½Iω² (kJoulesPerChopPoint); reicht es, kippt der Nachbar mit (Domino, hitTree), sonst
               bleibt der Stamm dort hängen (Landewinkel = Fall::hang im Netz, die Physik übernimmt); rollende
               Stämme stoßen über einen Jolt-ContactListener ab kMinHitSpeed (½mv²). Umgebung je Baum: Höhenfeld 64 m aus Terrain::heightAt +
               Bäume/Stümpfe/Felsen/Bauteile darin, neu beim Hinausrollen. Rechnet nur die Autorität (Server-Tick, lokal
               Game in 60-Hz-Schritten), Lagen in Forest (LogPose: Mitte der Schnittfläche bzw. des Scheits + Drehung);
               Clients bekommen sie per LogsMsg (bewegte 20/s, alle 2/s; 17 B je Stamm, 18 B je Scheit) und gleiten hin;
               liegende Stämme -> MoveObstacles (logs(): dieselben Kapselstücke) für simulatePlayer),
               Heightmap (Tal ±1 km mit Bergen bis 8 km: Formel aus Grat- und erodiertem Rauschen, beim Laden in ein
               8-m-Gitter gerechnet; der Kern bis 250 m ist unverändert das alte Gelände mit Teich),
               Water (WaterSystem: Seen und Flüsse aus Seed + Einstellungen, graben sich ins Gelände – carve in
               Terrain::heightAt, Abfragen über 32-m-Raster; Terrain::waterLevelAt/shoreDistance gelten auch für den
               Teich; Flüsse mit fallendem Spiegel, Bett und Böschung; Lauf folgt einer groben Route (planRoute: Dijkstra auf 16-m-Raster, Meter teurer je höher über dem Ziel – um Berge und Heightmap-Massive herum statt als Schlucht hindurch; Ziele am Talrand im tiefsten Einschnitt); am Hang folgt der Lauf der Falllinie (nur wo es zum Ziel bergab geht, höchstens ~63° daneben), der Spiegel liegt knapp unter dem Gelände am Knoten, in Becken und Stufen (step-pool nach Peytavie 2019: Becken 2-4 Knoten, höchstens kMaxPoolCut in den Hang geschnitten, dazwischen Kaskaden mit Weißwasser); Quellen (RiverSource, aus dem Gelände gewählt: Fuß des Hangs = erster Knoten flacher als 18 %): Quelltopf (kleiner Lake mit source = true, kein Ziel anderer Flüsse, Wassernetz nur 1 m übers Ufer), Felsquelle (Topf im Hang, Felstor mit dunkler Öffnung), Bergsee (flache Stelle ≥ 15 m über dem Fuß; der Strom fließt aus einem Quellsee im Tal), Wasserfall (Waterfall: Wand am Hang, Topf davor; carveFall hält den Hang hinter der Wand und hebt davor eine Nische aus – nach allen anderen Gewässern; Vorhang Terrain::buildWaterfallMesh + waterfall.vert/.frag, Muster in Flugzeit-Koordinaten; Weißwasser im Topf radial über extra4); Felsen dazu in PropModels addSourceRocks, große Blöcke addBoulder (fein unterteilt, zerklüftet); Flussnetz nie über WaterSystem::levelAt (Biegungen an Stufen); erzeugt vom größten zum kleinsten; ein Lauf, der einem See nahe kommt (kLakeReach), mündet dort; ein Lauf, der einen
               vorhandenen Fluss erreicht, mündet dort spitz (Winkel nach Größenverhältnis) – Flüsse kreuzen sich nie, der
               Hauptfluss wird danach breiter (w² = w1² + w2²), das Mündungsziel zeichnet das Wasser (outranks); jedes Flussbett
               in Reichweite senkt das Gelände (Minimum), den Damm setzt nur der nächste;
               Flussbett mindestens kMinBedHalf breit (2,6 m > Gelände-Raster 2,5 m, sonst verschwinden Bäche fleckweise
               unter dem gezeichneten Gelände); Zuflüsse liegen, wo sich die Wasserbänder überdecken, genau auf dem Spiegel des Hauptflusses (davor 25 m Übergang) und bleiben in dessen
               Böschungsbereich unter der Böschung (sonst schwebt der Rand ihres Wasserbands); Wassernetz aller Gewässer + WaterSurface je
               Gewässer in Terrain::buildWaterMesh, Strömung in der Vertex-Normale -> water.frag Flow-Map; an Mündungen in Seen
               (wie UE-Water-Übergangsmaterialien) senkt sich der Spiegel schon in den Flussdaten auf 25 m auf Seehöhe
               (kMouthCalm), die Strömung läuft aus, gleiche Wellenphasen (River::originX/Z), planare Spiegelung weich
               überblendet; wo die Seefläche liegt, verwirft water.frag das Flussband (normal.y = 0 – Wasser schreibt
               keine Tiefe, zwei Flächen übereinander gäben Kanten); Flow-Map entlang des Flusses: zweiter
               Vertex-Strom nur fürs Wasser (MeshData::extra4, waterVertexInput, location 3: Strecke entlang, quer, Tempo
               – Mitte schnell, Ufer langsam –, Weißwasser); water.frag legt darin längs gestreckte Muster mit zwei Phasen
               an (riverGradient), Spiegelung nur aus der groben Schicht; normal.y 1..2 = Unruhe (Biegungen, Gefälle);
               Stromschnellen nach Gefälle als Weißwasser),
               WorldSettings (Welteinstellungen beim Anlegen: Berge, Berge im Tal (Heightmap-Massive), Seen, Flüsse,
               Wald, Wetterart je Stufe 0..3,
               Tages-/Nachtlänge in Minuten 5..720; Standard = bisherige Welt; in world.txt, im Welcome an die Clients; die Uhr trägt
               Wetterart und Längen im Snapshot mit),
               DayCycle (WorldClock: Tageszeit, Mondphase, feste Bewölkung/Windstärke; führt der Server; Wetter aus der
               Serverzeit), Wind (Stärke, Richtung, Böenmuster aus Serverzeit + Seed; Wolkenverschiebung führt der Server in der Uhr; windGust gleich
               in common.glsl – tree.vert/grass.vert, water.vert/water.frag (waterwaves.glsl), Ambience,
               GameAudio und Wolken nutzen denselben Wind)
               Spieler bleiben in ±1200 m (World::kPlayerLimit); Hänge über ~42° sind nicht begehbar (PlayerMovement);
               ab Brusttiefe schwimmt man (isSwimming, aus Lage + Welt – kein Netzfeld; onGround bleibt wahr)
src/logic/     Visuelle Logik und Projekte – was man im Editor ohne C++ entwickelt (gemeinsam, b3d_common). Project:
               Vorlagen (AssetTemplate: Assets mit Eigenschaften; Grundtyp "gegner" mit Leben, Schaden, Tempo, ... in
               baseTypes(), dazu eigene Eigenschaften, die nur die Logik liest; Aussehen als Eigenschaften mit
               PropertyDef::look: Größe (auch Körperradius und Höhe), Breite, Geweih, Farben (PropertyKind::Color,
               Datei "#RRGGBB") und Modell (PropertyKind::Model: Text, .glb im Ordner modelle des Projekts) ->
               MonsterStyle in MonsterDef, rules/Defense.h), ein Spielmodus (GameMode: Phasen mit
               Art = DefensePhase, Variablen, Regeln als Graph) und die Karte (Project::map = Name einer Szene,
               scene/Scene.h; leer = Tal aus Seed und Einstellungen der Welt). LogicNodes: Katalog der Knoten (Ereignisse, Ablauf,
               Variablen, Partie, Spieler, Gegner, Nexus, Rechnen, Vergleich, Orte) – große fertige Bausteine wie in
               Overwatch Workshop/Halo Forge, nicht "Code als Kästchen". LogicGraph: Knoten, Verbindungen, Variablen
               und das Dateiformat (Anschlüsse mit Namen). LogicProgram: Übersetzer und Ausführung – der Graph wird
               beim Laden in flachen Register-Bytecode übersetzt (wie Blueprints: Graph -> Anweisungen -> Bytecode;
               Konstanten gefaltet, Rechenknoten bei Bedarf vor der Aktion, Verzweigungen als Sprünge, Schleifen und
               Reihenfolgen als Aufrufe), LogicVm führt ihn je Ereignis aus (höchstens kLogicBudget Anweisungen).
               Leistung: Logik läuft nur bei einem Ereignis und nur auf dem Server (ServerLogic.cpp) – nie je Frame,
               nie im Client oder Renderer; was je Tick über viele Dinge läuft (KI, Wegfindung, Kampf), bleibt C++ und
               wird vom Graphen angestoßen (Knoten = LogicFn). Neue Knoten: Eintrag in LogicNodes.cpp, bei Bedarf
               LogicFn/LogicEvent + Umsetzung in ServerLogic.cpp; nichts anbieten, das je Frame laufen müsste.
               Dateien: userDataDir()/best3dgame/projekte/NAME/{projekt.txt, vorlagen.txt, modus.txt}; das Beispiel
               "Verteidigung" (assets/projekte/verteidigung = der frühere C++-Ablauf als Graph) ist eingebettet
               (cmake/EmbedText.cmake) und gilt, solange kein Projekt gleichen Namens im Ordner des Nutzers liegt;
               ebenso das zweite Beispiel "Sprunglauf" (assets/projekte/sprunglauf: Jump-and-Run in Seitenansicht,
               Project::play = Spielart, rules/SideScroller.h; geht als ContentPack::rules an die Clients).
               Welt -> Projekt: world.txt "project" (WorldStore::project, --projekt, "Neue Welt" – bringt das Projekt
               eine Karte mit, zeigt die Seite statt der Landschaft nur Wetter und Zeit). Clients brauchen die Dateien
               nicht: Vorlagen und Karte lädt jeder beim Verbinden vom Server (net/Content, Game::monsterDefs_); die
               Regeln bleiben auf dem Server. Offen: HUD aus dem Projekt, Grundtypen für
               Bauteile/Sammelstellen/Gegenstände, eigene Graphen je Vorlage, Skelett-Animation für eigene Modelle
               (bisher starr), eigenes Verhalten je Vorlage (bisher: Welle zieht zum Nexus, gesetzte Gegner sind
               Wachen), Szene im Projektordner (bisher nur der Name: der Server braucht projekte/NAME und szenen/KARTE).
src/rules/     SideScroller (Spielart "Seitenansicht": Jump-and-Run wie in 2D-Spielen. PlayRules/SideRules = Regeln der
               Bewegung, je Projekt einstellbar – projekt.txt "spielart seite", "regel NAME WERT", Tabelle sideFields();
               simulatePlayer rechnet damit, sobald MoveObstacles::side gesetzt ist (PlayerMovement.cpp sideStep): nur
               in der Ebene z = laneZ, Tasten links/rechts/springen; festes Beschleunigen und Bremsen, Sprung aus Höhe
               und Dauer, variable Höhe (Loslassen kappt), halbe Schwerkraft am Scheitel, stärkere im Fallen,
               Kojotenzeit, Sprungpuffer, Ecken-Korrektur und Hinaufheben an Kanten; Kästen (BoxCollider = Blöcke der
               Karte) trägt man von oben, andere Figuren schieben nicht. Zähler und Merker dafür stehen in PlayerState
               (airTicks, jumpBuffer, sideFlags, powers – gehen mit dem Snapshot, sonst wiche die Vorhersage ab).
               Server (ServerDefense.cpp updateSideGame/updateSideMonster): Gegner laufen Streife (kehren an Kanten und
               Wänden um), von oben besiegt man sie und federt ab, sonst treffen sie bei Berührung; Aufsammelbares
               (Scene::pickups, DefenseState::pickupsTaken, kommt nach kPickupSeconds wieder); der Nexus ist das Ziel.
               Was daraus folgt, regelt der Graph: Ereignisse "Spieler ist abgestürzt" (unter SideRules::abyss),
               "Spieler erreicht den Nexus", "Spieler sammelt etwas auf"; Knoten "Spieler an den Start setzen",
               "Fähigkeit geben/nehmen" (kPowerDoubleJump), "Spieler Schaden zufügen". Client: Game::sideView() –
               Tasten A/D bzw. Pfeile und Leertaste/W (Player::setSide), Kamera von der Seite mit Vorausblick und
               ruhiger Höhe (Game::sideCamera), eigene Figur im Bild, HUD nur Leben/Fähigkeit/Ziel (drawSideHud).
               Figuren: sideCharacter (Faktoren auf Tempo, Sprunghöhe, Fallschwere, Steuerung), 0..3 wie die Rassen,
               4 = Sprößling (models/SproutModel: Cel-Shading in FrameData::toonObjects, je Frame neu gebaut in der
               Haltung aus PlayerAnimation – sproutPoseFrom, Gelenke an Schulter/Ellbogen/Hüfte/Knie). Gewählt in
               Game::updateCharacterChoice (Figurenwahl am Start, C), Aktion ChooseFigure -> PlayerState::figure (geht
               mit dem Snapshot; Player::setFigure sagt sie bis zur Bestätigung voraus); die Rasse bleibt unberührt),
               Defense (Bausteine des Spielmodus Verteidigung, docs/KONZEPT.md – der Ablauf selbst (Phasen, Runden, Wellen,
               Belohnung, Sieg/Niederlage) steht als Graph im Projekt, src/logic; Arten der Phasen
               Setup/Prepare/Attack/Won/Lost, Nexus, Gegnerdorf hinter der Grenze, Spielergebiet – clampToArea in simulatePlayer,
               Gegner mit MoveObstacles::roamFree/speedFactor, Hieb mit Ausholen: Treffer erst nach kMonsterStrikeAt in der beim Ausholen festen Richtung (ausweichen); Zustand DefenseState -> DefenseMsg (mit Betten BedView),
               Gegner MonsterView -> MonstersMsg; Wachen = Gegner, die die Karte an einen Platz stellt
               (Server::placeGuards aus Scene::enemies, Monster::guard): bewachen ihn statt zum Nexus zu ziehen
               (Aufmerksamkeit der Vorlage, Verfolgung bis kGuardLeash um den Platz, wer sie schlägt doppelt so weit;
               zurück am Platz ruhen sie – restGuard: nichts zu simulieren, Erholung), zählen nicht zur Welle
               (waveMonsters), höchstens kMaxGuards; besiegte in defense.txt (guardsDefeated), neue Partie bzw. Knoten
               "Wachen neu aufstellen" stellt alle wieder hin; ruhen alle, geht die MonstersMsg nur 2-mal je s raus;
               bedSpotProblem/nexusSpotProblem prüfen Plätze auf Client und Server
               gleich; Betten je Spielerschlüssel in defense.txt; Bett als Hindernis: appendBedColliders -> gedrehte
               Kästen MoveObstacles::furniture, nur für Spieler, oben begehbar; im Bett liegen: Aktion LieDown (E),
               PlayerState::lying – simulatePlayer hält still, Laufen/Springen = standUpFromBed, ein Treffer weckt
               (Server wakeUp), Heilung kRestRegenPerSecond sofort; Bettrichtung überall bedYawStep wie im Netz),
               Resources (Sammelstellen aus Seed + Gelände: Äste,
               Steine mit der Hand, Felsen und Erzadern mit der Spitzhacke; ResourceField wie Forest, ResourcesMsg,
               resources.txt; Client zeichnet nur nahe Stellen jedes Frame, appendResourceNode), Crafting (Rezepte,
               Hand oder Werkbank; Aktion Craft = Index, neue Rezepte hinten anhängen), Building (Bausystem: Teile auf
               2-m-Raster, Feld oder Kante; placementProblem auf Client und Server gleich; Wände/Türen/Palisaden/
               Werkbank als BoxCollider in MoveObstacles::boxes – Türen lassen nur Spieler durch (throughDoors);
               BuildingsMsg in Teilen, buildings.txt; Modelle models/BuildingModels, ein festes Mesh wie der
               Kleinkram, neu bei jeder Änderung; im Kampf ändert sich nur die Haltbarkeit – der Client lädt dann nur bei
               sichtbarer Abnutzung neu; attackBlocked: kein Hieb durch Bauteile), Pathing (FlowField: Dijkstra vom
               Nexus auf dem 2-m-Raster, Bauteile kosten nach Haltbarkeit statt zu sperren – außen herum oder durch die
               schwächste Stelle; Server: steerNpc folgt dem Feld, Bauteil im nächsten Schritt bzw. nach 4 s ohne
               Fortschritt zum Ziel wird angegriffen),
               PlayerMovement (deterministische Bewegung inkl. Ausdauer), Combat (Leben, Schaden, Angriffstempo –
               entscheidet der Server), Equipment (Gegenstände), Faction (Fraktionen, Lager),
               Race (Mensch/Elf/Orc/Moosling: Werte und Augenhöhe in RaceDef, Aussehen in PlayerModel.cpp,
               im Spielstand gespeichert; höchstens 4, im Netz 2 Bits),
               NpcAi (Gegner-KI; Server: NPC belegt einen Spielerplatz, lokal: Game::tickLocalWorld)
--- nur Spiel ---
src/game/      Game (Hauptschleife, Bildschirme), GameUi.cpp (Menüs, HUD, Debug-Leiste), Player, PlayerInventory (Vorhersage),
               TouchControls (Handy: Stick links, Wischen rechts, Knöpfe -> als Tasten/Maus in Input eingespeist;
               Finger kommen über WindowSdl, android/README.md),
               SkyLight (Uhr -> Environment: Sonne/Mond, Licht- und Himmelsfarben, Wolken, Bodennebel; Dunst und
               Bodennebel rechnet fogAmount in common.glsl, Dunstfarbe zur Sonne hin wärmer: fogColorToward),
               GrassField (Gras in 8-m-Stücken um die Kamera nachladen – das Tal ist zu groß für alles auf einmal;
               Büschelarten kurz/mittel/hohe Horste/Blumen nach Rauschmasken in world/Grass.cpp, GrassKind; dünnt
               von 15 bis 75 m büschelweise aus (fester Rang, GrassData.h grassKeep), der Boden wird im selben Maß zur
               Grasnarbe (terrain.frag); Dichte nach
               grassMask – dieselbe Maske bekommt das Gelände je Gitterpunkt: Waldboden/Erde genau dort, wo Gras fehlt),
               RemotePlayers (Interpolation), DefenseView (Verteidigung: Partie und Waldwesen vom Server, interpoliert,
               Animation; HUD drawDefenseHud, V stimmt bereit), Rohstoffbeutel (Inventory::materials ohne Obergrenze, nicht in der Tasche – addItem/countItem/removeItems leiten Holz, Stein, Erz, Gold dorthin; unten rechts drawMaterials), Aktionsleiste der Verteidigung (drawActionBar, Symbole drawActionIcon), Minimap (GameUi drawMinimap: Norden oben, Option "Minimap dreht sich mit"; Spieler, Waldwesen, Nexus, Bett, Dorf, Gebietsgrenze aus Overlay-Rechtecken), GameAudio (Ereignisse -> Klänge; nur aus Daten, die jeder Client kennt; Schritte nach Untergrund: world/GroundSurface surfaceAt – Gras, Laub, Erde, Geröll, Fels, Schnee, Schlamm, Wasser, Holz; Atmosphäre nach Tageszeit: Vögel am Tag, nachts Grillen-Schleife, Eule, Frösche am Wasser),
               ModelViewer (Hauptmenü "Modelle", --viewer: Figuren/Bäume/Banner einzeln mit dem echten Renderer)
src/ui/        Ui (Immediate-Mode-Widgets, UiColor; focus(-1) = nichts gewählt, typing()), CharacterScreen, ItemIcons
src/scene/     Scene (gemeinsam, b3d_common): Szene/Map wie in Unreal/Unity – Gelände als eigene Karte (HeightGrid,
               world/HeightGrid.h, 2,5-m-Raster wie das feine Gelände-Gitter; Terrain/World haben dafür eigene
               Konstruktoren: ohne Berge ringsum, Teich, Gewässer und Seed-Wald) oder Seed-Modus (Tal wie bisher), dazu
               gesetzte Objekte im Szenenbaum (Eltern, Lage x/z + Drehung relativ, Höhe über dem Boden). Asset-Katalog
               assetCatalog(): Bäume je Art, Modelle (Bett, Lagerbanner, Nexus), Fackel, Spawnpunkt, Gegnerdorf,
               Gegner (AssetKind::Enemy: nennt eine Vorlage des Projekts beim Namen, SceneEntity::templateName, Zeile
               "vorlage ID NAME" – Werte und Aussehen kommen aus dem Projekt; Editor und Szene allein zeigen ihn als
               stehende Figur, game/SceneObjects appendSceneEnemies, in der Partie ist er eine Wache des Servers),
               Gruppe, Sammelstellen (rules/Resources), Bauteile (rules/Building, rasten im 2-m-Raster ein), Blöcke
               (AssetKind::Block: Würfel 2 m im Raster, sceneBlock/Scene::blocks -> BoxCollider bei Server und Client;
               Level der Seitenansicht), Aufsammelbares (AssetKind::Pickup, Scene::pickups). Eingebaute Beispielszene
               "Sprunglauf" (assets/szenen, eingebettet; loadSceneNamed/listScenes kennen sie, solange keine gleichen
               Namens im Ordner liegt); "gelaende eigen KANTE eben H" = ebene Karte ohne hoehen.bin. Datei:
               userDataDir()/szenen/NAME/szene.txt (+ hoehen.bin). Spiel: best3dgame --szene NAME (lokal, Game::loadScene;
               Bäume in der World, übrige Objekte aus game/SceneObjects – gemeinsam mit dem Editor: Unbewegtes fest
               hochgeladen, Nexus/Fackeln/Modelle je Frame; Start am ersten Spawnpunkt). Editor "Spielen (F5)" speichert und
               startet das Spiel so (Ausgabe in editor/spiel.log).
               Karte einer Partie (Verteidigung): nennt das Projekt der Welt eine Szene (Project::map), baut der Server
               daraus die Welt (Server::scene_, Scene::makeWorld: eigene Karte bzw. Tal aus dem Seed der Szene +
               gesetzte Bäume; Einstellungen der Partie aus world.txt, Gebiet höchstens so groß wie die Karte) und
               liest, was sie der Partie vorgibt: Nexus, Spawnpunkte, Gegnerdörfer (World::places = MapPlaces –
               defaultNexus/villageFor in rules/Defense, Runde 1 das erste Dorf, dann reihum; nexusSpawn), Wachen
               (Scene::enemies -> Server::placeGuards),
               Sammelstellen (Scene::resources -> generateResources(world, placed); eigene Karte: nur diese) und
               Bauteile zu Beginn (Scene::pieces, nur in einer neuen Welt; danach buildings.txt). Neue Welt: Uhrzeit
               der Szene. Die Clients laden die Szene beim Verbinden vom Server (net/Content) und bauen mit demselben
               Code dieselbe Welt – Reihenfolge der Bäume und Sammelstellen (Nummern im Netz) daher nur in Scene
               festlegen. Im Bild lässt der Client dann aus, was Zustand der Partie ist (appendSceneStatic/Dynamic
               mit match: Nexus, Sammelstellen, Bauteile, Dorf und gesetzte Gegner kommen vom Server); Unbewegtes der Szene und Bauteile
               teilen sich ein Mesh (Game::uploadBuildingMesh). Fehlt die Szene: Meldung, es gilt das Tal aus dem Seed
src/editor/    Editor (Programm best3dgame_editor): Bereiche oben links – "Szene" (wie folgt), "Logik" und "Vorlagen"
               (EditorLogic.cpp: Arbeitsfläche mit Knoten aus dem Katalog, Anschlüsse per Ziehen verbinden – Farbe =
               Art, Rechtsklick trennt –, feste Werte im Inspektor rechts, Variablen und Phasen des Spielmodus,
               Fehler der Übersetzung unten und rot am Knoten; Vorlagen mit Eigenschaften – links die Werte, daneben
               "Aussehen" (Farbfelder mit Vorschlägen, Modell aus dem Ordner modelle) und die Vorschau: der echte
               Renderer zeichnet das Modell im Studio in einen Ausschnitt (setSceneRect, previewMesh_/previewModels_),
               es geht und schlägt zu; die Erklärung einer Eigenschaft erscheint unter der Maus; Speichern ins Projekt,
               "Spielen (F5)" startet eine neue Testwelt mit dem Projekt). Szene: Werkzeugleiste, Szenenbaum, Inspektor, Asset-Browser (Reiter
               "Vorlagen": je Gegner-Vorlage des Projekts eine Karte mit Sinnbild in ihren Farben, drawTemplateIcon –
               gesetzt wird ein Gegner dieser Vorlage, im Bild mit ihrem Aussehen; gewählt zeigt er rot seine
               Aufmerksamkeit und außen kGuardLeash, im Inspektor wechselt man die Vorlage; Leisten an der
               Kante ziehbar, Maße in userDataDir()/editor/leisten.txt – dort beim Beenden auch "maximiert" und "monitor", der
               nächste Start öffnet so (Testläufe nicht); die Szene wird nur dazwischen gerechnet:
               Renderer::setSceneRect – alle Szenen-Ziele in dieser Größe, neu angelegt erst nach 8 Frames gleicher
               Größe, bis dahin gestreckt), Gizmo am gewählten Objekt (EditorGizmo.cpp: im Bildraum übers Overlay gezeichnet, W/E/R
               verschieben/drehen/skalieren, Shift rastet ein, Esc beim Ziehen bricht ab; gezogene Bäume stehen per TreeMotion::placed an der neuen Stelle, der
               Wald wird erst beim Loslassen neu aufgestellt – nur die Lagen: Renderer::updateTreePlacements), Viewport mit
               Flugkamera (RMB + WASD/Q/E), Wählen/Ziehen, Setzen per Klick, Geländepinsel (heben, senken, glätten,
               ebnen; lädt das Gelände gedrosselt ganz neu hoch, ~65 ms). Vorschaubilder im Asset-Browser: jedes Asset einzeln auf
               einer kleinen Karte mit dem echten Renderer abgebildet (Renderer::requestCapture/takeCapture: abgegriffen
               vor dem HUD, auf dem Bildschirm liegt ein Ladebild darüber; ~3 s), gespeichert in
               userDataDir()/editor/vorschau.bin – neu nur bei geändertem Katalog, Editor::kThumbVersion (nach
               geänderten Modellen erhöhen) oder --vorschau-neu; 128² in den Bild-Atlas der Oberfläche (HudRenderer Binding 1, Renderer::uploadUiImages,
               Overlay::image: u ab 2 = Bild-Atlas); Testlauf mit --screenshot schreibt ihn als DATEI.vorschau.bmp. Spiel und Editor teilen alles außer main
               (CMake-Bibliothek b3d_client)
src/models/    PlayerModel/TreeModels (prozedurale Meshes), MonsterModel (Waldwesen mit Animation, Nexus, Gegnerdorf; Augen
               und Kristall im Material "Glühen" 8 von character.frag; je Gegnerart umgefärbt und umgeformt über
               MonsterPose::style = MonsterStyle der Vorlage – Rinde/Moos in Abstufungen der zwei Grundfarben,
               Augenfarbe wandert je Einzelwesen im Farbton; Gegner mit eigenem Modell: monsterModelInstance, das
               starre Modell wippt, stößt beim Hieb vor und sinkt beim Tod), PropModels (Kleinkram: Steine, Farne, Äste, Schilf am Teich – aus
               Seed und Gelände, ein festes Mesh bis 180 m um den Start; props.vert mit Wind + character.frag Material
               Pflanze/Stein, Steine am Teich nass; Shadow Maps ohne Wind, nicht in der Raytracing-Szene), ModelKit (gemeinsame Bauteile: Lofts, Röhren entlang Kurven,
               Wicklung und Umriss-Hülle für gecullte Toon-Meshes), SproutModel (Anime-Figur nach Konzeptbild, nur im
               Modellbetrachter; toon.vert/toon.frag: Cel-Shading mit Umrisslinie, FrameData::toonObjects),
               ImportedModels (Modelle aus Blender als glTF: Quelle assets/models, CMake kopiert nach models/ neben dem
               Programm; Tabelle kSources ordnet Datei und ModelId zu; GltfFile = eigener Leser für .gltf/.glb ohne
               Bibliothek; fehlt die Datei, zeichnet das Spiel das Ersatzmodell, z. B. appendBed). Modelle eines
               Projekts (eigene Gegner): loadProjectModels, hochgeladen hinter die festen
               (Renderer::uploadModels(models, ModelId::Count) – die davor bleiben), Index = ModelId::Count + Nummer;
               höchstens 6 MB je .glb, beim Client aus den Inhalten des Servers (Game::loadProjectModels). Bett: models/bett,
               Decke (Material, dessen Name auf "Bettdecke" endet) in der Spielerfarbe über ModelInstance::tint;
               je Material ein Teil (ModelPart, ein Draw je Teil) mit Texturen Grundfarbe, Normal Map und ORM
               (Blender-Bake; Faktoren des Materials eingerechnet), beim Laden auf höchstens 1024² verkleinert. Ändern
               sich die Maße eines Modells, auch die Kollision anpassen (Bett: kBed* in rules/Defense.h)
src/effects/   TorchFire (Flamme, Funken und Punktlicht einer Fackel aus Lage + Serverzeit; wer eine Fackel trägt, steht in
               der Ausrüstung), CombatEffects, TreeEffects, GrassTrail (Gras weicht allen Figuren aus: Trittspur, richtet
               sich in ~3,5 s auf; FrameLight.grassBenders -> grass.vert), Ambience (Nebel, Laub, Vögel, Insekten, Leuchtkäfer: Teilchen aus
               Weltzellen + Serverzeit, daher bei allen gleich ohne Netzwerk) – rein optisch, clientseitig
src/renderer/  Renderer (2 Frames in Flight; aufgeteilt: Renderer.cpp Aufbau/Einstellungen, RendererFrame.cpp Ablauf
               eines Frames, RendererLight.cpp FrameLight, RendererViews.cpp Shadow Maps/Probe/Spiegel,
               RendererScreenshot.cpp; gemeinsame Helfer RendererDetail.h), Camera, Frustum, SceneConstants, *Data,
               ColorGrading (Farbtabelle 32³: eingebaut aus Reglern oder textures/grading.* neben dem Programm)
               Tiefe ist umgekehrt (Reversed-Z: 1 = nah, 0 = fern, Tiefentest "größer"; perspectiveVk, viewDepth() in
               den Shadern), Sichtweite 20 km; Shadow Maps behalten die normale Tiefe
  vulkan/      VulkanContext, Swapchain, Pipeline (shaderFor: Schatten-Variante), Buffer, DynamicBuffer, Mesh, ...
  passes/      *Renderer je Objektart (Himmel, Welt/Wasser/Figuren, Bäume, Gras, Teilchen, HUD); ModelRenderer: Modelle
               aus Dateien (ModelData.h) fest im GPU-Speicher mit Texturen (Set 2: Grundfarbe, Normal Map, ORM), je
               Aufstellung eine Instanz mit Lage, Drehung, Farbe und Größe (ModelInstance::scale, auch in der
               Raytracing-Szene)
               (FrameData::models, ein Draw je Modell, bis 250 m), Licht wie die Figuren (characterlight.glsl, model.frag),
               Schatten in allen drei Modi (feste BLAS je Modell in ShadowScene); ParticleRenderer:
               ein instanzierter Draw, vormultipliziertes Alpha, Nebel liest die Tiefe aus SceneCopy (Soft Particles)
               Handy-GPUs (kachelbasiert, Adreno/Mali): discard schaltet das frühe Verwerfen ab, Verzweigungen je
               Pixel werden oft "flach" gerechnet (beide Seiten immer), jedes Dreieck läuft zweimal durch den
               Vertex-Shader, und das Gerät drosselt warm um ~20 % (Messläufe: Pause dazwischen, sonst driften sie).
               Daher: Gelände-Knoten ganz unter 30 m mit einer Shader-Variante ohne Gebirgs-Zweig
               (GraphicsPipelineDesc::shaderVariant = Spezialisierungskonstante 2, terrain.frag kTerrainZone); Kleinkram
               beim Hochladen nach 32-m-Zellen sortiert und je Durchgang nur die Zellen im Sichtkegel gezeichnet
               (WorldRenderer::recordProps); mit Shaderdetail "einfach" volle Baumstufe nur bis 28 m
               (kSimpleLodDistance).
               Schlanker Ablauf für Handy-GPUs (Renderer::mobilePath, TargetFormat::mobile; nach der GPU – Adreno, Mali,
               PowerVR –, am PC zum Testen mit --mobile 1; der PC-Ablauf bleibt unberührt): eigene Voreinstellung
               einmalig (Game::chooseMobileGpuPreset, Marke "mobilepreset" in den Einstellungen: ohne
               Umgebungsverdeckung und Lichtstrahlen, sonst wie integrierte GPUs, aber volle Auflösung); Szene in 32
               statt 64 Bit (Renderer::kCompactHdrFormat, --hdr32; ohne Alpha, falls die GPU darin zeichnen kann);
               Schattierung je 2x2 Pixel (VK_KHR_fragment_shading_rate je Pipeline, GraphicsPipelineDesc::
               coarseShading, --vrs: Gelände, Kleinkram, Gras, Laub und Rinde nach dem Vorabdurchgang – Kanten und
               Tiefe bleiben fein); Gelände-Stufen mit halber Reichweite (kMobileLodRange, terrain.vert
               kTerrainVariant Bit 1); echte Bäume nur bis 70 m (kMobileFarStart, treefar.vert kTreeVariant);
               Schattenkaskaden abwechselnd je Frame (nahe nur jedes zweite). Adreno 750, 3120 x 1440, Wald: 54 -> 19 ms.
               TerrainRenderer: CDLOD-Quadtree bis zum Horizont, Höhen liest terrain.vert aus zwei Storage-Buffern
               (Set 2, shaders/terrain.glsl), Morphen gegen Risse; Normale je Pixel aus Normalen-Gittern. Kontakt ohne
               Bildraum-Verfahren: Stammfuß-Raster (TerrainData::trunkCells, trunkFootOcclusion) und Grasmaske dunkeln nur das
               indirekte Licht ab (lighting(..., indirect) in common.glsl), ebenso Stammfuß (bark.frag) und Halmwurzeln.
               Unter jedem Grasbüschel: lighting/GrassContact (Karte 1024² R8 über ±18 m um die Kamera, je Büschel ein
               weicher Fleck – grasscontact.vert/.frag, addiert; neu gezeichnet nach 2 m Weg oder neuem Gras; Set 0
               Binding 3, FrameLight.grassContact), terrain.frag nimmt dort bis 15 m Himmelslicht und Sonne (Gras wirft
               keine Schatten in Shadow Maps/RT-Szene). SSAO trifft dünne Halme kaum und flackerte dort.
               TerrainTextures: Bodenmaterialien (Wiese, Erde, Waldboden, Fels, Geröll, Schnee, Schlamm) aus
               textures/terrain/*.jpg neben dem Programm (Quelle assets/terrain, ambientCG CC0, siehe QUELLEN.txt; CMake
               kopiert sie), fehlende werden gebacken (terrainbake.frag); Textur-Arrays 1024² mit Mipmaps; terrain.frag
               legt fest, wo welches liegt (großräumige Farbe), die Kacheln liefern nur das Detail, Übergänge nach Höhe.
               PatternAtlas: Blattmuster der Laubkarten (leafpattern.glsl) und Halmmuster der Grasbüschel
               (grasspattern.glsl), beide prozedural, einmal beim Start in Textur-Arrays gebacken (atlasbake.vert +
               leafbake.frag: 4 Laubarten x 1024², Set 0 Binding 4; grassbake.frag: 4 Büschelarten x 8 Spielarten x
               256², Binding 6; RGBA8 mit Mipmaps, Kanten als Rampe wie ein Abstandsfeld, daher auch nah scharf);
               leaves.frag, treeshadow.frag, treedepth.frag, grass.frag und der Schattenstrahl lesen nur die Textur
               (das Muster je Pixel zu rechnen kostete auf einer Radeon 890M ~6 von 15 ms). Schattenwerfer binden dafür
               Set 0 (casterLayout_). Bäume im Bild ohne MSAA mit Tiefen-Vorabdurchgang (treedepth.frag schreibt nur
               Tiefe, danach Laub und Rinde mit Tiefentest "gleich" und ohne discard: GraphicsPipelineDesc::depthEqual,
               kAfterPrepass; --prepass 0 schaltet ihn zum Messen ab). Ferne Baumstufe (ab 45 m): Äste mit halb so vielen Ringen, Zweige
               der Fichte ganz weg (Skeleton::farTwigRadius). Im Bild werden die Bäume von vorn nach hinten gezeichnet
               (nahe Kronen verdecken die dahinter schon beim Tiefentest).
               NoiseLattice: Zufallswerte des Wertrauschens als Textur (2048² R8, Set 0 Binding 5); latticeNoise() /
               latticeFbm() in common.glsl lesen die vier Ecken einer Zelle mit einem textureGather – gleiches Muster
               wie valueNoise, ohne Integer-Hashes (Gelände, Wasser, Dunst, Wolkenschatten, Teilchen). valueNoise bleibt
               für Back-Shader ohne Set 0 und für alles, was genau zum C++-Code passen muss (Wind).
               TreeRenderer: Suche im 64-m-Raster, Teile Stumpf/Stamm/Äste/Laub (TreeModelRanges; gefällt je Teil
               Drehung + Versatz um die Schnittfläche, TreeInstance turn/shift), ab 300 m Bäume nur als Bild
               (treefar.*, alle Bäume fest im GPU-Speicher). CloudRenderer: volumetrische Wolken nach Nubis (Guerrilla):
               Haufenwolken 900–3800 m (Berge ragen hinein, über den Bergen mehr), Perlin-Worley-Grundform mit Erosion,
               adaptive Schritte; bis halb bedeckt lockere, weiße Schönwetterwolken, erst bei viel Bedeckung hohe, dunkle Türme (cloudHeaviness); Strahlen in 1/4 Auflösung (höchstens 480 breit), zeitlich auf 1/2 hochgerechnet
               (cloudresolve.frag, Reprojektion mit FrameLight.cloudPrevViewProj, Catmull-Rom, Varianz-Begrenzung);
               Detailstufe CloudQuality (Optionen "Wolken", --cloud-quality); tiefenrichtig ins Bild gemischt
               (cloudcomposite.frag), dort auch die Schleierwolken in 9 km in voller Auflösung (cloudshared.glsl);
               Wolkenschatten über sunVisibility() (common.glsl cloudShade). LightShaftRenderer: Lichtstrahlen (Optionen
               "Lichtstrahlen", --shafts 0|1|2): Bildraum Richtung Sonne aus Himmel x Wolken-Durchlässigkeit, auf "hoch"
               zusätzlich volumetrisch (sunVisibility je Schritt, lightshafts.frag in allen drei Schattenvarianten; aus, wenn
               eine Wolke vor der Sonne steht); festes 4x4-Muster der Schritte, im kleinen Bild geglättet (lightshaftblur.frag)
  lighting/    TerrainShadow: Gelände-Schattenkarte (Schatten der Berge – Shadow Maps reichen ~500 m, die RT-Szene nur
               übers Tal): 1024² RG16F über ±4 km um die Kamera, je Pixel die Höhe, ab der die Sonne über die Berge
               kommt (terrainshadow.frag läuft mit terrainHeight Richtung Sonne), plus Entfernung des Bergs für den
               Halbschatten; neu gerechnet in 16 Streifen über 16 Frames (ins zweite Bild, dann getauscht), wenn die
               Sonne > 0,2° gewandert, die Kamera > 1,2 km gelaufen oder ein neues Gelände geladen ist (~0,08 ms je
               Streifen auf einer RTX 5080). Lesen: terrainShade() in common.glsl (Set 0 Binding 2, FrameLight.terrainShadow),
               in sunVisibility() eingerechnet – auch Lichtstrahlen, Wasser, ferne Bäume (treefar.vert, bark.frag fern);
               im Schattenmodus "aus" nicht gerechnet. Morgens liegt so das Tal im Schatten des Grats, abends glühen
               nur die Gipfel. Test: --welt 1137344796-201110-15-5 --cam -29.81 90 42.59 86.7 -12 --time 7.2|7.6|8.6|18.8
  lighting/    LightClusters: Punktlichter (FrameData::lights, PointLight in LightData.h) per Clustered Forward Shading –
               16 x 9 Kacheln x 24 exponentielle Tiefenscheiben (0,5–300 m), Zuordnung auf dem CPU (nach Persson/Avalanche),
               Set 0 Binding 1; Shader: pointLighting() + addLocalLight() in common.glsl (Fackelschein wird nachts nicht
               entfärbt). Noch ohne Schatten für Punktlichter (PointLight::shadow ist dafür vorgesehen: Räume, Höhlen)
               ShadowScene (BLAS/TLAS, Raytracing-Schatten), ShadowMaps (3 Kaskaden bis ~130 m + Weitsicht bis
               ~500 m mit Bäumen als Kegel/Ellipsoid, treefarshadow.*; ohne Raytracing),
               Wasser: feines Gitter (0,2 m), water.vert hebt es mit Windwellen (waterwaves.glsl, bewusst schwach: Teich);
               Ufer weich über Tiefe (Gitter, Vertexfarbe r = Tiefe in m); mit gültiger SceneCopy (scene.sunDir.w) Lichtbrechung
               (Grund aus der Kopie, Versatz nach Normale, Vordergrund-Schutz) und Trübung nach Wasserdicke, sonst Alpha;
               nasser Uferstreifen im Gelände (terrain.frag, FrameLight.pond);
               Spiegelung auf "hoch": PlanarReflection (Szene aus der an der Wasserfläche gespiegelten Kamera, halbe
               Auflösung, recordMirror; unter der Fläche schneidet gl_ClipDistance ab: mirrorclip.glsl in den
               Vertex-Shadern, scene.sunDir.w = -2, FrameLight.mirror; je Frame eine Ebene – bei mehreren Gewässern
               die wichtigste). SSR aus SceneCopy + ReflectionProbe (Würfeltextur mit Tiefe am Teich, Strahl wird
               durch sie verfolgt) bleiben Rückfall bzw. Stufe "einfach"; Stufen Reflections::High/Simple/Off (Optionen)
  overlay/     Overlay (2D-Text/Rechtecke), Font (Systemschrift in einen Atlas gerastert: FreeType/fontconfig bzw. GDI)
src/server/    Server (60-Hz-Tick, Snapshots 30 Hz; ServerDefense.cpp: Bausteine der Verteidigung – Abstimmung, Gegner-KI
               mit thinkNpc und simulatePlayer, Kampf gegen Spieler und Nexus; ServerLogic.cpp: lädt das Projekt der
               Welt (seine Karte schon der Konstruktor: Server::scene_ vor world_; buildContent packt Vorlagen und
               Karte für die Clients), meldet der Logik die Ereignisse (fireLogic merkt vor, runLogic führt an festen Stellen des Ticks
               aus – nie in der Schleife über die Gegner) und setzt die Knoten um (logicCall); Phase, Variablen und
               Nexus gespeichert in defense.txt, ein Kampf nicht (nach dem Laden gilt die Phase davor). Die
               Verteidigung gibt es nur auf dem Server: das Einzelspiel startet dafür einen Server im Spiel, Game::startHosting
               mit solo), WorldStore (Textdateien, atomares Speichern, Sperre; auch der
               Spielstand im Einzelspieler: Game::startLocal/saveLocal, gleiche Welten wie beim Hosten),
               HostedServer ("Spiel hosten": Server in eigenem Thread im Spiel, Host verbindet über 127.0.0.1),
               ServerChat.cpp (Chat: ChatSendMsg/ChatMsg, die neuesten Zeilen an alle; "/ki"-Warteschlange und
               Admin-Befehle für tools/mcp, "KI überlegt" im ChatMsg; KiRunner startet bei "/ki" Claude Code ohne
               Fenster mit nur diesem MCP-Server – ServerConfig::ki, Pausemenü beim Hosten, --ki, Konsole "ki an|aus";
               Kindprozesse über core/System startProcess)
shaders/       GLSL; common.glsl (Push-Constants = SceneConstants.h, Set 0 = FrameLight: Licht des Frames),
               shadow.glsl (Set 1: -DRAY_SHADOWS bzw. -DMAP_SHADOWS), water.frag Set 2 = SceneCopy
tools/mcp/     MCP-Server (Node, ohne Pakete) für die KI im Spiel-Chat: "/ki TEXT" der Spieler -> Server-Warteschlange ->
               Claude Code des Hosts (.mcp.json, Befehl /spiel-ki) -> Werkzeuge (Gegner spawnen, alle töten, Partie neu, ...)
               über Admin-Pakete "B3DKI ..." auf dem Spielport, nur von Loopback (server/ServerChat.cpp); README dort
tools/server-ui/  Web-Oberfläche für best3dgame_server: server.mjs (Node, ohne Pakete; startet den Server, steuert ihn
               über seine Konsole, liest Spieler aus seinen Logzeilen), src/ (React, Vite). Nicht Teil des CMake-Builds.
```

`b3d_common` (CMake) enthält alles, was Spiel **und** Server brauchen – dort kein Vulkan, kein Fenster.
`b3d_server` (Server, WorldStore, HostedServer) wird von `best3dgame_server` und vom Spiel gelinkt.
Gehostet läuft der Server in einem zweiten Thread: Server-Code darf keinen globalen Zustand mit dem Spiel teilen.

### Netzwerkmodell (Details: Kopfkommentar in src/net/Protocol.h)

- UDP, eigene Nachrichten, `kProtocolVersion` bei jeder Formatänderung erhöhen. Standard-Port 8172 (der Nutzer
  hat nur 8172–8191 zur Verfügung). Dual-Stack-Socket: IPv6 und IPv4, IPv4 intern als `::ffff:a.b.c.d`.
- Client schickt Befehle (`PlayerCommand`, 60/s) inkl. aller unbestätigten; Server simuliert mit
  **demselben** `simulatePlayer()` und schickt Snapshots. Client gleicht ab und simuliert offene Befehle neu.
- Aktionen (Gegenstand verschieben, Axthieb) laufen als `InventoryAction` mit Sequenznummer, werden bis zur
  Bestätigung wiederholt; der Server schickt den vollständigen Zustand zurück. Keine Zuverlässigkeitsschicht.
- Neue Spielmechanik daher so bauen: Regeln in gemeinsamem Code (`src/rules`, `src/world`, Teil von `b3d_common`), Server
  führt aus und verteilt, Client sagt voraus (falls nötig) und zeigt an; lokales Spiel nutzt dieselben Regeln.
- Welt kommt komplett aus dem Seed (`World`), übertragen wird nur der veränderliche Zustand (z. B. `ForestMsg`).
  Ausnahme: Welten mit Projekt – Vorlagen und Karte (Szene) lädt der Client einmal beim Verbinden (`net/Content`).

### Renderer

- Vulkan 1.3 ohne Renderpässe (Dynamic Rendering), Synchronization2. MSAA 1/2/4. sRGB-Swapchain, Farben linear.
  Die Szene geht in ein HDR-Zwischenbild (`Renderer::kHdrFormat` = RGBA16F, linear; ebenso Szenenkopie, Spiegel,
  Probe). Jeder Welt-Shader macht am Ende nur die Farbabstimmung (`grade()` = `gradeLinear` in common.glsl: Sättigung,
  nachts blasser außer im Fackelschein); vormultiplizierte Farben (Wolken) über `gradePremultiplied`. Selbstleuchtendes
  (Flammen, Leuchtkäfer) ohne `grade`, darf über 1 gehen. Danach passes/PostProcess: Bloom (Mip-Kette,
  bloomdown/bloomup.frag, Schwelle 1,0) und Abschluss post.frag ins sRGB-Swapchain-Bild: Schulter ab 0,72
  (tonemap.glsl), Farbabstimmung aus drei Tabellen (ColorGrading: Tag, Goldstunde, Nacht – nach Sonnenstand gemischt,
  Regler je Stimmung in ColorGrading.cpp kLooks), ganz leichte Vignette, Dithering; das HUD kommt danach und bleibt unberührt.
  Modellbetrachter: Hintergrund mit Alpha 0 geleert, bleibt roh. passes/AmbientOcclusion (SSAO, halbe Auflösung aus der
  Tiefe der Szenenkopie, zwischen den beiden Durchgängen; im zweiten zuerst multiplizierend aufs Undurchsichtige, vor
  Wasser/Wolken/Teilchen; Laub und Gras erkennt sie an der Tiefe und nimmt sich dort zurück; jedes Ding gilt als
  höchstens 15 cm dick – sonst gäben Blattkarten dunkle Ränder, die beim Springen als Streifen durch Kronen ziehen;
  prüfen: drei Bilder mit --cam ... 2.50/2.53/2.56 ... --wind 0, Unruhe |c - 2b + a| mit und ohne --ssao). NaN/Unendlich aus einem
  Shader fielen im alten 8-Bit-Bild nicht auf, jetzt gäben sie schwarze bzw. von Bloom verschmierte helle Flecken
  (post.frag/bloomdown.frag fangen sie ab; Ursache trotzdem beheben: kein `normalize(0)`, `mod(x, 0)`, `pow(<0, y)`).
  Lichtstrahlen werden addiert, gedämpft nach der Helligkeit der Szene (wirkt wie Aufhellen, auch über 1).
- Zwei Durchgänge der Szene (sobald Wolken, Verdeckung, Nebel, Lichtstrahlen oder Wasser die Szenenkopie brauchen):
  ohne MSAA zeichnet der erste gleich in die Szenenkopie (lighting/SceneCopy, kein Kopieren), der zweite ins
  HDR-Bild – sein erster Draw überträgt die Farbe samt Umgebungsverdeckung (ssaoapply.frag, FrameLight.debug.zw), die
  Tiefe der Kopie ist dabei nur lesend zugleich Tiefenpuffer und Textur (SceneCopy::kDepthLayout; wer sie in ein
  Descriptor-Set schreibt, muss dieses Layout angeben). Im zweiten Durchgang darf daher nichts Tiefe schreiben. Mit
  MSAA wird wie bisher in die Kopie aufgelöst und die Verdeckung aufs Bild gemischt.
- Shader werden per CMake zu `<name>.inc` (SPIR-V als Zahlenliste) übersetzt und per `#include` eingebettet.
  Neue Shader in `SHADERS` (und ggf. `RAY_SHADOW_SHADERS`) in CMakeLists.txt eintragen.
- Schatten: ShadowMode Ray (Ray Query, optional), Map (Shadow Maps, überall) oder Off. Shader mit Schatten gibt es
  in drei Varianten (`*.inc`, `*.sm.inc` mit -DMAP_SHADOWS, `*.rt.inc` mit -DRAY_SHADOWS; Auswahl per `shaderFor`),
  `sunVisibility()` in shadow.glsl ist die gemeinsame Schnittstelle. Es muss in allen drei Modi gut aussehen.
- Push-Constant-Layouts in C++ und GLSL müssen exakt übereinstimmen (Kommentare weisen darauf hin).

## Konventionen

- C++20, `#pragma once`, 4 Leerzeichen, ~120 Zeichen pro Zeile, Klassen `PascalCase`, Methoden `camelCase`,
  Member mit `_`-Suffix, Konstanten `kName`. Designated Initializers für Vulkan-Structs.
- UI-Bausteine (src/ui/Ui.h): wenige feste Stufen -> `choice` mit `position`/`count` (Pfeil-Knöpfe an festen Stellen,
  Punkte zeigen die Stufe; Listen aufsteigend, an den Enden stehen bleiben); An/Aus -> `checkbox`; viele Werte (z. B.
  Minuten) -> `slider` mit `step`.
- Fehler: `fatal("...")` für Unrecoverables (zeigt Dialog, beendet), sonst `logInfo`.
- Texte sind UTF-8 (Quellen werden mit `/utf-8` bzw. `-finput-charset=UTF-8` übersetzt).
  Die HUD-Schrift kann nur Latin-1 (0x20–0xFF) – keine anderen Zeichen in der Oberfläche verwenden.
  Schriftstile: `FontStyle::Regular` (Text), `Bold` (Knöpfe, Abschnitte), `Title` (Serifen, große Titel).
- Neue Quelldateien in CMakeLists.txt eintragen (`COMMON_SOURCES` oder `SOURCES`).
- Plattformcode: `#ifdef _WIN32 ... #else ... #endif`, beide Zweige vollständig halten.
- Linux-Eigenheit: SDL-Texteingabe nur bei fokussiertem Textfeld (`Window::requestTextInput`), sonst
  schlucken Eingabemethoden wie IBus die Tasten.
- `index.html` ist ein alter three.js-Prototyp und nicht Teil des Builds.
- `tools/server-ui`: Neue Server-Optionen oder Konsolenbefehle auch dort anbieten (`buildLaunch` in server.mjs,
  `ServerForm.jsx`). Die Logzeilen "ist beigetreten", "hat den Server verlassen" und "läuft auf UDP-Port" in
  Server.cpp werden dort gelesen – Format nur zusammen ändern. Prüfen: `npm run build && npm start`.
