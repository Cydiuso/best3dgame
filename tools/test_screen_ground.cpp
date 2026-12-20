#include "game/FlatView.h"
#include "game/ScreenGraph.h"
#include "renderer/overlay/Overlay.h"
#include "world/PixelGround.h"

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

LogicGraph graph(std::string text) {
    LogicGraph g;
    std::istringstream input(text);
    std::string line, error;
    while (std::getline(input, line)) {
        const auto words = splitLine(line);
        if (!words.empty() && !g.parseLine(words, error)) check(false, error.c_str());
    }
    return g;
}

void surface() {
    PixelGround ground;
    check(ground.probe(0, 0, 1, 10).height == PixelGround::kNone, "empty map");
    ground.resize(32, 32);
    ground.left = -2;
    ground.bottom = -2;
    for (int c = 0; c < 32; ++c)
        for (int r = 16; r < 32; ++r) ground.setMaterial(c, r, 1);
    ground.setMaterial(15, 15, 1);
    check(ground.probe(0, 1, 0, 1).height == 0, "point on column boundary");
    check(ground.probe(0, 1, 0.2f, 1).height == 0.125f, "whole width");
    check(ground.probe(0, 1, 0.2f, 0.5f).height == PixelGround::kNone, "limited depth");
    check(ground.probe(0, 0, 0.2f, 0).solid, "surface overlap");
    check(!ground.probe(-1e30f, 0, 1, 10).solid, "far outside");
    check(!ground.probe(0, std::numeric_limits<float>::quiet_NaN(), 1, 10).solid, "invalid coordinate");
    check(ground.carve(0, 0, 0.8f) > 0, "carve");
    const auto hole = ground.probe(0, 0, 0.1f, 2);
    check(!hole.solid && hole.height < -0.5f && hole.height > -1, "carved surface");
    ground.uncarveAll();
    check(ground.probe(0, 0, 0.1f, 2).solid, "restored ground");
}

void groundImage() {
    PixelGround ground;
    ground.resize(16, 16);
    ground.materials.push_back({});
    for (int c = 0; c < 16; ++c)
        for (int r = 4; r < 16; ++r) ground.setMaterial(c, r, 1);
    ground.setMaterial(3, 10, 0);
    ScreenSprites sprites;
    FlatGroundLook look;
    auto alpha = [&](int c, int r) { return (*look.update(ground, sprites).rgba)[(r * 16 + c) * 4 + 3]; };
    check(alpha(3, 0) == 0 && alpha(3, 10) == 96 && alpha(8, 8) == 255, "air, natural cave and solid ground");
    check(ground.carve(1, 1, 0.3f) > 0, "carve in image");
    check(alpha(8, 8) == 48 && alpha(3, 10) == 96, "dug area distinct from natural cave");
    ground.uncarveAll();
    check(alpha(8, 8) == 255, "restored image");
    ground.detail = 2;
    const auto& image = look.update(ground, sprites);
    check(image.width == 32 && image.height == 32 && image.rgba->size() == 32 * 32 * 4, "double material resolution");
    const auto before = *image.rgba;
    ground.carve(1, 1, 0.3f);
    look.update(ground, sprites);
    check((*image.rgba)[(17 * 32 + 17) * 4 + 3] == 48, "carve covers full collision pixel");
    ground.uncarveAll();
    check(*look.update(ground, sprites).rgba == before, "restored detailed material");
    std::stringstream saved;
    ground.write(saved);
    PixelGround copy;
    for (std::string line, key; std::getline(saved, line);) {
        std::istringstream input(line);
        input >> key;
        copy.readLine(key, input);
    }
    check(copy.detail == 2 && copy.solid(8, 8) && !copy.solid(3, 10), "detail round trip");
    std::istringstream legacy("0 0 16 16");
    copy.readLine("ground", legacy);
    check(copy.detail == 1, "original scene format");
}

void runes() {
    const auto rules = graph(R"(node 1 event.player_joined 0 0
node 2 player.action_held 0 200
value 2 "name" "Move"
node 3 match.ground_probe 0 400
node 4 flow.branch 300 0
node 5 flow.branch 600 0
flow 1 "out" 4
data 1 "player" 2 "player"
data 2 "held" 4 "condition"
flow 4 "true" 5
data 3 "solid" 5 "condition"
)");
    std::string text;
    rules.appendText(text);
    std::vector<LogicError> errors;
    compileLogic(graph(text), {}, errors);
    check(errors.empty(), "server pins after round trip");

    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.box 300 0
node 3 screen.ground 600 0
value 3 "width" 300
value 3 "height" 200
node 4 screen.box 900 0
node 5 screen.ground 1200 0
flow 1 "out" 2
flow 2 "out" 3
flow 3 "out" 4
flow 4 "out" 5
)");
    ScreenGraph screen;
    screen.load(style);
    ScreenGraph::Frame frame;
    Overlay empty;
    screen.draw(frame, empty);
    check(empty.flats().empty() && empty.quads().size() == 2, "screen with no ground");
    Overlay overlay;
    const std::vector<uint8_t> pixels{15, 30, 60, 255};
    const FlatGroundImage image{&pixels, 1, 1, 10};
    frame.ground = &image;
    frame.scale = 2;
    screen.draw(frame, overlay);
    check(overlay.flats().size() == 1 && overlay.quads().size() == 2, "one layer per screen");
    const FlatLayer& layer = overlay.flats().front();
    check(layer.at == 1 && layer.ground.rgba == &pixels, "ground between screen elements");
    check(layer.viewX == 340 && layer.viewY == 160 && layer.viewW == 600 && layer.viewH == 400, "scaled centre");
    check(layer.quads.size() == 1 && layer.quads[0].flags == (float)FlatLayer::HideWall, "cut out cave walls");
    check(layer.quads[0].fx[3] == 0, "dug areas transparent by default");

    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.ground 300 0
value 2 "dug_tint" "ff0080"
flow 1 "out" 2
)");
    screen.load(style);
    Overlay tinted;
    screen.draw(frame, tinted);
    check(tinted.flats().size() == 1 && tinted.flats()[0].quads.size() == 1, "tinted layer");
    const auto& tint = tinted.flats()[0].quads[0].fx;
    check(tint[0] == 1 && tint[1] == 0 && tint[2] == 128 / 255.0f && tint[3] == 1, "dug area RGB tint");
}

void pointer() {
    ScreenStyle style;
    style.graph = graph(R"(node 1 screen.frame 0 0
node 2 screen.pointer_position 0 200
node 3 screen.button 300 0
value 3 "name" "Board"
value 3 "hit_only" 1
node 4 flow.branch 600 0
node 5 screen.button 900 0
value 5 "name" "Slider"
value 5 "width" 40
value 5 "hit_only" 1
flow 1 "out" 3
data 2 "x" 3 "number"
flow 3 "out" 4
data 2 "available" 4 "condition"
flow 4 "true" 5
data 2 "y" 5 "number"
)");
    ScreenGraph screen;
    screen.load(style);
    ScreenGraph::Frame frame;
    frame.scale = 2;
    frame.clicked = true;
    Overlay overlay;
    screen.draw(frame, overlay);
    check(screen.drawn() == 1 && screen.takePresses().empty(), "absent pointer");
    frame.pointerX = 540;
    frame.pointerY = 344;
    screen.draw(frame, overlay);
    auto presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 270, "scaled horizontal position");
    frame.pointerX = 622;
    screen.draw(frame, overlay);
    presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 172, "topmost hit area and scaled vertical position");
    check(overlay.quads().empty(), "custom controls do not draw default buttons");
}
} // namespace

int main() {
    surface();
    groundImage();
    runes();
    pointer();
    std::puts("Screen ground OK");
}
