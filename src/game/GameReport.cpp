// F8: a report of what is on the screen right now - the picture, the log, what the rules have told, how to look at it
// again and, when the game runs its own server, a copy of the world that can be played on. It goes into a folder of its
// own in the user's data (reports/DATE_TIME) and nowhere else; the path is put on the clipboard to pass it on.
// Below it: the picture of a project, taken while it is played (updateProjectPicture).
#include "platform/Keys.h"

#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <utility>

#include "core/Files.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "game/Game.h"
#include "game/Launcher.h"
#include "logic/FinishedGame.h"
#include "logic/Project.h"

namespace {
namespace fs = std::filesystem;

// A PNG without compression: every viewer and tool reads it, and the game needs no library for it. rgba: rows from the
// top, the alpha is left out
bool writePng(const fs::path& path, const std::vector<uint32_t>& rgba, uint32_t width, uint32_t height) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    std::vector<uint8_t> raw; // each row: filter 0, then R G B
    raw.reserve(((size_t)width * 3 + 1) * height);
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t p = rgba[(size_t)y * width + x];
            raw.insert(raw.end(), {(uint8_t)p, (uint8_t)(p >> 8), (uint8_t)(p >> 16)});
        }
    }
    std::ofstream out(path, std::ios::binary);
    auto big = [](std::vector<uint8_t>& to, uint32_t v) {
        to.insert(to.end(), {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v});
    };
    auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        std::vector<uint8_t> bytes;
        big(bytes, (uint32_t)data.size());
        bytes.insert(bytes.end(), type, type + 4);
        bytes.insert(bytes.end(), data.begin(), data.end());
        uint32_t crc = ~0u; // over type and data
        for (size_t i = 4; i < bytes.size(); ++i) crc = table[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
        big(bytes, ~crc);
        out.write((const char*)bytes.data(), (std::streamsize)bytes.size());
    };
    static constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    out.write((const char*)kSignature, sizeof kSignature);
    std::vector<uint8_t> head;
    big(head, width);
    big(head, height);
    head.insert(head.end(), {8, 2, 0, 0, 0}); // 8 bits, RGB
    chunk("IHDR", head);
    std::vector<uint8_t> data{0x78, 0x01}; // zlib, in blocks that are only stored (at most 65535 bytes each)
    data.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    for (size_t at = 0; at < raw.size(); at += 65535) {
        const uint16_t size = (uint16_t)std::min<size_t>(65535, raw.size() - at);
        data.insert(data.end(), {(uint8_t)(at + size == raw.size()), (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)~size,
                                 (uint8_t)((uint16_t)~size >> 8)});
        data.insert(data.end(), raw.begin() + (ptrdiff_t)at, raw.begin() + (ptrdiff_t)(at + size));
    }
    uint32_t a = 1, b = 0; // Adler-32
    for (const uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    big(data, b << 16 | a);
    chunk("IDAT", data);
    chunk("IEND", {});
    out.close();
    return (bool)out;
}

std::string timeStamp(std::chrono::system_clock::time_point time = std::chrono::system_clock::now()) {
    const std::time_t now = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d_%H-%M-%S", &local);
    return text;
}
} // namespace

void Game::startReport() {
    std::error_code ec;
    const fs::path folder = programDataDir() / "reports" / timeStamp();
    fs::create_directories(folder, ec);
    if (ec) {
        reportNote_ = trf("The report could not be saved: {}", ec.message());
        reportNoteUntil_ = uiTime_ + 6;
        return;
    }
    const bool playing = screen_ == Screen::Playing;
    // (the project of the world played, else the one whose title is shown)
    const std::string project = playing && !playedProject_.empty() ? playedProject_ : titleProject_;
    std::string built = "?"; // when the program was linked, not this file compiled
    if (const auto time = fs::last_write_time(executableFile(), ec); !ec) { // (a finished game: when it was exported)
        using namespace std::chrono;
        built = timeStamp(system_clock::now() - duration_cast<system_clock::duration>(fs::file_time_type::clock::now() - time));
    }
    std::ofstream out(folder / "report.txt", std::ios::binary);
    out << "Report of " << programName() << (finishedGame() ? " " + finishedGame()->version : std::string()) << ", " << timeStamp() << "\n"
        << std::format("built: {}, protocol {}\n", built, kProtocolVersion)
        << std::format("window: {} x {}, language {}, interface scale {:.2f}\n", viewWidth(), viewHeight(), currentLanguage(), uiScale())
        << "shows: " << (playing ? "a world" : screen_ == Screen::Connecting ? "connecting" : "a menu") << "\n"
        << std::format("project: {}\n", project.empty() ? "-" : project);
    if (!project.empty()) out << "project folder: " << pathToUtf8(projectDirFor(project)) << "\n";
    if (playing) {
        out << "server: " << (host_.isRunning() ? "its own, world \"" + host_.worldName() + "\"" : net_.addressText()) << "\n"
            << std::format("seed: {}\nview: {}\nping: {} ms\n", worldSeed_, cameraCommand(), (int)net_.pingMs());
        if (host_.isRunning()) {
            host_.consoleLine("report " + pathToUtf8(folder));
            runsUntil_ = std::max(runsUntil_, uiTime_ + 0.5f); // s: a paused server would not read it
            out << "\nPlay on from here (the world is a copy; add --hidden --frames N --screenshot FILE for a picture):\n"
                << std::format("best3dgame --world \"{}\"\n", pathToUtf8(folder / "world"));
        }
        out << "\nWhat the rules have told the screen:\n";
        for (const ScreenMsg::Value& v : screenGraph_.values().values) out << std::format("{} = {}\n", v.name, v.value);
        for (const ScreenMsg::List& list : screenGraph_.values().lists) {
            out << list.name << " =";
            for (const float v : list.entries) out << std::format(" {}", v);
            out << "\n";
        }
    }
    std::ofstream log(folder / "log.txt", std::ios::binary);
    log << recentLog();
    out.close(), log.close();
    reportWritten_ = out && log;
    if (renderer_.canCapture()) renderer_.requestCapture(true);
    reportFolder_ = folder;
}

// Every frame, also in the menus: the key, then the picture of the frame in which it was pressed, then a note about it
// (the note comes after the picture, so it is not on it)
void Game::updateReport() {
    if (reportFolder_.empty() && pictureFile_.empty() && window_.input().wasKeyPressed(VK_F1 + 7)) return startReport(); // F8
    std::vector<uint32_t> rgba;
    uint32_t width = 0, height = 0;
    if (!reportFolder_.empty() && (renderer_.takeCapture(rgba, width, height) || !renderer_.canCapture())) {
        const bool saved = !rgba.empty() && writePng(reportFolder_ / "picture.png", rgba, width, height);
        const std::string path = pathToUtf8(reportFolder_);
        if (options_.maxFrames == 0) window_.setClipboardText(path); // (a test run leaves the clipboard alone)
        logInfo("Report{}: {}", saved ? "" : " without a picture", path);
        reportNote_ = saved && reportWritten_ ? trf("Report saved, its folder is on the clipboard: {}", path)
                                              : trf("The report is incomplete, its folder is on the clipboard: {}", path);
        reportNoteUntil_ = uiTime_ + 6;
        reportFolder_.clear();
    }
    if (uiTime_ >= reportNoteUntil_ || !reportFolder_.empty()) return;
    const float s = uiScale(), size = 1.1f * s, room = (float)viewWidth() - 40 * s;
    const std::string text = Overlay::fitted(reportNote_, room - 24 * s, size, FontStyle::Regular);
    const float w = Overlay::textWidth(text, size, FontStyle::Regular) + 24 * s, h = Overlay::lineHeight(size) + 12 * s;
    const float x = ((float)viewWidth() - w) * 0.5f, y = 12 * s;
    overlay_.roundedRect(x, y, w, h, 6 * s, 0x10151AF2u);
    overlay_.text(x + 12 * s, y + 6 * s, text, 0xF2EEE2FFu, size, false, FontStyle::Regular);
}

// Where projects are listed (main menu, project selection of the editor) each shows a picture. One the user gave it
// comes first (preview.png ... in its folder); without one, the view the editor took of its scene. A project that is
// all screen has no scene, and one that was never open in the editor no view: then this is what it looks like a few
// seconds into playing it, once per run. Only for projects that lie on this machine
void Game::updateProjectPicture() {
    constexpr float kAfter = 10; // s: the first moments (a fade, an empty board, a countdown) say little
    std::vector<uint32_t> rgba;
    uint32_t width = 0, height = 0;
    if (!pictureFile_.empty()) {
        if (!renderer_.takeCapture(rgba, width, height)) return; // (it comes a few pictures later)
        const fs::path file = std::exchange(pictureFile_, {});
        if (view_.x + viewWidth() <= (int)width && view_.y + viewHeight() <= (int)height &&
            !writeProjectPicture(file, rgba.data(), (int)width, view_.x, view_.y, viewWidth(), viewHeight()))
            logInfo("Cannot write the picture of the project {}", pathToUtf8(file));
        return;
    }
    const bool title = title_ && screen_ == Screen::MainMenu;
    const bool playing = screen_ == Screen::Playing && !awaitsMatch() && !choosing_ && !character_.isOpen() && !chatOpen_ &&
                         !debugPanel_ && !pauseMenuVisible() && (!screenView() || screenGraph_.active());
    const std::string& project = title ? titleProject_ : shownProject_;
    if (!(title || playing) || !view_.shown || !reportFolder_.empty() || project.empty() || project == pictureOf_) {
        if (project != pictureOf_ && !title && !playing) pictureSeconds_ = 0;
        return;
    }
    pictureSeconds_ += frameSeconds_;
    if (pictureSeconds_ < kAfter || !renderer_.canCapture()) return;
    pictureOf_ = project;
    pictureSeconds_ = 0;
    std::error_code ec;
    const fs::path file = autoProjectPicture(project);
    if (!fileExists(projectDirFor(project) / "project.txt") || !ownProjectPicture(project).empty()) return;
    if (!(title || screenView()) && fs::exists(file, ec)) return; // (the view of its scene, chosen in the editor)
    renderer_.requestCapture(false, true);
    pictureFile_ = file;
}
