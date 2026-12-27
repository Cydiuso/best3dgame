#include "audio/Mixer.h"
#include "core/Text.h"
#include "logic/Project.h"
#include "game/ScreenGraph.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

void selection() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.title 0 0
node 2 screen.music 300 0
value 2 "sound" "Intro"
flow 1 "out" 2
node 3 screen.frame 0 200
node 4 screen.music 300 200
value 4 "sound" "Game"
value 4 "loudness" 1.5
flow 3 "out" 4
node 5 screen.menu 0 400
node 6 screen.music 300 400
value 6 "sound" "Game"
value 6 "loudness" 0.25
value 6 "speed" 1.12
flow 5 "out" 6
node 7 screen.loop 600 200
value 7 "sound" "Wind"
value 7 "loudness" 0.5
flow 4 "out" 7
node 8 screen.sound 900 200
value 8 "sound" "Drop"
value 8 "side" -3
flow 7 "out" 8
node 9 screen.sound 1200 200
value 9 "sound" "Drop"
flow 8 "out" 9
node 10 screen.loop 600 400
value 10 "sound" "Wind"
value 10 "loudness" 0.1
flow 6 "out" 10
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    Ui ui;
    screen.drawTitle({}, overlay, ui);
    check(screen.music().sound == "Intro" && screen.music().loudness == 1, "title track");
    screen.draw({}, overlay);
    check(screen.music().sound == "Game" && screen.music().loudness == 1 && screen.music().speed == 1, "match track, clamped");
    check(screen.loops().size() == 1 && screen.loops()[0].sound == "Wind" && screen.loops()[0].loudness == 0.5f, "loop beside the music");
    check(screen.effects().size() == 2 && screen.effects()[0].side == -1 && screen.effects()[1].side == 0, "two effects in one frame");
    screen.drawMenu({}, overlay, ui);
    check(screen.music().sound == "Game" && screen.music().loudness == 0.25f && screen.music().speed == 1.12f, "menu overrides level and speed");
    check(screen.loops().size() == 1 && screen.loops()[0].loudness == 0.1f, "menu lowers the loop");
    screen.draw({}, overlay);
    check(screen.music().loudness == 1, "match level restored");
    screen.clear();
    check(screen.music().sound.empty() && screen.loops().empty(), "old track and loops forgotten on unload");
}

void language() {
    Project project;
    project.settings.push_back({"Mode", {{"Two players", 1}}});
    project.languages.push_back({"de", {{"Mode", "Modus"}, {"Two players", "Zwei Spieler"}}});
    Rune rune;
    rune.kind = RuneKind::Screen;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.language 0 100
value 2 "code" "de"
node 3 flow.branch 300 0
data 2 "matches" 3 "condition"
flow 1 "out" 3
node 4 screen.music 600 0
value 4 "sound" "Localized"
flow 3 "true" 4
node 5 screen.title 0 400
node 6 screen.setting 300 400
value 6 "setting" "world:Mode"
flow 5 "out" 6
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!rune.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(project.screenStyle(rune));
    Overlay overlay;
    setLanguage("de");
    screen.draw({}, overlay);
    check(screen.music().sound == "Localized", "Language-specific graph branch");
    check(screen.projectText("Mode") == "Modus" && screen.projectText("Two players") == "Zwei Spieler",
          "World setting label and option");
    setLanguage("en");
    screen.draw({}, overlay);
    check(screen.music().sound.empty() && screen.projectText("Mode") == "Mode", "Switch language without reloading");
}

void playback() {
    Mixer mixer;
    auto clip = std::make_shared<SoundBuffer>();
    clip->samples = {0.5f, 0, -0.5f};
    std::weak_ptr<const SoundBuffer> owner = clip;
    const auto id = mixer.play(clip, {.loop = true});
    clip.reset();
    check(!owner.expired(), "pending play keeps the clip alive");
    std::array<float, 8192> out{};
    mixer.render(out.data(), 5);
    check(out[0] > 0 && out[2] == 0 && out[4] < 0 && out[6] == out[0], "all three frames play");
    mixer.setGain(id, .5f);
    mixer.render(out.data(), 2);
    check(out[0] < 0 && out[2] > 0 && !owner.expired(), "level change preserves the loop position");
    mixer.stop(id);
    mixer.render(out.data(), 4096);
    check(owner.expired() && out.back() == 0, "fade releases the clip");

    SoundBuffer single{{.3f}};
    mixer.play(&single, {.pitch = 2.5f, .loop = true});
    mixer.render(out.data(), 5);
    check(out[0] > 0 && out[0] == out[8], "single sample wraps even at high pitch");
}
} // namespace

int main() {
    selection();
    language();
    playback();
    std::puts("Screen music OK");
}
