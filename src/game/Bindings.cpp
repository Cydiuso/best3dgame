#include "game/Bindings.h"

#include <algorithm>
#include <format>

#include "core/Text.h"
#include "platform/Input.h"

namespace {
using input::isPad;
// Which commands the list shows: a command -> what the world played must have for it (none = always). Their keys and
// neutral names: rules/PlayStyle.h commandDefs(). A command the project names is listed in any case
struct CommandRule {
    const char*  key;
    BindSection  section;
    bool CommandUse::*needs;
};
// In the order of enum Command
constexpr CommandRule kRules[(size_t)Command::Count] = {
    {"forward", BindSection::Movement, &CommandUse::walks},
    {"back", BindSection::Movement, &CommandUse::back},
    {"left", BindSection::Movement, &CommandUse::walks},
    {"right", BindSection::Movement, &CommandUse::walks},
    {"jump", BindSection::Movement, &CommandUse::walks},
    {"sprint", BindSection::Movement, &CommandUse::sprints},
    {"attack", BindSection::Actions, &CommandUse::strikes},
    {"use", BindSection::Actions, &CommandUse::uses},
    {"character", BindSection::Actions, &CommandUse::bag}, // (or a figure to choose)
    {"players", BindSection::Actions, &CommandUse::players},
    {"hotbar1", BindSection::QuickBar, &CommandUse::bag},
    {"hotbar2", BindSection::QuickBar, &CommandUse::bag},
    {"hotbar3", BindSection::QuickBar, &CommandUse::bag},
    {"hotbar4", BindSection::QuickBar, &CommandUse::bag},
    {"hotbar5", BindSection::QuickBar, &CommandUse::bag},
    {"hotbar6", BindSection::QuickBar, &CommandUse::bag},
    {"build", BindSection::Build, &CommandUse::builds},
    {"build-next", BindSection::Build, &CommandUse::builds},
    {"build-turn", BindSection::Build, &CommandUse::builds},
    {"build-remove", BindSection::Build, &CommandUse::builds},
};

// What some commands are called where the movement is not walking
struct MovementName {
    Movement    movement;
    Command     command;
    const char* name;
};
constexpr MovementName kMovementNames[] = {
    {Movement::Side, Command::Forward, trKey("Jump (second key)")},
    {Movement::Side, Command::Back, trKey("Crouch")},
    {Movement::Drive, Command::Forward, trKey("Accelerate")},
    {Movement::Drive, Command::Back, trKey("Brake / reverse")},
    {Movement::Drive, Command::Left, trKey("Steer left")},
    {Movement::Drive, Command::Right, trKey("Steer right")},
    {Movement::Drive, Command::Jump, trKey("Handbrake")},
};

// Commands of the build mode only apply in its build mode or between the rounds: a key may serve one of them and one of
// the others (Tab: player list and next piece). Everything else is asked at the same time
bool sameContext(BindSection a, BindSection b) { return (a == BindSection::Build) == (b == BindSection::Build); }
} // namespace

const char* bindSectionName(BindSection section) {
    static constexpr const char* kNames[(size_t)BindSection::Count] = {trKey("Movement"), trKey("Actions"), trKey("Quick bar"),
                                                                       trKey("Building##keys"), trKey("Character##keys")};
    return kNames[(size_t)section];
}

Bindings::Bindings(const Input& input) : input_(&input) { rebuild(); }

void Bindings::rebuild() {
    rows_.clear();
    auto add = [&](std::string key, std::string name, BindSection section, const std::array<InputCode, kBindSlots>& standard,
                   bool action, bool used) {
        Row row{.key = std::move(key), .name = std::move(name), .section = section, .standard = standard, .code = standard,
                .action = action, .used = used};
        if (const auto it = saved_.find(row.key); it != saved_.end()) row.code = it->second;
        rows_.push_back(std::move(row));
    };
    const std::span<const CommandDef> defs = commandDefs();
    for (size_t i = 0; i < (size_t)Command::Count; ++i) {
        const CommandRule& rule = kRules[i];
        const CommandStyle* own = nullptr;
        for (const CommandStyle& style : commands_)
            if (style.command == rule.key) own = &style;
        const char* name = defs[i].name;
        for (const MovementName& m : kMovementNames)
            if (m.movement == use_.movement && m.command == (Command)i) name = m.name;
        bool used = own || !rule.needs || use_.*rule.needs;
        if ((Command)i == Command::Character && use_.figures && !use_.bag) used = true, name = trKey("Choose figure");
        add(rule.key, name, rule.section, own && own->ownKeys ? own->keys : defs[i].keys, false, used);
    }
    for (const CharacterAction& action : actions_)
        add("action " + action.name, action.name, BindSection::Character, action.keys, true, true);
    checkStick();
}

void Bindings::checkStick() {
    stickSteers_ = std::ranges::none_of(rows_, [](const Row& row) {
        return row.used && row.code[kPadSlot] >= input::kPadLeftStickUp && row.code[kPadSlot] <= input::kPadLeftStickRight;
    });
}

void Bindings::setProject(std::span<const CommandStyle> commands) {
    if (std::ranges::equal(commands, commands_)) return;
    commands_.assign(commands.begin(), commands.end());
    rebuild();
}

void Bindings::setUse(const CommandUse& use) {
    if (use == use_) return;
    use_ = use;
    rebuild();
}

std::string Bindings::rowName(size_t index) const {
    const Row& row = rows_[index];
    for (const CommandStyle& style : commands_) {
        if (style.command != row.key || style.name.empty()) continue;
        for (const auto& [language, text] : style.names)
            if (language == currentLanguage()) return text;
        return style.name;
    }
    if (row.action) return row.name; // (content of the project: not translated)
    return std::string(tr(row.name));
}

void Bindings::setActions(std::span<const CharacterAction> actions) {
    if (std::ranges::equal(actions, actions_)) return;
    actions_.assign(actions.begin(), actions.end());
    rebuild();
}

bool Bindings::down(const Row& row) const {
    return std::ranges::any_of(row.code, [&](InputCode code) { return code && input_->isCodeDown(code); }) ||
           (stickSteers_ && row.code[kPadSlot] && input_->isStickDown(row.code[kPadSlot]));
}

bool Bindings::pressed(const Row& row) const {
    return std::ranges::any_of(row.code, [&](InputCode code) { return code && input_->wasCodePressed(code); }) ||
           (stickSteers_ && input_->wasStickPressed(row.code[kPadSlot]));
}

bool Bindings::held(Command command) const {
    return forced_[(size_t)command] || down(rows_[(size_t)command]);
}

bool Bindings::pressed(Command command) const {
    if (forcedPressed_[(size_t)command]) return true;
    return pressed(rows_[(size_t)command]);
}

bool Bindings::actionPressed(size_t index) const {
    const size_t row = (size_t)Command::Count + index;
    return row < rows_.size() && input_->isMouseCaptured() && !input_->textMode() && pressed(rows_[row]);
}

bool Bindings::actionHeld(size_t index) const {
    const size_t row = (size_t)Command::Count + index;
    return row < rows_.size() && down(rows_[row]);
}

bool Bindings::actionHeldInMenu(size_t index) const {
    const size_t row = (size_t)Command::Count + index;
    return row < rows_.size() && !input_->textMode() &&
           std::ranges::any_of(rows_[row].code, [&](InputCode code) { return code && input_->isCodeHeld(code); });
}

std::string Bindings::label(Command command) const { return rowLabel((size_t)command); }
std::string Bindings::actionLabel(size_t index) const { return rowLabel((size_t)Command::Count + index); }

std::string Bindings::labelOf(std::string_view key) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].key == key) return rowLabel(i);
    return {};
}

InputCode Bindings::codeOf(std::string_view key) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].key == key) return rowCode(i);
    return input::kNone;
}

InputCode Bindings::rowCode(size_t index) const {
    if (index >= rows_.size()) return input::kNone;
    const Row& row = rows_[index];
    if (input_->padActive() && row.code[kPadSlot]) return row.code[kPadSlot];
    for (InputCode code : row.code)
        if (code) return code;
    return input::kNone;
}

bool Bindings::padActive() const { return input_->padActive(); }

std::string Bindings::rowLabel(size_t index) const {
    const InputCode code = rowCode(index);
    return code ? keyPicture(code, input_->padBrand()) : "-";
}

void Bindings::newFrame() {
    for (size_t i = 0; i < forced_.size(); ++i) forcedPressed_[i] = forced_[i] && !forcedBefore_[i];
    forcedBefore_ = forced_;
}

bool Bindings::set(size_t index, int slot, InputCode code) {
    if (index >= rows_.size() || slot < 0 || slot >= kBindSlots) return false;
    if (code && (!findInputCode(code) || isPad(code) != (slot == kPadSlot))) return false;
    Row& row = rows_[index];
    row.code[(size_t)slot] = code;
    // (the same key twice in one row: the other place gives it up)
    for (int other = 0; code && other < kBindSlots; ++other)
        if (other != slot && row.code[(size_t)other] == code) row.code[(size_t)other] = 0;
    if (row.code == row.standard) saved_.erase(row.key);
    else saved_[row.key] = row.code;
    checkStick();
    return true;
}

void Bindings::resetAll() {
    saved_.clear();
    rebuild();
}

bool Bindings::clashes(size_t index, int slot) const {
    const InputCode code = rows_[index].code[(size_t)slot];
    if (!code) return false;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (i == index || !sameContext(rows_[i].section, rows_[index].section)) continue;
        if (!rows_[i].used) continue;
        for (size_t other = 0; other < (size_t)kBindSlots; ++other)
            if (rows_[i].code[other] == code &&
                !(rows_[i].action && rows_[index].action && code == rows_[i].standard[other] && code == rows_[index].standard[(size_t)slot]))
                return true;
    }
    return false;
}

void Bindings::loadLine(std::string_view value) {
    std::array<InputCode, kBindSlots> code{};
    for (int slot = 0; slot < kBindSlots; ++slot) {
        const size_t space = value.find(' ');
        if (space == std::string_view::npos) return; // (not a line of this format)
        const InputCode named = inputCodeFromKey(value.substr(0, space));
        if (named && isPad(named) == (slot == kPadSlot)) code[(size_t)slot] = named;
        value.remove_prefix(space + 1);
    }
    if (value.empty()) return;
    saved_[std::string(value)] = code;
    rebuild();
}

std::string Bindings::settingsText() const {
    std::string out;
    for (const auto& [key, code] : saved_)
        out += std::format("bind={} {} {} {}\n", inputCodeKey(code[0]), inputCodeKey(code[1]), inputCodeKey(code[2]), key);
    return out;
}
