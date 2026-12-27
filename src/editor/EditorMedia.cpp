// Sounds and images of a project in the editor – see Editor.h.
//
// The editor plays sounds with the audio code of the game (audio/Mixer, SoundBank, platform/AudioDevice). The device is
// opened only when the first sound is played: a machine without one only gets a line in the log, and the buttons work
// without a sound. The volume is the one of the game's settings (settings.txt, "volume").
//
// Script steps (test runs): sound-play NAME (as a click on its play button: the one playing stops), sound-stop.
#include <algorithm>
#include <cstdlib>
#include <format>
#include <fstream>

#include "audio/SoundBank.h"
#include "audio/WavFile.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/AudioDevice.h"

namespace {
// The master volume of the game (0..1); its standard where the settings say nothing
float gameVolume() {
    int percent = 70;
    std::ifstream settings(userConfigDir() / "best3dgame" / "settings.txt");
    for (std::string line; std::getline(settings, line);)
        if (line.starts_with("volume=")) percent = std::clamp(std::atoi(line.c_str() + 7), 0, 100);
    return (float)percent / 100.0f;
}
} // namespace

struct Editor::SoundPreview {
    SoundBank   bank;       // the sounds of the engine
    Mixer       mixer;
    AudioDevice device;     // (declared last: closed first, the audio thread ends before the mixer goes)
    bool        opened = false; // tried to
    std::string name;           // the sound playing (empty: none)
    std::string project;        // ... of this project
    Mixer::VoiceId voice = 0;
    int         engineSound = -1; // a sound of the engine still being made (voice 0)
    double      ends = 0;         // s (time_ of the editor)
};

bool Editor::soundPlaying(const std::string& name) const { return preview_ && !name.empty() && preview_->name == name; }

void Editor::stopSound() {
    if (!preview_ || preview_->name.empty()) return;
    preview_->mixer.stop(preview_->voice);
    preview_->voice = 0;
    preview_->engineSound = -1;
    preview_->name.clear();
}

void Editor::toggleSound(const std::string& name) {
    if (soundPlaying(name)) {
        stopSound();
        logInfo("Editor: sound \"{}\" stopped", name);
        return;
    }
    stopSound();
    // A file of the project first: it stands in for a sound of the engine of the same name
    std::shared_ptr<SoundBuffer> own;
    int engine = -1;
    if (const std::vector<uint8_t> bytes = projectFile(project_, name + ".wav"); !bytes.empty()) {
        own = std::make_shared<SoundBuffer>();
        if (!decodeWavMono(bytes, AudioDevice::kSampleRate, own->samples) || own->samples.empty()) {
            say(trf("\"{}\" is no WAV file the engine reads (PCM 16, 24 or 32 bit, or float)", name + ".wav"), 6);
            return;
        }
    } else {
        for (int i = 0; i < (int)Sound::Count; ++i)
            if (name == soundDef((Sound)i).file) engine = i;
        if (engine < 0) {
            if (!name.empty()) say(trf("There is no sound \"{}\"", name), 5);
            return;
        }
    }
    if (!preview_) {
        preview_ = std::make_shared<SoundPreview>();
        preview_->bank.load(executableDir() / "sounds");
    }
    SoundPreview& p = *preview_;
    if (!p.opened) {
        p.opened = true;
        if (!p.device.open([mixer = &p.mixer](float* out, int frames) { mixer->render(out, frames); }))
            logInfo("Editor: no audio device - sounds are not heard");
    }
    if (!p.device.isOpen()) say(tr("No audio device: the sound cannot be heard"), 4);
    p.mixer.setMasterVolume(gameVolume());
    p.name = name;
    p.project = project_.name;
    if (own) {
        const double seconds = (double)own->samples.size() / AudioDevice::kSampleRate;
        p.voice = p.mixer.play(std::shared_ptr<const SoundBuffer>(std::move(own)), {});
        p.ends = time_ + seconds;
        logInfo("Editor: playing sound \"{}\" ({:.2f} s)", name, seconds);
    } else {
        p.engineSound = engine; // (made on another thread when it is first asked for: updateSoundPreview)
        p.ends = time_ + 30;
        logInfo("Editor: playing sound \"{}\" of the engine", name);
        updateSoundPreview();
    }
}

void Editor::updateSoundPreview() {
    if (!preview_ || preview_->name.empty()) return;
    SoundPreview& p = *preview_;
    if (p.project != project_.name || page_ != Page::Editor) {
        stopSound();
        return;
    }
    if (p.engineSound >= 0) {
        const SoundBuffer* sound = p.bank.get((Sound)p.engineSound);
        if (!sound) return;
        p.engineSound = -1;
        p.voice = p.mixer.play(sound, {});
        p.ends = time_ + (double)sound->samples.size() / AudioDevice::kSampleRate;
    } else if (time_ >= p.ends) {
        p.name.clear();
    }
}

void Editor::playButton(const std::string& name, float x, float y, float size) {
    if (name.empty()) return;
    const bool playing = soundPlaying(name);
    if (ui_->button("", x, y, size, size)) toggleSound(name);
    iconCentered(soundPlaying(name) ? Icon::Stop : Icon::Play, x + size * 0.5f, y + size * 0.5f, playing ? th().accent : th().text);
    const Input& in = window_->input();
    if (in.mouseX() >= x && in.mouseX() < x + size && in.mouseY() >= y && in.mouseY() < y + size)
        panelHint_ = playing ? tr("Stop the sound") : trf("Listen to the sound \"{}\"", name);
}

bool Editor::runMediaScript(const std::vector<std::string>& w) {
    if (w[0] == "sound-play" && w.size() > 1) toggleSound(w[1]);
    else if (w[0] == "sound-stop") stopSound();
    else return false;
    return true;
}
