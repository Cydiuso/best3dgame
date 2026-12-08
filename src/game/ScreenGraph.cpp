#include "game/ScreenGraph.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/Log.h"
#include "core/Text.h"
#include "logic/Project.h"
#include "net/Content.h"
#include "renderer/image/ImageFile.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/passes/HudRenderer.h"
#include "rules/Equipment.h"
#include "ui/Ui.h"

namespace {
constexpr int kMaxDraws = 200; // texts, bars and boxes per frame (a loop that draws without end stops here)

// A value from the graph as float: never infinity or NaN into the overlay
float number(double value, double low, double high) {
    return std::isfinite(value) ? (float)std::clamp(value, low, high) : 0.0f;
}

// Top left corner of a box of w x h pixels that sits x, y units from the anchor inside the screen. Anchor as on the
// number pad: 7 8 9 top, 4 5 6 middle, 1 2 3 bottom; left, center, right
void place(const ScreenGraph::Frame& f, double anchor, float x, float y, float w, float h, float& left, float& top) {
    const int a = std::clamp((int)std::lround(std::isfinite(anchor) ? anchor : 7.0), 1, 9);
    const int column = (a - 1) % 3, row = (a - 1) / 3; // column 0 = left; row 0 = bottom
    left = column == 0 ? x * f.scale : column == 1 ? (f.width - w) * 0.5f + x * f.scale : f.width - w - x * f.scale;
    top = row == 2 ? y * f.scale : row == 1 ? (f.height - h) * 0.5f + y * f.scale : f.height - h - y * f.scale;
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

// The text of "Draw text" with its placeholders filled in: "{}" and "{m:ss}" take the numbers in order (the first,
// then the second), "{key NAME}" the key of the action NAME of the own character
std::string filled(std::string_view pattern, const double numbers[2], const ScreenGraph::Frame& f) {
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
        } else if (what.starts_with("key ")) {
            std::string key = "-";
            for (size_t a = 0; a < f.actions.size() && a < f.actionKeys.size(); ++a)
                if (f.actions[a].name == what.substr(4)) key = f.actionKeys[a];
            out += key;
        } else { // not a placeholder: as written
            out += pattern.substr(open, close - open + 1);
        }
    }
    return out;
}
} // namespace

void ScreenGraph::clear() {
    vm_ = LogicVm();
    values_ = {};
    colors_.clear();
    buttonOfText_.clear();
    imageOfText_.clear();
    disc_ = {};
    presses_.clear();
    builtin_ = true;
}

void ScreenGraph::load(const ScreenStyle& style, const ScreenSprites* sprites) {
    clear();
    builtin_ = style.builtin;
    if (style.graph.nodes.empty()) return;
    std::vector<LogicError> errors;
    LogicContext context;
    for (const ItemDef& item : items().items) context.items.emplace_back(item.name, item.id); // "Own items" names one
    LogicProgram program = compileLogic(style.graph, context, errors, {}, NodeDomain::Screen);
    for (const LogicError& e : errors)
        logInfo("Screen rune \"{}\": error in its graph (node {}): {}", style.name, e.node, plainText(e.text));
    if (!errors.empty()) return;
    logInfo("Screen rune \"{}\": graph with {} nodes -> {} words of bytecode{}", style.name, program.nodeCount, program.code.size(),
            style.builtin ? "" : ", without the built-in HUD");
    for (const std::string& text : program.texts) { // colors are typed as "#RRGGBB" or "RRGGBB"
        double value = 0;
        const std::string hex = text.size() == 6 ? "#" + text : text;
        colors_.push_back(hex.size() == 7 && hex[0] == '#' && parseNumberText(hex, value) ? (uint32_t)value & 0xFFFFFFu : 0xFFFFFFu);
    }
    // Which text names which button (the click goes to the server as the number of the name: screenButtonNames)
    const std::vector<std::string> buttons = screenButtonNames(style.graph);
    for (const std::string& text : program.texts) {
        const auto it = std::ranges::find(buttons, text);
        buttonOfText_.push_back(it == buttons.end() || buttons.size() > 255 ? -1 : (int)(it - buttons.begin()));
    }
    // Which text names which image file
    if (sprites) disc_ = sprites->disc();
    for (const std::string& text : program.texts) {
        const ScreenSprites::Sprite* sprite = sprites ? sprites->find(text) : nullptr;
        imageOfText_.push_back(sprite ? *sprite : ScreenSprites::Sprite{});
    }
    for (const std::string& name : screenImageNames(style.graph))
        if (sprites && !sprites->find(name)) logInfo("Screen rune \"{}\": the image \"{}\" is missing", style.name, name);
    vm_.load(std::move(program));
}

void ScreenGraph::setValues(const ScreenMsg& msg) { values_ = msg; }

void ScreenGraph::signal(std::string_view name, float value) {
    if (!active()) return;
    const std::vector<std::string>& texts = vm_.program().texts;
    const auto it = std::find(texts.begin(), texts.end(), name);
    const double args[2] = {it == texts.end() ? -2.0 : (double)(it - texts.begin()), value};
    vm_.run(LogicEvent::CameraSignal, args, *this); // (without a frame: only variables are set)
}

void ScreenGraph::draw(const Frame& frame, Overlay& overlay) {
    if (!active()) return;
    frame_ = &frame;
    overlay_ = &overlay;
    drawn_ = 0;
    const double args[2] = {frame.seconds, frame.time};
    vm_.run(LogicEvent::ScreenFrame, args, *this);
    frame_ = nullptr;
    overlay_ = nullptr;
}

void ScreenGraph::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    if (fn == LogicFn::Random) {
        out[0] = in[0] + (in[1] - in[0]) * rng_.uniform();
        return;
    }
    if (fn == LogicFn::ScreenValue || fn == LogicFn::ScreenEntry) { // also while a signal runs
        out[0] = 0;
        if (in[0] < 0 || (size_t)in[0] >= texts.size()) return;
        const std::string& name = texts[(size_t)in[0]];
        if (fn == LogicFn::ScreenValue) {
            for (const ScreenMsg::Value& v : values_.values)
                if (v.name == name) out[0] = v.value;
        } else if (std::isfinite(in[1]) && in[1] >= 1) { // an entry of a list, counted from 1
            for (const ScreenMsg::List& list : values_.lists)
                if (list.name == name && (size_t)in[1] <= list.entries.size()) out[0] = list.entries[(size_t)in[1] - 1];
        }
        return;
    }
    if (!frame_) return;
    const Frame& f = *frame_;
    auto color = [&](double index) { return index >= 0 && (size_t)index < colors_.size() ? colors_[(size_t)index] : 0xFFFFFFu; };
    switch (fn) {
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
        break;
    case LogicFn::ScreenItemCount: out[0] = f.inventory && findItem((ItemId)in[0]) ? countItem(*f.inventory, (ItemId)in[0]) : 0; break;
    case LogicFn::ScreenSize:
        out[0] = f.width / f.scale;
        out[1] = f.height / f.scale;
        break;
    case LogicFn::ScreenText: { // text, number, x, y, anchor, size, color, second number
        if (in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const double numbers[2] = {in[1], in[7]};
        const std::string text = filled(texts[(size_t)in[0]], numbers, f);
        const float size = number(in[5], 0.4, 6.0) * f.scale;
        const float w = Overlay::textWidth(text, size, FontStyle::Bold), h = Overlay::lineHeight(size);
        float left, top;
        place(f, in[4], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
        overlay_->text(left, top, text, withAlpha(color(in[6]), 1.0f), size, true, FontStyle::Bold);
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
        break;
    }
    case LogicFn::ScreenBox: { // x, y, width, height, anchor, color, opacity
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[2], 1.0, 4000.0) * f.scale, h = number(in[3], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), w, h, left, top);
        overlay_->rect(left, top, w, h, withAlpha(color(in[5]), number(in[6], 0.0, 1.0)));
        break;
    }
    case LogicFn::ScreenButton: { // name, number, text, x, y, width, height, anchor, color, size -> hovered
        out[0] = 0;
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[5], 1.0, 4000.0) * f.scale, h = number(in[6], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[7], number(in[3], -4000.0, 4000.0), number(in[4], -4000.0, 4000.0), w, h, left, top);
        const bool over = f.pointerX >= left && f.pointerX < left + w && f.pointerY >= top && f.pointerY < top + h;
        out[0] = over ? 1 : 0;
        // Under the pointer a bit lighter, with a frame in the accent of the interface (as the buttons of the menus)
        const uint32_t ground = color(in[8]);
        overlay_->rect(left, top, w, h, withAlpha(over ? lighter(ground) : ground, 0.92f));
        const float edge = std::max(1.0f, std::round(f.scale));
        overlay_->outline(left, top, w, h, edge, over ? UiColor::kAccent : UiColor::kPanelBorder);
        if (in[2] >= 0 && (size_t)in[2] < texts.size() && !texts[(size_t)in[2]].empty()) {
            const double numbers[2] = {in[1], 0};
            const std::string text = filled(texts[(size_t)in[2]], numbers, f);
            const float size = number(in[9], 0.4, 6.0) * f.scale;
            overlay_->text(left + (w - Overlay::textWidth(text, size, FontStyle::Bold)) * 0.5f,
                           top + (h - Overlay::lineHeight(size)) * 0.5f, text, UiColor::kText, size, true, FontStyle::Bold);
        }
        // The click: only one per frame (the last button drawn lies on top), only a button with a name the server knows
        const int button = in[0] >= 0 && (size_t)in[0] < buttonOfText_.size() ? buttonOfText_[(size_t)in[0]] : -1;
        if (over && f.clicked && button >= 0) {
            presses_.assign(1, {(uint8_t)button, (int16_t)std::clamp(std::isfinite(in[1]) ? std::lround(in[1]) : 0L, -32000L, 32000L)});
        }
        break;
    }
    case LogicFn::ScreenImage: { // image, x, y, width, height, anchor, color, opacity
        if (++drawn_ > kMaxDraws) break;
        const ScreenSprites::Sprite none;
        const ScreenSprites::Sprite& sprite = in[0] >= 0 && (size_t)in[0] < imageOfText_.size() ? imageOfText_[(size_t)in[0]] : none;
        if (sprite.width <= 0) break; // (no such image: load() said so in the log)
        // Both 0: as large as the image; one 0: it follows the other
        float w = number(in[3], 0.0, 4000.0), h = number(in[4], 0.0, 4000.0);
        const float aspect = (float)sprite.width / (float)sprite.height;
        if (w <= 0 && h <= 0) w = (float)sprite.width, h = (float)sprite.height;
        else if (w <= 0) w = h * aspect;
        else if (h <= 0) h = w / aspect;
        w *= f.scale, h *= f.scale;
        float left, top;
        place(f, in[5], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        overlay_->sprite(left, top, w, h, sprite.u0, sprite.v0, sprite.u1, sprite.v1,
                         withAlpha(color(in[6]), number(in[7], 0.0, 1.0)));
        break;
    }
    case LogicFn::ScreenCircle: { // x, y, size, anchor, color, opacity
        if (++drawn_ > kMaxDraws || disc_.width <= 0) break;
        const float size = number(in[2], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[3], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), size, size, left, top);
        overlay_->sprite(left, top, size, size, disc_.u0, disc_.v0, disc_.u1, disc_.v1,
                         withAlpha(color(in[4]), number(in[5], 0.0, 1.0)));
        break;
    }
    default: break; // a node of another side: the compiler refuses those in a HUD graph
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// ScreenSprites: the images of a screen rune in one atlas
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
constexpr int kDisc = 256;          // pixels of the white disc
constexpr int kMaxSpriteSide = 1024; // a larger image is halved until it fits

// An image of the project as RGBA bytes, halved (mean of 2 x 2) until no side is longer than kMaxSpriteSide
ImageFile shrunk(ImageFile image) {
    while (image.width > kMaxSpriteSide || image.height > kMaxSpriteSide) {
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
        image = std::move(half);
    }
    return image;
}
} // namespace

void ScreenSprites::build(const ContentPack& pack) {
    pixels_.assign((size_t)kAtlas * kAtlas, 0u);
    sprites_.clear();
    auto rect = [](int x, int y, int w, int h) {
        return Sprite{(float)x / kAtlas, (float)y / kAtlas, (float)(x + w) / kAtlas, (float)(y + h) / kAtlas, w, h};
    };
    // The disc: white, its edge one pixel soft (the rune tints it). One pixel of room around everything in the atlas
    for (int y = 0; y < kDisc; ++y)
        for (int x = 0; x < kDisc; ++x) {
            const float dx = (float)x + 0.5f - kDisc * 0.5f, dy = (float)y + 0.5f - kDisc * 0.5f;
            const float cover = std::clamp(kDisc * 0.5f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            pixels_[(size_t)(y + 1) * kAtlas + (size_t)(x + 1)] = 0x00FFFFFFu | (uint32_t)std::lround(cover * 255.0f) << 24;
        }
    disc_ = rect(1, 1, kDisc, kDisc);

    // The images in rows ("shelves"), the tallest first
    struct Loaded {
        std::string name;
        ImageFile   image;
    };
    std::vector<Loaded> images;
    for (const ContentPack::File& file : pack.files) {
        if (!isImageFileName(file.name)) continue;
        ImageFile image = shrunk(decodeImageFile(file.bytes, 4));
        if (!image.valid()) logInfo("Screen rune: the image \"{}\" cannot be read", file.name);
        else images.push_back({file.name, std::move(image)});
    }
    std::ranges::stable_sort(images, [](const Loaded& a, const Loaded& b) { return a.image.height > b.image.height; });
    int x = kDisc + 3, y = 1, rowHeight = kDisc; // (the first row begins next to the disc)
    for (const Loaded& loaded : images) {
        const ImageFile& image = loaded.image;
        if (x + image.width + 1 > kAtlas) x = 1, y += rowHeight + 2, rowHeight = 0;
        if (y + image.height + 1 > kAtlas) {
            logInfo("Screen rune: no room left for the image \"{}\" ({} x {})", loaded.name, image.width, image.height);
            continue;
        }
        for (int row = 0; row < image.height; ++row)
            std::memcpy(&pixels_[(size_t)(y + row) * kAtlas + (size_t)x], &image.pixels[(size_t)row * image.width * 4],
                        (size_t)image.width * 4);
        sprites_.emplace_back(loaded.name, rect(x, y, image.width, image.height));
        rowHeight = std::max(rowHeight, image.height);
        x += image.width + 2;
    }
}

const ScreenSprites::Sprite* ScreenSprites::find(std::string_view name) const {
    for (const auto& [key, sprite] : sprites_)
        if (key == name) return &sprite;
    return nullptr;
}
