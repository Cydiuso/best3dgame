// Oberfläche des Spiels: Hauptmenü, Verbindungsaufbau, Pausemenü, Charakteransicht und HUD.

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "game/Game.h"
#include "game/ItemIcons.h"
#include "game/PlayerModel.h"
#include "game/TreeModels.h"

namespace {
constexpr float kNameTagRange = 70.0f; // m, weiter weg verschwindet das Schild im Nebel

// Panel mit Rahmen, zentriert
void panel(Overlay& o, float x, float y, float w, float h, float s) {
    o.rect(x, y, w, h, UiColor::kPanel);
    o.outline(x, y, w, h, std::max(1.0f, s), UiColor::kPanelBorder);
}

uint32_t withAlpha(uint32_t rgba, float alpha) {
    return (rgba & 0xFFFFFF00u) | (uint32_t)std::clamp(alpha * (float)(rgba & 0xFF), 0.0f, 255.0f);
}

uint32_t rgbToRgba(uint32_t rgb, uint32_t alpha = 0xFF) { return (rgb << 8) | alpha; }

// Weltpunkt -> Bildschirmpixel; false, wenn hinter der Kamera
bool project(const Mat4& viewProj, const Vec3& p, float width, float height, float& sx, float& sy) {
    const float* m = viewProj.m;
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w < 0.1f) return false;
    sx = (x / w * 0.5f + 0.5f) * width;
    sy = (y / w * 0.5f + 0.5f) * height; // Vulkan: y zeigt nach unten
    return true;
}
} // namespace

float Game::uiScale() const { return (float)std::max(1, window_.clientHeight() / 540); }

Camera Game::menuCamera() const {
    // langsamer Rundblick von der Lichtung in der Mitte
    Camera cam;
    cam.position = {0, world_->terrain().heightAt(0, 0) + kPlayerEyeHeight + 0.6f, 0};
    cam.yaw = time_ * 0.05f + 2.4f;
    cam.pitch = -0.04f;
    return cam;
}

// ---------------------------------------------------------------------------
// Hauptmenü
// ---------------------------------------------------------------------------
void Game::drawMainMenu() {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);

    o.rect(0, 0, W, H, 0x00000030);
    float y = std::max(16 * s, H * 0.12f);
    o.textCentered(W * 0.5f, y, "best3dgame", UiColor::kText, 4 * s);
    y += Overlay::lineHeight(4 * s) + 4 * s;
    o.textCentered(W * 0.5f, y, "Wiese · Wald · Teich – allein oder mit Freunden", UiColor::kAccent, s);
    y += Overlay::lineHeight(s) + 20 * s;

    const float m = 20 * s, bh = 30 * s, gap = 10 * s;
    const float pw = std::min(W - 32 * s, 460 * s);
    const float ph = 2 * m + 8 * bh + 4 * gap + 3 * 1.6f * gap + Overlay::lineHeight(s) + 0.6f * gap;
    const float px = (W - pw) * 0.5f;
    panel(o, px, y, pw, ph, s);

    const float x = px + m, w = pw - 2 * m;
    float cy = y + m;

    if (ui_.button("Lokal spielen", x, cy, w, bh)) startLocal();
    cy += bh + gap * 1.6f;

    o.text(x, cy, "Mehrspieler", UiColor::kAccent, s);
    cy += Overlay::lineHeight(s) + gap * 0.6f;
    bool submit = ui_.textField("Server", addressInput_, 128, x, cy, w, bh);
    cy += bh + gap;
    submit |= ui_.textField("Name  ", nameInput_, kMaxNameBytes, x, cy, w, bh);
    cy += bh + gap;
    if (ui_.button("Verbinden", x, cy, w, bh) || submit) startOnline(addressInput_);
    cy += bh + gap;
    if (ui_.button("Spiel hosten", x, cy, w, bh)) startHosting();
    cy += bh + gap * 1.6f;

    if (ui_.button(msaaLabel(), x, cy, w, bh)) cycleMsaa();
    cy += bh + gap;
    if (ui_.button(shadowsLabel(), x, cy, w, bh)) toggleShadows();
    cy += bh + gap * 1.6f;

    if (ui_.button("Beenden", x, cy, w, bh)) window_.requestClose();
    ui_.end();

    // Statuszeile und Hinweis
    float my = y + ph + 12 * s;
    if (!menuMessage_.empty())
        o.textCentered(W * 0.5f, my, menuMessage_, menuMessageIsError_ ? UiColor::kError : UiColor::kText, s);
    o.textCentered(W * 0.5f, H - 28 * s,
                   std::format("Spiel hosten oder best3dgame_server starten  ·  Port {} UDP  ·  Adresse z. B. "
                               "192.168.0.10:{}",
                               kDefaultPort, kDefaultPort),
                   UiColor::kTextDim, s);
}

// ---------------------------------------------------------------------------
// Verbindungsaufbau
// ---------------------------------------------------------------------------
void Game::drawConnecting() {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);

    o.rect(0, 0, W, H, 0x00000050);
    const float pw = std::min(W - 32 * s, 460 * s), ph = 130 * s;
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    panel(o, px, py, pw, ph, s);

    int dots = (int)(time_ * 3.0f) % 4;
    o.textCentered(W * 0.5f, py + 22 * s, std::format("Verbinde mit {}{}", net_.addressText(), std::string(dots, '.')),
                   UiColor::kText, s);
    o.textCentered(W * 0.5f, py + 46 * s, std::format("als \"{}\"", nameInput_), UiColor::kTextDim, s);

    bool cancel = ui_.button("Abbrechen", px + 20 * s, py + ph - 50 * s, pw - 40 * s, 30 * s);
    ui_.end();
    if (cancel || window_.input().wasKeyPressed(VK_ESCAPE)) leaveSession("Verbindungsaufbau abgebrochen.", false);
}

// ---------------------------------------------------------------------------
// Pausemenü (Spiel läuft weiter, die Maus ist frei)
// ---------------------------------------------------------------------------
void Game::drawPauseMenu() {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);

    o.rect(0, 0, W, H, 0x00000068);
    const bool online = mode_ == Mode::Online;
    const bool hosting = online && host_.isRunning();
    // Beim Hosten zwei Zeilen mehr: Adressen für die Freunde (IPv6 ist lang, daher breiter)
    const float addressLines = hosting ? 2 * (Overlay::lineHeight(s) + 4 * s) : 0;
    const float pw = std::min(W - 32 * s, (hosting ? 480 : 420) * s), ph = (online ? 334 : 314) * s + addressLines;
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    panel(o, px, py, pw, ph, s);

    float cy = py + 18 * s;
    o.textCentered(W * 0.5f, cy, "Pause", UiColor::kText, 2 * s);
    cy += Overlay::lineHeight(2 * s) + 4 * s;
    std::string info = !online   ? std::string("Lokales Spiel")
                       : hosting ? std::format("Du hostest · Port {} UDP", host_.port())
                                 : std::format("{} · {} · {} ms", serverName_, net_.addressText(), net_.pingMs());
    o.textCentered(W * 0.5f, cy, info, UiColor::kTextDim, s);
    if (hosting) {
        const LocalAddresses& a = hostAddresses_;
        cy += Overlay::lineHeight(s) + 4 * s;
        o.textCentered(W * 0.5f, cy,
                       a.ipv6.empty() ? std::string("Internet: kein IPv6 – Port-Weiterleitung nötig")
                                      : std::format("Internet: [{}]:{}", a.ipv6, host_.port()),
                       a.ipv6.empty() ? UiColor::kTextDim : UiColor::kAccent, s);
        cy += Overlay::lineHeight(s) + 4 * s;
        o.textCentered(W * 0.5f, cy,
                       std::format("Heimnetz: {}:{}", a.ipv4.empty() ? "?" : a.ipv4, host_.port()), UiColor::kTextDim, s);
    }
    cy += Overlay::lineHeight(s) + (online ? 12 : 12) * s;
    if (online) {
        o.textCentered(W * 0.5f, cy - 6 * s, std::format("{} Spieler online", remotes_.roster().size()),
                       UiColor::kTextDim, s);
        cy += 14 * s;
    }

    const float x = px + 20 * s, w = pw - 40 * s, bh = 30 * s, gap = 10 * s;
    bool resume = ui_.button("Weiterspielen", x, cy, w, bh);
    cy += bh + gap;
    bool character = ui_.button("Charakter (C)", x, cy, w, bh);
    cy += bh + gap;
    bool msaa = ui_.button(msaaLabel(), x, cy, w, bh);
    cy += bh + gap;
    bool shadows = ui_.button(shadowsLabel(), x, cy, w, bh);
    cy += bh + gap;
    bool leave = ui_.button(host_.isRunning() ? "Hosten beenden" : online ? "Verbindung trennen" : "Zum Hauptmenü",
                            x, cy, w, bh);
    cy += bh + gap;
    bool quit = ui_.button("Spiel beenden", x, cy, w, bh);
    ui_.end();
    o.textCentered(W * 0.5f, py + ph + 10 * s, "Esc: weiterspielen", UiColor::kTextDim, s);

    if (resume) window_.setMouseCaptured(true);
    if (character) openCharacter();
    if (msaa) cycleMsaa();
    if (shadows) toggleShadows();
    if (leave) leaveSession(host_.isRunning() ? "Hosten beendet, die Welt ist gespeichert."
                            : online          ? "Verbindung getrennt."
                                              : "",
                            false);
    if (quit) window_.requestClose();
}

// ---------------------------------------------------------------------------
// Charakteransicht
// ---------------------------------------------------------------------------
void Game::drawCharacterScreen() {
    const float s = uiScale();
    CharacterScreen::Info info{
        .name = nameInput_,
        .color = kPlayerColors[ownColorIndex()],
        .subtitle = mode_ == Mode::Online ? std::format("auf {}", serverName_) : std::string("Lokales Spiel"),
    };
    if (mode_ == Mode::Online)
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id == net_.playerId()) info.name = p.name; // so, wie der Server ihn vergeben hat
    if (character_.draw(overlay_, window_.input(), inventory_, info, s, (float)window_.clientWidth(),
                        (float)window_.clientHeight(), time_))
        closeCharacter();
}

// Die eigene Figur sieht man nur in der Charakteransicht (sonst steckt die Kamera im Kopf)
void Game::appendOwnModel(const Camera& firstPerson, float frameTime) {
    ownAnimation_.update(player_.state(), frameTime);
    ownAnimation_.chop = swing_; // der Hieb kommt aus der Spiellogik (updateChopping)
    shadowIndices_ = SIZE_MAX;

    const uint8_t color = ownColorIndex();
    const PlayerPose pose{
        .feet = firstPerson.position - Vec3{0, kPlayerEyeHeight, 0},
        .yaw = firstPerson.yaw,
        .pitch = 0,
        .animation = ownAnimation_,
        .shirtColor = kPlayerColors[color],
        .look = color,
        .equipment = inventory_.view().equipment(),
    };
    if (character_.blend() < 0.3f) {
        // Ich-Perspektive: nur die Axt in der Hand, ohne Schatten (die eigene Figur sieht man ja auch nicht)
        shadowIndices_ = dynamicObjects_.indices.size();
        appendFirstPersonTool(dynamicObjects_, firstPerson, pose);
        return;
    }
    appendPlayerModel(dynamicObjects_, pose);
}

// ---------------------------------------------------------------------------
// HUD im Spiel
// ---------------------------------------------------------------------------
void Game::drawHud(const Camera& camera) {
    const float s = uiScale();
    const float H = (float)window_.clientHeight();
    Overlay& o = overlay_;
    if (window_.input().isMouseCaptured()) drawNameTags(camera); // im Pausemenü nicht über dem Panel

    // oben links: FPS, darunter Verbindung
    std::string line1 = std::format("{} FPS", fps_.fps());
    std::string line2 = mode_ == Mode::Online
                            ? std::format("Online · {} Spieler · {} ms", remotes_.roster().size(), net_.pingMs())
                            : std::string("Lokal");
    const float lh = Overlay::lineHeight(s);
    const float bw = std::max(Overlay::textWidth(line1, s), Overlay::textWidth(line2, s)) + 12 * s;
    o.rect(4 * s, 4 * s, bw, 2 * lh + 8 * s, 0x00000070);
    o.text(10 * s, 8 * s, line1, UiColor::kText, s);
    o.text(10 * s, 8 * s + lh, line2, mode_ == Mode::Online ? UiColor::kOk : UiColor::kTextDim, s);

    // Steuerungshinweis in den ersten Sekunden
    float hintAge = time_ - playingSince_;
    if (hintAge < 10.0f && window_.input().isMouseCaptured()) {
        float a = std::clamp(10.0f - hintAge, 0.0f, 1.0f);
        std::string hint = mode_ == Mode::Online
                               ? "WASD laufen · Shift sprinten · Leertaste springen · Linksklick Axt · C Charakter · Tab Spieler · Esc Menü"
                               : "WASD laufen · Shift sprinten · Leertaste springen · Linksklick Axt · C Charakter · Esc Menü";
        o.textCentered((float)window_.clientWidth() * 0.5f, H - 40 * s, hint, withAlpha(UiColor::kText, a), s);
    }
    if (window_.input().isMouseCaptured() && !character_.isOpen()) drawChopTarget(s);

    // unten rechts: Holz in der Tasche
    if (const int wood = countItem(inventory_.view(), kItemWood); wood > 0 && character_.blend() < 0.5f) {
        const float W = (float)window_.clientWidth();
        const std::string text = std::format("{}", wood);
        const float px = 2 * s, icon = kItemIconPixels * px;
        const float w = icon + 8 * s + Overlay::textWidth(text, s) + 14 * s;
        const float x = W - w - 10 * s, y = H - icon - 22 * s;
        o.rect(x, y, w, icon + 12 * s, 0x00000070);
        drawItemIcon(o, *findItem(kItemWood), x + 6 * s, y + 6 * s, px);
        o.text(x + icon + 14 * s, y + 6 * s + (icon - lh) * 0.5f, text, UiColor::kText, s);
    }

    drawNotices();
    if (mode_ == Mode::Online && window_.input().isKeyDown(VK_TAB)) drawPlayerList();
}

// Fadenkreuz mit der Axt; zielt es auf einen Baum in Reichweite: Art und wie viele Hiebe noch fehlen
void Game::drawChopTarget(float s) {
    if (inventory_.view().slots[kSlotTool] != kItemAxe) return;
    Overlay& o = overlay_;
    const float cx = (float)window_.clientWidth() * 0.5f, cy = (float)window_.clientHeight() * 0.5f;
    const int target = forest_.findTarget(*world_, player_.state().feet, player_.camera().yaw);
    const uint32_t color = target >= 0 ? 0xFFFFFFE0 : 0xFFFFFF70;
    o.rect(cx - 1 * s, cy - 5 * s, 2 * s, 10 * s, color);
    o.rect(cx - 5 * s, cy - 1 * s, 10 * s, 2 * s, color);
    if (target < 0) return;

    const Tree& t = world_->trees()[(size_t)target];
    const int need = hitsToFell(t);
    const int done = std::min(need, forest_.hits(target) + (mode_ == Mode::Online ? inventory_.pendingChops(target) : 0));
    const float lh = Overlay::lineHeight(s);
    const float y = cy + 22 * s, w = 110 * s, h = 6 * s;
    o.textCentered(cx, y, treeSpeciesName(t), UiColor::kText, s);
    o.rect(cx - w * 0.5f - 1 * s, y + lh + 4 * s - 1 * s, w + 2 * s, h + 2 * s, 0x000000A0);
    o.rect(cx - w * 0.5f, y + lh + 4 * s, w * (float)done / (float)need, h, 0xD9B47EFF);
    o.textCentered(cx, y + lh + h + 8 * s, done > 0 ? std::format("{} von {} Hieben", done, need) : std::string("Linksklick: fällen"),
                   UiColor::kTextDim, s);
}

void Game::drawNameTags(const Camera& camera) {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();

    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        Vec3 tag = p.feet + Vec3{0, kNameTagHeight, 0};
        float dist = length(tag - camera.position);
        if (dist > kNameTagRange) continue;
        float sx, sy;
        if (!project(viewProj, tag, W, H, sx, sy)) continue;

        float alpha = std::clamp((kNameTagRange - dist) / 15.0f, 0.0f, 1.0f);
        float tw = Overlay::textWidth(p.name, s);
        float lh = Overlay::lineHeight(s);
        float bx = sx - tw * 0.5f - 5 * s, by = sy - lh - 3 * s;
        overlay_.rect(bx, by, tw + 10 * s, lh + 4 * s, withAlpha(0x00000080, alpha));
        overlay_.rect(bx, by + lh + 4 * s, tw + 10 * s, std::max(1.0f, 2 * s), rgbToRgba(p.color, (uint32_t)(alpha * 255)));
        overlay_.text(sx - tw * 0.5f, by + 2 * s, p.name, withAlpha(UiColor::kText, alpha), s);
    }
}

void Game::drawPlayerList() {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const auto& roster = remotes_.roster();
    const float lh = Overlay::lineHeight(s), rowH = lh + 8 * s;
    const float pw = std::min(W - 32 * s, 360 * s);
    const float ph = 54 * s + rowH * (float)roster.size();
    const float px = (W - pw) * 0.5f, py = std::max(16 * s, (H - ph) * 0.35f);
    panel(overlay_, px, py, pw, ph, s);

    overlay_.text(px + 14 * s, py + 12 * s, serverName_, UiColor::kAccent, s);
    std::string count = std::format("{} Spieler", roster.size());
    overlay_.text(px + pw - 14 * s - Overlay::textWidth(count, s), py + 12 * s, count, UiColor::kTextDim, s);

    float y = py + 40 * s;
    for (const PlayerInfo& p : roster) {
        bool me = p.id == net_.playerId();
        if (me) overlay_.rect(px + 6 * s, y - 2 * s, pw - 12 * s, rowH - 2 * s, 0xFFFFFF14);
        overlay_.rect(px + 14 * s, y + 2 * s, lh - 4 * s, lh - 4 * s, rgbToRgba(kPlayerColors[p.color % kPlayerColorCount]));
        overlay_.text(px + 14 * s + lh + 4 * s, y, me ? p.name + "  (du)" : p.name, UiColor::kText, s);
        y += rowH;
    }
}

void Game::drawNotices() {
    std::erase_if(notices_, [&](const Notice& n) { return n.until < time_; });
    const float s = uiScale();
    const float H = (float)window_.clientHeight();
    const float lh = Overlay::lineHeight(s);
    float y = H - 70 * s - lh * (float)notices_.size();
    for (const Notice& n : notices_) {
        float a = std::clamp(n.until - time_, 0.0f, 1.0f);
        float tw = Overlay::textWidth(n.text, s);
        overlay_.rect(8 * s, y - 2 * s, tw + 12 * s, lh + 4 * s, withAlpha(0x00000070, a));
        overlay_.text(14 * s, y, n.text, withAlpha(n.color, a), s);
        y += lh + 6 * s;
    }
}
