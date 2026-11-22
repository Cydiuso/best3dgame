// Editor: Projekt bearbeiten – visuelle Logik des Spielmodus (Arbeitsfläche mit Knoten, die man verbindet) und
// Vorlagen (Assets mit Eigenschaften). Teil der Klasse Editor (Editor.h); Datenmodell in logic/Project.h.
//
// Bedienung der Arbeitsfläche: Knoten links in der Liste anklicken = einfügen. Am Kopf ziehen = verschieben. Von einem
// Anschluss zu einem anderen ziehen = verbinden (nur gleiche Farbe = gleiche Art), Rechtsklick auf einen Anschluss
// trennt. Leere Fläche oder rechte Maustaste ziehen = Ausschnitt verschieben, Mausrad = Maßstab. Entf löscht den
// gewählten Knoten, Strg+D verdoppelt ihn, Strg+S speichert, F5 spielt. Nach jeder Änderung wird der Graph neu
// übersetzt; Fehler stehen unten und am Knoten (rot).
#include "editor/Editor.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "models/ImportedModels.h"
#include "models/MonsterModel.h"
#include "platform/Keys.h"

namespace {
constexpr float kToolbarH = 34, kPad = 8, kRowH = 24; // wie in Editor.cpp
constexpr uint32_t kEditorPanel = 0x14100CFF;
constexpr uint32_t kCanvas = 0x0F0C09FF, kGridLine = 0x1C1712FF, kNodeBody = 0x241D16F4, kNodeBorder = 0x4A3A2AFF;
// Maße eines Knotens in Einheiten der Arbeitsfläche
constexpr float kNodeMinW = 170, kHeadH = 22, kPinH = 18, kPinSize = 9, kGridStep = 10;
constexpr float kZooms[] = {0.4f, 0.55f, 0.7f, 0.85f, 1.0f, 1.25f}; // feste Stufen (je Stufe eine Schriftgröße)
constexpr float kStatusH = 62; // Leiste unter der Arbeitsfläche (Übersetzung, Fehler)

uint32_t pinColor(PinType type) {
    switch (type) {
    case PinType::Exec: return 0xF2EBDDFF;
    case PinType::Number: return 0x9CCB78FF;
    case PinType::Bool: return 0xD9705EFF;
    case PinType::Text: return 0xC89AC0FF;
    case PinType::Player: return 0x6AA6DEFF;
    case PinType::Enemy: return 0xD98A4AFF;
    case PinType::Template: return 0xE8BE6AFF;
    case PinType::Phase: return 0x7FC8BEFF;
    case PinType::Item: return 0xB0A0E0FF;
    case PinType::Place: return 0xE6D27AFF;
    }
    return 0xFFFFFFFF;
}

uint32_t categoryColor(std::string_view category) {
    if (category == "Ereignisse") return 0x8A3324FF;
    if (category == "Ablauf") return 0x5C554CFF;
    if (category == "Variablen") return 0x3F6B3AFF;
    if (category == "Partie") return 0x8A6424FF;
    if (category == "Spieler") return 0x2F5F8FFF;
    if (category == "Gegner") return 0x7A4A22FF;
    if (category == "Nexus") return 0x2F7A78FF;
    if (category == "Orte") return 0x6E6A2AFF;
    return 0x4A5A3AFF; // Rechnen, Vergleich
}

// Fester Wert eines unverbundenen Eingangs als Text
std::string valueText(const PinDef& pin, const PinValue& value, bool filter) {
    if (pin.type == PinType::Bool) return value.number != 0 ? "ja" : "nein";
    if (pin.type == PinType::Number) return numberText(value.number);
    if (pinNeedsLink(pin.type)) return {};
    if (value.text.empty()) return filter ? "(jede)" : "?";
    if (pin.type == PinType::Text && codepointCount(value.text) > 18) { // lange Meldungen kürzen
        std::string shortened = value.text;
        while (codepointCount(shortened) > 16) popLastCodepoint(shortened);
        return "\"" + shortened + "...\"";
    }
    return pin.type == PinType::Text ? "\"" + value.text + "\"" : value.text;
}

// Anordnung eines Knotens: links Ablauf-Eingang und Eingänge, rechts Ablauf-Ausgänge und Ausgänge
struct NodeLayout {
    const LogicNode*             node = nullptr;
    const NodeDef*               def = nullptr;
    std::vector<PinDef>          in, out;
    std::vector<std::string>     inLabel; // Name, bei unverbundenen Eingängen mit dem festen Wert
    std::span<const char* const> execOut;
    int                          execIn = 0;
    std::string                  title;
    float                        w = kNodeMinW, h = 0;

    // Mitte eines Anschlusses relativ zur linken oberen Ecke (Einheiten)
    float pinY(bool output, bool exec, int index) const {
        const int row = output ? (exec ? index : (int)execOut.size() + index) : (exec ? 0 : execIn + index);
        return kHeadH + ((float)row + 0.5f) * kPinH + 3;
    }
    float pinX(bool output) const { return output ? w : 0; }
};

NodeLayout layoutOf(const LogicGraph& graph, const LogicNode& node) {
    NodeLayout l;
    l.node = &node;
    l.def = findNodeDef(node.type);
    if (!l.def) return l;
    l.in = graph.inputs(node);
    l.out = graph.outputs(node);
    l.execIn = nodeHasExecIn(l.def->kind) ? 1 : 0;
    l.execOut = nodeExecOutputs(l.def->kind);
    l.title = l.def->name;
    if (!node.param.empty()) l.title += ": " + node.param;
    const bool filter = l.def->kind == NodeKind::Event;
    float rowsWidth = 0;
    for (size_t i = 0; i < l.in.size(); ++i) {
        std::string label = l.in[i].name;
        if (!graph.inputLink(node.id, (uint8_t)i) && i < node.values.size()) {
            const std::string value = valueText(l.in[i], node.values[i], filter);
            if (!value.empty()) label += ": " + value;
        }
        l.inLabel.push_back(std::move(label));
    }
    const int rows = std::max(l.execIn + (int)l.in.size(), (int)l.execOut.size() + (int)l.out.size());
    for (int row = 0; row < rows; ++row) { // Breite: linker und rechter Text einer Zeile nebeneinander
        const int inIndex = row - l.execIn, outIndex = row - (int)l.execOut.size();
        float left = 0, right = 0;
        if (inIndex >= 0 && inIndex < (int)l.in.size()) left = Overlay::textWidth(l.inLabel[(size_t)inIndex]);
        if (row < (int)l.execOut.size()) right = l.execOut.size() > 1 ? Overlay::textWidth(l.execOut[(size_t)row]) : 0;
        else if (outIndex >= 0 && outIndex < (int)l.out.size()) right = Overlay::textWidth(l.out[(size_t)outIndex].name);
        rowsWidth = std::max(rowsWidth, left + right + 44);
    }
    const float titleWidth = Overlay::textWidth(l.title, 1, FontStyle::Bold) + 20;
    l.w = std::ceil(std::max({kNodeMinW, rowsWidth, titleWidth}) / kGridStep) * kGridStep;
    l.h = kHeadH + (float)std::max(rows, 1) * kPinH + 8;
    return l;
}

// Kurve einer Verbindung aus kleinen Quadraten (das Overlay kennt nur achsparallele Rechtecke)
void drawCurve(Overlay& o, float x0, float y0, float x1, float y1, float thickness, uint32_t color, float clipX0,
               float clipY0, float clipX1, float clipY1) {
    const float reach = std::max(30.0f, std::abs(x1 - x0) * 0.5f);
    const float cx0 = x0 + reach, cx1 = x1 - reach;
    const float length = std::abs(x1 - x0) + std::abs(y1 - y0) + reach;
    const int steps = std::clamp((int)(length / std::max(1.5f, thickness * 0.6f)), 8, 6000); // außerhalb: nur gerechnet
    for (int i = 0; i <= steps; ++i) {
        const float t = (float)i / (float)steps, u = 1 - t;
        const float x = u * u * u * x0 + 3 * u * u * t * cx0 + 3 * u * t * t * cx1 + t * t * t * x1;
        const float y = u * u * u * y0 + 3 * u * u * t * y0 + 3 * u * t * t * y1 + t * t * t * y1;
        if (x < clipX0 || x > clipX1 || y < clipY0 || y > clipY1) continue;
        o.rect(x - thickness * 0.5f, y - thickness * 0.5f, thickness, thickness, color);
    }
}

// Text auf mehrere Zeilen umbrechen (an Leerzeichen); liefert die Höhe
float wrappedText(Overlay& o, float x, float y, float width, std::string_view text, uint32_t color, float scale) {
    const float line = Overlay::lineHeight(scale) + 2 * scale;
    float used = 0;
    std::string current;
    std::istringstream words{std::string(text)};
    for (std::string word; words >> word;) {
        const std::string candidate = current.empty() ? word : current + " " + word;
        if (!current.empty() && Overlay::textWidth(candidate, scale) > width) {
            o.text(x, y + used, current, color, scale);
            used += line;
            current = word;
        } else {
            current = candidate;
        }
    }
    if (!current.empty()) {
        o.text(x, y + used, current, color, scale);
        used += line;
    }
    return used;
}

bool containsIgnoreCase(std::string_view text, std::string_view part) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; };
    if (part.empty()) return true;
    for (size_t i = 0; i + part.size() <= text.size(); ++i) {
        size_t k = 0;
        while (k < part.size() && lower(text[i + k]) == lower(part[k])) ++k;
        if (k == part.size()) return true;
    }
    return false;
}

std::string utf8Of(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Projekt laden, speichern, spielen
// ---------------------------------------------------------------------------------------------------------------------
void Editor::loadProject(const std::string& name) {
    std::string note;
    project_ = Project::forName(name, note);
    logInfo("Editor: {}", note);
    projectDirty_ = false;
    logicSelected_ = 0;
    variableSelected_ = -1;
    templateSelected_ = 0;
    compileProject();
    reloadProjectModels(true);
    modelChoicesAt_ = -100; // anderer Ordner: Modelldateien gleich neu lesen
}

std::vector<std::string> Editor::projectNames() const {
    std::vector<std::string> names{std::string(kDefaultProject), std::string(kSideProject)};
    for (const std::string& name : listProjects())
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    return names;
}

void Editor::adoptProjectFor(const std::string& sceneName) {
    if (projectDirty_ || project_.map == sceneName) return;
    for (const std::string& name : projectNames()) {
        std::string note;
        if (Project::forName(name, note).map != sceneName) continue;
        loadProject(name);
        status_ = std::format("Projekt {} geladen - diese Szene ist seine Karte", name);
        statusUntil_ = time_ + 6;
        logInfo("Editor: {}", status_);
        return;
    }
}

void Editor::reloadProjectModels(bool force) {
    const std::vector<std::string> files = Project::modelFilesOf(project_.templates);
    if (!force && files == projectModelFiles_) return;
    if (files.empty() && projectModelFiles_.empty()) return; // nichts hochgeladen, nichts zu laden
    projectModelFiles_ = files;
    renderer_.uploadModels(loadProjectModels(projectDirFor(project_.name) / "modelle", files), (size_t)ModelId::Count);
}

int Editor::projectModelIndex(const std::string& file) const {
    for (size_t i = 0; i < projectModelFiles_.size(); ++i)
        if (projectModelFiles_[i] == file && renderer_.hasModel((ModelId)((size_t)ModelId::Count + i)))
            return (int)((size_t)ModelId::Count + i);
    return -1;
}

void Editor::compileProject() {
    logicProgram_ = project_.compile(logicErrors_);
    if (project_.mode.phases.empty()) logicErrors_.push_back({0, "Der Spielmodus braucht mindestens eine Phase"});
}

void Editor::projectChanged() {
    projectDirty_ = true;
    compileProject();
}

void Editor::saveProject() {
    std::string error;
    if (project_.save(projectDirFor(project_.name), error)) {
        projectDirty_ = false;
        status_ = std::format("Projekt gespeichert: {}", utf8Of(projectDirFor(project_.name)));
    } else {
        status_ = "Speichern fehlgeschlagen: " + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::playProject() {
    // Speichern, dann das Spiel mit einer Testwelt dieses Projekts starten (Einzelspiel mit Server im Spiel – dort
    // läuft die Logik). Die Testwelt bleibt bestehen; "neustart" bzw. eine neue Welt beginnt die Partie von vorn.
    saveProject();
    if (projectDirty_) return;
    // Die Karte des Projekts ist die gerade bearbeitete Szene: ihren Stand mitnehmen
    if (scene_ && changed_ && !project_.map.empty() && scene_->name == project_.map) {
        saveScene();
        if (changed_) return;
    }
    // im Ordner des Nutzers oder als eingebautes Beispiel (listScenes nennt beide)
    if (const std::vector<std::string> scenes = listScenes();
        !project_.map.empty() && std::find(scenes.begin(), scenes.end(), project_.map) == scenes.end()) {
        status_ = std::format("Die Karte \"{}\" gibt es nicht - im Bereich Szene speichern oder rechts eine andere wählen",
                              project_.map);
        statusUntil_ = time_ + 6;
        logInfo("Editor: {}", status_);
        return;
    }
    if (!logicErrors_.empty()) {
        status_ = "Die Logik hat Fehler - erst beheben (Liste unten)";
        statusUntil_ = time_ + 4;
        return;
    }
    stopProcess(playProcess_);
#ifdef _WIN32
    const std::filesystem::path program = executableDir() / "best3dgame.exe";
#else
    const std::filesystem::path program = executableDir() / "best3dgame";
#endif
    std::string error;
    const std::filesystem::path log = userDataDir() / "editor" / "spiel.log";
    const std::filesystem::path world = userDataDir() / "best3dgame" / "editor-testwelten" / projectDirFor(project_.name).filename();
    std::error_code ec;
    std::filesystem::remove_all(world, ec); // jede Probe beginnt mit einer neuen Partie
    if (startProcess(program, {"--world", utf8Of(world), "--verteidigung", "--projekt", project_.name}, log, playProcess_, error))
        status_ = "Spiel startet mit dem Projekt " + project_.name;
    else status_ = "Spiel lässt sich nicht starten: " + error;
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::renameReferences(PinType type, const std::string& before, const std::string& after) {
    for (LogicNode& node : project_.mode.graph.nodes) {
        const std::vector<PinDef> pins = project_.mode.graph.inputs(node);
        for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i)
            if (pins[i].type == type && node.values[i].text == before) node.values[i].text = after;
    }
    // Gesetzte Gegner der offenen Szene nennen ihre Vorlage beim Namen
    if (type == PinType::Template && scene_)
        for (SceneEntity& e : scene_->entities)
            if (!before.empty() && e.templateName == before) {
                if (e.name == before) e.name = after;
                e.templateName = after;
                changed_ = true;
            }
}

void Editor::logProjectSummary() const {
    if (!project_.map.empty()) logInfo("Projekt \"{}\": Karte \"{}\"", project_.name, project_.map);
    if (project_.play.sideView)
        logInfo("Projekt \"{}\": Spielart Seitenansicht (Lauftempo {} m/s, Sprunghöhe {} m in {} s)", project_.name,
                project_.play.side.runSpeed, project_.play.side.jumpHeight, project_.play.side.jumpSeconds);
    logInfo("Projekt \"{}\": Spielmodus \"{}\" mit {} Phasen, {} Variablen, {} Knoten, {} Verbindungen -> {} Wörter "
            "Bytecode, {} Regeln, {} Fehler",
            project_.name, project_.mode.name, project_.mode.phases.size(), project_.mode.graph.variables.size(),
            project_.mode.graph.nodes.size(), project_.mode.graph.links.size(), logicProgram_.code.size(),
            logicProgram_.entries.size(), logicErrors_.size());
    for (const LogicError& e : logicErrors_) logInfo("  Fehler (Knoten {}): {}", e.node, e.text);
    for (const AssetTemplate& t : project_.templates) {
        std::string line;
        const BaseTypeDef* type = findBaseType(t.base);
        for (const TemplateProperty& p : t.properties) {
            bool color = false;
            if (type)
                for (const PropertyDef& d : type->properties) color |= d.kind == PropertyKind::Color && p.name == d.name;
            line += std::format("{}{} {}", line.empty() ? "" : ", ", p.name, color ? colorText(p.value) : numberText(p.value));
        }
        logInfo("  Vorlage \"{}\" ({}): {}", t.name, t.base, line);
    }
}

// Schritte des Testskripts (--skript) für das Projekt; true, wenn der Schritt hierher gehörte
bool Editor::runProjectScript(const std::string& step) {
    const std::vector<std::string> w = splitLine(step);
    if (w.empty()) return false;
    LogicGraph& graph = project_.mode.graph;
    auto number = [&](size_t i) {
        double value = 0;
        if (i < w.size()) parseNumberText(w[i], value);
        return value;
    };
    if (w[0] == "bereich" && w.size() > 1) { // bereich szene|logik|vorlagen
        workspace_ = w[1] == "logik" ? Workspace::Logic : w[1] == "vorlagen" ? Workspace::Templates : Workspace::Scene;
    } else if (w[0] == "projekt" && w.size() > 1) { // projekt NAME (laden bzw. Kopie unter neuem Namen beginnen)
        loadProject(w[1]);
        project_.name = w[1];
    } else if (w[0] == "projekt-speichern") {
        saveProject();
    } else if (w[0] == "spielart" || w[0] == "regel") { // spielart seite|standard; regel NAME WERT (wie projekt.txt)
        parsePlayRulesLine(w, project_.play);
        projectDirty_ = true;
    } else if (w[0] == "karte" && w.size() > 1) { // karte SZENE: Karte des Projekts ("-" = Tal aus Seed)
        project_.map = w[1] == "-" ? std::string() : w[1];
        projectDirty_ = true;
    } else if (w[0] == "knoten" && w.size() >= 4) { // knoten ART X Y [VARIABLE]
        logicSelected_ = graph.add(w[1], (float)number(2), (float)number(3), w.size() > 4 ? w[4] : std::string());
        if (!logicSelected_) logInfo("Editor-Skript: unbekannte Knotenart {}", w[1]);
        projectChanged();
    } else if (w[0] == "wert" || w[0] == "ablauf" || w[0] == "daten") { // wie in modus.txt
        std::string error;
        if (!graph.parseLine(w, error)) logInfo("Editor-Skript: {}", error);
        projectChanged();
    } else if (w[0] == "knoten-loeschen") {
        graph.remove((uint32_t)number(1));
        projectChanged();
    } else if (w[0] == "waehle-knoten") {
        logicSelected_ = (uint32_t)number(1);
        variableSelected_ = -1;
    } else if (w[0] == "ansicht" && w.size() >= 4) { // ansicht X Y STUFE (linke obere Ecke, Maßstab 0..5)
        logicX_ = (float)number(1);
        logicY_ = (float)number(2);
        logicZoom_ = std::clamp((int)number(3), 0, (int)std::size(kZooms) - 1);
    } else if (w[0] == "vorlage" && w.size() > 1) { // vorlage NAME: neue Gegner-Vorlage (bzw. wählen)
        templateSelected_ = project_.templateIndex(w[1]);
        if (templateSelected_ < 0) {
            project_.templates.push_back({.name = w[1], .base = "gegner"});
            project_.templates.back().fillDefaults();
            templateSelected_ = (int)project_.templates.size() - 1;
            projectChanged();
        }
    } else if (w[0] == "eigenschaft" && w.size() >= 4) { // eigenschaft VORLAGE NAME WERT
        const int index = project_.templateIndex(w[1]);
        if (index < 0) logInfo("Editor-Skript: Vorlage {} fehlt", w[1]);
        else if (w[2] == "Modell") project_.templates[(size_t)index].setText(w[2], w[3] == "-" ? std::string() : w[3]);
        else project_.templates[(size_t)index].set(w[2], number(3));
        projectChanged();
        reloadProjectModels();
    } else {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Arbeitsfläche der Logik
// ---------------------------------------------------------------------------------------------------------------------
void Editor::drawLogicWorkspace() {
    const float S = s(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float x0 = std::round(leftW_ * S), x1 = W - std::round(rightW_ * S), y0 = std::round(kToolbarH * S),
                y1 = H - std::round(kStatusH * S);
    Input& in = window_.input();
    if (!ui_.typing()) {
        const bool ctrl = in.isKeyHeld(VK_CONTROL);
        if (ctrl && in.wasKeyPressed('S')) saveProject();
        if (in.wasKeyPressed(VK_F1 + 4)) playProject(); // F5
        if (in.wasKeyPressed(VK_DELETE) && logicSelected_) {
            project_.mode.graph.remove(logicSelected_);
            logicSelected_ = 0;
            projectChanged();
        }
        if (ctrl && in.wasKeyPressed('D') && logicSelected_) duplicateLogicNode();
    }
    drawLogicCanvas(x0, y0, x1, y1);
    drawLogicPalette(0, y0, x0, H - y0);
    drawLogicInspector(x1, y0, W - x1, H - y0);
    drawLogicStatus(x0, y1, x1 - x0, H - y1);
}

void Editor::duplicateLogicNode() {
    LogicGraph& graph = project_.mode.graph;
    const LogicNode* source = graph.find(logicSelected_);
    if (!source) return;
    const LogicNode copy = *source; // add() kann den Zeiger ungültig machen
    const uint32_t id = graph.add(copy.type, copy.x + 30, copy.y + 30, copy.param);
    if (!id) return;
    graph.find(id)->values = copy.values;
    logicSelected_ = id;
    projectChanged();
}

void Editor::drawLogicCanvas(float x0, float y0, float x1, float y1) {
    const float S = s(), z = kZooms[logicZoom_] * S;
    LogicGraph& graph = project_.mode.graph;
    Input& in = window_.input();
    const float mx = in.mouseX(), my = in.mouseY();
    const bool over = mx >= x0 && mx < x1 && my >= y0 && my < y1;

    // Hintergrund mit Raster (alle 100 Einheiten eine Linie)
    overlay_.rect(x0, y0, x1 - x0, y1 - y0, kCanvas);
    const float cell = 100 * z;
    for (float gx = x0 - std::fmod(logicX_ * z, cell); gx < x1; gx += cell)
        if (gx >= x0) overlay_.rect(gx, y0, 1, y1 - y0, kGridLine);
    for (float gy = y0 - std::fmod(logicY_ * z, cell); gy < y1; gy += cell)
        if (gy >= y0) overlay_.rect(x0, gy, x1 - x0, 1, kGridLine);

    auto toScreenX = [&](float x) { return x0 + (x - logicX_) * z; };
    auto toScreenY = [&](float y) { return y0 + (y - logicY_) * z; };

    // Anordnung aller Knoten für dieses Frame; Knoten und Anschluss unter der Maus
    std::vector<NodeLayout> layouts;
    layouts.reserve(graph.nodes.size());
    for (const LogicNode& node : graph.nodes) layouts.push_back(layoutOf(graph, node));
    auto layoutFor = [&](uint32_t id) -> const NodeLayout* {
        for (const NodeLayout& l : layouts)
            if (l.node->id == id) return &l;
        return nullptr;
    };
    auto pinScreen = [&](const NodeLayout& l, const LogicPin& pin, float& px, float& py) {
        px = toScreenX(l.node->x + l.pinX(pin.output));
        py = toScreenY(l.node->y + l.pinY(pin.output, pin.exec, pin.pin));
    };
    LogicPin hotPin;
    uint32_t hotNode = 0;
    if (over)
        for (const NodeLayout& l : layouts) {
            if (!l.def) continue;
            const float nx = toScreenX(l.node->x), ny = toScreenY(l.node->y), grab = 9 * z;
            if (mx < nx - grab || mx > nx + l.w * z + grab || my < ny || my > ny + l.h * z) continue;
            if (mx >= nx && mx <= nx + l.w * z) hotNode = l.node->id; // spätere liegen oben
            auto test = [&](bool output, bool exec, int count) {
                for (int i = 0; i < count; ++i) {
                    const LogicPin pin{l.node->id, (uint8_t)i, exec, output};
                    float px, py;
                    pinScreen(l, pin, px, py);
                    if (std::abs(mx - px) <= grab && std::abs(my - py) <= kPinH * 0.5f * z) hotPin = pin;
                }
            };
            test(false, true, l.execIn);
            test(false, false, (int)l.in.size());
            test(true, true, (int)l.execOut.size());
            test(true, false, (int)l.out.size());
        }
    // Feste Eingänge (Filter eines Ereignisses) lassen sich nicht verbinden
    if (hotPin.valid() && !hotPin.output && !hotPin.exec)
        if (const NodeLayout* l = layoutFor(hotPin.node); l && nodeInputsFixed(l->def->kind)) hotPin = {};

    // --- Maus ---
    if (over && in.wheel() != 0 && logicDrag_ == LogicDrag::None) { // Maßstab um die Maus herum
        const float gx = logicX_ + (mx - x0) / z, gy = logicY_ + (my - y0) / z;
        logicZoom_ = std::clamp(logicZoom_ + (in.wheel() > 0 ? 1 : -1), 0, (int)std::size(kZooms) - 1);
        const float nz = kZooms[logicZoom_] * S;
        logicX_ = gx - (mx - x0) / nz;
        logicY_ = gy - (my - y0) / nz;
    }
    if (logicDrag_ == LogicDrag::None && over) {
        if (in.wasMouseClicked()) {
            ui_.focus(-1);
            editLabel_.clear();
            if (hotPin.valid()) {
                // An einem verbundenen Eingang greift man die bestehende Verbindung (umstecken oder lösen)
                linkFrom_ = hotPin;
                if (!hotPin.output && !hotPin.exec)
                    if (const LogicLink* link = graph.inputLink(hotPin.node, hotPin.pin)) {
                        linkFrom_ = {link->from, link->fromPin, false, true};
                        graph.disconnectInput(hotPin.node, hotPin.pin, false);
                        projectChanged();
                    }
                logicDrag_ = LogicDrag::Link;
            } else if (hotNode) {
                logicSelected_ = hotNode;
                variableSelected_ = -1;
                logicDrag_ = LogicDrag::Node;
            } else {
                logicSelected_ = 0;
                logicDrag_ = LogicDrag::Pan;
            }
        } else if (in.wasRightClicked()) {
            if (hotPin.valid()) {
                if (hotPin.output) graph.disconnectOutput(hotPin.node, hotPin.pin, hotPin.exec);
                else graph.disconnectInput(hotPin.node, hotPin.pin, hotPin.exec);
                projectChanged();
            } else {
                logicDrag_ = LogicDrag::Pan;
            }
        }
    }
    const float dx = mx - logicMouseX_, dy = my - logicMouseY_;
    logicMouseX_ = mx;
    logicMouseY_ = my;
    const bool held = in.isMouseDown() || in.isRightMouseDown();
    if (logicDrag_ == LogicDrag::Pan) {
        logicX_ -= dx / z;
        logicY_ -= dy / z;
        if (!held) logicDrag_ = LogicDrag::None;
    } else if (logicDrag_ == LogicDrag::Node) {
        if (LogicNode* node = graph.find(logicSelected_)) {
            node->x += dx / z;
            node->y += dy / z;
            if (!held) { // beim Loslassen ins Raster
                node->x = std::round(node->x / kGridStep) * kGridStep;
                node->y = std::round(node->y / kGridStep) * kGridStep;
                projectDirty_ = true;
            }
        }
        if (!held) logicDrag_ = LogicDrag::None;
    } else if (logicDrag_ == LogicDrag::Link && !held) {
        logicDrag_ = LogicDrag::None;
        if (hotPin.valid() && hotPin.output != linkFrom_.output && hotPin.exec == linkFrom_.exec) {
            const LogicPin &from = linkFrom_.output ? linkFrom_ : hotPin, &to = linkFrom_.output ? hotPin : linkFrom_;
            const std::string problem = graph.connect({.from = from.node, .to = to.node, .fromPin = from.pin, .toPin = to.pin, .exec = from.exec});
            if (!problem.empty()) {
                status_ = problem;
                statusUntil_ = time_ + 3;
            }
            projectChanged();
        }
    }

    // --- Zeichnen: Verbindungen unter den Knoten ---
    const float lineW = std::max(2.0f, 2.2f * z);
    for (const LogicLink& link : graph.links) {
        const NodeLayout *a = layoutFor(link.from), *b = layoutFor(link.to);
        if (!a || !b || !a->def || !b->def) continue;
        float ax, ay, bx, by;
        pinScreen(*a, {link.from, link.fromPin, link.exec, true}, ax, ay);
        pinScreen(*b, {link.to, link.toPin, link.exec, false}, bx, by);
        if (std::max(ax, bx) < x0 - 60 || std::min(ax, bx) > x1 + 60 || std::max(ay, by) < y0 || std::min(ay, by) > y1) continue;
        const PinType type = link.exec || link.fromPin >= a->out.size() ? PinType::Exec : a->out[link.fromPin].type;
        drawCurve(overlay_, ax, ay, bx, by, link.exec ? lineW * 1.3f : lineW, pinColor(type), x0, y0, x1, y1);
    }
    if (logicDrag_ == LogicDrag::Link)
        if (const NodeLayout* l = layoutFor(linkFrom_.node)) {
            float px, py;
            pinScreen(*l, linkFrom_, px, py);
            const PinType type = linkFrom_.exec ? PinType::Exec
                                 : linkFrom_.output ? l->out[linkFrom_.pin].type : l->in[linkFrom_.pin].type;
            if (linkFrom_.output) drawCurve(overlay_, px, py, mx, my, lineW, pinColor(type), x0, y0, x1, y1);
            else drawCurve(overlay_, mx, my, px, py, lineW, pinColor(type), x0, y0, x1, y1);
        }

    // --- Knoten ---
    const float text = kZooms[logicZoom_] * S, pinHalf = kPinSize * 0.5f * z;
    for (const NodeLayout& l : layouts) {
        const float nx = toScreenX(l.node->x), ny = toScreenY(l.node->y), nw = l.w * z, nh = std::max(l.h, kHeadH) * z;
        if (nx > x1 || nx + nw < x0 || ny > y1 || ny + nh < y0) continue;
        const bool selected = l.node->id == logicSelected_;
        const bool broken = std::ranges::any_of(logicErrors_, [&](const LogicError& e) { return e.node == l.node->id; });
        overlay_.rect(nx, ny, nw, nh, kNodeBody);
        overlay_.rect(nx, ny, nw, kHeadH * z, l.def ? categoryColor(l.def->category) : UiColor::kError);
        overlay_.outline(nx, ny, nw, nh, std::max(1.0f, (selected || broken ? 2.0f : 1.0f) * S),
                         broken ? UiColor::kError : selected ? UiColor::kAccent : kNodeBorder);
        overlay_.text(nx + 8 * z, ny + (kHeadH * z - Overlay::lineHeight(text)) * 0.5f, l.def ? l.title : l.node->type,
                      UiColor::kText, text, true, FontStyle::Bold);
        if (!l.def) continue;
        auto pinMark = [&](const LogicPin& pin, PinType type, std::string_view label) {
            float px, py;
            pinScreen(l, pin, px, py);
            const bool hot = hotPin.valid() && hotPin.node == pin.node && hotPin.pin == pin.pin && hotPin.exec == pin.exec &&
                             hotPin.output == pin.output;
            const float half = hot ? pinHalf * 1.4f : pinHalf;
            overlay_.rect(px - half, py - half, 2 * half, 2 * half, pinColor(type));
            if (type == PinType::Exec) // Ablauf: heller Pfeilkopf statt Punkt
                overlay_.rect(px + half, py - half * 0.5f, half * 0.8f, half, pinColor(type));
            if (label.empty()) return;
            const float ty = py - Overlay::lineHeight(text) * 0.5f;
            if (pin.output) overlay_.text(px - 10 * z - Overlay::textWidth(label, text), ty, label, UiColor::kText, text);
            else overlay_.text(px + 10 * z, ty, label, UiColor::kText, text);
        };
        if (l.execIn) pinMark({l.node->id, 0, true, false}, PinType::Exec, {});
        for (size_t i = 0; i < l.in.size(); ++i) pinMark({l.node->id, (uint8_t)i, false, false}, l.in[i].type, l.inLabel[i]);
        for (size_t i = 0; i < l.execOut.size(); ++i)
            pinMark({l.node->id, (uint8_t)i, true, true}, PinType::Exec, l.execOut.size() > 1 ? l.execOut[i] : "");
        for (size_t i = 0; i < l.out.size(); ++i) pinMark({l.node->id, (uint8_t)i, false, true}, l.out[i].type, l.out[i].name);
    }
    if (graph.nodes.empty())
        overlay_.textCentered((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, "Links einen Knoten wählen, z. B. ein Ereignis", UiColor::kTextDim, S);
}

void Editor::addLogicNode(const NodeDef& def) {
    const float S = s(), z = kZooms[logicZoom_] * S;
    LogicGraph& graph = project_.mode.graph;
    std::string param;
    const bool usesVariable = def.kind == NodeKind::GetVariable || def.kind == NodeKind::SetVariable ||
                              def.kind == NodeKind::ChangeVariable;
    if (usesVariable) {
        if (graph.variables.empty()) {
            status_ = "Erst unten links eine Variable anlegen";
            statusUntil_ = time_ + 3;
            return;
        }
        param = graph.variables[(size_t)std::clamp(variableSelected_, 0, (int)graph.variables.size() - 1)].name;
    }
    // In die Mitte des sichtbaren Ausschnitts, jeder weitere etwas versetzt
    const float viewW = ((float)window_.clientWidth() - (leftW_ + rightW_) * S) / z,
                viewH = ((float)window_.clientHeight() - (kToolbarH + kStatusH) * S) / z;
    const float shift = (float)(graph.nodes.size() % 6) * 20;
    logicSelected_ = graph.add(def.key, std::round((logicX_ + viewW * 0.4f + shift) / kGridStep) * kGridStep,
                               std::round((logicY_ + viewH * 0.35f + shift) / kGridStep) * kGridStep, param);
    variableSelected_ = -1;
    projectChanged();
}

// Links: Knotenliste (mit Suche) und darunter die Variablen des Spielmodus
void Editor::drawLogicPalette(float x, float y, float w, float h) {
    const float S = s(), rowH = 19 * S;
    LogicGraph& graph = project_.mode.graph;
    const Input& in = window_.input();
    overlay_.rect(x, y, w, h, kEditorPanel);
    overlay_.rect(x + w - std::max(1.0f, S), y, std::max(1.0f, S), h, UiColor::kPanelBorder);
    overlay_.text(x + kPad * S, y + 6 * S, "Knoten", UiColor::kAccent, S, true, FontStyle::Bold);
    ui_.textField("Suche", nodeSearch_, 24, x + kPad * S, y + 28 * S, w - 2 * kPad * S, kRowH * S, 50 * S);

    const float variablesH = std::min(h * 0.34f, 240 * S);
    const float listTop = y + 28 * S + (kRowH + 6) * S, listBottom = y + h - variablesH - 6 * S;
    // Zeilen: Überschrift je Kategorie, darunter ihre Knoten
    struct Row {
        const NodeDef* def;
        const char*    heading;
    };
    std::vector<Row> rows;
    const char* category = "";
    for (const NodeDef& def : nodeCatalog()) {
        if (!containsIgnoreCase(def.name, nodeSearch_) && !containsIgnoreCase(def.category, nodeSearch_)) continue;
        if (std::string_view(category) != def.category) rows.push_back({nullptr, category = def.category});
        rows.push_back({&def, nullptr});
    }
    const bool overList = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= listTop && in.mouseY() < listBottom;
    if (overList && in.wheel() != 0) paletteScroll_ -= in.wheel() * rowH * 3;
    paletteScroll_ = std::clamp(paletteScroll_, 0.0f, std::max(0.0f, (float)rows.size() * rowH - (listBottom - listTop)));
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = listTop + (float)i * rowH - paletteScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        if (rows[i].heading) {
            overlay_.rect(x + kPad * S, ry + rowH - 3 * S, 4 * S, 2 * S, categoryColor(rows[i].heading));
            overlay_.text(x + kPad * S + 8 * S, ry + 1 * S, rows[i].heading, UiColor::kTextDim, S * 0.9f, true, FontStyle::Bold);
            continue;
        }
        const bool hot = overList && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (hot) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, 0xFFE6B414);
        overlay_.text(x + kPad * S + 14 * S, ry + 1 * S, rows[i].def->name, hot ? UiColor::kAccent : UiColor::kText, S);
        if (hot && in.wasMouseClicked()) {
            ui_.focus(-1);
            addLogicNode(*rows[i].def);
        }
    }

    // Variablen
    float vy = y + h - variablesH;
    overlay_.rect(x, vy, w, std::max(1.0f, S), UiColor::kPanelBorder);
    vy += 6 * S;
    overlay_.text(x + kPad * S, vy, "Variablen", UiColor::kAccent, S, true, FontStyle::Bold);
    if (ui_.button("+ Variable", x + w - 100 * S - kPad * S, vy - 2 * S, 100 * S, 20 * S)) {
        std::string name;
        for (int n = (int)graph.variables.size() + 1; name.empty() || graph.variable(name); ++n) name = std::format("Variable {}", n);
        graph.variables.push_back({.name = name});
        variableSelected_ = (int)graph.variables.size() - 1;
        logicSelected_ = 0;
        projectChanged();
    }
    vy += 24 * S;
    for (size_t i = 0; i < graph.variables.size() && vy + rowH < y + h; ++i, vy += rowH) {
        const LogicVariable& v = graph.variables[i];
        const bool selected = (int)i == variableSelected_;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w - 2 * S && in.mouseY() >= vy && in.mouseY() < vy + rowH;
        if (selected) overlay_.rect(x + 2 * S, vy, w - 4 * S, rowH, 0x3A2A18F0);
        else if (hot) overlay_.rect(x + 2 * S, vy, w - 4 * S, rowH, 0xFFE6B414);
        overlay_.rect(x + kPad * S, vy + 6 * S, 7 * S, 7 * S, pinColor(v.type));
        overlay_.text(x + kPad * S + 14 * S, vy + 1 * S, std::format("{} = {}", v.name, numberText(v.value)),
                      selected ? UiColor::kAccent : UiColor::kText, S);
        if (hot && in.wasMouseClicked()) {
            variableSelected_ = (int)i;
            logicSelected_ = 0;
            ui_.focus(-1);
            editLabel_.clear();
        }
    }
}

// Rechts: der gewählte Knoten (feste Werte seiner Eingänge), die gewählte Variable oder der Spielmodus mit seinen Phasen
void Editor::drawLogicInspector(float x0, float y0, float w0, float h0) {
    const float S = s();
    LogicGraph& graph = project_.mode.graph;
    overlay_.rect(x0, y0, w0, h0, kEditorPanel);
    overlay_.rect(x0, y0, std::max(1.0f, S), h0, UiColor::kPanelBorder);
    const float x = x0 + kPad * S, w = w0 - 2 * kPad * S, rowH = kRowH * S, gap = 6 * S, labelW = 96 * S;
    float y = y0 + 6 * S;
    auto heading = [&](std::string_view text) {
        overlay_.text(x, y, text, UiColor::kAccent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    // Auswahl aus einer Liste von Namen (Pfeile); empty: erste Stufe "leer" mit diesem Text
    auto pick = [&](const char* label, std::string& value, const std::vector<std::string>& names, const char* empty) {
        std::vector<std::string> options;
        if (empty) options.emplace_back();
        options.insert(options.end(), names.begin(), names.end());
        if (options.empty()) return false;
        const auto it = std::find(options.begin(), options.end(), value);
        const int at = it == options.end() ? -1 : (int)(it - options.begin());
        const std::string shown = at < 0 ? (value.empty() ? "?" : value + " ?") : value.empty() ? empty : value;
        const int step = ui_.choice(label, shown, x, y, w, rowH, std::max(at, 0), (int)options.size());
        y += rowH + gap;
        if (step == 0) return false;
        value = options[(size_t)std::clamp(at + step, 0, (int)options.size() - 1)];
        return true;
    };

    if (LogicNode* node = graph.find(logicSelected_)) {
        const NodeDef* def = findNodeDef(node->type);
        if (!def) return;
        heading(def->name);
        overlay_.text(x, y, std::format("{}  ·  Knoten {}", def->category, node->id), UiColor::kTextDim, S * 0.9f);
        y += 20 * S;
        if (def->help[0]) y += wrappedText(overlay_, x, y, w, def->help, UiColor::kTextDim, S * 0.9f) + gap;
        const bool usesVariable = def->kind == NodeKind::GetVariable || def->kind == NodeKind::SetVariable ||
                                  def->kind == NodeKind::ChangeVariable;
        if (usesVariable) {
            std::vector<std::string> names;
            for (const LogicVariable& v : graph.variables) names.push_back(v.name);
            if (pick("Variable", node->param, names, nullptr)) {
                // andere Art: Verbindungen an diesem Knoten passen evtl. nicht mehr – der Übersetzer meldet es
                projectChanged();
            }
        }
        const std::vector<PinDef> pins = graph.inputs(*node);
        node->values.resize(pins.size());
        const LogicContext context = project_.context();
        const bool filter = def->kind == NodeKind::Event;
        for (size_t i = 0; i < pins.size(); ++i) {
            const PinDef& pin = pins[i];
            PinValue& value = node->values[i];
            if (graph.inputLink(node->id, (uint8_t)i)) {
                overlay_.text(x, y + 4 * S, std::format("{}: verbunden", pin.name), UiColor::kTextDim, S);
                y += rowH + gap;
            } else if (pinNeedsLink(pin.type)) {
                overlay_.text(x, y + 4 * S, std::format("{}: verbinden ({})", pin.name, pinTypeName(pin.type)), UiColor::kError, S);
                y += rowH + gap;
            } else if (pin.type == PinType::Number) {
                float number = (float)value.number;
                if (numberField(pin.name, number, x, y, w, rowH, 120)) {
                    value.number = number;
                    projectChanged();
                }
                y += rowH + gap;
            } else if (pin.type == PinType::Bool) {
                if (ui_.checkbox(pin.name, value.number != 0, x, y, w, rowH)) {
                    value.number = value.number != 0 ? 0 : 1;
                    projectChanged();
                }
                y += rowH + gap;
            } else if (pin.type == PinType::Text) {
                const std::string before = value.text;
                ui_.textField(pin.name, value.text, 90, x, y, w, rowH, labelW);
                if (value.text != before) projectChanged();
                y += rowH + gap;
            } else {
                std::vector<std::string> names = pin.type == PinType::Phase ? context.phases : context.templates;
                if (pin.type == PinType::Item) {
                    names.clear();
                    for (const auto& item : context.items) names.push_back(item.first);
                }
                if (pick(pin.name, value.text, names, filter ? "(jede)" : nullptr)) projectChanged();
            }
        }
        y += gap;
        if (ui_.button("Verdoppeln (Strg+D)", x, y, w, rowH)) duplicateLogicNode();
        y += rowH + gap;
        if (ui_.button("Löschen (Entf)", x, y, w, rowH)) {
            graph.remove(logicSelected_);
            logicSelected_ = 0;
            projectChanged();
        }
        return;
    }

    if (variableSelected_ >= 0 && (size_t)variableSelected_ < graph.variables.size()) {
        LogicVariable& v = graph.variables[(size_t)variableSelected_];
        heading("Variable");
        const std::string before = v.name;
        ui_.textField("Name", v.name, 32, x, y, w, rowH, labelW);
        if (v.name != before) { // Knoten, die sie benutzen, ziehen mit
            for (LogicNode& n : graph.nodes)
                if (n.param == before && findNodeDef(n.type) && findNodeDef(n.type)->category == std::string_view("Variablen"))
                    n.param = v.name;
            projectChanged();
        }
        y += rowH + gap;
        if (ui_.choice("Art", pinTypeName(v.type), x, y, w, rowH, v.type == PinType::Bool, 2) != 0) {
            v.type = v.type == PinType::Bool ? PinType::Number : PinType::Bool;
            projectChanged();
        }
        y += rowH + gap;
        if (v.type == PinType::Bool) {
            if (ui_.checkbox("Startwert", v.value != 0, x, y, w, rowH)) {
                v.value = v.value != 0 ? 0 : 1;
                projectChanged();
            }
        } else {
            float number = (float)v.value;
            if (numberField("Startwert", number, x, y, w, rowH)) {
                v.value = number;
                projectChanged();
            }
        }
        y += rowH + gap;
        if (ui_.checkbox("Mit der Partie speichern", v.saved, x, y, w, rowH)) {
            v.saved = !v.saved;
            projectChanged();
        }
        y += rowH + gap;
        static const char* kShow[] = {"nicht", "als Runde", "als Rundenzahl"};
        if (const int step = ui_.choice("Im HUD", kShow[(int)v.show], x, y, w, rowH, (int)v.show, 3)) {
            v.show = (LogicVariable::Show)std::clamp((int)v.show + step, 0, 2);
            projectChanged();
        }
        y += rowH + 2 * gap;
        const float third = (w - 2 * gap) / 3;
        const char* kNodes[] = {"variable.lesen", "variable.setzen", "variable.aendern"};
        const char* kLabels[] = {"Lesen", "Setzen", "Ändern"};
        for (int i = 0; i < 3; ++i)
            if (ui_.button(kLabels[i], x + (float)i * (third + gap), y, third, rowH))
                if (const NodeDef* def = findNodeDef(kNodes[i])) {
                    const int keep = variableSelected_;
                    addLogicNode(*def);
                    variableSelected_ = keep;
                    logicSelected_ = 0;
                }
        y += rowH + gap;
        if (ui_.button("Variable löschen", x, y, w, rowH)) {
            graph.variables.erase(graph.variables.begin() + variableSelected_);
            variableSelected_ = -1;
            projectChanged();
        }
        return;
    }

    // Nichts gewählt: der Spielmodus
    heading("Spielmodus");
    const std::string modeBefore = project_.mode.name;
    ui_.textField("Name", project_.mode.name, 32, x, y, w, rowH, labelW);
    if (project_.mode.name != modeBefore) projectDirty_ = true;
    y += rowH + 2 * gap;
    // Karte: eine Szene aus dem Bereich "Szene" – der Server baut daraus die Welt der Partie
    heading("Karte");
    if (time_ - mapChoicesAt_ > 2.0) {
        mapChoices_ = listScenes();
        mapChoicesAt_ = time_;
    }
    if (pick("Szene", project_.map, mapChoices_, "Tal aus Seed")) projectDirty_ = true;
    if (scene_ && !changed_ && project_.map != scene_->name &&
        std::find(mapChoices_.begin(), mapChoices_.end(), scene_->name) != mapChoices_.end()) {
        if (ui_.button(std::format("Geöffnete Szene nehmen ({})", scene_->name), x, y, w, rowH)) {
            project_.map = scene_->name;
            projectDirty_ = true;
        }
        y += rowH + gap;
    }
    y += wrappedText(overlay_, x, y, w,
                     project_.map.empty()
                         ? "Ohne Karte spielt die Partie im Tal der Welt (Seed und Einstellungen unter \"Neue Welt\")."
                         : "Die Partie spielt auf dieser Szene: Gelände, Bäume, Sammelstellen und Bauteile wie gesetzt; "
                           "Nexus, Spawnpunkte und Gegnerdörfer (Runde 1 das erste, dann reihum) geben die Orte vor.",
                     UiColor::kTextDim, S * 0.9f) + 2 * gap;
    // Spielart: frei in 3D (Verteidigung) oder Jump-and-Run in Seitenansicht mit eigenen Regeln für die Bewegung
    heading("Spielart");
    {
        const int at = project_.play.sideView ? 1 : 0;
        if (const int step = ui_.choice("Ansicht", at ? "Seite" : "Frei (3D)", x, y, w, rowH, at, 2)) {
            project_.play.sideView = std::clamp(at + step, 0, 1) == 1;
            projectDirty_ = true;
        }
        y += rowH + gap;
        if (project_.play.sideView) {
            if (ui_.button(sideRulesOpen_ ? "Regeln schließen" : "Regeln der Bewegung ...", x, y, w, rowH))
                sideRulesOpen_ = !sideRulesOpen_;
            y += rowH + gap;
        }
        if (project_.play.sideView && sideRulesOpen_) {
            // Die Regeln brauchen den Platz: Phasen und Variablen stehen wieder da, wenn man sie schließt
            for (const SideField& field : sideFields()) {
                float value = project_.play.side.*field.member;
                const std::string label = field.unit[0] ? std::format("{} ({})", field.name, field.unit) : std::string(field.name);
                if (numberField(label.c_str(), value, x, y, w, rowH, 150)) {
                    project_.play.side.*field.member = std::clamp(value, field.min, field.max);
                    projectDirty_ = true;
                }
                const Input& in = window_.input();
                if (in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH) {
                    status_ = field.help; // Erklärung oben in der Leiste
                    statusUntil_ = time_ + 0.2;
                }
                y += rowH + 4 * S;
            }
            y += wrappedText(overlay_, x, y, w,
                             "Sprunghöhe und Sprungdauer ergeben Schwerkraft und Absprungtempo. Blöcke sind 2 m groß: "
                             "3,1 m Sprunghöhe schafft eine Stufe, nicht zwei.",
                             UiColor::kTextDim, S * 0.9f);
            return;
        }
        y += wrappedText(overlay_, x, y, w,
                         project_.play.sideView
                             ? "Jump-and-Run wie in 2D-Spielen: laufen und springen in einer Ebene, Kamera von der Seite. "
                               "Das Level baut man in der Szene aus Blöcken (Reiter Sprunglauf); Gegner laufen Streife, "
                               "der Nexus ist das Ziel."
                             : "Die Figuren bewegen sich frei, man sieht aus ihren Augen.",
                         UiColor::kTextDim, S * 0.9f) + 2 * gap;
    }
    heading("Phasen");
    y += wrappedText(overlay_, x, y, w, "Die Art bestimmt, was in der Phase erlaubt ist und wie das HUD sie zeigt.",
                     UiColor::kTextDim, S * 0.9f) + gap;
    static constexpr DefensePhase kKinds[] = {DefensePhase::Setup, DefensePhase::Prepare, DefensePhase::Attack,
                                              DefensePhase::Won, DefensePhase::Lost};
    int removePhase = -1;
    for (size_t i = 0; i < project_.mode.phases.size(); ++i) {
        ModePhase& phase = project_.mode.phases[i];
        const std::string before = phase.name;
        ui_.textField(std::format("Phase {}", i + 1), phase.name, 24, x, y, w - 28 * S, rowH, 60 * S);
        if (phase.name != before) {
            renameReferences(PinType::Phase, before, phase.name);
            projectChanged();
        }
        if (ui_.button("x", x + w - 24 * S, y, 24 * S, rowH)) removePhase = (int)i;
        y += rowH + 2 * S;
        if (const int step = ui_.choice("Art", phaseKindName(phase.kind), x, y, w, rowH, (int)phase.kind, 5)) {
            phase.kind = kKinds[std::clamp((int)phase.kind + step, 0, 4)];
            projectChanged();
        }
        y += rowH + gap;
    }
    if (removePhase >= 0 && project_.mode.phases.size() > 1) {
        project_.mode.phases.erase(project_.mode.phases.begin() + removePhase);
        projectChanged();
    }
    if (project_.mode.phases.size() < 12 && ui_.button("+ Phase", x, y, w, rowH)) {
        project_.mode.phases.push_back({std::format("Phase {}", project_.mode.phases.size() + 1), DefensePhase::Prepare});
        projectChanged();
    }
}

// Unten: Ergebnis der Übersetzung; ein Fehler springt beim Anklicken zu seinem Knoten
void Editor::drawLogicStatus(float x, float y, float w, float h) {
    const float S = s();
    overlay_.rect(x, y, w, h, kEditorPanel);
    overlay_.rect(x, y, w, std::max(1.0f, S), UiColor::kPanelBorder);
    const Input& in = window_.input();
    if (logicErrors_.empty()) {
        overlay_.text(x + kPad * S, y + 8 * S,
                      std::format("Logik in Ordnung: {} Knoten -> {} Wörter Bytecode, {} Regeln. Im Spiel läuft nur dieser "
                                  "Bytecode, und nur wenn ein Ereignis eintritt.",
                                  project_.mode.graph.nodes.size(), logicProgram_.code.size(), logicProgram_.entries.size()),
                      UiColor::kOk, S);
        overlay_.text(x + kPad * S, y + 30 * S,
                      "Ziehen: Anschluss zu Anschluss verbindet  ·  Rechtsklick auf Anschluss trennt  ·  Mausrad: Maßstab  ·  F5: spielen",
                      UiColor::kTextDim, S * 0.9f);
        return;
    }
    const float rowH = 18 * S;
    overlay_.text(x + kPad * S, y + 4 * S, std::format("{} Fehler in der Logik - so läuft das Projekt nicht:", logicErrors_.size()),
                  UiColor::kError, S, true, FontStyle::Bold);
    for (size_t i = 0; i < logicErrors_.size() && i < 2; ++i) {
        const LogicError& e = logicErrors_[i];
        const float ry = y + 22 * S + (float)i * rowH;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (hot) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, 0xFFE6B414);
        overlay_.text(x + kPad * S, ry, e.node ? std::format("Knoten {}: {}", e.node, e.text) : e.text, UiColor::kText, S);
        if (hot && in.wasMouseClicked() && e.node) {
            if (const LogicNode* node = project_.mode.graph.find(e.node)) {
                logicSelected_ = e.node;
                logicX_ = node->x - 200;
                logicY_ = node->y - 150;
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Vorlagen
// ---------------------------------------------------------------------------------------------------------------------
void Editor::drawTemplatesWorkspace() {
    const float S = s(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    const float y0 = std::round(kToolbarH * S), listW = std::round(leftW_ * S), rowH = kRowH * S, gap = 6 * S;
    const Input& in = window_.input();
    if (!ui_.typing()) {
        if (in.isKeyHeld(VK_CONTROL) && in.wasKeyPressed('S')) saveProject();
        if (in.wasKeyPressed(VK_F1 + 4)) playProject();
    }
    // Aufteilung rechts der Liste: links die Werte, daneben (wenn Platz ist) Vorschau und Aussehen. Die Vorschau
    // zeichnet der Renderer – dort bleibt die Fläche der Oberfläche frei
    const float x = listW + 24 * S, fieldW = 320 * S;
    const float lookX = x + fieldW + 84 * S, lookW = std::min(W - lookX - 16 * S, 420 * S);
    const bool chosen = templateSelected_ >= 0 && (size_t)templateSelected_ < project_.templates.size();
    const BaseTypeDef* type = chosen ? findBaseType(project_.templates[(size_t)templateSelected_].base) : nullptr;
    int lookRows = 0;
    if (type)
        for (const PropertyDef& d : type->properties) lookRows += d.look ? 1 : 0;
    const bool twoColumns = lookRows > 0 && lookW >= 250 * S;
    previewW_ = previewH_ = 0;
    if (twoColumns) {
        previewX_ = std::round(lookX);
        previewY_ = std::round(y0 + 16 * S);
        previewW_ = std::round(lookW);
        previewH_ = std::round(std::clamp(H - previewY_ - (float)(lookRows + 2) * (rowH + gap) - 60 * S, 120 * S, lookW * 1.15f));
    }
    if (previewW_ > 0) { // Grund um die Vorschau herum
        overlay_.rect(0, y0, previewX_, H - y0, kCanvas);
        overlay_.rect(previewX_ + previewW_, y0, W - previewX_ - previewW_, H - y0, kCanvas);
        overlay_.rect(previewX_, y0, previewW_, previewY_ - y0, kCanvas);
        overlay_.rect(previewX_, previewY_ + previewH_, previewW_, H - previewY_ - previewH_, kCanvas);
        const float b = std::max(1.0f, S); // Rahmen
        overlay_.rect(previewX_ - b, previewY_ - b, previewW_ + 2 * b, b, UiColor::kPanelBorder);
        overlay_.rect(previewX_ - b, previewY_ + previewH_, previewW_ + 2 * b, b, UiColor::kPanelBorder);
        overlay_.rect(previewX_ - b, previewY_, b, previewH_, UiColor::kPanelBorder);
        overlay_.rect(previewX_ + previewW_, previewY_, b, previewH_, UiColor::kPanelBorder);
    } else {
        overlay_.rect(0, y0, W, H - y0, kCanvas);
    }
    overlay_.rect(0, y0, listW, H - y0, kEditorPanel);
    overlay_.rect(listW - std::max(1.0f, S), y0, std::max(1.0f, S), H - y0, UiColor::kPanelBorder);

    // Links: Projekt und Liste der Vorlagen
    float y = y0 + 6 * S;
    overlay_.text(kPad * S, y, "Projekt", UiColor::kAccent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::string nameBefore = project_.name;
    ui_.textField("Name", project_.name, 32, kPad * S, y, listW - 2 * kPad * S, rowH, 50 * S);
    if (project_.name != nameBefore) projectDirty_ = true;
    y += rowH + 2 * gap;
    overlay_.text(kPad * S, y, "Vorlagen", UiColor::kAccent, S, true, FontStyle::Bold);
    y += 24 * S;
    for (size_t i = 0; i < project_.templates.size(); ++i, y += 22 * S) {
        const bool selected = (int)i == templateSelected_;
        const bool hot = in.mouseX() >= 0 && in.mouseX() < listW - 2 * S && in.mouseY() >= y && in.mouseY() < y + 22 * S;
        if (selected) overlay_.rect(2 * S, y, listW - 4 * S, 22 * S, 0x3A2A18F0);
        else if (hot) overlay_.rect(2 * S, y, listW - 4 * S, 22 * S, 0xFFE6B414);
        const BaseTypeDef* itemType = findBaseType(project_.templates[i].base);
        overlay_.text(kPad * S, y + 3 * S, project_.templates[i].name, selected ? UiColor::kAccent : UiColor::kText, S);
        const std::string kind = itemType ? itemType->name : "?";
        overlay_.text(listW - kPad * S - Overlay::textWidth(kind, S * 0.9f), y + 4 * S, kind, UiColor::kTextDim, S * 0.9f);
        if (hot && in.wasMouseClicked()) {
            templateSelected_ = (int)i;
            ui_.focus(-1);
            editLabel_.clear();
        }
    }
    y += gap;
    if (ui_.button("+ Gegner", kPad * S, y, listW - 2 * kPad * S, rowH)) {
        std::string name;
        for (int n = (int)project_.templates.size() + 1; name.empty() || project_.templateIndex(name) >= 0; ++n)
            name = std::format("Gegner {}", n);
        project_.templates.push_back({.name = name, .base = "gegner"});
        project_.templates.back().fillDefaults();
        templateSelected_ = (int)project_.templates.size() - 1;
        projectChanged();
    }

    // Rechts: Eigenschaften der gewählten Vorlage
    if (!chosen) return;
    AssetTemplate& t = project_.templates[(size_t)templateSelected_];
    y = y0 + 16 * S;
    overlay_.text(x, y, std::format("Vorlage ({})", type ? type->name : t.base), UiColor::kAccent, 1.2f * S, true, FontStyle::Bold);
    y += 32 * S;
    const std::string before = t.name;
    ui_.textField("Name", t.name, 32, x, y, fieldW, rowH, 150 * S);
    if (t.name != before) { // Knoten, die sie nennen, ziehen mit
        renameReferences(PinType::Template, before, t.name);
        projectChanged();
    }
    y += rowH + 2 * gap;
    overlay_.text(x, y, "Eigenschaften des Grundtyps (benutzt die Engine)", UiColor::kText, S, true, FontStyle::Bold);
    y += 24 * S;
    auto defOf = [&](const TemplateProperty& p) -> const PropertyDef* {
        if (type)
            for (const PropertyDef& d : type->properties)
                if (p.name == d.name) return &d;
        return nullptr;
    };
    // Zahl mit Einheit dahinter; die Erklärung erscheint, wenn die Maus auf der Zeile steht (unten gezeichnet)
    const PropertyDef* hint = nullptr;
    float hintX = 0, hintY = 0;
    auto numberRow = [&](TemplateProperty& p, const PropertyDef* def, float rx, float ry, float rw, float labelUnits) {
        float number = (float)p.value;
        // Beschriftung eindeutig je Vorlage und Eigenschaft (numberField merkt sich das Feld über sie)
        if (numberField(p.name.c_str(), number, rx, ry, rw, rowH, labelUnits)) {
            p.value = def ? std::clamp((double)number, def->min, def->max) : (double)number;
            projectChanged();
        }
        if (def && def->unit[0]) overlay_.text(rx + rw + 8 * S, ry + 4 * S, def->unit, UiColor::kTextDim, S * 0.9f);
        if (def && in.mouseX() >= rx && in.mouseX() < rx + rw && in.mouseY() >= ry && in.mouseY() < ry + rowH) {
            hint = def;
            hintX = rx;
            hintY = ry + rowH + 2 * S;
        }
    };
    int removeProperty = -1;
    bool own = false;
    for (size_t i = 0; i < t.properties.size(); ++i) {
        TemplateProperty& p = t.properties[i];
        const PropertyDef* def = defOf(p);
        if (def && def->look && twoColumns) continue; // steht neben der Vorschau
        if (!def && !own) { // ab hier die eigenen
            own = true;
            y += gap;
            overlay_.text(x, y, "Eigene Eigenschaften (liest die Logik: Knoten \"Eigenschaft der Vorlage\")", UiColor::kText, S, true,
                          FontStyle::Bold);
            y += 24 * S;
        }
        numberRow(p, def, x, y, fieldW, 150);
        if (!def && ui_.button("x", x + fieldW + 8 * S, y, 24 * S, rowH)) removeProperty = (int)i;
        y += rowH + gap;
    }
    if (removeProperty >= 0) {
        t.properties.erase(t.properties.begin() + removeProperty);
        projectChanged();
    }
    if (!own) {
        y += gap;
        overlay_.text(x, y, "Eigene Eigenschaften (liest die Logik: Knoten \"Eigenschaft der Vorlage\")", UiColor::kText, S, true,
                      FontStyle::Bold);
        y += 24 * S;
    }
    ui_.textField("Neu", newProperty_, 24, x, y, fieldW - 118 * S, rowH, 150 * S);
    if (ui_.button("Hinzufügen", x + fieldW - 110 * S, y, 110 * S, rowH) && !newProperty_.empty() && !t.find(newProperty_)) {
        t.set(newProperty_, 0);
        newProperty_.clear();
        projectChanged();
    }
    y += rowH + 3 * gap;
    if (project_.templates.size() > 1 && ui_.button("Vorlage löschen", x, y, 160 * S, rowH)) {
        project_.templates.erase(project_.templates.begin() + templateSelected_);
        templateSelected_ = std::max(0, templateSelected_ - 1);
        projectChanged(); // Knoten, die sie nennen, zeigen jetzt einen Fehler
        return;
    }

    // Daneben: Vorschau (zeichnet der Renderer, siehe run) und die Eigenschaften fürs Aussehen
    if (twoColumns) {
        float ly = previewY_ + previewH_ + 2 * gap;
        overlay_.text(lookX, ly, "Aussehen", UiColor::kText, S, true, FontStyle::Bold);
        ly += 24 * S;
        // Farben, die zum Stil passen (kräftig, nicht grell) – ein Klick übernimmt sie
        static constexpr uint32_t kSwatches[] = {0x4A3626, 0x2B2B30, 0x6B5A4A, 0x7A2E22, 0x4E6A2A, 0x2E4A5A, 0x8A7A3A,
                                                 0xC9C2B0, 0x5A3A6A, 0xF2B83E, 0x6FD8E8, 0xE0483A};
        const float labelW = 110 * S, hexW = labelW + 78 * S;
        for (TemplateProperty& p : t.properties) {
            const PropertyDef* def = defOf(p);
            if (!def || !def->look) continue;
            if (def->kind == PropertyKind::Model) {
                // Eigenes Modell: eine der .glb-Dateien im Ordner "modelle" des Projekts (leer = das Waldwesen)
                const std::filesystem::path dir = projectDirFor(project_.name) / "modelle";
                if (time_ - modelChoicesAt_ > 2.0) {
                    modelChoicesAt_ = time_;
                    modelChoices_.clear();
                    std::error_code ec;
                    for (const std::filesystem::directory_entry& d : std::filesystem::directory_iterator(dir, ec))
                        if (const std::string name = utf8Of(d.path().filename()); d.is_regular_file() && isModelFileName(name))
                            modelChoices_.push_back(name);
                    std::sort(modelChoices_.begin(), modelChoices_.end());
                }
                std::vector<std::string> options{std::string()};
                options.insert(options.end(), modelChoices_.begin(), modelChoices_.end());
                const auto it = std::find(options.begin(), options.end(), p.text);
                const int at = it == options.end() ? -1 : (int)(it - options.begin());
                const std::string shown = p.text.empty() ? "Waldwesen" : at < 0 ? p.text + " ?" : p.text;
                if (const int step = ui_.choice("Modell", shown, lookX, ly, std::min(lookW, 330 * S), rowH, std::max(at, 0),
                                                (int)options.size())) {
                    p.text = options[(size_t)std::clamp(at + step, 0, (int)options.size() - 1)];
                    projectChanged();
                    reloadProjectModels();
                }
                ly += rowH + gap;
                if (modelChoices_.empty() || (!p.text.empty() && projectModelIndex(p.text) < 0)) {
                    // Wohin die Dateien gehören (der Pfad auf eigener Zeile: er lässt sich nicht umbrechen)
                    const bool missing = !p.text.empty();
                    ly += wrappedText(overlay_, lookX, ly, lookW,
                                      missing ? std::format("{} lässt sich nicht laden. Liegt die Datei in diesem Ordner?", p.text)
                                              : std::string("Eigene Modelle: .glb aus Blender (glTF Binary, 1 = 1 m, Fußpunkt im "
                                                            "Ursprung, vorn = -Y in Blender) in diesen Ordner legen:"),
                                      missing ? UiColor::kError : UiColor::kTextDim, S * 0.9f);
                    overlay_.text(lookX, ly, utf8Of(dir), UiColor::kText, S * 0.8f);
                    ly += 18 * S + gap;
                } else if (!p.text.empty())
                    ly += wrappedText(overlay_, lookX, ly, lookW,
                                      "Das Modell bewegt sich als Ganzes (ohne Skelett); Breite, Geweih und Farben gelten "
                                      "nur für das Waldwesen.", UiColor::kTextDim, S * 0.9f) + gap;
                continue;
            }
            if (def->kind != PropertyKind::Color) {
                numberRow(p, def, lookX, ly, std::min(lookW, 230 * S), 110);
                ly += rowH + gap;
                continue;
            }
            // Farbe: "#RRGGBB" als Textfeld (getippt wird in editText_ wie bei numberField), Farbfeld, Vorschläge
            const uint32_t rgb = (uint32_t)std::clamp(p.value, 0.0, 16777215.0);
            const bool editing = editLabel_ == p.name;
            std::string text = editing ? editText_ : colorText(rgb);
            const std::string shown = text;
            const bool enter = ui_.textField(p.name, text, 7, lookX, ly, hexW, rowH, labelW);
            if (text != shown) {
                editLabel_ = p.name;
                editText_ = text;
            }
            if (editLabel_ == p.name && (enter || (!ui_.typing() && editing))) {
                double parsed = 0;
                const std::string typed = editText_.starts_with('#') ? editText_ : "#" + editText_;
                editLabel_.clear();
                if (parseNumberText(typed, parsed) && parsed != p.value) {
                    p.value = parsed;
                    projectChanged();
                }
            }
            float sx = lookX + hexW + 6 * S;
            overlay_.rect(sx, ly, rowH, rowH, UiColor::kPanelBorder);
            overlay_.rect(sx + S, ly + S, rowH - 2 * S, rowH - 2 * S, (rgb << 8) | 0xFF);
            sx += rowH + 10 * S;
            const float cell = 16 * S;
            for (uint32_t swatch : kSwatches) {
                if (sx + cell > lookX + lookW) break;
                const float cy = ly + (rowH - cell) * 0.5f;
                const bool hot = in.mouseX() >= sx && in.mouseX() < sx + cell && in.mouseY() >= cy && in.mouseY() < cy + cell;
                if (hot) overlay_.rect(sx - S, cy - S, cell + 2 * S, cell + 2 * S, UiColor::kAccent);
                overlay_.rect(sx, cy, cell, cell, (swatch << 8) | 0xFF);
                if (hot && in.wasMouseClicked() && swatch != rgb) {
                    p.value = swatch;
                    editLabel_.clear();
                    projectChanged();
                }
                sx += cell + 3 * S;
            }
            if (in.mouseX() >= lookX && in.mouseX() < lookX + hexW && in.mouseY() >= ly && in.mouseY() < ly + rowH) {
                hint = def;
                hintX = lookX;
                hintY = ly + rowH + 2 * S;
            }
            ly += rowH + gap;
        }

        // Modell der Vorschau: geht ein paar Schritte, holt aus und schlägt zu – so sieht man es in Bewegung
        MonsterDef look = Project::monsterDefsOf({&t, 1}).front();
        look.style.modelIndex = look.style.model.empty() ? -1 : projectModelIndex(look.style.model);
        MonsterPose pose;
        pose.style = look.style;
        pose.time = (float)time_;
        const float cycle = std::fmod((float)time_, 6.5f);
        pose.move = cycle < 3.6f ? 1.0f : 0.0f;
        pose.walk = cycle * 4.2f;
        pose.attack = cycle >= 4.2f && cycle < 4.2f + kMonsterAttackSeconds ? cycle - 4.2f : -1.0f;
        previewMesh_ = {};
        previewModels_.clear();
        if (pose.style.modelIndex >= 0) previewModels_.push_back(monsterModelInstance(pose));
        else appendMonsterModel(previewMesh_, pose);
        // Kamera kreist langsam; Abstand so, dass auch breite und große Gegner ins Bild passen
        const float size = look.style.scale;
        const float reach = std::max(1.0f, 0.6f + 0.4f * look.style.width) * std::max(1.0f, 0.8f + 0.2f * look.style.antlers);
        const float angle = 0.5f + (float)time_ * 0.25f, distance = 4.3f * size * reach * std::max(1.0f, previewH_ / previewW_);
        const Vec3 target{0, 1.15f * size, 0};
        previewCamera_ = {};
        previewCamera_.position = target + Vec3{std::sin(angle) * distance, 0.5f * size, -std::cos(angle) * distance};
        const Vec3 dir = target - previewCamera_.position;
        previewCamera_.yaw = std::atan2(dir.x, -dir.z);
        previewCamera_.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
        previewCamera_.fovYDegrees = 35.0f;
    }

    // Erklärung zur Zeile unter der Maus (über allem)
    if (hint && hint->help[0]) {
        const std::string help = std::format("{} ({} bis {})", hint->help, numberText(hint->min), numberText(hint->max));
        const std::string_view shownHelp = hint->kind == PropertyKind::Color ? std::string_view(hint->help) : std::string_view(help);
        const float tw = Overlay::textWidth(shownHelp, S * 0.9f) + 12 * S;
        hintX = std::min(hintX, W - tw - 4 * S);
        overlay_.rect(hintX, hintY, tw, 20 * S, 0x2A2018F8);
        overlay_.text(hintX + 6 * S, hintY + 3 * S, shownHelp, UiColor::kText, S * 0.9f);
    }
}
