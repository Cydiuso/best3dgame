#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "audio/Mixer.h"

// Alle Klänge des Spiels
enum class Sound : uint8_t {
    AxeWood,   // Axt trifft Holz
    Swing,     // Waffe schwingt durch die Luft
    TreeCreak, // Stamm knarzt und bricht, Baum beginnt zu fallen
    TreeCrash, // Baum schlägt auf
    Step,      // Schritt im Gras
    Jump,
    Land,
    Hit,       // Treffer an einer Figur
    Death,     // Figur bricht zusammen
    UiClick,
    UiHover,
    Bird,      // Vogelruf (Atmosphäre)
    WaterLap,  // Plätschern am Teich
    Wind,      // Endlosschleife (Atmosphäre), Lautstärke nach der Windstärke
    Storm,     // Endlosschleife: Heulen bei starkem Wind
    Rustle,    // Endlosschleife: Laubrauschen der Bäume ringsum im Wind
    Crickets,  // Endlosschleife: Grillen zirpen (nachts), Lautstärke nach der Tageszeit
    Owl,       // Eulenruf aus den Bäumen (nachts)
    Frog,      // Froschquaken am Wasser (nachts)
    // Schritte je Untergrund (world/GroundSurface.h; Step = Gras)
    StepLeaves, StepDirt, StepGravel, StepRock, StepSnow, StepMud, StepWater, StepWood,
    Count
};

struct SoundDef {
    const char* file;     // Dateiname ohne Endung für eigene WAVs ("<file>_<n>.wav" bzw. "<file>.wav")
    int         variants; // so viele Abwandlungen, damit Wiederholungen nicht mechanisch klingen
};
const SoundDef& soundDef(Sound sound);

// Hält alle Klänge im Speicher (Mono, 48 kHz, Float; zusammen gut 9 MB, davon über die Hälfte die Windschleifen).
// Standard: beim Start prozedural erzeugt (SoundSynth.cpp). Liegt im Ordner sounds/ neben dem Programm eine WAV-
// Datei mit passendem Namen, ersetzt sie die jeweilige Abwandlung (z. B. sounds/axt_holz_2.wav).
class SoundBank {
public:
    void load(const std::filesystem::path& overrideDir);

    // Abwandlung variant (wird auf die vorhandene Anzahl begrenzt)
    const SoundBuffer* get(Sound sound, int variant = 0) const;
    int                variants(Sound sound) const { return (int)sounds_[(size_t)sound].size(); }

private:
    std::array<std::vector<SoundBuffer>, (size_t)Sound::Count> sounds_;
};

// Prozeduraler Klang (SoundSynth.cpp); variant wählt die Abwandlung (deterministisch)
std::vector<float> synthesizeSound(Sound sound, int variant);
