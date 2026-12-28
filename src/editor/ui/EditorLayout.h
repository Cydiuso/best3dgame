#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "renderer/overlay/Font.h"

// Dimensions shared by the files of the editor, in UI units (times Editor::s(); at 100 % interface size one unit is one
// pixel on a display without scaling). Compact like other tools: bars are a line of text plus a little air, buttons in
// a bar leave kBarGap above and below
inline constexpr float kTitleH = 24, kTitleButtonW = 40; // own title bar and one of its window buttons
inline constexpr float kBarH = 26;                       // main bar below it (tabs, save, play)
inline constexpr float kViewBarH = 26;                   // strip of tools above the scene
inline constexpr float kStatusBarH = 20;                 // status bar at the bottom
inline constexpr float kHeaderH = 20;                    // title strip of an area
inline constexpr float kBarGap = 3;                      // above and below a button in a bar
inline constexpr float kButtonPad = 8;                   // left and right of the label of a button in a bar
inline constexpr float kPad = 8, kRowH = 22;             // edge of an area; row of a form (field, choice, button)
inline constexpr float kLauncherW = 1080, kLauncherH = 680; // window of the project selection (units)
inline constexpr float kScrollBarW = 11;                 // bar at the right edge of a scrolling area
inline constexpr float kLeastSearchH = 110;              // panel of the search in the project
inline constexpr float kGrip = 5;                         // pixels around an edge in which you grab it

class Overlay;

// Wrap text onto several lines (at spaces); returns the height
float wrappedText(Overlay& o, float x, float y, float width, std::string_view text, uint32_t color, float scale);
// Text shortened to maxWidth pixels (then it ends with "...")
std::string fitText(std::string_view text, float maxWidth, float scale, FontStyle style = FontStyle::Regular);
// The same for a path: its end matters, so it is shortened at the front ("...projects/Name/models")
std::string fitPath(std::string_view path, float maxWidth, float scale);
