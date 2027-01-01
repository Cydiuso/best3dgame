#include "renderer/overlay/KeyPictures.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace {
// Signed distances in pixels (negative = inside); points count from the center of the shape
float disc(float x, float y, float r) { return std::hypot(x, y) - r; }
float box(float x, float y, float halfW, float halfH, float r) {
    const float qx = std::abs(x) - halfW + r, qy = std::abs(y) - halfH + r;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
}
float segment(float x, float y, float ax, float ay, float bx, float by, float r) {
    const float dx = bx - ax, dy = by - ay;
    const float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / std::max(dx * dx + dy * dy, 1e-6f), 0.0f, 1.0f);
    return std::hypot(x - ax - dx * t, y - ay - dy * t) - r;
}
// Equal sides, the tip up, r = from the center to a side
float triangle(float x, float y, float r) {
    constexpr float kSide = 0.8660254f; // cos 30 degrees
    return std::max(std::abs(x) * kSide - y * 0.5f, y) - r;
}
// One of the four directions as "up": 0 up, 1 right, 2 down, 3 left
void turned(float& x, float& y, int way) {
    for (int i = 0; i < way; ++i) {
        const float before = x;
        x = y, y = -before;
    }
}

class Plate {
public:
    Plate(float w, float h) : w_((int)std::ceil(w)), h_((int)std::ceil(h)), light_((size_t)(w_ * h_), 0.0f) {}
    float width() const { return (float)w_; }
    // Every pixel inside the shape becomes `light` (0 cuts it out); at(x, y): signed distance, from the center
    template <class Shape> void paint(float light, Shape&& at, float centerX = 0, float centerY = 0) {
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x) {
                const float share = std::clamp(0.5f - at((float)x + 0.5f - (float)w_ * 0.5f - centerX,
                                                         (float)y + 0.5f - (float)h_ * 0.5f - centerY), 0.0f, 1.0f);
                float& pixel = light_[(size_t)(y * w_ + x)];
                pixel += (light - pixel) * share;
            }
    }
    // Letters cut out of the plate, centered; whole pixels, so they stay as sharp as the font made them
    void cut(const KeyBitmap& word, float centerX = 0, float centerY = 0) {
        const int left = (int)std::lround(((float)(w_ - word.w)) * 0.5f + centerX);
        const int top = (int)std::lround(((float)(h_ - word.h + word.below)) * 0.5f + centerY);
        for (int y = 0; y < word.h; ++y)
            for (int x = 0; x < word.w; ++x) {
                const int px = left + x, py = top + y;
                if (px < 0 || py < 0 || px >= w_ || py >= h_) continue;
                light_[(size_t)(py * w_ + px)] *= 1.0f - (float)word.coverage[(size_t)(y * word.w + x)] / 255.0f;
            }
    }
    KeyBitmap finish() const {
        KeyBitmap out{w_, h_, 0, std::vector<uint8_t>(light_.size())};
        for (size_t i = 0; i < light_.size(); ++i) out.coverage[i] = (uint8_t)std::lround(std::clamp(light_[i], 0.0f, 1.0f) * 255);
        return out;
    }

private:
    int                w_, h_;
    std::vector<float> light_;
};

constexpr float kDim = 0.4f; // light of what is there but not meant (the other arms of the directional pad)

// A round button of the gamepad with a sign cut out
KeyBitmap faceButton(KeyPicture key, float h, const KeyLetters& letters) {
    Plate plate(h, h);
    const float line = std::max(h * 0.115f, 1.2f), t = line * 0.5f;
    plate.paint(1, [&](float x, float y) { return disc(x, y, h * 0.5f); });
    if (key.brand == input::PadBrand::Nintendo && (key.code == input::kPadStart || key.code == input::kPadBack)) { // plus and minus
        const float a = h * 0.22f;
        plate.paint(0, [&](float x, float y) {
            const float across = segment(x, y, -a, 0, a, 0, t);
            return key.code == input::kPadBack ? across : std::min(across, segment(x, y, 0, -a, 0, a, t));
        });
    } else if (key.code == input::kPadStart) { // three lines: the menu
        for (int i = -1; i <= 1; ++i)
            plate.paint(0, [&](float x, float y) { return segment(x, y, -h * 0.2f, 0, h * 0.2f, 0, t * 0.85f); }, 0, (float)i * h * 0.17f);
    } else if (key.code == input::kPadBack) { // two sheets, one over the other: the view
        const auto sheet = [&](float x, float y) { return box(x, y, h * 0.17f, h * 0.14f, t); };
        plate.paint(0, sheet, h * 0.07f, h * 0.07f);
        plate.paint(1, [&](float x, float y) { return sheet(x, y) + line * 0.8f; }, h * 0.07f, h * 0.07f);
        plate.paint(1, [&](float x, float y) { return sheet(x, y) - line * 0.6f; }, -h * 0.07f, -h * 0.07f);
        plate.paint(0, sheet, -h * 0.07f, -h * 0.07f);
        plate.paint(1, [&](float x, float y) { return sheet(x, y) + line * 0.8f; }, -h * 0.07f, -h * 0.07f);
    } else if (key.brand == input::PadBrand::Xbox || key.brand == input::PadBrand::Nintendo) {
        const char* letter = &"ABXYBAYX"[(key.brand == input::PadBrand::Xbox ? 0 : 4) + key.code - input::kPadA];
        plate.cut(letters(std::string_view(letter, 1), (int)std::lround(h * 0.72f)));
    } else if (key.brand == input::PadBrand::Generic) { // four places, the one that is meant stands out
        static constexpr float kPlaces[][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}}; // lower, right, left, upper
        for (int i = 0; i < 4; ++i) {
            const bool meant = i == key.code - input::kPadA;
            plate.paint(0, [&](float x, float y) { return disc(x, y, h * (meant ? 0.155f : 0.065f)); }, kPlaces[i][0] * h * 0.26f, kPlaces[i][1] * h * 0.26f);
        }
    } else if (key.code == input::kPadA) {
        const float a = h * 0.185f;
        plate.paint(0, [&](float x, float y) {
            return std::min(segment(x, y, -a, -a, a, a, t), segment(x, y, -a, a, a, -a, t));
        });
    } else if (key.code == input::kPadB) {
        plate.paint(0, [&](float x, float y) { return std::abs(disc(x, y, h * 0.225f)) - t; });
    } else if (key.code == input::kPadX) {
        plate.paint(0, [&](float x, float y) { return std::abs(box(x, y, h * 0.19f, h * 0.19f, 0)) - t; });
    } else {
        plate.paint(0, [&](float x, float y) { return std::abs(triangle(x, y, h * 0.135f)) - t; }, 0, h * 0.045f);
    }
    return plate.finish();
}

// L1, R1, LB, RB and L, R: one shoulder is round; triggers: higher, both are
KeyBitmap shoulder(KeyPicture key, float h, const KeyLetters& letters) {
    static constexpr const char* kNames[][4] = {{"LB", "RB", "LT", "RT"}, {"L1", "R1", "L2", "R2"}, {"L", "R", "ZL", "ZR"}, {"L1", "R1", "L2", "R2"}}; // by make
    const bool left = key.code == input::kPadLB || key.code == input::kPadLT, trigger = key.code >= input::kPadLT;
    const KeyBitmap word = letters(kNames[(size_t)key.brand][key.code - input::kPadLB], (int)std::lround(h * 0.62f));
    Plate plate(std::max(h * 1.3f, (float)word.w + h * 0.6f), h);
    const float halfW = plate.width() * 0.5f, halfH = trigger ? h * 0.5f : h * 0.42f;
    plate.paint(1, [&](float x, float y) {
        const bool roundCorner = y < 0 && (trigger || (left ? x < 0 : x > 0));
        return box(x, y, halfW, halfH, roundCorner ? h * 0.38f : h * 0.17f);
    });
    plate.cut(word);
    return plate.finish();
}

KeyBitmap directionalPad(int way, float h) {
    Plate plate(h, h);
    const float arm = h * 0.17f, r = h * 0.07f;
    plate.paint(kDim, [&](float x, float y) { return std::min(box(x, y, arm, h * 0.5f, r), box(x, y, h * 0.5f, arm, r)); });
    plate.paint(1, [&](float x, float y) {
        turned(x, y, way);
        return box(x, y + h * 0.31f, arm, h * 0.19f, r);
    });
    return plate.finish();
}

// A stick: its letter on a round plate, and beside it an arrow for the way it is pushed (-1: pressed down)
KeyBitmap stick(KeyPicture key, bool left, int way, float h, const KeyLetters& letters) {
    const bool sony = key.brand == input::PadBrand::PlayStation || key.brand == input::PadBrand::Generic; // (L3 on most others)
    const char* name = way >= 0 ? (left ? "L" : "R") : sony ? (left ? "L3" : "R3") : (left ? "LS" : "RS");
    Plate plate(way >= 0 ? h * 1.5f : h, h);
    const float middle = way >= 0 ? (h - plate.width()) * 0.5f : 0;
    plate.paint(1, [&](float x, float y) { return disc(x, y, h * 0.5f); }, middle);
    if (way < 0) plate.paint(0, [&](float x, float y) { return std::abs(disc(x, y, h * 0.425f)) - std::max(h * 0.02f, 0.3f); }, middle);
    else plate.paint(1, [&](float x, float y) {
        turned(x, y, way);
        return triangle(x, y, h * 0.1f) - h * 0.03f;
    }, plate.width() * 0.5f - h * 0.24f);
    plate.cut(letters(name, (int)std::lround(h * (way >= 0 ? 0.66f : 0.5f))), middle);
    return plate.finish();
}

// The touch pad of a gamepad of the PlayStation: its wide surface with the place a finger presses
KeyBitmap touchPad(float h) {
    Plate plate(h * 1.5f, h);
    plate.paint(1, [&](float x, float y) { return box(x, y, plate.width() * 0.5f, h * 0.42f, h * 0.2f); });
    plate.paint(0, [&](float x, float y) { return std::abs(disc(x, y, h * 0.22f)) - std::max(h * 0.035f, 0.4f); });
    plate.paint(0, [&](float x, float y) { return disc(x, y, h * 0.1f); });
    return plate.finish();
}

KeyBitmap mouse(InputCode code, float h) {
    const bool side = code == input::kMouseBack || code == input::kMouseForward;
    Plate plate(h * (side ? 0.9f : 0.74f), h);
    const float middle = side ? h * 0.08f : 0, halfW = h * 0.36f, gap = std::max(h * 0.035f, 0.5f);
    const auto body = [&](float x, float y) { return box(x, y, halfW, h * 0.5f, halfW); };
    plate.paint(kDim, body, middle);
    if (code == input::kMouseLeft || code == input::kMouseRight)
        plate.paint(1, [&](float x, float y) { return std::max({body(x, y), code == input::kMouseLeft ? x : -x, y + h * 0.04f}); }, middle);
    // The buttons are parted by a line, the wheel lies in it
    plate.paint(0, [&](float x, float y) {
        return std::max(body(x, y), std::min(std::abs(y + h * 0.04f) - gap, std::max(std::abs(x) - gap, y + h * 0.04f)));
    }, middle);
    const auto wheel = [&](float x, float y) { return segment(x, y, 0, -h * 0.05f, 0, h * 0.05f, h * 0.065f); };
    plate.paint(0, [&](float x, float y) { return wheel(x, y) - gap; }, middle, -h * 0.25f);
    plate.paint(code == input::kMouseMiddle ? 1 : kDim, wheel, middle, -h * 0.25f);
    if (side) // (the thumb's buttons on the left side: the front one goes forward)
        for (const bool front : {true, false})
            plate.paint(front == (code == input::kMouseForward) ? 1 : kDim, [&](float x, float y) { return box(x, y, h * 0.07f, h * 0.1f, h * 0.05f); },
                        middle - halfW - h * 0.02f, front ? -h * 0.02f : h * 0.22f);
    return plate.finish();
}

// Lightning: two wedges that meet at the height of the middle, the tips above and below
KeyBitmap bolt(float h) {
    static constexpr float kCorners[][2] = {{0.14f, -0.5f}, {-0.3f, 0.07f}, {-0.03f, 0.07f}, {-0.14f, 0.5f}, {0.3f, -0.07f}, {0.03f, -0.07f}};
    Plate plate(h * 0.62f, h);
    plate.paint(1, [&](float x, float y) {
        float nearest = h;
        bool  inside = false;
        for (size_t i = 0, before = std::size(kCorners) - 1; i < std::size(kCorners); before = i++) {
            const float ax = kCorners[before][0] * h, ay = kCorners[before][1] * h, bx = kCorners[i][0] * h, by = kCorners[i][1] * h;
            nearest = std::min(nearest, segment(x, y, ax, ay, bx, by, 0));
            if ((ay > y) != (by > y) && x < ax + (y - ay) / (by - ay) * (bx - ax)) inside = !inside;
        }
        return inside ? -nearest : nearest;
    });
    return plate.finish();
}

// The cap of a key: its upper face with the letters, and a little of the side that faces the player
KeyBitmap keyCap(InputCode code, float h, const KeyLetters& letters) {
    const int arrow = code == 0x26 ? 0 : code == 0x27 ? 1 : code == 0x28 ? 2 : code == 0x25 ? 3 : -1; // VK_UP ...
    const std::string label = keyCapText(code);
    const KeyBitmap word = arrow >= 0 ? KeyBitmap{} : letters(label.empty() ? "?" : label, (int)std::lround(h * 0.6f));
    Plate plate(std::max(h, (float)word.w + h * 0.5f), h);
    const float halfW = plate.width() * 0.5f, side = std::max(std::round(h * 0.1f), 1.0f); // px of the side seen
    plate.paint(0.55f, [&](float x, float y) { return box(x, y, halfW, h * 0.5f, h * 0.2f); });
    plate.paint(1, [&](float x, float y) { return box(x, y, halfW, (h - side) * 0.5f, h * 0.18f); }, 0, -side * 0.5f);
    if (arrow < 0) plate.cut(word, 0, -side * 0.5f);
    else plate.paint(0, [&](float x, float y) {
        turned(x, y, arrow);
        return triangle(x, y - h * 0.05f, h * 0.12f) - h * 0.02f;
    }, 0, -side * 0.5f);
    return plate.finish();
}
} // namespace

KeyBitmap drawKeyPicture(KeyPicture key, int lineHeight, const KeyLetters& letters) {
    // Two pixels more or less at once: it stays centered on the line
    const float h = (float)(lineHeight + 2 * (int)std::lround((float)lineHeight * 0.06f));
    const InputCode c = key.code;
    if (c == input::kBoltSign) return bolt(h);
    if (c >= input::kPadUp && c <= input::kPadRight) {
        static constexpr int kWay[] = {0, 2, 3, 1}; // up, down, left, right
        return directionalPad(kWay[c - input::kPadUp], h);
    }
    if (c >= input::kPadLeftStickUp && c <= input::kPadRightStickRight) {
        static constexpr int kWay[] = {0, 2, 3, 1};
        const int at = c - input::kPadLeftStickUp;
        return stick(key, at < 4, kWay[at % 4], h, letters);
    }
    if (c == input::kPadLeftStick || c == input::kPadRightStick) return stick(key, c == input::kPadLeftStick, -1, h, letters);
    if (c >= input::kPadLB && c <= input::kPadRT) return shoulder(key, h, letters);
    if (c == input::kPadBack && key.brand == input::PadBrand::PlayStation) return touchPad(h);
    if (input::isPad(c)) return faceButton(key, h, letters);
    if (c == input::kMouseLeft || c == input::kMouseRight || (c >= input::kMouseMiddle && c <= input::kMouseForward)) return mouse(c, h);
    return keyCap(c, h, letters);
}
