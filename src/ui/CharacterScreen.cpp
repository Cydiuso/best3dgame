#include "ui/CharacterScreen.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "core/Text.h"
#include "ui/ItemIcons.h"
#include "game/PlayerInventory.h"
#include "ui/Ui.h" // colors
#include "world/World.h"
#include "platform/Input.h"
#include "platform/Keys.h"
#include "renderer/overlay/Overlay.h"

namespace {
constexpr float kBlendSpeed = 4.0f;   // 1/s, the transition takes ~0.25 s
constexpr float kCameraFov = 50.0f;   // degrees, narrower than in the game: less distorted
constexpr float kCameraDistance = 3.0f;
constexpr float kCameraLift = 0.65f;  // m above the look-at point, looks slightly from above over the grass
constexpr float kLookHeight = 0.92f;  // look-at point above the feet (middle of the figure)

constexpr uint32_t kSlotBg = 0x0E0B08E6;
constexpr uint32_t kSlotBgHot = 0x2A2018F0;
constexpr uint32_t kSlotBorder = UiColor::kPanelBorder;
constexpr uint32_t kAccept = UiColor::kOk;    // item may be dropped here
constexpr uint32_t kRefuse = UiColor::kError;
constexpr uint32_t kGhost = 0xFFFFFF1C;
constexpr uint32_t kGain = 0x8FE08AFF;
constexpr uint32_t kLoss = 0xFF8A80FF;

// Equipment slots left and right of the figure, top to bottom
constexpr int kLeftColumn[] = {kSlotHead, kSlotNecklace, kSlotChest, kSlotHands, kSlotTool};
constexpr int kRightColumn[] = {kSlotLegs, kSlotFeet, kSlotRing1, kSlotRing2};

// What the items of the project need of this view
struct Needs {
    bool worn = false;  // something to wear on the body: all of its slots
    bool tool = false;  // something for the hand
    bool stats = false; // something that changes a value of the figure
    bool bag = false;   // something that does not go into the pouch
};
Needs needsOf(const ItemCatalog& catalog) {
    Needs needs;
    for (const ItemDef& item : catalog.items) {
        needs.tool |= item.kind == ItemKind::Tool;
        needs.worn |= isEquipable(item.kind) && item.kind != ItemKind::Tool;
        needs.stats |= item.stats.armor || item.stats.strength || item.stats.agility || item.stats.stamina;
        needs.bag |= item.pouch < 0;
    }
    needs.stats |= needs.worn;
    return needs;
}

uint32_t rgba(uint32_t rgb, uint32_t alpha = 0xFF) { return (rgb << 8) | alpha; }

void panel(Overlay& o, float x, float y, float w, float h, float s) {
    o.rect(x, y, w, h, UiColor::kPanel);
    o.outline(x, y, w, h, std::max(1.0f, s), UiColor::kPanelBorder);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Stats in a fixed order for display
struct StatLine {
    const char* name;
    int ItemStats::*member;
};
constexpr StatLine kStatLines[] = {
    {trKey("Armor"), &ItemStats::armor},
    {trKey("Strength"), &ItemStats::strength},
    {trKey("Agility"), &ItemStats::agility},
    {trKey("Stamina"), &ItemStats::stamina},
};
} // namespace

void CharacterScreen::open() {
    if (open_) return;
    open_ = true;
    orbit_ = 0;
    held_ = -1;
    dragging_ = rotating_ = false;
    messageText_.clear();
}

void CharacterScreen::close() {
    open_ = false;
    held_ = -1;
    dragging_ = rotating_ = false;
}

void CharacterScreen::cancelHold() {
    held_ = -1;
    dragging_ = false;
}

void CharacterScreen::update(float frameTime) {
    float target = open_ ? 1.0f : 0.0f;
    if (blend_ < target) blend_ = std::min(target, blend_ + frameTime * kBlendSpeed);
    else blend_ = std::max(target, blend_ - frameTime * kBlendSpeed);
}

Camera CharacterScreen::camera(const Camera& firstPerson, const Vec3& feet, float bodyYaw, float figureScale,
                               const World& world, float aspect) const {
    const float e = smoothstep(0.0f, 1.0f, blend_);
    if (e <= 0.0f) return firstPerson;

    // Stand in front of the figure and look back
    const float yaw = bodyYaw + orbit_;
    const Vec3 front{std::sin(yaw), 0, -std::cos(yaw)};
    // Everything scaled with the size of the figure: a small figure fills the picture just the same
    const float distance = kCameraDistance * figureScale, lift = kCameraLift * figureScale;
    const Vec3 target = feet + Vec3{0, kLookHeight * figureScale, 0};
    Vec3 pos = target + front * distance + Vec3{0, lift, 0};
    const float camYaw = yaw + kPi;
    const float camPitch = -std::atan2(lift, distance);

    // Shift sideways so the figure stands at screenX_ (there is room for the bag on the right)
    const float f = 1.0f / std::tan(radians(kCameraFov) * 0.5f);
    const float lateral = (screenX_ * 2.0f - 1.0f) * distance * aspect / f;
    pos = pos - Vec3{std::cos(camYaw), 0, std::sin(camYaw)} * lateral;
    pos.y = std::max(pos.y, world.terrain().heightAt(pos.x, pos.z) + 0.4f); // not in the ground

    Camera cam = firstPerson;
    cam.position = firstPerson.position + (pos - firstPerson.position) * e;
    cam.yaw = firstPerson.yaw + std::remainder(camYaw - firstPerson.yaw, 2.0f * kPi) * e;
    cam.pitch = lerp(firstPerson.pitch, camPitch, e);
    cam.fovYDegrees = lerp(firstPerson.fovYDegrees, kCameraFov, e);
    return cam;
}

int CharacterScreen::slotAt(float x, float y) const {
    for (const SlotRect& r : slots_)
        if (x >= r.x && x < r.x + r.size && y >= r.y && y < r.y + r.size) return r.slot;
    return -1;
}

void CharacterScreen::message(std::string text, bool error, float time) {
    messageText_ = std::move(text);
    messageError_ = error;
    messageUntil_ = time + 3.0f;
}

void CharacterScreen::tryMove(PlayerInventory& inventory, int from, int to, float time) {
    const Inventory& inv = inventory.view();
    const ItemDef* moving = findItem(inv.slots[(size_t)from]);
    const ItemDef* other = findItem(inv.slots[(size_t)to]);
    if (!moving) return;
    if (!slotAccepts(to, moving->id)) {
        message(trf("{} does not fit the slot \"{}\".", tr(moving->name), tr(slotName(to))), true, time);
    } else if (other && !slotAccepts(from, other->id)) {
        message(trf("{} does not fit the slot \"{}\".", tr(other->name), tr(slotName(from))), true, time);
    } else if (!inventory.move(from, to)) {
        message(tr("One moment, the server is still answering ..."), true, time);
    }
}

bool CharacterScreen::draw(Overlay& o, const Input& input, PlayerInventory& inventory, const Info& info,
                           float s, float W, float H, float time, float leftRoom) {
    const Inventory& inv = inventory.view();
    const float lh = Overlay::lineHeight(s);
    const float S = (float)(kItemIconPixels * 4 + 6) * s; // slot size: icon + margin
    const float gap = 6 * s, pad = 14 * s;

    // --- Layout: bag + stats on the right, the figure with its slots on the left ---
    const Needs needs = needsOf(items());
    const float gridW = kBagColumns * S + (kBagColumns - 1) * gap;
    const float bagH = needs.bag ? pad + lh + 10 * s + kBagRows * S + (kBagRows - 1) * gap + pad : 0.0f;
    const float statsH = pad + (needs.stats ? lh + 8 * s + (float)std::size(kStatLines) * (lh + 6 * s) + 8 * s : 0.0f) + 30 * s + pad;
    const float statsTop = needs.bag ? bagH + 10 * s : 0.0f;
    panelW_ = gridW + 2 * pad;
    panelH_ = statsTop + statsH;
    panelX_ = W - panelW_ - 20 * s;
    panelY_ = std::max(16 * s, (H - panelH_) * 0.5f);

    // The figure stands in the middle of what is left of the bag, at least so far right that the left column (at its
    // closest to the figure) leaves leftRoom free; the columns stand apart as far as that room allows
    const float cx = std::max({panelX_ * 0.5f, S + 40 * s, leftRoom + 60 * s + S});
    screenX_ = std::clamp(cx / W, 0.15f, 0.5f);
    float colOffset = std::clamp(cx - S - 24 * s, 60 * s, 150 * s);
    if (leftRoom > 0) colOffset = std::max(60 * s, std::min(colOffset, cx - S - leftRoom));
    const float rowStep = S + lh + 12 * s;

    slots_.clear();
    const auto needed = [&](int slot) { return slotKind(slot) == ItemKind::Tool ? needs.tool : needs.worn; };
    const int rows = (int)std::ranges::count_if(kLeftColumn, needed); // (the left column is the longer one)
    const float colTop = H * 0.5f - ((float)rows * S + (float)(rows - 1) * (lh + 12 * s)) * 0.5f + 10 * s;
    float leftY = colTop, rightY = colTop;
    for (const int slot : kLeftColumn)
        if (needed(slot)) slots_.push_back({slot, cx - colOffset - S, std::exchange(leftY, leftY + rowStep), S});
    for (const int slot : kRightColumn)
        if (needed(slot)) slots_.push_back({slot, cx + colOffset, std::exchange(rightY, rightY + rowStep), S});
    leftEdge_ = cx - colOffset - S;
    const float gridX = panelX_ + pad, gridY = panelY_ + pad + lh + 10 * s;
    for (int i = 0; needs.bag && i < kBagSlotCount; ++i) {
        int col = i % kBagColumns, row = i / kBagColumns;
        slots_.push_back({kFirstBagSlot + i, gridX + (float)col * (S + gap), gridY + (float)row * (S + gap), S});
    }

    // --- Mouse ---
    const float mx = input.mouseX(), my = input.mouseY();
    const int hover = slotAt(mx, my);
    const bool overPanel = mx >= panelX_ && mx < panelX_ + panelW_ && my >= panelY_ && my < panelY_ + panelH_;
    if (held_ >= 0 && inv.slots[(size_t)held_] == 0) cancelHold(); // e.g. corrected by the server

    const float statsY = panelY_ + statsTop;
    const float closeX = panelX_ + pad, closeY = statsY + statsH - pad - 30 * s, closeW = panelW_ - 2 * pad, closeH = 30 * s;
    const bool closeHot = mx >= closeX && mx < closeX + closeW && my >= closeY && my < closeY + closeH;
    const bool closeClicked = closeHot && held_ < 0 && input.wasMouseClicked();

    if (input.wasRightClicked() && held_ < 0 && hover >= 0 && inv.slots[(size_t)hover] != 0) {
        const ItemDef* def = findItem(inv.slots[(size_t)hover]);
        int target = quickMoveTarget(inv, hover);
        if (def && !isEquipable(def->kind)) message(trf("{} cannot be equipped.", itemName(*def)), true, time);
        else if (target < 0) message(tr("The bag is full."), true, time);
        else tryMove(inventory, hover, target, time);
    }
    if (input.wasMouseClicked()) {
        if (held_ >= 0) { // clicked item: a second click drops it
            if (hover >= 0 && hover != held_) tryMove(inventory, held_, hover, time);
            cancelHold();
        } else if (hover >= 0 && inv.slots[(size_t)hover] != 0) {
            held_ = hover;
            dragging_ = true;
            pressX_ = mx;
            pressY_ = my;
        } else if (!overPanel) {
            rotating_ = true;
        }
    }
    if (input.wasMouseReleased()) {
        if (dragging_ && held_ >= 0) {
            dragging_ = false;
            const bool moved = std::abs(mx - pressX_) + std::abs(my - pressY_) > 6 * s;
            if (hover >= 0 && hover != held_) {
                tryMove(inventory, held_, hover, time);
                cancelHold();
            } else if (hover < 0 && moved) {
                cancelHold(); // dragged into empty space: stays where it was
            } // otherwise only clicked: stays in the hand until the next click
        }
        rotating_ = false;
    }
    if (rotating_ && input.isMouseDown()) orbit_ = std::remainder(orbit_ + (mx - lastMouseX_) * 0.01f, 2.0f * kPi);
    lastMouseX_ = mx;

    // --- Drawing ---
    const Inventory& shown = inventory.view(); // after this frame's actions

    // Heading above the figure
    o.textCentered(cx, 18 * s, tr("Character"), UiColor::kText, 2 * s, true, FontStyle::Title);
    o.textCentered(cx, 18 * s + Overlay::lineHeight(2 * s) + 2 * s, info.name, rgba(info.color), s);
    if (!info.subtitle.empty())
        o.textCentered(cx, 18 * s + Overlay::lineHeight(2 * s) + lh + 4 * s, info.subtitle, UiColor::kTextDim, s);

    // Equipment slots with labels
    for (const SlotRect& r : slots_) {
        if (!isEquipSlot(r.slot)) continue;
        o.rect(r.x - 3 * s, r.y - 3 * s, r.size + 6 * s, r.size + lh + 10 * s, 0x00000050);
        drawSlot(o, r, shown, hover, s);
        o.textCentered(r.x + r.size * 0.5f, r.y + r.size + 3 * s, tr(slotName(r.slot)), UiColor::kTextDim, s);
    }

    if (needs.bag) {
        panel(o, panelX_, panelY_, panelW_, bagH, s);
        o.text(panelX_ + pad, panelY_ + pad, tr("Bag"), UiColor::kAccent, s);
        int used = 0;
        for (int i = kFirstBagSlot; i < kInventorySlotCount; ++i) used += shown.slots[(size_t)i] != 0;
        std::string count = std::format("{}/{}", used, kBagSlotCount);
        o.text(panelX_ + panelW_ - pad - Overlay::textWidth(count, s), panelY_ + pad, count, UiColor::kTextDim, s);
    }
    for (const SlotRect& r : slots_) {
        if (!isBagSlot(r.slot)) continue;
        drawSlot(o, r, shown, hover, s);
        // Top row = quick bar: key 1..6 equips the item in the game
        if (const int key = r.slot - kFirstBagSlot; key < kHotbarSlots)
            o.text(r.x + 3 * s, r.y + 1 * s, std::format("{}", key + 1), UiColor::kAccent, 0.8f * s);
    }

    // Stats with a preview of the change
    panel(o, panelX_, statsY, panelW_, statsH, s);
    if (needs.stats) drawStats(o, shown, hover, panelX_ + pad, statsY + pad, panelW_ - 2 * pad, s);
    o.rect(closeX, closeY, closeW, closeH, closeHot ? UiColor::kButtonHot : UiColor::kButton);
    o.textCentered(closeX + closeW * 0.5f, closeY + (closeH - lh) * 0.5f, tr("Close"), UiColor::kText, s);

    // Message and hint at the bottom: between a list on the left (leftRoom) and the bag, smaller where they are wider
    const float hintLeft = leftRoom > 0 ? leftRoom : 0.0f, hintRight = panelX_ - 8 * s;
    const float hintX = leftRoom > 0 ? (hintLeft + hintRight) * 0.5f : cx;
    auto hint = [&](float y, std::string_view text, uint32_t color) {
        const float room = leftRoom > 0 ? hintRight - hintLeft : W, width = Overlay::textWidth(text, s);
        const float size = width > room ? s * room / width : s;
        o.textCentered(hintX, y + (s - size) * lh / s * 0.5f, text, color, size);
    };
    if (!messageText_.empty() && time < messageUntil_) {
        float a = std::clamp(messageUntil_ - time, 0.0f, 1.0f);
        uint32_t c = messageError_ ? UiColor::kError : UiColor::kText;
        hint(H - 68 * s, messageText_, (c & 0xFFFFFF00u) | (uint32_t)(a * 255));
    }
    // two lines with a margin to the bottom edge
    hint(H - 46 * s,
         !needs.bag                  ? (std::string)tr("Drag next to the figure: turn")
         : needs.worn || needs.tool ? trf("Drag or click: move · {}: equip/take off · drag next to the figure: turn", keyPicture(input::kMouseRight))
                                     : (std::string)tr("Drag or click: move · drag next to the figure: turn"),
         UiColor::kTextDim);
    hint(H - 46 * s + lh + 4 * s, trf("{} {}: back to the game", info.closeKey, keyPicture(VK_ESCAPE)), UiColor::kTextDim);

    // Held item at the mouse cursor, otherwise tooltip
    if (held_ >= 0) {
        if (const ItemDef* def = findItem(shown.slots[(size_t)held_])) {
            const float px = std::max(1.0f, std::round(4 * s)), size = kItemIconPixels * px; // whole pixels: sharp
            drawItemIcon(o, *def, mx - size * 0.5f, my - size * 0.5f, px, 0.9f);
        }
    } else if (hover >= 0 && shown.slots[(size_t)hover] != 0) {
        drawTooltip(o, shown, hover, mx, my, s, W, H);
    }

    return closeClicked;
}

void CharacterScreen::drawSlot(Overlay& o, const SlotRect& r, const Inventory& inv, int hover, float s) const {
    const ItemDef* def = findItem(inv.slots[(size_t)r.slot]);
    const bool isHeld = r.slot == held_;
    const bool hot = r.slot == hover;
    const float px = std::max(1.0f, std::round(4 * s)), inset = (r.size - kItemIconPixels * px) * 0.5f;

    o.rect(r.x, r.y, r.size, r.size, hot ? kSlotBgHot : kSlotBg);
    uint32_t border = kSlotBorder;
    if (def) {
        o.rect(r.x, r.y, r.size, r.size, rgba(rarityColor(def->rarity), 0x1C));
        border = rgba(rarityColor(def->rarity), isHeld ? 0x60 : 0xB0);
        drawItemIcon(o, *def, r.x + inset, r.y + inset, px, isHeld ? 0.3f : 1.0f);
        if (const int count = inv.count(r.slot); count > 1) { // stack: amount at the bottom right
            const std::string text = std::to_string(count);
            const float tw = Overlay::textWidth(text, s), lh = Overlay::lineHeight(s);
            const float tx = r.x + r.size - tw - 4 * s, ty = r.y + r.size - lh - 2 * s;
            o.rect(tx - 2 * s, ty, tw + 4 * s, lh, 0x000000A0);
            o.text(tx, ty, text, isHeld ? 0xFFFFFF60 : UiColor::kText, s);
        }
    } else if (isEquipSlot(r.slot)) {
        drawItemSilhouette(o, slotKind(r.slot), r.x + inset, r.y + inset, px, kGhost);
    }

    // While holding: highlight fitting slots, unfitting ones under the mouse in red
    if (held_ >= 0 && !isHeld) {
        if (canMoveItem(inv, held_, r.slot)) border = isEquipSlot(r.slot) || hot ? kAccept : border;
        else if (hot) border = kRefuse;
    }
    o.outline(r.x, r.y, r.size, r.size, std::max(1.0f, hot ? 2 * s : s), border);
}

void CharacterScreen::drawStats(Overlay& o, const Inventory& inv, int hover, float x, float y, float w, float s) const {
    const float lh = Overlay::lineHeight(s);
    o.text(x, y, tr("Stats"), UiColor::kAccent, s);
    y += lh + 8 * s;

    // Preview: what would change because of the item under the mouse (or in the hand)?
    ItemStats now = totalStats(inv), preview = now;
    bool hasPreview = false;
    if (hover >= 0) {
        Inventory test = inv;
        int from = held_ >= 0 ? held_ : hover;
        int to = held_ >= 0 ? hover : quickMoveTarget(inv, hover);
        if (to >= 0 && from != to && moveItem(test, from, to)) {
            preview = totalStats(test);
            hasPreview = true;
        }
    }

    for (const StatLine& line : kStatLines) {
        const int value = now.*line.member, next = preview.*line.member;
        o.text(x, y, tr(line.name), UiColor::kTextDim, s);
        std::string v = std::to_string(value);
        float vx = x + w * 0.55f;
        float vw = o.text(vx, y, v, UiColor::kText, s);
        if (hasPreview && next != value)
            o.text(vx + vw + 8 * s, y, std::format("{:+}", next - value), next > value ? kGain : kLoss, s);
        y += lh + 6 * s;
    }
}

void CharacterScreen::drawTooltip(Overlay& o, const Inventory& inv, int slot, float mx, float my, float s, float W,
                                  float H) const {
    const ItemDef* def = findItem(inv.slots[(size_t)slot]);
    if (!def) return;

    struct Line {
        std::string text;
        uint32_t    color;
    };
    std::vector<Line> lines;
    lines.push_back({itemName(*def), rgba(rarityColor(def->rarity))});
    lines.push_back({std::format("{} · {}", tr(kindName(def->kind)), tr(rarityName(def->rarity))), UiColor::kTextDim});
    lines.push_back({"", 0});
    for (const StatLine& stat : kStatLines)
        if (int v = def->stats.*stat.member; v != 0) lines.push_back({std::format("{:+} {}", v, tr(stat.name)), UiColor::kText});
    lines.push_back({itemDescription(*def), UiColor::kTextDim});
    if (def->maxStack > 1)
        lines.push_back({trf("Amount: {} (up to {} in one slot)", inv.count(slot), def->maxStack), UiColor::kText});
    lines.push_back({"", 0});
    if (!isEquipable(def->kind)) {
        lines.push_back({tr("Drag onto the same items: stack"), UiColor::kAccent});
    } else if (isBagSlot(slot)) {
        int target = quickMoveTarget(inv, slot);
        if (const ItemDef* worn = target >= 0 ? findItem(inv.slots[(size_t)target]) : nullptr)
            lines.push_back({trf("Equipped: {}", tr(worn->name)), UiColor::kTextDim});
        lines.push_back({trf("{}: equip", keyPicture(input::kMouseRight)), UiColor::kAccent});
    } else {
        lines.push_back({trf("{}: into the bag", keyPicture(input::kMouseRight)), UiColor::kAccent});
    }

    const float lh = Overlay::lineHeight(s), pad = 8 * s;
    float w = 0, h = 2 * pad;
    for (const Line& l : lines) {
        w = std::max(w, Overlay::textWidth(l.text, s));
        h += l.text.empty() ? lh * 0.4f : lh + 2 * s;
    }
    w += 2 * pad;
    float x = mx + 16 * s, y = my + 12 * s;
    if (x + w > W - 4 * s) x = mx - w - 12 * s;
    if (y + h > H - 4 * s) y = std::max(4 * s, H - h - 4 * s);

    o.rect(x, y, w, h, 0x0A0806F2);
    o.outline(x, y, w, h, std::max(1.0f, s), rgba(rarityColor(def->rarity), 0xC0));
    float ty = y + pad;
    for (const Line& l : lines) {
        if (l.text.empty()) {
            ty += lh * 0.4f;
            continue;
        }
        o.text(x + pad, ty, l.text, l.color, s);
        ty += lh + 2 * s;
    }
}
