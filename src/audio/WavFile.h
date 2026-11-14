#pragma once

#include <filesystem>
#include <vector>

// WAV lesen (PCM 16/24/32 Bit oder 32-Bit-Float, Mono oder Stereo): liefert Mono mit sampleRate,
// Stereo wird gemittelt, andere Abtastraten linear umgerechnet. false, wenn die Datei fehlt oder unbekannt ist.
bool loadWavMono(const std::filesystem::path& path, int sampleRate, std::vector<float>& out);

// Stereo (verschränkt L, R) als 16-Bit-WAV speichern (Testaufnahmen)
bool saveWavStereo(const std::filesystem::path& path, int sampleRate, const std::vector<float>& interleaved);
