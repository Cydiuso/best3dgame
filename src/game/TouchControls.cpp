#include "game/TouchControls.h"

#include <algorithm>
#include <cmath>

#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

namespace {
// Drehung beim Wischen: ein Wisch über die ganze Bildschirmhöhe dreht so weit (Bogenmaß) – unabhängig von der
// Auflösung des Handys
constexpr float kLookRadiansPerHeight = 2.4f;
constexpr float kRadiansPerMouseCount = 0.002f; // wie kMouseSens in Player.cpp: Input rechnet in Mauszählern
constexpr float kStickDeadZone = 0.3f;          // Anteil des Radius ohne Bewegung (ruhiger Daumen)
constexpr float kStickDiagonal = 0.38f;         // ~sin 22,5°: ab hier zählt die Nebenrichtung (acht Richtungen)
constexpr float kSprintBeyond = 1.25f;          // so weit über den Ring hinaus gezogen = sprinten
constexpr float kButtonGrab = 1.2f;             // Knöpfe reagieren etwas außerhalb ihres Kreises (dicke Daumen)
constexpr float kStickZone = 0.45f;             // linker Anteil der Breite, in dem ein Daumen den Stick greift

// Farben: dunkle, halb durchsichtige Flächen mit Bronze-Rand wie die übrige Oberfläche (UiColor), gedrückt heller
constexpr uint32_t kFill = 0x14100C70;
constexpr uint32_t kFillPressed = 0x6E4424B0; // UiColor::kButtonHot, durchsichtiger
constexpr uint32_t kRim = 0x5A4632C0;         // UiColor::kPanelBorder, durchsichtiger
constexpr uint32_t kKnob = 0xF2EBDD90;        // UiColor::kText, durchsichtig

// Kreis bzw. Ring aus waagerechten Streifen (die Oberfläche kennt nur Rechtecke)
void disc(Overlay& o, float cx, float cy, float r, uint32_t rgba) {
    const int strips = std::max(12, (int)(r / 2.0f));
    const float h = 2.0f * r / (float)strips;
    for (int i = 0; i < strips; ++i) {
        const float y = cy - r + (float)i * h, dy = y + 0.5f * h - cy;
        const float half = std::sqrt(std::max(r * r - dy * dy, 0.0f));
        o.rect(cx - half, y, 2.0f * half, h, rgba);
    }
}
void ring(Overlay& o, float cx, float cy, float r, float thickness, uint32_t rgba) {
    const int strips = std::max(12, (int)(r / 2.0f));
    const float h = 2.0f * r / (float)strips, inner = r - thickness;
    for (int i = 0; i < strips; ++i) {
        const float y = cy - r + (float)i * h, dy = y + 0.5f * h - cy;
        const float outer = std::sqrt(std::max(r * r - dy * dy, 0.0f));
        if (std::abs(dy) >= inner) {
            o.rect(cx - outer, y, 2.0f * outer, h, rgba);
            continue;
        }
        const float in = std::sqrt(inner * inner - dy * dy);
        o.rect(cx - outer, y, outer - in, h, rgba);
        o.rect(cx + in, y, outer - in, h, rgba);
    }
}
} // namespace

void TouchControls::layout(float width, float height, float s) {
    width_ = width;
    height_ = height;
    scale_ = s;
    stickRadius_ = 80 * s;
    stickHomeX_ = 200 * s;
    stickHomeY_ = height - 190 * s;
    // Rechte Hand: der große Angriffsknopf unter dem Daumen, die anderen im Bogen darum
    buttons_ = {{
        {Control::Attack, width - 140 * s, height - 170 * s, 66 * s, "Angriff", 0},
        {Control::Jump, width - 285 * s, height - 105 * s, 46 * s, "Springen", 0x20},
        {Control::Use, width - 270 * s, height - 270 * s, 42 * s, "Benutzen", 'E'},
        {Control::Menu, width * 0.5f - 52 * s, 42 * s, 30 * s, "Menü", 0x1B},
        {Control::Bag, width * 0.5f + 52 * s, 42 * s, 30 * s, "Tasche", 'C'},
    }};
}

const TouchControls::Button* TouchControls::button(Control control) const {
    for (const Button& b : buttons_)
        if (b.control == control) return &b;
    return nullptr;
}

bool TouchControls::held(Control control) const {
    return std::ranges::any_of(fingers_, [&](const Finger& f) { return f.control == control; });
}

TouchControls::Control TouchControls::controlAt(float x, float y) const {
    for (const Button& b : buttons_) {
        const float dx = x - b.x, dy = y - b.y, grab = b.r * kButtonGrab;
        if (dx * dx + dy * dy <= grab * grab) return b.control;
    }
    // Linke Seite: Stick (ein zweiter Finger dort dreht die Kamera), sonst Kamera
    if (x < width_ * kStickZone && !held(Control::Stick)) return Control::Stick;
    return Control::Look;
}

void TouchControls::releaseAll(Input& input) {
    for (size_t i = 0; i < kKeys.size(); ++i)
        if (sentKeys_[i]) input.injectKey(kKeys[i], false);
    if (sentMouse_) input.injectMouseButton(false);
    sentKeys_.fill(false);
    sentMouse_ = false;
    fingers_.clear();
    knobX_ = knobY_ = 0;
    sprinting_ = false;
}

void TouchControls::update(Input& input, float width, float height, float scale, bool playing) {
    const bool wasActive = active_;
    active_ = playing && input.touchUsed();
    if (!active_) {
        if (wasActive) releaseAll(input);
        return;
    }
    layout(width, height, scale);
    // Eben ins Spiel gewechselt: ein Antippen im Menü hat die Maustaste evtl. gedrückt hinterlassen (das Loslassen
    // kam schon im Spiel und wurde nicht weitergegeben) – sonst gäbe der erste Angriff keinen Klick
    if (!wasActive) input.injectMouseButton(false);

    // Finger zuordnen: beim Aufsetzen entscheidet die Stelle, was er bis zum Abheben steuert. Finger, die schon vor dem
    // Spiel lagen (Antippen von "Weiterspielen"), bleiben unbeachtet
    const float lookScale = kLookRadiansPerHeight / std::max(height, 1.0f) / kRadiansPerMouseCount;
    for (const Touch& t : input.touches()) {
        auto it = std::ranges::find(fingers_, t.id, &Finger::id);
        if (it == fingers_.end()) {
            if (!t.began) continue;
            const Control c = controlAt(t.x, t.y);
            if (c == Control::Stick) { // Stick entsteht unter dem Daumen, ganz auf dem Bildschirm
                stickX_ = std::clamp(t.x, stickRadius_ * 1.2f, width * kStickZone);
                stickY_ = std::clamp(t.y, height * 0.3f, height - stickRadius_ * 1.2f);
            }
            fingers_.push_back({t.id, c, t.x, t.y});
            it = fingers_.end() - 1;
        }
        Finger& f = *it;
        // Kamera: Wischen (auch mit dem Daumen auf dem Angriffsknopf, wie in Shootern)
        if (f.control == Control::Look || f.control == Control::Attack)
            input.injectLook((t.x - f.lastX) * lookScale, (t.y - f.lastY) * lookScale);
        if (f.control == Control::Stick) {
            const float dx = t.x - stickX_, dy = t.y - stickY_;
            const float length = std::sqrt(dx * dx + dy * dy);
            const float shown = std::min(length, stickRadius_) / std::max(length, 1e-3f);
            knobX_ = dx * shown;
            knobY_ = dy * shown;
            sprinting_ = length > stickRadius_ * kSprintBeyond;
        }
        f.lastX = t.x;
        f.lastY = t.y;
    }
    // Gewünschte Tasten: Stickrichtung in acht Richtungen, Knöpfe solange ein Finger darauf liegt – auch ein Finger,
    // der in diesem Frame schon wieder abgehoben hat (kurzes Tippen bei wenigen Bildern pro Sekunde): der Knopf gilt
    // dann für genau ein Frame als gedrückt
    std::array<bool, kKeys.size()> want{};
    const float length = std::sqrt(knobX_ * knobX_ + knobY_ * knobY_);
    if (length > stickRadius_ * kStickDeadZone) {
        const float nx = knobX_ / length, ny = knobY_ / length;
        want[0] = ny < -kStickDiagonal; // W: nach oben
        want[1] = nx < -kStickDiagonal; // A
        want[2] = ny > kStickDiagonal;  // S
        want[3] = nx > kStickDiagonal;  // D
        want[4] = sprinting_;           // Shift
    }
    want[5] = held(Control::Jump);
    want[6] = held(Control::Use);
    want[7] = held(Control::Menu);
    want[8] = held(Control::Bag);
    for (size_t i = 0; i < kKeys.size(); ++i)
        if (want[i] != sentKeys_[i]) input.injectKey(kKeys[i], want[i]);
    sentKeys_ = want;
    const bool attack = held(Control::Attack);
    if (attack != sentMouse_) input.injectMouseButton(attack);
    sentMouse_ = attack;

    // Abgehobene und verschwundene Finger (z. B. Systemgeste) für das nächste Frame entfernen
    std::erase_if(fingers_, [&](const Finger& f) {
        const auto t = std::ranges::find(input.touches(), f.id, &Touch::id);
        return t == input.touches().end() || t->ended;
    });
    if (!held(Control::Stick)) { // Knauf zurück in die Mitte (wird erst im nächsten Frame zu "keine Richtung")
        knobX_ = knobY_ = 0;
        sprinting_ = false;
    }
}

void TouchControls::draw(Overlay& o) const {
    if (!active_) return;
    const float s = scale_;
    // Stick: ruht unten links, liegt ein Daumen darauf, dort, wo er aufgesetzt hat
    const bool stick = held(Control::Stick);
    const float cx = stick ? stickX_ : stickHomeX_, cy = stick ? stickY_ : stickHomeY_;
    disc(o, cx, cy, stickRadius_, kFill);
    ring(o, cx, cy, stickRadius_, 3 * s, sprinting_ ? UiColor::kAccent : kRim);
    disc(o, cx + knobX_, cy + knobY_, stickRadius_ * 0.42f, sprinting_ ? UiColor::kAccent : kKnob);

    for (const Button& b : buttons_) {
        const bool pressed = held(b.control);
        disc(o, b.x, b.y, b.r, pressed ? kFillPressed : kFill);
        ring(o, b.x, b.y, b.r, 3 * s, pressed ? UiColor::kAccent : kRim);
        const float textScale = s * (b.r > 40 * s ? 1.0f : 0.8f);
        o.textCentered(b.x, b.y - Overlay::lineHeight(textScale) * 0.5f, b.label, UiColor::kText, textScale, true,
                       FontStyle::Bold);
    }
}
