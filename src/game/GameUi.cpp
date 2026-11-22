// Oberfläche des Spiels: Hauptmenü, Verbindungsaufbau, Pausemenü, Charakteransicht und HUD.

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "game/Game.h"
#include "models/SproutModel.h"

#include "rules/Crafting.h"
#include "ui/ItemIcons.h"
#include "models/PlayerModel.h"
#include "models/TreeModels.h"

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
constexpr uint32_t kSidebar = 0x0E0B08E6; // Leiste links, die Szene schimmert leicht durch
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

// Oberflächengröße: stufenlos mit der Fensterhöhe (720 px = 1) mal der Einstellung "Oberflächengröße" (früher in ganzen
// Stufen – beim Wechsel ins Vollbild sprang die Oberfläche dann plötzlich um ein Drittel). Die Menüs brauchen eine Fläche
// von 960 x 540 Einheiten; größer als das Fenster hergibt wird die Oberfläche daher nie (auch nicht in schmalen Fenstern)
// HUD (beim Spielen dauernd sichtbar: Leben, Schnellleiste, Info, Namen, Meldungen): kleiner als die Menüs, damit
// es die Szene nicht zustellt. Folgt der Oberflächengröße
float Game::hudScale() const { return uiScale() * 0.7f; }

float Game::uiScale() const {
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float wanted = H / 720.0f * (float)uiScalePercent_ / 100.0f;
    return std::max(0.5f, std::min({wanted, H / 540.0f, W / 960.0f}));
}

Camera Game::menuCamera() const { return menuSpot_; }

// Sichtweite in m von eye in Richtung yaw (waagerecht), bis das Gelände die Sichtlinie überragt; höchstens maxDistance.
// Bäume zählen nicht – nur Hügel und Berge sollen den Blick nicht gleich vor der Nase versperren.
static float terrainSightDistance(const Terrain& terrain, const Vec3& eye, float yaw, float maxDistance) {
    const Vec3 dir = forwardFromYawPitch(yaw, 0);
    for (float d = 4.0f; d < maxDistance; d *= 1.15f) // Schritte wachsen mit der Entfernung
        if (terrain.heightAt(eye.x + dir.x * d, eye.z + dir.z * d) > eye.y) return d;
    return maxDistance;
}

void Game::pickMenuSpot() {
    // Zufälliger Ort im Tal: nicht im Teich, nicht am steilen Hang, nicht im Stamm; Blick in die Richtung mit der
    // weitesten freien Sicht (von 8 zufällig gedrehten). Wer weit sieht, wird genommen, sonst der beste Versuch.
    constexpr float kRange = 600.0f;       // m um die Mitte (dort liegen Wald, Wiesen und der Teich)
    constexpr float kGoodSight = 250.0f;   // m, ab hier ist der Blick gut genug
    const Terrain& terrain = world_->terrain();
    Camera best;
    float bestSight = -1;
    for (int attempt = 0; attempt < 40 && bestSight < kGoodSight; ++attempt) {
        const Vec3 feet{menuRandom_.range(-kRange, kRange), 0, menuRandom_.range(-kRange, kRange)};
        if (terrain.isUnderWater(feet.x, feet.z) || terrain.normalAt(feet.x, feet.z, 2.0f).y < 0.85f) continue; // ~32°
        // Bäume in der Nähe: steht die Kamera in einer Krone, Ort verwerfen; sonst merken, wo sie den Blick versperren
        // (einmal über alle Bäume je Versuch – nur beim Ortswechsel, nicht pro Frame)
        constexpr float kNear = 25.0f; // m
        std::vector<Vec3> nearTrees;   // x, z, Kronenradius
        bool insideCrown = false;
        for (const Tree& t : world_->trees()) {
            const float dx = t.x - feet.x, dz = t.z - feet.z;
            if (std::abs(dx) > kNear || std::abs(dz) > kNear) continue;
            const float d = std::hypot(dx, dz);
            if (d < t.crownRadius + 1.5f) insideCrown = true;
            if (d < kNear) nearTrees.push_back({t.x, t.z, t.crownRadius});
        }
        if (insideCrown) continue;
        const Vec3 eye{feet.x, terrain.heightAt(feet.x, feet.z) + kPlayerEyeHeight + 0.6f, feet.z};
        const float yaw0 = menuRandom_.range(0, 2 * kPi);
        for (int i = 0; i < 8; ++i) {
            const float yaw = yaw0 + (float)i * (2 * kPi / 8);
            float sight = terrainSightDistance(terrain, eye, yaw, 2000.0f);
            // Ein naher Baum mitten im Bild (Krone bis ~15° neben der Blickachse) verkürzt die Sicht auf seinen Abstand
            const Vec3 dir = forwardFromYawPitch(yaw, 0);
            for (const Vec3& t : nearTrees) {
                const float dx = t.x - eye.x, dz = t.y - eye.z;
                const float along = dx * dir.x + dz * dir.z, across = std::abs(dx * dir.z - dz * dir.x);
                if (along > 0 && across < t.z + along * 0.27f) sight = std::min(sight, along);
            }
            if (sight <= bestSight) continue;
            bestSight = sight;
            best.position = eye;
            best.yaw = yaw;
            best.pitch = -0.04f; // leicht nach unten, damit Boden und Horizont im Bild sind
        }
    }
    if (bestSight < 0) best.position = {0, terrain.heightAt(0, 0) + kPlayerEyeHeight + 0.6f, 0}; // Notfall: Lichtung
    menuSpot_ = best;
}

void Game::updateMenuSpot() {
    // Stillstehende Ansicht, alle kMenuSpotSeconds ein neuer Ort; dazwischen kurz abblenden (verdeckt auch das
    // Nachladen von Gras und Schatten nach dem Sprung)
    constexpr float kMenuSpotSeconds = 20.0f, kFade = 0.8f; // s
    if (menuSpotWorld_ != world_.get()) { // neue Welt (oder Start): sofort ein Ort, ohne Aufblenden
        menuSpotWorld_ = world_.get();
        pickMenuSpot();
        menuSpotSince_ = time_ - kFade;
    } else if (time_ - menuSpotSince_ >= kMenuSpotSeconds) {
        pickMenuSpot();
        menuSpotSince_ = time_;
    }
    const float t = time_ - menuSpotSince_;
    const float dark = std::clamp(std::max(1.0f - t / kFade, 1.0f - (kMenuSpotSeconds - t) / kFade), 0.0f, 1.0f);
    if (dark > 0) {
        const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
        overlay_.rect(0, 0, W, H, (uint32_t)std::lround(dark * 255.0f)); // Schwarz mit Deckkraft dark
    }
}

// ---------------------------------------------------------------------------
// Hauptmenü: Leiste links mit Titel und Hauptpunkten, rechts die gewählte Seite (wie in den meisten Spielen).
// Die Weltauswahl beim Hosten ist eine Unterseite von "Mehrspieler" im selben Rahmen.
// ---------------------------------------------------------------------------
Game::MenuArea Game::drawMenuFrame(MenuCommand& command) {
    const float s = uiScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    Overlay& o = overlay_;

    // Leiste links, ganze Pixel breit (sonst verschwimmt die Kante zur Szene)
    const float sidebarW = std::round(std::min(std::clamp(W * 0.3f, 320 * s, 440 * s), W * 0.5f));
    o.rect(0, 0, sidebarW, H, kSidebar);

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
    // Weltauswahl und "Neue Welt" gehören zu Einzelspieler bzw. (beim Hosten) zu Mehrspieler
    const bool worldsPage = screen_ == Screen::Worlds || screen_ == Screen::NewWorld;
    const bool hostPage = worldsPage && worldsPurpose_ == WorldsPurpose::Host;
    const bool singlePage = worldsPage && worldsPurpose_ == WorldsPurpose::Singleplayer;
    struct Entry {
        const char* label;
        MenuCommand command;
        bool        selected;
        float       gapBefore; // Abstand zum vorigen Eintrag (Beenden steht etwas abgesetzt)
    };
    const Entry entries[] = {
        {"Einzelspieler", MenuCommand::Singleplayer, singlePage, 0},
        {"Mehrspieler", MenuCommand::Multiplayer, hostPage || (!worldsPage && menuPage_ == MenuPage::Multiplayer), 0},
        {"Charakter", MenuCommand::Character, !worldsPage && menuPage_ == MenuPage::Character, 0},
        {"Optionen", MenuCommand::Options, !worldsPage && menuPage_ == MenuPage::Options, 0},
        {"Modelle", MenuCommand::Models, false, 0},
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
        o.text(x, footY + lh + 4 * s, fitText(std::format("{} · {}", race.name, factionDef(faction_).name), w, s),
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
    case MenuCommand::Singleplayer: openWorlds(WorldsPurpose::Singleplayer); break;
    case MenuCommand::Multiplayer: openPage(MenuPage::Multiplayer); break;
    case MenuCommand::Character: openPage(MenuPage::Character); break;
    case MenuCommand::Options: openPage(MenuPage::Options); break;
    case MenuCommand::Models: openViewer(); break;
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

// ---------------------------------------------------------------------------
// Modellbetrachter: Szene wie im Spiel, rechts eine Bedienleiste (src/game/ModelViewer.h)
// ---------------------------------------------------------------------------
void Game::openViewer() {
    screen_ = Screen::Viewer;
    menuMessage_.clear();
    viewer_.open(*world_);
    setViewerGrass(false); // Füße und Schuhe frei sichtbar; in der Leiste wieder einschaltbar
}

void Game::setViewerGrass(bool on) {
    viewerGrass_ = on;
    if (on) grassField_.reset(*world_, worldSeed_); // lädt beim nächsten Frame alles um die Kamera neu
    else renderer_.uploadGrass(GrassData{});
}

Game::MenuArea Game::viewerPanel() const {
    const float s = uiScale(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float pad = 20 * s, w = std::min(380 * s, W * 0.42f);
    return {W - w - pad, pad, w, H - 2 * pad};
}

Game::MenuArea Game::viewerViewPanel() const {
    const float s = uiScale(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float pad = 20 * s, w = std::min(340 * s, W * 0.4f);
    const float h = kPagePadding * s * 2 + kRowHeight * s * 6 + 5 * 4 * s + Overlay::lineHeight(s) + 4 * s;
    return {pad, H - pad - h, w, h};
}

void Game::drawViewer() {
    ui_.begin(overlay_, window_.input(), window_, uiScale(), time_);
    const float s = uiScale(), m = kPagePadding * s, bh = kRowHeight * s, lh = Overlay::lineHeight(s);
    const float row = bh + 4 * s;
    Overlay& o = overlay_;
    ModelViewer& v = viewer_;
    if (!v.showUi) { // nur das Modell: H holt die Leisten zurück, Esc geht weiter zurück ins Menü
        ui_.end();
        if (window_.input().wasKeyPressed(VK_ESCAPE)) {
            if (!viewerGrass_) setViewerGrass(true);
            screen_ = Screen::MainMenu;
        }
        return;
    }

    // Rechts: was gezeigt wird
    const MenuArea a = viewerPanel();
    const float x = a.x + m, w = a.w - 2 * m;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Modelle", s);
    // Ganzzahliger Index n Werte weiter, ringsum (für die Auswahlzeilen mit Pfeilen)
    auto wrap = [](int index, int step, int count) { return ((index + step) % count + count) % count; };
    if (int d = ui_.choice("Modell", ModelViewer::subjectName(v.subject), x, cy, w, bh))
        v.subject = (ModelViewer::Subject)wrap((int)v.subject, d, ModelViewer::kSubjectCount);
    cy += row + 8 * s;

    switch (v.subject) {
    case ModelViewer::Subject::Figure: {
        if (int d = ui_.choice("Rasse", raceDef(v.race).name, x, cy, w, bh)) v.race = raceFromIndex(wrap((int)v.race, d, kRaceCount));
        cy += row;
        if (int d = ui_.choice("Animation", ModelViewer::animationName(v.animation), x, cy, w, bh))
            v.animation = (ModelViewer::Animation)wrap((int)v.animation, d, ModelViewer::kAnimationCount);
        cy += row;
        if (int d = ui_.choice("Farbvariante", std::format("{} von {}", v.look % kPlayerColorCount + 1, kPlayerColorCount),
                               x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % kPlayerColorCount, d, kPlayerColorCount);
        cy += row + 8 * s;
        cy = sectionTitle(o, x, cy, "Ausrüstung", s);
        // Ringe sieht man an der Figur nicht
        static constexpr int kShownSlots[] = {kSlotHead, kSlotNecklace, kSlotChest, kSlotHands, kSlotLegs, kSlotFeet,
                                              kSlotTool};
        for (int slot : kShownSlots) {
            if (cy + bh > a.y + a.h - m) break; // sehr kleines Fenster: lieber abschneiden als überlaufen
            const ItemDef* item = findItem(v.equipment[(size_t)slot]);
            if (ui_.choice(slotName(slot), item ? item->name : "nichts", x, cy, w, bh)) v.nextItem(slot);
            cy += row;
        }
        break;
    }
    case ModelViewer::Subject::Sprout:
        cy += wrappedText(o, x, cy, w,
                          "Anime-Figur nach Konzeptbild: Cel-Shading mit zwei Stufen und Umrisslinien (toon.frag). "
                          "Am besten vor weißem Hintergrund ansehen.",
                          UiColor::kTextDim, s);
        break;
    case ModelViewer::Subject::Tree: {
        const auto& species = v.treeSpecies();
        if (ui_.choice("Art", species.empty() ? "keine" : species[(size_t)v.speciesIndex()], x, cy, w, bh))
            v.nextSpecies();
        cy += row;
        if (ui_.button("Nächster Baum dieser Art", x, cy, w, bh)) v.nextTree();
        cy += row;
        o.text(x, cy, fitText(v.treeDescription(), w, s), UiColor::kTextDim, s);
        cy += lh + 8 * s;
        cy += wrappedText(o, x, cy, w, "Gezeigt werden echte Bäume der Welt, frei stehende zuerst.", UiColor::kTextDim, s);
        break;
    }
    case ModelViewer::Subject::Banner: {
        const FactionDef& def = factionDef(factionFromIndex(v.look % kFactionCount));
        if (int d = ui_.choice("Fraktion", def.name, x, cy, w, bh)) v.look = (uint8_t)wrap(v.look % kFactionCount, d, kFactionCount);
        cy += row + 8 * s;
        break;
    }
    case ModelViewer::Subject::Monster:
        if (int d = ui_.choice("Animation", ModelViewer::animationName(v.animation), x, cy, w, bh))
            v.animation = (ModelViewer::Animation)wrap((int)v.animation, d, ModelViewer::kAnimationCount);
        cy += row;
        if (int d = ui_.choice("Variante", std::format("{} von 3", v.look % 3 + 1), x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % 3, d, 3);
        cy += row + 8 * s;
        break;
    case ModelViewer::Subject::Nexus:
        if (int d = ui_.choice("Zustand", std::format("{} %", 100 - (v.look % 4) * 25), x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % 4, d, 4);
        cy += row + 8 * s;
        break;
    case ModelViewer::Subject::Bed:
        if (int d = ui_.choice("Decke", std::format("{} von {}", v.look % kPlayerColorCount + 1, kPlayerColorCount), x,
                               cy, w, bh))
            v.look = (uint8_t)wrap(v.look % kPlayerColorCount, d, kPlayerColorCount);
        cy += row + 8 * s;
        cy += wrappedText(o, x, cy, w,
                          renderer_.hasModel(ModelId::Bed)
                              ? "Modell aus Blender (models/bett), Decke in der Spielerfarbe."
                              : "Modelldatei fehlt (models/bett) - gezeigt wird das Ersatzmodell.",
                          UiColor::kTextDim, s);
        break;
    }

    // Unten links: Ansicht und Zurück
    const MenuArea b = viewerViewPanel();
    const float vx = b.x + m, vw = b.w - 2 * m;
    panel(o, b.x, b.y, b.w, b.h, s);
    float vy = b.y + m;
    float hours = clock_.hours();
    const int minutes = (int)std::lround(hours * 60.0f) % (24 * 60);
    if (ui_.slider("Uhrzeit", hours, 0.0f, 23.99f, std::format("{:02}:{:02}", minutes / 60, minutes % 60), vx, vy, vw,
                   bh * 2))
        clock_ = clockAtHours(hours, clock_.moonPhase, clock_);
    vy += bh * 2 + 4 * s;
    if (ui_.checkbox("Kamera dreht sich", v.autoTurn, vx, vy, vw, bh)) v.autoTurn = !v.autoTurn;
    vy += row;
    if (int d = ui_.choice("Hintergrund", ModelViewer::backgroundName(v.background), vx, vy, vw, bh))
        v.background = (ModelViewer::Background)wrap((int)v.background, d, ModelViewer::kBackgroundCount);
    vy += row;
    if (ui_.checkbox("Gras", viewerGrass_, vx, vy, vw, bh)) setViewerGrass(!viewerGrass_);
    vy += row;
    o.text(vx, vy, fitText("Ziehen, A/D: drehen · W/S: Abstand · H: Leisten", vw, s), UiColor::kTextDim, s);
    vy += lh + 4 * s;
    const bool back = ui_.button("Zurück (Esc)", vx, vy, vw, bh);
    ui_.end();

    if (back || window_.input().wasKeyPressed(VK_ESCAPE)) {
        if (!viewerGrass_) setViewerGrass(true); // das Menü zeigt die Wiese wieder mit Gras
        screen_ = Screen::MainMenu;
    }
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
    else if (host) openWorlds(WorldsPurpose::Host);
}

void Game::drawCharacterPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Charakter", s);

    ui_.textField("Name", nameInput_, kMaxNameBytes, x, cy, w, bh);
    cy += bh + 24 * s;

    // Rasse und Fraktion nebeneinander als Karten: Name und Kurzbeschreibung, die gewählte golden umrandet
    const float colGap = 16 * s, colW = (w - colGap) * 0.5f;
    const float nameScale = 1.15f * s, lh = Overlay::lineHeight(s);
    const float cardH = Overlay::lineHeight(nameScale) + lh + 26 * s;
    auto drawCard = [&](float cx, float top, bool selected, const char* name, const char* text, uint32_t swatch) {
        const bool clicked = ui_.card(cx, top, colW, cardH, selected);
        float tx = cx + 14 * s;
        if (swatch) { // Farbfeld der Fraktion
            o.rect(cx + 1 * s, top + 1 * s, std::max(3.0f, 5 * s), cardH - 2 * s, rgbToRgba(swatch));
            tx += 4 * s;
        }
        o.text(tx, top + 10 * s, name, selected ? UiColor::kAccent : UiColor::kText, nameScale, true, FontStyle::Bold);
        o.text(tx, top + 10 * s + Overlay::lineHeight(nameScale) + 5 * s, fitText(text, colW - (tx - cx) - 10 * s, s),
               UiColor::kTextDim, s);
        return clicked;
    };
    const float raceX = x, factionX = x + colW + colGap;
    sectionTitle(o, raceX, cy, "Rasse", s);
    sectionTitle(o, factionX, cy, "Fraktion", s);
    cy += lh + 8 * s;
    const int rows = std::max(kRaceCount, kFactionCount);
    for (int i = 0; i < rows; ++i) {
        const float top = cy + (float)i * (cardH + 6 * s);
        if (i < kRaceCount) {
            const Race race = raceFromIndex(i);
            if (drawCard(raceX, top, race == race_, raceDef(race).name, raceDef(race).advantage, 0)) chooseRace(race);
        }
        if (i < kFactionCount) {
            const Faction faction = factionFromIndex(i);
            const FactionDef& def = factionDef(faction);
            if (drawCard(factionX, top, faction == faction_, def.name, def.description, def.color)) chooseFaction(faction);
        }
    }
    cy += (float)rows * (cardH + 6 * s) + 10 * s;
    wrappedText(o, x, cy, w,
                "Die Rasse gehört online zum Spielstand einer Welt. Die Fraktion gilt bei jedem Betreten neu: "
                "Wer zur selben Fraktion gehört, kann dir nicht schaden, alle anderen schon. Gestorben wird im "
                "Lager der Fraktion wieder angefangen.",
                UiColor::kTextDim, s);
}

void Game::drawOptionsPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Optionen", s);

    // Reiter: alles auf einer Seite passte nicht mehr ins Panel
    static constexpr const char* kTabs[] = {"Grafik", "Anzeige", "Ton", "Steuerung"};
    constexpr int kTabCount = (int)std::size(kTabs);
    const float tabW = w / (float)kTabCount;
    for (int i = 0; i < kTabCount; ++i)
        if (ui_.tab(kTabs[i], x + (float)i * tabW, cy, tabW, bh, optionsTab_ == i)) optionsTab_ = i;
    cy += bh + 14 * s;

    // Eine Zeile mit Pfeilen: liefert -1/+1 (zurück/vor) oder 0; mit Stufen zeigen Punkte, wo man steht
    auto row = [&](std::string_view label, std::string_view value, Steps steps = {}) {
        const int step = ui_.choice(label, value, x, cy, w, bh, steps.index, steps.count);
        cy += bh + 4 * s;
        return step;
    };
    auto note = [&](const char* text) { cy += 12 * s + wrappedText(o, x, cy + 12 * s, w, text, UiColor::kTextDim, s); };

    if (optionsTab_ == 0) {
        const std::string scale = renderScale_ == Renderer::kAutoRenderScale
                                      ? std::format("automatisch ({} %)", renderer_.effectiveRenderScale())
                                      : std::format("{} %", renderScale_);
        if (int d = row("Renderauflösung", scale, optionSteps(Option::RenderScale))) cycleRenderScale(d);
        if (int d = row("Shaderdetail", simpleShading_ ? "einfach" : "voll", optionSteps(Option::Shading)))
            cycleShading(d);
        if (int d = row("Kantenglättung", msaaValue(), optionSteps(Option::Msaa))) cycleMsaa(d);
        if (int d = row("Schatten", shadowsValue(), optionSteps(Option::Shadows))) cycleShadows(d);
        if (int d = row("Wasserspiegelung", reflectionsValue(), optionSteps(Option::Reflections))) cycleReflections(d);
        if (int d = row("Wolken", cloudQualityValue(), optionSteps(Option::Clouds))) cycleCloudQuality(d);
        if (int d = row("Lichtstrahlen", lightShaftsValue(), optionSteps(Option::Shafts))) cycleLightShafts(d);
        // Nachbearbeitung: drei Schalter in einer Zeile (bei 130 % passt sonst nicht alles ins Panel)
        const float gapX = 6 * s, toggleW = (w - 2 * gapX) / 3;
        if (ui_.checkbox("Leuchten", bloom_, x, cy, toggleW, bh)) togglePostEffect(bloom_);
        if (ui_.checkbox("Verdeckung", ambientOcclusion_, x + toggleW + gapX, cy, toggleW, bh))
            togglePostEffect(ambientOcclusion_);
        if (ui_.checkbox("Farbabstimmung", colorGrading_, x + 2 * (toggleW + gapX), cy, toggleW, bh))
            togglePostEffect(colorGrading_);
        cy += bh + 4 * s; // (kein Hinweis darunter: bei 130 % ist das Panel hier voll)
    } else if (optionsTab_ == 1) {
        if (int d = row("Anzeigemodus", displayModeValue(), optionSteps(Option::Display))) cycleDisplayMode(d);
        if (ui_.checkbox("VSync", vsync_, x, cy, w, bh)) toggleVsync();
        cy += bh + 4 * s;
        // Max. FPS frei eintippen (nur Ziffern; leer = unbegrenzt)
        ui_.textField("Max. FPS (leer = unbegrenzt)", maxFpsInput_, 4, x, cy, w, bh);
        std::erase_if(maxFpsInput_, [](char c) { return c < '0' || c > '9'; });
        if (const int typed = maxFpsInput_.empty() ? 0 : std::atoi(maxFpsInput_.c_str()); typed != maxFps_)
            setMaxFps(typed);
        cy += bh + 4 * s;
        const std::string bg = backgroundFps_ > 0 ? std::format("{}", backgroundFps_) : std::string("wie Max. FPS");
        if (int d = row("FPS im Hintergrund", bg, optionSteps(Option::BackgroundFps))) cycleBackgroundFps(d);
        if (int d = row("Oberflächengröße", std::format("{} %", uiScalePercent_), optionSteps(Option::UiScale)))
            cycleUiScale(d);
        if (ui_.checkbox("Bildschirmwackeln bei Treffern", screenShake_, x, cy, w, bh)) toggleScreenShake();
        cy += bh + 4 * s;
        if (ui_.checkbox("Minimap dreht sich mit", minimapTurns_, x, cy, w, bh)) {
            minimapTurns_ = !minimapTurns_;
            saveSettings();
        }
        cy += bh + 4 * s;
        note("VSync: kein Reißen im Bild, aber höchstens so viele Bilder, wie der Monitor zeigt. Max. FPS und FPS im "
             "Hintergrund (Fenster ohne Fokus) sparen Strom und Wärme.");
    } else if (optionsTab_ == 2) {
        if (int d = row("Lautstärke", volume_ > 0 ? std::format("{} %", volume_) : std::string("aus"),
                        optionSteps(Option::Volume)))
            cycleVolume(d);
    } else {
        // Steuerung: im Spiel gibt es keine Hinweise mehr, hier steht alles
        static constexpr std::pair<const char*, const char*> kControls[] = {
            {"W A S D", "Laufen"},
            {"Shift", "Sprinten (kostet Ausdauer)"},
            {"Leertaste", "Springen (kostet Ausdauer)"},
            {"Linksklick", "Angreifen bzw. Baum fällen"},
            {"1 - 6", "Schnellleiste: Gegenstand anlegen"},
            {"C", "Charakter und Tasche"},
            {"Tab", "Spielerliste (online)"},
            {"Enter", "Chat (online) - \"/ki TEXT\" an die KI des Hosts"},
            {"Esc", "Menü"},
            {"Verteidigung", ""},
            {"E", "Holzscheite, Äste, Steine aufheben; am eigenen Bett: hineinlegen"},
            {"C", "Herstellen (links im Charakterfenster)"},
            {"G", "Baumodus: Tab Teil wählen, R drehen, Rechtsklick abreißen"},
            {"B / N", "Bett aufstellen / Nexus versetzen (vor Runde 1)"},
            {"V", "Bereit für die nächste Runde"},
        };
        const float lh = Overlay::lineHeight(s), keyW = 120 * s;
        for (const auto& [key, action] : kControls) {
            if (cy + lh > a.y + a.h - m) break; // kleines Fenster: lieber abschneiden als überlaufen
            if (!*action) { // Abschnitt
                cy += 6 * s;
                o.text(x, cy, key, UiColor::kAccent, s, true, FontStyle::Bold);
                cy += lh + 4 * s;
                continue;
            }
            o.text(x, cy, key, UiColor::kText, s, true, FontStyle::Bold);
            o.text(x + keyW, cy, action, UiColor::kTextDim, s);
            cy += lh + 4 * s;
        }
    }
}

// ---------------------------------------------------------------------------
// Weltauswahl (Einzelspieler und Hosten): gespeicherte Welt wählen oder eine neue anlegen
// ---------------------------------------------------------------------------
namespace {
// Einstellungen einer Welt in einer Zeile, z. B. "Gebirge · Teich · Wald normal · Wechselhaft · Tag 15/Nacht 5 min"
std::string settingsSummary(const WorldSettings& w) {
    return std::format("{} · Tal: {} · Seen: {} · Flüsse: {} · Wald {} · {} · Tag {} / Nacht {}",
                       mountainsName(w.mountains), valleyMountainsName(w.valleyMountains), lakesName(w.lakes),
                       riversName(w.rivers), treesName(w.trees), weatherName(w.weather), durationText(w.dayMinutes),
                       durationText(w.nightMinutes));
}
} // namespace

void Game::drawWorldsMenu() {
    const float s = uiScale();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);
    MenuCommand command = MenuCommand::None;
    const MenuArea a = drawMenuFrame(command);
    const bool hosting = worldsPurpose_ == WorldsPurpose::Host;

    const float m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, rowGap = 6 * s, lh = Overlay::lineHeight(s);
    const float rowH = bh + lh; // zwei Zeilen: Name und Angaben, darunter die Einstellungen
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, hosting ? "Spiel hosten" : "Einzelspieler", s);

    // So viele Welten pro Seite, wie über den festen Teil (Hinweis, Knöpfe) passen
    const float fixedBelow = 1.6f * gap + lh * 1.3f + gap + bh + m;
    const float listTop = cy + lh + 8 * s;
    const float listSpace = a.y + a.h - fixedBelow - listTop - (bh + gap); // eine Zeile für "Seite x von y"
    const int rowsPerPage = std::clamp((int)((listSpace + rowGap) / (rowH + rowGap)), 1, 6);

    const int worldCount = (int)worlds_.size();
    const int pages = std::max(1, (worldCount + rowsPerPage - 1) / rowsPerPage);
    worldsPage_ = std::clamp(worldsPage_, 0, pages - 1);
    const int first = worldsPage_ * rowsPerPage;
    const int rows = std::min(rowsPerPage, worldCount - first);

    // --- gespeicherte Welten (eine Zeile = ein Knopf) ---
    cy = sectionTitle(o, x, cy, "Welten", s);
    int chosen = -1;
    if (worldCount == 0) {
        o.text(x, cy, "Noch keine - lege eine neue Welt an.", UiColor::kTextDim, s);
        cy += lh + gap;
    }
    for (int i = first; i < first + rows; ++i) {
        const WorldInfo& world = worlds_[(size_t)i];
        if (ui_.button("", x, cy, w, rowH)) chosen = i;
        const std::string last = world.lastPlayed.empty() ? std::string("noch nie gespielt")
                                                          : "zuletzt " + world.lastPlayed.substr(0, 10); // nur Datum
        const std::string info = hosting ? std::format("{} Spieler · {}", world.players, last) : last;
        const float infoW = Overlay::textWidth(info, s);
        const float textY = cy + (rowH - 2 * lh - 4 * s) * 0.5f;
        const std::string name = fitText(pathToUtf8(world.dir.filename()), w - infoW - 40 * s, s);
        o.text(x + 12 * s, textY, name, UiColor::kText, s, true, FontStyle::Bold);
        o.text(x + w - 12 * s - infoW, textY, info, UiColor::kTextDim, s);
        o.text(x + 12 * s, textY + lh + 4 * s, fitText(settingsSummary(world.settings), w - 24 * s, s),
               UiColor::kTextDim, s);
        cy += rowH + rowGap;
    }
    if (worldCount > 0) cy -= rowGap;
    if (pages > 1) {
        cy += gap;
        const float bw = w * 0.3f;
        if (ui_.button("<", x, cy, bw, bh)) --worldsPage_;
        o.textCentered(x + w * 0.5f, cy + (bh - lh) * 0.5f, std::format("Seite {} von {}", worldsPage_ + 1, pages),
                       UiColor::kTextDim, s);
        if (ui_.button(">", x + w - bw, cy, bw, bh)) ++worldsPage_;
    }

    // --- unten: Hinweis und Knöpfe ---
    cy = a.y + a.h - m - bh - gap - lh * 1.3f;
    o.text(x, cy,
           fitText(hosting ? "Freunde treten der Welt bei; dein Spielstand darin ist derselbe wie allein."
                           : "Jede Welt lässt sich auch unter Mehrspieler hosten - mit demselben Spielstand.",
                   w, s),
           UiColor::kTextDim, s);
    cy += lh * 1.3f + gap;
    const float half = (w - gap) * 0.5f;
    const bool create = ui_.button("Neue Welt ...", x, cy, half, bh);
    const bool back = ui_.button("Zurück", x + half + gap, cy, half, bh) || window_.input().wasKeyPressed(VK_ESCAPE);
    ui_.end();
    drawMenuMessage(a);

    // Erst nach ui_.end() handeln: Spielen und Hosten wechseln den Bildschirm
    if (command != MenuCommand::None) {
        handleMenuCommand(command);
    } else if (back) {
        screen_ = Screen::MainMenu;
        menuPage_ = hosting ? MenuPage::Multiplayer : MenuPage::None;
        menuMessage_.clear();
    } else if (chosen >= 0) {
        playWorld(worlds_[(size_t)chosen]);
    } else if (create) {
        openNewWorld();
    }
}

// Neue Welt: Name, Seed und Einstellungen; danach gleich spielen bzw. hosten
void Game::drawNewWorldMenu() {
    const float s = uiScale();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);
    MenuCommand command = MenuCommand::None;
    const MenuArea a = drawMenuFrame(command);
    const bool hosting = worldsPurpose_ == WorldsPurpose::Host;

    const float m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, lh = Overlay::lineHeight(s);
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, "Neue Welt", s);

    // Name und Seed nebeneinander
    const float nameW = (w - gap) * 0.6f, seedW = w - gap - nameW;
    bool create = ui_.textField("Name", newWorldName_, kMaxWorldNameBytes, x, cy, nameW, bh,
                                Overlay::textWidth("Name", s) + 14 * s);
    create |= ui_.textField("Seed", newWorldSeed_, 10, x + nameW + gap, cy, seedW, bh,
                            Overlay::textWidth("Seed", s) + 14 * s);
    cy += bh + 6 * s;
    o.text(x + nameW + gap, cy, fitText("leer = zufällig", seedW, s), UiColor::kTextDim, s);
    cy += lh + gap;

    // Einstellungen in zwei Spalten; Pfeile schalten die Stufe (an den Enden bleibt sie stehen), Punkte darunter
    // zeigen, wo man steht
    WorldSettings& n = newWorldSettings_;
    struct Setting {
        const char* label;
        uint8_t*    level;
        std::string value;
    };
    const float colW = (w - gap) * 0.5f;
    // Spielmodus; bei Verteidigung dazu Runden, Schwierigkeit, Gebiet und Vorbereitung (docs/KONZEPT.md)
    cy = sectionTitle(o, x, cy, "Spiel", s);
    {
        const Setting game[] = {
            {"Spielmodus", &n.mode, gameModeName(n.mode)},
            {"Runden", &n.rounds, roundsName(n.rounds)},
            {"Schwierigkeit", &n.difficulty, difficultyName(n.difficulty)},
            {"Gebiet", &n.area, areaName(n.area)},
            {"Vorbereitung", &n.prepare, prepareName(n.prepare)},
        };
        const size_t shown = n.defense() ? std::size(game) : 1;
        float labelW = 0;
        for (const Setting& set : game) labelW = std::max(labelW, Overlay::textWidth(set.label, s));
        const float valueW = colW - 12 * s - labelW - 16 * s - 2 * ui_.choiceArrowWidth() - 4 * s;
        for (size_t i = 0; i < shown; ++i) {
            const Setting& set = game[i];
            const float sx = x + (float)(i % 2) * (colW + gap), sy = cy + (float)(i / 2) * (bh + 4 * s);
            const int levels = i == 0 ? 2 : WorldSettings::kLevels;
            if (int d = ui_.choice(set.label, set.value, sx, sy, colW, bh, *set.level, levels, valueW))
                *set.level = (uint8_t)std::clamp(*set.level + d, 0, levels - 1);
        }
        // Projekt mit den Regeln der Partie (Editor "Logik"): nur zur Wahl, wenn es außer dem Beispiel eines gibt.
        // Steht auf dem freien sechsten Platz des Rasters (rechts neben "Vorbereitung") – die Seite wird nicht höher
        if (n.defense() && projectChoices_.size() > 1) {
            const auto it = std::find(projectChoices_.begin(), projectChoices_.end(), newWorldProject_);
            const int at = it == projectChoices_.end() ? 0 : (int)(it - projectChoices_.begin());
            const float sx = x + (float)(shown % 2) * (colW + gap), sy = cy + (float)(shown / 2) * (bh + 4 * s);
            if (int d = ui_.choice("Projekt", projectChoices_[(size_t)at], sx, sy, colW, bh, at, (int)projectChoices_.size(), valueW))
                newWorldProject_ = projectChoices_[(size_t)std::clamp(at + d, 0, (int)projectChoices_.size() - 1)];
        }
        cy += (float)((shown + 1) / 2) * (bh + 4 * s) + gap;
    }
    // Bringt das Projekt eine Karte mit (Szene aus dem Editor), kommt die Landschaft von dort: nur Wetter und Zeit
    std::string map;
    if (n.defense())
        for (size_t i = 0; i < projectChoices_.size() && i < projectMaps_.size(); ++i)
            if (projectChoices_[i] == (newWorldProject_.empty() ? std::string(kDefaultProject) : newWorldProject_))
                map = projectMaps_[i];
    cy = sectionTitle(o, x, cy, map.empty() ? "Landschaft, Wetter und Zeit" : "Wetter und Zeit", s);
    const Setting settings[] = {
        {"Berge", &n.mountains, mountainsName(n.mountains)},
        {"Berge im Tal", &n.valleyMountains, valleyMountainsName(n.valleyMountains)},
        {"Seen", &n.lakes, lakesName(n.lakes)},
        {"Flüsse", &n.rivers, riversName(n.rivers)},
        {"Wald", &n.trees, treesName(n.trees)},
        {"Wetter", &n.weather, weatherName(n.weather)},
    };
    // Wertspalte so breit, wie die längste Beschriftung übrig lässt – gleich für alle Zeilen (Raster), lange Werte wie
    // "Einzelne Berge" passen so ganz hinein
    float labelW = 0;
    for (const Setting& set : settings) labelW = std::max(labelW, Overlay::textWidth(set.label, s));
    const float valueW = colW - 12 * s - labelW - 16 * s - 2 * ui_.choiceArrowWidth() - 4 * s;
    const size_t firstShown = map.empty() ? 0 : std::size(settings) - 1; // mit Karte nur das Wetter
    for (size_t i = firstShown; i < std::size(settings); ++i) {
        const Setting& set = settings[i];
        const size_t slot = i - firstShown;
        const float sx = x + (float)(slot % 2) * (colW + gap), sy = cy + (float)(slot / 2) * (bh + 4 * s);
        if (int d = ui_.choice(set.label, set.value, sx, sy, colW, bh, *set.level, WorldSettings::kLevels, valueW))
            *set.level = (uint8_t)std::clamp(*set.level + d, 0, WorldSettings::kLevels - 1);
    }
    if (!map.empty()) { // an der Stelle der Landschaft: woher sie kommt
        const float ty = cy + bh + 4 * s + (bh - Overlay::lineHeight(s)) * 0.5f;
        o.text(x, ty, std::format("Karte \"{}\" aus dem Projekt", map), UiColor::kAccent, s);
        o.text(x, ty + Overlay::lineHeight(s) + 4 * s, "Gelände, Wald und Gewässer wie im Editor gebaut.",
               UiColor::kTextDim, s);
    }
    // Tag und Nacht: 5 min bis 12 h in 5-min-Schritten – zu viele für Pfeile, daher Schieberegler (rasten in
    // 5-min-Schritten ein; mit Fokus schieben die Pfeiltasten um 5 min)
    cy += 3 * (bh + 4 * s);
    const float sliderH = bh + 8 * s;
    for (int i = 0; i < 2; ++i) {
        uint16_t& minutes = i == 0 ? n.dayMinutes : n.nightMinutes;
        float value = minutes;
        if (ui_.slider(i == 0 ? "Tag" : "Nacht", value, (float)WorldSettings::kMinMinutes,
                       (float)WorldSettings::kMaxMinutes, durationText(minutes), x + (float)i * (colW + gap), cy, colW,
                       sliderH, (float)WorldSettings::kMinuteStep))
            minutes = (uint16_t)std::lround(value);
    }

    // Unten: anlegen bzw. zurück
    cy = a.y + a.h - m - bh;
    const float half = (w - gap) * 0.5f;
    create |= ui_.button(hosting ? "Erstellen und hosten" : "Erstellen und spielen", x, cy, half, bh);
    const bool back = ui_.button("Zurück", x + half + gap, cy, half, bh) || window_.input().wasKeyPressed(VK_ESCAPE);
    ui_.end();
    drawMenuMessage(a);

    if (command != MenuCommand::None) {
        handleMenuCommand(command);
    } else if (back) {
        menuMessage_.clear();
        screen_ = Screen::Worlds;
    } else if (create) {
        createWorld();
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
    // Hat die Welt eine Karte aus dem Editor, lädt sie der Client nach dem Verbinden vom Server
    const float loaded = net_.loadProgress();
    o.textCentered(W * 0.5f, py + 22 * s,
                   loaded >= 0 ? std::format("Lade die Karte vom Server ... {:.0f} %", loaded * 100.0f)
                               : std::format("Verbinde mit {}{}", net_.addressText(), std::string(dots, '.')),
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
    if (pauseOptions_) { // dieselbe Seite wie im Hauptmenü, darunter "Zurück"
        const float bh = 30 * s, gap = 10 * s;
        const float pw = std::min(W - 32 * s, 640 * s), ph = std::min(H - 32 * s, 640 * s);
        const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
        drawOptionsPage({px, py, pw, ph - bh - gap});
        const bool back = ui_.button("Zurück", px, py + ph - bh, pw, bh);
        ui_.end();
        if (back) pauseOptions_ = false;
        return;
    }
    const bool online = mode_ == Mode::Online;
    const bool hosting = online && host_.isRunning();
    // Beim Hosten zwei Zeilen mehr: Adressen für die Freunde (IPv6 ist lang, daher breiter)
    const float addressLines = hosting ? 2 * (Overlay::lineHeight(s) + 4 * s) : 0;
    const float kiRow = hosting ? 40 * s : 0; // beim Hosten: Schalter "KI im Chat"
    const float pw = std::min(W - 32 * s, (hosting ? 480 : 420) * s),
                ph = (online ? 346 : 332) * s + addressLines + kiRow;
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    panel(o, px, py, pw, ph, s);

    float cy = py + 18 * s;
    o.textCentered(W * 0.5f, cy, "Pause", UiColor::kText, 2 * s, true, FontStyle::Title);
    cy += Overlay::lineHeight(2 * s) + 4 * s;
    std::string info = !online   ? (localStore_ ? std::format("Einzelspieler · \"{}\"", pathToUtf8(localStore_->dir().filename()))
                                                : std::string("Lokales Spiel"))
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
        o.textCentered(W * 0.5f, cy - 6 * s, std::format("{} Spieler online", humanCount()), UiColor::kTextDim, s);
        cy += 14 * s;
    }

    const float x = px + 20 * s, w = pw - 40 * s, bh = 30 * s, gap = 10 * s;
    bool resume = ui_.button("Weiterspielen", x, cy, w, bh);
    cy += bh + gap;
    bool character = ui_.button("Charakter (C)", x, cy, w, bh);
    cy += bh + gap;
    bool options = ui_.button("Optionen", x, cy, w, bh);
    cy += bh + gap;
    bool debug = ui_.button("Debug-Leiste (F2)", x, cy, w, bh);
    cy += bh + gap;
    if (hosting) { // "/ki" im Chat startet Claude Code dieses Rechners (Abo des Hosts, ohne Zusatzkosten)
        if (ui_.checkbox("KI im Chat (Claude Code)", kiChat_, x, cy, w, bh)) {
            kiChat_ = !kiChat_;
            host_.consoleLine(kiChat_ ? "ki an" : "ki aus");
            saveSettings();
        }
        cy += bh + gap;
    }
    bool leave = ui_.button(host_.isRunning() ? "Hosten beenden" : online ? "Verbindung trennen" : "Zum Hauptmenü",
                            x, cy, w, bh);
    cy += bh + gap;
    bool quit = ui_.button("Spiel beenden", x, cy, w, bh);
    ui_.end();
    o.textCentered(W * 0.5f, py + ph + 10 * s, "Esc: weiterspielen", UiColor::kTextDim, s);

    if (resume) window_.setMouseCaptured(true);
    if (character) openCharacter();
    if (options) {
        pauseOptions_ = true;
        ui_.focus(0);
    }
    if (debug) debugPanel_ = true; // Maus bleibt frei, statt des Pausemenüs die Leiste rechts
    if (leave) leaveSession(host_.isRunning() ? "Hosten beendet, die Welt ist gespeichert."
                            : online          ? "Verbindung getrennt."
                            : localStore_     ? "Spielstand gespeichert."
                                              : "",
                            false);
    if (quit) window_.requestClose();
}

// ---------------------------------------------------------------------------
// Debug-Leiste rechts (F2): klein, damit das Spiel sichtbar bleibt und man die Wirkung sofort sieht.
// Online gilt alles für alle Spieler (der Server führt Uhr, Mond und NPC-Schalter).
// ---------------------------------------------------------------------------
void Game::drawDebugPanel() {
    const float s = uiScale() * 0.9f;
    const float W = (float)window_.clientWidth();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, time_);

    const float pw = 270 * s, m = 10 * s, rowH = 24 * s, sliderH = 40 * s, gap = 5 * s;
    const float px = W - pw - 12 * s, py = 56 * s, x = px + m, w = pw - 2 * m;
    const int defenseRows = defense_.active() ? 4 : 0; // Verteidigung: Phase weiter, alle besiegen, neu, Rohstoffe
    const float ph = m + Overlay::lineHeight(s) + 8 * s + 5 * (sliderH + gap) + (float)(8 + defenseRows) * (rowH + gap) +
                     Overlay::lineHeight(s) + m;
    panel(o, px, py, pw, ph, s);
    float cy = py + m;
    o.text(x, cy, "Debug", UiColor::kAccent, s, true, FontStyle::Bold);
    const std::string_view hint = "F2 / Esc: zurück ins Spiel";
    o.text(x + w - Overlay::textWidth(hint, s * 0.85f), cy + 2 * s, hint, UiColor::kTextDim, s * 0.85f);
    cy += Overlay::lineHeight(s) + 8 * s;

    float time = clock_.time;
    const bool timeChanged = ui_.slider("Uhrzeit", time, 0.0f, clock_.cycleSeconds(),
                                        clockText(clock_) + (clock_.isNight() ? " Nacht" : ""), x, cy, w, sliderH);
    cy += sliderH + gap;
    const bool stop = ui_.checkbox("Zeit läuft", !clock_.stopped, x, cy, w, rowH);
    cy += rowH + gap;
    float moon = clock_.moonPhase;
    const bool moonChanged = ui_.slider("Mond", moon, 0.0f, 0.999f,
                                        std::format("{} {:.0f} %", moonPhaseName(moon), moon * 100.0f), x, cy, w,
                                        sliderH);
    cy += sliderH + gap;
    // Wolken: fest einstellen (Schieber) oder das Wetter wechseln lassen
    const double serverTime = remotes_.serverSeconds().value_or(time_);
    float clouds = cloudCover(clock_, serverTime, worldSeed_);
    const bool cloudsChanged = ui_.slider("Wolken", clouds, 0.0f, 1.0f,
                                          std::format("{:.0f} %{}", clouds * 100.0f, clock_.clouds < 0 ? " (Wetter)" : ""),
                                          x, cy, w, sliderH);
    cy += sliderH + gap;
    float cirrus = cirrusAmount(clock_, serverTime, worldSeed_);
    const bool cirrusChanged = ui_.slider("Schleier", cirrus, 0.0f, 1.0f,
                                          std::format("{:.0f} %{}", cirrus * 100.0f, clock_.cirrus < 0 ? " (Wetter)" : ""),
                                          x, cy, w, sliderH);
    cy += sliderH + gap;
    float wind = windStrength(clock_, serverTime, worldSeed_);
    const bool windChanged = ui_.slider("Wind", wind, 0.0f, 1.0f,
                                        std::format("{:.0f} % · {:.0f} m/s{}", wind * 100.0f, windSpeed(wind),
                                                    clock_.wind < 0 ? " (Wetter)" : ""),
                                        x, cy, w, sliderH);
    cy += sliderH + gap;
    // Wetter: Wolken und Wind wechseln von selbst bzw. bleiben fest, wie sie gerade sind
    const bool weatherRuns = clock_.clouds < 0 && clock_.cirrus < 0 && clock_.wind < 0;
    const bool weather = ui_.checkbox("Wetter wechselt", weatherRuns, x, cy, w, rowH);
    cy += rowH + gap;
    const bool npcs = ui_.checkbox("NPC angehalten (F9)", npcsPaused_, x, cy, w, rowH);
    cy += rowH + gap;
    int defenseCommand = 0; // DebugDefense: 1 Phase weiter, 2 alle Gegner besiegen, 3 Partie neu
    if (defenseRows > 0) {
        if (ui_.button("Phase weiter", x, cy, w, rowH)) defenseCommand = 1;
        cy += rowH + gap;
        if (ui_.button("Alle Gegner besiegen", x, cy, w, rowH)) defenseCommand = 2;
        cy += rowH + gap;
        if (ui_.button("Partie neu beginnen", x, cy, w, rowH)) defenseCommand = 3;
        cy += rowH + gap;
        if (ui_.button("Rohstoffe geben (je 50)", x, cy, w, rowH)) defenseCommand = 4;
        cy += rowH + gap;
    }
    const bool camera = ui_.checkbox("Koordinaten (F3)", showCamera_, x, cy, w, rowH);
    cy += rowH + gap;
    const bool fly = ui_.checkbox("Schweben (F4)", flying(), x, cy, w, rowH);
    cy += rowH + gap;
    // Atmosphäre (nur bei diesem Spieler; Zahl = Teilchen im Bild, zum Einschätzen der Kosten)
    const bool ambience = ui_.checkbox("Ambiente", showAmbience_, x, cy, w, rowH,
                                       showAmbience_ ? std::format("{} Teilchen", particles_.size()) : "");
    cy += rowH + gap;
    const bool collision = ui_.checkbox("Kollision zeigen", showCollision_, x, cy, w, rowH);
    cy += rowH + gap;
    static constexpr const char* kWaterViews[] = {"normal", "Fresnel", "Normalen", "nur Spiegelung", "SSR/Probe"};
    const int water = ui_.choice("Wasser", kWaterViews[waterView_], x, cy, w, rowH);
    cy += rowH + gap;
    // Nachbearbeitung einzeln ansehen (wie --post-view)
    static constexpr const char* kPostViews[] = {"normal", "nur Verdeckung", "nur Bloom"};
    const int picture = ui_.choice("Bild", kPostViews[postView_], x, cy, w, rowH);
    cy += rowH + gap;
    o.text(x, cy, std::format("Tag {:.0f} min, Nacht {:.0f} min, Mond +{:.0f} %/Nacht", clock_.daySeconds() / 60.0f,
                              clock_.nightSeconds() / 60.0f, kMoonStepPerNight * 100.0f),
           UiColor::kTextDim, s * 0.85f);
    ui_.end();

    if (stop) toggleClockStopped();
    if (timeChanged) setClockTime(time);
    if (moonChanged) setMoonPhase(moon);
    if (cloudsChanged) setClouds(clouds);
    if (cirrusChanged) setCirrus(cirrus);
    if (windChanged) setWind(wind);
    if (weather) {
        setClouds(weatherRuns ? cloudCover(clock_, serverTime, worldSeed_) : -1.0f);
        setCirrus(weatherRuns ? cirrusAmount(clock_, serverTime, worldSeed_) : -1.0f);
        setWind(weatherRuns ? windStrength(clock_, serverTime, worldSeed_) : -1.0f);
    }
    if (npcs) toggleNpcs();
    if (defenseCommand > 0) inventory_.debugDefense((uint8_t)defenseCommand);
    if (camera) toggleCameraInfo();
    if (fly) toggleFlying();
    if (ambience) showAmbience_ = !showAmbience_;
    if (collision) showCollision_ = !showCollision_;
    if (water) {
        waterView_ = ((waterView_ + water) % 5 + 5) % 5;
        renderer_.setWaterView(waterView_);
    }
    if (picture) {
        postView_ = ((postView_ + picture) % 3 + 3) % 3;
        renderer_.setPostView(postView_);
    }
}

// ---------------------------------------------------------------------------
// Charakteransicht
// ---------------------------------------------------------------------------
void Game::drawCharacterScreen() {
    const float s = uiScale();
    CharacterScreen::Info info{
        .name = nameInput_,
        .color = kPlayerColors[ownColorIndex()],
        .subtitle = mode_ == Mode::Online
                        ? std::format("{} · {} · auf {}", raceDef(player_.race()).name, factionDef(ownFaction()).name,
                                      serverName_)
                        : std::format("{} · {} · {}", raceDef(player_.race()).name, factionDef(ownFaction()).name,
                                      localStore_ ? pathToUtf8(localStore_->dir().filename()) : "Lokales Spiel"),
    };
    if (mode_ == Mode::Online)
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id == net_.playerId()) info.name = p.name; // so, wie der Server ihn vergeben hat
    if (character_.draw(overlay_, window_.input(), inventory_, info, s, (float)window_.clientWidth(),
                        (float)window_.clientHeight(), time_))
        closeCharacter();
    if (worldSettings_.defense() && character_.blend() > 0.9f) drawCrafting(s);
}

// Verteidigung: Rezepte links neben den Ausrüstungsplätzen. Je Rezept Symbol, Name, Zutaten (fehlende rot) und ein
// Knopf; Werkbank-Rezepte nur an einer Werkbank (kommt mit dem Bausystem)
void Game::drawCrafting(float s) {
    Overlay& o = overlay_;
    const float H = (float)window_.clientHeight();
    const float m = 10 * s, lh = Overlay::lineHeight(s), rowH = 2 * lh + 10 * s, gap = 4 * s;
    const float x = 16 * s, w = std::min(320 * s, character_.leftEdge() - 32 * s);
    if (w < 170 * s) return; // zu schmales Fenster: kein Platz neben der Figur
    const auto list = recipes();
    // An einer Werkbank (wie der Server prüft, Server::nearWorkbench)?
    bool nearBench = false;
    for (const Piece& p : pieces_)
        if (p.kind == PieceKind::Workbench) {
            const Vec3 c = pieceCenter(p, world_->terrain());
            nearBench |= std::hypot(c.x - player_.state().feet.x, c.z - player_.state().feet.z) <= kWorkbenchReach;
        }
    const float h = std::min(H - 32 * s, m + lh + 8 * s + (float)list.size() * (rowH + gap) + m);
    const float y = std::max(16 * s, (H - h) * 0.5f);
    panel(o, x, y, w, h, s);
    ui_.begin(o, window_.input(), window_, s, time_);
    float cy = y + m;
    o.text(x + m, cy, "Herstellen", UiColor::kAccent, s, true, FontStyle::Bold);
    cy += lh + 8 * s;
    const Inventory& inv = inventory_.view();
    const float px = std::max(1.0f, std::round(2 * s)), icon = kItemIconPixels * px;
    const float buttonW = Overlay::textWidth("Herstellen", s) + 16 * s;
    for (size_t i = 0; i < list.size(); ++i) {
        if (cy + rowH > y + h - m) break; // sehr kleines Fenster: abschneiden statt überlaufen
        const Recipe& r = list[i];
        const ItemDef* result = findItem(r.result);
        if (!result) continue;
        const bool atBench = !r.workbench || nearBench;
        const bool ok = atBench && canCraft(inv, r);
        drawItemIcon(o, *result, x + m, cy + (rowH - icon) * 0.5f, px, ok ? 1.0f : 0.5f);
        const float tx = x + m + icon + 8 * s, tw = w - (tx - x) - buttonW - 2 * m;
        const std::string name = std::string(result->name) + (r.workbench ? " · Werkbank" : "");
        o.text(tx, cy + 2 * s, fitText(name, tw, s), ok ? UiColor::kText : UiColor::kTextDim, s);
        // Zutaten: "3 Holz · 2 Stein", was fehlt rot; Werkbank-Rezepte mit Hinweis
        float ix = tx;
        for (const Ingredient& in : r.needs) {
            if (in.item == 0) continue;
            int have = 0;
            for (int sl = kFirstBagSlot; sl < kInventorySlotCount; ++sl)
                if (inv.slots[(size_t)sl] == in.item) have += inv.count(sl);
            const std::string part = std::format("{}{} {}", ix > tx ? "· " : "", in.count, findItem(in.item)->name);
            if (ix + Overlay::textWidth(part, s * 0.85f) > tx + tw) break;
            o.text(ix, cy + lh + 4 * s, part, have >= in.count ? UiColor::kTextDim : UiColor::kError, s * 0.85f);
            ix += Overlay::textWidth(part, s * 0.85f) + 4 * s;
        }
        if (ui_.button(ok ? "Herstellen" : "–", x + w - m - buttonW, cy + (rowH - 26 * s) * 0.5f, buttonW, 26 * s) && ok)
            inventory_.craftRecipe((uint8_t)i);
        cy += rowH + gap;
    }
    ui_.end();
}

// Die eigene Figur sieht man nur in der Charakteransicht (sonst steckt die Kamera im Kopf)
void Game::appendOwnModel(const Camera& firstPerson, float frameTime) {
    ownAnimation_.update(player_.state(), frameTime);
    // Der Hieb kommt aus der Spiellogik (updateChopping), umgerechnet ins Grundtempo der Animation (kChopInterval) –
    // so trifft die Axt im Bild genau dann, wenn onChopImpact feuert
    ownAnimation_.chop = swing_ < 0 ? -1.0f : swing_ * kChopInterval / swingDuration_;
    ownAnimation_.chopConnected = swingConnected_;
    shadowIndices_ = SIZE_MAX;

    const uint8_t color = ownColorIndex();
    // Im Bett: liegend auf der Matratze (Füße und Richtung aus dem Zustand – die Kamera liegt dann am Kopfende)
    const bool lying = player_.state().lying;
    const PlayerPose pose{
        .feet = lying ? player_.state().feet : firstPerson.position - Vec3{0, raceDef(player_.race()).eyeHeight, 0},
        .yaw = lying ? player_.state().yaw : firstPerson.yaw,
        .pitch = 0,
        .animation = ownAnimation_,
        .shirtColor = kPlayerColors[color],
        .look = color,
        .equipment = inventory_.view().equipment(),
        .race = player_.race(),
        .lying = lying,
    };
    // Fackel in der Hand: ihre Flamme leuchtet (andere sehen sie über RemotePlayers genauso)
    const bool torch = !ownDead() && givesLight(pose.equipment[kSlotTool]);
    Vec3 flame;
    if (character_.blend() < 0.3f && !sideView()) {
        // Ich-Perspektive: nur die Axt in der Hand, ohne Schatten (die eigene Figur sieht man ja auch nicht); liegend
        // nichts (die Hände liegen neben dem Körper)
        shadowIndices_ = dynamicObjects_.indices.size();
        if (!ownDead() && !lying) appendFirstPersonTool(dynamicObjects_, firstPerson, pose, torch ? &flame : nullptr);
    } else if (const uint8_t figure = figureOf(player_.state().figure, player_.race()); sideView() && figure == kFigureSprout) {
        appendSproutFigure(toonObjects_, pose.feet, pose.yaw, ownAnimation_); // Sprößling: läuft und springt mit
    } else {
        PlayerPose shown = pose;
        if (sideView()) shown.race = (Race)figure; // Seitenansicht: Aussehen der gewählten Figur
        appendPlayerModel(dynamicObjects_, shown, torch ? &flame : nullptr);
    }
    if (torch) torchFlames_.push_back({flame, torchSeed(ownId())});
}

// Testfackeln (--lights N): auf Pfählen in einem Raster mit 7 m Abstand um den Startpunkt, Flamme in 1,8 m Höhe.
// Nur zum Messen und Ansehen; die Pfähle selbst sind nicht da (die Flamme schwebt)
void Game::addTestTorches() {
    const int n = options_.testLights;
    if (n <= 0 || !world_) return;
    const int side = (int)std::ceil(std::sqrt((float)n));
    const float spacing = 7.0f; // m
    const float x0 = options_.spawnX - spacing * (float)(side - 1) * 0.5f;
    const float z0 = options_.spawnZ - spacing * (float)(side - 1) * 0.5f;
    for (int i = 0; i < n; ++i) {
        const float x = x0 + spacing * (float)(i % side), z = z0 + spacing * (float)(i / side);
        torchFlames_.push_back({{x, world_->terrain().heightAt(x, z) + 1.8f, z}, (float)((i * 37) % 101) / 101.0f});
    }
}

// ---------------------------------------------------------------------------
// HUD im Spiel
// ---------------------------------------------------------------------------
// Figurenwahl: Überschrift, unter jeder Figur Name und Stärke, die gewählte hervorgehoben; unten die Tasten
void Game::drawCharacterChoice(float s, const Camera& camera) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    o.textCentered(W * 0.5f, 24 * s, "Wähle deine Figur", UiColor::kAccent, 1.6f * s, true, FontStyle::Title);
    for (int i = 0; i < kSideFigures; ++i) {
        float sx, sy;
        if (!project(viewProj, choiceSpot(i) - Vec3{0, 0.25f, 0}, W, H, sx, sy)) continue;
        const bool chosen = i == choice_;
        const SideCharacter& who = sideCharacter((uint8_t)i);
        // Breite höchstens so, dass fünf Karten nebeneinander passen
        const float w = std::min(150 * s, W / 5.8f), h = 64 * s, x = std::round(sx - w * 0.5f), y = std::round(sy + 6 * s);
        o.rect(x, y, w, h, chosen ? 0x2A1E10F0 : 0x14100CC8);
        o.outline(x, y, w, h, std::max(1.0f, (chosen ? 2.0f : 1.0f) * s), chosen ? UiColor::kAccent : UiColor::kPanelBorder);
        o.textCentered(sx, y + 5 * s, std::format("{}  {}", i + 1, who.name), chosen ? UiColor::kAccent : UiColor::kText, s,
                       true, FontStyle::Bold);
        o.textCentered(sx, y + 5 * s + Overlay::lineHeight(s), who.strength, UiColor::kTextDim, 0.75f * s);
        // Kleine Balken: Tempo und Sprunghöhe im Vergleich (Mensch = Mitte)
        auto bar = [&](float row, const char* label, float factor) {
            const float by = y + h - (row + 1) * 10 * s - 1 * s, bx = x + 50 * s, bw = w - 58 * s;
            o.text(x + 8 * s, by - Overlay::lineHeight(0.65f * s) * 0.5f + 2 * s, label, UiColor::kTextDim, 0.65f * s);
            o.rect(bx, by, bw, 4 * s, 0x00000090);
            o.rect(bx, by, bw * std::clamp((factor - 0.75f) / 0.5f, 0.05f, 1.0f), 4 * s, chosen ? 0xE6B414FF : 0x8C7A62FF);
        };
        bar(1, "Tempo", who.speed);
        bar(0, "Sprung", who.height);
    }
    const std::string keys = "A/D oder Pfeile: wählen   ·   Leertaste: los   ·   C: später wechseln";
    const float kw = Overlay::textWidth(keys, 0.85f * s) + 24 * s, kh = Overlay::lineHeight(0.85f * s) + 10 * s;
    o.rect((W - kw) * 0.5f, H - 18 * s - kh, kw, kh, 0x14100CD8);
    o.textCentered(W * 0.5f, H - 18 * s - kh + 5 * s, keys, UiColor::kText, 0.85f * s);
}

// HUD der Seitenansicht: nur, was ein Jump-and-Run braucht – die Fähigkeit, die man gerade hat, und das Ziel
void Game::drawSideHud(float s) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth();
    if (player_.state().powers & kPowerDoubleJump) {
        const std::string text = "Doppelsprung";
        const float w = Overlay::textWidth(text, s, FontStyle::Bold) + 24 * s;
        o.rect((W - w) * 0.5f, 10 * s, w, 26 * s, 0x14100CE0);
        o.outline((W - w) * 0.5f, 10 * s, w, 26 * s, std::max(1.0f, s), 0x6FD8E8FF);
        o.textCentered(W * 0.5f, 10 * s + (26 * s - Overlay::lineHeight(s)) * 0.5f, text, 0x9FE8F4FF, s, true, FontStyle::Bold);
    }
    if (defense_.active() && defense_.state().phase == DefensePhase::Won)
        o.textCentered(W * 0.5f, 90 * s, "Ziel erreicht!", UiColor::kAccent, 2.2f * s, true, FontStyle::Title);
}

void Game::drawHud(const Camera& camera) {
    const float s = hudScale();
    const float H = (float)window_.clientHeight();
    Overlay& o = overlay_;
    if (inGameView()) {
        drawNameTags(camera); // im Pausemenü nicht über dem Panel
        drawDamageNumbers(camera);
    }

    // oben links: Leistung (FPS, 1 % Low = langsamste Frames, Frame-, CPU- und GPU-Zeit, GPU-Auslastung durch unsere
    // Frames), darunter Spielzeit samt Wetter (damit Bildschirmfotos zeigen, unter welchen Bedingungen etwas auftrat)
    // und Verbindung
    const double skyTime = remotes_.serverSeconds().value_or(time_);
    std::string perf = std::format("{} FPS · 1 % Low {} · {:.1f} ms · CPU {:.1f} ms", fps_.fps(), fps_.lowFps(),
                                   fps_.frameMs(), fps_.cpuMs());
    if (fps_.gpuMs() >= 0) perf += std::format(" · GPU {:.1f} ms ({} %)", fps_.gpuMs(), fps_.gpuLoad());
    std::ranges::replace(perf, '.', ','); // Dezimalkomma (die Zeile enthält sonst keine Punkte)
    std::string line1 = std::format("{} · Wolken {:.0f} % · Schleier {:.0f} % · Wind {:.0f} %",
                                    clockText(clock_), cloudCover(clock_, skyTime, worldSeed_) * 100.0f,
                                    cirrusAmount(clock_, skyTime, worldSeed_) * 100.0f,
                                    windStrength(clock_, skyTime, worldSeed_) * 100.0f);
    // mit dem Weltcode (Seed + Einstellungen, --welt), damit sich jedes Bild nachstellen lässt
    std::string line2 = (mode_ == Mode::Online
                             ? std::format("Online · {} Spieler · {} ms", humanCount(), net_.pingMs())
                             : std::string("Lokal")) +
                        (worldIsTest_ ? std::string(" · Testwelt")
                                      : " · Welt " + worldCode(worldSeed_, worldSettings_));
    // Debug-Zeilen darunter: angehaltene NPCs, mit F3 die Kamera als Testbefehl
    std::vector<std::string> debug;
    if (npcsPaused_) debug.push_back("Debug: NPC angehalten");
    if (showCamera_) debug.push_back(cameraCommand() + (worldIsTest_ ? "  (Testwelt)" : ""));
    const float lh = Overlay::lineHeight(s);
    float bw = std::max({Overlay::textWidth(perf, s), Overlay::textWidth(line1, s), Overlay::textWidth(line2, s)});
    for (const std::string& d : debug) bw = std::max(bw, Overlay::textWidth(d, s));
    o.rect(4 * s, 4 * s, bw + 12 * s, (float)(3 + debug.size()) * lh + 8 * s, 0x00000070);
    o.text(10 * s, 8 * s, perf, UiColor::kText, s);
    o.text(10 * s, 8 * s + lh, line1, UiColor::kText, s);
    o.text(10 * s, 8 * s + 2 * lh, line2, mode_ == Mode::Online ? UiColor::kOk : UiColor::kTextDim, s);
    for (size_t i = 0; i < debug.size(); ++i) o.text(10 * s, 8 * s + (float)(3 + i) * lh, debug[i], UiColor::kAccent, s);

    // Die Steuerung steht unter Optionen im Hauptmenü, das Spiel bleibt frei von Hinweisen
    if (inGameView() && !ownDead() && !sideView()) drawChopTarget(s);
    drawHurtFlash();

    // unten rechts: Rohstoffbeutel, links daneben (Verteidigung) die Aktionsleiste
    float noticesBottom = H - 70 * s;
    if (character_.blend() < 0.5f && !sideView()) { // Seitenansicht: weder Rohstoffe noch Bauen
        const float left = drawMaterials(s);
        if (defense_.active() && !ownDead()) drawActionBar(s, left);
    }
    if (character_.blend() < 0.5f && !(sideView() && choosing_)) noticesBottom = drawVitalsAndHotbar(s);
    if (sideView() && choosing_) drawCharacterChoice(uiScale(), camera); // wie ein Menü: Maßstab der Menüs
    else if (sideView()) drawSideHud(s);
    else if (defense_.active() && character_.blend() < 0.5f) drawDefenseHud(s, camera);
    if (character_.blend() < 0.5f && !ownDead() && !sideView()) drawMinimap(s);
    if (ownDead()) drawDeathScreen(uiScale()); // großer Hinweis, wie ein Menü

    drawNotices(noticesBottom);
    touch_.draw(o); // Handy: Stick und Knöpfe (nur im Spiel, wenn schon ein Finger den Schirm berührt hat)
    if (character_.blend() < 0.5f) // über den Meldungen
        drawChat(s, noticesBottom - (Overlay::lineHeight(s) + 6 * s) * (float)notices_.size() - 8 * s);
    if (buildMode_ && inGameView()) drawBuildHud(s);
    if (mode_ == Mode::Online && window_.input().isKeyDown(VK_TAB) && !buildMode_) drawPlayerList();
}

// Fadenkreuz; zielt es auf einen Gegner in Reichweite: rot mit Namen, auf einen Baum (mit der Holzfälleraxt):
// Art und wie viele Hiebe noch fehlen. Nach einem eigenen Treffer blitzt kurz ein Trefferzeichen auf.
void Game::drawChopTarget(float s) {
    Overlay& o = overlay_;
    const float cx = (float)window_.clientWidth() * 0.5f, cy = (float)window_.clientHeight() * 0.5f;
    const float lh = Overlay::lineHeight(s);
    const int enemy = findEnemy();
    const bool axe = canChop(inventory_.view().slots[kSlotTool]);
    const int target = enemy < 0 && axe ? forest_.findTarget(*world_, player_.state().feet, player_.camera().yaw) : -1;
    const uint32_t color = enemy >= 0 ? 0xFF6A58F0 : target >= 0 ? 0xFFFFFFE0 : 0xFFFFFF70;
    o.rect(cx - 1 * s, cy - 5 * s, 2 * s, 10 * s, color);
    o.rect(cx - 5 * s, cy - 1 * s, 10 * s, 2 * s, color);
    if (time_ - hitAt_ < 0.25f) { // vier kleine Ecken um das Kreuz
        const float d = 9 * s, k = 4 * s, t = 2 * s;
        for (float sx : {-1.0f, 1.0f})
            for (float sy : {-1.0f, 1.0f}) {
                o.rect(cx + sx * d - (sx < 0 ? 0 : k), cy + sy * d - t * 0.5f, k, t, 0xFFFFFFF0);
                o.rect(cx + sx * d - t * 0.5f, cy + sy * d - (sy < 0 ? 0 : k), t, k, 0xFFFFFFF0);
            }
    }

    // Holzscheit vor einem (aufheben) bzw. liegender Stamm (zerhacken)
    if (enemy < 0) {
        int index = 0;
        const int billet = forest_.findBillet(*world_, player_.state().feet, player_.camera().yaw, index);
        if (billet >= 0 && now_ - forest_.billetsSince(billet) >= kBilletFlight) {
            o.textCentered(cx, cy + 22 * s, "Holzscheit", UiColor::kText, s, true, FontStyle::Bold);
            o.textCentered(cx, cy + 22 * s + lh + 2 * s, std::format("E: aufheben (+{} Holz)", kWoodPerBillet),
                           UiColor::kTextDim, s);
            return;
        }
        if (target < 0 && forest_.findLog(*world_, player_.state().feet, player_.camera().yaw, now_) >= 0) {
            o.textCentered(cx, cy + 22 * s, "Liegender Stamm", UiColor::kText, s, true, FontStyle::Bold);
            o.textCentered(cx, cy + 22 * s + lh + 2 * s,
                           axe ? std::format("Linksklick: zu Holzscheiten zerhacken ({} Hiebe)", kLogChops)
                               : std::string("Axt nötig"),
                           axe ? UiColor::kTextDim : UiColor::kError, s);
            return;
        }
    }
    // Verteidigung: Sammelstelle vor einem (Hand bzw. Spitzhacke)
    if (enemy < 0 && !resources_.empty()) {
        const Vec3 feet = player_.state().feet;
        const float yaw = player_.camera().yaw;
        const bool pick = minePower(inventory_.view().slots[kSlotTool]) > 0;
        const int hand = findResource(resources_, resourceField_, feet, yaw, true, now_);
        const int rock = findResource(resources_, resourceField_, feet, yaw, false, now_);
        if (hand >= 0 || rock >= 0) {
            const bool mining = rock >= 0 && (pick || hand < 0);
            const ResourceNode& n = resources_[(size_t)(mining ? rock : hand)];
            const std::string hint =
                !mining ? std::string("E: aufheben")
                : pick  ? std::format("Linksklick: abbauen ({} von {})", resourceField_.hits(rock), resourceHits(n.kind))
                        : std::string("Spitzhacke nötig");
            o.textCentered(cx, cy + 22 * s, resourceName(n.kind), UiColor::kText, s, true, FontStyle::Bold);
            o.textCentered(cx, cy + 22 * s + lh + 2 * s, hint, mining && !pick ? UiColor::kError : UiColor::kTextDim, s);
            return;
        }
    }
    if (enemy >= 0) {
        for (const RemotePlayers::Shown& p : remotes_.shown()) {
            if (p.id != enemy) continue;
            o.textCentered(cx, cy + 22 * s, p.name, 0xFFB4A8FF, s, true, FontStyle::Bold);
            o.textCentered(cx, cy + 22 * s + lh + 2 * s,
                           std::format("{} · Linksklick: angreifen", factionDef(p.faction).name), UiColor::kTextDim, s);
        }
        return;
    }
    if (target < 0) return;

    // In Hiebpunkten rechnen (Orcs hauen kräftiger), dem Spieler aber seine eigenen Hiebe zeigen
    const Tree& t = world_->trees()[(size_t)target];
    const Race race = player_.race();
    const int toughness = treeToughness(t);
    const int pending = mode_ == Mode::Online ? inventory_.pendingChops(target) * raceDef(race).chopPower : 0;
    const int damage = std::min(toughness, forest_.damage(target) + pending);
    const int left = hitsLeft(t, damage, race);
    const float y = cy + 22 * s, w = 110 * s, h = 6 * s;
    o.textCentered(cx, y, treeSpeciesName(t), UiColor::kText, s);
    o.rect(cx - w * 0.5f - 1 * s, y + lh + 4 * s - 1 * s, w + 2 * s, h + 2 * s, 0x000000A0);
    o.rect(cx - w * 0.5f, y + lh + 4 * s, w * (float)damage / (float)toughness, h, 0xD9B47EFF);
    const std::string hint = damage == 0 ? std::format("Linksklick: fällen ({} Hiebe)", left)
                             : left == 1 ? std::string("noch 1 Hieb")
                                         : std::format("noch {} Hiebe", left);
    o.textCentered(cx, y + lh + h + 8 * s, hint, UiColor::kTextDim, s);
}

float Game::drawVitalsAndHotbar(float s) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Inventory& inv = inventory_.view();
    const float px = std::max(1.0f, std::round(3 * s)); // Pixel der Gegenstandssymbole, ganz: scharf
    const float slot = kItemIconPixels * px + 10 * s;  // Kantenlänge eines Platzes
    const float gap = 4 * s, handGap = 14 * s;
    const float totalW = slot + handGap + kHotbarSlots * slot + (kHotbarSlots - 1) * gap;
    const float x0 = std::round((W - totalW) * 0.5f), y = std::round(H - slot - 14 * s);
    const float t = std::max(1.0f, s);
    if (sideView()) { // Seitenansicht: nur das Leben, unten in der Mitte (keine Gegenstände, keine Ausdauer)
        const float healthH = 16 * s, healthY = H - 14 * s - healthH;
        const int maximum = std::max(1, ownMaxHealth());
        const float health = std::clamp((float)ownHealth_ / (float)maximum, 0.0f, 1.0f);
        o.rect(x0 - t, healthY - t, totalW + 2 * t, healthH + 2 * t, 0x000000A8);
        o.rect(x0, healthY, totalW * health, healthH, health < 0.3f ? 0xD0382EFF : 0xA8302AFF);
        o.rect(x0, healthY, totalW * health, std::max(1.0f, 2 * s), 0xE0605080);
        o.textCentered(x0 + totalW * 0.5f, healthY + (healthH - Overlay::lineHeight(0.85f * s)) * 0.5f,
                       std::format("{} / {}", std::max(0, ownHealth_), maximum), UiColor::kText, 0.85f * s, true,
                       FontStyle::Bold);
        return healthY - 10 * s;
    }

    auto drawSlot = [&](float x, int invSlot, uint32_t border) {
        o.rect(x, y, slot, slot, 0x14100CD0);
        o.outline(x, y, slot, slot, t, border);
        const ItemDef* item = findItem(inv.slots[(size_t)invSlot]);
        if (!item) return;
        drawItemIcon(o, *item, x + 5 * s, y + 5 * s, px);
        if (const int count = inv.count(invSlot); count > 1) {
            const std::string text = std::format("{}", count);
            o.text(x + slot - 4 * s - Overlay::textWidth(text, 0.8f * s), y + slot - Overlay::lineHeight(0.8f * s) - 2 * s,
                   text, UiColor::kText, 0.8f * s);
        }
    };
    // Links das Werkzeug in der Hand (golden umrandet), daneben die Plätze 1..6 der obersten Taschenreihe
    drawSlot(x0, kSlotTool, UiColor::kAccent);
    for (int i = 0; i < kHotbarSlots; ++i) {
        const float x = x0 + slot + handGap + (float)i * (slot + gap);
        drawSlot(x, kFirstBagSlot + i, UiColor::kPanelBorder);
        o.text(x + 4 * s, y + 2 * s, std::format("{}", i + 1), UiColor::kTextDim, 0.8f * s);
    }

    // Darüber Leben (rot, mit Zahlen) und Ausdauer (golden) über die ganze Breite
    const float healthH = 16 * s, staminaH = 6 * s;
    const float staminaY = y - 8 * s - staminaH, healthY = staminaY - 3 * s - healthH;
    const int maximum = std::max(1, ownMaxHealth());
    const float health = std::clamp((float)ownHealth_ / (float)maximum, 0.0f, 1.0f);
    const float stamina = (float)player_.state().stamina / (float)kMaxStamina;
    o.rect(x0 - t, healthY - t, totalW + 2 * t, healthH + staminaH + 3 * s + 2 * t, 0x000000A8);
    o.rect(x0, healthY, totalW * health, healthH, health < 0.3f ? 0xD0382EFF : 0xA8302AFF);
    o.rect(x0, healthY, totalW * health, std::max(1.0f, 2 * s), 0xE0605080); // Glanzkante oben
    o.rect(x0, staminaY, totalW * stamina, staminaH, stamina < 0.15f ? 0x9A7A3AFF : 0xD9A441FF);
    o.textCentered(x0 + totalW * 0.5f, healthY + (healthH - Overlay::lineHeight(0.85f * s)) * 0.5f,
                   std::format("{} / {}", std::max(0, ownHealth_), maximum), UiColor::kText, 0.85f * s, true,
                   FontStyle::Bold);
    return healthY - 10 * s;
}

void Game::drawDeathScreen(float s) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    o.rect(0, 0, W, H, 0x24060490);
    const bool defense = worldSettings_.defense();
    const float left = std::max(0.0f, (defense ? kDefenseRespawnSeconds : kRespawnSeconds) - (time_ - deadSince_));
    float y = H * 0.36f;
    o.textCentered(W * 0.5f, y, "Du bist gefallen", 0xF0D8D0FF, 3 * s, true, FontStyle::Title);
    y += Overlay::lineHeight(3 * s) + 10 * s;
    if (!killedBy_.empty()) {
        o.textCentered(W * 0.5f, y, std::format("Besiegt von {}", killedBy_), UiColor::kText, s);
        y += Overlay::lineHeight(s) + 6 * s;
    }
    o.textCentered(W * 0.5f, y,
                   left > 0.05f ? (defense ? std::format("Wiederbelebung {} in {} s",
                                                         defense_.bedOf(ownId()) ? "an deinem Bett" : "am Nexus",
                                                         (int)std::ceil(left))
                                           : std::format("Wiederbelebung im Lager von {} in {} s",
                                                         factionDef(ownFaction()).name, (int)std::ceil(left)))
                                : std::string("Wiederbelebung ..."),
                   UiColor::kTextDim, s);
}

// Roter Rand nach einem Treffer, blasser Dauerrand bei wenig Leben
void Game::drawHurtFlash() {
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float flash = std::clamp(1.0f - (time_ - hurtAt_) / 0.5f, 0.0f, 1.0f);
    const float low = ownDead() ? 0.0f
                                : std::clamp(1.0f - (float)ownHealth_ / (0.3f * (float)std::max(1, ownMaxHealth())),
                                             0.0f, 1.0f) * (0.35f + 0.15f * std::sin(time_ * 4.0f));
    const float a = std::max(flash, low);
    if (a <= 0.01f) return;
    const uint32_t edge = 0x9A100000u | (uint32_t)(a * 150.0f);
    const float w = W * 0.16f;
    overlay_.gradientH(0, 0, w, H, edge, edge & 0xFFFFFF00u, 16);
    overlay_.gradientH(W - w, 0, w, H, edge & 0xFFFFFF00u, edge, 16);
}

// Schadenszahlen über Getroffenen: springen kurz groß auf, steigen und verblassen (nur eigene Treffer)
void Game::drawDamageNumbers(const Camera& camera) {
    const float s = hudScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    for (const CombatEffects::Number& n : combatFx_.numbers()) {
        const float t = n.age / CombatEffects::kNumberSeconds;
        float sx, sy;
        if (!project(viewProj, n.pos + Vec3{0, 0.8f * t, 0}, W, H, sx, sy)) continue;
        // Die ersten 0,12 s größer – in zwei festen Stufen, nicht stufenlos: jede neue Schriftgröße wird einmal
        // gerastert und hochgeladen (siehe Font.h), stufenloses Skalieren würde den Schrift-Atlas füllen
        const float pop = n.age < 0.12f ? 1.5f : 1.0f;
        const float scale = (n.killing ? 2.0f : 1.5f) * s * pop;
        const float alpha = 1.0f - smoothstep(0.6f, 1.0f, t);
        const uint32_t color = n.killing ? UiColor::kAccent : 0xFFF2E6FFu;
        overlay_.textCentered(sx, sy - Overlay::lineHeight(scale) * 0.5f, std::format("{}", n.amount),
                              withAlpha(color, alpha), scale, true, FontStyle::Bold);
    }
}

// Verteidigung: oben in der Mitte Runde, Phase, Zeit und Gegner bzw. Abstimmung, darunter das Leben des Nexus;
// Lebensbalken über den Waldwesen in der Nähe; Sieg und Niederlage groß in der Mitte
void Game::drawDefenseHud(float s, const Camera& camera) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const DefenseState& d = defense_.state();
    const float lh = Overlay::lineHeight(s);

    // Bett: unter dem Fadenkreuz, was geht (hineinlegen) bzw. was gerade passiert (erholen)
    if (inGameView() && !ownDead()) {
        if (player_.state().lying)
            o.textCentered(W * 0.5f, H * 0.5f + 36 * s, "Im Bett: du erholst dich schneller · Bewegen: aufstehen",
                           UiColor::kAccent, s, true);
        else if (nearOwnBed())
            o.textCentered(W * 0.5f, H * 0.5f + 36 * s, "E: ins Bett legen (erholen)", UiColor::kAccent, s, true);
    }

    // Lebensbalken über den Waldwesen (nur im Spielbild, nicht über Menüs)
    if (inGameView()) {
        const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
        for (const DefenseView::Shown& m : defense_.shown()) {
            if (!m.alive()) continue;
            const Vec3 top = m.feet + Vec3{0, monsterDefOf(m.kind).height + 0.25f, 0};
            const float dist = length(top - camera.position);
            if (dist > 30.0f) continue;
            float sx, sy;
            if (!project(viewProj, top, W, H, sx, sy)) continue;
            const float alpha = std::clamp((30.0f - dist) / 8.0f, 0.0f, 1.0f);
            const float bw = 54 * s, bh = std::max(2.0f, 4 * s);
            const float frac = std::clamp((float)m.health / (float)std::max(1, m.maxHealth), 0.0f, 1.0f);
            o.rect(sx - bw * 0.5f - 1, sy - 1, bw + 2, bh + 2, withAlpha(0x000000B0, alpha));
            o.rect(sx - bw * 0.5f, sy, bw * frac, bh, withAlpha(0xC8402EFF, alpha));
        }
    }

    // Beschädigte Bauteile in der Nähe: Haltbarkeit als Balken
    if (inGameView()) {
        const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
        for (const Piece& p : pieces_) {
            const int max = pieceDef(p.kind).maxHealth;
            if (max == 0 || p.health >= max) continue;
            const Vec3 top = pieceCenter(p, world_->terrain()) + Vec3{0, 2.9f, 0};
            const float dist = length(top - camera.position);
            float sx, sy;
            if (dist > 25.0f || !project(viewProj, top, W, H, sx, sy)) continue;
            const float bw = 60 * s, bh = std::max(2.0f, 4 * s), frac = (float)p.health / (float)max;
            o.rect(sx - bw * 0.5f - 1, sy - 1, bw + 2, bh + 2, 0x000000B0);
            o.rect(sx - bw * 0.5f, sy, bw * frac, bh, 0xD9B47EFF);
        }
    }

    // Kopfzeile
    auto clockText = [](float seconds) {
        const int t = (int)std::ceil(std::max(0.0f, seconds));
        return std::format("{}:{:02}", t / 60, t % 60);
    };
    std::string title, info;
    uint32_t infoColor = UiColor::kText;
    switch (d.phase) {
    case DefensePhase::Setup:
    case DefensePhase::Prepare:
        title = std::format("Runde {} von {} · Vorbereitung", d.round, d.rounds);
        info = (d.secondsLeft >= 0 ? clockText(defense_.secondsLeft()) + " · " : std::string()) +
               std::format("Bereit {} von {} · V: {}", d.ready, std::max<int>(d.voters, 1),
                           ready_ ? "doch nicht" : "bereit");
        infoColor = ready_ ? UiColor::kOk : UiColor::kText;
        break;
    case DefensePhase::Attack:
        title = std::format("Runde {} von {} · Angriff", d.round, d.rounds);
        info = std::format("{} · {} {}", clockText(defense_.secondsLeft()), d.enemiesLeft,
                           d.enemiesLeft == 1 ? "Gegner" : "Gegner übrig");
        infoColor = UiColor::kAccent;
        break;
    case DefensePhase::Won:
        title = "Gewonnen";
        info = std::format("Alle {} Runden überstanden", d.rounds);
        infoColor = UiColor::kOk;
        break;
    case DefensePhase::Lost:
        title = "Verloren";
        info = std::format("Der Nexus fiel in Runde {}", d.round);
        infoColor = UiColor::kError;
        break;
    }
    const float ts = s * 1.25f;
    const float pw = std::max({Overlay::textWidth(title, ts, FontStyle::Bold), Overlay::textWidth(info, s), 240 * s}) + 24 * s;
    const float px = (W - pw) * 0.5f, py = 8 * s;
    const float barH = std::max(4.0f, 8 * s);
    const float ph = Overlay::lineHeight(ts) + lh + barH + lh + 22 * s;
    o.rect(px, py, pw, ph, 0x00000080);
    float cy = py + 6 * s;
    o.textCentered(W * 0.5f, cy, title, UiColor::kText, ts, true, FontStyle::Bold);
    cy += Overlay::lineHeight(ts) + 2 * s;
    o.textCentered(W * 0.5f, cy, info, infoColor, s);
    cy += lh + 6 * s;
    // Nexus: Balken in der Farbe des Kristalls (schwer beschädigt: rot)
    const float frac = std::clamp((float)d.nexusHealth / (float)kNexusHealth, 0.0f, 1.0f);
    const float bx = px + 12 * s, bw = pw - 24 * s;
    o.rect(bx, cy, bw, barH, 0x000000B0);
    o.rect(bx, cy, bw * frac, barH, frac > 0.35f ? 0x6FD3FFFFu : 0xFF7A4AFFu);
    cy += barH + 3 * s;
    o.textCentered(W * 0.5f, cy, std::format("Nexus {} / {}", d.nexusHealth, kNexusHealth), UiColor::kTextDim, s);
    // Was vor der Runde noch fehlt bzw. möglich ist (unter dem Kasten)
    if (d.phase == DefensePhase::Setup || d.phase == DefensePhase::Prepare) {
        std::string hint;
        if (!defense_.bedOf(ownId())) hint = "B: Bett aufstellen (nötig, um bereit zu sein)";
        if (d.nexusMovable) hint += (hint.empty() ? "" : " · ") + std::string("N: Nexus einmal versetzen");
        if (!hint.empty())
            o.textCentered(W * 0.5f, py + ph + 4 * s, hint, UiColor::kAccent, s, true);
        // Erste Schritte, solange noch kein Werkzeug da ist: womit man anfängt und wo man herstellt
        const Inventory& inv = inventory_.view();
        if (countItem(inv, kItemStoneAxe) + countItem(inv, kItemStonePickaxe) + countItem(inv, kItemIronPickaxe) == 0)
            o.textCentered(W * 0.5f, py + ph + 4 * s + (hint.empty() ? 0 : lh + 2 * s),
                           "E: Äste und Steine aufheben · C: Herstellen (Steinaxt, Spitzhacke) · G: Bauen",
                           UiColor::kText, s, true);
    }

    // Ende der Partie: groß in der Mitte
    if (d.phase == DefensePhase::Won || d.phase == DefensePhase::Lost) {
        const float big = uiScale() * 3.0f;
        o.textCentered(W * 0.5f, H * 0.3f, d.phase == DefensePhase::Won ? "Sieg!" : "Der Nexus ist gefallen",
                       d.phase == DefensePhase::Won ? 0xF2E2A8FFu : 0xF0B0A0FFu, big, true, FontStyle::Title);
    }
}

// Minimap oben rechts: rund, Norden oben (Einstellung "Minimap dreht sich mit": Blickrichtung oben), die eigene Figur
// als Pfeil in der Mitte. Andere Spieler in ihrer
// Farbe (Gegner rot als Raute), im Verteidigungsmodus dazu Waldwesen, Nexus, eigenes Bett, Dorf und die Grenze des
// Spielergebiets. Nexus, Dorf und Waldwesen außer Reichweite bleiben am Rand stehen (Richtung). Alles aus Rechtecken
// des Overlays, gut 300 je Frame – keine eigene Textur nötig.
void Game::drawMinimap(float s) {
    constexpr float kRange = 140.0f; // m vom Mittelpunkt bis zum Rand
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth();
    const float R = std::round(110 * s);                 // Radius in Pixeln
    const float cx = std::round(W - R - 14 * s), cy = std::round(R + 20 * s); // Mitte (oben Platz für das "N")
    const float k = R / kRange;                          // Pixel je m
    const PlayerState& self = player_.state();
    const float yaw = minimapTurns_ ? self.yaw : 0.0f; // Gierwinkel 0 = Blick nach -z = Norden
    // Oben und rechts der Karte auf dem Boden (wie forwardFromYawPitch / fpsView)
    const float fx = std::sin(yaw), fz = -std::cos(yaw), rx = std::cos(yaw), rz = std::sin(yaw);
    // Welt -> Bildschirm; liefert die Entfernung zur Mitte in Pixeln
    auto toMap = [&](float x, float z, float& sx, float& sy) {
        const float dx = x - self.feet.x, dz = z - self.feet.z;
        const float right = dx * rx + dz * rz, ahead = dx * fx + dz * fz;
        sx = cx + right * k;
        sy = cy - ahead * k;
        return std::hypot(right, ahead) * k;
    };
    // Auf den Rand ziehen, wenn außerhalb (inset Pixel innen)
    auto clampToRim = [&](float& sx, float& sy, float inset) {
        const float dx = sx - cx, dy = sy - cy, d = std::hypot(dx, dy), max = R - inset;
        if (d <= max) return false;
        sx = cx + dx * max / d;
        sy = cy + dy * max / d;
        return true;
    };
    // Quadrat mit dunkler Kante, Mitte (x, y), Kantenlänge size
    auto dot = [&](float x, float y, float size, uint32_t rgba, uint32_t edge = 0x000000D0) {
        const float e = std::max(1.0f, std::round(s)), h = size * 0.5f;
        o.rect(std::round(x - h) - e, std::round(y - h) - e, std::round(size) + 2 * e, std::round(size) + 2 * e, edge);
        o.rect(std::round(x - h), std::round(y - h), std::round(size), std::round(size), rgba);
    };
    // Raute aus waagerechten Streifen (Gegner, Nexus)
    auto diamond = [&](float x, float y, float size, uint32_t rgba) {
        const float h = std::round(size * 0.5f) + 1;
        for (float row = -h; row <= h; row += 1) {
            const float half = h - std::abs(row);
            o.rect(std::round(x - half) - 1, std::round(y + row), 2 * half + 2, 1, 0x000000D0);
        }
        for (float row = -h + 1; row <= h - 1; row += 1) {
            const float half = h - 1 - std::abs(row);
            o.rect(std::round(x - half), std::round(y + row), 2 * half, 1, rgba);
        }
    };

    // Grund: Kreis aus Pixelzeilen mit geglättetem Rand – das Randpixel jeder Zeile bekommt die Deckkraft nach dem
    // Anteil, den der Kreis von ihm bedeckt (oben und unten ebenso je Zeile). Gut 3 Rechtecke je Zeile
    constexpr float kGroundAlpha = 200.0f;
    auto ground = [](float coverage) { return 0x14100C00u | (uint32_t)std::clamp(coverage * kGroundAlpha, 0.0f, 255.0f); };
    for (float py = std::floor(cy - R); py < cy + R; py += 1.0f) {
        const float dy = py + 0.5f - cy;
        const float rowCover = std::clamp(R - std::abs(dy) + 0.5f, 0.0f, 1.0f); // oberste/unterste Zeile: teilweise
        const float half = std::sqrt(std::max(0.0f, R * R - dy * dy));
        const float left = cx - half, right = cx + half;
        const float inL = std::ceil(left), inR = std::floor(right);
        if (inR > inL) o.rect(inL, py, inR - inL, 1, ground(rowCover));
        o.rect(inL - 1, py, 1, 1, ground(rowCover * (inL - left)));
        o.rect(inR, py, 1, 1, ground(rowCover * (right - inR)));
    }
    const float line = std::max(1.0f, std::round(1.5f * s));
    // Norden am Rand (dreht sich mit der Blickrichtung)
    {
        float sx, sy;
        toMap(self.feet.x, self.feet.z - 1000.0f, sx, sy);
        clampToRim(sx, sy, 0);
        const float lh = Overlay::lineHeight(s);
        dot(sx, sy, 13 * s, 0x14100CF0, UiColor::kPanelBorder);
        o.textCentered(sx, sy - lh * 0.5f, "N", UiColor::kAccent, s, false, FontStyle::Bold);
    }

    const bool defense = defense_.active();
    if (defense) {
        const DefenseState& d = defense_.state();
        // Grenze des Spielergebiets (Kreis um die Weltmitte): Punkte, soweit auf der Karte
        const float area = areaRadius(worldSettings_);
        const int steps = std::clamp((int)(area * 2.0f * kPi / 4.0f), 64, 1024); // alle ~4 m
        for (int i = 0; i < steps; ++i) {
            const float a = (float)i / (float)steps * 2.0f * kPi;
            float sx, sy;
            if (toMap(std::cos(a) * area, std::sin(a) * area, sx, sy) < R - 2 * s)
                o.rect(std::round(sx - line * 0.5f), std::round(sy - line * 0.5f), line, line, 0xE0705E90);
        }
        // Dorf (im Angriff), Bett, Nexus
        float sx, sy;
        if (d.phase == DefensePhase::Attack) {
            toMap(d.villageX, d.villageZ, sx, sy);
            clampToRim(sx, sy, 6 * s);
            dot(sx, sy, 9 * s, 0x7A5A3AFF, 0xE0705EFF);
        }
        if (const BedView* bed = defense_.bedOf(ownId())) {
            toMap(bed->x, bed->z, sx, sy);
            if (!clampToRim(sx, sy, 4 * s)) dot(sx, sy, 6 * s, UiColor::kAccent);
        }
        toMap(d.nexusX, d.nexusZ, sx, sy);
        clampToRim(sx, sy, 7 * s);
        diamond(sx, sy, 12 * s, d.nexusHealth > kNexusHealth * 35 / 100 ? 0x6FD3FFFFu : 0xFF7A4AFFu);
        // Waldwesen (am Rand: kleiner)
        for (const DefenseView::Shown& m : defense_.shown()) {
            if (!m.alive()) continue;
            toMap(m.feet.x, m.feet.z, sx, sy);
            const bool atRim = clampToRim(sx, sy, 3 * s);
            dot(sx, sy, (atRim ? 3.5f : 5.0f) * s, atRim ? 0xC8402EB0 : 0xD84A34FF);
        }
    }

    // Andere Spieler (und NPC) in Reichweite: Verbündete in ihrer Farbe, Gegner als rote Raute
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0) continue;
        float sx, sy;
        if (toMap(p.feet.x, p.feet.z, sx, sy) > R - 3 * s) continue;
        if (canDamage(ownFaction(), p.faction)) diamond(sx, sy, 8 * s, 0xE0503CFF);
        else dot(sx, sy, 6 * s, rgbToRgba(p.color, 255), 0xF2EBDDFF);
    }

    // Eigene Figur: Pfeil in Blickrichtung. Das Dreieck wird in Pixelblöcken abgetastet (gedreht lässt es sich nicht
    // aus waagerechten Streifen bauen): erst die dunkle Kante (etwas größer), dann die Füllung
    const float view = self.yaw - yaw;                        // Winkel auf der Karte, 0 = nach oben
    const float ux = std::sin(view), uy = -std::cos(view);    // Spitze
    const float vx = -uy, vy = ux;                            // quer
    const float tip = 8 * s, px = std::max(1.0f, std::round(s));
    auto arrow = [&](float grow, uint32_t rgba) {
        const float len = tip + grow, extent = std::ceil(len + px);
        auto inside = [&](float x, float y) {
            const float a = x * ux + y * uy, b = std::abs(x * vx + y * vy); // längs (Spitze +), quer
            // Spitze bei a = len, Hinterkante bei a = -0.7 len, dort halbe Breite 0.75 len; hinten eingekerbt
            return a <= len && a >= -0.7f * len && b <= (len - a) * 0.44f && a >= -0.7f * len + b * 0.6f;
        };
        // Je Bildpixel 4 x 4 Proben: Randpixel bekommen die Deckkraft nach Anteil (geglättet)
        const float alpha = (float)(rgba & 0xFF);
        for (float y = -extent; y < extent; y += 1.0f)
            for (float x = -extent; x < extent; x += 1.0f) {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) hits += inside(x + 0.125f + 0.25f * sx, y + 0.125f + 0.25f * sy);
                if (hits == 0) continue;
                const uint32_t a = (uint32_t)std::lround(alpha * (float)hits / 16.0f);
                o.rect(cx + x, cy + y, 1, 1, (rgba & 0xFFFFFF00u) | a);
            }
    };
    arrow(1.5f * px, 0x000000D0);
    arrow(0.0f, UiColor::kText);
}

// Rohstoffbeutel unten rechts: je Rohstoff Symbol und Menge (ohne Obergrenze, nicht in der Tasche). Im freien Spiel
// nur, was man hat; in der Verteidigung immer alle vier. Liefert die linke Kante des Kastens (W ohne Kasten)
float Game::drawMaterials(float s) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Inventory& inv = inventory_.view();
    std::vector<int> shown;
    for (int m = 0; m < kMaterialCount; ++m)
        if (defense_.active() || inv.materials[(size_t)m] > 0) shown.push_back(m);
    if (shown.empty()) return W;
    const float px = std::max(1.0f, std::round(2 * s)), icon = kItemIconPixels * px; // ganze Pixel: scharf
    const float lh = Overlay::lineHeight(s), rowH = icon + 4 * s;
    float textW = Overlay::textWidth("0000", s, FontStyle::Bold);
    for (int m : shown)
        textW = std::max(textW, Overlay::textWidth(std::format("{}", inv.materials[(size_t)m]), s, FontStyle::Bold));
    const float w = std::round(icon + 10 * s + textW + 14 * s), h = std::round((float)shown.size() * rowH + 10 * s);
    const float x = std::round(W - w - 10 * s), y = std::round(H - h - 14 * s);
    o.rect(x, y, w, h, 0x14100CB8);
    o.outline(x, y, w, h, std::max(1.0f, std::round(s)), UiColor::kPanelBorder);
    float cy = y + 5 * s;
    for (int m : shown) {
        const uint32_t amount = inv.materials[(size_t)m];
        drawItemIcon(o, *findItem(kMaterials[m]), std::round(x + 6 * s), std::round(cy + 2 * s), px, amount ? 1.0f : 0.4f);
        o.text(x + icon + 14 * s, cy + (rowH - lh) * 0.5f, std::format("{}", amount),
               amount ? UiColor::kText : UiColor::kTextDim, s, true, FontStyle::Bold);
        cy += rowH;
    }
    return x;
}

// Aktionsleiste der Verteidigung, rechts unten links neben dem Rohstoffbeutel (rightEdge): Symbol, Taste, Name. Was
// gerade gefragt ist, leuchtet (Bett fehlt, Herstellen möglich, Baumodus an, bereit); was nicht geht, ist blass
void Game::drawActionBar(float s, float rightEdge) {
    Overlay& o = overlay_;
    const float H = (float)window_.clientHeight();
    const DefenseState& d = defense_.state();
    const bool over = d.phase == DefensePhase::Won || d.phase == DefensePhase::Lost;
    const bool voting = d.phase == DefensePhase::Setup || d.phase == DefensePhase::Prepare;
    const bool hasBed = defense_.bedOf(ownId()) != nullptr;
    bool craftable = false;
    for (const Recipe& r : recipes()) craftable |= !r.workbench && canCraft(inventory_.view(), r);

    enum class Look { Normal, Hint, On, Off };
    struct Button {
        ActionIcon  icon;
        const char* key;
        const char* label;
        Look        look;
        uint32_t    color, accent;
    };
    std::vector<Button> buttons = {
        {ActionIcon::Gather, "E", "Sammeln", over ? Look::Off : Look::Normal, 0xC9A27A, 0x8A6440},
        {ActionIcon::Craft, "C", "Herstellen", over ? Look::Off : craftable ? Look::Hint : Look::Normal, 0x6E7680, 0x9A6A3A},
        {ActionIcon::Build, "G", "Bauen", over ? Look::Off : buildMode_ ? Look::On : Look::Normal, 0x8C877E, 0x8A6440},
        {ActionIcon::Bed, "B", hasBed ? "Bett versetzen" : "Bett", over ? Look::Off : hasBed ? Look::Normal : Look::Hint,
         0x7A5636, 0xC0392B},
    };
    if (d.nexusMovable)
        buttons.push_back({ActionIcon::Nexus, "N", "Nexus versetzen", Look::Normal, 0x5A5650, 0x6FD3FF});
    if (voting)
        buttons.push_back({ActionIcon::Ready, "V", ready_ ? "Bereit" : "Bereit?",
                           ready_ ? Look::On : hasBed ? Look::Hint : Look::Off, 0x5A3E26, 0xE8BE6A});

    const float px = std::max(1.0f, std::round(2 * s)), icon = kItemIconPixels * px;
    const float box = std::round(icon + 14 * s), gap = std::round(6 * s), small = 0.8f * s;
    const float labelH = Overlay::lineHeight(small);
    // Breite je Knopf: Kasten oder Beschriftung, was breiter ist
    std::vector<float> widths;
    float total = 0;
    for (const Button& b : buttons) {
        widths.push_back(std::round(std::max(box, Overlay::textWidth(b.label, small) + 4 * s)));
        total += widths.back() + gap;
    }
    float x = std::round(rightEdge - 10 * s - total + gap);
    const float y = std::round(H - 14 * s - labelH - 2 * s - box);
    const float pulse = 0.5f + 0.5f * std::sin(time_ * 4.0f);
    for (size_t i = 0; i < buttons.size(); ++i) {
        const Button& b = buttons[i];
        const float bx = std::round(x + (widths[i] - box) * 0.5f), t = std::max(1.0f, std::round(s));
        uint32_t fill = 0x14100CC8, border = UiColor::kPanelBorder;
        if (b.look == Look::Hint) border = withAlpha(UiColor::kAccent, 0.55f + 0.45f * pulse);
        if (b.look == Look::On) fill = 0x6E4424E0, border = UiColor::kAccent;
        o.rect(bx, y, box, box, fill);
        o.outline(bx, y, box, box, b.look == Look::Hint || b.look == Look::On ? 2 * t : t, border);
        const float alpha = b.look == Look::Off ? 0.35f : 1.0f;
        drawActionIcon(o, b.icon, bx + std::round((box - icon) * 0.5f), y + std::round((box - icon) * 0.5f), px, b.color,
                       b.accent, alpha);
        // Taste oben links im Kasten, Name darunter
        o.rect(bx + t, y + t, Overlay::textWidth(b.key, small, FontStyle::Bold) + 6 * s, labelH, 0x000000A0);
        o.text(bx + t + 3 * s, y + t, b.key, b.look == Look::Off ? UiColor::kTextDim : UiColor::kAccent, small, false,
               FontStyle::Bold);
        o.textCentered(x + widths[i] * 0.5f, y + box + 2 * s, b.label,
                       b.look == Look::Off ? UiColor::kTextDim : UiColor::kText, small);
        x += widths[i] + gap;
    }
}

// Baumodus: unten über der Schnellleiste das gewählte Teil, seine Kosten und was dagegen spricht
void Game::drawBuildHud(float s) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Piece piece = buildCandidate();
    const PieceDef& def = pieceDef(piece.kind);
    std::string cost;
    for (const Ingredient& in : def.cost)
        if (in.item != 0) cost += std::format("{}{} {}", cost.empty() ? "" : ", ", in.count, findItem(in.item)->name);
    const std::string problem = buildProblem(piece);
    const std::string line1 = std::format("Bauen: {} ({})", def.name, cost);
    const std::string line2 = problem.empty() ? "Linksklick: bauen · R: drehen · Tab: nächstes Teil · Rechtsklick: abreißen · G: fertig"
                                              : "Geht nicht: " + problem;
    const float lh = Overlay::lineHeight(s);
    const float w = std::max(Overlay::textWidth(line1, s, FontStyle::Bold), Overlay::textWidth(line2, s)) + 20 * s;
    const float y = H - 110 * s - 2 * lh;
    o.rect((W - w) * 0.5f, y, w, 2 * lh + 12 * s, 0x00000090);
    o.textCentered(W * 0.5f, y + 4 * s, line1, UiColor::kAccent, s, true, FontStyle::Bold);
    o.textCentered(W * 0.5f, y + 6 * s + lh, line2, problem.empty() ? UiColor::kTextDim : UiColor::kError, s);
}

void Game::drawNameTags(const Camera& camera) {
    const float s = hudScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();

    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0) continue; // Tote sind bis zur Wiederbelebung verschwunden
        Vec3 tag = p.feet + Vec3{0, nameTagHeight(p.race), 0};
        if (p.lying) // im Bett: über der Brust des Liegenden statt über den Füßen
            tag = p.feet + Vec3{std::sin(p.yaw), 0, -std::cos(p.yaw)} * (raceDef(p.race).eyeHeight * 0.6f) + Vec3{0, 0.8f, 0};
        float dist = length(tag - camera.position);
        if (dist > kNameTagRange) continue;
        float sx, sy;
        if (!project(viewProj, tag, W, H, sx, sy)) continue;

        float alpha = std::clamp((kNameTagRange - dist) / 15.0f, 0.0f, 1.0f);
        float tw = Overlay::textWidth(p.name, s);
        float lh = Overlay::lineHeight(s);
        // Kante in der Fraktionsfarbe, Gegner mit rötlichem Namen; darunter das Leben
        const bool enemy = canDamage(ownFaction(), p.faction);
        const float bw = std::max(tw, 50 * s) + 10 * s;
        float bx = sx - bw * 0.5f, by = sy - lh - 3 * s;
        overlay_.rect(bx, by, bw, lh + 4 * s, withAlpha(0x00000080, alpha));
        overlay_.rect(bx, by + lh + 4 * s, bw, std::max(1.0f, 2 * s),
                      rgbToRgba(factionDef(p.faction).color, (uint32_t)(alpha * 255)));
        overlay_.text(sx - tw * 0.5f, by + 2 * s, p.name, withAlpha(enemy ? 0xFFC4B8FF : UiColor::kText, alpha), s);
        const float hy = by + lh + 4 * s + std::max(1.0f, 2 * s) + 2 * s, hh = std::max(2.0f, 3 * s);
        const float frac = std::clamp((float)p.health / (float)std::max(1, p.maxHealth), 0.0f, 1.0f);
        overlay_.rect(bx, hy, bw, hh, withAlpha(0x000000A0, alpha));
        overlay_.rect(bx, hy, bw * frac, hh, withAlpha(enemy ? 0xC8402EFF : 0x5FA85AFF, alpha));
    }
}

void Game::drawPlayerList() {
    const float s = hudScale();
    const float W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const auto& roster = remotes_.roster();
    const float lh = Overlay::lineHeight(s), rowH = lh + 8 * s;
    const float pw = std::min(W - 32 * s, 420 * s);
    const float ph = 54 * s + rowH * (float)roster.size();
    const float px = (W - pw) * 0.5f, py = std::max(16 * s, (H - ph) * 0.35f);
    panel(overlay_, px, py, pw, ph, s);

    overlay_.text(px + 14 * s, py + 12 * s, serverName_, UiColor::kAccent, s);
    std::string count = std::format("{} Spieler", humanCount());
    overlay_.text(px + pw - 14 * s - Overlay::textWidth(count, s), py + 12 * s, count, UiColor::kTextDim, s);

    float y = py + 40 * s;
    for (const PlayerInfo& p : roster) {
        bool me = p.id == net_.playerId();
        if (me) overlay_.rect(px + 6 * s, y - 2 * s, pw - 12 * s, rowH - 2 * s, 0xFFFFFF14);
        overlay_.rect(px + 14 * s, y + 2 * s, lh - 4 * s, lh - 4 * s, rgbToRgba(kPlayerColors[p.color % kPlayerColorCount]));
        overlay_.text(px + 14 * s + lh + 4 * s, y, me ? p.name + "  (du)" : p.npc ? p.name + "  (NPC)" : p.name,
                      p.npc ? UiColor::kTextDim : UiColor::kText, s);
        const std::string race = std::format("{} · {}", factionDef(p.faction).name, raceDef(p.race).name);
        overlay_.text(px + pw - 14 * s - Overlay::textWidth(race, s), y, race, UiColor::kTextDim, s);
        y += rowH;
    }
}

void Game::drawNotices(float bottom) {
    std::erase_if(notices_, [&](const Notice& n) { return n.until < time_; });
    const float s = hudScale();
    const float lh = Overlay::lineHeight(s);
    float y = bottom - (lh + 6 * s) * (float)notices_.size();
    for (const Notice& n : notices_) {
        float a = std::clamp(n.until - time_, 0.0f, 1.0f);
        float tw = Overlay::textWidth(n.text, s);
        overlay_.rect(8 * s, y - 2 * s, tw + 12 * s, lh + 4 * s, withAlpha(0x00000070, a));
        overlay_.text(14 * s, y, n.text, withAlpha(n.color, a), s);
        y += lh + 6 * s;
    }
}
