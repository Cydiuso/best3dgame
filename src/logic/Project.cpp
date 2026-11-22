#include "logic/Project.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "rules/Equipment.h"

namespace fs = std::filesystem;

namespace {
// Das Beispielprojekt (assets/projekte/verteidigung), von CMake als Zahlenliste eingebettet (cmake/EmbedText.cmake)
const unsigned char kBuiltinProject[] = {
#include "projekt.txt.inc"
};
const unsigned char kBuiltinTemplates[] = {
#include "vorlagen.txt.inc"
};
const unsigned char kBuiltinMode[] = {
#include "modus.txt.inc"
};
// Zweites Beispiel (assets/projekte/sprunglauf): Jump-and-Run in Seitenansicht
const unsigned char kSideProjectText[] = {
#include "sprunglauf-projekt.txt.inc"
};
const unsigned char kSideTemplates[] = {
#include "sprunglauf-vorlagen.txt.inc"
};
const unsigned char kSideMode[] = {
#include "sprunglauf-modus.txt.inc"
};

fs::path    pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

constexpr DefensePhase kPhaseKinds[] = {DefensePhase::Setup, DefensePhase::Prepare, DefensePhase::Attack,
                                        DefensePhase::Won, DefensePhase::Lost};

// Ruft fn(Wörter) je Zeile mit Inhalt; bricht mit Zeilennummer im Fehler ab, wenn fn false liefert
template <typename Fn>
bool forEachLine(std::string_view text, std::string_view file, std::string& error, Fn&& fn) {
    int number = 0;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++number;
        const std::vector<std::string> words = splitLine(line);
        if (words.empty() || words[0].starts_with('#')) continue;
        std::string problem;
        if (!fn(words, problem)) {
            error = std::format("{} Zeile {}: {}", file, number, problem);
            return false;
        }
    }
    return true;
}

bool parseTemplateLines(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error) {
    if (!forEachLine(text, "vorlagen.txt", error, [&](const std::vector<std::string>& w, std::string& problem) {
            if (w[0] == "vorlage" && w.size() >= 3) {
                if (!findBaseType(w[2])) return problem = std::format("unbekannter Grundtyp \"{}\"", w[2]), false;
                if (std::ranges::any_of(templates, [&](const AssetTemplate& t) { return t.name == w[1]; }))
                    return problem = std::format("Vorlage \"{}\" gibt es doppelt", w[1]), false;
                templates.push_back({.name = w[1], .base = w[2]});
                return true;
            }
            double value = 0;
            if (w[0] == "eigenschaft" && w.size() >= 3 && !templates.empty()) {
                // Eigenschaften mit Text (Modell): der Grundtyp sagt, welche das sind
                const BaseTypeDef* type = findBaseType(templates.back().base);
                for (const PropertyDef& def : type->properties)
                    if (def.kind == PropertyKind::Model && w[1] == def.name) {
                        templates.back().setText(w[1], w[2]);
                        return true;
                    }
                if (parseNumberText(w[2], value)) {
                    templates.back().set(w[1], value);
                    return true;
                }
            }
            return problem = "erwartet: vorlage NAME GRUNDTYP bzw. eigenschaft NAME WERT", false;
        }))
        return false;
    for (AssetTemplate& t : templates) t.fillDefaults();
    return true;
}

bool parseProject(std::string_view projectText, std::string_view templatesText, std::string_view modeText, Project& p,
                  std::string& error) {
    if (!forEachLine(projectText, "projekt.txt", error, [&](const std::vector<std::string>& w, std::string&) {
            if (w[0] == "name" && w.size() > 1) p.name = w[1];
            else if (w[0] == "karte" && w.size() > 1) p.map = w[1];
            else parsePlayRulesLine(w, p.play);
            return true; // Unbekanntes überlesen (neuere Version)
        }))
        return false;
    if (!parseTemplateLines(templatesText, p.templates, error)) return false;
    return forEachLine(modeText, "modus.txt", error, [&](const std::vector<std::string>& w, std::string& problem) {
        if (w[0] == "name" && w.size() > 1) {
            p.mode.name = w[1];
            return true;
        }
        if (w[0] == "phase" && w.size() >= 3) {
            for (DefensePhase kind : kPhaseKinds)
                if (w[2] == phaseKindKey(kind)) {
                    p.mode.phases.push_back({w[1], kind});
                    return true;
                }
            return problem = std::format("unbekannte Art \"{}\" einer Phase", w[2]), false;
        }
        return p.mode.graph.parseLine(w, problem);
    });
}

std::string readFile(const fs::path& path, bool& ok) {
    std::ifstream in(path, std::ios::binary);
    ok = (bool)in;
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

bool writeAtomic(const fs::path& path, const std::string& text, std::string& error) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) {
            error = std::format("Kann {} nicht schreiben", utf8Of(tmp));
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) error = std::format("Kann {} nicht ersetzen: {}", utf8Of(path), ec.message());
    return !ec;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Vorlagen
// ---------------------------------------------------------------------------------------------------------------------
std::span<const BaseTypeDef> baseTypes() {
    static const std::vector<BaseTypeDef> types = {
        {"gegner", "Gegner",
         {
             {"Leben", 55, 1, 60000, "", "Lebenspunkte beim Erscheinen"},
             {"Schaden", 7, 0, 10000, "", "je Hieb gegen Spieler; Bauteile bekommen das Anderthalbfache"},
             {"Schaden am Nexus", 3, 0, 1000, "", "je Hieb gegen den Nexus"},
             {"Tempo", 0.45, 0.05, 2, "", "Anteil am Gehtempo der Spieler (1 = 5 m/s)"},
             {"Hiebpause", 2.0, 1.0, 20, "s", "Zeit zwischen zwei Hieben (das Ausholen dauert 0,95 s)"},
             {"Reichweite", 2.0, 0.5, 10, "m", "Abstand der Körpermitten, ab dem er trifft"},
             {"Aufmerksamkeit", 9.0, 0, 200, "m", "Spieler so nah lenken ihn vom Nexus ab"},
             {"Körperradius", 0.45, 0.2, 3, "m", "Kollision und Treffer"},
             {"Höhe", 2.1, 0.5, 10, "m", "für Lebensbalken und Namensschild"},
             // Aussehen (models/MonsterModel, MonsterStyle): rein optisch bis auf die Größe
             {"Größe", 1.0, 0.4, 3.0, "", "Faktor auf das Modell, auch auf Körperradius und Höhe", PropertyKind::Number, true},
             {"Breite", 1.0, 0.6, 1.8, "", "unter 1 schmal und drahtig, darüber massig", PropertyKind::Number, true},
             {"Geweih", 1.0, 0.0, 2.0, "", "0 = keins, 2 = ausladend", PropertyKind::Number, true},
             {"Farbe Körper", 0x4A3626, 0, 0xFFFFFF, "", "Rinde", PropertyKind::Color, true},
             {"Farbe Bewuchs", 0x4E6A2A, 0, 0xFFFFFF, "", "Moos auf Schultern und Kopf, Bart", PropertyKind::Color, true},
             {"Farbe Augen", 0xF2B83E, 0, 0xFFFFFF, "", "Augen und Glut in der Brust (leuchten)", PropertyKind::Color, true},
             {"Modell", 0, 0, 0, "", "eigenes Modell statt des Waldwesens: .glb aus Blender im Ordner \"modelle\" des Projekts",
              PropertyKind::Model, true},
         }},
    };
    return types;
}

const BaseTypeDef* findBaseType(std::string_view key) {
    for (const BaseTypeDef& type : baseTypes())
        if (key == type.key) return &type;
    return nullptr;
}

const TemplateProperty* AssetTemplate::find(std::string_view property) const {
    for (const TemplateProperty& p : properties)
        if (p.name == property) return &p;
    return nullptr;
}

double AssetTemplate::value(std::string_view property, double fallback) const {
    const TemplateProperty* p = find(property);
    return p ? p->value : fallback;
}

void AssetTemplate::set(std::string_view property, double value) {
    for (TemplateProperty& p : properties)
        if (p.name == property) {
            p.value = value;
            return;
        }
    properties.push_back({std::string(property), value});
}

std::string AssetTemplate::text(std::string_view property) const {
    const TemplateProperty* p = find(property);
    return p ? p->text : std::string();
}

void AssetTemplate::setText(std::string_view property, std::string_view text) {
    set(property, value(property));
    for (TemplateProperty& p : properties)
        if (p.name == property) p.text = std::string(text);
}

void AssetTemplate::fillDefaults() {
    const BaseTypeDef* type = findBaseType(base);
    if (!type) return;
    // Eigenschaften des Grundtyps zuerst und in seiner Reihenfolge, danach die eigenen
    std::vector<TemplateProperty> ordered;
    for (const PropertyDef& def : type->properties)
        ordered.push_back({def.name, std::clamp(value(def.name, def.value), def.min, def.max), text(def.name)});
    for (const TemplateProperty& p : properties)
        if (std::none_of(type->properties.begin(), type->properties.end(), [&](const PropertyDef& d) { return p.name == d.name; }))
            ordered.push_back(p);
    properties = std::move(ordered);
}

// ---------------------------------------------------------------------------------------------------------------------
// Spielmodus und Projekt
// ---------------------------------------------------------------------------------------------------------------------
const char* phaseKindKey(DefensePhase kind) {
    switch (kind) {
    case DefensePhase::Setup: return "aufbau";
    case DefensePhase::Prepare: return "vorbereitung";
    case DefensePhase::Attack: return "kampf";
    case DefensePhase::Won: return "gewonnen";
    case DefensePhase::Lost: return "verloren";
    }
    return "aufbau";
}

const char* phaseKindName(DefensePhase kind) {
    switch (kind) {
    case DefensePhase::Setup: return "Aufbau";
    case DefensePhase::Prepare: return "Vorbereitung";
    case DefensePhase::Attack: return "Kampf";
    case DefensePhase::Won: return "Gewonnen";
    case DefensePhase::Lost: return "Verloren";
    }
    return "";
}

Project Project::builtinDefense() {
    Project p;
    std::string error;
    auto text = [](const unsigned char* bytes, size_t size) { // ohne die Null am Ende
        return std::string_view((const char*)bytes, size - 1);
    };
    if (!parseProject(text(kBuiltinProject, sizeof(kBuiltinProject)), text(kBuiltinTemplates, sizeof(kBuiltinTemplates)),
                      text(kBuiltinMode, sizeof(kBuiltinMode)), p, error))
        fatal("Das eingebaute Projekt ist fehlerhaft: {}", error);
    return p;
}

Project Project::builtinSideScroller() {
    Project p;
    std::string error;
    auto text = [](const unsigned char* bytes, size_t size) { return std::string_view((const char*)bytes, size - 1); };
    if (!parseProject(text(kSideProjectText, sizeof(kSideProjectText)), text(kSideTemplates, sizeof(kSideTemplates)),
                      text(kSideMode, sizeof(kSideMode)), p, error))
        fatal("Das eingebaute Projekt Sprunglauf ist fehlerhaft: {}", error);
    return p;
}

Project Project::forName(std::string_view name, std::string& note) {
    const fs::path dir = projectDirFor(name);
    std::error_code ec;
    if (fs::exists(dir / "projekt.txt", ec)) {
        std::string error;
        if (std::optional<Project> p = load(dir, error)) {
            note = std::format("Projekt \"{}\" aus {}", p->name, utf8Of(dir));
            return std::move(*p);
        }
        note = std::format("Projekt \"{}\" lässt sich nicht laden ({}) - es gilt das eingebaute Beispiel", name, error);
    } else if (name == kSideProject) {
        note = "Projekt \"Sprunglauf\" (eingebaut)";
        return builtinSideScroller();
    } else {
        note = name == kDefaultProject ? std::string("Projekt \"Verteidigung\" (eingebaut)")
                                       : std::format("Projekt \"{}\" fehlt - es gilt das eingebaute Beispiel", name);
    }
    return builtinDefense();
}

std::optional<Project> Project::load(const fs::path& dir, std::string& error) {
    bool ok = false;
    const std::string projectText = readFile(dir / "projekt.txt", ok);
    if (!ok) {
        error = std::format("{} fehlt", utf8Of(dir / "projekt.txt"));
        return std::nullopt;
    }
    const std::string templatesText = readFile(dir / "vorlagen.txt", ok);
    const std::string modeText = readFile(dir / "modus.txt", ok);
    Project p;
    if (!parseProject(projectText, templatesText, modeText, p, error)) return std::nullopt;
    return p;
}

std::string Project::templatesText() const {
    std::string text = "# best3dgame Vorlagen: Assets mit Eigenschaften (Grundtyp: gegner)\n";
    for (const AssetTemplate& t : templates) {
        text += std::format("vorlage {} {}\n", quoteText(t.name), t.base);
        const BaseTypeDef* type = findBaseType(t.base);
        for (const TemplateProperty& p : t.properties) {
            PropertyKind kind = PropertyKind::Number; // Farben des Grundtyps als "#RRGGBB", Modelle als Text
            if (type)
                for (const PropertyDef& def : type->properties)
                    if (p.name == def.name) kind = def.kind;
            if (kind == PropertyKind::Model) {
                if (!p.text.empty()) text += std::format("eigenschaft {} {}\n", quoteText(p.name), quoteText(p.text));
                continue;
            }
            text += std::format("eigenschaft {} {}\n", quoteText(p.name),
                                kind == PropertyKind::Color ? colorText(p.value) : numberText(p.value));
        }
    }
    return text;
}

bool Project::parseTemplates(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error) {
    templates.clear();
    return parseTemplateLines(text, templates, error);
}

bool Project::save(const fs::path& dir, std::string& error) const {
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string modeText = "# best3dgame Spielmodus: Phasen (Art: aufbau, vorbereitung, kampf, gewonnen, verloren), Variablen\n"
                           "# und die Regeln als Graph (Knoten, feste Werte, Verbindungen) - bearbeiten im Editor unter \"Logik\"\n";
    modeText += std::format("name {}\n", quoteText(mode.name));
    for (const ModePhase& phase : mode.phases) modeText += std::format("phase {} {}\n", quoteText(phase.name), phaseKindKey(phase.kind));
    mode.graph.appendText(modeText);
    std::string projectText = std::format("# best3dgame Projekt\nname {}\n", quoteText(name));
    if (!map.empty()) // Karte: eine Szene aus dem Editor (sonst das Tal aus Seed und Einstellungen der Welt)
        projectText += std::format("karte {}\n", quoteText(map));
    if (play.sideView) projectText += playRulesText(play); // Spielart Seitenansicht mit ihren Regeln
    return writeAtomic(dir / "projekt.txt", projectText, error) && writeAtomic(dir / "vorlagen.txt", templatesText(), error) &&
           writeAtomic(dir / "modus.txt", modeText, error);
}

LogicContext Project::context() const {
    LogicContext c;
    for (const ModePhase& phase : mode.phases) c.phases.push_back(phase.name);
    for (const AssetTemplate& t : templates) c.templates.push_back(t.name);
    for (int id = 1; id < 256; ++id)
        if (const ItemDef* item = findItem((ItemId)id)) c.items.emplace_back(std::string(item->name), id);
    return c;
}

std::vector<MonsterDef> Project::monsterDefsOf(std::span<const AssetTemplate> templates) {
    std::vector<MonsterDef> defs;
    auto color = [](const AssetTemplate& t, const char* name, uint32_t fallback) {
        return (uint32_t)std::clamp(t.value(name, fallback), 0.0, 16777215.0);
    };
    for (const AssetTemplate& t : templates) {
        const MonsterStyle basic;
        const float size = std::clamp((float)t.value("Größe", 1.0), 0.4f, 3.0f); // ein großer Gegner ist auch dicker
        defs.push_back({.name = t.name,
                        .radius = (float)t.value("Körperradius", 0.45) * size,
                        .height = (float)t.value("Höhe", 2.1) * size,
                        .swingSeconds = (float)t.value("Hiebpause", 2.0),
                        .reach = (float)t.value("Reichweite", 2.0),
                        .aggroRange = (float)t.value("Aufmerksamkeit", 9.0),
                        .style = {.scale = size,
                                  .width = std::clamp((float)t.value("Breite", 1.0), 0.6f, 1.8f),
                                  .antlers = std::clamp((float)t.value("Geweih", 1.0), 0.0f, 2.0f),
                                  .body = color(t, "Farbe Körper", basic.body),
                                  .growth = color(t, "Farbe Bewuchs", basic.growth),
                                  .eyes = color(t, "Farbe Augen", basic.eyes),
                                  .model = isModelFileName(t.text("Modell")) ? t.text("Modell") : std::string()}});
    }
    if (defs.empty()) defs.push_back({});
    return defs;
}

std::vector<std::string> Project::modelFilesOf(std::span<const AssetTemplate> templates) {
    std::vector<std::string> files;
    for (const AssetTemplate& t : templates) {
        const std::string file = t.text("Modell");
        if (isModelFileName(file) && std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
    }
    return files;
}

bool isModelFileName(std::string_view name) {
    if (name.size() < 5 || name.size() > 64 || name.front() == '.') return false;
    for (char c : name)
        if (std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) return false;
    std::string end(name.substr(name.size() - 4));
    for (char& c : end) c = (char)std::tolower((unsigned char)c);
    return end == ".glb";
}

int Project::templateIndex(std::string_view templateName) const {
    for (size_t i = 0; i < templates.size(); ++i)
        if (templates[i].name == templateName) return (int)i;
    return -1;
}

fs::path projectsDir() { return userDataDir() / "best3dgame" / "projekte"; }

std::vector<std::string> listProjects() {
    std::vector<std::string> names;
    std::error_code ec;
    for (const fs::directory_entry& d : fs::directory_iterator(projectsDir(), ec))
        if (d.is_directory() && fs::exists(d.path() / "projekt.txt")) names.push_back(utf8Of(d.path().filename()));
    std::sort(names.begin(), names.end());
    return names;
}

fs::path projectDirFor(std::string_view name) {
    std::string safe;
    for (char c : name) safe += std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20 ? '_' : c;
    if (safe.empty() || safe == "." || safe == "..") safe = "Projekt";
    return projectsDir() / pathOf(safe);
}
