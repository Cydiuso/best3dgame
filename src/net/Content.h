#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Inhalte der Welt, die ein Client nicht aus dem Seed erzeugen kann: die Vorlagen des Projekts (logic/Project.h) mit
// ihren Modellen und die Karte (Szene aus dem Editor, scene/Scene.h). Der Server packt sie beim Start einmal zu einem Block; der Client
// lädt ihn beim Verbinden in Stücken (ContentRequestMsg/ContentMsg, siehe Protocol.h) und baut daraus dieselbe Welt.
// So braucht kein Mitspieler die Dateien des Projekts – und alle haben genau den Stand des Servers.
//
// Die Regeln (der Graph) sind nicht dabei: die Logik läuft nur auf dem Server.
struct ContentPack {
    std::string          templates; // Vorlagen (Text wie vorlagen.txt)
    std::string          scene;     // Karte (Text wie szene.txt); leer = Tal aus Seed und Einstellungen
    std::vector<uint8_t> heights;   // Höhen einer eigenen Karte (wie hoehen.bin)
    // Modelle der Vorlagen (.glb aus dem Ordner "modelle" des Projekts): Dateiname und Inhalt
    struct File {
        std::string          name;
        std::vector<uint8_t> bytes;
    };
    std::vector<File>    files;
    std::string          rules;     // Spielart des Projekts (Text wie in projekt.txt, rules/SideScroller.h playRulesText)
};

constexpr uint32_t kMaxContentBytes = 16u << 20; // größte Karte: ±1200 m = 3,7 MB Höhen

std::vector<uint8_t> packContent(const ContentPack& pack);
bool                 unpackContent(std::span<const uint8_t> bytes, ContentPack& pack);
// Prüfsumme über den Block (FNV-1a): der Client merkt daran, ob alle Stücke richtig angekommen sind
uint32_t contentHash(std::span<const uint8_t> bytes);
