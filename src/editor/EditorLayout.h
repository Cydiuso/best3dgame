#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "renderer/overlay/Font.h"

// Dimensions shared by the files of the editor, in UI units (times Editor::s())
inline constexpr float kTitleH = 26, kTitleButtonW = 44; // own title bar and one of its buttons
inline constexpr float kBarH = 36;                       // main bar below it
inline constexpr float kViewBarH = 32;                   // strip of tools above the scene
inline constexpr float kStatusBarH = 22;                 // status bar at the bottom
inline constexpr float kHeaderH = 22;                    // title strip of an area
inline constexpr float kPad = 8, kRowH = 24;
inline constexpr float kGrip = 5;                        // pixels around an edge in which you grab it

class Overlay;

// Wrap text onto several lines (at spaces); returns the height
float wrappedText(Overlay& o, float x, float y, float width, std::string_view text, uint32_t color, float scale);
// Text shortened to maxWidth pixels (then it ends with "...")
std::string fitText(std::string_view text, float maxWidth, float scale, FontStyle style = FontStyle::Regular);
// The same for a path: its end matters, so it is shortened at the front ("...projects/Name/models")
std::string fitPath(std::string_view path, float maxWidth, float scale);
