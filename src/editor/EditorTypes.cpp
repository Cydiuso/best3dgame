// Editor: types of templates a project makes itself (logic/Project.h TemplateType) - a weapon, a vehicle, a level. The
// form of one template is that of every template (EditorLogic.cpp drawTemplatesWorkspace); here is what stands beside
// it: the table of all templates of the type, to balance them against each other, and the fields the type has. Weights that
// count against each other (PropertyDef::share) have a view of their own, across all types: drawShares.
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

// The options of a choice as one line, "Ball, Coconut #6DB2FF": their names and colors, the keys follow from the names
std::string optionsText(const PropertyDef& def) {
    std::string text;
    for (const PropertyOption& option : def.options) text += (text.empty() ? "" : ", ") + option.name + (option.color ? " " + colorText(*option.color) : "");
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
        std::optional<uint32_t> color;
        if (double value = 0; name.size() > 8 && name[name.size() - 8] == ' ' && name[name.size() - 7] == '#' &&
                              parseNumberText(std::string_view(name).substr(name.size() - 7), value)) {
            color = (uint32_t)value;
            name.erase(name.size() - 8);
            name.erase(name.find_last_not_of(' ') + 1);
        }
        if (name.empty()) continue;
        const auto old = std::ranges::find_if(before, [&](const PropertyOption& o) { return o.name == name; });
        std::string key = old != before.end() ? old->key : keyOfName(name);
        if (key.empty()) key = std::format("option{}", options.size() + 1);
        const std::string plain = key; // ("A+" and "A-" are two options)
        for (int n = 2; std::ranges::any_of(options, [&](const PropertyOption& o) { return o.key == key; }); ++n) key = std::format("{}_{}", plain, n);
        options.push_back({key, name, color});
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
    modelChoices_ = projectModelNames(project_);
}

// What a field of the kind sound, model or template offers (own: the template that has the field)
std::vector<std::string> Editor::fieldChoices(const PropertyDef& def, const std::string& own) {
    if (def.kind == PropertyKind::Sound) return soundChoices();
    if (def.kind == PropertyKind::Scene) return listScenes(project_.name, project_.map);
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
            const auto changed = std::filesystem::last_write_time(projectFilePath(project_, "images", name), ec);
            key += std::format("{}:{};", name, ec ? 0 : changed.time_since_epoch().count());
        }
        if (key != typeImagesKey_ || flatSpritesFresh_ || !screenImagesKey_.empty()) {
            ContentPack pack;
            pack.templates = project_.matchTemplatesText(); // (figures and races in 2D have the colors of theirs)
            for (const std::string& name : names)
                if (std::vector<uint8_t> bytes = projectImage(project_, name); !bytes.empty()) pack.files.push_back({name, std::move(bytes)});
            screenSprites_.build(pack, true, {}, renderer_.imageLimit());
            renderer_.uploadScreenSprites(screenSprites_.atlas(), screenSprites_.height());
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

// Left of the form: all templates in groups, one per type, those of packages behind them. The strip of a group folds it
// and has a "+" for one more; a search shows what fits of all groups. A project with many begins with only the group of
// the open template unfolded. True: another template is open now, or the types have changed
bool Editor::drawTemplateList(float x, float y, float w, float h) {
    const float  S = s(), rowH = kRowH * S, pad = kPad * S, gap = 6 * S, bottom = y + h, step = 21 * S;
    const Input& in = window_->input();
    struct Group {
        std::string      title, base;  // base: of one more ("" = of a package)
        std::vector<int> templates;    // numbers in the project
        bool             own = false;  // a type of the project itself
    };
    std::vector<Group> groups;
    std::string        openGroup;
    const auto groupOf = [&](const std::string& title, const std::string& base, bool own) -> Group& {
        const auto at = std::ranges::find(groups, title, &Group::title);
        return at != groups.end() ? *at : groups.emplace_back(Group{title, base, {}, own});
    };
    const auto lower = [](std::string text) {
        for (char& c : text) c = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
        return text;
    };
    const std::string wanted = lower(templateSearch_);
    const int         count = (int)project_.templates.size();
    for (int i = 0; i < count; ++i) {
        const AssetTemplate& t = project_.templates[(size_t)i];
        const BaseTypeDef*   type = t.def();
        std::string          title = !type ? t.base : t.type ? typeText(type->name) : tr(type->name);
        if (t.ofPackage()) title = t.name.substr(1, t.name.find('/') - 1) + "  ·  " + title;
        Group& group = groupOf(title, t.ofPackage() ? std::string() : t.base, t.type != nullptr && type->package.empty());
        if (i == templateSelected_) openGroup = title;
        if (wanted.empty() || lower(std::string(shownName(t.name))).find(wanted) != std::string::npos) group.templates.push_back(i);
    }
    for (const TemplateType& own : project_.types) // (one without templates yet)
        if (own->package.empty()) groupOf(typeText(own->name), own->key, true);
    if (templateGroupsOf_ != project_.name) {
        templateGroupsOf_ = project_.name;
        templateGroupsFolded_.clear();
        for (const Group& group : groups)
            if (count > 40) templateGroupsFolded_.insert(group.title);
        templateRevealed_.clear();
    }
    const std::string shown = templateSelected_ >= 0 && templateSelected_ < count ? project_.templates[(size_t)templateSelected_].name : std::string();
    const bool        reveal = shown != templateRevealed_; // (opened from anywhere: its row comes into view)
    if (reveal) templateGroupsFolded_.erase(openGroup);
    templateRevealed_ = shown;

    y = panelHeader(x, y, w, std::format("{} ({})", tr("Templates"), count)) + 3 * S;
    listSearch(templateSearch_, x + 5 * S, y, w - 10 * S);
    y += 23 * S;
    // Above the groups: the views of the weights, one per field of that name
    for (const std::string& field : shareFields()) {
        if (ui_->button(fitText(trf("Overview: {}", typeText(field)), w - 2 * pad - 12 * S, S, FontStyle::Bold), x + pad, y, w - 2 * pad, rowH,
                        field == sharesShown_))
            openShares(field);
        y += rowH + gap;
    }
    const float buttonY = bottom - rowH - gap, listH = buttonY - gap - y;
    struct Row {
        const Group* group;
        int          index; // -1: the strip of the group
    };
    std::vector<Row> rows;
    for (const Group& group : groups) {
        if (!wanted.empty() && group.templates.empty()) continue;
        rows.push_back({&group, -1});
        if (!wanted.empty() || !templateGroupsFolded_.contains(group.title))
            for (const int i : group.templates) rows.push_back({&group, i});
    }
    if (reveal && wanted.empty())
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].index == templateSelected_ && rows[i].index >= 0)
                templateListScroll_ = std::clamp(templateListScroll_, (float)(i + 1) * step - listH, std::max((float)i - 1, 0.0f) * step);
    const float bar = scrollArea(templateListScroll_, (float)rows.size() * step, x, y, w - kGrip, listH), right = x + w - (bar > 0 ? kGrip + bar : 0) - 2 * S;
    const bool  over = !dividerBusy() && !scrollDrag_ && in.mouseX() >= x && in.mouseX() < right && in.mouseY() >= y && in.mouseY() < y + listH;
    bool        changed = false;
    overlay_->setClip(x, y, w, listH);
    for (size_t i = (size_t)(templateListScroll_ / step); i < rows.size() && !changed; ++i) {
        const float ry = y + (float)i * step - templateListScroll_, ty = ry + (step - Overlay::lineHeight(S)) * 0.5f;
        if (ry >= y + listH) break;
        const Group& group = *rows[i].group;
        const bool   hot = over && in.mouseY() >= ry && in.mouseY() < ry + step;
        if (rows[i].index < 0) {
            const bool  folded = wanted.empty() && templateGroupsFolded_.contains(group.title), gone = group.own && group.templates.empty() && wanted.empty();
            const float plusX = right - 18 * S, crossX = plusX - (gone ? 18 * S : 0);
            const bool  overPlus = hot && !group.base.empty() && in.mouseX() >= plusX, overCross = hot && gone && !overPlus && in.mouseX() >= crossX;
            if (hot && !overPlus && !overCross) overlay_->rect(x + 2 * S, ry, right - x - 2 * S, step, th().hover);
            iconCentered(folded ? Icon::ChevronRight : Icon::ChevronDown, x + pad + 4 * S, ry + step * 0.5f, th().textDim);
            const std::string number = std::to_string(group.templates.size());
            const float       tx = x + pad + 14 * S;
            const float       tw = overlay_->text(tx, ty, fitText(group.title, crossX - tx - 30 * S, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
            overlay_->text(tx + tw + 7 * S, ty + S, number, th().textDim, S * 0.9f);
            if (!group.base.empty() && (hot || gone)) overlay_->text(plusX + 5 * S, ty, "+", overPlus ? th().text : th().textDim, S, true, FontStyle::Bold);
            if (gone) iconCentered(Icon::Close, crossX + 9 * S, ry + step * 0.5f, overCross ? th().text : th().textDim);
            if (overPlus) hint_ = trf("One more: {}", group.title);
            else if (overCross) hint_ = tr("Take this type away: it has no templates");
            if (!hot || !in.wasMouseClicked()) continue;
            ui_->focus(-1);
            if (overPlus) {
                openTab(Workspace::Templates, addTemplate(std::string(group.base)));
                changed = true;
            } else if (overCross) {
                project_.removeType(std::string(group.base));
                projectChanged();
                changed = true;
            } else if (wanted.empty() && !templateGroupsFolded_.erase(group.title)) {
                templateGroupsFolded_.insert(group.title);
            }
            continue;
        }
        const AssetTemplate& t = project_.templates[(size_t)rows[i].index];
        const bool           selected = rows[i].index == templateSelected_;
        if (selected || hot) overlay_->rect(x + 2 * S, ry, right - x - 2 * S, step, selected ? th().selection : th().hover);
        const float tx = x + pad + 14 * S;
        overlay_->text(tx, ty, fitText(shownName(t.name), right - tx - pad, S), t.ofPackage() ? th().textDim : th().text, S);
        if (game_) { // (one of its values was changed since the match began)
            PlayedState state = PlayedState::Same;
            for (const TemplateProperty& p : t.properties) state = std::max(state, playedState(t, p));
            drawPlayedMark(state, x + pad, ry, step);
        }
        if (hot && in.wasMouseClicked()) {
            openTab(Workspace::Templates, std::string(t.name));
            changed = true;
        } else if (hot && in.wasRightClicked()) {
            templateMenu(t.name, t.ofPackage());
        }
    }
    overlay_->noClip();
    if (rows.empty()) overlay_->text(x + pad, y + 3 * S, tr("Nothing fits"), th().textDim, S);
    if (!changed && ui_->button(tr("+ New template"), x + pad, buttonY, w - 2 * pad, rowH)) newTemplateMenu();
    return changed;
}

// Right click on a template in the list
void Editor::templateMenu(const std::string& name, bool ofPackage) {
    std::vector<PopupItem> items;
    items.push_back({.label = tr("Open"), .run = [this, name] { openTab(Workspace::Templates, name); }});
    if (ofPackage)
        items.push_back({.label = tr("Make it my own"), .run = [this, name] {
                             if (const std::string own = takePackageTemplate(name); !own.empty()) openTab(Workspace::Templates, own);
                         }});
    else {
        items.push_back({.label = tr("Duplicate"), .run = [this, name] { duplicateTemplate(name); }});
        items.push_back({.label = tr("Where it is named"), .key = "Ctrl+Shift+F", .run = [this, name] { openSearch(name, true); }});
        items.push_back({.separator = true});
        items.push_back({.label = tr("Delete"), .run = [this, name] { deleteTemplate(name); }, .enabled = project_.templates.size() > 1});
    }
    openPopup(std::move(items));
}

// One more with the same values, right behind it: the next weapon begins as the one it resembles
void Editor::duplicateTemplate(const std::string& name) {
    const int at = project_.templateIndex(name);
    if (at < 0) return;
    AssetTemplate copy = project_.templates[(size_t)at];
    // ("Ball" -> "Ball 2", "Ball upgrade 4" -> "Ball upgrade 5")
    std::string plain = name;
    int         n = 2;
    if (const size_t space = name.rfind(' '); space != std::string::npos && space + 1 < name.size() && name.size() - space < 6 &&
                                              name.find_first_not_of("0123456789", space + 1) == std::string::npos)
        plain = name.substr(0, space), n = std::atoi(name.c_str() + space + 1) + 1;
    do copy.name = std::format("{} {}", plain, n++);
    while (project_.templateIndex(copy.name) >= 0 || !entryNameFree(copy.folder, copy.name));
    copy.replaces.clear();
    const std::string own = copy.name;
    project_.templates.insert(project_.templates.begin() + at + 1, std::move(copy));
    projectChanged();
    openTab(Workspace::Templates, own);
}

void Editor::newTemplateMenu() {
    std::vector<PopupItem> items;
    const auto add = [&](const std::string& label, const std::string& base) {
        items.push_back({.label = label, .run = [this, base] { openTab(Workspace::Templates, addTemplate(base)); }});
    };
    for (const TemplateType& own : project_.types) add(typeText(own->name), own->key);
    items.push_back({.label = tr("A type of its own"), .run = [this] {
                         std::string name = tr("New type");
                         for (int n = 2; std::ranges::any_of(project_.types, [&](const TemplateType& t) { return t->name == name; }); ++n)
                             name = std::format("{} {}", tr("New type"), n);
                         addType(name); // (its fields are shown: name and values are entered there)
                     }});
    items.push_back({.separator = true});
    for (const auto& [label, base] : std::initializer_list<std::pair<std::string, const char*>>{
             {tr("Enemy template"), "enemy"}, {tr("Structure template"), "structure"}, {tr("Item template"), "item"}, {tr("Recipe template"), "recipe"},
             {tr("Gathering spot template"), "gather"}, {tr("Plant template"), "plant"}, {tr("Detail template"), "detail"}, {tr("Race template"), "race"},
             {tr("Figure template"), "figure"}, {tr("Faction template"), "faction"}, {tr("Material"), "material"}, {tr("Landscape template"), "landscape"}})
        add(label, base);
    openPopup(std::move(items));
}

// Whether a value was changed since the match in the editor began, and whether that match has taken it over
Editor::PlayedState Editor::playedState(const AssetTemplate& t, const TemplateProperty& p) const {
    if (!game_ || playedTemplates_.empty()) return PlayedState::Same;
    const auto find = [&](const std::vector<AssetTemplate>& in) -> const TemplateProperty* {
        const auto at = std::ranges::find(in, t.name, &AssetTemplate::name);
        if (at == in.end()) return nullptr;
        const auto property = std::ranges::find(at->properties, p.name, &TemplateProperty::name);
        return property == at->properties.end() ? nullptr : &*property;
    };
    const auto same = [&](const TemplateProperty* other) { return other && other->value == p.value && other->text == p.text; };
    if (same(find(playedBegin_))) return PlayedState::Same;
    return same(find(playedTemplates_)) ? PlayedState::Acts : PlayedState::Waits;
}

// A bar in front of the value, with a word about it under the mouse
void Editor::drawPlayedMark(PlayedState state, float x, float y, float h) {
    if (state == PlayedState::Same) return;
    const float  S = s();
    const Input& in = window_->input();
    const bool   acts = state == PlayedState::Acts;
    overlay_->rect(x, y + 3 * S, 4 * S, h - 6 * S, acts ? th().ok : kRowColors[1]);
    if (in.mouseX() >= x - 3 * S && in.mouseX() < x + 8 * S && in.mouseY() >= y && in.mouseY() < y + h)
        tip("played-mark", acts ? tr("Acts in the running game") : tr("Comes with the next start of the game"),
            {{acts ? tr("Changed since the match began; the match has taken it over.") : tr("The running match has begun with another value and keeps it.")}});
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
    drawPlayedMark(playedState(t, *p), x - 5 * S, y, h);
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
        if (ui_->button(fitText(typeText(def.options[at].name), w - 10 * S, S), x, y, w, h))
            p->value = (double)((at + 1) % def.options.size()), projectChanged();
        if (const auto& color = def.options[at].color) overlay_->rect(x, y, 4 * S, h, (*color << 8) | 0xFF);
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
    // (wider if there is room for all of them)
    const float nameW = std::min(130 * S, w * 0.35f), room = w - nameW - 14 * S;
    const int   fit = std::max(1, (int)(room / (86 * S))), count = (int)fields.size();
    const float colW = std::clamp(std::floor(room / (float)std::min(fit, count)), 86 * S, 150 * S);
    typeColumn_ = std::clamp(typeColumn_, 0, std::max(0, count - fit));
    if (count > fit) {
        if (ui_->button("<", x, y, 24 * S, rowH) && typeColumn_ > 0) --typeColumn_;
        if (ui_->button(">", x + 28 * S, y, 24 * S, rowH) && typeColumn_ < count - fit) ++typeColumn_;
    }
    for (int c = 0; c < fit && typeColumn_ + c < count; ++c) {
        const PropertyDef& def = fields[(size_t)(typeColumn_ + c)];
        const float cx = x + nameW + (float)c * colW;
        overlay_->text(cx + 2 * S, y + 4 * S, fitText(typeText(def.name), colW - 10 * S, S * 0.9f, FontStyle::Bold), th().text, S * 0.9f, true, FontStyle::Bold);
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
    if (ui_->checkbox(tr("Stands on maps"), next.placed, x, y, w, rowH, next.placed ? tr("its templates are placed in scenes") : tr("only values")))
        next.placed = !next.placed, changed = true;
    if (in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH)
        tip("type-placed", tr("Stands on maps"),
            {{tr("Its templates can be put into scenes from the asset browser. The rules ask where they stand (\"Object of a scene\"); in "
                 "the game nothing is seen of them. In 2D the editor draws the first image, numbers \"width\" and \"height\" "
                 "(m) say how large one is at first.")}});
    y += rowH + gap;
    // The fields: a click chooses one, below stands what it is
    typeField_ = std::clamp(typeField_, 0, std::max(0, (int)next.properties.size() - 1));
    const float listH = std::max(3 * rowH, bottom - y - 10 * (rowH + gap));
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
            def.share.clear();
            def.listed = false;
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
            text(tr("Weight in"), def.share, 40, x, w);
            if (in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH)
                tip("type-share", tr("Weight in"),
                    {{tr("For a number that says how often something comes, compared with others: the name of the list they are drawn "
                         "from, \"Crates\". The fields of all types with the same list count together. The editor shows the share of "
                         "each and lists all of them on one page (\"Overview\" above the templates). Empty: a plain number.")}});
            y += rowH + gap;
            if (bool listed = def.listed; ui_->checkbox(tr("Column of the overview"), listed, x, y, w, rowH)) def.listed = !def.listed, changed = true;
            if (in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH)
                tip("type-listed", tr("Column of the overview"),
                    {{tr("The page that lists the weights shows this number too and changes it there. Right behind a field that names a "
                         "template it belongs to that one: how many of it.")}});
            y += rowH + gap;
        } else if (def.kind == PropertyKind::Choice) { // (typed into a text of its own: a comma alone is no option yet)
            // Taken over once the field is left: an option missing for a moment would cost its templates their value
            static std::string typed, owner;
            const std::string id = type->key + "/" + def.key;
            if (owner != id) owner = id, typed = optionsText(def);
            const bool left = ui_->textField(tr("Options"), typed, 200, x, y, w, rowH, labelW) || !ui_->fieldFocused();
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

// ---------------------------------------------------------------------------------------------------------------------
// Weights: how often a thing comes, compared with the others of its list
// ---------------------------------------------------------------------------------------------------------------------
// The names of the fields that are weights, each once
std::vector<std::string> Editor::shareFields() const {
    std::vector<std::string> names;
    for (const TemplateType& type : project_.types)
        if (type->package.empty())
            for (const PropertyDef& def : type->properties)
                if (!def.share.empty() && std::ranges::find(names, def.name) == names.end()) names.push_back(def.name);
    return names;
}

double Editor::shareSum(const std::string& list) const {
    double sum = 0;
    for (const AssetTemplate& t : project_.templates)
        if (t.type)
            for (const PropertyDef& def : t.type->properties)
                if (def.share == list && fieldShown(t, def)) sum += std::max(0.0, t.value(def.key, def.value));
    return sum;
}

std::string Editor::shareText(double value, const std::string& list) const {
    const double sum = shareSum(list), share = sum > 0 ? 100 * std::max(0.0, value) / sum : 0;
    return share > 0 && share < 0.095 ? std::format("{:.2f} %", share) : std::format("{:.1f} %", share);
}

void Editor::openShares(const std::string& field) {
    sharesShown_ = field;
    shareScroll_ = 0;
    shareSort_ = 0;
    shareKept_.clear();
    shareZeroShown_.clear();
    ui_->focus(-1);
}

void Editor::drawShares(float x, float y, float w, float h) {
    const float  S = s(), rowH = kRowH * S, step = rowH + 4 * S, bottom = y + h, textY = (rowH - Overlay::lineHeight(S)) * 0.5f;
    const Input& in = window_->input();
    struct Entry {
        size_t             index;
        const PropertyDef* def;
        const PropertyDef* markDef; // the first choice whose options have colors: how rare it is
        const PropertyOption* mark; // ... and what it says
        int                order;   // ... its place among them
        double             value;
        std::string        name;
        struct Number { // another number of it (PropertyDef::listed)
            const PropertyDef* def;
            std::string        of; // the template it belongs to: then it has a row of its own below this one
        };
        std::vector<Number> numbers;
    };
    struct List {
        std::string        name;
        std::vector<Entry> entries;
        double             sum = 0;
        int                types = 0, zeros = 0;
        std::string        markName;
    };
    std::vector<List> lists;
    const auto lower = [](std::string text) {
        for (char& c : text) c = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
        return text;
    };
    const std::string wanted = lower(templateSearch_);
    std::vector<std::string> columns; // the names of these other numbers
    for (const TemplateType& type : project_.types) { // (those of packages too: they count, but only their package changes them)
        for (const PropertyDef& def : type->properties) {
            if (def.share.empty() || def.name != sharesShown_) continue;
            auto at = std::ranges::find(lists, def.share, &List::name);
            if (at == lists.end()) at = lists.insert(lists.end(), List{.name = def.share, .sum = shareSum(def.share)});
            ++at->types;
            const auto marked = std::ranges::find_if(type->properties, [](const PropertyDef& d) {
                return d.kind == PropertyKind::Choice && std::ranges::any_of(d.options, [](const PropertyOption& o) { return o.color.has_value(); });
            });
            if (marked != type->properties.end()) at->markName = typeText(marked->name);
            for (size_t i = 0; i < project_.templates.size(); ++i) {
                const AssetTemplate& t = project_.templates[i];
                if (t.type != type || !fieldShown(t, def)) continue;
                Entry entry{.index = i, .def = &def, .markDef = nullptr, .mark = nullptr, .order = 0, .value = t.value(def.key, def.value), .name = typeText(t.name)};
                if (marked != type->properties.end()) {
                    entry.order = std::clamp((int)t.value(marked->key, marked->value), 0, (int)marked->options.size() - 1);
                    entry.markDef = &*marked;
                    entry.mark = &marked->options[(size_t)entry.order];
                }
                const PropertyDef* before = nullptr;
                for (const PropertyDef& d : type->properties) {
                    if (d.kind == PropertyKind::Number && d.listed && d.share.empty() && fieldShown(t, d)) {
                        const bool part = before && before->kind == PropertyKind::Template;
                        if (!part || !t.text(before->key).empty()) entry.numbers.push_back({&d, part ? typeText(t.text(before->key)) : std::string()});
                        if (std::ranges::find(columns, d.name) == columns.end()) columns.push_back(d.name);
                    }
                    before = &d;
                }
                if (entry.value > 0) shareKept_.insert(t.name + "/" + def.key);
                if (!wanted.empty() && lower(entry.name).find(wanted) == std::string::npos && lower(t.name).find(wanted) == std::string::npos) continue;
                at->entries.push_back(std::move(entry));
            }
        }
    }
    for (List& list : lists) {
        const auto sorted = [&](const Entry& entry, const PropertyDef* field, double now) {
            const auto was = field ? shareWeights_.find(project_.templates[entry.index].name + "/" + field->key) : shareWeights_.end();
            return was == shareWeights_.end() ? now : was->second;
        };
        if (shareSort_ == 1)
            std::ranges::stable_sort(list.entries, {}, [&](const Entry& entry) { return sorted(entry, entry.markDef, entry.order); });
        if (shareSort_ == 2)
            std::ranges::stable_sort(list.entries, std::greater{}, [&](const Entry& entry) { return sorted(entry, entry.def, entry.value); });
        // Those that never come stand behind the others, folded
        const auto never = [&](const Entry& entry) { return !shareKept_.contains(project_.templates[entry.index].name + "/" + entry.def->key); };
        std::ranges::stable_partition(list.entries, [&](const Entry& entry) { return !never(entry); });
        list.zeros = (int)std::ranges::count_if(list.entries, never);
    }

    y += wrappedText(*overlay_, x, y, w, tr("Twice the number comes twice as often, 0 never. The share is that of the list a thing stands in."),
                     th().textDim, S) + 8 * S;
    // Columns: picture and name | what it is (if there is room) | the marked choice | other numbers | - weight + | share, with a bar if
    // there is room
    const float right = x + w - 14 * S, shareW = 62 * S, buttonW = 22 * S, fieldW = 58 * S, weightW = fieldW + 2 * (buttonW + 3 * S);
    const float columnW = weightW + 14 * S, spare = w - (float)columns.size() * columnW;
    const float barW = spare > 700 * S ? 150 * S : spare > 560 * S ? 60 * S : 0;
    const float shareX = right - barW - shareW, weightX = shareX - weightW - 14 * S, markW = 142 * S, columnsX = weightX - (float)columns.size() * columnW,
                markX = columnsX - markW;
    const float nameW = std::min(markX - x - 8 * S, 230 * S), infoX = x + nameW + 8 * S, infoW = markX - infoX - 10 * S;
    const auto  title = [&](const std::string& text, float tx, float tw, int sort) {
        const bool hot = in.mouseX() >= tx && in.mouseX() < tx + tw && in.mouseY() >= y && in.mouseY() < y + rowH;
        overlay_->text(tx, y + textY, fitText(text, tw - 4 * S, S, FontStyle::Bold), hot || shareSort_ == sort ? th().text : th().textDim, S, true, FontStyle::Bold);
        if (hot) hint_ = tr("Sort by this column");
        if (!hot || !in.wasMouseClicked()) return;
        shareSort_ = sort;
        shareWeights_.clear();
        for (const AssetTemplate& t : project_.templates) // (also those the search hides just now)
            if (t.type)
                for (const PropertyDef& def : t.type->properties)
                    if (!def.share.empty() || def.kind == PropertyKind::Choice) shareWeights_[t.name + "/" + def.key] = t.value(def.key, def.value);
        ui_->focus(-1);
    };
    title(tr("Name"), x + rowH + 6 * S, nameW - rowH, 0);
    if (const auto marked = std::ranges::find_if(lists, [](const List& l) { return !l.markName.empty(); }); marked != lists.end())
        title(marked->markName, markX, markW, 1);
    for (size_t i = 0; i < columns.size(); ++i)
        overlay_->text(columnsX + (float)i * columnW, y + textY, fitText(typeText(columns[i]), columnW - 4 * S, S, FontStyle::Bold), th().textDim, S, true, FontStyle::Bold);
    title(typeText(sharesShown_), weightX, weightW + 14 * S, 2);
    title(tr("Share"), shareX, shareW, 2);
    y += rowH + 2 * S;
    overlay_->rect(x, y, right - x, std::max(1.0f, std::round(S)), th().border);
    y += 5 * S;

    struct Row {
        const List*  list;
        const Entry* entry = nullptr; // none: the title of the list, or (fold) the strip in front of those with 0
        bool         fold = false;
        const Entry::Number* part = nullptr; // a row below the entry: a number of something it names
    };
    std::vector<Row> rows;
    const auto add = [&](const List& list, const Entry& entry) {
        rows.push_back({&list, &entry});
        for (const Entry::Number& number : entry.numbers)
            if (!number.of.empty()) rows.push_back({&list, &entry, false, &number});
    };
    for (const List& list : lists) {
        if (list.entries.empty()) continue;
        rows.push_back({&list});
        const size_t used = list.entries.size() - (size_t)list.zeros;
        for (size_t i = 0; i < used; ++i) add(list, list.entries[i]);
        if (list.zeros > 0) rows.push_back({&list, nullptr, true});
        if (list.zeros > 0 && (shareZeroShown_.contains(list.name) || !wanted.empty()))
            for (size_t i = used; i < list.entries.size(); ++i) add(list, list.entries[i]);
    }
    if (rows.empty()) overlay_->text(x, y, tr("Nothing fits"), th().textDim, S);
    const float listH = bottom - y;
    scrollArea(shareScroll_, (float)rows.size() * step, x, y, w, listH);
    // (fields are told apart by their order on the page: what is typed must not go on in the row that moved there)
    static float shownScroll = 0;
    static size_t shownRows = 0;
    static std::string shownSearch;
    if (shownScroll != shareScroll_ || shownRows != rows.size()) {
        shownScroll = shareScroll_, shownRows = rows.size();
        if (shownSearch == templateSearch_) ui_->focus(-1); // (else the search is being typed: it keeps the keyboard)
        editLabel_.clear();
    }
    shownSearch = templateSearch_;
    const bool free = !dividerBusy() && !scrollDrag_;
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = y + (float)i * step - shareScroll_;
        if (ry < y - 1 || ry + rowH > y + listH + 1) continue; // (whole rows: nothing is cut here)
        const auto over = [&](float ox, float ow) {
            return free && in.mouseX() >= ox && in.mouseX() < ox + ow && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        };
        const List& list = *rows[i].list;
        if (!rows[i].entry && !rows[i].fold) {
            overlay_->rect(x, ry, right - x, rowH, th().header);
            overlay_->text(x + 6 * S, ry + textY, fitText(typeText(list.name), right - x - 12 * S, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
            continue;
        }
        if (rows[i].fold) {
            const bool open = shareZeroShown_.contains(list.name), hot = over(x, right - x);
            if (hot) overlay_->rect(x, ry, right - x, rowH, th().hover);
            iconCentered(open ? Icon::ChevronDown : Icon::ChevronRight, x + rowH * 0.5f, ry + rowH * 0.5f, th().textDim);
            overlay_->text(x + rowH + 6 * S, ry + textY, trf("Never: {}", list.zeros), th().textDim, S);
            if (hot && in.wasMouseClicked()) {
                if (!shareZeroShown_.erase(list.name)) shareZeroShown_.insert(list.name);
                ui_->focus(-1);
            }
            continue;
        }
        const Entry&   entry = *rows[i].entry;
        AssetTemplate& t = project_.templates[entry.index];
        const PropertyDef& def = *entry.def;
        // A number with a step down and up: by 1, a weight below 1 by a tenth
        const auto numberCell = [&](const PropertyDef& d, float cx) {
            const double now = t.value(d.key, d.value);
            if (t.ofPackage()) { // (only its package changes it)
                overlay_->text(cx + buttonW + 9 * S, ry + textY, std::format("{:g}", now), th().textDim, S);
                return;
            }
            const bool fine = !d.share.empty();
            float number = (float)now;
            bool  changed = numberField({}, number, cx + buttonW + 3 * S, ry, fieldW, rowH, 0.01f, "share " + t.name + "/" + d.key);
            if (ui_->button("-", cx, ry, buttonW, rowH)) number = !fine ? number - 1 : now > 1 ? std::max(1.0f, number - 1) : number - 0.1f, changed = true;
            if (ui_->button("+", cx + weightW - buttonW, ry, buttonW, rowH)) number += !fine || now >= 0.999 ? 1.0f : 0.1f, changed = true;
            if (!changed) return;
            t.set(d.key, std::clamp(std::round((double)number * 100) / 100, d.min, d.max));
            projectChanged();
        };
        const auto columnX = [&](const PropertyDef& d) {
            return columnsX + (float)(std::ranges::find(columns, d.name) - columns.begin()) * columnW;
        };
        if (rows[i].part) {
            overlay_->text(x + 2 * rowH + 6 * S, ry + textY, fitText(rows[i].part->of, markX - x - 2 * rowH - 12 * S, S), th().textDim, S);
            numberCell(*rows[i].part->def, columnX(*rows[i].part->def));
            continue;
        }
        const bool     hot = over(x, markX - x);
        if (hot) overlay_->rect(x, ry, right - x, rowH, th().hover);
        for (const PropertyDef& d : t.type->properties) // its picture
            if (const std::string image = d.kind == PropertyKind::Image ? t.text(d.key) : std::string(); !image.empty()) {
                drawImageThumb(image, x, ry, rowH, rowH);
                break;
            }
        const uint32_t ink = entry.value > 0 ? th().text : th().textDim;
        overlay_->text(x + rowH + 6 * S, ry + textY, fitText(entry.name, nameW - rowH - 6 * S, S), ink, S);
        if (infoW > 60 * S) { // its type and what its other choices say: "Upgrade for a tag · Attack · Damage per hit"
            std::vector<std::string> parts; // (each once: a tag may be called like the type)
            if (list.types > 1) parts.push_back(typeText(t.type->name));
            for (const PropertyDef& d : t.type->properties) {
                if (!fieldShown(t, d)) continue;
                std::string part;
                if (d.kind == PropertyKind::Template) part = typeText(t.text(d.key));
                else if (d.kind == PropertyKind::Choice && !d.options.empty())
                    if (const PropertyOption& o = d.options[(size_t)std::clamp((int)t.value(d.key, d.value), 0, (int)d.options.size() - 1)]; &o != entry.mark)
                        part = typeText(o.name);
                if (!part.empty() && std::ranges::find(parts, part) == parts.end()) parts.push_back(std::move(part));
            }
            std::string info;
            for (const std::string& part : parts) info += (info.empty() ? "" : "  ·  ") + part;
            overlay_->text(infoX, ry + textY, fitText(info, infoW, S * 0.9f), th().textDim, S * 0.9f);
        }
        if (entry.mark) {
            const float dot = std::round(10 * S);
            if (entry.mark->color) overlay_->rect(markX, ry + (rowH - dot) * 0.5f, dot, dot, (*entry.mark->color << 8) | 0xFF);
            const float textX = markX + dot + 6 * S, room = markW - dot - 18 * S;
            if (t.ofPackage()) {
                overlay_->text(textX + 8 * S, ry + textY, fitText(typeText(entry.mark->name), room - 8 * S, S), ink, S);
            } else {
                std::vector<DropItem> items;
                for (const PropertyOption& o : entry.markDef->options)
                    items.push_back({.value = o.key, .label = typeText(o.name), .color = o.color});
                std::string chosen;
                if (dropField("share " + t.name + "/" + entry.markDef->key, typeText(entry.mark->name), entry.mark->key, std::move(items),
                              textX, ry, room, rowH, chosen)) {
                    const auto at = std::ranges::find(entry.markDef->options, chosen, &PropertyOption::key);
                    if (at != entry.markDef->options.end()) t.set(entry.markDef->key, (double)(at - entry.markDef->options.begin()));
                    projectChanged();
                }
            }
        }
        if (hot) {
            hint_ = trf("Open the template \"{}\"", t.name);
            if (in.wasMouseClicked()) {
                openTab(Workspace::Templates, std::string(t.name));
                return;
            }
        }
        for (const Entry::Number& number : entry.numbers)
            if (number.of.empty()) numberCell(*number.def, columnX(*number.def));
        numberCell(def, weightX);
        const float part = list.sum > 0 ? (float)(std::max(0.0, entry.value) / list.sum) : 0;
        overlay_->text(shareX, ry + textY, shareText(entry.value, def.share), ink, S);
        if (barW > 0) { // (as long as the most frequent one of its list fills it)
            float most = 0;
            for (const Entry& other : list.entries) most = std::max(most, (float)other.value);
            const float full = most > 0 ? part * (float)list.sum / most : 0;
            overlay_->rect(shareX + shareW, ry + rowH * 0.3f, barW, rowH * 0.4f, th().border);
            overlay_->rect(shareX + shareW, ry + rowH * 0.3f, std::clamp(barW * full, 0.0f, barW), rowH * 0.4f,
                           entry.mark && entry.mark->color ? (*entry.mark->color << 8) | 0xFF : th().accent);
        }
    }
}

// Script steps: new-type NAME (a new one with its first template), type-field KEY_OF_TYPE KEY KIND STANDARD MIN MAX UNIT NAME
// [HELP [TYPE]] (TYPE: of the templates a field of the kind template takes; new, or in place of the one with this key), type-placed KEY_OF_TYPE 0|1, type-page table|fields, type-column N,
// type-share KEY_OF_TYPE KEY LIST (the weight counts in this list, "-" = in none), type-listed KEY_OF_TYPE KEY 0|1, shares [NAME] (the view of the weights), shares-sort 0|1|2, shares-scroll UNITS,
// shares-list TEMPLATE KEY [OPTION] (opens the list of a choice there, or chooses this one)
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
    } else if (w[0] == "type-placed" && w.size() > 2) {
        if (const TemplateType type = project_.findType(w[1])) {
            BaseTypeDef next = *type;
            next.placed = w[2] != "0";
            std::string problem;
            if (!project_.setType(type->key, std::move(next), problem)) logInfo("Editor script: {}", problem);
            projectChanged();
        }
    } else if (w[0] == "type-page" && w.size() > 1) {
        typeFieldsShown_ = w[1] == "fields";
    } else if (w[0] == "type-share" && w.size() > 3) {
        if (const TemplateType type = project_.findType(w[1])) {
            BaseTypeDef next = *type;
            for (PropertyDef& def : next.properties)
                if (def.key == w[2]) def.share = w[3] == "-" ? std::string() : w[3];
            std::string problem;
            if (!project_.setType(type->key, std::move(next), problem)) logInfo("Editor script: {}", problem);
            projectChanged();
        }
    } else if (w[0] == "type-listed" && w.size() > 3) {
        if (const TemplateType type = project_.findType(w[1])) {
            BaseTypeDef next = *type;
            for (PropertyDef& def : next.properties)
                if (def.key == w[2]) def.listed = w[3] != "0";
            std::string problem;
            if (!project_.setType(type->key, std::move(next), problem)) logInfo("Editor script: {}", problem);
            projectChanged();
        }
    } else if (w[0] == "shares") {
        const std::vector<std::string> fields = shareFields();
        if (fields.empty()) return logInfo("Editor script: no field is a weight"), true;
        if (workspace_ != Workspace::Templates && !project_.templates.empty()) openTab(Workspace::Templates, project_.templates[0].name);
        openShares(w.size() > 1 ? w[1] : fields[0]);
    } else if (w[0] == "shares-sort" && w.size() > 1) {
        shareSort_ = std::atoi(w[1].c_str());
        shareWeights_.clear();
    } else if (w[0] == "shares-scroll" && w.size() > 1) {
        shareScroll_ = (float)std::atof(w[1].c_str()) * s();
    } else if (w[0] == "shares-list" && w.size() > 2) {
        const std::string id = "share " + w[1] + "/" + w[2];
        if (w.size() > 3) dropChosenId_ = id, dropChosen_ = w[3];
        else openDropList(id);
    } else if (w[0] == "type-column" && w.size() > 1) {
        typeColumn_ = std::atoi(w[1].c_str());
    } else {
        return false;
    }
    return true;
}
