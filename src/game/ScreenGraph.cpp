#include "game/ScreenGraph.h"

#include "game/FlatView.h" // flatLooks

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <limits>
#include <cstring>
#include <future>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

#include "core/Log.h"
#include "platform/Clock.h"
#include "game/Bindings.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/Project.h"
#include "ui/ItemIcons.h"
#include "net/Content.h"
#include "renderer/image/ImageFile.h"
#include "renderer/overlay/Overlay.h"
#include "scene/Scene.h"
#include "renderer/passes/HudRenderer.h"
#include "rules/Equipment.h"
#include "ui/Ui.h"
#include "world/PixelGround.h"

namespace {
constexpr int kAtlas = (int)HudRenderer::kSpriteAtlasSize; // usual width of the images of a screen rune (pixels)
// Texts, bars and boxes per frame: a loop that draws without end stops here (the HUD of the package "Standard"
// alone draws about 150 in a busy match: health bars, quick bar, pouch, action bar, lines; a game in 2D whose screen
// rune draws 64 figures in layers with their names more than 600)
constexpr int kMaxDraws = 1600;
constexpr int kMaxModels = 4096; // models in depth in a frame: their own share, so a crowded scene never costs the HUD its parts

void controlBox(Overlay& overlay, float x, float y, float w, float h, float radius,
                uint32_t fill, uint32_t border, float edge) {
    if (radius > 0) {
        overlay.roundedRect(x, y, w, h, radius, fill);
        overlay.roundedRect(x, y, w, h, radius, border, edge);
    } else {
        overlay.rect(x, y, w, h, fill);
        overlay.outline(x, y, w, h, edge, border);
    }
}

// A value from the graph as float: never infinity or NaN into the overlay
float number(double value, double low, double high) {
    return std::isfinite(value) ? (float)std::clamp(value, low, high) : 0.0f;
}

// Where the pixel ground stands on the screen
struct GroundPlace {
    const PixelGround& ground;
    float left, top, w, h; // pixels
    float ppm() const { return w / (ground.right() - ground.left); }
    float screenX(float x) const { return left + (x - ground.left) * ppm(); }
    float screenY(float y) const { return top + (ground.top() - y) * h / (ground.top() - ground.bottom); }
    float worldX(float x) const { return ground.left + (x - left) / ppm(); }
    float worldY(float y) const { return ground.top() - (y - top) * (ground.top() - ground.bottom) / h; }
};

// A light at x, y (m) on the ground of this layer; alongX, alongY (m): a tube of light from there so far
void lightGround(FlatLayer& layer, const GroundPlace& at, float x, float y, float radius, uint32_t rgb, float strength,
                 float alongX = 0, float alongY = 0) {
    const float light[] = {(float)(rgb >> 16) / 255, (float)((rgb >> 8) & 255) / 255, (float)(rgb & 255) / 255};
    const float px = at.screenX(x + alongX / 2), py = at.screenY(y + alongY / 2), r = radius * at.ppm();
    const float halfX = at.screenX(x + alongX) - px, halfY = at.screenY(y + alongY) - py;
    const float wide = r + std::abs(halfX), high = r + std::abs(halfY);
    if (strength <= 0 || r < 1) return;
    // One that reaches nothing of the picture takes no place
    if (px + wide < layer.viewX || px - wide > layer.viewX + layer.viewW || py + high < layer.viewY ||
        py - high > layer.viewY + layer.viewH)
        return;
    layer.addOrJoinLight(px, py, r, light, strength, halfX, halfY);
}

// A fire in this rectangle (flat.frag: fireStrip has the same three numbers). It is cut into upright strips. Each knows
// how high the ground lies at its two edges and whether there is any, so the flames follow a slope and end at a cliff
constexpr int   kFireStrips = 8;
constexpr float kFireFoot = 0.7f;   // share of the height above the foot
constexpr float kFireRange = 0.42f; // how far the ground may rise or fall, as a share of the height above the foot
constexpr size_t kMaxScorches = 64; // burnt places on the pixel ground
constexpr int   kMaxFireLayers = 2; // fires drawn with other things in between: more join the last layer

void drawFire(Overlay& overlay, const ScreenGraph::Frame& f, float left, float top, float w, float h, float strength,
              float time, float seed, float wind, const FlatFilm& film) {
    const float foot = top + h * kFireFoot, range = h * kFireFoot * kFireRange;
    float height[kFireStrips + 1], hold[kFireStrips + 1]; // -1..1 of the range; 0..1
    bool known[kFireStrips + 1];                          // the height was found
    float thinned[kFireStrips + 1];                       // hold, less beside a cliff
    std::fill(std::begin(height), std::end(height), 0.0f);
    std::fill(std::begin(hold), std::end(hold), 1.0f);
    std::fill(std::begin(known), std::end(known), true);
    const FlatLayer* land = f.terrain && !f.terrain->empty() ? overlay.groundFlat() : nullptr;
    if (land) {
        const FlatQuad& q = land->quads.front();
        const GroundPlace at{*f.terrain, q.x, q.y, q.w, q.h};
        const float middle = at.worldY(foot), reach = range / at.ppm();
        for (int i = 0; i <= kFireStrips; ++i) {
            const auto hit = f.terrain->probe(at.worldX(left + w * (float)i / kFireStrips), middle + reach, 0, 2 * reach);
            known[i] = !hit.solid && hit.height != PixelGround::kNone;
            hold[i] = known[i] || hit.solid ? 1.0f : 0.0f; // (it burns in front of a wall, not over a cliff)
            if (known[i]) height[i] = std::clamp((hit.height - middle) / std::max(reach, 0.01f), -1.0f, 1.0f);
        }
        // Where there is none (or a wall) the height of the nearest ground goes on
        for (int i = 1; i <= kFireStrips; ++i)
            if (!known[i] && known[i - 1]) height[i] = height[i - 1], known[i] = true;
        for (int i = kFireStrips - 1; i >= 0; --i)
            if (!known[i] && known[i + 1]) height[i] = height[i + 1], known[i] = true;
    }
    if (std::none_of(std::begin(hold), std::end(hold), [](float h) { return h > 0; })) return; // nothing to burn on
    // It thins out towards a cliff
    for (int i = 0; i <= kFireStrips; ++i) {
        const float beside = std::min(i > 0 ? hold[i - 1] : 1.0f, i < kFireStrips ? hold[i + 1] : 1.0f);
        thinned[i] = hold[i] > 0 && beside <= 0 ? 0.6f : hold[i];
    }
    // Fires in a row share a layer: one draw call
    FlatLayer* layer = overlay.lastFlat();
    auto isFire = [](const FlatLayer& l) { return !l.quads.empty() && l.quads.front().kind == (float)FlatLayer::Fire; };
    auto burns = [&](const FlatLayer& l) { return isFire(l) && l.film == film; };
    if (!layer || !burns(*layer) || layer->at != overlay.quads().size() || !overlay.clippedAsNow(*layer)) {
        if (std::ranges::count_if(overlay.flats(), isFire) < kMaxFireLayers) {
            layer = &overlay.beginFlat(f.left, f.top, f.width, f.height);
            layer->lit = false;
            layer->film = film;
        } else {
            layer = overlay.lastFlatOf((float)FlatLayer::Fire);
            if (!overlay.clippedAsNow(*layer)) return;
        }
    }
    auto byte = [](float share) { return (uint32_t)std::lround(std::clamp(share, 0.0f, 1.0f) * 255); };
    for (int i = 0; i < kFireStrips; ++i) {
        if (!hold[i] && !hold[i + 1]) continue;
        const uint32_t ground = byte(height[i] * 0.5f + 0.5f) << 24 | byte(height[i + 1] * 0.5f + 0.5f) << 16 |
                                byte(thinned[i]) << 8 | byte(thinned[i + 1]);
        const float u0 = (float)i / kFireStrips, u1 = (float)(i + 1) / kFireStrips;
        layer->quads.push_back({left + w * u0, top, w / kFireStrips, h, u0, 0, u1, 1, ground, 0, (float)FlatLayer::Fire, 0,
                                {std::fmod(seed, 64.0f), std::fmod(time, 3600.0f), wind, strength}});
    }
}

// At small HUD scales even a single ultrawide viewport can exceed 4000 units.
// Let backdrops cover the longer axis with room for parallax on either side.
float backdropLimit(const ScreenGraph::Frame& f) {
    return std::max(4000.0f, 2 * std::max(f.width, f.height) / std::max(f.scale, 0.001f));
}

// Top left corner of a box of w x h pixels that sits x, y units from the anchor inside the area the graph draws in
// (the screen, or an area it opened: ScreenLayout)
void place(const ScreenGraph::Frame& f, double anchor, float x, float y, float w, float h, float& left, float& top) {
    const LayoutArea area{.left = f.left, .top = f.top, .width = f.width, .height = f.height, .scale = f.scale};
    const LayoutBox  box = area.place(anchor, x, y, w, h);
    left = box.x, top = box.y;
}

uint32_t withAlpha(uint32_t rgb, float alpha) {
    return rgb << 8 | (uint32_t)std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
}

// A color a quarter of the way to white (a button under the mouse pointer)
uint32_t lighter(uint32_t rgb) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        const uint32_t c = (rgb >> shift) & 0xFF;
        out |= (c + (255 - c) / 4) << shift;
    }
    return out;
}

// The text cut into pieces that fit width (at spaces, a word longer than the line in its middle): the first piece
// after first (the name before it), the others from indent
std::vector<std::string> wrapped(std::string_view text, float first, float indent, float width, float size,
                                 FontStyle style = FontStyle::Regular) {
    std::vector<std::string> pieces;
    float room = width - first;
    while (true) {
        size_t fit = 0;
        for (size_t pos = 0; pos < text.size();) {
            nextCodepoint(text, pos);
            if (Overlay::textWidth(text.substr(0, pos), size, style) > room) break;
            fit = pos;
        }
        if (fit >= text.size()) {
            pieces.emplace_back(text);
            return pieces;
        }
        size_t cut = text.rfind(' ', fit);
        if (cut == std::string_view::npos || cut == 0) cut = std::max<size_t>(fit, 1);
        pieces.emplace_back(text.substr(0, cut));
        text.remove_prefix(cut);
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        if (text.empty()) return pieces;
        room = width - indent;
    }
}
int32_t buttonNumber(double value) {
    return std::isfinite(value) ? (int32_t)std::llround(std::clamp(value, (double)-kMaxButtonNumber, (double)kMaxButtonNumber)) : 0;
}
// The line at a place (from 1) of a list of the frame, "" if there is none
std::string_view lineAt(std::span<const ScreenGraph::Frame::Line> lines, double place) {
    return std::isfinite(place) && place >= 1 && place < (double)lines.size() + 1 ? std::string_view(lines[(size_t)place - 1].text)
                                                                                  : std::string_view();
}

// The text of "Draw text" with its placeholders filled in: "{}" and "{m:ss}" take the numbers in order (the first,
// then the second), and so do "{player}", "{message}" and "{chat}" - the number is the place in that list, the name
// or line stands there, "{figure}" and "{figure_text}" name and description of a figure to choose, "{save}" and
// "{save_played}" name and last play of a saved world (title screen); "{key NAME}" the
// picture of the key of the action NAME of the own character, or of the command NAME of the game ("{key jump}");
// "{button NAME}" that of a certain key (core/InputCode.h anyInputCode); "{setting KEY}" what
// is chosen for a setting of the program ("Draw a setting"); "{field NAME}" what
// was typed into the text field NAME ("Draw a text field" anywhere on the screen, e.g. a name on another page)
// The HUD font covers Latin-1. Keep one code per list entry and convert to UTF-8 only for drawing.
std::string listLetters(const ScreenMsg& values, std::string_view name, double index, double length) {
    std::string line;
    if (!(index >= 1 && index <= kMaxScreenListEntries)) return line;
    const size_t limit = (size_t)number(length, 0, kMaxFieldLetters);
    for (const auto& list : values.lists) {
        if (list.name != name) continue;
        for (size_t j = (size_t)index - 1; j < list.entries.size() && line.size() < limit; ++j) {
            const float c = list.entries[j];
            if (!(c >= 32 && c <= 255) || !isFieldLetter((char32_t)c)) break;
            line.push_back((char)(unsigned char)c);
        }
        break;
    }
    return line;
}

std::string letterText(std::string_view letters) {
    std::string text;
    for (unsigned char c : letters) {
        if (c >= 128) text.push_back((char)(0xC0 | (c >> 6)));
        text.push_back((char)(c < 128 ? c : 0x80 | (c & 63)));
    }
    return text;
}

std::string filled(std::string_view pattern, const double numbers[2], const ScreenGraph::Frame& f,
                   std::span<const std::pair<std::string, std::string>> fields, const ScreenMsg& values) {
    std::string out;
    int used = 0;
    for (size_t pos = 0; pos < pattern.size();) {
        const size_t open = pattern.find('{', pos);
        const size_t close = open == std::string_view::npos ? open : pattern.find('}', open);
        if (close == std::string_view::npos) {
            out += pattern.substr(pos);
            break;
        }
        out += pattern.substr(pos, open - pos);
        const std::string_view what = pattern.substr(open + 1, close - open - 1);
        pos = close + 1;
        if (what.empty() || what == "m:ss") {
            const double value = numbers[std::min(used++, 1)];
            const double shown = std::isfinite(value) ? value : 0.0;
            if (what.empty()) {
                out += numberText(std::round(shown * 10.0) / 10.0);
            } else {
                const long long seconds = (long long)std::ceil(std::clamp(shown, 0.0, 359999.0));
                out += std::format("{}:{:02}", seconds / 60, seconds % 60);
            }
        } else if (what == "player" || what == "message" || what == "chat") {
            const double place = numbers[std::min(used++, 1)];
            out += lineAt(what == "player" ? f.roster : what == "message" ? f.messages : f.chat, place);
        } else if (what == "figure" || what == "figure_text") {
            const double place = numbers[std::min(used++, 1)];
            if (std::isfinite(place) && place >= 1 && place < (double)f.figures.size() + 1) {
                const ScreenGraph::Frame::Figure& who = f.figures[(size_t)place - 1];
                out += what == "figure" ? who.name : who.description;
            }
        } else if (what == "race" || what == "race_text" || what == "side" || what == "side_text") {
            const double place = numbers[std::min(used++, 1)];
            const std::span<const ScreenGraph::Frame::Choice> list = what[0] == 'r' ? f.races : f.sides;
            if (std::isfinite(place) && place >= 1 && place < (double)list.size() + 1) {
                const ScreenGraph::Frame::Choice& c = list[(size_t)place - 1];
                out += what.ends_with("_text") ? c.text : c.name;
            }
        } else if (what == "recipe" || what == "recipe_needs" || what == "recipe_missing") {
            const double place = numbers[std::min(used++, 1)];
            if (std::isfinite(place) && place >= 1 && place < (double)f.recipes.size() + 1) {
                const ScreenGraph::Frame::Recipe& r = f.recipes[(size_t)place - 1];
                out += what == "recipe" ? r.name : what == "recipe_needs" ? r.needs : r.missing;
            }
        } else if (what == "key_section") {
            if (f.keySection >= 0 && f.keySection < (int)f.keySections.size())
                out += tr(bindSectionName((BindSection)f.keySections[(size_t)f.keySection]));
        } else if (what == "key_name" || what == "key_1" || what == "key_2" || what == "key_3") {
            const double place = numbers[std::min(used++, 1)];
            if (f.bindings && std::isfinite(place) && place >= 1 && place < (double)f.keyRows.size() + 1) {
                const size_t index = f.keyRows[(size_t)place - 1];
                const Bindings::Row& row = f.bindings->rows()[index];
                if (what == "key_name") {
                    out += f.bindings->rowName(index);
                } else {
                    const int slot = what[4] - '1';
                    const InputCode code = row.code[(size_t)slot];
                    out += (int)index == f.keyWaitRow && slot == f.keyWaitSlot ? std::string("...")
                           : code ? keyPicture(code, f.padBrand) : std::string("-");
                }
            }
        } else if (what == "save" || what == "save_played") {
            const double place = numbers[std::min(used++, 1)];
            if (std::isfinite(place) && place >= 1 && place < (double)f.saves.size() + 1) {
                const ScreenGraph::Frame::Save& save = f.saves[(size_t)place - 1];
                out += what == "save" ? save.name : save.played.empty() ? std::string("-") : save.played;
            }
        } else if (what == "game" || what == "game_problem") {
            const double place = numbers[std::min(used++, 1)];
            if (std::isfinite(place) && place >= 1 && place < (double)f.games.size() + 1) {
                const ScreenGraph::Frame::FoundGame& game = f.games[(size_t)place - 1];
                out += what == "game" ? game.name : game.problem;
            }
        } else if (what == "friend") {
            const double place = numbers[std::min(used++, 1)];
            if (std::isfinite(place) && place >= 1 && place < (double)f.friends.size() + 1) out += f.friends[(size_t)place - 1].name;
        } else if (what.starts_with("save_letters ") || what.starts_with("remembered_letters ")) {
            // NAME COUNT of a saved world: its place, the first entry; of what this computer remembers: the first entry
            const bool             own = what.front() == 'r';
            const std::string_view rest = what.substr(own ? 19 : 13);
            const size_t space = rest.rfind(' ');
            double count = 0;
            if (space != std::string_view::npos && parseNumberText(rest.substr(space + 1), count) && (own ? (bool)f.remembered : (bool)f.saveValue) &&
                std::isfinite(numbers[0]) && std::isfinite(numbers[1])) {
                const int first = (int)std::clamp(numbers[own ? 0 : 1], 0.0, 1e6);
                std::string letters;
                for (int i = 0; i < (int)std::clamp(count, 0.0, 64.0); ++i) {
                    const double c = own ? f.remembered(rest.substr(0, space), first + i) : f.saveValue((int)numbers[0], rest.substr(0, space), first + i);
                    if (!(c >= 32 && c <= 255) || !isFieldLetter((char32_t)c)) break;
                    letters.push_back((char)(unsigned char)c);
                }
                out += letterText(letters);
            }
        } else if (what.starts_with("key ")) {
            std::string key;
            for (size_t a = 0; a < f.actions.size() && a < f.actionKeys.size(); ++a)
                if (f.actions[a].name == what.substr(4)) key = f.actionKeys[a];
            if (key.empty() && f.bindings) key = f.bindings->labelOf(what.substr(4));
            out += key.empty() ? "-" : key;
        } else if (what.starts_with("button ")) { // a certain key; of two the one of what the player uses: "esc pad-b"
            const bool pad = f.bindings ? f.bindings->padActive() : f.padUsed;
            InputCode  shown = input::kNone;
            for (size_t at = 7; at < what.size();) {
                const size_t end = std::min(what.find(' ', at), what.size());
                const InputCode code = anyInputCode(what.substr(at, end - at));
                if (code && (!shown || (input::isPad(code) == pad && input::isPad(shown) != pad))) shown = code;
                at = end + 1;
            }
            out += shown ? keyPicture(shown, f.padBrand) : std::string(pattern.substr(open, close - open + 1));
        } else if (what.starts_with("setting ")) {
            ScreenSettings::Shown shown;
            if (f.settings && f.settings->settingShown(what.substr(8), shown))
                out += shown.isSwitch ? std::string(shown.on ? tr("On") : tr("Off")) : shown.value;
        } else if (what.starts_with("letters ")) {
            out += letterText(listLetters(values, what.substr(8), numbers[0], numbers[1]));
        } else if (what.starts_with("field ")) {
            for (const auto& [name, text] : fields)
                if (name == what.substr(6)) out += text;
        } else if (what == "world") {
            out += f.world;
        } else if (what == "server") {
            out += f.server;
        } else if (what == "port") {
            out += f.port;
        } else if (what == "address") {
            out += f.address;
        } else if (what == "internet") {
            out += f.internet;
        } else if (what == "network") {
            out += f.network;
        } else if (what == "code") {
            out += f.code;
        } else if (what == "killer") {
            out += f.killer;
        } else if (what == "camp") {
            out += f.camp;
        } else if (what == "build_name") {
            out += f.buildName;
        } else if (what == "build_cost") {
            out += f.buildCost;
        } else if (what == "build_problem") {
            out += f.buildProblem;
        } else if (what == "build_back") {
            out += f.buildBack;
        } else if (what == "target") {
            out += f.aim.name;
        } else if (what == "target_hint") {
            out += f.aim.hint;
        } else { // not a placeholder: as written
            out += pattern.substr(open, close - open + 1);
        }
    }
    return out;
}
} // namespace

void ScreenGraph::clear() {
    bodyUsed_ = false;
    pictureParts_ = 0;
    debris_ = {};
    effects_.clear(), vibrations_.clear();
    edit_.reset();
    submission_.reset();
    sent_.reset();
    abortTold_ = false;
    for (int i = 0; i < 4; ++i) targets_[i].clear(), targetsBefore_[i].clear();
    music_ = {}, speech_ = {};
    loops_.clear();
    vm_ = LogicVm();
    values_ = {};
    valueParts_.clear();
    valuesUpdate_ = -1;
    valueNamesFresh_ = false;
    colors_.clear();
    translations_.clear();
    shown_.clear();
    shownLanguage_ = "?";
    buttonOfText_.clear();
    imageOfText_.clear();
    models_.clear();
    pictures_.clear();
    reliefDebris_.clear();
    strewer_ = {};
    sceneBodies_ = {};
    scene_.reset();
    sprites_ = nullptr;
    chosenFigure_ = shownFigure_ = chosenRace_ = chosenSide_ = std::nullopt;
    ownActions_ = ownBuild_ = ownVitals_ = ownPouch_ = ownAim_ = pointerHidden_ = goesOn_ = false;
    presses_.clear();
    acceptsEnter_ = confirmPending_ = false;
    acceptsEscape_ = cancelPending_ = false;
    commands_.clear();
    settingSteps_.clear();
    keys_ = {};
    hasMenu_ = false;
    look_ = {};
    lastButton_ = 0x2A2118;
    parts_ = placed_ = usual_ = 0;
    menuOpened();
}

void ScreenGraph::load(const ScreenStyle& style, const ScreenSprites* sprites) {
    clear();
    if (!style.empty()) build(style, screenButtonNames(style), sprites);
}

bool ScreenGraph::reload(const ScreenStyle& style, const std::vector<std::string>& buttons) {
    if (style.empty() || !build(style, buttons, sprites_)) return false;
    // What belongs to places of the old program. The page of the menu, the values and the models stay
    for (int i = 0; i < 4; ++i) targets_[i].clear(), targetsBefore_[i].clear();
    edit_.reset();
    presses_.clear();
    music_ = {}, speech_ = {}, effects_.clear(), vibrations_.clear(), loops_.clear(); // (they name texts of the old program; the next picture asks for them again)
    valueNamesFresh_ = false; // (its texts have other numbers now)
    shown_.clear();
    shownLanguage_ = "?";
    abortTold_ = false;
    return true;
}

// The parts of the built-in HUD a screen asks for anywhere (bit = Part): those its nodes and scripts name by a number, all of
// them where the number is only known while it runs
static uint32_t partsNamed(const ScreenStyle& style) {
    constexpr uint32_t kAll = ~0u;
    uint32_t parts = 0;
    for (const LogicNode& node : style.graph.nodes) {
        if (node.type != "screen.show_part" && node.type != "screen.draw_part") continue;
        const bool linked = std::ranges::any_of(style.graph.links, [&](const LogicLink& link) { return !link.exec && link.to == node.id && link.toPin == 0; });
        if (linked || node.values.empty() || !(node.values[0].number >= 0 && node.values[0].number < 32)) return kAll;
        parts |= 1u << (int)node.values[0].number;
    }
    for (const ScriptSet::Source& script : style.scripts.scripts)
        for (const std::string_view name : {"screen.show_part", "screen.draw_part"})
            for (size_t at = script.text.find(name); at != std::string::npos; at = script.text.find(name, at + 1)) {
                const size_t digit = script.text.find_first_not_of(" (", at + name.size());
                if (digit == std::string::npos || script.text[digit] < '0' || script.text[digit] > '9') return kAll;
                parts |= 1u << std::min(std::atoi(script.text.c_str() + digit), 31);
            }
    return parts;
}

// Compiles first: with errors nothing has changed
bool ScreenGraph::build(const ScreenStyle& style, const std::vector<std::string>& buttons, const ScreenSprites* sprites) {
    std::vector<LogicError> errors;
    LogicContext context;
    for (const ItemDef& item : items().items) context.items.emplace_back(item.name, item.id); // "Own items" names one
    if (style.graph.templates)
        for (const TemplateTable::Template& t : style.graph.templates->templates) context.templates.push_back(t.name);
    LogicProgram program = style.scripts.scripts.empty() ? compileLogic(style.graph, context, errors, {}, NodeDomain::Screen)
                                                         : compileScript(style.scripts, style.graph, context, errors, {}, NodeDomain::Screen);
    for (const LogicError& e : errors)
        logInfo("Screen rune \"{}\": error in its graph (node {}): {}", style.name, e.node, plainText(e.text));
    if (!errors.empty()) return false;
    colors_.clear(), buttonOfText_.clear(), imageOfText_.clear();
    logInfo("Screen rune \"{}\": graph with {} nodes, {} scripts -> {} words of bytecode", style.name, style.graph.nodes.size(),
            style.scripts.scripts.size(), program.code.size());
    const auto uses = [&](std::string_view node) {
        return std::ranges::any_of(style.graph.nodes, [&](const LogicNode& n) { return n.type == node; }) ||
               std::ranges::any_of(style.scripts.scripts, [&](const ScriptSet::Source& s) { return s.text.find(node) != std::string::npos; });
    };
    pictureParts_ = (uses("screen.ground_relief") ? PictureGround : 0) | (uses("screen.water") ? PictureSea : 0) |
                    (uses("screen.clouds") ? PictureSky : 0);
    mayShow_ = partsNamed(style);
    fitsWindow_ = style.fitsWindow;
    buttonNames_ = buttons;
    sprites_ = sprites;
    nameTexts(program.texts);
    for (const std::string& name : screenImageNames(style))
        if (sprites && !sprites->find(name)) logInfo("Screen rune \"{}\": the image \"{}\" is missing", style.name, name);
    translations_ = style.translations;
    auto has = [&](LogicEvent event) {
        return std::ranges::any_of(program.entries, [&](const LogicProgram::Entry& e) { return e.event == (uint8_t)event; });
    };
    hasMenu_ = has(LogicEvent::ScreenMenu);
    hasTitle_ = has(LogicEvent::ScreenTitle);
    hasLoading_ = has(LogicEvent::ScreenLoading);
    hasCharacter_ = has(LogicEvent::ScreenCharacter);
    vm_ = LogicVm();
    vm_.load(std::move(program));
    return true;
}

void ScreenGraph::nameTexts(const std::vector<std::string>& texts) {
    for (size_t i = colors_.size(); i < texts.size(); ++i) {
        const std::string& text = texts[i];
        // Colors are typed as "#RRGGBB" or "RRGGBB"
        double value = 0;
        const std::string hex = text.size() == 6 ? "#" + text : text;
        colors_.push_back(hex.size() == 7 && hex[0] == '#' && parseNumberText(hex, value) ? (uint32_t)value & 0xFFFFFFu : 0xFFFFFFu);
        // Which text names which button (the click goes to the server as the number of the name: screenButtonNames)
        const auto it = std::ranges::find(buttonNames_, text);
        buttonOfText_.push_back(it == buttonNames_.end() || buttonNames_.size() > 0xFFFF ? -1 : (int)(it - buttonNames_.begin()));
        // Which text names which image file
        const ScreenSprites::Sprite* sprite = sprites_ ? sprites_->find(text) : nullptr;
        imageOfText_.push_back(sprite ? *sprite : ScreenSprites::Sprite{});
    }
}

void ScreenGraph::setTemplates(const std::shared_ptr<const TemplateTable>& templates) {
    if (!active()) return;
    std::vector<std::string> texts = vm_.program().texts;
    addTemplateTexts(*templates, texts);
    vm_.setTemplates(templates, texts);
    nameTexts(texts);
    valueNamesFresh_ = false;
    shownLanguage_ = "?"; // (the new texts have no translation yet)
    vm_.run(LogicEvent::TemplatesChanged, {}, *this); // (without a frame, like a signal: only variables are set)
}

void ScreenGraph::setValues(const ScreenMsg& msg) {
    // (numbers of updates count on and wrap: "newer" is the shorter way round)
    if (valuesUpdate_ >= 0 && msg.update != 0 && (int16_t)(uint16_t)(msg.update - (uint16_t)valuesUpdate_) < 0) return;
    if (msg.parts > 1) {
        if (!valueParts_.empty() && valueParts_.front().update != msg.update) {
            if ((int16_t)(uint16_t)(msg.update - valueParts_.front().update) < 0) return; // a late part of an older one
            valueParts_.clear();
        }
        if (std::ranges::none_of(valueParts_, [&](const ScreenMsg& m) { return m.part == msg.part; })) valueParts_.push_back(msg);
        if (valueParts_.size() < msg.parts) return;
        if (msg.full) forgetValues();
        for (const ScreenMsg& part : valueParts_) applyValues(part);
        valueParts_.clear();
    } else {
        if (msg.full) forgetValues();
        applyValues(msg);
    }
    valuesUpdate_ = msg.update;
}

// An update with all there is: what it does not name is gone (a new match forgets the values of the players)
void ScreenGraph::forgetValues() {
    values_.values.clear();
    values_.lists.clear();
    valueNamesFresh_ = false;
}

void ScreenGraph::applyValues(const ScreenMsg& msg) {
    for (const ScreenMsg::Value& value : msg.values) {
        const auto it = std::ranges::find(values_.values, value.name, &ScreenMsg::Value::name);
        if (it != values_.values.end()) it->value = value.value;
        else values_.values.push_back(value), valueNamesFresh_ = false;
    }
    for (const ScreenMsg::List& list : msg.lists) {
        auto it = std::ranges::find(values_.lists, list.name, &ScreenMsg::List::name);
        if (it == values_.lists.end()) {
            values_.lists.push_back({.name = list.name});
            it = std::prev(values_.lists.end());
            valueNamesFresh_ = false;
        }
        it->entries.resize(list.size > 0 ? list.size : list.first + list.entries.size());
        for (size_t e = 0; e < list.entries.size() && list.first + e < it->entries.size(); ++e)
            it->entries[list.first + e] = list.entries[e];
    }
}

// A colour of the hour: "RRGGBB", or three of them for night, dusk and day that go over into each other with the daylight
// (0..1, dusk at 0.5). to: sRGB 0..1, the last number 1; left alone where the text has no such colour
static void hourTone(std::string_view text, float daylight, float (&to)[4]) {
    float  tones[3][3] = {};
    size_t count = 0;
    for (size_t at = 0; at < text.size() && count < 3;) {
        if (text[at] == ' ' || text[at] == '#') {
            ++at;
            continue;
        }
        uint32_t value = 0;
        const std::string_view hex = text.substr(at, 6);
        const auto [end, wrong] = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
        if (hex.size() != 6 || wrong != std::errc{} || end != hex.data() + 6) return;
        for (int i = 0; i < 3; ++i) tones[count][i] = (float)((value >> (16 - 8 * i)) & 255) / 255;
        ++count;
        at += 6;
    }
    if (count != 1 && count != 3) return;
    const float dusk = 1 - std::abs(2 * daylight - 1);
    for (int i = 0; i < 3; ++i) {
        const float still = tones[0][i] + (tones[2][i] - tones[0][i]) * daylight;
        to[i] = count == 1 ? tones[0][i] : still + (tones[1][i] - still) * dusk;
    }
    to[3] = 1;
}

void ScreenGraph::findValueNames(std::span<const std::string> texts) {
    valueNamesFresh_ = true;
    valueOfText_.assign(texts.size(), -1);
    listOfText_.assign(texts.size(), -1);
    for (size_t t = 0; t < texts.size(); ++t) {
        for (size_t i = 0; i < values_.values.size(); ++i)
            if (values_.values[i].name == texts[t]) valueOfText_[t] = (int)i;
        for (size_t i = 0; i < values_.lists.size(); ++i)
            if (values_.lists[i].name == texts[t]) listOfText_[t] = (int)i;
    }
}

std::string ScreenGraph::projectText(const std::string& english) const {
    for (const auto& t : translations_)
        if (t.language == currentLanguage() && t.english == english) return t.text;
    return std::string(withoutContext(english));
}

void ScreenGraph::translate(std::span<const std::string> texts) {
    shownLanguage_ = currentLanguage();
    shownWords_ = projectTextsRevision();
    shown_.clear();
    for (const std::string& text : texts) shown_.emplace_back(withoutContext(text));
    for (const ScreenStyle::Translation& t : translations_) {
        if (t.language != shownLanguage_) continue;
        for (size_t i = 0; i < texts.size(); ++i)
            if (texts[i] == t.english) shown_[i] = t.text;
    }
    // What the project says in its own words, also where a rune of a package draws it
    for (size_t i = 0; i < texts.size(); ++i)
        if (const std::string* own = projectWords(texts[i])) shown_[i] = *own;
}

void ScreenGraph::signal(std::string_view name, float value) {
    if (!active()) return;
    const std::vector<std::string>& texts = vm_.program().texts;
    const auto it = std::find(texts.begin(), texts.end(), name);
    const double args[2] = {it == texts.end() ? -2.0 : (double)(it - texts.begin()), value};
    vm_.run(LogicEvent::CameraSignal, args, *this); // (without a frame: only variables are set)
}

void ScreenGraph::draw(const Frame& frame, Overlay& overlay) {
    effects_.clear(), vibrations_.clear();
    padWishes_ = {};
    acceptsEnter_ = acceptsEscape_ = false;
    // A press that began on the field (a shot being charged) does not turn the pointer into a hand on its way
    pressedElsewhere_ = frame.primaryDown && (frame.clicked ? !pointsAtButton_ : pressedElsewhere_);
    pointerHidden_ = pointsAtButton_ = goesOn_ = false;
    music_ = {}, speech_ = {};
    loops_.clear();
    if (!active()) return;
    if (shownLanguage_ != currentLanguage() || shownWords_ != projectTextsRevision()) translate(vm_.program().texts);
    overlay_ = &overlay;
    drawn_ = 0;
    parts_ = placed_ = usual_ = 0;
    ownActions_ = ownBuild_ = ownVitals_ = ownPouch_ = ownAim_ = pointerAsked_ = keysAsked_ = false;
    wakeKeys(frame);
    buttons_.clear(), buttonMarks_.clear(), stepButtons_.clear();
    defaultButton_ = -1;
    things_.clear();
    beginAreas(frame, beginTargets(0, frame));
    drewDebris_ = strewn_ = false;
    modelsShown_ = 0;
    scorched_.clear(), sways_.clear(), skins_ = {};
    groundPicture_.reset();
    const double args[2] = {frame.seconds, frame.time};
    if (edit_) {
        edit_->seen = false;
        if (!frame.pointerAvailable() || frame.typing || frame.editCancel) finishEdit(false);
    }
    vm_.run(LogicEvent::ScreenFrame, args, *this);
    endAreas();
    bodyUsed_ |= scene_ && !scene_->open;
    // The ground in depth did not come after all: the painted one is seen, and must be up to date
    if (FlatLayer* land = overlay.groundFlat(); unpainted_ && land && !land->relief) {
        const FlatGroundImage old = land->ground;
        land->ground = frame.ground(unpainted_->material, unpainted_->mapped, unpainted_->coverBases, scorched_);
        land->ground.fillScale = old.fillScale, land->ground.relief = old.relief, land->ground.blendTiles = old.blendTiles;
    }
    unpainted_.reset();
    if (FlatLayer* land = overlay.groundFlat(); land && land->relief && frame.releaseGround) frame.releaseGround();
    // (once per picture: a second time it would find no kinds of plants and say that nothing is on its way)
    if (scene_ && !strewn_) strewOver(frame);
    hemLamps(frame);
    softenGroundChange(frame);
    if (edit_ && !edit_->seen) finishEdit(frame.clicked || edit_->inList); // (scrolled away: what was typed counts)
    confirmPending_ = cancelPending_ = false;
    moveKeyFocus(frame);
    if (pageAsked_ >= 0) menuPage_ = std::exchange(pageAsked_, -1);
    frame_ = screen_ = nullptr;
    overlay_ = nullptr;
}

void ScreenGraph::hemLamps(const Frame& f) {
    constexpr float kStep = 0.14f, kFree = 0.9f; // m; a lamp may hang at a wall: so far it looks for its room
    const FlatLayer* land = groundPicture_ && groundPicture_->skinned && f.terrain ? overlay_->groundFlat() : nullptr;
    if (!land || land->relief != groundPicture_ || land->quads.empty()) return;
    const FlatQuad&    q = land->quads.front();
    const GroundPlace  at{*f.terrain, q.x, q.y, q.w, q.h};
    groundPicture_->lampReach.resize(land->lights.size());
    std::vector<uint8_t> shutIn(land->lights.size(), 1); // under a roof, with no way up into the open
    for (size_t i = 0; i < land->lights.size(); ++i) {
        const FlatLight& lamp = land->lights[i];
        const float x = at.worldX(lamp.x), y = at.worldY(lamp.y), most = lamp.radius / at.ppm();
        // How far the light gets from px, py (m) towards dx, dy
        const auto free = [&](float px, float py, float dx, float dy) {
            float away = 0;
            while (away < kFree && f.terrain->solidAt(px + dx * away, py + dy * away)) away += kStep;
            while (away < most && !f.terrain->solidAt(px + dx * away, py + dy * away)) away += kStep;
            return away;
        };
        const float halfX = at.worldX(lamp.x + lamp.halfX) - x, halfY = at.worldY(lamp.y + lamp.halfY) - y;
        const float half = std::hypot(halfX, halfY);
        if (half <= 0) {
            for (int way = 0; way < ReliefPicture::kLampWays; ++way) {
                const float angle = ((float)way / ReliefPicture::kLampWays - 0.5f) * 6.2831853f, dx = std::cos(angle), dy = std::sin(angle);
                const float away = free(x, y, dx, dy);
                groundPicture_->lampReach[i][(size_t)way] = away;
                if (dy > 0.5f && away >= most) shutIn[i] = 0;
            }
            continue;
        }
        // A tube: places along it from one end to the other, each to both sides of it (first to its left, seen from the
        // first end: relief.frag)
        constexpr int kAlong = ReliefPicture::kLampWays / 2;
        const float   leftX = -halfY / half, leftY = halfX / half;
        for (int k = 0; k < kAlong; ++k) {
            const float t = 2.0f * (float)k / (kAlong - 1) - 1, px = x + halfX * t, py = y + halfY * t;
            for (int side = 0; side < 2; ++side) {
                const float sign = side == 0 ? 1.0f : -1.0f, away = free(px, py, leftX * sign, leftY * sign);
                groundPicture_->lampReach[i][(size_t)(side * kAlong + k)] = away;
                if (leftY * sign > 0.5f && away >= most) shutIn[i] = 0;
            }
        }
        if (std::abs(halfY) > std::abs(halfX) && free(x + std::abs(halfX), y + std::abs(halfY), 0, 1) >= most) shutIn[i] = 0;
    }
    // The near water got the lights there were when it was drawn: what burns in a room is no mirror image on it, and costs nothing there
    for (FlatLayer& water : overlay_->flatsToChange()) {
        if (!water.shoreLayersBack || water.ground.rgba || water.lights.size() > shutIn.size()) continue;
        size_t i = 0;
        std::erase_if(water.lights, [&](const FlatLight&) { return shutIn[i++] != 0; });
    }
}

void ScreenGraph::strewOver(const Frame& f) {
    strewer_.strewOver(*scene_, f.waitForScene);
    if (scene_->loose.empty() || !f.terrain) return;
    const PixelGround& ground = *f.terrain;
    const float pixel = ground.pixelSize();
    std::vector<ReliefInstance> shown;
    for (const ReliefLoose& part : scene_->loose) {
        ReliefInstance& one = shown.emplace_back();
        one.mesh = part.mesh;
        one.rock = one.ground = true;
        const PieceMotion::Place at = f.pieces ? f.pieces->draw(part.layer) : PieceMotion::Place{};
        one.place[0][3] = (at.right + part.right) * pixel, one.place[1][3] = -(at.down + part.down) * pixel;
        if (sways_.empty()) continue;
        const auto piece = std::ranges::find_if(ground.pieces(), [&](const GroundPiece& p) {
            return std::ranges::any_of(p.layers, [&](const GroundLayer& l) { return l.number == part.layer; });
        });
        const auto sway = piece == ground.pieces().end() ? sways_.end() : std::ranges::find(sways_, piece->slot, &Sway::piece);
        if (sway == sways_.end()) continue;
        // (about the centre of mass of the piece where it is shown)
        const PixelGround::PieceBox box = ground.pieceBox(*piece);
        const Vec3  off = f.pieces ? f.pieces->offset(ground, *piece) : Vec3{};
        const float x = box.x + off.x, y = box.y + off.y, c = std::cos(sway->angle), s = std::sin(sway->angle);
        const float dx = one.place[0][3] - x, dy = one.place[1][3] - y;
        one.place[0][0] = c, one.place[0][1] = s, one.place[1][0] = -s, one.place[1][1] = c;
        one.place[0][3] = x + c * dx + s * dy + sway->right, one.place[1][3] = y - s * dx + c * dy + sway->up;
    }
    // (first of all: they are part of the ground)
    scene_->instances.insert(scene_->instances.begin(), std::make_move_iterator(shown.begin()), std::make_move_iterator(shown.end()));
    scene_->loose.clear();
}

// Another map: until its body and what grows on it are there, the picture of the old one stays; then it goes over into
// the new one. Never the new figures on the old ground
void ScreenGraph::softenGroundChange(const Frame& frame) {
    constexpr double kFade = 0.25; // s
    if (!groundPicture_ || !frame.groundReplacing) return;
    groundChanging_ = frame.groundReplacing() || (groundChanging_ && strewer_.busy());
    if (groundChanging_) groundChanged_ = frame.time;
    groundPicture_->hold = groundChanging_;
    groundPicture_->fade = (float)std::clamp((frame.time - groundChanged_) / kFade, 0.0, 1.0);
}

void ScreenGraph::beginAreas(const Frame& frame, bool goesOn) {
    screen_ = &frame;
    scene_.reset();
    work_ = frame;
    frame_ = &work_;
    uiScale_ = menu_ ? menu_->scale() : 1.0f;
    layout_ = &layouts_[picture_];
    layout_->begin({.width = frame.width, .height = frame.height, .scale = frame.scale},
                   {frame.pointerX, frame.pointerY, frame.primaryDown, frame.clicked, frame.wheel, frame.seconds}, goesOn);
}

void ScreenGraph::endAreas() {
    layout_->restart();
    followArea();
}

void ScreenGraph::logicFlowBegins() {
    if (!frame_) return; // (a signal: nothing is drawn)
    layout_->restart();
    followArea();
}

void ScreenGraph::followArea() {
    const LayoutArea& a = layout_->area();
    work_.left = a.left, work_.top = a.top;
    work_.width = a.width, work_.height = a.height;
    work_.scale = a.scale;
    const bool seen = !a.barred && (!a.clipped || a.clip.holds(screen_->pointerX, screen_->pointerY));
    work_.pointerX = seen ? screen_->pointerX : -1e6f; // (over nothing)
    work_.pointerY = seen ? screen_->pointerY : -1e6f;
    if (a.clipped) overlay_->setClip(a.clip.x, a.clip.y, a.clip.w, a.clip.h);
    else overlay_->noClip();
    if (!menu_) return;
    menu_->setScale(uiScale_ * a.scale / std::max(screen_->scale, 0.001f));
    if (a.clipped) menu_->setClip(a.clip.x, a.clip.y, a.clip.w, a.clip.h);
    else menu_->noClip();
}

// The buttons drawn so far and the one the keys stand on, for a list that scrolls
ScreenLayout::Widgets ScreenGraph::widgets() const {
    if (menu_) return {menu_->nextIndex(), menu_->focused(), menu_->usesKeys()};
    return {(int)buttons_.size(), keyFocus_, byKeys_ && keysShown_};
}

void ScreenGraph::setWidgets(const ScreenLayout::Widgets& before, const ScreenLayout::Widgets& now) {
    if (now.focus == before.focus) return;
    if (menu_) menu_->moveFocus(now.focus);
    else keyFocus_ = now.focus;
}

void ScreenGraph::openArea(LogicFn fn, const double* in, double* out) {
    const ScreenLayout::Widgets before = widgets();
    ScreenLayout::Widgets now = before;
    layout_->open(fn, in, out, vm_.callPlace(), now);
    setWidgets(before, now);
    const LayoutBox& box = layout_->frame();
    if (fn == LogicFn::ScreenArea && (in[9] > 0 || in[11] > 0) && ++drawn_ <= kMaxDraws) {
        auto color = [&](double index) { return index >= 0 && (size_t)index < colors_.size() ? colors_[(size_t)index] : 0xFFFFFFu; };
        const float unit = layout_->frameScale();
        const float radius = number(in[10], 0, 4000) * unit, border = number(in[11], 0, 100) * unit;
        if (in[9] > 0) overlay_->roundedRect(box.x, box.y, box.w, box.h, radius, withAlpha(color(in[8]), number(in[9], 0, 1)));
        if (border > 0) overlay_->roundedRect(box.x, box.y, box.w, box.h, radius, withAlpha(color(in[12]), 1), std::max(1.0f, border));
    }
    note(box.x, box.y, box.w, box.h);
}

int ScreenGraph::nextCell() {
    const ScreenLayout::Widgets before = widgets();
    ScreenLayout::Widgets now = before;
    const int cell = layout_->next(now);
    setWidgets(before, now);
    followArea();
    if (const auto bar = layout_->takeBar()) drawBar(*bar);
    return cell;
}

// The scroll bar of a list, in the colors of the menu: flat, a thin track and the thumb
void ScreenGraph::drawBar(const ScreenLayout::Bar& bar) {
    const auto draw = [&](const LayoutBox& b, uint32_t color) { overlay_->roundedRect(b.x, b.y, b.w, b.h, b.w * 0.5f, color); };
    draw(bar.track, withAlpha(look_.field, 0.9f));
    draw(bar.thumb, withAlpha(bar.hot ? look_.accent : look_.border, 1));
}

bool ScreenGraph::beginTargets(int picture, const Frame& frame) {
    picture_ = picture;
    std::swap(targets_[picture], targetsBefore_[picture]);
    targets_[picture].clear();
    // (a menu that was closed in between: what lay there then is not what the player clicked on)
    const bool goesOn = frame.picture == 0 || frame.picture <= targetsAt_[picture] + 1;
    if (!goesOn) targetsBefore_[picture].clear();
    targetsAt_[picture] = frame.picture;
    return goesOn;
}

// Notes a place to click and says whether a click there belongs to it (see Target)
bool ScreenGraph::takesClick(const Frame& f, double number, float x, float y, float w, float h) {
    const Target target{vm_.callPlace(), number, x, y, w, h};
    targets_[picture_].push_back(target);
    if (layout_->area().barred) return false; // (the click is one on a scroll bar)
    if (!menu_ && !f.clicked) return false; // (a HUD may have very many buttons: only compared when a click asks)
    // (an entry of a list that moved up is known by its number; a number nobody had is that of a control whose number
    // follows the pointer, as a slider or a board has it)
    bool known = false, under = false;
    for (const Target& t : targetsBefore_[picture_]) {
        if (t.node != target.node) continue;
        const bool here = f.pointerX >= t.x && f.pointerX < t.x + t.w && f.pointerY >= t.y && f.pointerY < t.y + t.h;
        if (t.number == number && here) return true;
        known = known || t.number == number;
        under = under || here;
    }
    return under && !known;
}

// Back at the gamepad after mouse or keyboard: the choice shows again with the very picture its button is pressed in, and
// that press counts already. It stands on the button the mouse pointed at last, without one on the default button
void ScreenGraph::wakeKeys(const Frame& f) {
    if (!byKeys_ || !f.padUsed || keysShown_) return;
    keysShown_ = true;
    if (pointedButton_ >= 0 && pointedButton_ < (int)buttons_.size()) keyFocus_ = pointedButton_;
    else if (!keysOfPad_ && defaultButton_ >= 0) keyFocus_ = defaultButton_;
    keysOfPad_ = true;
    pointedButton_ = -1;
}

// Buttons are counted in the order they are drawn. If one has come or gone since the last picture the choice stays on its
// button, which now has another number. Among several of the same name it is the one nearest to where it was
void ScreenGraph::keepChoice() {
    if (chosenButton_.place.index != keyFocus_) return; // (something else was chosen on purpose)
    const auto named = [&](int index) { return index >= 0 && index < (int)buttonMarks_.size() && buttonMarks_[(size_t)index] == chosenButton_.name; };
    if (named(keyFocus_)) return;
    float nearest = std::numeric_limits<float>::max();
    for (const WidgetPlace& b : buttons_) {
        if (!named(b.index)) continue;
        const float away = std::hypot(b.x - chosenButton_.place.x, b.y - chosenButton_.place.y);
        if (away < nearest) nearest = away, keyFocus_ = b.index;
    }
}

// The arrow keys go on to another button of the HUD, for the next picture
void ScreenGraph::moveKeyFocus(const Frame& f) {
    if (!keysAsked_ || !byKeys_) {
        // Switched on: with a gamepad the default button (without one the first) is chosen at once, there is no other
        // way to press one; with a keyboard the first one, and it only shows from the first arrow key on
        byKeys_ = keysAsked_ && !buttons_.empty(); // (nothing to choose from yet: in the next picture)
        keysShown_ = keysOfPad_ = byKeys_ && f.padUsed;
        keyFocus_ = keysShown_ ? std::max(defaultButton_, 0) : 0;
        pointedButton_ = -1;
        keysPointerX_ = f.pointerX, keysPointerY_ = f.pointerY;
        chosenButton_ = {};
        return;
    }
    keepChoice();
    struct Remember { // (however this ends)
        ScreenGraph& screen;
        ~Remember() {
            const size_t at = (size_t)std::max(screen.keyFocus_, 0);
            screen.chosenButton_ = at < screen.buttons_.size() ? ChosenButton{screen.buttonMarks_[at], screen.buttons_[at]} : ChosenButton{};
        }
    } remember{*this};
    const auto known = [&] { return std::ranges::find(buttons_, keyFocus_, &WidgetPlace::index) != buttons_.end(); };
    if (!known()) keyFocus_ = 0; // (another page with fewer buttons)
    // The mouse takes over. Not under a menu, where there is no pointer (the choice is still there afterwards), and not
    // while the gamepad is what the player uses (a table that shakes)
    if (f.pointerX >= 0 && f.pointerY >= 0) {
        const bool moved = f.pointerX != keysPointerX_ || f.pointerY != keysPointerY_;
        if (!f.padUsed && (f.clicked || moved)) keysShown_ = keysOfPad_ = false;
        keysPointerX_ = f.pointerX, keysPointerY_ = f.pointerY;
    }
    if (buttons_.empty() || edit_ || (f.arrowX == 0 && f.arrowY == 0 && f.tab == 0)) return;
    if (!std::exchange(keysShown_, true)) return; // the first press only shows where they are
    if (f.tab == 0 && f.arrowX != 0 && std::ranges::find(stepButtons_, keyFocus_) != stepButtons_.end()) return;
    const int count = (int)buttons_.size(), order = f.tab != 0 ? f.tab : f.arrowY;
    if (const int to = f.tab == 0 ? widgetBeside(buttons_, keyFocus_, f.arrowX, f.arrowX != 0 ? 0 : f.arrowY) : -1; to >= 0)
        keyFocus_ = to;
    else if (!f.arrowHeld && (f.tab != 0 || f.arrowX == 0)) // nothing further that way: on in the order of drawing
        keyFocus_ = ((keyFocus_ + order) % count + count) % count;
}

// How long the field of a submitted line waits for the rules to answer before it shows the old text again (s)
constexpr double kAnswerSeconds = 1.5;

void ScreenGraph::finishEdit(bool submit) {
    if (submit && edit_ && edit_->line.letters != edit_->original) {
        sent_ = Sent{edit_->line, edit_->original, (frame_ ? frame_->time : 0) + kAnswerSeconds};
        submission_ = std::move(edit_->line);
    }
    edit_.reset();
}

void ScreenGraph::editField(const double* in, double* out, std::span<const std::string> texts) {
    out[0] = out[1] = 0;
    if (menu_ || ++drawn_ > kMaxDraws || !(in[0] >= 0 && in[0] < (double)buttonOfText_.size()) ||
        !(in[2] >= 0 && in[2] < (double)texts.size())) return;
    const int field = buttonOfText_[(size_t)in[0]];
    if (field < 0) return;
    const int32_t id = buttonNumber(in[1]);
    const auto limit = (size_t)number(in[4], 1, kMaxFieldLetters);
    const Frame& f = *frame_;
    const float w = number(in[7], 1, 4000) * f.scale, h = number(in[8], 1, 4000) * f.scale;
    float x, y;
    place(f, in[9], number(in[5], -4000, 4000), number(in[6], -4000, 4000), w, h, x, y);
    const bool over = f.mouseUsed && f.pointerX >= x && f.pointerX < x+w && f.pointerY >= y && f.pointerY < y+h;
    std::string saved = listLetters(values_, texts[(size_t)in[2]], in[3], (double)limit);
    if (sent_ && sent_->line.field == field && sent_->line.number == id) {
        if (saved == sent_->before && f.time < sent_->until) saved = sent_->line.letters;
        else sent_.reset(); // answered, or refused
    }
    bool focus = edit_ && edit_->line.field == field && edit_->line.number == id;
    const bool ownClick = takesClick(f, id, x, y, w, h);
    // One of the things the arrow keys and a gamepad choose, like a button: Enter begins to write, once more ends it
    const int index = (int)buttons_.size();
    buttons_.push_back({x, y, w, h, index});
    buttonMarks_.push_back({vm_.callPlace(), (double)id});
    const bool chosen = byKeys_ && keysShown_ && keyFocus_ == index;
    if (chosen || focus) acceptsEnter_ = true;
    if (focus) acceptsEscape_ = true;
    const bool confirmed = chosen && !focus && std::exchange(confirmPending_, false);
    if (((f.clicked && over && ownClick) || confirmed) && !focus && !f.typing && screen_->pointerAvailable()) {
        finishEdit(true);
        edit_ = Edit{{(uint16_t)field, id, saved}, saved};
        focus = true;
        keyFocus_ = index;
    } else if (focus) {
        auto& line = edit_->line.letters;
        if (f.editAll) edit_->selected = true;
        if ((f.editCopy || f.editCut) && !line.empty()) copy_ = letterText(line); // (nothing selected: all of it)
        if (f.editCut) line.clear();
        if (f.editBack && !line.empty()) {
            if (edit_->selected || f.editClear) line.clear();
            else line.pop_back();
            edit_->selected = false;
        }
        for (size_t pos = 0; pos < f.typed.size();) {
            const auto c = nextCodepoint(f.typed, pos);
            if (!isFieldLetter(c)) continue;
            if (std::exchange(edit_->selected, false)) line.clear();
            if (line.size() < limit) line.push_back((char)c);
        }
        if (f.editEnter || (f.clicked && !over)) {
            finishEdit(true);
            focus = false;
            if (sent_ && sent_->line.field == field && sent_->line.number == id) saved = sent_->line.letters;
        } else if (f.clicked) edit_->selected = false;
    }
    if (focus) edit_->seen = true, edit_->inList = layout_->area().clipped;
    out[0] = focus;
    out[1] = chosen;
    const std::string text = letterText(focus ? edit_->line.letters : saved);
    const float pad = 12 * f.scale, room = std::max(1.0f, w - 2*pad);
    const float size = std::min(number(in[10], 0.4, 6) * f.scale,
                                room / std::max(1.0f, Overlay::textWidth(text, 1, FontStyle::Bold)));
    const float width = Overlay::textWidth(text, size, FontStyle::Bold), line = Overlay::lineHeight(size);
    const float top = y + (h-line)/2;
    const float radius = number(in[11], 0, 4000) * f.scale;
    controlBox(*overlay_, x, y, w, h, radius, withAlpha(look_.field, .98f),
               withAlpha(focus || over || chosen ? look_.accent : look_.border, 1), std::max(1.0f, 2 * f.scale));
    if (focus && edit_->selected) overlay_->rect(x+pad, top, width, line, withAlpha(look_.accent, .4f));
    overlay_->text(x+pad, top, text, withAlpha(look_.text, 1), size, true, FontStyle::Bold);
    if (focus && std::fmod(f.time, 1.0) < .65)
        overlay_->rect(x+pad+width, top, std::max(1.0f, 2*f.scale), line, withAlpha(look_.accent, 1));
    note(x, y, w, h);
}

void ScreenGraph::drawMenu(const Frame& frame, Overlay& overlay, Ui& ui) {
    if (hasMenu_) runMenu(LogicEvent::ScreenMenu, frame, overlay, ui);
}

void ScreenGraph::drawTitle(const Frame& frame, Overlay& overlay, Ui& ui) {
    music_ = {}, speech_ = {};
    loops_.clear();
    if (!hasTitle_) return;
    things_.clear(); // (the title stands alone: no draw() before it)
    parts_ = placed_ = usual_ = 0;
    runMenu(LogicEvent::ScreenTitle, frame, overlay, ui);
}

void ScreenGraph::drawLoading(const Frame& frame, Overlay& overlay, Ui& ui, float share, bool joining) {
    if (!hasLoading_) return;
    things_.clear(); // (as the title: nothing was drawn before it)
    parts_ = placed_ = usual_ = 0;
    runMenu(LogicEvent::ScreenLoading, frame, overlay, ui, share, joining);
}

void ScreenGraph::drawCharacter(const Frame& frame, Overlay& overlay, Ui& ui) {
    if (hasCharacter_) runMenu(LogicEvent::ScreenCharacter, frame, overlay, ui);
}

std::string& ScreenGraph::field(std::string_view name) {
    for (auto& [key, value] : fields_)
        if (key == name) return value;
    return fields_.emplace_back(std::string(name), std::string()).second;
}

void ScreenGraph::runMenu(LogicEvent event, const Frame& frame, Overlay& overlay, Ui& ui, double third, double fourth) {
    if (shownLanguage_ != currentLanguage() || shownWords_ != projectTextsRevision()) translate(vm_.program().texts);
    drawn_ = 0; // (its own share of kMaxDraws, after that of the screen)
    const UiTheme before = ui.theme();
    overlay_ = &overlay;
    menu_ = &ui;
    ui.arrowsByPlace();
    beginAreas(frame, beginTargets(event == LogicEvent::ScreenMenu ? 1 : event == LogicEvent::ScreenCharacter ? 3 : 2, frame));
    const double args[4] = {frame.seconds, frame.time, third, fourth};
    vm_.run(event, args, *this);
    endAreas();
    if (pageAsked_ >= 0) menuPage_ = std::exchange(pageAsked_, -1);
    menu_ = nullptr;
    frame_ = screen_ = nullptr;
    overlay_ = nullptr;
    ui.setTheme(before);
}

UiTheme ScreenGraph::pageTheme() const { return themeFor(lastButton_); }

// The colors of the menu as the theme of the interface: what the rune does not name follows from what it names
UiTheme ScreenGraph::themeFor(uint32_t button) const {
    // A color between two (t = 0: a, 1: b), per channel
    auto mix = [](uint32_t a, uint32_t b, float t) {
        uint32_t out = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const float ca = (float)((a >> shift) & 0xFF), cb = (float)((b >> shift) & 0xFF);
            out |= (uint32_t)std::lround(ca + (cb - ca) * t) << shift;
        }
        return out;
    };
    UiTheme theme;
    theme.radius = look_.radius;
    theme.text = withAlpha(look_.text, 1.0f);
    theme.textDim = withAlpha(mix(look_.text, look_.field, 0.3f), 1.0f);
    theme.accent = withAlpha(look_.accent, 1.0f);
    theme.onAccent = withAlpha(mix(look_.field, 0x000000u, 0.3f), 1.0f);
    theme.button = withAlpha(button, 0.95f);
    theme.buttonHot = withAlpha(lighter(button), 0.97f);
    theme.field = withAlpha(look_.field, 0.94f);
    theme.fieldBorder = withAlpha(look_.border, 1.0f);
    theme.fieldBorderFocus = theme.accent;
    theme.rowHot = withAlpha(look_.accent, 0.08f);
    theme.stepDot = withAlpha(mix(look_.border, look_.text, 0.25f), 1.0f);
    theme.arrowBox = withAlpha(mix(look_.border, look_.text, 0.15f), 1.0f);
    return theme;
}

void ScreenGraph::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    if (fn == LogicFn::Random) {
        out[0] = in[0] + (in[1] - in[0]) * rng_.uniform();
        return;
    }
    if (fn == LogicFn::ScreenImageFrame) { // image, state, time -> frame (from 1)
        out[0] = 1;
        if (in[0] < 0 || (size_t)in[0] >= imageOfText_.size() || in[1] < 0 || (size_t)in[1] >= texts.size()) return;
        if (const PictureState* state = imageOfText_[(size_t)in[0]].cells.find(texts[(size_t)in[1]]))
            out[0] = state->cellAt(std::isfinite(in[2]) ? (float)in[2] : 0.0f) + 1;
        return;
    }
    if (fn == LogicFn::ScreenValue || fn == LogicFn::ScreenEntry) { // also while a signal runs
        out[0] = 0;
        if (in[0] < 0 || (size_t)in[0] >= texts.size()) return;
        if (!valueNamesFresh_ || valueOfText_.size() != texts.size()) findValueNames(texts);
        if (fn == LogicFn::ScreenValue) {
            if (const int value = valueOfText_[(size_t)in[0]]; value >= 0) out[0] = values_.values[(size_t)value].value;
        } else if (const int list = listOfText_[(size_t)in[0]]; list >= 0 && std::isfinite(in[1]) && in[1] >= 1) {
            const std::vector<float>& entries = values_.lists[(size_t)list].entries; // counted from 1
            if (in[1] < (double)entries.size() + 1) out[0] = entries[(size_t)in[1] - 1];
        }
        return;
    }
    // What an entry of the menu does: the game carries it out after the graph (takeCommands)
    switch (fn) {
    case LogicFn::ScreenOpenMenu: commands_.push_back(Command::OpenMenu); return;
    case LogicFn::ScreenPointer:
        pointerAsked_ = true;
        if (frame_ && !menu_) pointerHidden_ = in[0] != 0 && screen_->pointerAvailable();
        return;
    case LogicFn::ScreenButtonKeys: keysAsked_ = !menu_; return;
    case LogicFn::ScreenGroundLoading:
        out[0] = frame_ && frame_->groundLoading;
        out[1] = out[0] != 0 ? frame_->groundShare : 1;
        return;
    case LogicFn::ScreenNoPause: goesOn_ = goesOn_ || !menu_; return;
    case LogicFn::ScreenCloseMenu: commands_.push_back(Command::CloseMenu); return;
    // (from the next picture on: the page drawn after this one in the same run would get the same click - a button
    // of it at the place of the one just clicked would be pressed too)
    case LogicFn::ScreenShowMenuPage: pageAsked_ = std::isfinite(in[0]) ? (int)std::clamp(std::lround(in[0]), 0L, 99L) : 0; return;
    case LogicFn::ScreenMenuPage: out[0] = frame_ && frame_->behindPage ? -1 : menuPage_; return;
    case LogicFn::ScreenStartWorld: // name, others can join, a new one
        start_ = Start{in[0] >= 0 && (size_t)in[0] < texts.size() ? texts[(size_t)in[0]] : std::string(), in[1] != 0,
                       in[2] != 0};
        return;
    case LogicFn::ScreenContinueWorld: // place, others can join
        if (frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->saves.size() + 1)
            start_ = Start{frame_->saves[(size_t)in[0] - 1].name, in[1] != 0};
        return;
    case LogicFn::ScreenTitleCamera: // x, y, z, yaw, pitch
        if (std::isfinite(in[0]) && std::isfinite(in[1]) && std::isfinite(in[2]) && std::isfinite(in[3]) &&
            std::isfinite(in[4]))
            titleCamera_ = TitleCamera{(float)in[0], (float)in[1], (float)in[2], (float)in[3], (float)in[4]};
        return;
    case LogicFn::ScreenDeleteWorld: // place
        if (frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->saves.size() + 1)
            deleteWorld_ = frame_->saves[(size_t)in[0] - 1].name;
        return;
    case LogicFn::ScreenJoinServer: // the text field with the address
        if (in[0] >= 0 && (size_t)in[0] < texts.size()) join_ = field(texts[(size_t)in[0]]);
        return;
    case LogicFn::ScreenNetworkGames:
        gamesAsked_ = true;
        out[0] = (double)(frame_ ? frame_->games.size() : 0);
        return;
    case LogicFn::ScreenNetworkGame: { // place
        const bool exists = frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->games.size() + 1;
        const Frame::FoundGame game = exists ? frame_->games[(size_t)in[0] - 1] : Frame::FoundGame{};
        out[0] = exists, out[1] = game.players, out[2] = game.maxPlayers, out[3] = game.hosted;
        for (size_t i = 0; i < game.info.size(); ++i) out[4 + i] = game.info[i];
        out[8] = exists && game.problem.empty();
        return;
    }
    case LogicFn::ScreenJoinGame: // place
        if (frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->games.size() + 1 &&
            frame_->games[(size_t)in[0] - 1].problem.empty())
            join_ = frame_->games[(size_t)in[0] - 1].address;
        return;
    case LogicFn::ScreenFriends:
        friendsAsked_ = true;
        out[0] = frame_ && frame_->friendsKnown;
        out[1] = frame_ ? (double)frame_->friends.size() : 0;
        out[2] = frame_ && frame_->canInvite;
        return;
    case LogicFn::ScreenFriend: { // place
        const bool exists = frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->friends.size() + 1;
        out[0] = exists;
        out[1] = exists && frame_->friends[(size_t)in[0] - 1].playing;
        out[2] = exists && frame_->friends[(size_t)in[0] - 1].invited;
        return;
    }
    case LogicFn::ScreenInviteFriend: // place
        if (frame_ && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)frame_->friends.size() + 1) invite_ = (int)in[0];
        return;
    case LogicFn::ScreenSaveValue: // place, name of a variable, entry
        out[0] = 0;
        if (frame_ && frame_->saveValue && std::isfinite(in[0]) && std::isfinite(in[2]) && in[1] >= 0 && (size_t)in[1] < texts.size())
            out[0] = frame_->saveValue((int)std::clamp(in[0], 0.0, 1e6), texts[(size_t)in[1]], (int)std::clamp(in[2], 0.0, 1e6));
        return;
    case LogicFn::ScreenRemembered: // name, entry
        out[0] = 0;
        if (frame_ && frame_->remembered && std::isfinite(in[1]) && in[0] >= 0 && (size_t)in[0] < texts.size())
            out[0] = frame_->remembered(texts[(size_t)in[0]], (int)std::clamp(in[1], 0.0, 1e6));
        return;
    case LogicFn::ScreenRemember: // name, entry, value
        if (frame_ && frame_->remember && std::isfinite(in[1]) && in[0] >= 0 && (size_t)in[0] < texts.size())
            frame_->remember(texts[(size_t)in[0]], (int)std::clamp(in[1], 0.0, 1e6), in[2]);
        return;
    case LogicFn::ScreenDate: {
        const LocalTime now = localTime();
        const int       parts[] = {now.year, now.month, now.day, now.hour, now.minute};
        for (int i = 0; i < 5; ++i) out[i] = parts[i];
        return;
    }
    case LogicFn::ScreenCopy: // text
        if (frame_ && in[0] >= 0 && (size_t)in[0] < texts.size()) {
            const double whole[2] = {1, kMaxFieldLetters}; // ("{letters NAME}": the whole line)
            copy_ = keyWords(filled(shown_[(size_t)in[0]], whole, *frame_, fields_, values_));
        }
        return;
    case LogicFn::ScreenLeave: commands_.push_back(Command::Leave); return;
    case LogicFn::ScreenQuit: commands_.push_back(Command::Quit); return;
    case LogicFn::ScreenOpenPage: // page: 1 all options, 3 character, 4 debug panel, 5 key bindings (2: once the
        switch (std::isfinite(in[0]) ? std::lround(in[0]) : 0L) { // connection - a project draws it itself now)
        case 1: commands_.push_back(Command::Options); break;
        case 3: commands_.push_back(Command::Character); break;
        case 4: commands_.push_back(Command::DebugPanel); break;
        case 5: commands_.push_back(Command::Controls); break;
        default: break;
        }
        return;
    default: break;
    }
    if (!frame_ || shown_.size() != texts.size()) return; // (only draw() and drawMenu() draw: they made the texts)
    const Frame& f = *frame_;
    auto color = [&](double index) { return index >= 0 && (size_t)index < colors_.size() ? colors_[(size_t)index] : 0xFFFFFFu; };
    auto sendButton = [&] {
        // Button events: only one per frame (the last button drawn lies on top), only a button with a name the server knows
        const int button = in[0] >= 0 && (size_t)in[0] < buttonOfText_.size() ? buttonOfText_[(size_t)in[0]] : -1;
        if (button >= 0) {
            presses_.assign(1, {(uint16_t)button, buttonNumber(in[1])});
        }
    };
    switch (fn) {
    case LogicFn::ScreenArea:
    case LogicFn::ScreenStrip:
    case LogicFn::ScreenGrid: openArea(fn, in, out); break;
    case LogicFn::ScreenLayoutNext: out[0] = nextCell(); break;
    case LogicFn::ScreenAreaSize:
        out[0] = f.width / f.scale;
        out[1] = f.height / f.scale;
        break;
    case LogicFn::ScreenSendButton:
        if (!menu_) sendButton();
        break;
    case LogicFn::ScreenSendText: { // name, number, text, two numbers for its placeholders
        const int field = in[0] >= 0 && (size_t)in[0] < buttonOfText_.size() ? buttonOfText_[(size_t)in[0]] : -1;
        if (menu_ || field < 0 || submission_ || !(in[2] >= 0 && (size_t)in[2] < texts.size())) break;
        const double numbers[2] = {in[3], in[4]};
        std::string letters; // one byte per letter (Latin-1), as a field sends them
        const std::string text = keyWords(filled(shown_[(size_t)in[2]], numbers, f, fields_, values_));
        for (size_t pos = 0; pos < text.size() && letters.size() < kMaxFieldLetters;)
            if (const char32_t c = nextCodepoint(text, pos); isFieldLetter(c)) letters.push_back((char)(unsigned char)c);
        submission_ = Submission{(uint16_t)field, buttonNumber(in[1]), std::move(letters)};
        break;
    }
    case LogicFn::ScreenHealth:
        out[0] = f.health;
        out[1] = f.maxHealth;
        out[2] = std::clamp((double)f.health / (double)std::max(f.maxHealth, 1), 0.0, 1.0);
        break;
    case LogicFn::ScreenStamina: out[0] = f.stamina; break;
    case LogicFn::OwnActionHeld: {
        out[0] = 0;
        const std::string_view name = in[0] >= 0 && (size_t)in[0] < texts.size() ? std::string_view(texts[(size_t)in[0]]) : "";
        for (size_t a = 0; a < f.actions.size(); ++a)
            if (f.actions[a].name == name) out[0] = (f.actionsHeld >> a) & 1;
        break;
    }
    case LogicFn::OwnMotion:
        out[0] = f.speed;
        out[1] = f.forward;
        out[2] = f.onGround ? 1 : 0;
        break;
    case LogicFn::OwnPower: out[0] = in[0] >= 1 && in[0] <= 8 ? (f.powers >> ((int)in[0] - 1)) & 1 : 0; break;
    case LogicFn::ScreenMatch:
        out[0] = f.secondsLeft;
        out[1] = f.enemies;
        out[2] = f.won ? 1 : 0;
        out[3] = f.lost ? 1 : 0;
        break;
    case LogicFn::ScreenItemCount: out[0] = f.inventory && findItem((ItemId)in[0]) ? countItem(*f.inventory, (ItemId)in[0]) : 0; break;
    case LogicFn::ScreenHoldsItem:
        out[0] = f.inventory && findItem((ItemId)in[0]) && f.inventory->slots[kSlotTool] == (ItemId)in[0] ? 1 : 0;
        break;
    case LogicFn::ScreenSession:
        out[0] = f.online ? 1 : 0;
        out[1] = f.hosting ? 1 : 0;
        out[2] = f.players;
        out[3] = f.pingMs;
        out[4] = f.paused ? 1 : 0;
        break;
    case LogicFn::ScreenDefeat:
        out[0] = f.defeated ? 1 : 0;
        out[1] = f.reviveSeconds;
        out[2] = f.defeatedFor;
        out[3] = std::min(f.backFor, 1e6f);
        out[4] = f.reviveWhere;
        out[5] = f.killer.empty() ? 0 : 1;
        break;
    case LogicFn::ScreenLines:
        out[0] = (double)f.roster.size();
        out[1] = (double)f.messages.size();
        out[2] = (double)f.chat.size();
        out[3] = f.playerList ? 1 : 0;
        out[4] = f.typing ? 1 : 0;
        out[5] = f.messagesBottom;
        break;
    case LogicFn::ScreenDrawLine: // list, place, x, y, anchor, width, size -> height, shown
        out[0] = out[1] = 0;
        if (++drawn_ <= kMaxDraws) drawLine(f, in, out);
        break;
    case LogicFn::ScreenPlayer: {
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.roster.size() + 1;
        const Frame::Line* p = there ? &f.roster[(size_t)in[0] - 1] : nullptr;
        out[0] = p ? 1 : 0;
        out[1] = p && p->me ? 1 : 0;
        out[2] = p && p->computer ? 1 : 0;
        out[3] = p ? p->color % kPlayerColorCount + 1 : 0;
        out[4] = p ? p->id : -1;
        break;
    }
    case LogicFn::ScreenSaves: out[0] = (double)f.saves.size(); break;
    case LogicFn::ScreenKeys: {
        keys_.shown = true; // (the place that waits keeps waiting while a rune draws the page)
        bool clash = false;
        for (const size_t row : f.keyRows)
            for (int slot = 0; slot < kBindSlots && f.bindings; ++slot)
                if (((int)row != f.keyWaitRow || slot != f.keyWaitSlot) && f.bindings->clashes(row, slot))
                    clash = true;
        out[0] = (double)f.keySections.size();
        out[1] = f.keySections.empty() ? 0 : f.keySection + 1;
        out[2] = (double)f.keyRows.size();
        out[3] = f.keyWaitRow >= 0 ? f.keyWaitSlot + 1 : 0;
        out[4] = clash ? 1 : 0;
        out[5] = !f.bindings || f.bindings->allStandard() ? 1 : 0;
        break;
    }
    case LogicFn::ScreenKeyRow: {
        const bool there = f.bindings && std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.keyRows.size() + 1;
        out[0] = there ? 1 : 0;
        for (int slot = 0; slot < kBindSlots; ++slot) {
            const size_t row = there ? f.keyRows[(size_t)in[0] - 1] : 0;
            out[1 + slot] = there && ((int)row != f.keyWaitRow || slot != f.keyWaitSlot) &&
                            f.bindings->clashes(row, slot) ? 1 : 0;
        }
        break;
    }
    case LogicFn::ScreenKeyChange:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.keyRows.size() + 1 && std::isfinite(in[1]) &&
            in[1] >= 1 && in[1] < kBindSlots + 1)
            keys_.change = std::pair{f.keyRows[(size_t)in[0] - 1], (int)in[1] - 1};
        break;
    case LogicFn::ScreenKeySection:
        if (std::isfinite(in[0])) keys_.step = in[0] > 0 ? 1 : in[0] < 0 ? -1 : 0;
        break;
    case LogicFn::ScreenKeysStandard: keys_.standard = true; break;
    case LogicFn::ScreenSave: {
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.saves.size() + 1;
        out[0] = there ? 1 : 0;
        out[1] = there ? f.saves[(size_t)in[0] - 1].players : 0;
        out[2] = there && f.saves[(size_t)in[0] - 1].copy;
        break;
    }
    case LogicFn::ScreenFigures:
        out[0] = f.choosing ? 1 : 0;
        out[1] = (double)f.figures.size();
        out[2] = f.figureShown;
        out[3] = f.figureOwn;
        out[4] = f.choosingVehicles ? 1 : 0;
        break;
    case LogicFn::ScreenActions:
        ownActions_ = true;
        out[0] = f.gatherLook;
        out[1] = f.craftLook;
        out[2] = f.buildLook;
        out[3] = f.pouchLeft > 0 ? f.pouchLeft : screen_->width;
        break;
    case LogicFn::ScreenAim:
        ownAim_ = true;
        out[0] = f.aim.shown ? 1 : 0;
        out[1] = f.aim.kind;
        out[2] = f.aim.share;
        out[3] = f.aim.problem ? 1 : 0;
        out[4] = f.aim.hit ? 1 : 0;
        out[5] = f.aim.tree ? 1 : 0;
        break;
    case LogicFn::ScreenAimDoing: // (the cross stays the game's: only "Target ahead" takes it over)
        out[0] = f.aim.shown ? f.aim.doing : 0;
        out[1] = f.aim.count;
        out[2] = f.aim.of;
        break;
    case LogicFn::ScreenVitals:
        ownVitals_ = true;
        out[0] = f.vitals ? 1 : 0;
        out[1] = f.quickBar ? 1 : 0;
        out[2] = f.healthX;
        out[3] = f.healthY;
        out[4] = f.healthWidth;
        out[5] = f.staminaY;
        break;
    case LogicFn::ScreenQuickSlot: { // place (0 = the hand) -> item, count, x, y, size
        const bool there = std::isfinite(in[0]) && in[0] >= 0 && in[0] < (double)f.slots.size();
        const Frame::Slot* s = there ? &f.slots[(size_t)in[0]] : nullptr;
        out[0] = s ? s->item : 0;
        out[1] = s ? s->count : 0;
        out[2] = s ? s->x : 0;
        out[3] = s ? s->y : 0;
        out[4] = s ? f.slotSize : 0;
        break;
    }
    case LogicFn::ScreenPouch:
        ownPouch_ = true;
        out[0] = (double)f.pouch.size();
        out[1] = f.pouchX;
        out[2] = f.pouchY;
        out[3] = f.pouchWidth;
        out[4] = f.pouchHeight;
        break;
    case LogicFn::ScreenPouchSlot: { // place (from 1) -> item, amount, x, y, text x, text y
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.pouch.size() + 1;
        const size_t at = there ? (size_t)in[0] - 1 : 0;
        out[0] = there ? f.pouch[at].item : 0;
        out[1] = there ? f.pouch[at].count : 0;
        out[2] = there ? f.pouch[at].x : 0;
        out[3] = there ? f.pouch[at].y : 0;
        out[4] = there ? f.pouchTextX : 0;
        out[5] = there && at < f.pouchTextY.size() ? f.pouchTextY[at] : 0;
        break;
    }
    case LogicFn::ScreenBuild:
        ownBuild_ = true;
        out[0] = f.building ? 1 : 0;
        out[1] = f.buildProblem.empty() ? 0 : 1;
        out[2] = f.buildCost.empty() ? 0 : 1;
        out[3] = f.buildBack.empty() ? 0 : 1;
        break;
    case LogicFn::ScreenActionIcon: { // icon, x, y, size, anchor, faded: an icon of the action bar
        const int which = (int)number(in[0], 1.0, 3.0);
        if (++drawn_ > kMaxDraws) break;
        // (whole screen pixels per pixel of the icon: it stays sharp; colors as the game's action bar)
        const float pixel = std::max(1.0f, std::round(number(in[3], 0.25, 16.0) * f.scale));
        const float side = (float)kItemIconPixels * pixel;
        float left, top;
        place(f, in[4], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), side, side, left, top);
        static constexpr uint32_t kColor[] = {0xC9A27A, 0x6E7680, 0x8C877E}, kAccent[] = {0x8A6440, 0x9A6A3A, 0x8A6440};
        drawActionIcon(*overlay_, (ActionIcon)(which - 1), std::round(left), std::round(top), pixel, kColor[which - 1],
                       kAccent[which - 1], in[5] != 0 ? 0.35f : 1.0f);
        note(left, top, side, side);
        break;
    }
    case LogicFn::ScreenMarks:
        out[0] = (double)f.marks.size();
        out[1] = f.rest;
        break;
    case LogicFn::ScreenMark: {
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.marks.size() + 1;
        const Frame::Mark* mark = there ? &f.marks[(size_t)in[0] - 1] : nullptr;
        out[0] = mark ? 1 : 0;
        out[1] = mark ? mark->x : 0;
        out[2] = mark ? mark->y : 0;
        out[3] = mark ? mark->share : 0;
        out[4] = mark ? mark->kind : 0;
        break;
    }
    case LogicFn::ScreenFigure: {
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.figures.size() + 1;
        const Frame::Figure* who = there ? &f.figures[(size_t)in[0] - 1] : nullptr;
        out[0] = who ? 1 : 0;
        out[1] = who && who->x >= 0 ? 1 : 0;
        out[2] = who ? who->x : -1;
        out[3] = who ? who->y : -1;
        break;
    }
    case LogicFn::ScreenRaces:
        out[0] = (double)f.races.size();
        out[1] = f.ownRace;
        break;
    case LogicFn::ScreenSides:
        out[0] = (double)f.sides.size();
        out[1] = f.ownSide;
        break;
    case LogicFn::ScreenChooseRace:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.races.size() + 1) chosenRace_ = (int)in[0];
        break;
    case LogicFn::ScreenChooseSide:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.sides.size() + 1) chosenSide_ = (int)in[0];
        break;
    case LogicFn::ScreenRecipes:
        out[0] = (double)f.recipes.size();
        out[1] = f.craftRoom;
        break;
    case LogicFn::ScreenRecipe: // place -> exists, item, can, here
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.recipes.size() + 1) {
            const Frame::Recipe& r = f.recipes[(size_t)in[0] - 1];
            out[0] = 1;
            out[1] = r.item;
            out[2] = r.can ? 1 : 0;
            out[3] = r.here ? 1 : 0;
        }
        break;
    case LogicFn::ScreenCraft:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.recipes.size() + 1) craft_ = (int)in[0];
        break;
    case LogicFn::ScreenItemIcon: { // item, x, y, size, anchor, faded: the icon of an item of the project
        const ItemDef* item = findItem((ItemId)number(in[0], 0.0, 65535.0));
        if (!item || ++drawn_ > kMaxDraws) break;
        // (whole screen pixels per pixel of the icon: it stays sharp)
        const float pixel = std::max(1.0f, std::round(number(in[3], 0.25, 16.0) * f.scale));
        const float side = (float)kItemIconPixels * pixel;
        float left, top;
        place(f, in[4], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), side, side, left, top);
        drawItemIcon(*overlay_, *item, std::round(left), std::round(top), pixel, in[5] != 0 ? 0.5f : 1.0f);
        note(left, top, side, side);
        break;
    }
    case LogicFn::ScreenChooseFigure:
    case LogicFn::ScreenShowFigure:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.figures.size() + 1)
            (fn == LogicFn::ScreenChooseFigure ? chosenFigure_ : shownFigure_) = (int)in[0];
        break;
    case LogicFn::ScreenDrawFigure: { // place, x, y, size, anchor: its picture standing (FlatView)
        const bool there = std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)f.figures.size() + 1;
        const ScreenSprites::Sprite* s = there && sprites_ ? sprites_->find(f.figures[(size_t)in[0] - 1].picture) : nullptr;
        if (!s || s->width <= 0 || ++drawn_ > kMaxDraws) break;
        // (a picture of the project says nothing of its frames: a figure has its four poses side by side, FlatView)
        const int frames = s->frames > 1 ? s->frames : 4;
        // (whole screen pixels per pixel of the picture: otherwise its pixels would differ in size)
        const float size = std::max(1.0f, std::round(number(in[3], 0.25, 64.0) * f.scale));
        const float w = (float)(s->width / frames) * size, h = (float)s->height * size;
        float left, top;
        place(f, in[4], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        left = std::round(left), top = std::round(top); // (whole pixels: a pixel picture stays sharp)
        // (the first cell of its state "stand", if its picture says so)
        const PictureState* stand = s->cells.find("stand");
        const int cell = std::clamp(stand ? stand->cells.front() : 0, 0, frames - 1);
        const float u0 = s->u0 + (s->u1 - s->u0) / (float)frames * (float)cell, u1 = u0 + (s->u1 - s->u0) / (float)frames;
        overlay_->sprite(left, top, w, h, u0, s->v0, u1, s->v1, 0xFFFFFFFF);
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenSky:
        out[0] = f.hour;
        out[1] = f.clouds;
        out[2] = f.wind;
        break;
    case LogicFn::ScreenShowPart:
        if (std::isfinite(in[0]) && in[0] >= 1 && in[0] < (double)kPartCount) parts_ |= 1u << (int)std::lround(in[0]);
        break;
    case LogicFn::ScreenDrawPart: { // part, x, y, anchor, size
        const int part = std::isfinite(in[0]) ? (int)std::lround(in[0]) : 0;
        if (part < 1 || part > 3 || !f.parts || menu_ || ++drawn_ > kMaxDraws) break;
        placed_ |= 1u << part;
        if (!partOverlay_) partOverlay_ = std::make_unique<Overlay>();
        partOverlay_->clear();
        f.parts->drawHudPart(part, *partOverlay_, f.scale * number(in[4], 0.25, 4.0));
        // Where the game drew it (the box around everything), and from there to where the graph wants it
        float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
        for (const OverlayQuad& q : partOverlay_->quads())
            l = std::min(l, q.x), t = std::min(t, q.y), r = std::max(r, q.x + q.w), b = std::max(b, q.y + q.h);
        if (r <= l) break; // (nothing to see right now: e.g. the map while defeated)
        float left = l, top = t;
        if (std::isfinite(in[3]) && in[3] >= 1) // (anchor 0: where the game puts it)
            place(f, in[3], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), r - l, b - t, left, top);
        else usual_ |= 1u << part;
        overlay_->append(*partOverlay_, std::round(left - l), std::round(top - t));
        note(left, top, r - l, b - t);
        break;
    }
    case LogicFn::ScreenColors: // text, highlight, ground of a row, border, radius
        look_ = {color(in[0]), color(in[1]), color(in[2]), color(in[3]), number(in[4], 0, 4000)};
        break;
    case LogicFn::ScreenSetting: { // setting, text, x, y, width, height, anchor -> there
        out[0] = 0;
        ScreenSettings::Shown shown;
        if (!menu_ || !f.settings || in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const std::string& key = texts[(size_t)in[0]];
        if (!f.settings->settingShown(key, shown)) break;
        out[0] = 1;
        if (in[1] >= 0 && (size_t)in[1] < texts.size() && !texts[(size_t)in[1]].empty()) shown.label = shown_[(size_t)in[1]];
        const float w = number(in[4], 1.0, 4000.0) * f.scale, h = number(in[5], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[6], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
        menu_->setTheme(themeFor(look_.field));
        note(left, top, w, h);
        menu_->setClickable(takesClick(f, 0, left, top, w, h));
        // (the game changes it after the graph: the size of the interface or the language must not change in between)
        if (shown.typed && !shown.isSwitch) { // the arrows, and on the right a field to type the value exactly
            const float gap = 4.0f * f.scale, fieldW = std::floor(std::min(w * 0.3f, 72.0f * f.scale));
            if (const int step = menu_->choice(shown.label, shown.value, left, top, w - fieldW - gap, h, shown.position,
                                               shown.count))
                settingSteps_.push_back({key, step});
            std::string& input = field("setting " + key);
            const std::string before = input;
            menu_->textField("", input, 8, left + w - fieldW, top, fieldW, h);
            if (input != before) settingSteps_.push_back({key, 0, input}); // (the game takes it if it is a fitting number)
            else if (!menu_->typing() && input != shown.value) input = shown.value; // not typing: what holds
            menu_->setClickable(true);
            break;
        }
        const int step = shown.isSwitch ? (menu_->checkbox(shown.label, shown.on, left, top, w, h) ? 1 : 0)
                                        : menu_->choice(shown.label, shown.value, left, top, w, h, shown.position, shown.count);
        menu_->setClickable(true);
        if (step != 0) settingSteps_.push_back({key, step});
        break;
    }
    case LogicFn::ScreenWheel: { // x, y, width, height, anchor -> notches, over
        const float w = number(in[2], 1.0, 4000.0) * f.scale, h = number(in[3], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), w, h, left, top);
        const bool over = f.pointerX >= left && f.pointerX < left + w && f.pointerY >= top && f.pointerY < top + h;
        out[0] = over ? f.wheel : 0;
        out[1] = over ? 1 : 0;
        if (over) layout_->takeWheel(); // (a list it lies in stays)
        break;
    }
    case LogicFn::ScreenSettingValue: { // setting -> exists, switch, on, position, count
        out[0] = out[1] = out[2] = out[3] = out[4] = 0;
        ScreenSettings::Shown shown;
        if (!f.settings || in[0] < 0 || (size_t)in[0] >= texts.size()) break;
        if (!f.settings->settingShown(texts[(size_t)in[0]], shown)) break;
        out[0] = 1;
        out[1] = shown.isSwitch ? 1 : 0;
        out[2] = shown.on ? 1 : 0;
        out[3] = shown.position;
        out[4] = shown.count;
        break;
    }
    case LogicFn::ScreenChangeSetting: // setting, step: changed after the graph, like a row of "Draw a setting"
        if (f.settings && in[0] >= 0 && (size_t)in[0] < texts.size() && std::isfinite(in[1]) && in[1] != 0)
            settingSteps_.push_back({texts[(size_t)in[0]], in[1] > 0 ? 1 : -1});
        break;
    case LogicFn::ScreenEditText:
        editField(in, out, texts);
        break;
    case LogicFn::ScreenTextField: { // name, text, x, y, width, height, anchor -> Enter was pressed
        out[0] = 0;
        if (!menu_ || in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const float w = number(in[4], 1.0, 4000.0) * f.scale, h = number(in[5], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[6], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
        menu_->setTheme(themeFor(look_.field));
        note(left, top, w, h);
        const std::string_view label = in[1] >= 0 && (size_t)in[1] < texts.size() ? std::string_view(shown_[(size_t)in[1]])
                                                                                 : std::string_view();
        menu_->setClickable(takesClick(f, 0, left, top, w, h));
        out[0] = menu_->textField(label, field(texts[(size_t)in[0]]), 64, left, top, w, h) ? 1 : 0;
        menu_->setClickable(true);
        break;
    }
    case LogicFn::ScreenSize:
        out[0] = screen_->width / screen_->scale;
        out[1] = screen_->height / screen_->scale;
        break;
    case LogicFn::ScreenGamepad: // -> used, left x, y, right x, y, left trigger, right trigger
        out[0] = f.padUsed;
        for (int axis = 0; axis < input::kAxisCount; ++axis) out[1 + axis] = f.padAxes[(size_t)axis];
        break;
    case LogicFn::ScreenGamepadBattery:
        out[0] = f.padBattery;
        out[1] = f.padCharging;
        break;
    case LogicFn::ScreenGamepadNumber: { // number (0 = the one in use) -> connected, number, touched, percent, charging
        const int at = in[0] == 0 ? f.padNumber : (int)number(in[0], 0, Input::kPadSlots + 1);
        const bool valid = at >= 1 && at <= Input::kPadSlots;
        const Input::PadSlot pad = valid ? f.pads[(size_t)at - 1] : Input::PadSlot{};
        out[0] = pad.connected, out[1] = valid ? at : 0, out[2] = valid && (f.padsTouched >> (at - 1) & 1);
        out[3] = pad.battery, out[4] = pad.charging;
        break;
    }
    case LogicFn::ScreenUseGamepad:
        padWishes_.only = (int)number(in[0], 0, Input::kPadSlots);
        break;
    case LogicFn::ScreenIgnoreGamepad:
        if (in[0] >= 1 && in[0] <= Input::kPadSlots) padWishes_.ignored |= 1u << ((int)in[0] - 1);
        break;
    case LogicFn::ScreenGamepadLight: // number, color
        if (in[0] >= 1 && in[0] <= Input::kPadSlots) padWishes_.lights[(size_t)in[0] - 1] = (int32_t)(color(in[1]) & 0xFFFFFF);
        break;
    case LogicFn::ScreenPointerPosition: { // (in an area: from its corner)
        const bool available = screen_->pointerAvailable();
        const bool here = available && !f.typing && f.pointerX > -1e5f; // (not where a list has cut the area off)
        out[0] = available ? (screen_->pointerX - f.left) / f.scale : -1;
        out[1] = available ? (screen_->pointerY - f.top) / f.scale : -1;
        out[2] = available;
        out[3] = available && f.secondaryDown;
        out[4] = available && !f.typing && f.primaryDown;
        out[5] = here && f.clicked;
        out[6] = available && !f.typing && f.released;
        out[7] = here && f.secondaryPressed;
        out[8] = available && f.mouseUsed;
        break;
    }
    case LogicFn::ScreenTextWidth: { // text, number, size, font, second number -> width (units)
        out[0] = 0;
        if (in[0] < 0 || (size_t)in[0] >= texts.size()) break;
        const double numbers[2] = {in[1], in[4]};
        const float size = number(in[2], 0.4, 6.0) * f.scale;
        const int font = (int)number(in[3], 0.0, 2.0);
        const FontStyle style = font == 1 ? FontStyle::Regular : font == 2 ? FontStyle::Title : FontStyle::Bold;
        out[0] = Overlay::textWidth(filled(shown_[(size_t)in[0]], numbers, f, fields_, values_), size, style) / f.scale;
        break;
    }
    case LogicFn::ScreenText: { // text, number, x, y, anchor, size, color, second number, font, width, wrap, shadow, opacity -> height
        if (in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const double numbers[2] = {in[1], in[7]};
        const float size = number(in[5], 0.4, 6.0) * f.scale;
        // Font: 0 bold (what every text was before the pin came), 1 regular, 2 the serif of titles
        const int font = (int)number(in[8], 0.0, 2.0);
        const FontStyle style = font == 1 ? FontStyle::Regular : font == 2 ? FontStyle::Title : FontStyle::Bold;
        const bool shadow = in[11] != 0;
        const uint32_t ink = withAlpha(color(in[6]), number(in[12], 0, 1));
        // Width: at most so wide (units), longer is cut and ends with "..." (0 = as long as it is)
        const double most = number(in[9], 0.0, 8000.0);
        std::string text = filled(shown_[(size_t)in[0]], numbers, f, fields_, values_);
        // Wrap (with a width): broken into lines at spaces instead of cut - the block is placed as a whole, each line
        // aligned like the anchor (left, middle or right); out: its height in units, to put the next thing below it
        if (most > 0 && std::isfinite(in[10]) && in[10] != 0) {
            const float room = (float)most * f.scale, line = Overlay::lineHeight(size);
            std::vector<std::string> lines = wrapped(text, 0, 0, room, size, style);
            if (lines.size() > 40) lines.resize(40);
            float w = 0;
            for (const std::string& l : lines) w = std::max(w, Overlay::textWidth(l, size, style));
            const float h = line * (float)lines.size();
            float left, top;
            place(f, in[4], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
            const int column = ((int)number(in[4], 1.0, 9.0) - 1) % 3; // 0 left, 1 middle, 2 right
            for (size_t i = 0; i < lines.size(); ++i) {
                const float lw = Overlay::textWidth(lines[i], size, style);
                const float x = column == 0 ? left : column == 1 ? left + (w - lw) * 0.5f : left + w - lw;
                overlay_->text(x, top + line * (float)i, lines[i], ink, size, shadow, style);
            }
            note(left, top, w, h);
            if (labels_) labels_->push_back({keyWords(text), {}, left, top, w, h});
            out[0] = h / f.scale;
            break;
        }
        if (labels_) labels_->push_back({keyWords(text), {}, 0, 0, 0, 0}); // (its place follows; the whole text, not the cut one)
        if (most > 0) text = Overlay::fitted(text, (float)most * f.scale, size, style);
        const float w = Overlay::textWidth(text, size, style), h = Overlay::lineHeight(size);
        float left, top;
        place(f, in[4], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
        overlay_->text(left, top, text, ink, size, shadow, style);
        if (labels_) labels_->back().x = left, labels_->back().y = top, labels_->back().w = w, labels_->back().h = h;
        note(left, top, w, h);
        out[0] = h / f.scale;
        break;
    }
    case LogicFn::ScreenBar: { // share, x, y, width, height, anchor, color
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[3], 1.0, 4000.0) * f.scale, h = number(in[4], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[5], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        const float edge = std::max(1.0f, f.scale);
        overlay_->rect(left - edge, top - edge, w + 2 * edge, h + 2 * edge, 0x0A0C10C8);
        overlay_->rect(left, top, w * number(in[0], 0.0, 1.0), h, withAlpha(color(in[6]), 1.0f));
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenBox: { // x, y, width, height, anchor, color, opacity, border, border color, radius, border opacity
        if (++drawn_ > kMaxDraws) break;
        const float limit = backdropLimit(f);
        const float w = number(in[2], 1.0, limit) * f.scale, h = number(in[3], 1.0, limit) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), w, h, left, top);
        const auto fill = withAlpha(color(in[5]), number(in[6], 0, 1));
        const float radius = number(in[9], 0, limit) * f.scale;
        if (radius > 0) overlay_->roundedRect(left, top, w, h, radius, fill);
        else overlay_->rect(left, top, w, h, fill);
        if (const float border = number(in[7], 0, 100) * f.scale; border > 0) {
            const auto ink = withAlpha(color(in[8]), number(in[10], 0, 1));
            if (radius > 0 || in[10] < 1)
                overlay_->roundedRect(left, top, w, h, radius, ink, std::max(1.f, border));
            else
                overlay_->outline(left, top, w, h, std::max(1.f, std::round(border)), ink);
        }
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenButton: { // name, number, text, x, y, width, height, anchor, color, size, hit only, confirm, cancel, radius, primary, steps -> hovered, clicked, focused
        out[0] = out[1] = out[2] = 0;
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[5], 1.0, 4000.0) * f.scale, h = number(in[6], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[7], number(in[3], -4000.0, 4000.0), number(in[4], -4000.0, 4000.0), w, h, left, top);
        const bool over = f.mouseUsed && f.pointerX >= left && f.pointerX < left + w && f.pointerY >= top && f.pointerY < top + h;
        const bool ownClick = takesClick(f, in[1], left, top, w, h);
        if (over && !pressedElsewhere_ && !menu_) pointsAtButton_ = true;
        bool pressed = over && f.clicked && ownClick;
        bool chosen = false; // by the keys
        if (!menu_) {
            const int index = (int)buttons_.size();
            buttons_.push_back({left, top, w, h, index});
            buttonMarks_.push_back({vm_.callPlace(), in[1]});
            if (pressed) keyFocus_ = index;
            if (over && !f.padUsed) pointedButton_ = index;
            if (in[11] != 0 && defaultButton_ < 0) defaultButton_ = index;
            if (in[15] != 0) stepButtons_.push_back(index);
            chosen = byKeys_ && keysShown_ && keyFocus_ == index;
        }
        // Enter: the button the keys stand on, as long as they are used, otherwise the default one
        if (!menu_ && (byKeys_ && keysShown_ ? chosen : in[11] != 0)) {
            acceptsEnter_ = true;
            if (std::exchange(confirmPending_, false)) pressed = true;
        }
        if (!menu_ && in[12]) {
            acceptsEscape_ = true;
            if (std::exchange(cancelPending_, false)) pressed = true;
        }
        const float radius = number(in[13], 0, 4000) * f.scale;
        std::string label;
        if (in[2] >= 0 && (size_t)in[2] < texts.size() && !texts[(size_t)in[2]].empty()) {
            const double numbers[2] = {in[1], 0};
            label = filled(shown_[(size_t)in[2]], numbers, f, fields_, values_);
        }
        if (labels_ && !label.empty()) labels_->push_back({keyWords(label), "button", left, top, w, h});
        const uint32_t ground = color(in[8]);
        out[0] = over ? 1 : 0;
        note(left, top, w, h);
        if (menu_) { // in the menu a widget of the interface: the keys and a gamepad choose it too (its text has the
                     // size of the interface)
            lastButton_ = ground;
            menu_->setTheme(themeFor(ground));
            menu_->setLabelSize(number(in[9], 0.4, 6.0));
            chosen = menu_->chosenByKeys(menu_->nextIndex());
            menu_->setClickable(ownClick);
            pressed = menu_->button(label, left, top, w, h, in[14] != 0, radius);
            menu_->setClickable(true);
            menu_->setLabelSize(1);
        } else if (!in[10]) {
            // Under the pointer a bit lighter, with a frame in the highlight color
            controlBox(*overlay_, left, top, w, h, radius, withAlpha(over || chosen ? lighter(ground) : ground, 0.92f),
                       withAlpha(over || chosen ? look_.accent : look_.border, 1.0f), std::max(1.0f, std::round(f.scale)));
            if (!label.empty()) {
                const float size = number(in[9], 0.4, 6.0) * f.scale;
                overlay_->text(left + (w - Overlay::textWidth(label, size, FontStyle::Bold)) * 0.5f,
                               top + (h - Overlay::lineHeight(size)) * 0.5f, label, withAlpha(look_.text, 1.0f), size, true,
                               FontStyle::Bold);
            }
        }
        out[1] = pressed ? 1 : 0;
        out[2] = chosen ? 1 : 0;
        if (pressed) sendButton();
        break;
    }
    case LogicFn::ScreenLanguage:
        out[0] = in[0] >= 0 && (size_t)in[0] < texts.size() && texts[(size_t)in[0]] == currentLanguage();
        break;
    case LogicFn::ScreenMusic:
        music_ = {};
        if (in[0] >= 0 && in[0] < (double)texts.size()) music_ = {texts[(size_t)in[0]], number(in[1], 0, 1), number(in[2], 0.5, 2)};
        break;
    case LogicFn::ScreenSpeech: {
        speech_ = {};
        out[0] = out[1] = out[2] = 0;
        if (!(in[0] >= 0 && in[0] < (double)texts.size()) || texts[(size_t)in[0]].empty()) break;
        speech_ = {texts[(size_t)in[0]], number(in[1], 0, 1), number(in[2], 0.5, 2)};
        if (f.speech != speech_.sound) break; // (heard from this picture on)
        out[0] = f.speaking, out[1] = f.speechLevel, out[2] = f.speechSeconds;
        break;
    }
    case LogicFn::ScreenVibrate:
        if (vibrations_.size() < kMostCues) vibrations_.push_back({number(in[0], 0, 1), number(in[1], 0, 1), number(in[2], 0, 5)});
        break;
    case LogicFn::ScreenActionKey: {
        out[0] = out[1] = 0;
        if (!f.bindings || !(in[0] >= 0 && in[0] < (double)texts.size())) break;
        const std::string& name = texts[(size_t)in[0]];
        const auto action = std::ranges::find(f.actions, name, &CharacterAction::name);
        const InputCode code = action != f.actions.end() ? f.bindings->actionCode((size_t)(action - f.actions.begin()))
                                                         : f.bindings->codeOf(name);
        if (input::isPad(code)) {
            out[0] = 3 + (int)f.padBrand;
            out[1] = code - input::kPadFirst + 1;
        } else if (code >= input::kMouseLeft && code <= input::kMouseForward && code != 3) { // (3 is no button)
            out[0] = 2;
            out[1] = code < 3 ? code : code - 1;
        } else {
            out[0] = code != 0;
        }
        break;
    }
    case LogicFn::ScreenSound:
    case LogicFn::ScreenLoop: {
        if (!(in[0] >= 0 && in[0] < (double)texts.size())) break;
        const bool loop = fn == LogicFn::ScreenLoop;
        const AudioCue cue{texts[(size_t)in[0]], number(in[1], 0, 1), number(in[2], 0.5, 2), loop ? 0.0f : number(in[3], -1, 1)};
        std::vector<AudioCue>& cues = loop ? loops_ : effects_;
        // A loop asked for twice sounds once, as said last (a menu over the HUD); a ninth sound is left out
        const auto known = loop ? std::ranges::find(cues, cue.sound, &AudioCue::sound) : cues.end();
        if (known != cues.end()) *known = cue;
        else if (cues.size() < kMostCues) cues.push_back(cue);
        break;
    }
    case LogicFn::GroundProbe: {
        out[0] = out[1] = out[2] = out[3] = 0;
        if (!f.terrain) break;
        const auto hit = f.terrain->probe((float)in[0], (float)in[1], (float)in[2], (float)in[3]);
        out[0] = hit.solid;
        out[1] = hit.height != PixelGround::kNone;
        if (out[1]) out[2] = hit.height;
        out[3] = hit.frame;
        break;
    }
    case LogicFn::BackProbe:
        out[0] = f.terrain && std::abs(in[0]) < 1e6 && std::abs(in[1]) < 1e6 && f.terrain->backAt((float)in[0], (float)in[1]);
        break;
    case LogicFn::GroundSize:
        out[0] = out[1] = out[2] = out[3] = 0;
        if (!f.terrain) break;
        out[0] = f.terrain->left, out[1] = f.terrain->bottom;
        out[2] = f.terrain->right() - f.terrain->left, out[3] = f.terrain->top() - f.terrain->bottom;
        break;
    case LogicFn::GroundPiece:
        std::fill_n(out, 8, 0.0);
        if (!f.terrain) break;
        askGroundPiece(*f.terrain, in, out);
        if (out[0] != 0 && f.pieces) {
            const Vec3 off = f.pieces->offset(*f.terrain, *f.terrain->piece((int)in[0]));
            out[1] += off.x, out[3] += off.x, out[4] += off.x, out[2] += off.y, out[5] += off.y, out[6] += off.y;
        }
        break;
    case LogicFn::ScreenSwayPiece: // piece, angle, right, up
        if (sways_.size() < (size_t)PixelGround::kMaxPieces)
            sways_.push_back({(int)number(in[0], 0, 1000), number(in[1], -45, 45) * 0.017453293f, number(in[2], -2, 2), number(in[3], -2, 2)});
        break;
    case LogicFn::GroundContact: {
        out[0] = out[1] = out[2] = 0;
        if (!f.terrain) break;
        const auto hit = f.terrain->contact((float)in[0], (float)in[1], (float)in[2]);
        out[0] = hit.touching;
        out[1] = hit.direction;
        out[2] = hit.depth;
        break;
    }
    case LogicFn::ScreenClouds:
    case LogicFn::ScreenWater: {
        const bool water = fn == LogicFn::ScreenWater;
        const bool front = water && in[9] != 0;
        const int kind = water ? FlatLayer::Water : FlatLayer::Clouds;
        // Allow one of each pass. The editor may subsequently append this whole view.
        if (++drawn_ > kMaxDraws || std::ranges::any_of(overlay_->flats(), [&](const FlatLayer& l) {
                return !l.quads.empty() && l.quads.front().kind == (float)kind && l.quads.front().fx[3] == (float)front;
            })) break;
        // Work in a centred 1280 x 720 safe frame. Quad-local coordinates also
        // survive embedding the game in a translated editor viewport.
        const float unit = std::max(0.001f, std::min(f.width / 1280, f.height / 720));
        const float scale = f.scale / unit;
        const float halfW = f.width / (2 * unit), halfH = f.height / (2 * unit);
        const float horizon = water ? number(in[0], -16384, 16384) * scale : -halfH;
        const float line = water ? std::max(horizon + 1, number(in[1], -16384, 16384) * scale) : halfH;
        // Allow for the highest crests and lowest troughs of a strong wind (flat.frag kSeaCrest: up to 1.4 m) and the antialiased wash.
        // The shimmer reaches five metres up, foam and spray three and a half.
        const float metre = water ? std::max(0.1f, number(in[3], 0.01, 1024) * scale) : 0;
        const float above = std::max(18.0f, (front && number(in[13], 0, 2) > 0 ? 5.0f : front && number(in[18], 0, 2) > 0 ? 3.5f : 1.8f) * metre);
        // Mist rises from the horizon by up to that share of the height of the water (flat.frag kMistHeight)
        const float mist = water && !front ? number(in[14], 0, 2) : 0;
        const float top = std::clamp(front ? line - above : horizon - 0.95f * mist * (line - horizon), -halfH, halfH);
        // Clouds fade completely by 68% of the view height (flat.frag).
        const float bottom = water ? std::clamp(front ? halfH : line + std::max(8.0f, 1.5f * metre), top, halfH) : 0.36f * halfH;
        const int key = water ? 5 : 2;
        FlatLayer& layer = overlay_->beginFlat(f.left, f.top, f.width, f.height);
        layer.lit = false;
        if (front) {
            const auto layers = overlay_->flats();
            for (size_t back = 1; back < layers.size(); ++back) {
                if (layers[layers.size() - 1 - back].ground.rgba) {
                    layer.shoreLayersBack = (int)back;
                    break;
                }
            }
        }
        layer.sky = {number(in[key], -16384, 16384) * scale, number(in[key + 1], -16384, 16384) * scale - horizon,
                     number(in[key + 2], 0, 1), water ? line - horizon : number(in[5], 0, 1)};
        if (water) {
            layer.waveDrift = number(in[11], -1e7, 1e7);
            layer.wind = number(in[12], -1, 1);
            layer.mist = mist;
            layer.lens = number(in[23], 0, 65536) * scale;
            if (front) {
                layer.shimmer = number(in[13], 0, 2);
                layer.surf = number(in[18], 0, 2);
                if (const FlatLayer* land = layer.shoreLayersBack ? overlay_->groundFlat() : nullptr) layer.lights = land->lights;
            }
        } else {
            layer.swirl = number(in[7], 0, 1);
            layer.stars = number(in[8], 0, 1);
        }
        layer.lightSize = number(in[water ? 17 : 9], 0, 4000) * scale;
        auto rgb = [&](double text, float (&to)[4], float last) {
            const uint32_t c = color(text);
            for (int i = 0; i < 3; ++i) to[i] = (float)((c >> (16 - 8 * i)) & 255) / 255;
            to[3] = last;
        };
        auto tone = [&](double text, float (&to)[4]) {
            if (text >= 0 && (size_t)text < texts.size()) hourTone(texts[(size_t)text], number(in[key + 2], 0, 1), to);
        };
        tone(in[water ? 15 : 10], layer.toneA);
        tone(in[water ? 16 : 11], layer.toneB);
        if (const float veil = water ? number(in[21], 0, 1) : 0.0f; veil > 0) {
            float over[4];
            rgb(in[22], over, 1);
            for (float* shown : {layer.toneA, layer.toneB})
                for (int i = 0; i < 3; ++i) shown[i] += (over[i] - shown[i]) * veil;
            if (layer.toneB[3] > 0) layer.toneB[3] = 1 + veil; // it dims the path of the light too (flat.frag)
        }
        if (water) rgb(in[20], layer.cave, number(in[19], 0, 2));
        if (water) std::copy(std::begin(layer.toneA), std::end(layer.toneA), air_);
        const uint32_t haze = color(in[water ? 10 : 6]);
        for (int i = 0; i < 3; ++i) layer.light.hazeTint[i] = (float)((haze >> (16 - 8 * i)) & 255) / 255;
        const float time = number(in[water ? 4 : 0], -1e7, 1e7);
        const float offset = water ? number(in[2], -65536, 65536) : number(in[1], -1e7, 1e7) * scale;
        const float density = water ? metre : halfH * 2;
        const uint32_t tint = water ? withAlpha(color(in[8]), 1) : 0xFFFFFFFFu;
        layer.quads.push_back({f.left, f.top + (top + halfH) * unit, f.width, (bottom - top) * unit,
                               -halfW, top - horizon, halfW, bottom - horizon, tint, 0, (float)kind, 0,
                               {offset, density, time, (float)front}});
        note(f.left, f.top + (top + halfH) * unit, f.width, (bottom - top) * unit);
        break;
    }
    case LogicFn::ScreenScorch: { // x, y, radius, strength
        const GroundScorch burnt{number(in[0], -65536, 65536), number(in[1], -65536, 65536), number(in[2], 0, 32), number(in[3], 0, 1)};
        if (burnt.radius > 0 && burnt.strength > 0 && scorched_.size() < kMaxScorches) scorched_.push_back(burnt);
        break;
    }
    case LogicFn::ScreenLight: { // x, y, radius, strength, color, along x, along y
        FlatLayer* land = overlay_->groundFlat();
        if (!land || land->ground.fillScale <= 0 || !f.terrain || f.terrain->empty()) break;
        const FlatQuad& q = land->quads.front();
        lightGround(*land, {*f.terrain, q.x, q.y, q.w, q.h}, number(in[0], -65536, 65536), number(in[1], -65536, 65536),
                    number(in[2], 0, 1024), color(in[4]), number(in[3], 0, 8), number(in[5], -256, 256), number(in[6], -256, 256));
        break;
    }
    case LogicFn::ScreenFire: { // x, y, width, height, anchor, time, strength, seed, wind, image, columns, rows, rate
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[2], 1, 4000) * f.scale, h = number(in[3], 1, 4000) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -16384, 16384), number(in[1], -16384, 16384), w, h, left, top);
        const float strength = number(in[6], 0, 1);
        if (strength <= 0 || left > f.left + f.width || left + w < f.left || top > f.top + f.height || top + h < f.top) break;
        FlatFilm film;
        const ScreenSprites::Sprite* sheet = in[9] >= 0 && (size_t)in[9] < imageOfText_.size() ? &imageOfText_[(size_t)in[9]] : nullptr;
        if (sheet && sheet->width > 0 && sprites_ && sprites_->height() > 0) {
            const float down = (float)sprites_->height(), across = (float)sprites_->width(); // texels of the atlas
            film = {.x = (int)std::lround(sheet->u0 * across), .y = (int)std::lround(sheet->v0 * down),
                    .w = (int)std::lround((sheet->u1 - sheet->u0) * across), .h = (int)std::lround((sheet->v1 - sheet->v0) * down),
                    .columns = std::max((int)number(in[10], 1, 64), 1), .rows = std::max((int)number(in[11], 1, 64), 1), .rate = number(in[12], 0, 120)};
        }
        drawFire(*overlay_, f, left, top, w, h, strength, number(in[5], -1e7, 1e7), number(in[7], -1e6, 1e6), number(in[8], -1, 1), film);
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenGroundDebris: {
        FlatLayer* land = overlay_->lastFlat();
        const GroundDebris::Impact hit{
            number(in[0], -16777216, 16777216), number(in[1], -1, 60),
            number(in[2], -65536, 65536), number(in[3], -65536, 65536), number(in[4], 0, 64),
            (int)number(in[5], 0, 48), number(in[6], 0, 200), number(in[7], 0, 80), number(in[8], 0, 5),
            number(in[9], .05, 8), number(in[10], .05, 8)};
        if (scene_ && !scene_->open && !drewDebris_ && f.terrain) { // (in depth: real pieces)
            drewDebris_ = true;
            if (!strewn_) strewOver(f); // (what grows there is thrown with it)
            strewn_ = true;
            reliefDebris_.throwInto(*scene_, *f.terrain, hit);
            break;
        }
        if (drewDebris_ || !land || !land->ground.rgba || land->quads.empty() || !f.terrain ||
            f.terrain->empty() || ++drawn_ > kMaxDraws) break;
        drewDebris_ = true;
        debris_.draw(*land, *f.terrain, sprites_, hit);
        break;
    }
    case LogicFn::ScreenGround: {
        if (!f.ground || ++drawn_ > kMaxDraws || std::ranges::any_of(overlay_->flats(), [](const FlatLayer& l) {
                return l.ground.rgba != nullptr;
            })) break;
        const float w = number(in[2], 1.0, 16384.0) * f.scale, h = number(in[3], 1.0, 16384.0) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -16384.0, 16384.0), number(in[1], -16384.0, 16384.0), w, h, left, top);
        FlatLayer& layer = overlay_->beginFlat(left, top, w, h);
        const Painting painting{(int)number(in[6], 0, 255), in[7] > 0, in[17] != 0};
        // (a screen that shows the ground in depth hides the painted one: that is composed only at the end of a picture
        // whose body did not come after all, not for each picture without one - a shop, a scene of its own)
        if (bodyUsed_ && f.groundBefore && f.groundBefore().rgba) {
            layer.ground = f.groundBefore();
            unpainted_ = painting;
        } else {
            layer.ground = f.ground(painting.material, painting.mapped, painting.coverBases, scorched_);
        }
        if (in[7] > 0 && layer.ground.fillW > 0 && layer.ground.fillH > 0) {
            layer.ground.fillScale = number(in[7], 0.125, 8);
            layer.ground.relief = number(in[8], 0, 4);
            layer.ground.blendTiles = in[16] != 0 && layer.ground.fillH % 2 == 0;
            if (in[15] >= 0) {
                const float angle = number(in[14], 0, 180) * 0.017453293f;
                layer.sky = {-std::cos(angle), std::sin(angle), number(in[15], 0, 1)};
            }
            if (f.terrain && !f.terrain->empty() && in[11] > 0 && in[12] > 0) {
                const GroundPlace at{*f.terrain, left, top, w, h};
                lightGround(layer, at, number(in[9], -65536, 65536), number(in[10], -65536, 65536),
                            number(in[11], 0, 1024), color(in[13]), number(in[12], 0, 8));
            }
        }
        layer.lit = false;
        const bool tinted = in[5] >= 0 && in[5] < (double)texts.size() && !texts[(size_t)in[5]].empty();
        layer.groundQuad(left, top, w, h, true, tinted ? withAlpha(color(in[5]), 1) : 0);
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenGroundSkin: { // skin, pattern, block size, colors, ... (used by the next one)
        const int which = (int)number(in[0], 0, 99);
        if (which < 1 || which >= kReliefSkins) break;
        SkinLook& to = skins_[(size_t)which].emplace();
        std::copy_n(in, to.in.size(), to.in.begin());
        const std::string& pattern = in[1] >= 0 && in[1] < (double)texts.size() ? texts[(size_t)in[1]] : std::string();
        const auto named = std::ranges::find(ReliefSkin::kPatterns, pattern);
        to.pattern = named == std::end(ReliefSkin::kPatterns) ? ReliefSkin::Rock : (ReliefSkin::Pattern)(named - std::begin(ReliefSkin::kPatterns));
        break;
    }
    case LogicFn::ScreenGroundRelief: { // eye x, y, distance; depth, bulge, plates, roughness; colors rock, low, groove, wet,
                                        // cover, dry; low, high, waterline; overhang, blades, height, color, leaves,
                                        // color; models, their height; time, wind, brightness, saturation; lean,
                                        // strata, edges, shore; built; the wall behind: distance, shade, light, dim
        FlatLayer* land = overlay_->groundFlat();
        if (!f.groundBody || !f.terrain || f.terrain->empty() || !land || land->relief || scene_) break;
        // Set by hand while the game runs (or computed): steps, so the smallest change does not build it anew each frame
        const auto step = [&](double v, double lo, double hi) { return std::round(std::max(number(v, lo, hi), (float)lo) * 100.0f) / 100.0f; };
        const auto tone = [](double v) { return std::isfinite(v) ? (uint32_t)std::clamp(v, 0.0, 16777215.0) : 0u; }; // 0xRRGGBB
        GroundRelief::Look shape;
        shape.depth = step(in[3], 0.5, 12), shape.bulge = step(in[4], 0, 1.8), shape.plates = step(in[5], 0.4, 8);
        shape.roughness = step(in[6], 0, 1), shape.overhang = step(in[16], 0, 2);
        shape.blades = step(in[17] * plants_, 0, 200), shape.bladeHeight = step(in[18], 0.05, 2), shape.bladeColor = tone(in[19]);
        shape.leaves = step(in[20] * plants_, 0, 100), shape.leafColor = tone(in[21]);
        if (in[22] >= 0 && in[22] < (double)texts.size()) shape.models = texts[(size_t)in[22]];
        shape.modelHeight = step(in[23], 0, 64);
        shape.built = (int)number(in[32], 0, 255);
        const auto curve = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        shape.lean = step(in[28], -80, 80);
        const auto linear = [&](double value) {
            const uint32_t rgb = tone(value);
            const auto channel = [&](int shift) { return curve((float)(rgb >> shift & 255) / 255.0f); };
            return Vec3{channel(16), channel(8), channel(0)};
        };
        auto picture = std::make_shared<ReliefPicture>();
        if (f.terrain->skinned()) {
            // (without a skin in the ground nothing of this changes anything: no body is built anew for it)
            shape.backDistance = step(in[33], 1, 5);
            picture->skinned = true;
            picture->backShade = number(in[34], 0, 1), picture->insideLight = linear(in[35]), picture->backDim = number(in[36], 0, 1);
            picture->skins[0] = {.rock = linear(in[7]), .rockLow = linear(in[8]), .groove = linear(in[9]), .wet = linear(in[10]), .coverColor = linear(in[11]), .coverDry = linear(in[12])};
            picture->skins[0].edges = number(in[30], 0, 2);
            for (size_t i = 1; i < skins_.size(); ++i) {
                ReliefSkin& skin = picture->skins[i] = picture->skins[0];
                GroundRelief::Look::Skin& body = shape.skins[i];
                body.blades = shape.blades, body.leaves = shape.leaves;
                if (!skins_[i]) continue;
                const auto& own = skins_[i]->in; // skin, pattern, block width, height, rock, rock_low, groove, wet, cover, cover_dry, roughness,
                                                 // edges, brightness, saturation, cover_share, blades, leaves, variety, rim
                skin.pattern = body.pattern = skins_[i]->pattern;
                skin.blockWidth = body.blockWidth = std::max(step(own[2], 0.2, 8), 0.2f), skin.blockHeight = body.blockHeight = std::max(step(own[3], 0.1, 4), 0.1f);
                for (const auto& [color, value] : {std::pair{&skin.rock, own[4]}, {&skin.rockLow, own[5]}, {&skin.groove, own[6]}, {&skin.wet, own[7]}, {&skin.coverColor, own[8]}, {&skin.coverDry, own[9]}})
                    if (value >= 0) *color = linear(value);
                skin.roughness = body.roughness = step(own[10], 0, 1), skin.edges = number(own[11], 0, 2);
                skin.brightness = number(own[12], 0, 3), skin.saturation = number(own[13], 0, 2);
                skin.cover = body.cover = step(own[14], 0, 1), skin.variety = number(own[17], 0, 1);
                if (own[18] >= 0) skin.rim = (int32_t)tone(own[18]);
                if (own[15] >= 0) body.blades = step(own[15] * plants_, 0, 200);
                if (own[16] >= 0) body.leaves = step(own[16] * plants_, 0, 100);
            }
        }
        picture->meshes = f.groundBody(shape);
        if (f.groundLoose) picture->loose = f.groundLoose();
        if (picture->meshes.empty() && picture->loose.empty()) break; // (the painted ground stays)
        if (f.groundComing) picture->coming = f.groundComing();
        picture->rock = linear(in[7]), picture->rockLow = linear(in[8]), picture->groove = linear(in[9]);
        picture->wet = linear(in[10]), picture->cover = linear(in[11]), picture->coverDry = linear(in[12]);
        picture->lowHeight = number(in[13], -65536, 65536), picture->highHeight = number(in[14], -65536, 65536);
        picture->waterline = number(in[15], -65536, 65536);
        picture->shore = in[31] > -10000 ? number(in[31], -65536, 65536) : picture->waterline;
        picture->plates = shape.plates, picture->depth = shape.depth;
        picture->eyeX = number(in[0], -65536, 65536), picture->eyeY = number(in[1], -65536, 65536);
        picture->distance = std::max(number(in[2], 8, 4096), 8.0f); // (number: 0 for what is none)
        picture->time = number(in[24], 0, 1e6), picture->wind = number(in[25], -1, 1);
        picture->brightness = number(in[26], 0, 3), picture->saturation = number(in[27], 0, 2);
        if (air_[3] > 0) picture->air = {curve(air_[0]), curve(air_[1]), curve(air_[2])};
        picture->strata = number(in[29], 0, 1), picture->edges = number(in[30], 0, 2);
        picture->groundLeft = f.terrain->left, picture->groundTop = f.terrain->top();
        picture->groundWidth = f.terrain->right() - f.terrain->left;
        for (const GroundScorch& s : scorched_) picture->scorched.push_back({s.x, s.y, s.radius, s.strength});
        scene_ = picture; // (models, pieces and the turn of the eye come after it)
        groundPicture_ = picture;
        land->relief = std::move(picture);
        break;
    }
    case LogicFn::ScreenModel: drawModel(f, in, texts); break;
    case LogicFn::ScreenDepthScene: beginDepthScene(f, in); break;
    case LogicFn::ScreenSceneModel: drawSceneBody(f, in, out, texts); break;
    case LogicFn::SceneCount:
    case LogicFn::SceneObject:
    case LogicFn::SceneGround: { // scene, what, place
        const auto  named = [&](double i) { return i >= 0 && i < (double)texts.size() ? texts[(size_t)i] : std::string(); };
        const auto  scene = f.scene && f.land ? f.scene(named(in[0])) : nullptr;
        if (f.land) askScene(fn, scene.get(), *f.land, fn == LogicFn::SceneGround ? std::string() : named(in[1]), in, out);
        else std::fill_n(out, fn == LogicFn::SceneCount ? 1 : fn == LogicFn::SceneObject ? 7 : 5, 0.0);
        break;
    }
    case LogicFn::ScreenGroundScatter: { // model, place, density, smallest, largest, seed
        const ReliefModel* model = scene_ && !drewDebris_ ? modelOf(f, in[0], texts) : nullptr; // (once a picture: before the fragments)
        if (!model || !model->body) break;
        ReliefStrewer::Kind kind{.mesh = model->body, .place = (ReliefStrewer::Place)std::max((int)number(in[1], 1, 5), 1)};
        kind.density = number(in[2], 0, 20) * plants_, kind.smallest = number(in[3], 0.05, 20), kind.largest = std::max(number(in[4], 0.05, 20), kind.smallest);
        kind.seed = (int)number(in[5], 0, 16777216), kind.clusters = number(in[6], 0, 1);
        strewer_.add(std::move(kind));
        break;
    }
    case LogicFn::ScreenGroundCamera: { // x, y, yaw, pitch
        if (!scene_) break;
        scene_->pivotX = number(in[0], -65536, 65536), scene_->pivotY = number(in[1], -65536, 65536);
        scene_->yaw = number(in[2], -60, 60) * 0.017453293f, scene_->pitch = number(in[3], -60, 60) * 0.017453293f;
        break;
    }
    case LogicFn::ScreenGroundShock: { // x, y, reach, strength, elapsed, speed
        if (!scene_ || scene_->shocks.size() >= ReliefPicture::kMaxShocks) break;
        const ReliefPicture::Shock shock{number(in[0], -65536, 65536), number(in[1], -65536, 65536), number(in[2], 0, 256), number(in[3], 0, 2),
                                         number(in[4], -1, 1e6), std::max(number(in[5], 1, 1000), 1.0f)};
        if (shock.reach <= 0.1f || shock.strength <= 0 || shock.elapsed <= 0 || shock.elapsed > shock.reach / shock.speed + ReliefPicture::kShockSeconds) break;
        scene_->shocks.push_back(shock);
        break;
    }
    case LogicFn::ScreenCascade: { // x, top, bottom, width, z, lip, flow, begins, time, seed, gap x, gap y, gap, color, foam, opacity
        if (!scene_ || scene_->cascades.size() >= ReliefPicture::kMaxCascades) break;
        ReliefCascade fall{.x = number(in[0], -65536, 65536), .top = number(in[1], -65536, 65536), .bottom = number(in[2], -65536, 65536),
                           .begins = number(in[7], -65536, 1e6), .width = number(in[3], 0, 200), .z = number(in[4], -4096, 4096),
                           .lip = number(in[5], 0, 20), .flow = number(in[6], 0, 1.5), .seed = number(in[9], 0, 64), .time = number(in[8], 0, 1e6)};
        fall.gap[0] = number(in[10], -65536, 65536), fall.gap[1] = number(in[11], -65536, 65536), fall.gap[2] = number(in[12], 0, 200);
        linearColor(in[13], fall.color), linearColor(in[14], fall.foam);
        fall.opacity = number(in[15], 0, 1);
        if (fall.width > 0 && fall.flow > 0 && fall.opacity > 0 && std::min(fall.begins, fall.top) > fall.bottom) scene_->cascades.push_back(fall);
        break;
    }
    case LogicFn::ScreenSpray: { // x, y, z, width, strength, time, seed, foam, opacity
        if (!scene_ || scene_->cascades.size() >= ReliefPicture::kMaxCascades) break;
        ReliefCascade foam{.x = number(in[0], -65536, 65536), .top = number(in[1], -65536, 65536), .width = number(in[3], 0, 200),
                           .z = number(in[2], -4096, 4096), .flow = number(in[4], 0, 1), .seed = number(in[6], 0, 64), .time = number(in[5], 0, 1e6)};
        linearColor(in[7], foam.foam);
        foam.opacity = number(in[8], 0, 1), foam.spray = true;
        if (foam.width > 0 && foam.flow > 0 && foam.opacity > 0) scene_->cascades.push_back(foam);
        break;
    }
    case LogicFn::ScreenDepthPoint: { // x, y, z -> x, y, scale
        out[0] = out[1] = out[2] = 0;
        if (!scene_) break;
        const Vec3 at = reliefView().screen({number(in[0], -65536, 65536), number(in[1], -65536, 65536), number(in[2], -4096, 4096)});
        if (at.z <= 0) break;
        out[0] = (at.x - f.left - f.width * 0.5f) / f.scale, out[1] = (at.y - f.top - f.height * 0.5f) / f.scale, out[2] = at.z;
        break;
    }
    case LogicFn::ScreenImage: { // image, x, y, width, height, anchor, color, opacity, turn, mirror, columns, rows, frame, pixel_art,
                                 // squash, squash direction, crop start, crop width, horizontal fade, crop top,
                                 // crop height, corner radius
        if (++drawn_ > kMaxDraws) break;
        const ScreenSprites::Sprite none;
        const ScreenSprites::Sprite& sprite = in[0] >= 0 && (size_t)in[0] < imageOfText_.size() ? imageOfText_[(size_t)in[0]] : none;
        if (sprite.width <= 0) break; // (no such image: load() said so in the log)
        // A sprite sheet: the picture "frame" of a grid of columns x rows (1 = top left, row by row; outside: the last)
        const int columns = std::max((int)number(in[10], 1.0, 64.0), 1), rows = std::max((int)number(in[11], 1.0, 64.0), 1);
        const int frame = std::clamp((int)number(in[12], 1.0, 4096.0), 1, columns * rows) - 1;
        const float du = (sprite.u1 - sprite.u0) / (float)columns, dv = (sprite.v1 - sprite.v0) / (float)rows;
        float u0 = sprite.u0 + du * (float)(frame % columns), v0 = sprite.v0 + dv * (float)(frame / columns);
        // Select the source window within one frame. Mirroring reverses that same window.
        const float cropWidth = number(in[17], 0, 1);
        const float cropX = number(in[16], 0, 1.0f - cropWidth);
        const float cropHeight = number(in[20], 0, 1);
        const float cropY = number(in[19], 0, 1.0f - cropHeight);
        if (cropWidth <= 0 || cropHeight <= 0) break;
        u0 += du * cropX;
        v0 += dv * cropY;
        float u1 = u0 + du * cropWidth, v1 = v0 + dv * cropHeight;
        if (in[9] != 0) std::swap(u0, u1); // mirrored: left and right swapped
        // Both 0: as large as the picture; one 0: it follows the other
        const float pictureW = (float)sprite.width * cropWidth / (float)columns, pictureH = (float)sprite.height * cropHeight / (float)rows;
        const float limit = backdropLimit(f);
        float w = number(in[3], 0.0, limit), h = number(in[4], 0.0, limit);
        const float aspect = pictureW / pictureH;
        if (w <= 0 && h <= 0) w = pictureW, h = pictureH;
        else if (w <= 0) w = h * aspect;
        else if (h <= 0) h = w / aspect;
        w *= f.scale, h *= f.scale;
        float left, top;
        place(f, in[5], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        const float turn = std::isfinite(in[8]) ? (float)std::remainder(in[8], 360.0) * 0.017453292f : 0.0f; // radians
        // Pressed flat along a direction of the screen (degrees clockwise like the turn; the shader keeps its area)
        const float squash = std::isfinite(in[14]) ? (float)std::clamp(in[14], -0.9, 0.9) : 0.0f;
        const float squashAngle = std::isfinite(in[15]) ? (float)std::remainder(in[15], 360.0) * 0.017453292f : 0.0f;
        overlay_->sprite(left, top, w, h, u0, v0, u1, v1, withAlpha(color(in[6]), number(in[7], 0.0, 1.0)), turn, in[13] != 0,
                         squash, squashAngle, number(in[18], 0, .5), turn == 0 && squash == 0 ? number(in[21], 0, 4000) * f.scale : 0);
        note(left, top, w, h);
        break;
    }
    case LogicFn::ScreenFilm: { // film, x, y, width, height, anchor, time, opacity, radius, rate -> shown
        out[0] = 0;
        if (!f.film || in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const Frame::FilmPicture picture = f.film(texts[(size_t)in[0]], in[6], in[9]);
        if (picture.width <= 0 || picture.height <= 0) break;
        float w = number(in[3], 0.0, 4000.0), h = number(in[4], 0.0, 4000.0); // (0: as large as it is, or following the other)
        const float aspect = (float)picture.width / (float)picture.height;
        if (w <= 0 && h <= 0) w = (float)picture.width, h = (float)picture.height;
        else if (w <= 0) w = h * aspect;
        else if (h <= 0) h = w / aspect;
        w *= f.scale, h *= f.scale;
        float left, top;
        place(f, in[5], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        overlay_->film(left, top, w, h, picture.u, picture.v, withAlpha(0xFFFFFFFF, number(in[7], 0.0, 1.0)), number(in[8], 0, 4000) * f.scale);
        note(left, top, w, h);
        out[0] = 1;
        break;
    }
    case LogicFn::ScreenCircle: { // x, y, size, anchor, color, opacity, stroke, share
        if (++drawn_ > kMaxDraws) break;
        const float size = number(in[2], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[3], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), size, size, left, top);
        overlay_->roundedRect(left, top, size, size, size * .5f, withAlpha(color(in[4]), number(in[5], 0, 1)),
                              number(in[6], 0, 4000) * f.scale, number(in[7], 0, 1));
        note(left, top, size, size);
        break;
    }
    default: break; // a node of another side: the compiler refuses those in a HUD graph
    }
}

ReliefView ScreenGraph::reliefView() const {
    if (scene_)
        for (const FlatLayer& layer : overlay_->flats())
            if (layer.relief == scene_ && !layer.quads.empty()) return {*scene_, layer.quads.front().x, layer.quads.front().y, layer.quads.front().w};
    return {};
}

// An image of the atlas as a texture of its own: with smaller sizes of it, and nothing of its neighbours
TextureRef ScreenGraph::pictureFor(const std::string& name) {
    if (const auto known = pictures_.find(name); known != pictures_.end()) return known->second;
    TextureRef& made = pictures_[name];
    const ScreenSprites::Sprite* sprite = sprites_ ? sprites_->find(name) : nullptr;
    if (!sprite || sprite->width <= 0) return made;
    ModelTexture texture{.width = sprite->width, .height = sprite->height};
    texture.pixels.resize((size_t)texture.width * (size_t)texture.height * 4);
    const std::vector<uint32_t> texels = sprites_->copyOf(*sprite);
    // Colors times alpha in linear light: the smaller sizes then have no dark seam around what is cut out. A table of
    // every color at every alpha, made once: a power per pixel took 30 ms in the first picture of a match
    static const std::vector<uint8_t> faded = [] {
        std::vector<uint8_t> table(256 * 256);
        for (int i = 0; i < 256; ++i) {
            const float c = (float)i / 255.0f;
            const float light = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
            for (int alpha = 0; alpha < 256; ++alpha) {
                const float l = light * (float)alpha / 255.0f;
                table[(size_t)(alpha * 256 + i)] =
                    alpha == 255 ? (uint8_t)i
                                 : (uint8_t)std::lround(255 * (l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1 / 2.4f) - 0.055f));
            }
        }
        return table;
    }();
    const auto rows = [&](int first, int end) {
        for (int y = first; y < end; ++y) {
            const uint8_t* from = (const uint8_t*)&texels[(size_t)y * (size_t)texture.width];
            uint8_t* to = &texture.pixels[(size_t)y * (size_t)texture.width * 4];
            for (int x = 0; x < texture.width; ++x, from += 4, to += 4) {
                const uint8_t* colors = &faded[(size_t)from[3] * 256];
                to[0] = colors[from[0]], to[1] = colors[from[1]], to[2] = colors[from[2]], to[3] = from[3];
            }
        }
    };
    // (a sheet of several million pixels: in strips on several cores, the picture waits for it)
    constexpr int kStrip = 256;
    std::vector<std::future<void>> helpers;
    for (int y = kStrip; y < texture.height; y += kStrip)
        helpers.push_back(std::async(std::launch::async, rows, y, std::min(y + kStrip, texture.height)));
    rows(0, std::min(kStrip, texture.height));
    for (auto& helper : helpers) helper.get();
    return made = shareTexture(std::move(texture));
}

const ReliefModel* ScreenGraph::modelOf(const Frame& f, double text, std::span<const std::string> texts) {
    if (!f.model || !(text >= 0 && text < (double)texts.size())) return nullptr;
    const std::string& file = texts[(size_t)text];
    auto known = models_.find(file);
    if (known == models_.end()) {
        const ModelData data = f.model(file);
        if (data.indices.empty()) logInfo("Screen rune: the model \"{}\" is missing", file);
        known = models_.emplace(file, reliefModelOf(data)).first;
    }
    return &known->second;
}

// A color of the rune (the number of its text) as linear light: r, g, b
void ScreenGraph::linearColor(double color, float* to) const {
    const uint32_t rgb = color >= 0 && color < (double)colors_.size() ? colors_[(size_t)color] : 0xFFFFFFu;
    for (int i = 0; i < 3; ++i) {
        const float c = (float)(rgb >> (16 - 8 * i) & 255) / 255.0f;
        to[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
}

bool ScreenGraph::tint(ReliefInstance& shown, double color, double glow, double opacity) const {
    linearColor(color, shown.tint);
    shown.tint[3] = number(opacity, 0, 1);
    shown.glow = number(glow, 0, 8);
    return shown.tint[3] > 0;
}

void ScreenGraph::beginDepthScene(const Frame& f, const double* in) {
    // x, y; eye x, y, distance; pixels per metre; depth, front; sky angle, daylight; waterline, shallows; time, wind,
    // brightness, saturation
    if (scene_ || ++drawn_ > kMaxDraws) return;
    const float ppm = std::max(number(in[5], 0.01, 4096), 0.01f) * f.scale;
    auto picture = std::make_shared<ReliefPicture>();
    picture->open = true;
    picture->eyeX = number(in[2], -65536, 65536), picture->eyeY = number(in[3], -65536, 65536);
    picture->distance = std::max(number(in[4], 1, 4096), 1.0f);
    picture->depth = std::max(number(in[6], 1, 4096), 1.0f), picture->front = number(in[7], 0, 4096);
    picture->waterline = number(in[10], -65536, 65536), picture->shallows = number(in[11], 0, 256);
    picture->time = number(in[12], 0, 1e6), picture->wind = number(in[13], -1, 1);
    picture->brightness = number(in[14], 0, 3), picture->saturation = number(in[15], 0, 2);
    const auto curve = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    if (air_[3] > 0) picture->air = {curve(air_[0]), curve(air_[1]), curve(air_[2])};
    // The renderer reads the scale and the place of the plane from the first rectangle, that of the ground: here one that
    // only stands for it, 100 m wide around the point the eye looks at
    constexpr float kWide = 100;
    picture->groundLeft = picture->eyeX - kWide / 2, picture->groundTop = picture->eyeY, picture->groundWidth = kWide;
    FlatLayer& layer = overlay_->beginFlat(f.left, f.top, f.width, f.height);
    layer.lit = false;
    const float angle = number(in[8], 0, 180) * 0.017453293f;
    layer.sky = {-std::cos(angle), std::sin(angle), number(in[9], 0, 1)};
    layer.rect(f.left + f.width * 0.5f + number(in[0], -16384, 16384) * f.scale - kWide / 2 * ppm,
               f.top + f.height * 0.5f + number(in[1], -16384, 16384) * f.scale, kWide * ppm, 1, 0);
    layer.relief = picture;
    scene_ = std::move(picture);
    note(f.left, f.top, f.width, f.height);
}

void ScreenGraph::drawSceneBody(const Frame& f, const double* in, double* out, std::span<const std::string> texts) {
    // scene, x, y, z, size, yaw; level, depth, stones, roughness; rock, low, groove, cover, dry; color, glow, opacity -> shown
    out[0] = 0;
    if (!scene_ || !f.scene || !(in[0] >= 0 && in[0] < (double)texts.size()) || ++modelsShown_ > kMaxModels) return;
    const auto step = [](double v, double lo, double hi) { return std::round(std::max(number(v, lo, hi), (float)lo) * 100.0f) / 100.0f; };
    const auto tone = [](double v) { return std::isfinite(v) ? (uint32_t)std::clamp(v, 0.0, 16777215.0) : 0u; };
    const SceneBodies::Look look{step(in[6], -4096, 4096), step(in[7], 2, 64), step(in[8], 3, 64), step(in[9], 0, 1),
                                 tone(in[10]), tone(in[11]), tone(in[12]), tone(in[13]), tone(in[14])};
    ReliefInstance shown;
    shown.mesh = sceneBodies_.bodyOf(f.scene(texts[(size_t)in[0]]), look, f.waitForScene);
    if (!shown.mesh) return;
    out[0] = 1;
    ReliefPose pose;
    pose.position = {number(in[1], -65536, 65536), number(in[2], -65536, 65536), number(in[3], -4096, 4096)};
    pose.size = number(in[4], 0, 1000);
    pose.yaw = std::isfinite(in[5]) ? (float)std::remainder(in[5], 360.0) * 0.017453293f : 0.0f;
    if (pose.size <= 0 || !tint(shown, in[15], in[16], in[17])) return;
    placeRelief(shown, pose);
    scene_->instances.push_back(std::move(shown));
}

void ScreenGraph::drawModel(const Frame& f, const double* in, std::span<const std::string> texts) {
    // model, x, y, z, size, yaw, pitch, roll, mirror, squash, squash direction, stretch, image, columns, rows, frame, color, glow, opacity
    const ReliefModel* found = scene_ && ++modelsShown_ <= kMaxModels ? modelOf(f, in[0], texts) : nullptr;
    if (!found) return;
    const ReliefModel& model = *found;
    constexpr float kDegree = 0.017453293f;
    const auto angle = [&](double degrees) { return std::isfinite(degrees) ? (float)std::remainder(degrees, 360.0) * kDegree : 0.0f; };
    ReliefPose pose;
    pose.position = {number(in[1], -65536, 65536), number(in[2], -65536, 65536), number(in[3], -4096, 4096)};
    pose.size = number(in[4], 0, 1000), pose.stretch = number(in[11], 0, 1000);
    pose.yaw = angle(in[5]), pose.pitch = angle(in[6]), pose.roll = angle(in[7]), pose.mirror = in[8] != 0;
    pose.squash = number(in[9], -0.9, 0.9), pose.squashDirection = angle(in[10]);
    ReliefInstance shown;
    if (pose.size <= 0 || pose.stretch <= 0 || !tint(shown, in[16], in[17], in[18])) return;
    placeRelief(shown, pose);
    if (model.body) {
        shown.mesh = model.body;
        scene_->instances.push_back(shown);
    }
    if (!model.picture) return;
    shown.mesh = model.picture;
    shown.image = in[12] >= 0 && in[12] < (double)texts.size() ? pictureFor(texts[(size_t)in[12]]) : nullptr;
    // (number: 0 for what is none)
    const int columns = std::max((int)number(in[13], 1, 64), 1), rows = std::max((int)number(in[14], 1, 64), 1);
    const int frame = std::clamp((int)number(in[15], 1, 4096), 1, columns * rows) - 1;
    shown.cell[2] = 1.0f / (float)columns, shown.cell[3] = 1.0f / (float)rows;
    shown.cell[0] = (float)(frame % columns) * shown.cell[2], shown.cell[1] = (float)(frame / columns) * shown.cell[3];
    scene_->instances.push_back(std::move(shown));
}

// ---------------------------------------------------------------------------------------------------------------------
// ScreenSprites: the images of a screen rune in one atlas
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr int kMaxAtlasHeight = 16384; // 256 MiB
constexpr int kWidestAtlas = 12288;     // ... of a project whose images need more than that (768 MiB at most),
constexpr int kAtlasWidens = 1024;      // in steps: no more memory than they need

// Half the size (mean of 2 x 2)
ImageFile halved(ImageFile image) {
    ImageFile half{.width = std::max(image.width / 2, 1), .height = std::max(image.height / 2, 1), .channels = 4};
    half.pixels.resize((size_t)half.width * half.height * 4);
    for (int y = 0; y < half.height; ++y)
        for (int x = 0; x < half.width; ++x)
            for (int c = 0; c < 4; ++c) {
                int sum = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                        sum += image.pixels[((size_t)std::min(2 * y + dy, image.height - 1) * image.width +
                                             (size_t)std::min(2 * x + dx, image.width - 1)) * 4 + (size_t)c];
                half.pixels[((size_t)y * half.width + (size_t)x) * 4 + (size_t)c] = (uint8_t)(sum / 4);
            }
    half.frames = image.frames; // (the cells stay where they were, at half the size)
    half.cells = std::move(image.cells);
    for (PictureHand& h : half.cells.hands) h.x /= 2, h.y /= 2;
    return half;
}

// An image of the project as RGBA bytes, halved until no side is longer than maxSpriteSide
ImageFile shrunk(ImageFile image, int maxSpriteSide) {
    while (image.width > maxSpriteSide || image.height > maxSpriteSide) image = halved(std::move(image));
    return image;
}

// A pixel picture that names an image for its pixels (its line "image", renderer/image/ImageFile.h): that image with
// the cells the picture says; invalid if it is missing
ImageFile withPixelsOf(ImageFile picture, const ScreenSprites::Files& files) {
    ImageFile image = decodeImageFile(files(picture.image), 4);
    if (!image.valid() || !image.image.empty()) return {};
    image.frames = image.width % std::max(1, picture.frames) == 0 ? std::max(1, picture.frames) : 1;
    image.cells = std::move(picture.cells);
    image.image = std::move(picture.image);
    return image;
}

// The image of a file as the atlas holds it (before it is halved for lack of room)
ImageFile spriteImage(const std::string& name, const ScreenSprites::Files& files, int maxSpriteSide) {
    ImageFile image = decodeImageFile(files(name), 4);
    if (!image.image.empty()) image = withPixelsOf(std::move(image), files); // (a picture drawn as another file)
    return shrunk(std::move(image), maxSpriteSide);
}

// Unpacked beside each other: dozens of large ones took a second or more one after the other
void beside(size_t count, const std::function<void(size_t)>& one) {
    std::atomic<size_t> next = 0;
    auto work = [&] {
        for (size_t i; (i = next++) < count;) one(i);
    };
    std::vector<std::future<void>> helpers; // (they end with this function)
    const size_t most = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
    for (size_t i = 1; i < std::min(count, most); ++i) helpers.push_back(std::async(std::launch::async, work));
    work();
}
} // namespace

struct ScreenSprites::State {
    struct Source {
        int                   halvings = 0; // for lack of room in the atlas
        std::vector<uint32_t> kept;         // its pixels, once asked for (a built-in look: always, it has no file)
        std::vector<uint32_t> bottom;       // its lowest row
        bool                  look = false, wanted = false;
    };
    std::vector<std::pair<std::string, Sprite>> sprites;
    std::vector<Source>                         sources; // by Sprite::index
    std::vector<uint64_t>                       opaque;  // a bit for every pixel of the atlas
    std::vector<uint32_t>                       atlas;
    Files                                       files;
    std::mutex                                  mutex; // of kept
    uint64_t                                    key = 0;
    int                                         width = 0, height = 0, maxSpriteSide = 0;

    int left(const Sprite& s) const { return (int)std::lround(s.u0 * (float)width); }
    int top(const Sprite& s) const { return (int)std::lround(s.v0 * (float)height); }
    // The pixels of a sprite as they stand in the atlas, read from its file; blank if that is gone or another one
    std::vector<uint32_t> read(const Sprite& s) const {
        std::vector<uint32_t> out((size_t)s.width * (size_t)s.height, 0u);
        const std::string& name = sprites[(size_t)s.index].first;
        ImageFile image = files ? spriteImage(name, files, maxSpriteSide) : ImageFile{};
        for (int i = 0; image.valid() && i < sources[(size_t)s.index].halvings; ++i) image = halved(std::move(image));
        if (image.valid() && image.width == s.width && image.height == s.height)
            std::memcpy(out.data(), image.pixels.data(), out.size() * 4);
        else
            logInfo("Screen rune: the image \"{}\" cannot be read again", name);
        return out;
    }
    void copyFromAtlas(const Sprite& s, uint32_t* to) const {
        for (int row = 0; row < s.height; ++row)
            std::memcpy(to + (size_t)row * (size_t)s.width,
                        atlas.data() + (size_t)(top(s) + row) * (size_t)width + (size_t)left(s), (size_t)s.width * 4);
    }
    void copyToAtlas(const Sprite& s, const uint32_t* from) {
        for (int row = 0; row < s.height; ++row)
            std::memcpy(atlas.data() + (size_t)(top(s) + row) * (size_t)width + (size_t)left(s),
                        from + (size_t)row * (size_t)s.width, (size_t)s.width * 4);
    }
};

uint64_t ScreenSprites::key() const { return state_ ? state_->key : 0; }
int ScreenSprites::width() const { return state_ ? state_->width : 0; }
int ScreenSprites::height() const { return state_ ? state_->height : 0; }
size_t ScreenSprites::count() const { return state_ ? state_->sprites.size() : 0; }

void ScreenSprites::reloadFrom(Files files) const {
    if (state_ && !state_->files) state_->files = std::move(files);
}

const std::vector<uint32_t>& ScreenSprites::atlas() const {
    static const std::vector<uint32_t> none;
    if (!state_) return none;
    State& st = *state_;
    if (st.atlas.empty() && st.files) {
        Clock clock;
        st.atlas.assign((size_t)st.width * (size_t)st.height, 0u);
        // (each into its own rectangle: no two threads write the same pixels)
        beside(st.sprites.size(), [&](size_t i) {
            const Sprite& sprite = st.sprites[i].second;
            const State::Source& source = st.sources[i];
            if (!source.kept.empty()) st.copyToAtlas(sprite, source.kept.data());
            else st.copyToAtlas(sprite, st.read(sprite).data());
        });
        logInfo("Screen rune: {} images read again in {:.0f} ms", st.sprites.size(), clock.tick() * 1000.0f);
    }
    return st.atlas;
}

void ScreenSprites::releaseAtlas() const {
    if (!state_ || !state_->files || state_->atlas.empty()) return;
    State& st = *state_;
    std::lock_guard lock(st.mutex);
    std::vector<std::vector<uint32_t>> gone;
    for (size_t i = 0; i < st.sprites.size(); ++i) {
        State::Source& source = st.sources[i];
        const Sprite& sprite = st.sprites[i].second;
        if (source.look) continue;
        if (!source.wanted) {
            if (!source.kept.empty()) gone.push_back(std::exchange(source.kept, {}));
        }
        else if (source.kept.empty()) {
            source.kept.resize((size_t)sprite.width * (size_t)sprite.height);
            st.copyFromAtlas(sprite, source.kept.data());
        }
    }
    gone.push_back(std::exchange(st.atlas, {}));
    // (giving back a quarter of a gigabyte takes the system 25 ms, and a match has just begun: not in this picture)
    std::thread([gone = std::move(gone)] {}).detach();
}

void ScreenSprites::keep(std::span<const std::string> names) const {
    for (const std::string& name : names)
        if (const Sprite* s = name.empty() ? nullptr : find(name)) {
            std::lock_guard lock(state_->mutex);
            State::Source& source = state_->sources[(size_t)s->index];
            source.wanted = true;
            if (source.kept.empty() && state_->atlas.empty()) source.kept = state_->read(*s);
        }
}

ScreenSprites::Texels ScreenSprites::texels(const Sprite& sprite) const {
    if (!state_) return {};
    State& st = *state_;
    std::lock_guard lock(st.mutex);
    State::Source& source = st.sources[(size_t)sprite.index];
    if (source.kept.empty()) {
        if (!st.atlas.empty())
            return {st.atlas.data() + (size_t)st.top(sprite) * (size_t)st.width + (size_t)st.left(sprite), st.width};
        source.kept = st.read(sprite);
        source.wanted = true;
    }
    return {source.kept.data(), sprite.width};
}

std::vector<uint32_t> ScreenSprites::copyOf(const Sprite& sprite) const {
    if (!state_) return {};
    State& st = *state_;
    std::lock_guard lock(st.mutex);
    if (const State::Source& source = st.sources[(size_t)sprite.index]; !source.kept.empty()) return source.kept;
    if (st.atlas.empty()) return st.read(sprite);
    std::vector<uint32_t> out((size_t)sprite.width * (size_t)sprite.height);
    st.copyFromAtlas(sprite, out.data());
    return out;
}

bool ScreenSprites::opaque(int x, int y) const {
    if (!state_ || x < 0 || y < 0 || x >= state_->width || y >= state_->height) return false;
    const size_t at = (size_t)y * (size_t)state_->width + (size_t)x;
    return state_->opaque[at / 64] >> (at % 64) & 1;
}

std::span<const uint32_t> ScreenSprites::bottomRow(const Sprite& sprite) const {
    if (!state_) return {};
    return state_->sources[(size_t)sprite.index].bottom;
}

namespace {
// Mixes bytes into a key, eight at a time: tens of megabytes of images in a few milliseconds
uint64_t mixed(uint64_t key, const void* data, size_t size) {
    const uint8_t* bytes = (const uint8_t*)data;
    auto mix = [&](uint64_t word) {
        key = (key ^ word) * 0x9E3779B97F4A7C15ull;
        key ^= key >> 32;
    };
    mix(size);
    for (; size >= 8; size -= 8, bytes += 8) {
        uint64_t word;
        std::memcpy(&word, bytes, 8);
        mix(word);
    }
    uint64_t rest = 0;
    std::memcpy(&rest, bytes, size);
    mix(rest);
    return key;
}
} // namespace

void ScreenSprites::build(const ContentPack& pack, bool withFlatLooks, std::span<const std::string> skip, int imageLimit,
                          const ScreenSprites* known) {
    const int maxHeight = std::min(kMaxAtlasHeight, imageLimit);
    std::vector<std::pair<std::string, ImageFile>> looks;
    if (withFlatLooks) looks = flatLooks(pack.templates);
    // What the atlas is made of, in an order that does not depend on that of the files
    uint64_t key = mixed(1, &maxHeight, sizeof maxHeight);
    std::vector<const ContentPack::File*> parts;
    for (const ContentPack::File& file : pack.files)
        if (isImageFileName(file.name) && std::ranges::find(skip, file.name) == skip.end()) parts.push_back(&file);
    std::ranges::sort(parts, {}, [](const ContentPack::File* file) -> const std::string& { return file->name; });
    for (const ContentPack::File* file : parts)
        key = mixed(mixed(key, file->name.data(), file->name.size()), file->bytes.data(), file->bytes.size());
    // (a pixel picture may take its pixels from an image that is skipped itself: withPixelsOf)
    if (std::ranges::any_of(parts, [](const ContentPack::File* file) { return !file->name.ends_with(".png"); }))
        for (const ContentPack::File& file : pack.files)
            if (std::ranges::find(skip, file.name) != skip.end())
                key = mixed(mixed(key, file.name.data(), file.name.size()), file.bytes.data(), file.bytes.size());
    for (const auto& [name, image] : looks)
        if (image.valid()) key = mixed(mixed(key, name.data(), name.size()), image.pixels.data(), image.pixels.size());
    key = std::max<uint64_t>(key, 1);
    if (known && known->key() == key) {
        const ScreenSprites same = *known; // (it may be this one)
        *this = same;
        return;
    }
    const auto made = std::make_shared<State>();
    State& st = *made;
    st.key = key;
    const int maxSpriteSide = maxHeight < 8192 ? 2048 : 3840;
    st.maxSpriteSide = maxSpriteSide;
    // The images in rows ("shelves"), the tallest first. One pixel of room
    // around everything in the atlas
    struct Loaded {
        std::string name;
        ImageFile   image;
        int         x = 0, y = 0, halvings = 0;
        bool        look = false;
    };
    std::vector<Loaded> images;
    for (const ContentPack::File& file : pack.files)
        if (isImageFileName(file.name) && std::ranges::find(skip, file.name) == skip.end()) images.push_back({file.name, {}});
    const Files fromPack = [&pack](const std::string& name) {
        const auto file = std::ranges::find(pack.files, name, &ContentPack::File::name);
        return file == pack.files.end() ? std::vector<uint8_t>() : file->bytes;
    };
    beside(images.size(), [&](size_t i) { images[i].image = spriteImage(images[i].name, fromPack, maxSpriteSide); });
    std::erase_if(images, [](const Loaded& loaded) {
        if (!loaded.image.valid()) logInfo("Screen rune: the image \"{}\" cannot be read", loaded.name);
        return !loaded.image.valid();
    });
    for (auto& [name, image] : looks)
        if (image.valid()) images.push_back({.name = name, .image = std::move(image), .look = true});
    // Finds every image its place. Without room for all: false, or with leaveOut only those that fit remain
    auto arrange = [&](bool leaveOut) {
        std::ranges::stable_sort(images, [](const Loaded& a, const Loaded& b) {
            if (a.image.height != b.image.height) return a.image.height > b.image.height;
            return a.image.width > b.image.width;
        });
        // Every shelf describes a free strip from x to the right edge. When a
        // shorter picture fits, keep the space underneath for later pictures too.
        struct Shelf { int x, y, height; };
        const int first = images.empty() ? 1 : images.front().image.height;
        std::vector<Shelf> shelves{{1, 1, first}};
        st.height = first + 2;
        const size_t out = std::erase_if(images, [&](Loaded& loaded) {
            const ImageFile& image = loaded.image;
            auto shelf = std::ranges::find_if(shelves, [&](Shelf row) {
                return row.height >= image.height && row.x + image.width + 1 <= st.width;
            });
            if (shelf == shelves.end()) {
                if (st.height + image.height + 2 > maxHeight) {
                    if (!leaveOut) return st.height = maxHeight + 1, false; // (too high from now on: the caller tries again)
                    logInfo("Screen rune: no room left for the image \"{}\" ({} x {})", loaded.name, image.width, image.height);
                    return true;
                }
                shelves.push_back({1, st.height + 1, image.height});
                st.height += image.height + 2;
                shelf = std::prev(shelves.end());
            }
            loaded.x = shelf->x;
            loaded.y = shelf->y;
            shelf->x += image.width + 2;
            const int room = shelf->height - image.height - 2;
            if (room > 0) {
                shelf->height = image.height;
                shelves.insert(shelf, {loaded.x, loaded.y + image.height + 2, room});
            }
            return false;
        });
        return out == 0 && st.height <= maxHeight;
    };
    // Many large images get a wider atlas first, where the GPU can hold it
    st.width = kAtlas;
    if (maxHeight == kMaxAtlasHeight)
        while (!arrange(false) && st.width < kWidestAtlas) st.width += kAtlasWidens;
    // A GPU with smaller textures gets the largest images at half the size (with their normal maps, which must match)
    // before any image is missing
    while (!arrange(false)) {
        auto area = [](const Loaded& l) { return l.image.width * l.image.height; };
        const auto largest = std::ranges::max_element(images, {}, area);
        if (area(*largest) <= 512 * 512) {
            arrange(true);
            break;
        }
        const std::string name = largest->name, normals = normalMapOf(name);
        logInfo("Screen rune: the image \"{}\" at half the size, the images do not fit into {} rows", name, maxHeight);
        for (Loaded& loaded : images)
            if (loaded.name == name || loaded.name == normals)
                loaded.image = halved(std::move(loaded.image)), ++loaded.halvings;
    }
    st.atlas.assign((size_t)st.width * (size_t)st.height, 0u);
    auto rect = [&](int x0, int y0, int w, int h) {
        return Sprite{(float)x0 / (float)st.width, (float)y0 / (float)st.height, (float)(x0 + w) / (float)st.width,
                      (float)(y0 + h) / (float)st.height, w, h};
    };
    for (Loaded& loaded : images) {
        ImageFile& image = loaded.image;
        for (int row = 0; row < image.height; ++row) {
            const size_t at = (size_t)(loaded.y + row) * (size_t)st.width + (size_t)loaded.x;
            std::memcpy(&st.atlas[at], &image.pixels[(size_t)row * image.width * 4], (size_t)image.width * 4);
        }
        State::Source source{.halvings = loaded.halvings, .look = loaded.look};
        const uint32_t* last = &st.atlas[(size_t)(loaded.y + image.height - 1) * (size_t)st.width + (size_t)loaded.x];
        source.bottom.assign(last, last + image.width);
        if (loaded.look) {
            source.kept.resize((size_t)image.width * (size_t)image.height);
            std::memcpy(source.kept.data(), image.pixels.data(), source.kept.size() * 4);
        }
        st.sources.push_back(std::move(source));
        st.sprites.emplace_back(loaded.name, rect(loaded.x, loaded.y, image.width, image.height));
        Sprite& sprite = st.sprites.back().second;
        sprite.index = (int)st.sprites.size() - 1;
        sprite.frames = std::max(1, image.frames);
        sprite.cells = std::move(image.cells);
        sprite.pixelsOf = std::move(image.image);
        std::vector<uint8_t>().swap(image.pixels); // (not the atlas and every image of it at once)
    }
    // What of the atlas is at least half opaque: a bit per pixel. In pieces beside each other, without a branch - a
    // pixel at a time over a hundred million of them took a tenth of a second
    st.opaque.assign((st.atlas.size() + 63) / 64, 0u);
    constexpr size_t kWords = 16384; // (a megapixel)
    beside((st.opaque.size() + kWords - 1) / kWords, [&](size_t piece) {
        for (size_t w = piece * kWords, end = std::min(w + kWords, st.opaque.size()); w < end; ++w) {
            uint64_t bits = 0;
            for (size_t i = w * 64, k = 0; k < 64 && i < st.atlas.size(); ++i, ++k) bits |= (uint64_t)(st.atlas[i] >> 31) << k;
            st.opaque[w] = bits;
        }
    });
    // Pictures with a normal map beside them (a map in 2D lights them with it) - one whose pixels are another image:
    // the normal map of that one
    for (auto& [name, sprite] : st.sprites) {
        const std::string normals = normalMapOf(name), ofPixels = sprite.pixelsOf.empty() ? normals : normalMapOf(sprite.pixelsOf);
        for (const auto& [other, map] : st.sprites)
            if ((other == normals || other == ofPixels) && map.width == sprite.width && map.height == sprite.height) {
                sprite.normals = true;
                sprite.normalDu = map.u0 - sprite.u0;
                sprite.normalDv = map.v0 - sprite.v0;
            }
    }
    state_ = made;
}

const ScreenSprites::Sprite* ScreenSprites::find(std::string_view name) const {
    if (!state_) return nullptr;
    for (const auto& [key, sprite] : state_->sprites)
        if (key == name) return &sprite;
    return nullptr;
}

namespace {
// An RGBA colour faded to alpha (0..1) of its own opacity
uint32_t faded(uint32_t rgba, float alpha) {
    const float a = (float)(rgba & 0xFF) * std::clamp(alpha, 0.0f, 1.0f);
    return (rgba & 0xFFFFFF00u) | (uint32_t)std::lround(a);
}

} // namespace

void ScreenGraph::drawLine(const Frame& f, const double* in, double* out) {
    const int list = (int)std::lround(number(in[0], 1.0, 3.0));
    const std::span<const Frame::Line> lines = list == 1 ? f.roster : list == 2 ? f.messages : f.chat;
    if (!std::isfinite(in[1]) || in[1] < 1 || in[1] >= (double)lines.size() + 1) return;
    const Frame::Line& line = lines[(size_t)in[1] - 1];
    if (line.alpha <= 0) return; // (faded out)
    const float s = number(in[6], 0.4, 6.0) * f.scale, lh = Overlay::lineHeight(s);
    const float width = number(in[5], 40.0, 4000.0) * f.scale;
    float w = width, h = 0, left, top;
    std::vector<std::string> pieces;
    float nameWidth = 0;
    if (list == 1) {
        h = lh + 8 * s;
    } else if (list == 2) {
        w = Overlay::textWidth(line.text, s) + 12 * s;
        h = lh + 6 * s;
    } else {
        nameWidth = line.name.empty() ? 0.0f : Overlay::textWidth(line.name, s, FontStyle::Bold) + 5 * s;
        pieces = wrapped(line.body, nameWidth, 12 * s, width - 12 * s, s);
        h = (float)pieces.size() * (lh + 2 * s) + 4 * s;
    }
    place(f, in[4], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
    if (list == 1) { // a player: its color, its name (the own one lit), race and side at the right
        if (line.me) overlay_->rect(left, top, w, h - 2 * s, 0xFFFFFF14);
        overlay_->rect(left + 8 * s, top + 4 * s, lh - 4 * s, lh - 4 * s, faded(line.ink, 1.0f));
        const std::string name = line.me ? line.text + tr("  (you)") : line.computer ? line.text + tr("  (NPC)") : line.text;
        overlay_->text(left + 8 * s + lh + 4 * s, top + 2 * s, name, line.computer ? UiColor::kTextDim : UiColor::kText, s);
        overlay_->text(left + w - 8 * s - Overlay::textWidth(line.detail, s), top + 2 * s, line.detail, UiColor::kTextDim, s);
    } else if (list == 2) { // a message: on a dark ground, fading
        overlay_->rect(left, top, w, lh + 4 * s, faded(0x00000070, line.alpha));
        overlay_->text(left + 6 * s, top + 2 * s, line.text, faded(line.ink, line.alpha), s);
    } else { // a chat line: on a dark ground the width wide, who wrote it, the text in lines
        overlay_->rect(left, top, w, h, faded(0x00000060, line.alpha));
        float y = top + 2 * s;
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (i == 0 && !line.name.empty())
                overlay_->text(left + 6 * s, y, line.name, faded(line.nameInk, line.alpha), s, true, FontStyle::Bold);
            overlay_->text(left + 6 * s + (i == 0 ? nameWidth : 12 * s), y, pieces[i], faded(line.ink, line.alpha), s);
            y += lh + 2 * s;
        }
    }
    note(left, top, w, h);
    out[0] = h / f.scale;
    out[1] = 1;
}
