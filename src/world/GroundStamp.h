#pragma once

#include <cstdint>

// A picture printed into a destructible mask. Only the ink placement is
// replicated here. The ordinary ground chunks decide which pixels survive.
struct GroundStamp {
    uint16_t x = 0, y = 0; // top left in collision pixels
    int16_t width = 0;     // negative mirrors the source
    uint16_t height = 0;
    uint8_t frame = 0;     // one-based, in reading order
    bool operator==(const GroundStamp&) const = default;
};
inline constexpr int kGroundStamps = 24;
