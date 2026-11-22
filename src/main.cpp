// best3dgame – First Person durch eine Graslandschaft mit Bäumen und Teich, allein oder im Mehrspieler.
// Win32 bzw. Linux (SDL3) + Vulkan 1.3 (Dynamic Rendering, Synchronization2).
//
// Hauptmenü: "Lokal spielen", "Spiel hosten ..." (Welt wählen oder anlegen) oder Serveradresse + Name eingeben
// und "Verbinden".
// Der dedizierte Server ist ein eigenes Programm: best3dgame_server (siehe src/server/main.cpp).
//
// Steuerung: WASD = laufen, Maus = umsehen, Shift = sprinten, Leertaste = springen,
//            C = Charakter (Ausrüstung und Tasche), Tab = Spielerliste (online), Esc = Pausemenü.
//            Oben links: FPS und Verbindung.
//
// Optionen:
//   --connect HOST[:PORT] direkt mit einem Server verbinden
//   --host                direkt ein Spiel hosten (Freunde verbinden sich mit dieser Adresse, Port 8172)
//   --world NAME|PFAD     diese Welt allein spielen (Einzelspieler mit Spielstand), mit --host hosten (Standard
//                         "gehostet"); im Menü: Einzelspieler bzw. "Spiel hosten ..."
//   --welt CODE           Welt aus dem Code oben links (SEED-BTSFWW-TAG-NACHT) lokal spielen, ohne Spielstand – F3
//                         kopiert ihn mit der Kamera (Stellen aus beliebigen Welten nachstellen)
//   --seed N              Seed, falls die Welt neu angelegt wird (Standard 1337)
//   --name NAME           Spielername
//   --race RASSE          mensch, elf, orc, moosling: Rasse für neue Charaktere (sonst die im Hauptmenü gewählte)
//   --faction NAME        Fraktion: hainbund, eisenwacht, glutklan (sonst die im Hauptmenü gewählte)
//   --key HEX32           Spielerschlüssel (Spielstand auf dem Server) statt des gespeicherten
//
// Entwickler-Optionen:
//   --frames N            N Frames rendern und beenden, Fehler auf stderr (startet ohne --menu lokal)
//   --menu                im Testmodus Menüs zeigen (Hauptmenü bzw. Pausemenü)
//   --page SEITE          im Hauptmenü diese Seite öffnen: mehrspieler, charakter, optionen; pause bzw.
//                         pause-optionen spielt lokal mit offenem Pausemenü (bzw. dessen Optionen)
//   --host-menu           mit der Weltauswahl fürs Hosten starten
//   --bot                 Figur läuft selbstständig im Kreis und tauscht Ausrüstung (Netzwerktests)
//   --character           mit offener Charakteransicht starten
//   --viewer [MODELL]     Modellbetrachter: mensch, elf, orc, moosling, sproessling, eiche, birke, fichte, kiefer, banner
//   --anim NAME           Animation im Modellbetrachter: stehen, gehen, rennen, springen, hieb, treffer
//   --studio              Modellbetrachter vor weißem Hintergrund ohne Bedienleisten (nur das Modell)
//   --zoom F              Modellbetrachter: Abstand (Faktor, < 1 näher; die Anime-Figur zeigt dann das Gesicht);
//                         --view GIER NEIGUNG gibt dort den Blickwinkel an (0 0 = von vorn)
//   --chop                ständig mit der Axt zuschlagen (Tests des Bäumefällens)
//   --lights N            N Testfackeln (schwebende Flammen) im 7-m-Raster um den Startpunkt (Punktlichter messen)
//   --attack              zum nächsten Gegner drehen und ihn ständig angreifen (Tests des Kampfs)
//   --collision           Debug: Kollisionsformen zeigen (Stämme, liegende Stämme, Bauteile, Figuren)
//   --no-ambience         ohne Atmosphäre (Nebel, Laub, Vögel, Insekten) – zum Vergleichen der Leistung
//   --water-view N        Debug: Wasser zeigt 0 normal, 1 nur Fresnel, 2 Normalen, 3 nur Spiegelung,
//                         4 SSR-Sicherheit (grün SSR, rot Probe/Himmel)
//   --no-grass            ohne Gras (Bodentexturen prüfen)
//   --stop-npcs           Debug-Schalter "NPC anhalten" zu Beginn einschalten (Standard, z. B. falls online aus)
//   --run-npcs            NPC zu Beginn laufen lassen (sonst steht er still; wie F9)
//   --walk                stur geradeaus laufen (Tests der Kollision)
//   --projekt NAME        neue Welten bekommen dieses Projekt (Spielmodus als Graph, Vorlagen; Editor "Logik") statt
//                         des eingebauten Beispiels "Verteidigung"
//   --verteidigung        neue Welten (--world, --host) im Spielmodus Verteidigung anlegen; --ready stimmt sofort
//                         "bereit" (Tests: der Angriff beginnt gleich), --debug-defense N schickt einmal den Debug-
//                         Befehl N (1 Phase weiter, 2 alle Gegner besiegen, 3 Partie neu); --gather hebt alle
//                         Sammelstellen in Reichweite auf, --craft N stellt Rezept N her, sobald es geht; --build N
//                         setzt Bauteil N (0 Boden .. 5 Werkbank) vor die Figur; --debug-defense 4 gibt Rohstoffe;
//                         --rest legt sich ins eigene Bett, sobald es in Reichweite ist (mit --ready: gleich danach)
//   --chat TEXT           diese Chatzeile nach dem Verbinden schicken (z. B. "/ki spawn einen Gegner vor mir")
//   --fly                 schwebend beginnen (wie F4; mit --walk in Blickrichtung fliegen, --view setzt die Neigung)
//   --equip ID,ID,...     diese Gegenstände anlegen bzw. ablegen (IDs aus src/rules/Equipment.cpp; 28 = Fackel)
//   --aa 1|2|4            Kantenglättung (MSAA) für diesen Start, 1 = aus
//   --shadows 0|1|2|3     Schatten für diesen Start: aus, Raytracing, Shadow Maps, Shadow Maps niedrig
//   --reflections 0|1|2   Wasserspiegelung für diesen Start: aus, einfach (nur Probe), hoch (SSR + Probe)
//   --cloud-quality 0|1|2 Detailstufe der Wolken für diesen Start: niedrig, mittel, hoch
//   --shafts 0|1|2        Lichtstrahlen für diesen Start: aus, einfach (Bildraum), hoch (+ volumetrisch)
//   --mobile 0|1          schlanker Ablauf für Handy-GPUs aus/an (sonst nach GPU; am PC zum Testen: wählt dann auch
//                         dessen Stufen, 32-Bit-Szene und grobe Schattierung)
//   --hdr32 0|1           Szene in 64 bzw. 32 Bit je Pixel rechnen (sonst nach GPU: 32 auf Handy-GPUs)
//   --vrs 0|1             Schattierung je 2x2 Pixel aus/an (sonst nach GPU: an auf Handy-GPUs, wenn sie es können)
//   --prepass 0|1         Tiefen-Vorabdurchgang fürs Laub aus/an (zum Messen; sonst an)
//   --shading 0|1         Shaderdetail für diesen Start: einfach (schwache GPUs, Handy), voll
//   --skip A,B,...      diese Objektarten nicht zeichnen, um ihren Anteil an der GPU-Zeit zu messen: sky, trees,
//                         far, props, figures, grass, terrain, water, particles (Ausgabe "GPU je Abschnitt")
//   --fullscreen         Testlauf im randlosen Vollbild statt im 1280x720-Fenster (Leistung in Bildschirmauflösung)
//   --render-scale P     Renderauflösung für diesen Start: Szene in P % der Fenstergröße (40..100, 0 = automatisch)
//   --bloom 0|1           Bloom (Helles leuchtet über) für diesen Start aus/an
//   --ssao 0|1            Umgebungsverdeckung für diesen Start aus/an
//   --grading 0|1         Farbabstimmung (LUT) für diesen Start aus/an
//   --post-view 0|1|2     Bild normal, nur Umgebungsverdeckung, nur Bloom (auch Debug-Leiste "Bild")
//   --grading-export ORDNER  eingebaute Farbtabellen (grading.bmp, grading-goldstunde.bmp, grading-nacht.bmp) als
//                         Streifen speichern (bearbeiten, in textures/ neben das Programm legen)
//   --time STUNDEN        mit dieser Uhrzeit beginnen (z. B. 22.5 = 22:30; Tag 6-20 Uhr = 15 min, Nacht 5 min)
//   --moon PHASE          Mondphase 0..1 (0 Neumond, 0.25 zunehmender Halbmond, 0.5 Vollmond)
//   --clouds B            Bewölkung 0..1 fest (0 klar, 1 bedeckt), -1 = Wetter wechselt von selbst
//   --cirrus M            Schleierwolken 0..1 fest (0 keine), -1 = wechseln von selbst
//   --wind S              Windstärke 0..1 fest (0 still, 0.3 Brise, 1 Sturm), -1 = wechselt mit dem Wetter
//   --novsync             Bildrate nicht an den Monitor binden (Leistung messen)
//   --sound               auch im Testmodus Ton ausgeben (Testläufe sind sonst stumm)
//   --testwelt            lokal: Bäume an festen Stellen um den Teich (placeTestTrees in Trees.cpp)
//   --cam X Y Z YAW PITCH Bild von dieser Kamera statt von der Figur (Weltkoordinaten in m, Winkel in Grad)
//   --cam-turn GRAD       die --cam-Kamera dreht sich so viele Grad pro Sekunde (Nachbilder bei Bewegung prüfen)
//   --audio-out DATEI     Ton als WAV aufnehmen statt ausgeben (Testmodus, prüft die Mischung ohne Lautsprecher)
//   --screenshot DATEI    letzten Frame als BMP speichern (zusammen mit --frames); rechnet dann mit festen 1/60 s
//                         je Frame, damit gleiche Befehle gleiche Bilder liefern
//   --pos X Z             Startposition in Metern (online: Wunsch an den Server)
//   --view YAW PITCH      Blickrichtung beim Start in Grad

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/CommandLine.h"
#include "core/Log.h"
#include "game/Game.h"
#include "world/WorldSettings.h"

#ifdef __ANDROID__
// Android: SDLActivity (Java) ruft SDL_main auf – SDL_main.h benennt main dahin um. Argumente kommen aus dem
// Intent (android/java/.../B3dActivity.java)
#include <SDL3/SDL_main.h>
#include "platform/AndroidApp.h"
#endif

namespace {

// args[0] ist der Programmname, danach die Optionen (oben beschrieben)
int runGame(const std::vector<std::string>& args) {
    GameOptions options;
    const int argc = (int)args.size();
    auto arg = [&](int i) { return i < argc ? args[i].c_str() : ""; };
    for (int i = 1; i < argc; ++i) {
        const char* a = args[i].c_str();
        if (strcmp(a, "--frames") == 0) {
            options.maxFrames = atoi(arg(++i));
            setHeadless(true);
        } else if (strcmp(a, "--screenshot") == 0) {
            options.screenshotPath = arg(++i);
        } else if (strcmp(a, "--bot") == 0) {
            options.bot = true;
        } else if (strcmp(a, "--viewer") == 0) {
            // optionales Modell dahinter (kein weiterer Schalter)
            options.viewer = i + 1 < argc && arg(i + 1)[0] != '-' ? std::string(arg(++i)) : std::string();
        } else if (strcmp(a, "--zoom") == 0) {
            options.zoom = (float)atof(arg(++i));
        } else if (strcmp(a, "--studio") == 0) {
            options.studio = true;
        } else if (strcmp(a, "--anim") == 0) {
            options.animation = arg(++i);
        } else if (strcmp(a, "--character") == 0) {
            options.character = true;
        } else if (strcmp(a, "--chop") == 0) {
            options.autoChop = true;
        } else if (strcmp(a, "--lights") == 0) {
            options.testLights = std::max(0, atoi(arg(++i)));
        } else if (strcmp(a, "--equip") == 0) {
            for (const char* p = arg(++i); *p;) {
                options.equip.push_back(atoi(p));
                while (*p && *p != ',') ++p;
                if (*p == ',') ++p;
            }
        } else if (strcmp(a, "--menu") == 0) {
            options.showMenu = true;
        } else if (strcmp(a, "--ui") == 0) {
            options.uiScript = arg(++i);
        } else if (strcmp(a, "--page") == 0) {
            options.menuPage = arg(++i);
        } else if (strcmp(a, "--pos") == 0) {
            options.hasSpawn = true;
            options.spawnX = (float)atof(arg(++i));
            options.spawnZ = (float)atof(arg(++i));
        } else if (strcmp(a, "--view") == 0) {
            options.yawDegrees = (float)atof(arg(++i));
            options.pitchDegrees = (float)atof(arg(++i));
        } else if (strcmp(a, "--cam-turn") == 0) {
            options.cameraTurn = radians((float)atof(arg(++i)));
        } else if (strcmp(a, "--cam") == 0) {
            Camera cam;
            cam.position = {(float)atof(arg(++i)), (float)atof(arg(++i)), (float)atof(arg(++i))};
            cam.yaw = radians((float)atof(arg(++i)));
            cam.pitch = radians((float)atof(arg(++i)));
            options.freeCamera = cam;
        } else if (strcmp(a, "--host") == 0) {
            options.host = true;
        } else if (strcmp(a, "--world") == 0) {
            options.hostWorld = arg(++i);
        } else if (strcmp(a, "--welt") == 0) {
            options.worldCode = arg(++i);
            if (!parseWorldCode(options.worldCode)) {
                std::fprintf(stderr, "--welt: ungültiger Code \"%s\" (erwartet SEED-BTSFWW-TAG-NACHT, z. B. 1337-200010-15-5)\n",
                             options.worldCode.c_str());
                return 1;
            }
        } else if (strcmp(a, "--szene") == 0) {
            options.sceneName = arg(++i);
        } else if (strcmp(a, "--seed") == 0) {
            options.seed = (uint32_t)strtoul(arg(++i), nullptr, 10);
        } else if (strcmp(a, "--host-menu") == 0) {
            options.hostMenu = true;
        } else if (strcmp(a, "--attack") == 0) {
            options.autoAttack = true;
        } else if (strcmp(a, "--stop-npcs") == 0) {
            options.npcs = 1;
        } else if (strcmp(a, "--run-npcs") == 0) {
            options.npcs = 0;
        } else if (strcmp(a, "--water-view") == 0) {
            options.waterView = atoi(arg(++i));
        } else if (strcmp(a, "--collision") == 0) {
            options.collision = true;
        } else if (strcmp(a, "--no-ambience") == 0) {
            options.ambience = false;
        } else if (strcmp(a, "--no-grass") == 0) {
            options.grass = false;
        } else if (strcmp(a, "--walk") == 0) {
            options.walk = true;
        } else if (strcmp(a, "--projekt") == 0) {
            options.project = arg(++i);
        } else if (strcmp(a, "--verteidigung") == 0) {
            options.defense = true;
        } else if (strcmp(a, "--ready") == 0) {
            options.ready = true;
        } else if (strcmp(a, "--chat") == 0 && i + 1 < argc) {
            options.chat = arg(++i);
        } else if (strcmp(a, "--rest") == 0) {
            options.rest = true;
        } else if (strcmp(a, "--gather") == 0) {
            options.gather = true;
        } else if (strcmp(a, "--build") == 0 && i + 1 < argc) {
            options.build = atoi(arg(++i));
        } else if (strcmp(a, "--craft") == 0 && i + 1 < argc) {
            options.craft = atoi(arg(++i));
        } else if (strcmp(a, "--debug-defense") == 0 && i + 1 < argc) {
            for (std::string_view list = arg(++i); !list.empty();) { // "5,1,6"
                const size_t comma = list.find(',');
                options.debugDefense.push_back(atoi(std::string(list.substr(0, comma)).c_str()));
                list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
            }
        } else if (strcmp(a, "--fly") == 0) {
            options.fly = true;
        } else if (strcmp(a, "--faction") == 0) {
            options.faction = factionFromKey(arg(++i));
            if (!options.faction) logInfo("Unbekannte Fraktion \"{}\" - erlaubt: hainbund, eisenwacht, glutklan", arg(i));
        } else if (strcmp(a, "--race") == 0) {
            options.race = raceFromKey(arg(++i));
            if (!options.race) logInfo("Unbekannte Rasse \"{}\" - erlaubt: mensch, elf, orc, moosling", arg(i));
        } else if (strcmp(a, "--figur") == 0) { // Seitenansicht: Figur gleich wählen (Tests)
            const std::string_view name = arg(++i);
            if (const std::optional<Race> race = raceFromKey(name)) options.figure = (int)*race;
            else if (name == "sproessling") options.figure = kFigureSprout;
            else logInfo("Unbekannte Figur \"{}\" - erlaubt: mensch, elf, orc, moosling, sproessling", name);
        } else if (strcmp(a, "--connect") == 0) {
            options.connectAddress = arg(++i);
        } else if (strcmp(a, "--name") == 0) {
            options.playerName = arg(++i);
        } else if (strcmp(a, "--testwelt") == 0) {
            options.testWorld = true;
        } else if (strcmp(a, "--sound") == 0) {
            options.sound = true;
        } else if (strcmp(a, "--audio-out") == 0) {
            options.audioOut = arg(++i);
        } else if (strcmp(a, "--novsync") == 0) {
            options.vsync = false;
        } else if (strcmp(a, "--echtzeit") == 0) {
            options.realTime = true;
        } else if (strcmp(a, "--shadows") == 0) {
            options.shadows = atoi(arg(++i));
        } else if (strcmp(a, "--time") == 0) {
            options.timeHours = (float)atof(arg(++i));
        } else if (strcmp(a, "--moon") == 0) {
            options.moonPhase = (float)atof(arg(++i));
        } else if (strcmp(a, "--wind") == 0) {
            options.wind = (float)atof(arg(++i));
        } else if (strcmp(a, "--cirrus") == 0) {
            options.cirrus = (float)atof(arg(++i));
        } else if (strcmp(a, "--clouds") == 0) {
            options.clouds = (float)atof(arg(++i));
        } else if (strcmp(a, "--shafts") == 0) {
            options.shafts = atoi(arg(++i));
        } else if (strcmp(a, "--mobile") == 0) {
            options.mobilePath = atoi(arg(++i));
        } else if (strcmp(a, "--hdr32") == 0) {
            options.compactHdr = atoi(arg(++i));
        } else if (strcmp(a, "--vrs") == 0) {
            options.coarse = atoi(arg(++i));
        } else if (strcmp(a, "--prepass") == 0) {
            options.prepass = atoi(arg(++i));
        } else if (strcmp(a, "--shading") == 0) {
            options.shading = atoi(arg(++i));
        } else if (strcmp(a, "--fullscreen") == 0) {
            options.fullscreen = true;
        } else if (strcmp(a, "--skip") == 0) {
            options.drawSkip = arg(++i);
        } else if (strcmp(a, "--render-scale") == 0) {
            options.renderScale = atoi(arg(++i));
        } else if (strcmp(a, "--bloom") == 0) {
            options.bloom = atoi(arg(++i));
        } else if (strcmp(a, "--ssao") == 0) {
            options.ssao = atoi(arg(++i));
        } else if (strcmp(a, "--grading") == 0) {
            options.grading = atoi(arg(++i));
        } else if (strcmp(a, "--post-view") == 0) {
            options.postView = atoi(arg(++i));
        } else if (strcmp(a, "--grading-export") == 0) {
            options.gradingExport = arg(++i);
        } else if (strcmp(a, "--cloud-quality") == 0) {
            options.cloudQuality = atoi(arg(++i));
        } else if (strcmp(a, "--reflections") == 0) {
            options.reflections = atoi(arg(++i));
        } else if (strcmp(a, "--aa") == 0) {
            options.msaa = atoi(arg(++i));
        } else if (strcmp(a, "--key") == 0) {
            options.playerKey = arg(++i);
        }
    }

    Game game;
    return game.run(options);
}

} // namespace

#ifdef __ANDROID__
int main(int argc, char* argv[]) {
    prepareAndroidApp(); // Ordner und Spieldateien im App-Speicher
    return runGame(std::vector<std::string>(argv, argv + argc));
}
#else
int main() { return runGame(utf8Arguments()); }
#endif
