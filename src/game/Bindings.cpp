#include "game/Bindings.h"

#include <algorithm>
#include <format>

#include "core/Text.h"
#include "platform/Input.h"

namespace {
using namespace input;
struct CommandDef {
    const char* key;  // in the settings
    const char* name; // displayed
    BindSection section;
    std::array<InputCode, kBindSlots> standard; // key, alternative key, gamepad
};
constexpr InputCode kShift = 0x10, kSpace = 0x20, kTab = 0x09, kArrowLeft = 0x25, kArrowUp = 0x26, kArrowRight = 0x27,
                    kArrowDown = 0x28;
// In the order of enum Command
constexpr CommandDef kCommands[(size_t)Command::Count] = {
    {"forward", trKey("Walk forward"), BindSection::Movement, {'W', kArrowUp, kPadLeftStickUp}},
    {"back", trKey("Walk back"), BindSection::Movement, {'S', kArrowDown, kPadLeftStickDown}},
    {"left", trKey("Walk left"), BindSection::Movement, {'A', kArrowLeft, kPadLeftStickLeft}},
    {"right", trKey("Walk right"), BindSection::Movement, {'D', kArrowRight, kPadLeftStickRight}},
    {"jump", trKey("Jump##command"), BindSection::Movement, {kSpace, 0, kPadA}},
    {"sprint", trKey("Sprint"), BindSection::Movement, {kShift, 0, kPadLeftStick}},
    {"attack", trKey("Attack, fell a tree, build"), BindSection::Actions, {kMouseLeft, 'J', kPadRT}},
    {"use", trKey("Pick up, use, lie down"), BindSection::Actions, {'E', 0, kPadX}},
    {"character", trKey("Character and bag"), BindSection::Actions, {'C', 0, kPadY}},
    {"players", trKey("Player list (online)"), BindSection::Actions, {kTab, 0, kPadBack}},
    {"hotbar1", trKey("Slot 1"), BindSection::QuickBar, {'1', 0, 0}},
    {"hotbar2", trKey("Slot 2"), BindSection::QuickBar, {'2', 0, 0}},
    {"hotbar3", trKey("Slot 3"), BindSection::QuickBar, {'3', 0, 0}},
    {"hotbar4", trKey("Slot 4"), BindSection::QuickBar, {'4', 0, 0}},
    {"hotbar5", trKey("Slot 5"), BindSection::QuickBar, {'5', 0, 0}},
    {"hotbar6", trKey("Slot 6"), BindSection::QuickBar, {'6', 0, 0}},
    {"build", trKey("Build mode on / off"), BindSection::Build, {'G', 0, kPadUp}},
    {"build-next", trKey("Build mode: next structure"), BindSection::Build, {kTab, 0, kPadRB}},
    {"build-turn", trKey("Build mode: turn"), BindSection::Build, {'R', 0, kPadLB}},
    {"build-remove", trKey("Build mode: tear down"), BindSection::Build, {kMouseRight, 0, kPadB}},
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
                   bool action) {
        Row row{.key = std::move(key), .name = std::move(name), .section = section, .standard = standard, .code = standard,
                .action = action};
        if (const auto it = saved_.find(row.key); it != saved_.end()) row.code = it->second;
        rows_.push_back(std::move(row));
    };
    for (const CommandDef& def : kCommands) add(def.key, def.name, def.section, def.standard, false);
    for (const CharacterAction& action : actions_) add("action " + action.name, action.name, BindSection::Character, action.keys, true);
}

void Bindings::setActions(std::span<const CharacterAction> actions) {
    if (std::ranges::equal(actions, actions_)) return;
    actions_.assign(actions.begin(), actions.end());
    rebuild();
}

bool Bindings::down(const Row& row) const {
    return std::ranges::any_of(row.code, [&](InputCode code) { return code && input_->isCodeDown(code); });
}

bool Bindings::held(Command command) const {
    return forced_[(size_t)command] || down(rows_[(size_t)command]);
}

bool Bindings::pressed(Command command) const {
    if (forcedPressed_[(size_t)command]) return true;
    return std::ranges::any_of(rows_[(size_t)command].code, [&](InputCode code) { return code && input_->wasCodePressed(code); });
}

bool Bindings::actionPressed(size_t index) const {
    const size_t row = (size_t)Command::Count + index;
    return row < rows_.size() && input_->isMouseCaptured() && !input_->textMode() &&
           std::ranges::any_of(rows_[row].code, [&](InputCode code) { return code && input_->wasCodePressed(code); });
}

bool Bindings::actionHeld(size_t index) const {
    const size_t row = (size_t)Command::Count + index;
    return row < rows_.size() && down(rows_[row]);
}

std::string Bindings::label(Command command) const { return rowLabel((size_t)command); }
std::string Bindings::actionLabel(size_t index) const { return rowLabel((size_t)Command::Count + index); }

std::string Bindings::labelOf(std::string_view key) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].key == key) return rowLabel(i);
    return {};
}

std::string Bindings::rowLabel(size_t index) const {
    if (index >= rows_.size()) return "-";
    const Row& row = rows_[index];
    if (input_->padActive() && row.code[kPadSlot]) return inputCodeLabel(row.code[kPadSlot]);
    for (InputCode code : row.code)
        if (code) return inputCodeLabel(code);
    return "-";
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
    return true;
}

void Bindings::resetAll() {
    saved_.clear();
    rebuild();
}

bool Bindings::clashes(size_t index, int slot, uint32_t shown) const {
    const InputCode code = rows_[index].code[(size_t)slot];
    if (!code) return false;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (i == index || !sameContext(rows_[i].section, rows_[index].section)) continue;
        if (!(shown >> (unsigned)rows_[i].section & 1u)) continue;
        if (std::ranges::find(rows_[i].code, code) != rows_[i].code.end()) return true;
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
