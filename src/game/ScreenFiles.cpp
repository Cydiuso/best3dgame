#include "game/ScreenFiles.h"

#include "core/Files.h"
#include "core/Log.h"
#include "core/System.h"
#include "renderer/image/ImageFile.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>

namespace {
constexpr double kSaveEvery = 2.0; // s between two writings: a fight changes many numbers

// "NAME[ENTRY]" of the file, or "NAME" for its first entry
bool splitKey(std::string_view key, std::string_view& name, int& entry) {
    name = key, entry = 1;
    if (!key.ends_with(']')) return !key.empty();
    const size_t bracket = key.rfind('[');
    if (bracket == std::string_view::npos || bracket == 0) return false;
    name = key.substr(0, bracket), entry = 0;
    for (char c : key.substr(bracket + 1, key.size() - bracket - 2)) {
        if (c < '0' || c > '9' || entry > ScreenMemory::kMaxEntries) return false;
        entry = entry * 10 + (c - '0');
    }
    return entry >= 1 && entry <= ScreenMemory::kMaxEntries;
}

void put(std::map<std::string, std::vector<double>, std::less<>>& values, std::string_view name, int entry, double value) {
    auto known = values.find(name);
    if (known == values.end()) {
        if (value == 0 || values.size() >= (size_t)ScreenMemory::kMaxNames) return;
        known = values.emplace(std::string(name), std::vector<double>()).first;
    }
    std::vector<double>& entries = known->second;
    if ((size_t)entry > entries.size()) {
        if (value == 0) return;
        entries.resize((size_t)entry, 0.0);
    }
    entries[(size_t)entry - 1] = value;
    while (!entries.empty() && entries.back() == 0) entries.pop_back();
    if (entries.empty()) values.erase(known); // (its name is free for another one)
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------------------------------------------------
void ScreenMemory::open(const std::string& project) {
    if (project == project_) return;
    flush();
    project_ = project;
    values_.clear();
    std::string_view name;
    int              entry = 0;
    for (const auto& [key, value] : WorldStore::loadRemembered(project))
        if (splitKey(key, name, entry)) put(values_, name, entry, value);
}

double ScreenMemory::read(const std::string& project, std::string_view name, int entry) {
    if (project.empty() || entry < 1 || entry > kMaxEntries) return 0;
    open(project);
    const auto known = values_.find(name);
    return known == values_.end() || (size_t)entry > known->second.size() ? 0.0 : known->second[(size_t)entry - 1];
}

void ScreenMemory::write(const std::string& project, std::string_view name, int entry, double value) {
    if (project.empty() || name.empty() || name.size() > 64 || entry < 1 || entry > kMaxEntries || !std::isfinite(value)) return;
    if (name.find_first_of("=[]\r\n") != std::string_view::npos || name.front() == ' ' || name.back() == ' ') return; // (marks of the file)
    if (read(project, name, entry) == value) return;
    put(values_, name, entry, value);
    if (read(project, name, entry) == value) changed_[{std::string(name), entry}] = value; // (otherwise: too many names)
}

// What the file holds since the last writing, also of another game, with what has changed here since
void ScreenMemory::takeWritten() {
    Written written = writing_.get();
    changed_.merge(written.failed); // (what has changed since then is newer and stays)
    values_.clear();
    std::string_view name;
    int              entry = 0;
    for (const auto& [key, value] : written.values)
        if (splitKey(key, name, entry)) put(values_, name, entry, value);
    for (const auto& [place, value] : changed_) put(values_, place.first, place.second, value);
}

void ScreenMemory::save() {
    writing_ = std::async(std::launch::async, [project = project_, changed = std::exchange(changed_, {})]() mutable -> Written {
        bool unreadable = false;
        WorldStore::KeptValues values = WorldStore::loadRemembered(project, &unreadable);
        if (unreadable) return {std::move(values), std::move(changed)}; // (another program holds it: writing would lose the rest)
        std::map<std::string, double> all(values.begin(), values.end());
        for (const auto& [place, value] : changed) {
            const std::string key = std::format("{}[{}]", place.first, place.second);
            if (value == 0) all.erase(key);
            else all[key] = value;
        }
        values.assign(all.begin(), all.end());
        std::string error;
        if (WorldStore::saveRemembered(project, values, error)) return {std::move(values), {}};
        logInfo("What the screen remembers could not be saved: {}", error);
        return {std::move(values), std::move(changed)};
    });
}

void ScreenMemory::update(double now) {
    if (writing_.valid()) {
        if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        takeWritten();
        nextSave_ = now + kSaveEvery;
    }
    if (!changed_.empty() && (now >= nextSave_ || now < nextSave_ - kSaveEvery)) save(); // (the clock may start anew)
}

void ScreenMemory::flush() {
    if (writing_.valid()) takeWritten();
    if (changed_.empty()) return;
    save();
    takeWritten();
}

// ---------------------------------------------------------------------------------------------------------------------
// Film
// ---------------------------------------------------------------------------------------------------------------------
ScreenFilm::Picture ScreenFilm::at(const std::filesystem::path& file, double time, double rate) {
    if (file != file_) {
        forget();
        file_ = file;
        if (auto bytes = readFileBytes(file, kMaxBytes)) bytes_ = std::move(*bytes);
        // Every picture begins with the bytes FF D8 FF; within one they cannot stand (FF is followed by 00 there)
        for (size_t at = 0; at + 2 < bytes_.size(); ++at)
            if (bytes_[at] == 0xFF && bytes_[at + 1] == 0xD8 && bytes_[at + 2] == 0xFF) starts_.push_back(at);
        if (!starts_.empty()) starts_.push_back(bytes_.size());
    }
    picture_.fresh = false;
    if (starts_.empty()) return {};
    const int count = (int)starts_.size() - 1;
    rate = std::isfinite(rate) ? std::clamp(rate, 0.1, 60.0) : 12.0;
    const double passed = std::isfinite(time) ? std::floor(std::max(time, 0.0) * rate + 1e-6) : 0.0;
    const int    wanted = (int)std::fmod(passed, (double)count);
    if (wanted == shown_) return picture_;
    shown_ = wanted;
    const size_t    from = starts_[(size_t)wanted];
    const ImageFile image = decodeImageFile(std::span(bytes_).subspan(from, starts_[(size_t)wanted + 1] - from), 4);
    if (!image.valid() || image.width > kMaxWidth || image.height > kMaxHeight) return picture_ = {};
    pixels_.resize((size_t)image.width * (size_t)image.height);
    std::memcpy(pixels_.data(), image.pixels.data(), image.pixels.size());
    picture_ = {image.width, image.height, true};
    return picture_;
}
