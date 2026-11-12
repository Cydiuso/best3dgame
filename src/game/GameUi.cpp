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

// Text auf maxWidth Pixel kürzen und dann mit "..." enden lassen
std::string fitText(std::string text, float maxWidth, float scale) {
    if (Overlay::textWidth(text, scale) <= maxWidth) return text;
    while (!text.empty() && Overlay::textWidth(text + "...", scale) > maxWidth) popLastCodepoint(text);
    return text + "...";
}

// Hauptmenü
constexpr uint32_t kSidebar = 0x0A0D14E6; // Leiste links, die Szene schimmert leicht durch
constexpr float    kPagePadding = 28;     // Innenabstand der Seiten (Pixel bei Maßstab 1)
constexpr float    kRowHeight = 36;       // Höhe von Knöpfen, Feldern und Einstellungszeilen
constexpr float    kMessageHeight = 44;   // Meldungsleiste unter der Seite

// Text an Leerzeichen in Zeilen umbrechen, die höchstens maxWidth Pixel breit sind; liefert die Höhe
float wrappedText(Overlay& o, float x, float y, float maxWidth, std::string_view text, uint32_t color, float scale) {
    const float lineStep = Overlay::lineHeight(scale) * 1.3f;
    float cy = y;
    std::string line;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = text.find(' ', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view word = text.substr(pos, end - pos);
        std::string candidate = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && Overlay::textWidth(candidate, scale) > maxWidth) {
            o.text(x, cy, line, color, scale);
            cy += lineStep;
            candidate = word;
        }
        line = std::move(candidate);
        pos = end + 1;
    }
    if (!line.empty()) {
        o.text(x, cy, line, color, scale);
        cy += lineStep;
    }
    return cy - y;
}

// Panel einer Menüseite mit Überschrift und Trennlinie; liefert die y-Position für den Inhalt
float pagePanel(Overlay& o, float x, float y, float w, float h, std::string_view title, float s) {
    panel(o, x, y, w, h, s);
    const float m = kPagePadding * s;
    o.text(x + m, y + m - 4 * s, title, UiColor::kText, 2 * s, true, FontStyle::Title);
    const float lineY = y + m + Overlay::lineHeight(2 * s) + 6 * s;
    o.rect(x + m, lineY, w - 2 * m, std::max(1.0f, s), UiColor::kPanelBorder);
    return lineY + 20 * s;
}

// Überschrift eines Abschnitts; liefert die y-Position darunter
float sectionTitle(Overlay& o, float x, float y, std::string_view text, float s) {
    o.text(x, y, text, UiColor::kAccent, s, true, FontStyle::Bold);
    return y + Overlay::lineHeight(s) + 8 * s;
}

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
// Hauptmenü: Leiste links mit Titel und Hauptpunkten, rechts die gewählte Seite (wie in den meisten Spielen).
// Die Weltauswahl beim Hosten ist eine Unterseite von "Mehrspieler" im selben Rahmen.
// ---------------------------------------------------------------------------
Game::MenuArea Game::drawMenuFrame(MenuCommand& command) {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    Overlay& o = overlay_;

    // Leiste mit weichem Übergang zur Szene
    // ganze Pixel: sonst überlappen Leiste und Verlauf um einen halben Pixel und zeigen eine feine Kante
    const float sidebarW = std::round(std::min(std::clamp(W * 0.3f, 320 * s, 440 * s), W * 0.5f));
    o.rect(0, 0, sidebarW, H, kSidebar);
    o.gradientH(sidebarW, 0, sidebarW * 0.6f, H, kSidebar, kSidebar & 0xFFFFFF00u);

    const float pad = 40 * s, x = pad, w = sidebarW - 2 * pad;
    const float top = std::max(pad, H * 0.1f);
    float y = top;
    o.text(x, y, "best3dgame", UiColor::kText, 3 * s, true, FontStyle::Title);
    y += Overlay::lineHeight(3 * s) + 4 * s;
    o.text(x, y, "Wiese · Wald · Teich", UiColor::kAccent, s);
    y += Overlay::lineHeight(s) + 14 * s;
    o.rect(x, y, w, std::max(1.0f, s), withAlpha(UiColor::kAccent, 0.35f));
    y = std::max(y + 32 * s, H * 0.3f);

    // Hauptpunkte; der Text steht bündig mit dem Titel, die Hervorhebung reicht bis zum Rand der Leiste
    const bool hostPage = screen_ == Screen::HostWorlds;
    struct Entry {
        const char* label;
        MenuCommand command;
        bool        selected;
        float       gapBefore; // Abstand zum vorigen Eintrag (Beenden steht etwas abgesetzt)
    };
    const Entry entries[] = {
        {"Einzelspieler", MenuCommand::Singleplayer, false, 0},
        {"Mehrspieler", MenuCommand::Multiplayer, hostPage || menuPage_ == MenuPage::Multiplayer, 0},
        {"Charakter", MenuCommand::Character, !hostPage && menuPage_ == MenuPage::Character, 0},
        {"Optionen", MenuCommand::Options, !hostPage && menuPage_ == MenuPage::Options, 0},
        {"Beenden", MenuCommand::Quit, false, 20 * s},
    };
    const float itemH = 46 * s, itemX = x - 12 * s;
    for (const Entry& e : entries) {
        y += e.gapBefore;
        if (ui_.menuItem(e.label, itemX, y, sidebarW - itemX, itemH, e.selected)) command = e.command;
        y += itemH + 2 * s;
    }

    // Unten: mit welchem Charakter man gerade unterwegs wäre
    const RaceDef& race = raceDef(race_);
    const float lh = Overlay::lineHeight(s);
    const float footY = H - pad - 2 * lh - 4 * s;
    if (footY > y + 16 * s) {
        o.text(x, footY, fitText(nameInput_, w, s), UiColor::kText, s, true, FontStyle::Bold);
        o.text(x, footY + lh + 4 * s, fitText(std::format("{} · {}", race.name, race.advantage), w, s),
               UiColor::kTextDim, s);
    }

    // Seitenbereich rechts; unten bleibt Platz für eine Meldung (z. B. "Verbindung getrennt.")
    const float areaX = sidebarW + 48 * s;
    MenuArea area{areaX, top, std::max(200 * s, std::min(W - areaX - pad, 620 * s)), H - 2 * top};
    if (!menuMessage_.empty()) area.h -= kMessageHeight * s + 12 * s;
    return area;
}

void Game::drawMenuMessage(const MenuArea& area) {
    if (menuMessage_.empty()) return;
    const float s = uiScale(), h = kMessageHeight * s, y = area.y + area.h + 12 * s;
    Overlay& o = overlay_;
    panel(o, area.x, y, area.w, h, s);
    const uint32_t color = menuMessageIsError_ ? UiColor::kError : UiColor::kText;
    o.rect(area.x, y, std::max(2.0f, 3 * s), h, color); // farbiger Rand links: Fehler rot, sonst hell
    o.text(area.x + 16 * s, y + (h - Overlay::lineHeight(s)) * 0.5f, fitText(menuMessage_, area.w - 32 * s, s), color,
           s);
}

void Game::handleMenuCommand(MenuCommand command) {
    auto openPage = [&](MenuPage page) {
        screen_ = Screen::MainMenu; // auch aus der Weltauswahl heraus
        menuPage_ = page;
        menuMessage_.clear();
    };
    switch (command) {
    case MenuCommand::None: break;
    case MenuCommand::Singleplayer: startLocal(); break;
    case MenuCommand::Multiplayer: openPage(MenuPage::Multiplayer); break;
    case MenuCommand::Character: openPage(MenuPage::Character); break;
    case MenuCommand::Options: openPage(MenuPage::Options); break;
    case MenuCommand::Quit: window_.requestClose(); break;
    }
}

void Game::drawMainMenu() {
    ui_.begin(overlay_, window_.input(), window_, uiScale(), time_);
    MenuCommand command = MenuCommand::None;
    const MenuArea area = drawMenuFrame(command);
    switch (menuPage_) {
    case MenuPage::None: break;
    case MenuPage::Multiplayer: drawMultiplayerPage(area); break;
    case MenuPage::Character: drawCharacterPage(area); break;
    case MenuPage::Options: drawOptionsPage(area); break;
    }
    ui_.end();
    drawMenuMessage(area);

    // Erst nach ui_.end() handeln: Starten wechselt den Bildschirm
    if (command != MenuCommand::None) handleMenuCommand(command);
    else if (window_.input().wasKeyPressed(VK_ESCAPE)) menuPage_ = MenuPage::None;
}

void Game::drawMultiplayerPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, lh = Overlay::lineHeight(s);
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Mehrspieler", s);

    cy = sectionTitle(o, x, cy, "Einem Spiel beitreten", s);
    bool connect = ui_.textField("Server", addressInput_, 128, x, cy, w, bh);
    cy += bh + 6 * s;
    o.text(x, cy, fitText(std::format("IPv4 oder IPv6, z. B. 192.168.0.10 - ohne Angabe gilt Port {}", kDefaultPort), w, s),
           UiColor::kTextDim, s);
    cy += lh + gap;
    connect |= ui_.button("Verbinden", x, cy, w, bh);
    cy += bh + 32 * s;

    cy = sectionTitle(o, x, cy, "Selbst hosten", s);
    cy += wrappedText(o, x, cy, w,
                      std::format("Die Welt läuft auf diesem Rechner, Freunde verbinden sich über Port {} UDP. "
                                  "Für einen Server ohne Spiel gibt es best3dgame_server.",
                                  kDefaultPort),
                      UiColor::kTextDim, s);
    cy += gap;
    const bool host = ui_.button("Spiel hosten ...", x, cy, w, bh);

    if (connect) startOnline(addressInput_);
    else if (host) openHostMenu();
}

void Game::drawCharacterPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Charakter", s);

    ui_.textField("Name", nameInput_, kMaxNameBytes, x, cy, w, bh);
    cy += bh + 28 * s;

    // Rasse als Karten: Name und Vorteil auf einen Blick, die gewählte ist golden umrandet
    cy = sectionTitle(o, x, cy, "Rasse", s);
    const float nameScale = 1.25f * s;
    const float cardH = Overlay::lineHeight(nameScale) + Overlay::lineHeight(s) + 30 * s;
    for (int i = 0; i < kRaceCount; ++i) {
        const Race race = raceFromIndex(i);
        const RaceDef& def = raceDef(race);
        const bool selected = race == race_;
        if (ui_.card(x, cy, w, cardH, selected)) chooseRace(race);
        const float tx = x + 18 * s, ty = cy + 12 * s;
        o.text(tx, ty, def.name, selected ? UiColor::kAccent : UiColor::kText, nameScale, true, FontStyle::Bold);
        o.text(tx, ty + Overlay::lineHeight(nameScale) + 6 * s, def.advantage, UiColor::kTextDim, s);
        if (selected) {
            const float tagW = Overlay::textWidth("gewählt", s);
            o.text(x + w - 18 * s - tagW, ty + (Overlay::lineHeight(nameScale) - Overlay::lineHeight(s)) * 0.5f,
                   "gewählt", UiColor::kAccent, s);
        }
        cy += cardH + 8 * s;
    }
    cy += 8 * s;
    wrappedText(o, x, cy, w,
                "Lokal spielst du immer mit dieser Rasse. Online gilt sie nur in Welten, in denen du neu bist - "
                "danach gehört sie zu deinem Spielstand auf dem Server.",
                UiColor::kTextDim, s);
}

void Game::drawOptionsPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Optionen", s);

    cy = sectionTitle(o, x, cy, "Grafik", s);
    const bool msaa = ui_.choice("Kantenglättung", msaaValue(), x, cy, w, bh);
    cy += bh + 4 * s;
    const bool shadows = ui_.choice("Schatten", shadowsValue(), x, cy, w, bh);
    cy += bh + 16 * s;
    wrappedText(o, x, cy, w,
                "Die Schatten nutzen Raytracing und brauchen eine passende GPU. Ohne sie bleibt die Welt "
                "vollständig spielbar.",
                UiColor::kTextDim, s);

    if (msaa) cycleMsaa();
    if (shadows) toggleShadows();
}

// ---------------------------------------------------------------------------
// Weltauswahl beim Hosten: gespeicherte Welt wählen oder eine neue anlegen
// ---------------------------------------------------------------------------
void Game::drawHostMenu() {
    const float s = uiScale();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);
    MenuCommand command = MenuCommand::None;
    const MenuArea a = drawMenuFrame(command);

    const float m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, rowGap = 6 * s, lh = Overlay::lineHeight(s);
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Spiel hosten", s);

    // So viele Welten pro Seite, wie unter den festen Teil (neue Welt, Zurück) passen
    const float fixedBelow = 1.6f * gap + (lh + 8 * s) + 2 * (bh + gap) + lh + gap + bh + 1.6f * gap + bh + m;
    const float listTop = cy + lh + 8 * s;
    const float listSpace = a.y + a.h - fixedBelow - listTop - (bh + gap); // eine Zeile für "Seite x von y"
    const int rowsPerPage = std::clamp((int)((listSpace + rowGap) / (bh + rowGap)), 1, 6);

    const int worldCount = (int)hostWorlds_.size();
    const int pages = std::max(1, (worldCount + rowsPerPage - 1) / rowsPerPage);
    hostWorldsPage_ = std::clamp(hostWorldsPage_, 0, pages - 1);
    const int first = hostWorldsPage_ * rowsPerPage;
    const int rows = std::min(rowsPerPage, worldCount - first);

    // --- gespeicherte Welten (eine Zeile = ein Knopf) ---
    cy = sectionTitle(o, x, cy, "Gespeicherte Welten", s);
    int chosen = -1;
    if (worldCount == 0) {
        o.text(x, cy, "Noch keine - unten eine neue Welt anlegen.", UiColor::kTextDim, s);
        cy += lh + gap;
    }
    for (int i = first; i < first + rows; ++i) {
        const WorldInfo& world = hostWorlds_[(size_t)i];
        if (ui_.button("", x, cy, w, bh)) chosen = i;
        const std::string info =
            std::format("{} Spieler · {}", world.players,
                        world.lastPlayed.empty() ? std::string("noch nie gespielt")
                                                 : "zuletzt " + world.lastPlayed.substr(0, 10)); // nur das Datum
        const float infoW = Overlay::textWidth(info, s);
        const float textY = cy + (bh - lh) * 0.5f;
        const std::string name = fitText(pathToUtf8(world.dir.filename()), w - infoW - 40 * s, s);
        o.text(x + 12 * s, textY, name, UiColor::kText, s, true, FontStyle::Bold);
        o.text(x + w - 12 * s - infoW, textY, info, UiColor::kTextDim, s);
        cy += bh + rowGap;
    }
    if (worldCount > 0) cy -= rowGap;
    if (pages > 1) {
        cy += gap;
        const float bw = w * 0.3f;
        if (ui_.button("<", x, cy, bw, bh)) --hostWorldsPage_;
        o.textCentered(x + w * 0.5f, cy + (bh - lh) * 0.5f, std::format("Seite {} von {}", hostWorldsPage_ + 1, pages),
                       UiColor::kTextDim, s);
        if (ui_.button(">", x + w - bw, cy, bw, bh)) ++hostWorldsPage_;
        cy += bh;
    }
    cy += 1.6f * gap;

    // --- neue Welt ---
    cy = sectionTitle(o, x, cy, "Neue Welt", s);
    const float labelW = std::max(Overlay::textWidth("Name", s), Overlay::textWidth("Seed", s)) + 14 * s;
    bool create = ui_.textField("Name", newWorldName_, kMaxWorldNameBytes, x, cy, w, bh, labelW);
    cy += bh + gap;
    create |= ui_.textField("Seed", newWorldSeed_, 10, x, cy, w, bh, labelW);
    cy += bh + gap;
    o.text(x, cy, "Seed leer = zufällige Landschaft", UiColor::kTextDim, s);
    cy += lh + gap;
    create |= ui_.button("Neue Welt anlegen und hosten", x, cy, w, bh);
    cy += bh + 1.6f * gap;

    const bool back = ui_.button("Zurück", x, cy, w, bh) || window_.input().wasKeyPressed(VK_ESCAPE);
    ui_.end();
    drawMenuMessage(a);

    // Erst nach ui_.end() handeln: startHosting wechselt den Bildschirm
    if (command != MenuCommand::None) {
        handleMenuCommand(command);
    } else if (back) {
        screen_ = Screen::MainMenu;
        menuPage_ = MenuPage::Multiplayer;
        menuMessage_.clear();
    } else if (chosen >= 0) {
        const WorldInfo& world = hostWorlds_[(size_t)chosen];
        startHosting(world.dir, world.seed);
    } else if (create) {
        hostNewWorld();
    }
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
    const float pw = std::min(W - 32 * s, (hosting ? 480 : 420) * s), ph = (online ? 346 : 332) * s + addressLines;
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    panel(o, px, py, pw, ph, s);

    float cy = py + 18 * s;
    o.textCentered(W * 0.5f, cy, "Pause", UiColor::kText, 2 * s, true, FontStyle::Title);
    cy += Overlay::lineHeight(2 * s) + 4 * s;
    std::string info = !online   ? std::string("Lokales Spiel")
                       : hosting ? std::format("Du hostest \"{}\" · Port {} UDP", host_.worldName(), host_.port())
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
    bool msaa = ui_.choice("Kantenglättung", msaaValue(), x, cy, w, bh);
    cy += bh + gap;
    bool shadows = ui_.choice("Schatten", shadowsValue(), x, cy, w, bh);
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
        .subtitle = mode_ == Mode::Online ? std::format("{} · auf {}", raceDef(player_.race()).name, serverName_)
                                          : std::format("{} · Lokales Spiel", raceDef(player_.race()).name),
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
        .race = player_.race(),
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

    // In Hiebpunkten rechnen (Orcs hauen kräftiger), dem Spieler aber seine eigenen Hiebe zeigen
    const Tree& t = world_->trees()[(size_t)target];
    const Race race = player_.race();
    const int toughness = treeToughness(t);
    const int pending = mode_ == Mode::Online ? inventory_.pendingChops(target) * raceDef(race).chopPower : 0;
    const int damage = std::min(toughness, forest_.damage(target) + pending);
    const int left = hitsLeft(t, damage, race);
    const float lh = Overlay::lineHeight(s);
    const float y = cy + 22 * s, w = 110 * s, h = 6 * s;
    o.textCentered(cx, y, treeSpeciesName(t), UiColor::kText, s);
    o.rect(cx - w * 0.5f - 1 * s, y + lh + 4 * s - 1 * s, w + 2 * s, h + 2 * s, 0x000000A0);
    o.rect(cx - w * 0.5f, y + lh + 4 * s, w * (float)damage / (float)toughness, h, 0xD9B47EFF);
    const std::string hint = damage == 0 ? std::format("Linksklick: fällen ({} Hiebe)", left)
                             : left == 1 ? std::string("noch 1 Hieb")
                                         : std::format("noch {} Hiebe", left);
    o.textCentered(cx, y + lh + h + 8 * s, hint, UiColor::kTextDim, s);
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
        const char* race = raceDef(p.race).name;
        overlay_.text(px + pw - 14 * s - Overlay::textWidth(race, s), y, race, UiColor::kTextDim, s);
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
