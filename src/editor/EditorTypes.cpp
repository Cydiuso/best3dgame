// Editor: types of templates a project makes itself (logic/Project.h TemplateType) - a weapon, a vehicle, a level. The
// form of one template is that of every template (EditorLogic.cpp drawTemplatesWorkspace); here is what stands beside
// it: the table of all templates of the type, to balance them against each other, and the fields the type has.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>

#include "audio/SoundBank.h"
#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "net/Content.h"

namespace {
// A name as typed ("Crater radius") as a key for files, nodes and scripts ("crater_radius")
std::string keyOfName(std::string_view name) {
    std::string key;
    for (const char c : name) {
        const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (word) key += (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        else if (!key.empty() && key.back() != '_' && (unsigned char)c < 0x80) key += '_';
    }
    while (key.ends_with('_')) key.pop_back();
    return !key.empty() && key[0] >= '0' && key[0] <= '9' ? "n" + key : key;
}

// The options of a choice as one line, "Ball, Coconut": their names, the keys follow from them
std::string optionsText(const PropertyDef& def) {
    std::string text;
    for (const PropertyOption& option : def.options) text += (text.empty() ? "" : ", ") + option.name;
    return text;
}
std::vector<PropertyOption> parseOptions(std::string_view text, const std::vector<PropertyOption>& before) {
    std::vector<PropertyOption> options;
    for (size_t pos = 0; pos <= text.size();) {
        const size_t end = std::min(text.find(',', pos), text.size());
        std::string  name(text.substr(pos, end - pos));
        name.erase(0, std::min(name.find_first_not_of(' '), name.size()));
        name.erase(name.find_last_not_of(' ') + 1);
        pos = end + 1;
        if (name.empty()) continue;
        const auto old = std::ranges::find_if(before, [&](const PropertyOption& o) { return o.name == name; });
        std::string key = old != before.end() ? old->key : keyOfName(name);
        if (key.empty()) key = std::format("option{}", options.size() + 1);
        const std::string plain = key; // ("A+" and "A-" are two options)
        for (int n = 2; std::ranges::any_of(options, [&](const PropertyOption& o) { return o.key == key; }); ++n) key = std::format("{}_{}", plain, n);
        options.push_back({key, name});
    }
    return options;
}
} // namespace

// Names and explanations of the fields are words of the project, not of the editor: its own language files know them
std::string Editor::typeText(const std::string& english) const {
    for (const Project::Language& language : project_.languages)
        if (language.code == currentLanguage())
            for (const auto& [from, to] : language.texts)
                if (from == english) return to;
    return english;
}

std::vector<std::string> Editor::soundChoices() const {
    std::vector<std::string> names;
    for (const std::string& file : projectSoundNames(project_)) // (nodes and templates name it without ".wav")
        names.push_back(file.substr(0, file.rfind('.')));
    for (int i = 0; i < (int)Sound::Count; ++i)
        if (std::string name = soundDef((Sound)i).file; std::ranges::find(names, name) == names.end())
            names.push_back(std::move(name));
    return names;
}

// The model files of the project, read again every two seconds
void Editor::findModelChoices() {
    if (time_ - modelChoicesAt_ <= 2.0) return;
    modelChoicesAt_ = time_;
    modelChoices_.clear();
    std::error_code ec;
    for (const std::filesystem::directory_entry& d : std::filesystem::directory_iterator(projectDirFor(project_.name) / "models", ec)) {
        const std::u8string u8 = d.path().filename().u8string();
        if (const std::string name(u8.begin(), u8.end()); d.is_regular_file() && isModelFileName(name)) modelChoices_.push_back(name);
    }
    for (const std::string& package : project_.packages) // (those of its packages: "@PACKAGE/FILE")
        for (const std::filesystem::directory_entry& d : std::filesystem::directory_iterator(packagesDir() / package / "models", ec)) {
            const std::u8string u8 = d.path().filename().u8string();
            const std::string   name = std::format("{}{}/{}", kPackageMark, package, std::string(u8.begin(), u8.end()));
            if (d.is_regular_file() && isModelFileName(name)) modelChoices_.push_back(name);
        }
    std::ranges::sort(modelChoices_);
}

// What a field of the kind sound, model or template offers (own: the template that has the field)
std::vector<std::string> Editor::fieldChoices(const PropertyDef& def, const std::string& own) {
    if (def.kind == PropertyKind::Sound) return soundChoices();
    if (def.kind == PropertyKind::Model) {
        findModelChoices();
        return modelChoices_;
    }
    std::vector<std::string> names;
    for (const AssetTemplate& t : project_.templates)
        if (t.name != own && (def.options.empty() || std::ranges::find(def.options, t.base, &PropertyOption::key) != def.options.end()))
            names.push_back(t.name);
    return names;
}

bool Editor::addType(const std::string& name) {
    const std::string key = keyOfName(name);
    std::string problem;
    if (!project_.setType({}, {.key = key, .name = name, .properties = {}}, problem)) {
        say(tr(problem));
        return false;
    }
    typeFieldsShown_ = true;
    typeField_ = 0;
    openTab(Workspace::Templates, addTemplate(key));
    return true;
}

// An image of the project, as large as fits. The images of the type shown stand in the atlas of the screen runes; it is
// built anew when one was chosen or its file changed (looked at once a second), and by the pages that use it otherwise
float Editor::drawTypeImage(const std::string& file, float x, float y, float w, float h) {
    if (game_) return drawImageThumb(file, x, y, h, h) ? h : 0; // (that atlas has the images of the running game)
    if (time_ >= typeImagesAt_ || flatSpritesFresh_ || !screenImagesKey_.empty()) {
        typeImagesAt_ = time_ + 1.0;
        std::vector<std::string> names;
        for (const AssetTemplate& t : project_.templates)
            if (t.type)
                for (const PropertyDef& def : t.type->properties)
                    if (const std::string image = t.text(def.key); def.kind == PropertyKind::Image && !image.empty() &&
                                                                   std::ranges::find(names, image) == names.end())
                        names.push_back(image);
        std::string key;
        for (const std::string& name : names) {
            std::error_code ec;
            const auto changed = std::filesystem::last_write_time(projectFilePath(project_.name, "images", name), ec);
            key += std::format("{}:{};", name, ec ? 0 : changed.time_since_epoch().count());
        }
        if (key != typeImagesKey_ || flatSpritesFresh_ || !screenImagesKey_.empty()) {
            ContentPack pack;
            pack.templates = project_.matchTemplatesText(); // (figures and races in 2D have the colors of theirs)
            for (const std::string& name : names)
                if (std::vector<uint8_t> bytes = projectImage(project_, name); !bytes.empty()) pack.files.push_back({name, std::move(bytes)});
            screenSprites_.build(pack, true, {}, renderer_.imageLimit());
            renderer_.uploadScreenSprites(screenSprites_.pixels(), screenSprites_.height());
            typeImagesKey_ = key;
            flatSpritesFresh_ = false; // (the other pages build theirs when they are shown again)
            screenImagesKey_.clear();
            screenKey_.clear();
        }
    }
    const ScreenSprites::Sprite* sprite = screenSprites_.find(file);
    if (!sprite || sprite->width <= 0 || sprite->height <= 0) return 0;
    const float frame = (float)sprite->width / (float)std::max(1, sprite->frames); // (the first of several pictures)
    const float scale = std::min(w / frame, h / (float)sprite->height), iw = frame * scale, ih = (float)sprite->height * scale;
    overlay_->sprite(std::round(x + (w - iw) * 0.5f), std::round(y), iw, ih, sprite->u0, sprite->v0,
                     sprite->u0 + (sprite->u1 - sprite->u0) / (float)std::max(1, sprite->frames), sprite->v1);
    return ih;
}

// Beside the form: which of the two pages, then the page
bool Editor::drawTypePanel(const std::string& typeKey, float x, float y, float w, float h) {
    const TemplateType type = project_.findType(typeKey); // (kept alive: a page may put another in its place)
    if (!type) return false;
    const float S = s(), rowH = kRowH * S, gap = 6 * S, half = (w - gap) * 0.5f;
    const std::string table = trf("All templates \"{}\"", typeText(type->name));
    if (ui_->button(fitText(table, half - 16 * S, S), x, y, half, rowH, !typeFieldsShown_)) typeFieldsShown_ = false, typeScroll_ = 0;
    if (ui_->button(tr("Fields of the type"), x + half + gap, y, half, rowH, typeFieldsShown_)) typeFieldsShown_ = true, typeScroll_ = 0;
    y += rowH + 2 * gap;
    h -= rowH + 2 * gap;
    return typeFieldsShown_ ? drawTypeFields(type, x, y, w, h) : drawTypeTable(type, x, y, w, h);
}

void Editor::drawTypeCell(AssetTemplate& t, const PropertyDef& def, float x, float y, float w, float h) {
    TemplateProperty* p = nullptr;
    for (TemplateProperty& property : t.properties)
        if (property.name == def.key) p = &property;
    if (!p) return;
    const float S = s();
    const std::string id = t.name + "/" + def.key;
    if (def.kind == PropertyKind::Number) {
        float number = (float)p->value;
        if (numberField({}, number, x, y, w, h, 0.01f, id)) {
            p->value = std::clamp((double)number, def.min, def.max);
            projectChanged();
        }
    } else if (def.kind == PropertyKind::Flag) {
        if (ui_->button(p->value != 0 ? tr("Yes") : tr("No"), x, y, w, h, p->value != 0)) p->value = p->value != 0 ? 0 : 1, projectChanged();
    } else if (def.kind == PropertyKind::Choice && !def.options.empty()) { // (a click takes the next)
        const size_t at = (size_t)std::clamp((int)p->value, 0, (int)def.options.size() - 1);
        if (ui_->button(fitText(def.options[at].name, w - 10 * S, S), x, y, w, h))
            p->value = (double)((at + 1) % def.options.size()), projectChanged();
    } else if (def.kind == PropertyKind::Color) {
        const float line = std::max(1.0f, S);
        overlay_->rect(x, y, w, h, th().border);
        overlay_->rect(x + line, y + line, w - 2 * line, h - 2 * line, ((uint32_t)p->value << 8) | 0xFF);
    } else {
        const std::string text = p->text;
        float room = w - 8 * S;
        if (def.kind == PropertyKind::Sound && !text.empty()) {
            playButton(text, x + w - h, y, h);
            room -= h;
        }
        float left = x + 4 * S;
        if (def.kind == PropertyKind::Image && !text.empty() && drawImageThumb(text, x, y, h, h)) left += h, room -= h;
        overlay_->text(left, y + 4 * S, fitText(text, room, S), th().textDim, S); // (too long for a cell: the form has it)
    }
}

bool Editor::drawTypeTable(const TemplateType& type, float x, float y, float w, float h) {
    const float S = s(), rowH = kRowH * S, gap = 4 * S;
    const Input& in = window_->input();
    const std::vector<PropertyDef>& fields = type->properties;
    std::vector<size_t> rows;
    for (size_t i = 0; i < project_.templates.size(); ++i)
        if (project_.templates[i].type == type && !project_.templates[i].ofPackage()) rows.push_back(i);
    if (fields.empty()) {
        wrappedText(*overlay_, x, y, w, tr("This type has no fields yet: add them under \"Fields of the type\"."), th().textDim, S);
        return false;
    }
    // As many columns as fit; the arrows show the ones beside them
    const float nameW = std::min(130 * S, w * 0.35f), colW = 86 * S;
    const int   fit = std::max(1, (int)((w - nameW - 14 * S) / colW)), count = (int)fields.size();
    typeColumn_ = std::clamp(typeColumn_, 0, std::max(0, count - fit));
    if (count > fit) {
        if (ui_->button("<", x, y, 24 * S, rowH) && typeColumn_ > 0) --typeColumn_;
        if (ui_->button(">", x + 28 * S, y, 24 * S, rowH) && typeColumn_ < count - fit) ++typeColumn_;
    }
    for (int c = 0; c < fit && typeColumn_ + c < count; ++c) {
        const PropertyDef& def = fields[(size_t)(typeColumn_ + c)];
        const float cx = x + nameW + (float)c * colW;
        overlay_->text(cx + 2 * S, y + 4 * S, fitText(typeText(def.name), colW - 8 * S, S * 0.9f), th().text, S * 0.9f, true, FontStyle::Bold);
        if (in.mouseX() >= cx && in.mouseX() < cx + colW && in.mouseY() >= y && in.mouseY() < y + rowH)
            tip("type-field", typeText(def.name), {{def.help.empty() ? def.key : typeText(def.help)}});
    }
    y += rowH + gap;
    h -= rowH + gap;
    scrollArea(typeScroll_, (float)rows.size() * (rowH + gap), x, y, w, h);
    // (fields are told apart by their order on the page: what is typed must not go on in the row that moved there)
    static float shownScroll = 0;
    static int   shownColumn = 0;
    if (shownScroll != typeScroll_ || shownColumn != typeColumn_) {
        shownScroll = typeScroll_, shownColumn = typeColumn_;
        ui_->focus(-1);
        editLabel_.clear();
    }
    float ry = y - typeScroll_;
    for (const size_t i : rows) {
        const bool visible = ry >= y - 1 && ry + rowH <= y + h + 1; // (whole rows: nothing is cut here)
        if (visible) {
            AssetTemplate& t = project_.templates[i];
            const bool selected = (int)i == templateSelected_;
            const bool hot = in.mouseX() >= x && in.mouseX() < x + nameW - 4 * S && in.mouseY() >= ry && in.mouseY() < ry + rowH;
            if (selected || hot) overlay_->rect(x, ry, nameW - 4 * S, rowH, selected ? th().selection : th().hover);
            overlay_->text(x + 4 * S, ry + 4 * S, fitText(t.name, nameW - 12 * S, S), th().text, S);
            if (hot && in.wasMouseClicked()) {
                openTab(Workspace::Templates, t.name);
                return true;
            }
            for (int c = 0; c < fit && typeColumn_ + c < count; ++c)
                drawTypeCell(t, fields[(size_t)(typeColumn_ + c)], x + nameW + (float)c * colW, ry, colW - 4 * S, rowH);
        }
        ry += rowH + gap;
    }
    return false;
}

bool Editor::drawTypeFields(const TemplateType& type, float x, float y, float w, float h) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, bottom = y + h, labelW = 110 * S;
    const Input& in = window_->input();
    BaseTypeDef next = *type;
    bool changed = false;
    if (ui_->textField(tr("Name"), next.name, 40, x, y, w, rowH, labelW); next.name != type->name) changed = !next.name.empty();
    y += rowH + gap;
    overlay_->text(x, y, trf("In runes and scripts: {}", type->key), th().textDim, S * 0.9f);
    y += 22 * S;
    // The fields: a click chooses one, below stands what it is
    typeField_ = std::clamp(typeField_, 0, std::max(0, (int)next.properties.size() - 1));
    const float listH = std::max(3 * rowH, bottom - y - 9 * (rowH + gap));
    scrollArea(typeScroll_, (float)next.properties.size() * rowH, x, y, w, listH);
    float ry = y - typeScroll_;
    for (int i = 0; i < (int)next.properties.size(); ++i, ry += rowH) {
        if (ry < y - 1 || ry + rowH > y + listH + 1) continue;
        const PropertyDef& def = next.properties[(size_t)i];
        const float rw = w - 14 * S;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + rw && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (i == typeField_ || hot) overlay_->rect(x, ry, rw, rowH, i == typeField_ ? th().selection : th().hover);
        overlay_->text(x + 4 * S, ry + 4 * S, fitText(typeText(def.name), rw * 0.5f, S), th().text, S);
        overlay_->text(x + rw * 0.55f, ry + 4 * S, fitText(def.key + "  " + tr(propertyKindName(def.kind)), rw * 0.44f, S * 0.9f), th().textDim, S * 0.9f);
        if (hot && in.wasMouseClicked()) typeField_ = i;
    }
    y += listH + gap;
    ui_->textField(tr("New field"), newField_, 40, x, y, w - 110 * S, rowH, labelW);
    if (ui_->button(tr("Add"), x + w - 104 * S, y, 104 * S, rowH) && !newField_.empty()) {
        next.properties.push_back({.key = keyOfName(newField_), .name = newField_, .value = 0, .min = 0, .max = 100, .unit = {}, .help = {}});
        changed = true;
    }
    y += rowH + 2 * gap;
    if (!changed && !next.properties.empty()) {
        PropertyDef& def = next.properties[(size_t)typeField_];
        auto text = [&](const std::string& label, std::string& value, size_t most, float fx, float fw) {
            const std::string before = value;
            ui_->textField(label, value, most, fx, y, fw, rowH, fw < w ? 0 : labelW);
            changed |= value != before;
        };
        const float half = (w - gap) * 0.5f;
        text(tr("Name##field"), def.name, 40, x, w);
        if (def.name.empty()) def.name = type->properties[(size_t)typeField_].name;
        y += rowH + gap;
        std::vector<DropItem> kinds;
        for (const PropertyKind kind : kFieldKinds) kinds.push_back({.value = propertyKindKey(kind), .label = tr(propertyKindName(kind))});
        std::string chosen;
        if (dropRow("field kind " + type->key + def.key, tr("Kind"), tr(propertyKindName(def.kind)), propertyKindKey(def.kind),
                    std::move(kinds), x, y, w, rowH, chosen) && chosen != propertyKindKey(def.kind)) {
            for (const PropertyKind kind : kFieldKinds)
                if (chosen == propertyKindKey(kind)) def.kind = kind;
            if (def.kind == PropertyKind::Number) def.max = 100;
            def.options.clear();
            changed = true;
        }
        y += rowH + gap;
        if (def.kind == PropertyKind::Number) {
            float low = (float)def.min, high = (float)def.max, start = (float)def.value;
            if (numberField(tr("From##range"), low, x, y, half, rowH, 60, type->key + def.key)) def.min = low, changed = true;
            if (numberField(tr("to##range"), high, x + half + gap, y, half, rowH, 60, type->key + def.key)) def.max = high, changed = true;
            y += rowH + gap;
            if (numberField(tr("Standard"), start, x, y, half, rowH, 60, type->key + def.key)) def.value = start, changed = true;
            text(tr("Unit"), def.unit, 12, x + half + gap, half);
            y += rowH + gap;
        } else if (def.kind == PropertyKind::Choice) { // (typed into a text of its own: a comma alone is no option yet)
            // Taken over once the field is left: an option missing for a moment would cost its templates their value
            static std::string typed, owner;
            const std::string id = type->key + "/" + def.key;
            if (owner != id) owner = id, typed = optionsText(def);
            const bool left = ui_->textField(tr("Options"), typed, 200, x, y, w, rowH, labelW) || !ui_->typing();
            if (std::vector<PropertyOption> options = parseOptions(typed, def.options); left && !options.empty() && optionsText(def) != typed) {
                PropertyDef probe = def;
                probe.options = options;
                if (optionsText(probe) != optionsText(def)) def.options = std::move(options), changed = true;
            }
            y += rowH + gap;
        } else if (def.kind == PropertyKind::Template) { // (one type to choose from, or any)
            std::vector<std::string> types;
            for (const TemplateType& other : project_.types) types.push_back(other->key);
            for (const AssetTemplate& t : project_.templates)
                if (std::ranges::find(types, t.base) == types.end()) types.push_back(t.base);
            std::string of = def.options.empty() ? std::string() : def.options[0].key;
            if (pickName(tr("Of the type"), of, types, tr("(any)").c_str(), x, y, w, "field of " + type->key + def.key)) {
                def.options.clear();
                if (!of.empty()) def.options.push_back({of, of});
                changed = true;
            }
        }
        text(tr("Explanation"), def.help, 200, x, w);
        y += rowH + gap;
        const float third = (w - 2 * gap) / 3;
        if (ui_->button(tr("Up"), x, y, third, rowH) && typeField_ > 0) {
            std::swap(next.properties[(size_t)typeField_], next.properties[(size_t)typeField_ - 1]);
            --typeField_;
            changed = true;
        } else if (ui_->button(tr("Down"), x + third + gap, y, third, rowH) && typeField_ + 1 < (int)next.properties.size()) {
            std::swap(next.properties[(size_t)typeField_], next.properties[(size_t)typeField_ + 1]);
            ++typeField_;
            changed = true;
        } else if (ui_->button(tr("Delete field"), x + 2 * (third + gap), y, third, rowH)) {
            next.properties.erase(next.properties.begin() + typeField_); // (with its value in every template; Undo brings it back)
            changed = true;
        }
    }
    if (!changed) return false;
    const size_t before = type->properties.size(), after = next.properties.size();
    std::string problem;
    if (!project_.setType(type->key, std::move(next), problem)) {
        say(tr(problem));
        return false;
    }
    if (after > before) typeField_ = (int)after - 1, newField_.clear();
    projectChanged();
    return true;
}

// Script steps: new-type NAME (a new one with its first template), type-field KEY_OF_TYPE KEY KIND STANDARD MIN MAX UNIT NAME
// [HELP [TYPE]] (TYPE: of the templates a field of the kind template takes; new, or in place of the one with this key), type-page table|fields, type-column N
bool Editor::runTypeScript(const std::vector<std::string>& w) {
    if (w[0] == "new-type" && w.size() > 1) {
        addType(w[1]);
    } else if (w[0] == "type-field" && w.size() >= 9) {
        const TemplateType type = project_.findType(w[1]);
        if (!type) return logInfo("Editor script: type {} missing", w[1]), true;
        BaseTypeDef next = *type;
        PropertyDef def{.key = w[2], .name = w[8], .value = 0, .min = 0, .max = 0, .unit = w[7], .help = w.size() > 9 ? w[9] : ""};
        parseNumberText(w[4], def.value), parseNumberText(w[5], def.min), parseNumberText(w[6], def.max);
        for (const PropertyKind kind : kFieldKinds)
            if (w[3] == propertyKindKey(kind)) def.kind = kind;
        if (def.kind == PropertyKind::Template && w.size() > 10) def.options.push_back({w[10], w[10]});
        const auto it = std::ranges::find_if(next.properties, [&](const PropertyDef& d) { return d.key == def.key; });
        if (it != next.properties.end()) *it = std::move(def);
        else next.properties.push_back(std::move(def));
        std::string problem;
        if (!project_.setType(type->key, std::move(next), problem)) logInfo("Editor script: {}", problem);
        projectChanged();
    } else if (w[0] == "type-page" && w.size() > 1) {
        typeFieldsShown_ = w[1] == "fields";
    } else if (w[0] == "type-column" && w.size() > 1) {
        typeColumn_ = std::atoi(w[1].c_str());
    } else {
        return false;
    }
    return true;
}
