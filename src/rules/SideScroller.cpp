#include "rules/SideScroller.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <sstream>

#include "core/Text.h"
#include "rules/PlayerMovement.h"
#include "world/Terrain.h"

std::span<const SideField> sideFields() {
    static const SideField fields[] = {
        {"run_speed", trKey("Run speed"), &SideRules::runSpeed, 2.0f, 16.0f, "m/s", trKey("Top speed when running.")},
        {"acceleration", trKey("Acceleration"), &SideRules::groundAccel, 10.0f, 300.0f, "m/s²",
         trKey("On the ground: how fast the run speed is reached. High = direct, low = sluggish as on ice.")},
        {"braking", trKey("Braking"), &SideRules::groundBrake, 10.0f, 300.0f, "m/s²", trKey("When letting go and when turning around.")},
        {"air_control", trKey("Air control"), &SideRules::airControl, 0.0f, 1.0f, "", trKey("Share of the acceleration during a jump (0 = none).")},
        {"jump_height", trKey("Jump height"), &SideRules::jumpHeight, 0.5f, 10.0f, "m", trKey("Height with the key held.")},
        {"jump_duration", trKey("Jump duration"), &SideRules::jumpSeconds, 0.15f, 1.0f, "s", trKey("Time to the apex. Short = snappy, long = floating.")},
        {"fall_gravity", trKey("Fall gravity"), &SideRules::fallGravity, 1.0f, 4.0f, "x", trKey("Factor on gravity when falling.")},
        {"jump_cut", trKey("Jump cut"), &SideRules::jumpCut, 0.0f, 1.0f, "",
         trKey("Rest of the rising speed when the key is released (1 = always full height).")},
        {"max_fall", trKey("Fall limit"), &SideRules::maxFall, 5.0f, 60.0f, "m/s", trKey("Nobody falls faster.")},
        {"coyote_time", trKey("Coyote time"), &SideRules::coyoteSeconds, 0.0f, 0.4f, "s", trKey("For this long after an edge the jump still works.")},
        {"jump_buffer", trKey("Jump buffer"), &SideRules::bufferSeconds, 0.0f, 0.4f, "s",
         trKey("Pressed shortly before landing: the jump follows on touchdown.")},
        {"abyss", trKey("Abyss"), &SideRules::abyss, -100.0f, 100.0f, "m", trKey("Whoever falls deeper has fallen off (event of the logic).")},
    };
    return fields;
}

const SideCharacter& sideCharacter(uint8_t figure) {
    static constexpr SideCharacter kCharacters[kSideFigures] = {
        {trKey("Human"), trKey("Balanced"), 1.0f, 1.0f, 1.0f, 1.0f},
        {trKey("Elf"), trKey("Jumps the highest"), 0.95f, 1.15f, 1.0f, 0.9f},           // 3.6 m instead of 3.1
        {trKey("Orc"), trKey("The fastest, jumps flat"), 1.18f, 0.88f, 1.1f, 1.15f},
        {trKey("Mossling"), trKey("Agile, sinks slowly"), 0.92f, 0.97f, 0.7f, 1.35f},   // glides far
        {trKey("Sprout"), trKey("Nimble and light-footed"), 1.08f, 1.06f, 0.85f, 1.2f},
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
