#include "rules/SideScroller.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <sstream>

#include "rules/PlayerMovement.h"
#include "world/Terrain.h"

std::span<const SideField> sideFields() {
    static const SideField fields[] = {
        {"Lauftempo", &SideRules::runSpeed, 2.0f, 16.0f, "m/s", "Höchstes Tempo beim Laufen."},
        {"Beschleunigung", &SideRules::groundAccel, 10.0f, 300.0f, "m/s²",
         "Am Boden: wie schnell das Lauftempo erreicht ist. Hoch = direkt, niedrig = träge wie auf Eis."},
        {"Bremsen", &SideRules::groundBrake, 10.0f, 300.0f, "m/s²", "Beim Loslassen und beim Wenden."},
        {"Luftsteuerung", &SideRules::airControl, 0.0f, 1.0f, "", "Anteil der Beschleunigung im Sprung (0 = keine)."},
        {"Sprunghöhe", &SideRules::jumpHeight, 0.5f, 10.0f, "m", "Höhe bei gehaltener Taste."},
        {"Sprungdauer", &SideRules::jumpSeconds, 0.15f, 1.0f, "s", "Zeit bis zum Scheitel. Kurz = knackig, lang = schwebend."},
        {"Fallschwere", &SideRules::fallGravity, 1.0f, 4.0f, "x", "Faktor auf die Schwerkraft beim Fallen."},
        {"Sprungabbruch", &SideRules::jumpCut, 0.0f, 1.0f, "",
         "Rest der Steiggeschwindigkeit beim Loslassen der Taste (1 = immer volle Höhe)."},
        {"Fallgrenze", &SideRules::maxFall, 5.0f, 60.0f, "m/s", "Schneller fällt niemand."},
        {"Kojotenzeit", &SideRules::coyoteSeconds, 0.0f, 0.4f, "s", "So lange nach einer Kante geht der Sprung noch."},
        {"Sprungpuffer", &SideRules::bufferSeconds, 0.0f, 0.4f, "s",
         "Kurz vor der Landung gedrückt: der Sprung folgt beim Aufkommen."},
        {"Abgrund", &SideRules::abyss, -100.0f, 100.0f, "m", "Wer tiefer fällt, ist abgestürzt (Ereignis der Logik)."},
    };
    return fields;
}

const SideCharacter& sideCharacter(uint8_t figure) {
    static constexpr SideCharacter kCharacters[kSideFigures] = {
        {"Mensch", "Ausgewogen", 1.0f, 1.0f, 1.0f, 1.0f},
        {"Elf", "Springt am höchsten", 0.95f, 1.15f, 1.0f, 0.9f},           // 3,6 m statt 3,1
        {"Orc", "Am schnellsten, springt flach", 1.18f, 0.88f, 1.1f, 1.15f},
        {"Moosling", "Wendig, sinkt langsam", 0.92f, 0.97f, 0.7f, 1.35f},   // gleitet weit
        {"Sprößling", "Flink und leichtfüßig", 1.08f, 1.06f, 0.85f, 1.2f},
    };
    return kCharacters[figure < kSideFigures ? figure : 0];
}

uint8_t figureOf(uint8_t figure, Race race) { return figure < kSideFigures ? figure : (uint8_t)raceFromIndex((int)race); }

std::string playRulesText(const PlayRules& rules) {
    std::string out = std::format("spielart {}\n", rules.sideView ? "seite" : "standard");
    if (!rules.sideView) return out;
    for (const SideField& f : sideFields()) out += std::format("regel {} {}\n", f.name, rules.side.*f.member);
    return out;
}

bool parsePlayRulesLine(const std::vector<std::string>& w, PlayRules& rules) {
    if (w.size() >= 2 && w[0] == "spielart") {
        rules.sideView = w[1] == "seite";
        return true;
    }
    if (w.size() >= 3 && w[0] == "regel") {
        for (const SideField& f : sideFields()) {
            if (w[1] != f.name) continue;
            char* end = nullptr; // strtof statt from_chars: das kann libc++ (Android) für Kommazahlen noch nicht
            const float value = std::strtof(w[2].c_str(), &end);
            if (end != w[2].c_str() && std::isfinite(value)) rules.side.*f.member = std::clamp(value, f.min, f.max);
        }
        return true; // unbekannte Regel einer neueren Version: überlesen
    }
    return false;
}

PlayRules parsePlayRules(std::string_view text) {
    PlayRules rules;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        std::vector<std::string> words;
        for (std::string word; ls >> word;) words.push_back(word);
        parsePlayRulesLine(words, rules);
    }
    return rules;
}

float standHeight(std::span<const BoxCollider> boxes, const Terrain& terrain, float x, float z, float maxY) {
    float height = terrain.heightAt(x, z);
    for (const BoxCollider& box : boxes)
        if (!box.door && x >= box.minX && x <= box.maxX && z >= box.minZ && z <= box.maxZ && box.top <= maxY)
            height = std::max(height, box.top);
    return height;
}
