# best3dgame – Spielkonzept „Verteidigung“

3D Tower Defense · Survival · Basisbau · Koop (später PvP). Eine Partie dauert 30 Minuten bis 2 Stunden.
Neben dem bisherigen „Freien Spiel“ ist dies ein eigener Spielmodus, wählbar beim Anlegen einer Welt.

Kreislauf: **Sammeln → Bauen → Vorbereiten → Verteidigen → Verbessern**

## 1. Ziel

- Jede Spielerfraktion hat einen **Nexus** mit 100 Lebenspunkten.
- **Sieg:** alle eingestellten Runden überstanden, der Nexus steht noch.
- **Niederlage:** der Nexus wird zerstört (sofort, für die ganze Fraktion).

## 2. Start und Vorbereitung

- Einstellungen beim Anlegen: Rundenzahl (5/10/15/20), Schwierigkeit, Kartengröße (Spielergebiet), Vorbereitungszeit,
  Spielmodus (Koop, später PvP).
- Alle Spieler einer Partie gehören zur selben Fraktion, die Gegner zu einer eigenen (Fraktionssystem bleibt für PvP
  offen).
- Der Nexus steht am Spawnpunkt; vor der ersten Runde darf die Fraktion ihn **einmal** versetzen.
- Jeder Spieler stellt ein **Bett** auf (persönlicher Spawnpunkt, nie in Wänden/Objekten); spätestens vor Runde 1.
  Zu Beginn jeder Runde erscheinen die Spieler an ihren Betten.
- Die erste Runde startet erst nach **Abstimmung** aller Spieler.

## 3. Rohstoffe

| Rohstoff | Gewinnung | Verwendung |
|---|---|---|
| Holz | Bäume fällen, Äste aufheben | Gebäude, Werkzeuge, Verteidigung |
| Stein | lose Steine aufheben, Felsen abbauen | Gebäude, Mauern, Werkzeuge |
| Eisen | Erzadern | Waffen, Werkzeuge, fortgeschrittene Gebäude |
| Gold | besiegte Gegner | besondere Gegenstände, Verbesserungen |

Start ohne Gegenstände. Mit bloßen Händen: **Äste** (Holz) und **lose Steine** aufheben. Daraus die ersten Werkzeuge.

## 4. Herstellen und Bauen

- Einfache Rezepte (erste Werkzeuge) überall aus dem Inventar, alles Weitere an einer gebauten **Werkbank**.
- Bauteile auf einem **2-m-Raster mit Einrasten**, Drehen in 90°-Schritten: Fundamente/Böden, Wände, Türen, Dächer,
  Treppen, Hindernisse, später ganze Gebäude aus Bauplänen.
- Gebäude lenken die Gegner um (Engstellen, Umwege).
- Blaupausen aus Truhen schalten Rezepte frei; besondere Objekte haben eine Höchstzahl. Dazu ein festes Gebäudelimit
  je Fraktion (Leistung).

## 5. Runden

- Jede Runde: Vorbereitung, dann Angriff.
- **Vorbereitung:** einstellbar 2–5 min (erste Runde ohne Zeitlimit), per Abstimmung früher beenden. Sammeln, bauen,
  reparieren, herstellen.
- **Angriff:** außerhalb des Spielergebiets (unsichtbare Grenze) entsteht ein Gegnerdorf; von dort ziehen die Gegner
  zum Nexus. Höchstens **10 min**.
- **Ende:** alle Gegner besiegt oder 10 min vorbei (Runde überstanden; übrige Gegner verschwinden, dafür weniger
  Gold). Nexus zerstört = Partie verloren.
- Danach werden alle Spieler voll geheilt; Ausrüstung, Rohstoffe und Basis bleiben.
- **Schwierigkeit:** je Runde 1–2 Gegner mehr und +15 % Leben und Schaden; später neue Gegnertypen (schnell,
  Fernkampf, gepanzert, Mauerbrecher).

## 6. Gegner

- Erster Gegnertyp: **Waldwesen** aus Wurzeln, Rinde und Moos mit glühenden Augen.
- Ziel ist der Nexus: möglichst direkter, passierbarer Weg; Hindernisse umgehen; Spieler in der Nähe angreifen, danach
  weiter zum Nexus.
- Kein dauerhaftes Hängenbleiben: ohne Fortschritt (und ohne Kampf) neuen Weg suchen oder sich befreien.
- Gibt es keinen Weg mehr zum Nexus (eingemauert), greifen sie die blockierenden Gebäude an.

## 7. Tod und Respawn

Wer stirbt, erscheint nach 10 s wieder an seinem Bett (ohne Bett am Nexus).

## 8. HUD

- Angriff: Runde x/y, verbleibende Zeit, verbleibende Gegner, Leben des Nexus, eigene Leben, Schnellzugriff.
- Vorbereitung: Phase und Restzeit, Abstimmungsstand, Rohstoffe, Bau- und Herstellungsmenüs.

## 9. Umsetzung in Schritten

Stand: Schritte 1–5 umgesetzt (Reihenfolge 1, 2, 3, 5, 4 – der Wegfinder braucht die Bauteile). Offen: Blaupausen
und Truhen, weitere Gegnertypen, Reparieren, Dächer und Treppen, PvP.

1. Spielablauf: Nexus, Runden mit Timer und Abstimmung, Wellen, Sieg/Niederlage, HUD
2. Betten, Respawn, Nexus einmal versetzen
3. Rohstoffe (Stein, Eisen, Gold, Äste/Steine aufheben) und Herstellen, Start ohne Ausrüstung
4. Gegnerverwaltung (viele Gegner ohne Spielerplätze) und Wegfinder (Flussfeld zum Nexus), Waldwesen-Modell
5. Bausystem (Raster, Wände, Böden, Türen, Hindernisse); Gegner umgehen oder zerstören Gebäude
6. Danach: Blaupausen und Truhen, weitere Gegnertypen, PvP
