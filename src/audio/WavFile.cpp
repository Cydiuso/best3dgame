#include "audio/WavFile.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace {

uint32_t read32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t read16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(v >> (8 * i)));
}
void put16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back((uint8_t)v);
    out.push_back((uint8_t)(v >> 8));
}

} // namespace

bool loadWavMono(const std::filesystem::path& path, int sampleRate, std::vector<float>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return decodeWavMono(file, sampleRate, out);
}

bool decodeWavMono(std::span<const uint8_t> file, int sampleRate, std::vector<float>& out) {
    if (file.size() < 12 || memcmp(file.data(), "RIFF", 4) != 0 || memcmp(file.data() + 8, "WAVE", 4) != 0)
        return false;

    // Walk the chunks: "fmt " describes the format, "data" holds the samples
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    const uint8_t* data = nullptr;
    size_t dataSize = 0;
    for (size_t at = 12; at + 8 <= file.size();) {
        const uint32_t size = read32(&file[at + 4]);
        const uint8_t* body = file.data() + at + 8; // (not file[at + 8]: that may be the end)
        if (at + 8 + size > file.size()) break;
        if (memcmp(&file[at], "fmt ", 4) == 0 && size >= 16) {
            format = read16(body);
            channels = read16(body + 2);
            rate = read32(body + 4);
            bits = read16(body + 14);
            if (format == 0xFFFE && size >= 26) format = read16(body + 24); // WAVE_FORMAT_EXTENSIBLE: subtype
        } else if (memcmp(&file[at], "data", 4) == 0) {
            data = body;
            dataSize = size;
        }
        at += 8 + size + (size & 1); // chunks are padded to even lengths
    }
    const bool pcm = format == 1 && (bits == 16 || bits == 24 || bits == 32);
    const bool ieee = format == 3 && bits == 32;
    // (a rate outside of this is a broken file: a rate of 1 would make hours, and gigabytes, of a few seconds)
    if (!data || channels < 1 || channels > 2 || rate < 4000 || rate > 384000 || (!pcm && !ieee)) return false;

    const size_t bytes = bits / 8, frames = dataSize / (bytes * channels);
    auto sampleAt = [&](size_t i) -> float {
        const uint8_t* p = data + i * bytes;
        if (ieee) {
            float f;
            memcpy(&f, p, 4);
            return f;
        }
        if (bits == 16) return (float)(int16_t)read16(p) / 32768.0f;
        if (bits == 24) return (float)((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8) / 8388608.0f;
        return (float)(int32_t)read32(p) / 2147483648.0f;
    };
    std::vector<float> mono(frames);
    for (size_t f = 0; f < frames; ++f)
        mono[f] = channels == 1 ? sampleAt(f) : 0.5f * (sampleAt(2 * f) + sampleAt(2 * f + 1));

    // Convert to the sample rate of the game (linear – good enough for short effects)
    const double step = (double)rate / sampleRate;
    const size_t outFrames = frames > 1 ? (size_t)((double)(frames - 1) / step) + 1 : frames;
    if (outFrames > (size_t)sampleRate * 60 * 20) return false; // (20 minutes: longer is no sound of a game)
    out.resize(outFrames);
    for (size_t i = 0; i < outFrames; ++i) {
        const double pos = (double)i * step;
        const size_t k = std::min((size_t)pos, frames - 1);
        const float frac = (float)(pos - (double)k);
        out[i] = k + 1 < frames ? mono[k] + (mono[k + 1] - mono[k]) * frac : mono[k];
    }
    return !out.empty();
}

bool saveWavStereo(const std::filesystem::path& path, int sampleRate, const std::vector<float>& interleaved) {
    std::vector<uint8_t> file;
    const uint32_t dataSize = (uint32_t)(interleaved.size() * 2);
    file.insert(file.end(), {'R', 'I', 'F', 'F'});
    put32(file, 36 + dataSize);
    file.insert(file.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(file, 16);
    put16(file, 1); // PCM
    put16(file, 2); // channels
    put32(file, (uint32_t)sampleRate);
    put32(file, (uint32_t)sampleRate * 4);
    put16(file, 4);  // bytes per frame
    put16(file, 16); // bits per sample
    file.insert(file.end(), {'d', 'a', 't', 'a'});
    put32(file, dataSize);
    for (float v : interleaved) put16(file, (uint16_t)(int16_t)std::clamp(v * 32767.0f, -32768.0f, 32767.0f));
    std::ofstream out(path, std::ios::binary);
    return (bool)out.write((const char*)file.data(), (std::streamsize)file.size());
}
