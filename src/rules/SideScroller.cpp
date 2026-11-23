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
        {"run_speed", "Lauftempo", &SideRules::runSpeed, 2.0f, 16.0f, "m/s", "Höchstes Tempo beim Laufen."},
        {"acceleration", "Beschleunigung", &SideRules::groundAccel, 10.0f, 300.0f, "m/s²",
         "Am Boden: wie schnell das Lauftempo erreicht ist. Hoch = direkt, niedrig = träge wie auf Eis."},
        {"braking", "Bremsen", &SideRules::groundBrake, 10.0f, 300.0f, "m/s²", "Beim Loslassen und beim Wenden."},
        {"air_control", "Luftsteuerung", &SideRules::airControl, 0.0f, 1.0f, "", "Anteil der Beschleunigung im Sprung (0 = keine)."},
        {"jump_height", "Sprunghöhe", &SideRules::jumpHeight, 0.5f, 10.0f, "m", "Höhe bei gehaltener Taste."},
        {"jump_duration", "Sprungdauer", &SideRules::jumpSeconds, 0.15f, 1.0f, "s", "Zeit bis zum Scheitel. Kurz = knackig, lang = schwebend."},
        {"fall_gravity", "Fallschwere", &SideRules::fallGravity, 1.0f, 4.0f, "x", "Faktor auf die Schwerkraft beim Fallen."},
        {"jump_cut", "Sprungabbruch", &SideRules::jumpCut, 0.0f, 1.0f, "",
         "Rest der Steiggeschwindigkeit beim Loslassen der Taste (1 = immer volle Höhe)."},
        {"max_fall", "Fallgrenze", &SideRules::maxFall, 5.0f, 60.0f, "m/s", "Schneller fällt niemand."},
        {"coyote_time", "Kojotenzeit", &SideRules::coyoteSeconds, 0.0f, 0.4f, "s", "So lange nach einer Kante geht der Sprung noch."},
        {"jump_buffer", "Sprungpuffer", &SideRules::bufferSeconds, 0.0f, 0.4f, "s",
         "Kurz vor der Landung gedrückt: der Sprung folgt beim Aufkommen."},
        {"abyss", "Abgrund", &SideRules::abyss, -100.0f, 100.0f, "m", "Wer tiefer fällt, ist abgestürzt (Ereignis der Logik)."},
    };
    return fields;
}

const SideCharacter& sideCharacter(uint8_t figure) {
    static constexpr SideCharacter kCharacters[kSideFigures] = {
        {"Mensch", "Ausgewogen", 1.0f, 1.0f, 1.0f, 1.0f},
        {"Elf", "Springt am höchsten", 0.95f, 1.15f, 1.0f, 0.9f},           // 3.6 m instead of 3.1
        {"Orc", "Am schnellsten, springt flach", 1.18f, 0.88f, 1.1f, 1.15f},
        {"Moosling", "Wendig, sinkt langsam", 0.92f, 0.97f, 0.7f, 1.35f},   // glides far
        {"Sprößling", "Flink und leichtfüßig", 1.08f, 1.06f, 0.85f, 1.2f},
    };
    return kCharacters[figure < kSideFigures ? figure : 0];
}

uint8_t figureOf(uint8_t figure, Race race) { return figure < kSideFigures ? figure : (uint8_t)raceFromIndex((int)race); }

std::string playRulesText(const PlayRules& rules) {
    std::string out = std::format("play {}\n", rules.sideView ? "side" : "standard");
    if (!rules.sideView) return out;
    for (const SideField& f : sideFields()) out += std::format("rule {} {}\n", f.key, rules.side.*f.member);
    return out;
}

bool parsePlayRulesLine(const std::vector<std::string>& w, PlayRules& rules) {
    if (w.size() >= 2 && w[0] == "play") {
        rules.sideView = w[1] == "side";
        return true;
    }
    if (w.size() >= 3 && w[0] == "rule") {
        for (const SideField& f : sideFields()) {
            if (w[1] != f.key) continue;
            char* end = nullptr; // strtof instead of from_chars: libc++ (Android) cannot do that for floating-point numbers yet
            const float value = std::strtof(w[2].c_str(), &end);
            if (end != w[2].c_str() && std::isfinite(value)) rules.side.*f.member = std::clamp(value, f.min, f.max);
        }
        return true; // unknown rule of a newer version: skip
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
