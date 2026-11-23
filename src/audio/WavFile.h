#pragma once

#include <filesystem>
#include <vector>

// Read a WAV (PCM 16/24/32 bit or 32-bit float, mono or stereo): returns mono at sampleRate, stereo is averaged, other
// sample rates are converted linearly. false if the file is missing or unknown.
bool loadWavMono(const std::filesystem::path& path, int sampleRate, std::vector<float>& out);

// Save stereo (interleaved L, R) as a 16-bit WAV (test recordings)
bool saveWavStereo(const std::filesystem::path& path, int sampleRate, const std::vector<float>& interleaved);
