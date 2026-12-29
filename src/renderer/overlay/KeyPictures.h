#pragma once

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "core/InputCode.h"

// Pictures of keys, mouse buttons and gamepad buttons that stand in a line of text (core/InputCode.h keyPicture): a
// light plate in the color of the text with its sign cut out - cross, circle, square and triangle, letters, a shoulder
// button, the directional pad with one arm lit, a mouse, the cap of a key.
// They are computed from shapes for exactly the pixels they take, like the characters of a font, and lie in its atlas
// (Font.cpp FontAtlas::keyGlyph): sharp at every size, one quad each, any color.
struct KeyBitmap {
    int                  w = 0, h = 0;
    int                  below = 0; // of letters: rows under the baseline (they do not count when a word is centered)
    std::vector<uint8_t> coverage; // w * h, rows from the top, 0..255
};
// Letters of the interface font (bold, of this size in pixels) as one bitmap cut to what is drawn
using KeyLetters = std::function<KeyBitmap(std::string_view text, int emPixels)>;

// lineHeight: of the text it stands in (pixels); the picture is a little higher
KeyBitmap drawKeyPicture(KeyPicture key, int lineHeight, const KeyLetters& letters);
