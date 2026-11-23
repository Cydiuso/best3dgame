#pragma once

#include <chrono>
#include <format>
#include <utility>

#include "core/Log.h"
#include "core/System.h"

// Shared helpers of the server files (Server.cpp, ServerDefense.cpp)
// Seconds since a fixed point in time (monotonic)
inline double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Output with time of day
template <class... Args>
void serverLog(std::format_string<Args...> fmt, Args&&... args) {
    const LocalTime t = localTime();
    logInfo("[{:02}:{:02}:{:02}] {}", t.hour, t.minute, t.second, std::format(fmt, std::forward<Args>(args)...));
}
