#pragma once

#include <chrono>
#include <format>
#include <string>
#include <string_view>
#include <utility>

// Errors only on stderr instead of a MessageBox (for automated test runs)
void setHeadless(bool headless);
bool isHeadless();
// Linux: dialog for fatal errors (the game sets it, the server does not). Windows always uses a MessageBox.
void setFatalDialog(void (*show)(const char* message));

void logMessage(std::string_view message);
std::string recentLog(); // the last lines of this program (for a report of the player), newest last
[[noreturn]] void fatalMessage(std::string_view message);

// logInfo("GPU: {}", name)
template <class... Args>
void logInfo(std::format_string<Args...> fmt, Args&&... args) {
    logMessage(std::format(fmt, std::forward<Args>(args)...));
}

// A piece of work inside a frame: test runs (and the dedicated server) log it when it held the picture up (more than 8 ms), so a "Slow frame" has a
// name. For work that comes seldom - what happens in every frame has its place in --profile and the GPU sections.
class SlowPart {
public:
    explicit SlowPart(std::string_view name) : name_(name), start_(std::chrono::steady_clock::now()) {}
    ~SlowPart() { next({}); }
    SlowPart(const SlowPart&) = delete;
    SlowPart& operator=(const SlowPart&) = delete;
    // This part is over, the next one begins
    void next(std::string_view name) {
        const auto now = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - start_).count();
        if (ms > 8 && !name_.empty() && isHeadless()) logInfo("Slow part: {} took {:.1f} ms", name_, ms);
        name_ = name, start_ = now;
    }

private:
    std::string_view                      name_; // (a literal)
    std::chrono::steady_clock::time_point start_;
};

// Shows the error and exits the program.
template <class... Args>
[[noreturn]] void fatal(std::format_string<Args...> fmt, Args&&... args) {
    fatalMessage(std::format(fmt, std::forward<Args>(args)...));
}
