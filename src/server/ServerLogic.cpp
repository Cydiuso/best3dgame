// Logic of the game mode on the server (logic/Project.h): loads the project, compiles the graph, reports the events of
// the match to it and executes the nodes that do or query something in the game world (LogicFn).
// Part of the class Server (Server.h); the building blocks themselves are in ServerMatch.cpp (enemies) and
// ServerStructures.cpp (structures).
//
// Events are only queued (fireLogic) and executed at fixed points of the tick (runLogic) – never in the middle of the
// loop over the enemies, because a rule may e.g. remove all enemies.
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "logic/LogicWatch.h"
#include "server/ServerLog.h"

namespace {
// Replace "{}" in the text with the number (whole numbers without decimals)
std::string withNumber(const std::string& text, double number) {
    const size_t at = text.find("{}");
    if (at == std::string::npos) return text;
    return text.substr(0, at) + numberText(number) + text.substr(at + 2);
}

void logErrors(const Rune& rune, const std::vector<LogicError>& errors) {
    for (const LogicError& e : errors) // (the text of an error in a script names its line)
        if (rune.isScript()) serverLog("ERROR in the script \"{}\": {}", rune.path, plainText(e.text));
        else serverLog("ERROR in the rune \"{}\" (node {}): {}", rune.path, e.node, plainText(e.text));
}

// What a compiled rune or script consists of, for the log
std::string sizeOf(const LogicProgram& program) {
    if (program.script) return std::format("script of {} lines, {} rules", program.nodeCount, program.entries.size());
    return std::format("{} nodes -> {} words of bytecode, {} rules", program.nodeCount, program.code.size(), program.entries.size());
}
} // namespace

void Server::loadProject() {
    std::string note;
    project_ = Project::ofWorld(projectOfWorld(store_.settings(), store_.project()), store_.settings().match, note);
    serverLog("{}", note);
    projectProblems_.clear();
    if (!project_.problem.empty()) projectProblems_.push_back(project_.problem);
    if (world_.settings().bare && !project_.name.empty()) {
        serverLog("ERROR: the project \"{}\" has no landscape template \"{}\" - a flat bare ground applies", project_.name,
                  scene_ && !scene_->landscape.empty() ? scene_->landscape : project_.landscape);
        projectProblems_.push_back(trKey("The project of this world names a landscape it does not have - the match plays on a flat ground."));
    }
    if (const AssetTemplate* ground = project_.findLandscape(scene_ && !scene_->landscape.empty() ? scene_->landscape : project_.landscape);
        ground && ground->text("plants").size() > WorldSettings::kMaxPlantsText)
        projectProblems_.push_back(packText("The list of plants of the landscape \"{}\" is too long - its last ones do not grow.", ground->name));
    if (const std::vector<std::string> missing = project_.missingTemplates(); !missing.empty()) {
        for (const std::string& name : missing) serverLog("ERROR: the project \"{}\" uses the template \"{}\", which no package of it has", project_.name, name);
        projectProblems_.push_back(trKey("The project of this world uses templates of a package that are not there (see the server log)."));
    }
    // A match always is in one of its phases
    if (project_.mode.phases.empty()) project_.mode.phases.push_back({"Match", PhaseKind::Attack});
    // The runes of the match, each compiled with the texts of those before it, so all know a timer or volume name by
    // the same number. A rune with errors (or one that is named and missing) does not run – the rest of the project
    // does. Nothing else takes its place: the players are told (projectProblems_)
    // Live objects of the map (scene/LiveObjects.h): found first, because each can have a rune of its own
    live_.clear();
    live_.models = Project::modelFilesOf(project_.templates);
    if (scene_) live_.load(*scene_, world_.terrain());
    std::vector<LogicProgram> programs;
    std::vector<LogicScope> scopes;
    auto compileAll = [&]() {
        programs.clear();
        scopes.clear();
        logicRunes_.clear();
        mapRune_.clear();
        std::vector<std::string> texts;
        bool allRun = true;
        const std::string mapRune = scene_ ? scene_->rune : std::string();
        for (const std::string& path : project_.matchRunes(mapRune)) {
            const bool ofMap = !project_.runsInProject(path);
            const Rune* rune = project_.findRune(path);
            if (!rune) {
                if (ofMap) serverLog("The map names the rune \"{}\" - the project \"{}\" has none of that name", path, project_.name);
                else serverLog("The project \"{}\" names the rune \"{}\", which does not exist", project_.name, path);
                allRun = false;
                continue;
            }
            std::vector<LogicError> errors;
            LogicProgram program = project_.compileRune(*rune, errors, texts);
            logErrors(*rune, errors);
            if (!errors.empty()) {
                serverLog("The rune \"{}\"{} has errors - it does not run", path, ofMap ? " of the map" : "");
                allRun = false;
                continue;
            }
            serverLog("Rune \"{}\"{}: {}", path, ofMap ? " of the map" : "", sizeOf(program));
            texts = program.texts; // those before keep their numbers
            if (ofMap) mapRune_ = path;
            logicRunes_.push_back(path);
            programs.push_back(std::move(program));
            scopes.push_back({});
        }
        // Runes that belong to something: the behavior of the enemies of templates (property "behavior") and the runes
        // of single objects of the map. With errors or missing they only do not run
        auto compileOwned = [&](const std::string& path, std::string_view owner) -> std::optional<LogicProgram> {
            const Rune* rune = project_.findRune(path);
            if (!rune || rune->kind != RuneKind::Logic) {
                serverLog("{} names the rune \"{}\" - the project \"{}\" has no logic rune of that name", owner, path, project_.name);
                allRun = false;
                return std::nullopt;
            }
            std::vector<LogicError> errors;
            LogicProgram program = project_.compileRune(*rune, errors, texts);
            logErrors(*rune, errors);
            if (!errors.empty()) {
                serverLog("The rune \"{}\" has errors - it does not run", path);
                allRun = false;
                return std::nullopt;
            }
            texts = program.texts;
            return program;
        };
        for (const std::string& path : project_.behaviorRunes()) {
            LogicScope scope;
            std::string names;
            for (size_t t = 0; t < project_.templates.size() && t < 64; ++t)
                if (project_.templates[t].text("behavior") == path) {
                    scope.templates |= 1ull << t;
                    names += (names.empty() ? "" : ", ") + project_.templates[t].name;
                }
            if (std::find(logicRunes_.begin(), logicRunes_.end(), path) != logicRunes_.end()) continue; // runs anyway
            if (std::optional<LogicProgram> program = compileOwned(path, "A template")) {
                serverLog("Rune \"{}\" as the behavior of {}: {}", path, names, sizeOf(*program));
                logicRunes_.push_back(path);
                programs.push_back(std::move(*program));
                scopes.push_back(scope);
            }
        }
        std::vector<std::pair<std::string, LogicProgram>> ofObjects; // compiled once per rune, one program per object
        for (size_t i = 0; i < live_.objects().size(); ++i) {
            const LiveObject& o = live_.objects()[i];
            if (o.rune.empty()) continue;
            auto known = std::ranges::find_if(ofObjects, [&](const auto& entry) { return entry.first == o.rune; });
            if (known == ofObjects.end()) {
                std::optional<LogicProgram> program = compileOwned(o.rune, std::format("The object \"{}\" of the map", o.name));
                if (!program) {
                    ofObjects.emplace_back(o.rune, LogicProgram{}); // (do not report it once per object)
                    continue;
                }
                serverLog("Rune \"{}\" of objects of the map: {}", o.rune, sizeOf(*program));
                ofObjects.emplace_back(o.rune, std::move(*program));
                known = ofObjects.end() - 1;
            }
            if (known->second.code.empty()) continue;
            logicRunes_.push_back(std::format("{} @ {}", o.rune, o.name));
            programs.push_back(known->second);
            scopes.push_back({.object = (int)i});
        }
        for (LogicProgram& program : programs) program.texts = texts;
        logicTexts_ = std::move(texts);
        return allRun;
    };
    SlowPart part("server: compiling the rules");
    const bool allRun = compileAll();
    part.next("server: templates and looks");
    if (!allRun) {
        serverLog("ERROR: the project \"{}\" has runes that do not run - the rest of it applies", project_.name);
        projectProblems_.push_back(trKey("The project of this world has runes with errors - they do not run (see the server log)."));
    }
    resolveSettings();
    takeCatalogs();
    serverLog("Game mode \"{}\": {} phases, {} runes, {} templates ({} items, {} recipes, {} kinds of gathering spots)",
              project_.mode.name, project_.mode.phases.size(), programs.size(), project_.templates.size(),
              items_->items.size(), recipes_.size(),
              std::ranges::count_if(gatherDefs_, [](const GatherDef& d) { return d.gather; }));
    for (const Recipe& r : recipes_)
        if (r.result == 0) serverLog("Recipe \"{}\": its result is no item of the project - it cannot be made", r.name);
    // (the network has 6 bits for the kind of an enemy: its template must be one of the first 64)
    for (size_t t = 64; t < project_.templates.size(); ++t)
        if (project_.templates[t].base == "enemy") {
            serverLog("ERROR: the enemy template \"{}\" is number {} - enemy templates must be among the first 64",
                      project_.templates[t].name, t + 1);
            projectProblems_.push_back(trKey("The project of this world has an enemy template behind its 64th template - move it up (see the server log)."));
            break;
        }
    // Characters and cameras: the map's or the project's as the default, then all of them (the logic switches)
    styles_ = project_.playStyles(scene_ ? scene_->character : std::string(), scene_ ? scene_->camera : std::string());
    for (Client& c : clients_) c.character = c.camera = 0;
    serverLog("Character \"{}\" ({}), camera \"{}\" ({}); {} characters, {} cameras to switch to",
              styles_.character(0).name.empty() ? "standard" : styles_.character(0).name,
              movementKey(styles_.character(0).movement), styles_.camera(0).name.empty() ? "standard" : styles_.camera(0).name,
              cameraViewKey(styles_.camera(0).view), styles_.characters.size() - 1, styles_.cameras.size() - 1);
    std::vector<std::string> report;
    characterGraphs_.load(styles_, &report); // what a character does per step (rules/CharacterGraph.h)
    for (const std::string& line : report) serverLog("{}", line);
    if (!styles_.screen.name.empty())
        serverLog("Screen rune \"{}\": {} nodes, {} scripts", styles_.screen.name, styles_.screen.graph.nodes.size(),
                  styles_.screen.scripts.scripts.size());
    logics_.assign(programs.size(), LogicVm());
    for (size_t i = 0; i < programs.size(); ++i) logics_[i].load(std::move(programs[i]));
    // Played in the editor: it watches which nodes run (logic/LogicWatch.h); otherwise nothing is noted
    for (LogicVm& vm : logics_) vm.setWatched(LogicWatch::active());
    logicScopes_ = std::move(scopes);
    for (Client& c : clients_) c.screenDirty = true;
    wave_ = templateWave(0);
    part.next("server: the content for the clients");
    buildContent(); // the clients get exactly these templates (and the map)
}

// Items, recipes and gathering spots of the project (a project without such templates has none), enemies, structures.
// The catalogs are those of the calling thread: of the server's once it runs
void Server::takeCatalogs() {
    items_ = Project::itemCatalogOf(project_.templates);
    useItems(items_);
    races_ = Project::raceCatalogOf(project_.templates);
    useRaces(races_);
    figures_ = Project::figureCatalogOf(project_.templates);
    useFigures(figures_);
    factions_ = Project::factionCatalogOf(project_.templates, scene_ ? &*scene_ : nullptr);
    useFactions(factions_);
    recipes_ = Project::recipesOf(project_.templates);
    gatherDefs_ = Project::gatherDefsOf(project_.templates);
    monsterDefs_ = project_.monsterDefs();
    structureDefs_ = project_.structureDefs();
    if (structureDefs_.empty()) structureDefs_.push_back({}); // (defOf never looks into an empty list)
}

bool Server::changeTemplates(std::span<const TemplateChange> changes, std::string& problem) {
    const auto start = std::chrono::steady_clock::now();
    std::vector<TemplateChange> taken;
    problem.clear();
    for (const TemplateChange& change : changes) {
        const int index = project_.templateIndex(change.name);
        const AssetTemplate* t = index < 0 ? nullptr : &project_.templates[(size_t)index];
        const TemplateProperty* p = t ? t->find(change.property) : nullptr;
        if (!p) {
            problem = std::format("There is no value \"{}\" of a template \"{}\".", change.property, change.name);
            continue;
        }
        if (!std::isfinite(change.value)) {
            problem = std::format("\"{}\" is no number a template can have.", change.value);
            continue;
        }
        // (of several changes of one value in a batch the last one counts, also when it brings back what was there)
        const auto earlier = [&] { std::erase_if(taken, [&](const TemplateChange& c) { return c.name == t->name && c.property == p->name; }); };
        if (p->value == change.value && p->text == change.text) {
            earlier();
            continue;
        }
        const std::string where = std::format("\"{}\" of \"{}\"", p->name, t->name);
        // (a file nobody has here - no client of this match has loaded it)
        bool file = false;
        if (const BaseTypeDef* type = t->def())
            for (const PropertyDef& def : type->properties)
                file |= def.key == p->name && (def.kind == PropertyKind::Image || def.kind == PropertyKind::Model);
        if (!changesWhileRunning(*t, p->name) || change.text.size() > kMaxChangedText || p->name.size() > (size_t)kMaxPropertyBytes) {
            problem = where + " counts from the next start of the world.";
        } else if (file && !change.text.empty() && std::ranges::find(contentFiles_, change.text) == contentFiles_.end()) {
            problem = std::format("{}: the file \"{}\" is not part of this match, it counts from the next start of the world.", where, change.text);
        } else {
            earlier();
            taken.push_back({t->name, p->name, change.value, change.text});
            std::erase_if(templateChanges_, [&](const ChangedValue& c) { return c.index == index && c.property == p->name; });
            templateChanges_.push_back({++templateRevision_, (uint16_t)index, p->name});
        }
    }
    if (taken.empty()) return problem.empty();
    applyTemplateChanges(project_.templates, taken);
    takeCatalogs();
    if (wavesStarted_ == 0) wave_ = templateWave(0); // (the wave that runs keeps its enemies)
    const std::shared_ptr<const TemplateTable> table = Project::templateTableOf(project_.templates);
    addTemplateTexts(*table, logicTexts_);
    for (LogicVm& vm : logics_) vm.setTemplates(table, logicTexts_);
    characterGraphs_.setTemplates(table);
    // (once for all changes until the rules run next: without players they rest)
    if (std::ranges::find(logicQueue_, LogicEvent::TemplatesChanged, &PendingEvent::event) == logicQueue_.end())
        fireLogic(LogicEvent::TemplatesChanged);
    for (const TemplateChange& change : taken)
        serverLog("Templates: \"{}\" of \"{}\" is now {}", change.property, change.name, change.text.empty() ? std::format("{}", change.value) : change.text);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (ms > 4) serverLog("Templates: taking them over took {:.1f} ms", ms);
    return problem.empty();
}

void Server::resolveSettings() {
    const std::vector<MatchSetting>& chosen = store_.settings().match;
    settingValues_.clear();
    std::string line;
    for (const ProjectSetting& setting : project_.settings) {
        const double value = Project::chosenValue(setting, chosen);
        settingValues_.push_back(value);
        const int option = setting.optionOf(value);
        line += std::format("{}{} = {}", line.empty() ? "" : ", ", setting.name, value);
        if (option >= 0 && setting.options[(size_t)option].label != std::format("{}", value))
            line += std::format(" ({})", setting.options[(size_t)option].label);
    }
    if (!line.empty()) serverLog("Settings of the world: {}", line);
    for (const MatchSetting& m : chosen)
        if (!m.name.starts_with("old:") && m.name.find('.') == std::string::npos && !project_.findSetting(m.name))
            serverLog("The world has a number for the setting \"{}\" - the project \"{}\" has no setting of that name", m.name,
                      project_.name);
}

bool Server::setSetting(std::string_view name, double value) {
    const auto it = std::ranges::find_if(project_.settings, [&](const ProjectSetting& s) { return s.name == name; });
    if (it == project_.settings.end()) return false;
    settingValues_[(size_t)(it - project_.settings.begin())] = value;
    // The world keeps it: every setting of the project with its number (and numbers for names the project lacks)
    std::vector<MatchSetting> match;
    for (size_t i = 0; i < project_.settings.size(); ++i) match.push_back({project_.settings[i].name, settingValues_[i]});
    for (const MatchSetting& m : store_.settings().match)
        if (!m.name.starts_with("old:") && !project_.findSetting(m.name)) match.push_back(m);
    std::string error;
    if (!store_.saveMatchSettings(std::move(match), error)) serverLog("ERROR: {}", plainText(error));
    if (!it->sets.empty()) serverLog("The setting \"{}\" sets \"{}\": it applies when the world is started the next time", it->name, it->sets);
    return true;
}

Server::WaveValues Server::templateWave(int kind) const {
    WaveValues w;
    if (kind < 0 || (size_t)kind >= project_.templates.size()) return w;
    const AssetTemplate& t = project_.templates[(size_t)kind];
    w.kind = (uint8_t)kind;
    w.health = std::max(1, (int)std::lround(t.value("health", 55)));
    w.damage = (int)std::lround(t.value("damage", 7));
    w.structureDamage = (int)std::lround(t.value("structure_damage", 3));
    w.speed = (float)t.value("speed", 0.45);
    return w;
}

void Server::applyStyle(Client& c) {
    c.state.character = c.character;
    c.state.camera = c.camera;
    const CharacterStyle& style = styles_.character(c.character);
    if (style.figure != kFigureChoice) { // the character prescribes the figure (or that of the race)
        c.state.figure = defaultFigure(style);
        c.state.pick = defaultPick(style);
        return;
    }
    // A choice: what was chosen if this character offers it, otherwise its default (a driving one: the first vehicle)
    if (const std::span<const uint8_t> offered = figureChoices(style);
        std::ranges::find(offered, c.state.pick) == offered.end()) {
        c.state.pick = defaultPick(style);
        c.state.figure = defaultFigure(style);
    }
}

bool Server::hasChosen(const Client& c) const {
    return c.bot || c.chosen || figureChoices(styles_.character(c.character)).empty();
}

bool Server::setCharacter(Client& c, std::string_view name) {
    const int index = styles_.characterIndex(name);
    if (index < 0) return false;
    if (c.character != (uint8_t)index) {
        // Who is unhurt and rested starts as the new character starts; a hurt one keeps what is left, up to the new most
        const VitalRules& before = vitalsOf(c);
        const EquipmentIds& worn = c.inventory.equipment();
        const bool unhurt = c.life.health >= startHealth(worn, before);
        const bool rested = staminaTenths(c.state.stamina, before) >= staminaCapacity(before);
        c.character = (uint8_t)index;
        if (c.life.alive())
            c.life.health = unhurt ? startHealth(worn, vitalsOf(c)) : std::min(c.life.health, maxHealth(worn, vitalsOf(c)));
        if (rested) c.state.stamina = kFullStamina;
        const CharacterStyle& style = styles_.character(c.character);
        if (style.movement == Movement::Side) { // into the play plane, standing on what is below
            c.state.feet.z = style.side.laneZ;
            c.state.yaw = c.state.yaw >= 0 ? kPi * 0.5f : -kPi * 0.5f;
            c.state.pitch = 0;
        }
        c.state.velForward = c.state.velRight = 0;
        ++c.life.lives; // a jump for the others (do not interpolate)
        serverLog("{} now plays the character {}", c.name, name);
    }
    applyStyle(c);
    return true;
}

bool Server::setCamera(Client& c, std::string_view name) {
    const int index = styles_.cameraIndex(name);
    if (index < 0) return false;
    c.camera = (uint8_t)index;
    applyStyle(c);
    return true;
}

void Server::sendSignal(Client& c, std::string_view name, float number) {
    if (c.bot || c.signals.size() >= 32) return; // (a rule that sends without end: the newest are dropped)
    c.signals.push_back({{.id = c.nextSignal++, .name = std::string(name.substr(0, kMaxSignalNameBytes)), .number = number}, 5});
}

void Server::fireLogic(LogicEvent event, std::initializer_list<double> args) {
    PendingEvent e{.event = event};
    for (double a : args)
        if (e.count < std::size(e.args)) e.args[e.count++] = a;
    logicQueue_.push_back(e);
}

void Server::runLogic(double now) {
    logicNow_ = now;
    // Rules trigger further events (change phase -> phase begins); at most 64 per pass, in case two rules trigger each
    // other
    // (frequent events of many enemies in one tick: up to 256, still microseconds)
    for (size_t i = 0; i < logicQueue_.size() && i < 256; ++i) {
        const PendingEvent e = logicQueue_[i]; // copy: the nodes append new ones
        currentEvent_ = &e;
        for (size_t v = 0; v < logics_.size(); ++v) {
            // Who hears it: the rune of one object only the events of that object, a behavior rune only those of the
            // enemies of its templates, the timer of an object rune only that rune
            const LogicScope& scope = logicScopes_[v];
            if (e.only >= 0 && e.only != (int)v) continue;
            if (e.object >= 0 && scope.object >= 0 && scope.object != e.object) continue;
            if (e.templateKind >= 0 && scope.templates != 0 && !((scope.templates >> e.templateKind) & 1)) continue;
            logicRunning_ = (int)v;
            const bool wellSoFar = logics_[v].stats().aborted == 0;
            logics_[v].run(e.event, std::span<const double>(e.args, e.count), *this);
            if (wellSoFar && logics_[v].stats().aborted > 0) { // (the players are told once: the rules have a mistake)
                serverLog("ERROR in the rune \"{}\": {}", v < logicRunes_.size() ? logicRunes_[v] : "?", plainText(logics_[v].abortText()));
                const std::string told = logics_[v].program().script
                    ? trKey("A script of this world has an error: one of its rules was aborted (see the server log).")
                    : trKey("A rule of this world was aborted: it never ended or nested too deeply (see the server log).");
                if (std::ranges::find(projectProblems_, told) == projectProblems_.end()) {
                    projectProblems_.push_back(told); // (a line of the chat has no room for the whole text)
                    addChatLine(ChatLine::Kind::System, "", told, now);
                }
            }
            if (logics_[v].watched() && !logics_[v].ranNodes().empty()) noteWatched(v);
        }
        logicRunning_ = -1;
        currentEvent_ = nullptr;
    }
    logicQueue_.clear();
    if (!structures_.empty()) sweepStructures(); // what the rules left without health is gone now
    bool changed = false;
    for (LogicVm& vm : logics_) changed |= vm.takeVariablesChanged();
    if (changed)
        for (Client& c : clients_) c.screenDirty = true; // variables shown "for a screen rune" go to the clients
    if (matchSave_) {
        matchSave_ = false;
        saveMatch();
    }
}

// While the script runs it is the program that counts (its timers are its own, not those of the rune that called)
LogicVm* Server::beginScript(std::string_view path) {
    for (size_t v = 0; v < logics_.size(); ++v) {
        if (logicRunes_[v] != path || logicScopes_[v].object >= 0) continue; // (those of objects belong to their object)
        logicCallers_.push_back(logicRunning_);
        logicRunning_ = (int)v;
        return &logics_[v];
    }
    return nullptr;
}

void Server::endScript() {
    logicRunning_ = logicCallers_.back();
    logicCallers_.pop_back();
}

// What the editor watching this match sees of the program that just ran: its nodes and the values of its variables
// (an object rune is noted by the path of the rune – all objects with it together)
void Server::noteWatched(size_t program) {
    const LogicVm& vm = logics_[program];
    const std::string& name = logicRunes_[program];
    std::vector<std::pair<std::string, double>> variables;
    vm.forEachValue([&](const auto&, int, std::string name, double value) { variables.emplace_back(std::move(name), value); });
    LogicWatch::note(std::string_view(name).substr(0, name.find(" @ ")), vm.ranNodes(), std::move(variables));
}

void Server::enterPhase(int phase, float seconds, bool announce) {
    phase = std::clamp(phase, 0, (int)project_.mode.phases.size() - 1);
    const ModePhase& p = project_.mode.phases[(size_t)phase];
    phaseIndex_ = phase;
    if (p.kind != PhaseKind::Attack) { // a fight is not saved: after loading the phase before applies
        resumePhase_ = phase;
        resumeSeconds_ = seconds;
    }
    match_.phase = p.kind;
    match_.secondsLeft = seconds < 0 ? -1.0f : seconds;
    timeUpFired_ = false;
    ++match_.changes; // message to everyone
    matchDirty_ = true;
    if (!announce) return;
    serverLog("Phase: {}{}", p.name, seconds < 0 ? std::string() : std::format(" ({:.0f} s)", seconds));
    fireLogic(LogicEvent::PhaseBegin, {(double)phase});
    matchSave_ = true;
}

std::string Server::skipPhase(double now) {
    const PhaseKind kind = match_.phase;
    if (kind == PhaseKind::Won || kind == PhaseKind::Lost) return {};
    // As the clock would do it: the time of the phase is up (a phase without a limit: its rule for it, if it has one)
    fireLogic(LogicEvent::PhaseTimeUp, {(double)phaseIndex_});
    runLogic(now);
    if (match_.phase == PhaseKind::Attack && kind != PhaseKind::Attack) for (Wave& w : waves_) w.nextAt = now; // tests: the first one right away
    return project_.mode.phases[(size_t)phaseIndex_].name;
}

void Server::updateLogicTimers(double now) {
    for (size_t i = 0; i < timers_.size();) {
        LogicTimer& t = timers_[i];
        if (now < t.at) {
            ++i;
            continue;
        }
        fireLogic(LogicEvent::Timer, {(double)t.name});
        logicQueue_.back().only = t.owner;
        // (counted from when it was due, so that it keeps its pace although the ticks do not hit it exactly; after a long
        // stall it does not make up for everything)
        if (t.interval > 0) t.at = std::max(t.at + t.interval, now - 0.25), ++i;
        else timers_.erase(timers_.begin() + (std::ptrdiff_t)i);
    }
}

// The nodes that do or query something in the game world. in/out: pins in the order of the catalog (LogicNodes.cpp), a
// place occupies two values (x, z)
// (read from the disk once and kept: a rule may ask for its objects one by one)
const Scene* Server::planScene(const std::string& name) {
    const auto [it, fresh] = planScenes_.try_emplace(name);
    if (fresh) {
        std::string error;
        if (std::optional<Scene> scene = loadSceneNamed(name, error, project_.name)) {
            project_.takeStandIns(*scene);
            it->second = std::make_unique<const Scene>(std::move(*scene));
        } else serverLog("ERROR: the rules ask for the scene \"{}\", which cannot be loaded ({})", name, error);
    }
    return it->second.get();
}

void Server::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    const double now = logicNow_;
    auto player = [&](double id) -> Client* {
        const int i = (int)id;
        return i >= 0 && (size_t)i < clients_.size() && clients_[(size_t)i].active
                   ? &clients_[(size_t)i] : nullptr;
    };
    auto text = [&](double index) -> const std::string& {
        static const std::string empty;
        return index >= 0 && (size_t)index < texts.size() ? texts[(size_t)index] : empty;
    };
    auto give = [&](Client& c, double item, double count) {
        if (count < 1 || !findItem((ItemId)item)) return;
        if (addItem(c.inventory, (ItemId)item, (int)std::min(count, 9999.0)) > 0) {
            ++c.inventoryRevision;
            ++c.inventoryGrants;
        }
    };
    auto heal = [&](Client& c, bool alsoDefeated) {
        const int full = maxHealth(c.inventory.equipment(), vitalsOf(c));
        if (!c.life.alive()) {
            if (!alsoDefeated) return;
            c.state = ownSpawn(c);
            respawn(c.life, vitalsOf(c), full, now);
        }
        c.life.health = full;
    };

    switch (fn) {
    case LogicFn::NextPlayer:
        out[0] = -1;
        for (size_t i = (size_t)std::max(0.0, in[0] + 1); i < clients_.size(); ++i)
            if (clients_[i].active) {
                out[0] = (double)i;
                break;
            }
        break;
    case LogicFn::StartTimer: {
        // The timer of an object rune is that object's alone (ten doors with the same rune: ten timers)
        const int name = (int)in[0];
        const int owner = logicRunning_ >= 0 && logicScopes_[(size_t)logicRunning_].object >= 0 ? logicRunning_ : -1;
        std::erase_if(timers_, [&](const LogicTimer& t) { return t.name == name && t.owner == owner; });
        const float seconds = (float)std::max(in[1], (double)kTickDt); // never more often than the server ticks
        if (timers_.size() < 256) timers_.push_back({name, now + seconds, in[2] != 0 ? seconds : 0.0f, owner});
        break;
    }
    case LogicFn::StopTimer: {
        const int owner = logicRunning_ >= 0 && logicScopes_[(size_t)logicRunning_].object >= 0 ? logicRunning_ : -1;
        std::erase_if(timers_, [&](const LogicTimer& t) { return t.name == (int)in[0] && t.owner == owner; });
        break;
    }
    case LogicFn::SetPhase: enterPhase((int)in[0], (float)in[1], true); break;
    case LogicFn::CurrentPhase: out[0] = phaseIndex_; break;
    case LogicFn::PhaseSecondsLeft: out[0] = match_.secondsLeft; break;
    case LogicFn::EndPhase: // queued like the clock would do it (skipPhase would run the rules inside the rules)
        if (match_.phase != PhaseKind::Won && match_.phase != PhaseKind::Lost)
            fireLogic(LogicEvent::PhaseTimeUp, {(double)phaseIndex_});
        break;
    case LogicFn::LetJoin: joinable_ = in[0] != 0; break;
    case LogicFn::TellSearchers:
        for (int i = 0; i < GameAnnouncement::kInfos; ++i) announcement_.info[(size_t)i] = std::isfinite(in[i]) ? (float)in[i] : 0.0f;
        break;
    case LogicFn::RestartMatch: restartRequested_ = true; break; // resetMatch runs the rules itself: after this pass
    case LogicFn::Announce: addChatLine(ChatLine::Kind::System, "", withNumber(text(in[0]), in[1]), now); break;
    case LogicFn::AnnouncePlayer: {
        std::string line = withNumber(text(in[0]), in[2]);
        if (const size_t at = line.find("{name}"); at != std::string::npos) {
            const Client* c = player(in[1]);
            line = line.substr(0, at) + (c ? c->name : std::string("?")) + line.substr(at + 6);
        }
        addChatLine(ChatLine::Kind::System, "", line, now);
        break;
    }
    case LogicFn::LogLine: serverLog("{}", withNumber(text(in[0]), in[1])); break;
    case LogicFn::Setting:
        out[0] = in[0] >= 0 && in[0] < (double)settingValues_.size() ? settingValues_[(size_t)in[0]] : 0.0;
        break;

    case LogicFn::PlayerCount: out[0] = activeCount(); break;
    case LogicFn::HealAllPlayers:
        for (Client& c : clients_)
            if (c.active) heal(c, in[0] != 0);
        break;
    case LogicFn::AllPlayersToStart:
        for (Client& c : clients_) {
            if (!c.active || !c.life.alive()) continue;
            c.state = ownSpawn(c);
            ++c.life.lives; // jump (do not interpolate)
        }
        break;
    case LogicFn::HealPlayer:
        if (Client* c = player(in[0])) heal(*c, false);
        break;
    case LogicFn::GiveItem:
        if (Client* c = player(in[0])) give(*c, in[1], in[2]);
        break;
    case LogicFn::GiveItemToAll:
        for (Client& c : clients_)
            if (c.active) give(c, in[0], in[1]);
        break;
    case LogicFn::PlayerHealth:
        if (const Client* c = player(in[0])) out[0] = std::max(0, c->life.health);
        break;
    case LogicFn::PlayerPlace:
        if (const Client* c = player(in[0])) {
            out[0] = c->state.feet.x;
            out[1] = c->state.feet.z;
        }
        break;

    case LogicFn::StartWave: {
        const WaveValues base = templateWave((int)in[0]);
        wave_ = base;
        wave_.interval = (float)std::clamp(in[2], 0.1, 60.0);
        if (in[3] > 0) wave_.health = (int)std::min(in[3], 60000.0);
        if (in[4] > 0) wave_.damage = (int)std::min(in[4], 10000.0);
        if (in[5] > 0) wave_.structureDamage = (int)std::min(in[5], 1000.0);
        if (in[6] > 0) wave_.speed = (float)std::min(in[6], 2.0);
        const int count = (int)std::clamp(in[1], 0.0, 250.0);
        ++wavesStarted_;
        if (count == 0) break;
        // Where from: the named spawn point; 0 = the placed one, without one those of the map in turn
        const int named = (int)std::clamp(in[7], 0.0, 1000.0);
        const Vec3 place = named > 0 ? enemySpawnFor(world_, world_.seed(), named)
                         : placedSpawn_ ? *placedSpawn_ : enemySpawnFor(world_, world_.seed(), wavesStarted_);
        // (the mark on the minimap and the camp stay at the placed point; without one they follow the wave)
        if (!placedSpawn_) {
            match_.spawnX = place.x;
            match_.spawnZ = place.z;
        }
        if (waves_.size() >= kMaxWaves) waves_.erase(waves_.begin());
        waves_.push_back({.values = wave_, .toSpawn = count, .nextAt = now + 1.0, .x = place.x, .z = place.z});
        waveActive_ = true;
        match_.enemiesLeft = (uint8_t)std::min(enemiesToCome() + waveMonsters(), 255);
        matchDirty_ = true;
        serverLog("Wave: {} {} appear at the spawn point at ({:.0f}, {:.0f}) (health {}, damage {})", count,
                  monsterDefs_[wave_.kind].name, place.x, place.z, wave_.health, wave_.damage);
        break;
    }
    case LogicFn::PlaceEnemySpawn: {
        placedSpawn_ = enemySpawnFor(world_, world_.seed(), (int)in[0]);
        out[0] = match_.spawnX = placedSpawn_->x;
        out[1] = match_.spawnZ = placedSpawn_->z;
        match_.camp = in[1] != 0;
        matchDirty_ = true;
        break;
    }
    case LogicFn::SpawnEnemy: {
        out[0] = -1;
        if ((int)monsters_.size() >= kMaxMonsters) break;
        spawnMonsterAt((float)in[1], (float)in[2], templateWave((int)in[0]), now);
        out[0] = monsters_.back().id;
        monsters_.back().orderPlace = monsters_.back().state.feet;
        matchDirty_ = true;
        break;
    }
    case LogicFn::RemoveAllEnemies: // the guards of the map stay
        std::erase_if(monsters_, [](const Monster& m) { return !m.guard; });
        waves_.clear();
        waveActive_ = false;
        match_.enemiesLeft = 0;
        matchDirty_ = true;
        break;
    case LogicFn::EnemyCount: out[0] = waveMonsters() + enemiesToCome(); break;
    case LogicFn::GuardCount: out[0] = guardCount(); break;
    case LogicFn::ResetGuards:
        guardsDefeated_.clear();
        placeGuards();
        matchDirty_ = true;
        matchSave_ = true;
        break;
    case LogicFn::EnemyPlace:
        for (const Monster& m : monsters_)
            if (m.id == (uint16_t)in[0]) {
                out[0] = m.state.feet.x;
                out[1] = m.state.feet.z;
            }
        break;
    case LogicFn::TemplateProperty:
        if (in[0] >= 0 && (size_t)in[0] < project_.templates.size())
            out[0] = project_.templates[(size_t)in[0]].value(text(in[1]), 0);
        break;

    case LogicFn::SendPlayerToStart:
        if (in[0] >= 0 && (size_t)in[0] < clients_.size() && clients_[(size_t)in[0]].active) {
            Client& c = clients_[(size_t)in[0]];
            const uint8_t powers = c.state.powers, figure = c.state.figure, pick = c.state.pick; // only "Fähigkeiten nehmen" takes powers
            const int full = startHealth(c.inventory.equipment(), vitalsOf(c)); // (a fresh start)
            c.state = startSpawn(&c);
            c.state.powers = powers;
            c.state.figure = figure;
            c.state.pick = pick;
            if (c.life.alive()) ++c.life.lives; // jump (do not interpolate)
            else respawn(c.life, vitalsOf(c), full, now);
            c.life.health = full;
            c.fell = false;
        }
        break;
    case LogicFn::SetPlayerFaction:
        if (Client* c = player(in[0])) setFaction(*c, (int)std::lround(in[1]) - 1);
        break;
    case LogicFn::SetPlayerFigure:
        if (Client* c = player(in[0])) {
            const std::span<const uint8_t> offered = figureChoices(styles_.character(c->character));
            const long place = std::isfinite(in[1]) ? std::lround(in[1]) : 0;
            if (place >= 1 && place <= (long)offered.size()) setFigure(*c, offered[(size_t)place - 1]);
        }
        break;
    case LogicFn::PlayerFigure:
        if (const Client* c = player(in[0])) out[0] = figurePlace(*c);
        break;
    case LogicFn::PlayerFaction:
        if (const Client* c = player(in[0])) out[0] = project_.hasFactions() ? (double)c->faction + 1 : 0;
        break;
    case LogicFn::SendCameraSignal:
        if (Client* c = player(in[0])) sendSignal(*c, text(in[1]), (float)in[2]);
        break;
    case LogicFn::SetCharacter:
        if (Client* c = player(in[0]); c && !setCharacter(*c, text(in[1])))
            serverLog("Logic: there is no character \"{}\" (rune of the kind Character)", text(in[1]));
        break;
    case LogicFn::SetCamera:
        if (Client* c = player(in[0]); c && !setCamera(*c, text(in[1])))
            serverLog("Logic: there is no camera \"{}\" (rune of the kind Camera)", text(in[1]));
        break;
    case LogicFn::GivePower:
        if (Client* c = player(in[0])) givePower(*c, (int)in[1], in[2], now);
        break;
    case LogicFn::TakePowers:
        if (Client* c = player(in[0])) takePower(*c, 0);
        break;
    case LogicFn::HurtPlayer:
        if (Client* c = player(in[0])) hurtPlayer(*c, in[1], nullptr, now);
        break;
    case LogicFn::HurtPlayerBy: // as HurtPlayer, the hit counts for the other player (the client shows where from)
        if (Client* c = player(in[0])) hurtPlayer(*c, in[1], player(in[2]), now);
        break;

    // Structures (ServerStructures.cpp)
    case LogicFn::PlaceStructure: {
        std::string problem;
        out[0] = std::isfinite(in[1]) && std::isfinite(in[2]) &&
                         placeStructure((int)in[0], (float)in[1], (float)in[2], text(in[3]), problem)
                     ? 1 : 0;
        if (out[0] == 0 && !problem.empty())
            serverLog("Logic: the structure \"{}\" cannot stand at ({:.0f}, {:.0f}): {}", text(in[3]), in[1], in[2], problem);
        break;
    }
    case LogicFn::RemoveStructure:
        if (const Structure* s = structureByText(in[0])) removeStructure(s->id);
        break;
    case LogicFn::StructureHealth:
        out[0] = out[1] = out[2] = 0;
        if (const Structure* s = structureByText(in[0])) out[0] = s->health, out[1] = s->maxHealth, out[2] = 1;
        break;
    case LogicFn::SetStructureHealth:
        if (Structure* s = structureByText(in[0]); s && std::isfinite(in[1]))
            setStructureHealth(*s, (int)std::clamp(in[1], 0.0, 65535.0));
        break;
    case LogicFn::StructurePlace:
        out[0] = start_.x, out[1] = start_.z; // (one that does not exist: the start place)
        if (const Structure* s = structureByText(in[0])) out[0] = s->position.x, out[1] = s->position.z;
        break;
    case LogicFn::PlayerPlaceStructure: {
        out[0] = 0;
        Client* c = player(in[0]);
        const int kind = (int)in[1];
        if (!c || kind < 0 || (size_t)kind >= structureDefs_.size() || !structureDefs_[(size_t)kind].structure) break;
        std::string problem;
        const StructureView spot =
            structureInFront(structureDefs_[(size_t)kind], kind, c->state.feet, c->state.yaw, 0, world_.terrain());
        out[0] = buildStructure(*c, spot, problem) ? 1 : 0;
        break;
    }
    case LogicFn::PlayerStructureCount:
        out[0] = 0;
        if (const Client* c = player(in[0])) out[0] = ownedStructures(*c, (int)in[1]);
        break;
    case LogicFn::StartPlace:
        out[0] = start_.x;
        out[1] = start_.z;
        break;
    case LogicFn::SetStartPlace:
        if (std::isfinite(in[0]) && std::isfinite(in[1])) {
            start_ = {(float)std::clamp(in[0], -2000.0, 2000.0), 0, (float)std::clamp(in[1], -2000.0, 2000.0)};
            matchSave_ = true;
        }
        break;
    case LogicFn::Random: out[0] = in[0] + (in[1] - in[0]) * rng_.uniform(); break;
    case LogicFn::PlayerInVolume:
        out[0] = 0;
        if (const Client* c = player(in[0]); c && c->life.alive())
            for (const SceneVolume& v : volumes_)
                if (v.name == text(in[1]) && inVolume(*c, v)) out[0] = 1;
        break;
    case LogicFn::DefeatPlayer:
        if (Client* c = player(in[0]); c && c->life.alive()) {
            // (the rules decide it - a fall into a shaft -, no attack: the protection after a revival or a hit, which
            // guards against attacks, does not hold it off)
            c->life.protectedUntil = 0;
            if (applyHit(c->life, 100000, kNoAttacker, now, vitalsOf(*c).respawnSeconds)) {
                if (in[1] != 0) c->state.sideFlags |= kSideBurst; // (every client sees it: the state goes to all; a
                                                                  // new life starts from a fresh state without it)
                firePlayerDefeated((size_t)(c - clients_.data()));
            }
        }
        break;
    case LogicFn::PlayerBackAfter:
        if (Client* c = player(in[0]); c && !c->life.alive())
            c->life.respawnAt = now + std::clamp(std::isfinite(in[1]) ? in[1] : 0.0, 0.0, 3600.0);
        break;
    case LogicFn::PlayerActionHeld:
        out[0] = 0;
        if (const Client* c = player(in[0])) {
            const int i = styles_.character(c->character).actionIndex(text(in[1]));
            const ActionBits held = currentEvent_ && currentEvent_->actions && currentEvent_->args[0] == in[0]
                                      ? *currentEvent_->actions : c->state.actionsHeld;
            out[0] = i >= 0 && i < kMaxCharacterActions && (held & (1u << i));
        }
        break;
    case LogicFn::GroundProbe: {
        const auto hit = ground_.probe((float)in[0], (float)in[1], (float)in[2], (float)in[3]);
        out[0] = hit.solid;
        out[1] = hit.height != PixelGround::kNone;
        out[2] = out[1] ? hit.height : 0;
        out[3] = hit.frame;
        break;
    }
    case LogicFn::GroundContact: {
        const auto hit = ground_.contact((float)in[0], (float)in[1], (float)in[2]);
        out[0] = hit.touching;
        out[1] = hit.direction;
        out[2] = hit.depth;
        break;
    }
    case LogicFn::StepGroundBody: {
        const auto result = groundPhysics_.step(ground_, {in[0], in[1], in[2], in[3]},
                                                {in[4], in[5], in[6], in[7], in[8], in[9]});
        out[0] = result.body.x;
        out[1] = result.body.y;
        out[2] = result.body.vx;
        out[3] = result.body.vy;
        out[4] = result.resting;
        break;
    }
    case LogicFn::StepGroundBall: {
        const auto result = GroundPhysics::roll(ground_, {in[0], in[1], in[2], in[3]}, {in[4], in[5], in[6], in[7], in[8]});
        out[0] = result.ball.x;
        out[1] = result.ball.y;
        out[2] = result.ball.vx;
        out[3] = result.ball.vy;
        out[4] = result.touching;
        out[5] = result.strike;
        out[6] = result.turned;
        out[7] = result.resting;
        break;
    }
    case LogicFn::StampGround:
        if (std::isfinite(in[6])) {
            out[0] = ground_.stamp((float)in[0], (float)in[1], (float)in[2], (float)in[3], in[4] != 0, (float)in[5],
                                   (uint32_t)std::clamp(in[6], 0., 4294967295.), &groundChanged_);
            // (filled over a picture: nothing changes yet, but it stays when the picture goes)
            if (out[0] > 0 || (in[4] != 0 && !ground_.prints().empty())) groundSave_ = true;
        }
        break;
    case LogicFn::OutlinePoint:
        if (groundOutline_.size() < PixelGround::kOutlinePoints)
            groundOutline_.push_back({(float)in[0], (float)in[1], in[2] != 0});
        out[0] = (double)groundOutline_.size();
        break;
    case LogicFn::FillOutline:
        if (std::isfinite(in[2]))
            out[0] = ground_.outline(groundOutline_, in[0] != 0, (float)in[1], (uint32_t)std::clamp(in[2], 0., 4294967295.), &groundChanged_);
        if (out[0] > 0 || (in[0] != 0 && !ground_.prints().empty())) groundSave_ = true;
        groundOutline_.clear();
        break;
    case LogicFn::SkinOutline:
        if (std::isfinite(in[0]) && std::isfinite(in[1]))
            out[0] = ground_.skinOutline(groundOutline_, (int)std::clamp(in[0], -1., 99.), (uint32_t)std::clamp(in[1], 0., 4294967295.), &groundChanged_);
        if (out[0] > 0) groundSave_ = true;
        groundOutline_.clear();
        break;
    case LogicFn::BackOutline:
        if (std::isfinite(in[1]) && std::isfinite(in[3]))
            out[0] = ground_.backOutline(groundOutline_, in[0] != 0, (int)std::clamp(in[1], -1., 99.), (float)in[2],
                                         (uint32_t)std::clamp(in[3], 0., 4294967295.), &groundChanged_);
        if (out[0] > 0) groundSave_ = true;
        groundOutline_.clear();
        break;
    case LogicFn::CarveBack:
        if (std::isfinite(in[4]))
            out[0] = ground_.carveBack((float)in[0], (float)in[1], (float)in[2], (float)in[3], (uint32_t)std::clamp(in[4], 0., 4294967295.), &groundChanged_);
        if (out[0] > 0) groundSave_ = true;
        break;
    case LogicFn::BackProbe: out[0] = std::abs(in[0]) < 1e6 && std::abs(in[1]) < 1e6 && ground_.backAt((float)in[0], (float)in[1]); break;
    case LogicFn::ClearCrumbs:
        out[0] = ground_.clearCrumbs((float)in[0], &groundChanged_);
        if (out[0] > 0) groundSave_ = true;
        break;
    case LogicFn::AnchorPoint:
        if (groundAnchors_.size() < PixelGround::kAnchors) groundAnchors_.push_back({(float)in[0], (float)in[1], (float)in[2]});
        out[0] = (double)groundAnchors_.size();
        break;
    case LogicFn::LoosenGround: {
        const PixelGround::Loosened loose = loosenGround((float)in[0], (float)in[1]);
        out[0] = loose.pieces, out[1] = loose.pixels;
        break;
    }
    case LogicFn::GroundPiece: askGroundPiece(ground_, in, out); break;
    case LogicFn::MoveGroundPiece: {
        const PixelGround::Moved moved = moveGroundPiece(in[0], in[1], in[2]);
        out[0] = moved.x, out[1] = moved.y, out[2] = moved.blocked;
        break;
    }
    case LogicFn::PieceContact: {
        const auto hit = in[0] >= 1 && in[0] <= PixelGround::kMaxPieces ? ground_.pieceContact((int)in[0], (float)in[1], (float)in[2], (float)in[3])
                                                                        : PixelGround::Contact{};
        out[0] = hit.touching, out[1] = hit.direction, out[2] = hit.depth;
        break;
    }
    case LogicFn::PieceProbe: {
        const auto hit = in[0] >= 1 && in[0] <= PixelGround::kMaxPieces ? ground_.pieceProbe((int)in[0], (float)in[1], (float)in[2], (float)in[3])
                                                                        : PixelGround::PieceProbe{};
        out[0] = hit.found, out[1] = hit.top, out[2] = hit.bottom;
        break;
    }
    case LogicFn::SetGroundPiece: endGroundPiece(in[0], in[1] != 0); break;
    case LogicFn::StampPicture:
        out[0] = in[4] >= 1 && in[4] <= 255
            ? ground_.print((float)in[0], (float)in[1], (float)in[2], (float)in[3], (int)in[4], in[5] != 0, &groundChanged_)
            : 0;
        if (out[0] > 0) groundSave_ = true;
        break;
    case LogicFn::ResetGround:
        if (std::isfinite(in[0])) resetGround(in[0]);
        break;
    case LogicFn::GroundSize:
        out[0] = ground_.left, out[1] = ground_.bottom;
        out[2] = ground_.width() * ground_.pixelSize(), out[3] = ground_.height() * ground_.pixelSize();
        break;
    case LogicFn::LoadGround: {
        const Scene* plan = planScene(text(in[0]));
        out[0] = plan && !plan->ground.empty() && !ground_.empty();
        if (out[0]) { // (a ground may be as before and only have lost its skins)
            const size_t before = groundChanged_.size();
            if (ground_.take(plan->ground, &groundChanged_) > 0 || groundChanged_.size() != before) groundSave_ = true;
        }
        break;
    }
    case LogicFn::SceneCount:
    case LogicFn::SceneObject:
    case LogicFn::SceneGround: askScene(fn, planScene(text(in[0])), world_.terrain(), fn == LogicFn::SceneGround ? std::string_view() : text(in[1]), in, out); break;
    case LogicFn::SceneTried: out[0] = !config_.tryScene.empty() && text(in[0]) == config_.tryScene; break;
    case LogicFn::SaveCopy: {
        std::string error;
        out[0] = !saveCopy(error).empty();
        break;
    }
    case LogicFn::KeepMoment: keepMoment((int)in[0]); break;
    case LogicFn::ShowMoment: out[0] = showMoment((int)in[0]); break;
    case LogicFn::LeaveMoment: out[0] = leaveMoment(); break;
    case LogicFn::ForgetMoment:
        if (in[0] >= 1 && in[0] <= kMoments) moments_[(size_t)in[0] - 1].reset();
        break;
    case LogicFn::KeepGround: out[0] = keepGround(in[0]); break;
    case LogicFn::ShowGround: out[0] = showGround(in[0]); break;
    case LogicFn::ForgetGround: forgetGround(in[0]); break;
    case LogicFn::HasGround: out[0] = hasGround(in[0]); break;
    case LogicFn::RemovePicture:
        out[1] = removePicture(in[0], in[1]);
        out[0] = out[1] > 0;
        break;
    case LogicFn::CarveGround:
        if (std::isfinite(in[0]) && std::isfinite(in[1]) && std::isfinite(in[3]))
            out[0] = carveGround((float)in[0], (float)in[1], (float)in[3]);
        break;
    default: logicCallMore(fn, in, out, texts); break; // objects, behavior, abilities, world (ServerRunes.cpp)
    }
}
