#include "renderer/image/ImageFile.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP // color table (textures/grading.bmp, as --grading-export writes it)
#define STBI_NO_STDIO // read the file itself: paths on Windows are UTF-16, stbi_load only takes char*
#include <stb/stb_image.h>

ImageFile decodeImageFile(std::span<const uint8_t> encoded, int channels) {
    ImageFile image;
    if (encoded.empty()) return image;
    const std::string_view text(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    if (text.starts_with("pixels") || text.starts_with("#") || text.starts_with("image ")) { // a pixel picture (its
        // comments come first, if any)
        image = decodePixelPicture(text);
        if (image.valid() && channels != 4) { // (RGBA to what was asked for)
            std::vector<uint8_t> out;
            out.reserve((size_t)image.width * image.height * (size_t)channels);
            for (size_t i = 0; i < image.pixels.size(); i += 4)
                for (int c = 0; c < channels; ++c) out.push_back(image.pixels[i + (size_t)std::min(c, 2)]);
            image.pixels = std::move(out);
            image.channels = channels;
        }
        if (image.valid() || !image.image.empty() || text.starts_with("pixels")) return image; // (its pixels elsewhere)
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_memory(encoded.data(), (int)encoded.size(), &w, &h, &n, channels);
    if (!data) return image;
    image.width = w;
    image.height = h;
    image.channels = channels;
    image.pixels.assign(data, data + (size_t)w * h * channels);
    stbi_image_free(data);
    return image;
}

float PictureState::length() const {
    float sum = 0;
    for (float s : seconds) sum += s;
    return sum;
}

int PictureState::cellAt(float t) const {
    if (cells.empty()) return 0;
    const float total = length();
    if (total <= 0) return cells.front();
    if (once && t >= total) return cells.back();
    t = std::fmod(std::max(t, 0.0f), total);
    for (size_t i = 0; i < cells.size(); ++i) {
        if (t < seconds[i]) return cells[i];
        t -= seconds[i];
    }
    return cells.back();
}

int PictureState::cellAtWay(float meters) const {
    if (cells.empty() || way <= 0) return cells.empty() ? 0 : cells.front();
    const long step = (long)std::floor(std::max(meters, 0.0f) / way);
    if (once && step >= (long)cells.size()) return cells.back();
    return cells[(size_t)(step % (long)cells.size())];
}

const PictureState* PictureCells::find(std::string_view name) const {
    for (const PictureState& s : states)
        if (s.name == name) return &s;
    return nullptr;
}

const PictureHand* PictureCells::hand(int cell) const {
    const PictureHand* found = nullptr;
    for (const PictureHand& h : hands) { // (a line for this cell wins over one for every cell)
        if (h.cell == cell) return &h;
        if (h.cell < 0 && !found) found = &h;
    }
    return found;
}

namespace {
// A line "anim NAME CELLS... [ms T...] [m WAY] [below SPEED] [once]" (decodePixelPicture); false if it says nothing
bool readState(std::istringstream& words, PictureState& state) {
    if (!(words >> state.name)) return false;
    std::string word, mode = "cells";
    std::vector<float> ms;
    while (words >> word) {
        if (word == "ms" || word == "m" || word == "below") { mode = word; continue; }
        if (word == "once") { state.once = true; continue; }
        char* end = nullptr;
        if (mode == "cells") {
            const long first = std::strtol(word.c_str(), &end, 10);
            long last = first;
            if (*end == '-') last = std::strtol(end + 1, &end, 10);
            if (first < 1 || last < 1 || last - first > 64 || first - last > 64) continue;
            for (long c = first; ; c += first <= last ? 1 : -1) {
                if (state.cells.size() < 256) state.cells.push_back((int)c - 1);
                if (c == last) break;
            }
        } else {
            const float value = std::strtof(word.c_str(), &end);
            if (end == word.c_str() || !(value > 0)) continue;
            if (mode == "ms") ms.push_back(value);
            else if (mode == "m") state.way = value;
            else state.below = value;
        }
    }
    if (state.cells.empty()) return false;
    for (size_t i = 0; i < state.cells.size(); ++i) // (one value for all; a missing one like the last)
        state.seconds.push_back(std::min((ms.empty() ? 100.0f : ms[std::min(i, ms.size() - 1)]) / 1000.0f, 60.0f));
    return true;
}
} // namespace

ImageFile decodePixelPicture(std::string_view text) {
    ImageFile image;
    int width = 0, height = 0, frames = 1;
    PictureCells cells;
    std::string source;
    std::array<uint32_t, 256> colors{}; // RGBA (byte order R, G, B, A in memory) per character, 0 = transparent
    std::vector<std::string> rows;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("pixels ")) {
            std::istringstream words(line.substr(7));
            words >> width >> height;
            if (!(words >> frames)) frames = 1;
        } else if (line.starts_with("color ") && line.size() >= 15 && line[7] == ' ' && line[8] == '#') {
            unsigned rgb = 0;
            if (std::from_chars(line.data() + 9, line.data() + 15, rgb, 16).ec == std::errc{} && line[6] != '.')
                colors[(unsigned char)line[6]] = 0xFF000000u | (rgb & 0xFFu) << 16 | (rgb & 0xFF00u) | (rgb >> 16 & 0xFFu);
        } else if (line.starts_with("row ")) {
            rows.push_back(line.substr(4));
        } else if (line.starts_with("anim ")) {
            std::istringstream words(line.substr(5));
            if (PictureState state; readState(words, state) && cells.states.size() < 32) cells.states.push_back(state);
        } else if (line.starts_with("hand ")) {
            // ("hand [CELL] X Y [turn DEGREES] [hold STATE]": two or three numbers, then the words)
            std::istringstream words(line.substr(5));
            std::vector<int> numbers;
            PictureHand       hand;
            for (std::string word; words >> word;) {
                if (word == "turn") words >> hand.turn;
                else if (word == "hold") words >> hand.hold;
                else if (int n = 0; std::from_chars(word.data(), word.data() + word.size(), n).ec == std::errc{} &&
                                    hand.hold.empty() && hand.turn == 0)
                    numbers.push_back(n);
                else break;
            }
            if (numbers.size() == 2 || numbers.size() == 3) {
                const size_t at = numbers.size() - 2;
                hand.cell = at ? numbers[0] - 1 : -1;
                hand.x = numbers[at], hand.y = numbers[at + 1];
                cells.hands.push_back(hand);
            }
        } else if (line.starts_with("sink ")) {
            int sink = 0;
            std::from_chars(line.data() + 5, line.data() + line.size(), sink);
            cells.sink = std::clamp(sink, 0, 8);
        } else if (line == "drape") {
            cells.drape = true;
        } else if (line.starts_with("image ")) {
            source = line.substr(6);
            while (!source.empty() && source.back() == ' ') source.pop_back();
        }
    }
    frames = std::clamp(frames, 1, 64);
    // (cells that do not exist are left out: a state of none is no state)
    for (PictureState& s : cells.states)
        for (size_t i = s.cells.size(); i-- > 0;)
            if (s.cells[i] >= frames) {
                s.cells.erase(s.cells.begin() + (ptrdiff_t)i);
                s.seconds.erase(s.seconds.begin() + (ptrdiff_t)i);
            }
    std::erase_if(cells.states, [](const PictureState& s) { return s.cells.empty(); });
    image.cells = std::move(cells);
    image.image = source;
    if (!source.empty()) { // (the pixels come from another file: the caller takes them)
        image.frames = frames;
        image.width = width * frames;
        image.height = height;
        return image;
    }
    if (width < 1 || height < 1 || width * frames > 1024 || height > 1024) return image;
    image.width = width * frames;
    image.height = height;
    image.channels = 4;
    image.frames = frames;
    image.pixels.assign((size_t)image.width * (size_t)height * 4, 0);
    for (int y = 0; y < height && y < (int)rows.size(); ++y)
        for (int x = 0; x < image.width && x < (int)rows[(size_t)y].size(); ++x) {
            const uint32_t c = colors[(unsigned char)rows[(size_t)y][(size_t)x]];
            std::memcpy(&image.pixels[((size_t)y * (size_t)image.width + (size_t)x) * 4], &c, 4);
        }
    return image;
}

ImageFile loadImageFile(const std::filesystem::path& path, int channels) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return decodeImageFile(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), channels);
}
