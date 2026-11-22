// Logik des Spielmodus auf dem Server (logic/Project.h): lädt das Projekt, übersetzt den Graphen, meldet ihm die
// Ereignisse der Partie und führt die Knoten aus, die etwas in der Spielwelt tun oder abfragen (LogicFn).
// Teil der Klasse Server (Server.h); die Bausteine selbst (Gegner, Nexus, Betten) stehen in ServerDefense.cpp.
//
// Ereignisse werden nur vorgemerkt (fireLogic) und an festen Stellen des Ticks ausgeführt (runLogic) – nie mitten in
// der Schleife über die Gegner, denn eine Regel darf z. B. alle Gegner entfernen.
#include "server/Server.h"

#include <algorithm>
#include <cmath>

#include "server/ServerLog.h"

namespace {
// "{}" im Text durch die Zahl ersetzen (ganze Zahlen ohne Nachkommastellen)
std::string withNumber(const std::string& text, double number) {
    const size_t at = text.find("{}");
    if (at == std::string::npos) return text;
    return text.substr(0, at) + numberText(number) + text.substr(at + 2);
}
} // namespace

void Server::loadProject() {
    std::string note;
    project_ = Project::forName(store_.project(), note);
    serverLog("{}", note);
    std::vector<LogicError> errors;
    LogicProgram program = project_.compile(errors);
    for (const LogicError& e : errors) serverLog("FEHLER in der Logik (Knoten {}): {}", e.node, e.text);
    if (!errors.empty() || project_.mode.phases.empty()) {
        // Ein Projekt mit Fehlern darf den Server nicht ohne Regeln lassen: das eingebaute Beispiel läuft immer
        serverLog("Das Projekt \"{}\" hat Fehler - es gilt das eingebaute Beispiel", project_.name);
        project_ = Project::builtinDefense();
        program = project_.compile(errors);
    }
    serverLog("Spielmodus \"{}\": {} Knoten -> {} Wörter Bytecode, {} Regeln, {} Vorlagen", project_.mode.name,
              program.nodeCount, program.code.size(), program.entries.size(), project_.templates.size());
    logic_.load(std::move(program));
    monsterDefs_ = project_.monsterDefs();
    wave_ = templateWave(0);
    buildContent(); // die Clients bekommen genau diese Vorlagen (und die Karte)
}

Server::WaveValues Server::templateWave(int kind) const {
    WaveValues w;
    if (kind < 0 || (size_t)kind >= project_.templates.size()) return w;
    const AssetTemplate& t = project_.templates[(size_t)kind];
    w.kind = (uint8_t)kind;
    w.health = std::max(1, (int)std::lround(t.value("Leben", 55)));
    w.damage = (int)std::lround(t.value("Schaden", 7));
    w.nexusDamage = (int)std::lround(t.value("Schaden am Nexus", 3));
    w.speed = (float)t.value("Tempo", 0.45);
    return w;
}

void Server::fireLogic(LogicEvent event, std::initializer_list<double> args) {
    PendingEvent e{.event = event};
    for (double a : args)
        if (e.count < std::size(e.args)) e.args[e.count++] = a;
    logicQueue_.push_back(e);
}

void Server::runLogic(double now) {
    logicNow_ = now;
    // Regeln lösen weitere Ereignisse aus (Phase wechseln -> Phase beginnt); höchstens 64 je Durchgang, falls sich
    // zwei Regeln gegenseitig auslösen
    for (size_t i = 0; i < logicQueue_.size() && i < 64; ++i) {
        const PendingEvent e = logicQueue_[i]; // Kopie: die Knoten hängen neue an
        logic_.run(e.event, std::span<const double>(e.args, e.count), *this);
    }
    logicQueue_.clear();
    if (logic_.takeVariablesChanged()) syncShownVariables();
    if (defenseSave_) {
        defenseSave_ = false;
        saveDefense();
    }
}

void Server::syncShownVariables() {
    for (const LogicProgram::Variable& v : logic_.program().variables) {
        if (v.show == LogicVariable::Show::None) continue;
        const uint8_t value = (uint8_t)std::clamp(logic_.value(v), 0.0, 255.0);
        uint8_t& shown = v.show == LogicVariable::Show::Round ? defense_.round : defense_.rounds;
        if (shown != value) defenseDirty_ = true;
        shown = value;
    }
}

void Server::enterPhase(int phase, float seconds, bool announce) {
    phase = std::clamp(phase, 0, (int)project_.mode.phases.size() - 1);
    const ModePhase& p = project_.mode.phases[(size_t)phase];
    phaseIndex_ = phase;
    if (p.kind != DefensePhase::Attack) { // ein Kampf wird nicht gespeichert: nach dem Laden gilt die Phase davor
        resumePhase_ = phase;
        resumeSeconds_ = seconds;
    }
    defense_.phase = p.kind;
    defense_.secondsLeft = seconds < 0 ? -1.0f : seconds;
    timeUpFired_ = false;
    allReady_ = false;
    for (Client& c : clients_) c.ready = false; // die Abstimmung beginnt in jeder Phase neu
    ++defense_.changes;                        // Meldung bei allen
    defenseDirty_ = true;
    if (!announce) return;
    serverLog("Phase: {}{}", p.name, seconds < 0 ? std::string() : std::format(" ({:.0f} s)", seconds));
    fireLogic(LogicEvent::PhaseBegin, {(double)phase});
    defenseSave_ = true;
}

std::string Server::skipPhase(double now) {
    const DefensePhase kind = defense_.phase;
    if (kind == DefensePhase::Won || kind == DefensePhase::Lost) return {};
    // Wie die Spieler bzw. die Uhr es täten: in der Vorbereitung "alle bereit", sonst "Zeit um"
    if (kind == DefensePhase::Attack) fireLogic(LogicEvent::PhaseTimeUp, {(double)phaseIndex_});
    else fireLogic(LogicEvent::AllReady);
    runLogic(now);
    if (defense_.phase == DefensePhase::Attack && kind != DefensePhase::Attack) nextSpawnAt_ = now; // Tests: gleich der erste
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
        if (t.interval > 0) t.at = now + t.interval, ++i;
        else timers_.erase(timers_.begin() + (std::ptrdiff_t)i);
    }
}

// Die Knoten, die etwas in der Spielwelt tun oder abfragen. in/out: Anschlüsse in der Reihenfolge des Katalogs
// (LogicNodes.cpp), ein Ort belegt zwei Werte (x, z)
void Server::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    const double now = logicNow_;
    auto player = [&](double id) -> Client* {
        const int i = (int)id;
        return i >= 0 && (size_t)i < clients_.size() && clients_[(size_t)i].active && !clients_[(size_t)i].npc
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
        const int full = maxHealth(c.inventory.equipment());
        if (!c.life.alive()) {
            if (!alsoDefeated) return;
            c.state = bedSpawn(c);
            respawn(c.life, full, now);
        }
        c.life.health = full;
    };

    switch (fn) {
    case LogicFn::NextPlayer:
        out[0] = -1;
        for (size_t i = (size_t)std::max(0.0, in[0] + 1); i < clients_.size(); ++i)
            if (clients_[i].active && !clients_[i].npc) {
                out[0] = (double)i;
                break;
            }
        break;
    case LogicFn::StartTimer: {
        const int name = (int)in[0];
        std::erase_if(timers_, [&](const LogicTimer& t) { return t.name == name; });
        const float seconds = (float)std::max(in[1], 0.1); // nie öfter als zehnmal je Sekunde
        if (timers_.size() < 64) timers_.push_back({name, now + seconds, in[2] != 0 ? seconds : 0.0f});
        break;
    }
    case LogicFn::StopTimer: std::erase_if(timers_, [&](const LogicTimer& t) { return t.name == (int)in[0]; }); break;
    case LogicFn::SetPhase: enterPhase((int)in[0], (float)in[1], true); break;
    case LogicFn::CurrentPhase: out[0] = phaseIndex_; break;
    case LogicFn::PhaseSecondsLeft: out[0] = defense_.secondsLeft; break;
    case LogicFn::Announce: addChatLine(ChatLine::Kind::System, "", withNumber(text(in[0]), in[1]), now); break;
    case LogicFn::LogLine: serverLog("{}", withNumber(text(in[0]), in[1])); break;
    case LogicFn::SettingRounds: out[0] = roundCount(world_.settings()); break;
    case LogicFn::SettingDifficulty: out[0] = difficultyFactor(world_.settings()); break;
    case LogicFn::SettingPrepareSeconds: out[0] = prepareSeconds(world_.settings()); break;

    case LogicFn::PlayerCount: out[0] = activeCount(); break;
    case LogicFn::HealAllPlayers:
        for (Client& c : clients_)
            if (c.active && !c.npc) heal(c, in[0] != 0);
        break;
    case LogicFn::AllPlayersToBeds:
        for (Client& c : clients_) {
            if (!c.active || c.npc || !c.life.alive()) continue;
            c.state = bedSpawn(c);
            ++c.life.lives; // Sprung (nicht interpolieren)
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
            if (c.active && !c.npc) give(c, in[0], in[1]);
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
        if (in[5] > 0) wave_.nexusDamage = (int)std::min(in[5], 1000.0);
        if (in[6] > 0) wave_.speed = (float)std::min(in[6], 2.0);
        monstersToSpawn_ = (int)std::clamp(in[1], 0.0, 250.0);
        nextSpawnAt_ = now + 1.0;
        waveActive_ = monstersToSpawn_ > 0;
        defense_.enemiesLeft = (uint8_t)std::min(monstersToSpawn_ + waveMonsters(), 255);
        defenseDirty_ = true;
        serverLog("Runde {} von {}: {} {} ziehen aus dem Dorf bei ({:.0f}, {:.0f}) zum Nexus (Leben {}, Schaden {})",
                  defense_.round, defense_.rounds, monstersToSpawn_, monsterDefs_[wave_.kind].name, defense_.villageX,
                  defense_.villageZ, wave_.health, wave_.damage);
        break;
    }
    case LogicFn::PlaceVillage: {
        const Vec3 village = villageFor(world_, world_.seed(), (int)in[0]);
        out[0] = defense_.villageX = village.x;
        out[1] = defense_.villageZ = village.z;
        defenseDirty_ = true;
        break;
    }
    case LogicFn::SpawnEnemy: {
        out[0] = -1;
        if ((int)monsters_.size() >= kMaxMonsters) break;
        const WaveValues keep = wave_;
        wave_ = templateWave((int)in[0]);
        spawnMonsterAt((float)in[1], (float)in[2], now);
        wave_ = keep;
        out[0] = monsters_.back().id;
        defenseDirty_ = true;
        break;
    }
    case LogicFn::RemoveAllEnemies: // die Wachen der Karte bleiben stehen
        std::erase_if(monsters_, [](const Monster& m) { return !m.guard; });
        monstersToSpawn_ = 0;
        waveActive_ = false;
        defense_.enemiesLeft = 0;
        defenseDirty_ = true;
        break;
    case LogicFn::EnemyCount: out[0] = waveMonsters() + monstersToSpawn_; break;
    case LogicFn::GuardCount: out[0] = guardCount(); break;
    case LogicFn::ResetGuards:
        guardsDefeated_.clear();
        placeGuards();
        defenseDirty_ = true;
        defenseSave_ = true;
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
            const uint8_t powers = c.state.powers, figure = c.state.figure; // Fähigkeiten nimmt nur "Fähigkeiten nehmen"
            const int full = maxHealth(c.inventory.equipment());
            c.state = nexusSpawn();
            c.state.powers = powers;
            c.state.figure = figure;
            if (c.life.alive()) ++c.life.lives; // Sprung (nicht interpolieren)
            else respawn(c.life, full, now);
            c.life.health = full;
            c.fell = c.atGoal = false;
        }
        break;
    case LogicFn::GivePower:
        if (Client* c = player(in[0])) {
            c->state.powers |= (uint8_t)(1u << (std::clamp((int)in[1], 1, 8) - 1));
            c->powersUntil = in[2] > 0 ? now + in[2] : 0.0;
        }
        break;
    case LogicFn::TakePowers:
        if (Client* c = player(in[0])) {
            c->state.powers = 0;
            c->powersUntil = 0;
        }
        break;
    case LogicFn::HurtPlayer:
        if (Client* c = player(in[0]); c && c->life.alive() && in[1] > 0) {
            if (applyHit(c->life, (int)std::min(in[1], 100000.0), kNoAttacker, now)) {
                c->life.respawnAt = now + kDefenseRespawnSeconds;
                fireLogic(LogicEvent::PlayerDefeated, {in[0]});
            }
        }
        break;

    case LogicFn::NexusHealth: out[0] = defense_.nexusHealth; break;
    case LogicFn::SetNexusHealth:
        defense_.nexusHealth = (uint16_t)std::clamp(in[0], 0.0, (double)kNexusHealth);
        defenseDirty_ = true;
        break;
    case LogicFn::SetNexusMovable:
        nexusAllowed_ = in[0] != 0;
        defense_.nexusMovable = nexusAllowed_ && !nexusMoved_;
        defenseDirty_ = true;
        break;
    case LogicFn::NexusPlace:
        out[0] = defense_.nexusX;
        out[1] = defense_.nexusZ;
        break;
    case LogicFn::Random: out[0] = in[0] + (in[1] - in[0]) * rng_.uniform(); break;
    case LogicFn::Count: break;
    }
}
