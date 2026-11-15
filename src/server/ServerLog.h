#pragma once

#include <chrono>
#include <format>
#include <utility>

#include "core/Log.h"
#include "core/System.h"

// Gemeinsame Hilfen der Server-Dateien (Server.cpp, ServerDefense.cpp)

// Sekunden seit einem festen Zeitpunkt (monoton)
inline double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Ausgabe mit Uhrzeit
template <class... Args>
void serverLog(std::format_string<Args...> fmt, Args&&... args) {
    const LocalTime t = localTime();
    logInfo("[{:02}:{:02}:{:02}] {}", t.hour, t.minute, t.second, std::format(fmt, std::forward<Args>(args)...));
}
