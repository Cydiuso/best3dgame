#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

// Read a WAV (PCM 16/24/32 bit or 32-bit float, mono or stereo): returns mono at sampleRate, stereo is averaged, other
// sample rates are converted linearly. false if the file is missing or unknown.
bool loadWavMono(const std::filesystem::path& path, int sampleRate, std::vector<float>& out);
// ... the same of the bytes of a WAV file (a sound of a project, sent with the content of its server)
bool decodeWavMono(std::span<const uint8_t> file, int sampleRate, std::vector<float>& out);

// Save stereo (interleaved L, R) as a 16-bit WAV (test recordings)
bool saveWavStereo(const std::filesystem::path& path, int sampleRate, const std::vector<float>& interleaved);
