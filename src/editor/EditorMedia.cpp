// Sounds and images of a project in the editor – see Editor.h.
//
// The editor plays sounds with the audio code of the game (audio/Mixer, SoundBank, platform/AudioDevice). The device is
// opened only when the first sound is played: a machine without one only gets a line in the log, and the buttons work
// without a sound. The volume is the one of the game's settings (settings.txt, "volume").
//
// The files of the folders "images" and "sounds" of a project are cards of the asset browser (Editor::MediaFile; paths
// ":images/NAME" and ":sounds/NAME", ':' is in no name a user can give): images with a thumbnail, sounds with their
// waveform, a large view on a double click, renaming (templates, runes, scripts, maps and pixel pictures that name the
// file follow - Editor::mediaUses is the one walk for that and for "Used by") and deleting. Both work on the file right
// away and are not undone with Ctrl+Z. Decoding and shrinking happen on a thread of their own (Editor::Media); the
// thumbnails lie in the rows of the image atlas that the project selection uses for its pictures, as a cache of the
// cards seen last.
//
// Script steps (test runs): sound-play NAME (as a click on its play button: the one playing stops), sound-stop.
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "audio/SoundBank.h"
#include "audio/WavFile.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/GameExport.h"
#include "editor/ui/EditorLayout.h"
#include "platform/AudioDevice.h"
#include "platform/Keys.h"
#include "renderer/image/ImageFile.h"
#include "renderer/passes/HudRenderer.h"

namespace {
// The master volume of the game (0..1); its standard where the settings say nothing
float gameVolume() {
    int percent = 70;
    std::ifstream settings(programConfigDir() / "settings.txt");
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

// ---------------------------------------------------------------------------------------------------------------------
// The files of "images" and "sounds" as cards of the asset browser
// ---------------------------------------------------------------------------------------------------------------------
namespace {
std::string utf8Name(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
std::filesystem::path utf8Path(std::string_view s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

std::string asciiLower(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return out;
}

std::string sizeText(uint64_t bytes) {
    if (bytes >= (1u << 20)) return std::format("{:.1f} MB", (double)bytes / (1u << 20));
    return std::format("{} KB", std::max<uint64_t>(1, (bytes + 512) >> 10));
}

std::string lengthText(float seconds) { return std::format("{:.2f} s", seconds); }

// The section of an RGBA picture shrunk to w x h: each pixel the average of what it covers, the colors weighted by
// their alpha (a transparent pixel lends none). Larger than the source: the nearest pixel (pixel art stays crisp)
std::vector<uint32_t> resized(const uint8_t* rgba, int stride, int sw, int sh, int w, int h) {
    std::vector<uint32_t> out((size_t)w * (size_t)h);
    for (int y = 0; y < h; ++y) {
        const int y0 = (int)((int64_t)y * sh / h), y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * sh / h));
        for (int x = 0; x < w; ++x) {
            const int x0 = (int)((int64_t)x * sw / w), x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * sw / w));
            uint64_t r = 0, g = 0, b = 0, a = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const uint8_t* p = rgba + ((size_t)sy * (size_t)stride + (size_t)x0) * 4;
                for (int sx = x0; sx < x1; ++sx, p += 4) r += (uint64_t)p[0] * p[3], g += (uint64_t)p[1] * p[3], b += (uint64_t)p[2] * p[3], a += p[3];
            }
            const uint64_t n = (uint64_t)(y1 - y0) * (uint64_t)(x1 - x0);
            if (a == 0) continue;
            out[(size_t)y * (size_t)w + (size_t)x] = (uint32_t)(r / a) | (uint32_t)(g / a) << 8 | (uint32_t)(b / a) << 16 | (uint32_t)(a / n) << 24;
        }
    }
    return out;
}

// The size that fits into maxW x maxH with the same shape (enlarged only by whole steps)
void fitted(int sw, int sh, int maxW, int maxH, int& w, int& h) {
    float scale = std::min((float)maxW / (float)sw, (float)maxH / (float)sh);
    if (scale > 1) scale = std::floor(scale);
    w = std::max(1, (int)std::lround((float)sw * scale));
    h = std::max(1, (int)std::lround((float)sh * scale));
}

constexpr int kWaveBars = 256;
constexpr int kSlotsPerRow = (int)HudRenderer::kImageAtlasSize / 128;
constexpr int kSlots = kSlotsPerRow * (((int)HudRenderer::kImageAtlasSize - kPreviewStripTop) / 128);
constexpr int kLargeW = 2046, kLargeH = 1022; // the large view lies in the same strip, a pixel in from its edges
constexpr int kNewPerFrame = 12;              // thumbnails copied into the atlas in one frame

} // namespace

// What was made of one file
struct MediaData {
    bool     done = false, failed = false;
    int      width = 0, height = 0, frames = 1; // of the picture
    int      w = 0, h = 0;                      // of the pixels below
    bool     clear = false;                     // some of them are transparent
    std::vector<uint32_t> pixels;
    float    seconds = 0;                       // of the sound
    std::vector<float>    peaks;                // kWaveBars values 0..1: how loud each part is
};

namespace {
struct MediaJob {
    std::string           name;
    uint64_t              stamp = 0;
    bool                  sound = false, large = false;
    std::filesystem::path file;  // read from here ...
    std::vector<uint8_t>  bytes; // ... or these (what a built-in example brings)
};

// The bytes of a file in one short read: the worker holds no file open while it decodes, and renaming or deleting
// takes this lock too (Windows refuses both for a file that is open)
std::vector<uint8_t> readBytes(const std::filesystem::path& file, std::mutex& files) {
    std::lock_guard held(files);
    return readFileBytes(file).value_or(std::vector<uint8_t>());
}

MediaData make(const MediaJob& job, std::mutex& files) {
    MediaData out;
    out.done = true;
    if (job.sound) {
        std::vector<float> samples;
        const bool ok = decodeWavMono(job.bytes.empty() ? readBytes(job.file, files) : job.bytes, AudioDevice::kSampleRate, samples);
        if (!ok || samples.empty()) {
            out.failed = true;
            return out;
        }
        out.seconds = (float)samples.size() / AudioDevice::kSampleRate;
        out.peaks.assign(kWaveBars, 0.0f);
        for (size_t i = 0; i < samples.size(); ++i) {
            float& peak = out.peaks[i * kWaveBars / samples.size()];
            peak = std::max(peak, std::min(1.0f, std::fabs(samples[i])));
        }
        return out;
    }
    ImageFile image = decodeImageFile(job.bytes.empty() ? readBytes(job.file, files) : job.bytes, 4);
    out.width = image.width, out.height = image.height, out.frames = std::max(1, image.frames);
    if (!image.valid() && !image.image.empty() && job.bytes.empty()) { // a pixel picture of another file
        const PictureCells cells = image.cells;
        const int frames = out.frames;
        image = decodeImageFile(readBytes(job.file.parent_path() / utf8Path(image.image), files), 4);
        out.width = image.width, out.height = image.height, out.frames = frames;
        if (image.valid()) image.frames = frames;
    }
    if (!image.valid()) {
        out.failed = true;
        return out;
    }
    out.width = image.width / out.frames, out.height = image.height;
    // A card shows the first of the pictures side by side, the large view all of them
    const int sw = job.large ? image.width : out.width;
    fitted(sw, image.height, job.large ? kLargeW : 128, job.large ? kLargeH : 128, out.w, out.h);
    out.pixels = resized(image.pixels.data(), image.width, sw, image.height, out.w, out.h);
    out.clear = std::ranges::any_of(out.pixels, [](uint32_t c) { return (c >> 24) < 250; });
    return out;
}
} // namespace

struct Editor::Media {
    // --- the worker: one thread, what was asked for last first (what is on the screen now) ---
    std::mutex              mutex;
    std::mutex              files; // held while a file of the project is read, renamed or removed
    std::condition_variable wake;
    std::deque<MediaJob>    jobs;
    std::vector<std::pair<MediaJob, MediaData>> results;
    std::jthread            thread; // (declared last: stopped and joined first)

    struct Item {
        uint64_t  stamp = 0;
        bool      asked = false;
        MediaData data;
        int       slot = -1; // in the atlas
    };
    std::map<std::string, Item> items;
    struct Slot {
        std::string name; // empty: free
        uint64_t    used = 0; // frame
    };
    Slot slots[kSlots];
    int  dirtyTop = INT32_MAX, dirtyBottom = 0, fresh = 0; // rows of the atlas written this frame
    // The large view
    std::string large;       // name it shows the picture of
    MediaData   largeData;
    bool        largeUploaded = false;

    Media() {
        thread = std::jthread([this](std::stop_token stop) {
            std::stop_callback woken(stop, [this] {
                { std::lock_guard lock(mutex); }
                wake.notify_all();
            });
            while (!stop.stop_requested()) {
                MediaJob job;
                {
                    std::unique_lock lock(mutex);
                    wake.wait(lock, [&] { return stop.stop_requested() || !jobs.empty(); });
                    if (stop.stop_requested()) return;
                    job = std::move(jobs.back());
                    jobs.pop_back();
                }
                MediaData data;
                try {
                    data = make(job, files);
                } catch (const std::exception& error) { // (a broken or huge file: a name that is no UTF-8, no memory)
                    logInfo("Editor: {} cannot be read: {}", job.name, error.what());
                    data = {};
                    data.done = data.failed = true;
                }
                job.bytes.clear();
                std::lock_guard lock(mutex);
                results.emplace_back(std::move(job), std::move(data));
            }
        });
    }
    void add(MediaJob job) {
        {
            std::lock_guard lock(mutex);
            jobs.push_back(std::move(job));
        }
        wake.notify_one();
    }
};

Editor::Media& Editor::media() {
    if (!media_) media_ = std::make_shared<Media>();
    return *media_;
}

// The files of the two folders of the project (and what a built-in example brings), sorted by name
void Editor::refreshMedia() {
    mediaAt_ = time_;
    mediaOf_ = project_.name;
    mediaList_.clear();
    std::error_code ec;
    for (const bool sound : {false, true}) {
        const std::filesystem::path dir = projectDirFor(project_.name) / (sound ? "sounds" : "images");
        for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = utf8Name(it->path().filename());
            if (!it->is_regular_file(ec) || !(sound ? isSoundFileName(name) : isImageFileName(name))) continue;
            const auto changed = it->last_write_time(ec);
            const uint64_t bytes = it->file_size(ec);
            mediaList_.push_back({.name = name, .sound = sound, .stamp = ec ? 0 : (uint64_t)changed.time_since_epoch().count() ^ bytes,
                                  .bytes = bytes});
        }
        ec.clear();
    }
    for (const auto& [name, data] : project_.images) {
        const bool sound = isSoundFileName(name);
        if (name.starts_with(kPackageMark) || (!sound && !isImageFileName(name)) ||
            std::ranges::find(mediaList_, name, &MediaFile::name) != mediaList_.end())
            continue;
        mediaList_.push_back({.name = name, .sound = sound, .embedded = true, .stamp = data.size(), .bytes = data.size()});
    }
    std::ranges::sort(mediaList_, {}, &MediaFile::name);
    mediaStamp_ = 0;
    auto mix = [&](uint64_t value) { mediaStamp_ = (mediaStamp_ ^ value) * 0x100000001B3ull; };
    for (const MediaFile& file : mediaList_) mix(std::hash<std::string>{}(file.name)), mix(file.stamp);
    if (project_.name.empty()) return;
    for (const std::string& name : listScenes(project_.name, project_.map)) {
        const auto changed = std::filesystem::last_write_time(sceneDirFor(name, project_.name) / "scene.txt", ec);
        if (!ec) mix(std::hash<std::string>{}(name)), mix((uint64_t)changed.time_since_epoch().count());
        ec.clear();
    }
}

const Editor::MediaFile* Editor::findMedia(std::string_view path) const {
    const bool sound = path.starts_with(kSoundsFolder);
    const std::string_view folder = sound ? kSoundsFolder : kImagesFolder;
    if (!path.starts_with(folder) || path.size() <= folder.size() + 1 || path[folder.size()] != '/') return nullptr;
    const std::string_view name = path.substr(folder.size() + 1);
    const auto at = std::ranges::find(mediaList_, name, &MediaFile::name);
    return at != mediaList_.end() && at->sound == sound ? &*at : nullptr;
}

std::string Editor::mediaPath(const MediaFile& file) {
    return std::string(file.sound ? kSoundsFolder : kImagesFolder) + "/" + file.name;
}

bool Editor::hasMedia(bool sound) const { return std::ranges::any_of(mediaList_, [&](const MediaFile& f) { return f.sound == sound; }); }

// Per frame: the list (once a second), what the worker has made, and the rows of the atlas that changed
void Editor::updateMedia() {
    if (page_ != Page::Editor) return;
    if (mediaOf_ != project_.name || time_ - mediaAt_ > 1.0) refreshMedia();
    if (!media_) return;
    Media& m = *media_;
    std::vector<std::pair<MediaJob, MediaData>> results;
    {
        std::lock_guard lock(m.mutex);
        results.swap(m.results);
    }
    for (auto& [job, data] : results) {
        if (job.large) {
            if (m.large == job.name) m.largeData = std::move(data), m.largeUploaded = false;
            continue;
        }
        Media::Item& item = m.items[job.name];
        if (item.stamp != job.stamp) continue; // (changed again meanwhile)
        item.data = std::move(data);
        item.asked = false;
        for (Media::Slot& slot : m.slots) // (the picture that was there is of the old file)
            if (slot.name == job.name) slot.name.clear();
        item.slot = -1;
    }
}

// The icon of the finished game (EditorExport.cpp), made anew when the project names another image or its files changed
const MediaData* Editor::gameIconData() {
    Media&         m = media();
    Media::Item&   item = m.items[kGameIconMedia];
    const uint64_t stamp = std::hash<std::string>{}(project_.name + "\n" + project_.game.icon) ^ mediaStamp_;
    if (!item.data.done || item.stamp != stamp) {
        constexpr int kSize = 128;
        item = {.stamp = stamp};
        item.data.w = item.data.h = item.data.width = item.data.height = kSize;
        item.data.pixels.resize((size_t)kSize * kSize);
        const IconSource icon = iconOf(project_);
        item.data.failed = !icon.valid();
        std::memcpy(item.data.pixels.data(), iconPixels(icon, kSize).data(), item.data.pixels.size() * 4);
        item.data.done = true;
        for (Media::Slot& slot : m.slots)
            if (slot.name == kGameIconMedia) slot.name.clear();
    }
    return &item.data;
}

// What is known of a file; asks the worker for it when it is new or changed (nullptr: nothing yet)
const MediaData* Editor::mediaData(const std::string& name) {
    if (name == kGameIconMedia) return gameIconData();
    const bool sound = isSoundFileName(name);
    const auto file = std::ranges::find_if(mediaList_, [&](const MediaFile& f) { return f.sound == sound && f.name == name; });
    if (file == mediaList_.end()) return nullptr;
    Media& m = media();
    Media::Item& item = m.items[name];
    if (item.stamp != file->stamp || (!item.data.done && !item.asked)) {
        item.stamp = file->stamp;
        item.asked = true;
        MediaJob job{.name = name, .stamp = file->stamp, .sound = sound};
        if (file->embedded) job.bytes = projectFile(project_, name);
        else job.file = projectDirFor(project_.name) / (sound ? "sounds" : "images") / utf8Path(name);
        m.add(std::move(job));
    }
    return item.data.done ? &item.data : nullptr;
}

// Another has written the strip of the atlas (the pictures of the projects, the large view)
void Editor::forgetThumbnails() {
    if (!media_) return;
    for (Media::Slot& slot : media_->slots) slot.name.clear();
    for (auto& [name, item] : media_->items) item.slot = -1;
}

// The cell of the image atlas with this thumbnail; -1: not made (yet), or no room in this frame
int Editor::thumbnailSlot(const std::string& name) {
    const MediaData* data = mediaData(name);
    if (!data || data->failed || data->pixels.empty() || !mediaView_.empty()) return -1;
    Media& m = *media_;
    Media::Item& item = m.items[name];
    if (item.slot >= 0 && m.slots[item.slot].name == name) {
        m.slots[item.slot].used = frameNo_;
        return item.slot;
    }
    constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
    if (m.fresh >= kNewPerFrame || thumbAtlas_.size() != (size_t)kAtlas * kAtlas) return -1;
    int free = -1;
    for (int i = 0; i < kSlots; ++i) { // an empty cell, otherwise the one not seen for the longest
        if (m.slots[i].name.empty()) {
            free = i;
            break;
        }
        if (m.slots[i].used + 1 < frameNo_ && (free < 0 || m.slots[i].used < m.slots[free].used)) free = i;
    }
    if (free < 0) return -1;
    if (auto old = m.items.find(m.slots[free].name); old != m.items.end()) old->second.slot = -1;
    const int x0 = (free % kSlotsPerRow) * 128, y0 = kPreviewStripTop + (free / kSlotsPerRow) * 128;
    for (int y = 0; y < data->h; ++y)
        std::copy_n(data->pixels.data() + (size_t)y * (size_t)data->w, data->w, thumbAtlas_.data() + (size_t)(y0 + y) * kAtlas + x0);
    m.slots[free] = {name, frameNo_};
    item.slot = free;
    m.dirtyTop = std::min(m.dirtyTop, y0);
    m.dirtyBottom = std::max(m.dirtyBottom, y0 + 128);
    ++m.fresh;
    return free;
}

// Before the frame is drawn: the new thumbnails into the atlas of the renderer, and the picture of the large view
void Editor::flushMedia() {
    if (!media_) return;
    Media& m = *media_;
    if (m.dirtyBottom > m.dirtyTop) renderer_.uploadUiImageRows(thumbAtlas_, m.dirtyTop, m.dirtyBottom - m.dirtyTop);
    m.dirtyTop = INT32_MAX, m.dirtyBottom = 0, m.fresh = 0;
}

void Editor::checkerboard(float x, float y, float w, float h) {
    const float cell = std::max(4.0f, std::round(7 * s()));
    overlay_->rect(x, y, w, h, th().ui.field);
    for (int row = 0; (float)row * cell < h; ++row)
        for (int col = row & 1; (float)col * cell < w; col += 2)
            overlay_->rect(x + (float)col * cell, y + (float)row * cell, std::min(cell, w - (float)col * cell),
                           std::min(cell, h - (float)row * cell), th().border);
}

// The thumbnail of an image as large as fits into the box, in its middle; false: there is none (yet)
bool Editor::drawImageThumb(const std::string& name, float x, float y, float w, float h) {
    const int slot = thumbnailSlot(name);
    if (slot < 0) return false;
    const MediaData& data = media_->items[name].data;
    float scale = std::min(w / (float)data.w, h / (float)data.h);
    const float dw = std::max(1.0f, std::round((float)data.w * scale)), dh = std::max(1.0f, std::round((float)data.h * scale));
    const float dx = std::round(x + (w - dw) * 0.5f), dy = std::round(y + (h - dh) * 0.5f);
    if (data.clear) checkerboard(dx, dy, dw, dh);
    const float atlas = (float)HudRenderer::kImageAtlasSize;
    const float u = (float)((slot % kSlotsPerRow) * 128) / atlas, v = (float)(kPreviewStripTop + (slot / kSlotsPerRow) * 128) / atlas;
    const float in = 0.5f / atlas; // (the filter must not reach into the cell beside it)
    overlay_->image(dx, dy, dw, dh, u + in, v + in, u + (float)data.w / atlas - in, v + (float)data.h / atlas - in);
    return true;
}

// The loudness of a sound as bars about a middle line; played: 0..1 of it in the accent color
void Editor::drawWave(const std::vector<float>& peaks, float x, float y, float w, float h, float played) {
    const float step = std::max(2.0f, std::round(3 * s()));
    const int bars = std::max(1, (int)(w / step));
    for (int i = 0; i < bars && !peaks.empty(); ++i) {
        const size_t from = (size_t)i * peaks.size() / (size_t)bars;
        const size_t to = std::max(from + 1, (size_t)(i + 1) * peaks.size() / (size_t)bars);
        float peak = 0;
        for (size_t k = from; k < to && k < peaks.size(); ++k) peak = std::max(peak, peaks[k]);
        const float tall = std::max(1.0f, std::round(peak * h));
        overlay_->rect(x + (float)i * step, std::round(y + (h - tall) * 0.5f), std::max(1.0f, step - 1), tall,
                       (float)i < played * (float)bars ? th().accent : th().textDim);
    }
}

// How far the sound of this name is played (0..1), 0 while it does not
float Editor::playedShare(const std::string& file, float seconds) const {
    const std::string name = file.substr(0, file.rfind('.'));
    if (!soundPlaying(name) || seconds <= 0) return 0;
    return std::clamp(1.0f - (float)(preview_->ends - time_) / seconds, 0.0f, 1.0f);
}

// Where the play button of a sound card lies: its picture's lower right corner
void Editor::cardPlayRect(float cx, float cy, float cardW, float cardH, float& x, float& y, float& size) const {
    size = std::min(std::round(20 * s()), cardH - 24 * s());
    x = cx + cardW - size - 4 * s();
    y = cy + cardH - 20 * s() - size - 2 * s();
}

void Editor::drawMediaCard(const std::string& path, float cx, float cy, float cardW, float cardH, bool hot) {
    const MediaFile* file = findMedia(path);
    if (!file) return;
    const float S = s(), picH = cardH - 24 * S, small = S * 0.8f;
    const MediaData* data = mediaData(file->name);
    std::string fact;
    if (data && data->failed) fact = tr("unreadable");
    if (file->sound) {
        if (data && !data->failed) {
            fact = lengthText(data->seconds);
            drawWave(data->peaks, cx + 6 * S, cy + 16 * S, cardW - 12 * S, picH - 20 * S, playedShare(file->name, data->seconds));
        } else {
            iconCentered(Icon::Sound, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().textDim, true);
        }
        float bx, by, size;
        cardPlayRect(cx, cy, cardW, cardH, bx, by, size);
        const Input& in = window_->input();
        const std::string name = file->name.substr(0, file->name.rfind('.'));
        const bool over = hot && in.mouseX() >= bx && in.mouseX() < bx + size && in.mouseY() >= by && in.mouseY() < by + size;
        const bool playing = soundPlaying(name);
        overlay_->rect(bx, by, size, size, over ? th().ui.buttonHot : th().ui.button);
        iconCentered(playing ? Icon::Stop : Icon::Play, bx + size * 0.5f, by + size * 0.5f, playing ? th().accent : th().text);
        if (over) panelHint_ = playing ? tr("Stop the sound") : trf("Listen to the sound \"{}\"", name);
    } else {
        if (data && !data->failed) fact = std::format("{} x {}", data->width, data->height);
        if (!drawImageThumb(file->name, cx + 4 * S, cy + 15 * S, cardW - 8 * S, picH - 13 * S))
            iconCentered(Icon::Image, cx + cardW * 0.5f, cy + (cardH - 20 * S) * 0.5f, th().textDim, true);
    }
    // (left of the star in the corner)
    overlay_->text(cx + 5 * S, cy + 3 * S, fitText(fact, cardW - iconSize() - 14 * S, small), th().textDim, small, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// The large view: one image fitted (on a checkerboard where it is transparent) or one sound with its waveform
// ---------------------------------------------------------------------------------------------------------------------
void Editor::openMediaView(const std::string& path) {
    const MediaFile* file = findMedia(path);
    if (!file) return;
    mediaView_ = path;
    if (!file->sound) {
        Media& m = media();
        m.large = file->name;
        m.largeData = {};
        m.largeUploaded = false;
        MediaJob job{.name = file->name, .stamp = file->stamp, .large = true};
        if (file->embedded) job.bytes = projectFile(project_, file->name);
        else job.file = projectDirFor(project_.name) / "images" / utf8Path(file->name);
        m.add(std::move(job));
    }
    logInfo("Editor: large view of {}", file->name);
}

void Editor::closeMediaView() {
    if (mediaView_.empty()) return;
    mediaView_.clear();
    if (media_) media_->large.clear(), media_->largeData = {};
}

Editor::MediaViewLayout Editor::mediaViewLayout() const {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    MediaViewLayout l;
    l.w = std::round(std::min(W - 40 * S, 1100 * S)), l.h = std::round(std::min(H - 50 * S, 760 * S));
    l.x = std::round((W - l.w) * 0.5f), l.y = std::round((H - l.h) * 0.5f);
    l.head = std::round(30 * S), l.foot = std::round(40 * S);
    const float by = l.y + l.h - l.foot + 8 * S, bh = 24 * S, bw = std::min(150 * S, (l.w - 40 * S) / 4);
    float bx = l.x + l.w - 12 * S - bw;
    for (int i = 2; i >= 0; --i, bx -= bw + 8 * S) l.button[i][0] = bx, l.button[i][1] = by, l.button[i][2] = bw, l.button[i][3] = bh;
    return l;
}

// First in the frame: the view takes mouse and keys (Esc, a click beside it or on "Close" closes it)
void Editor::updateMediaView() {
    if (mediaView_.empty()) return;
    const MediaFile* file = findMedia(mediaView_);
    if (!file || page_ != Page::Editor) {
        closeMediaView();
        return;
    }
    Input& in = window_->input();
    const MediaViewLayout l = mediaViewLayout();
    const float mx = in.mouseX(), my = in.mouseY();
    auto over = [&](const float* r) { return mx >= r[0] && mx < r[0] + r[2] && my >= r[1] && my < r[1] + r[3]; };
    const std::string name = file->name.substr(0, file->name.rfind('.'));
    const bool clicked = in.wasMouseClicked();
    bool close = in.wasKeyPressed(VK_ESCAPE) || (clicked && (mx < l.x || mx >= l.x + l.w || my < l.y || my >= l.y + l.h));
    if (file->sound && ((clicked && over(l.button[0])) || in.wasKeyPressed(VK_SPACE))) toggleSound(name);
    if (clicked && over(l.button[1])) showFolder(projectDirFor(project_.name) / (file->sound ? "sounds" : "images"));
    close |= clicked && over(l.button[2]);
    in.swallowFrame();
    if (close) closeMediaView();
}

void Editor::drawMediaView() {
    if (mediaView_.empty()) return;
    const MediaFile* file = findMedia(mediaView_);
    if (!file) return;
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight(), line = std::max(1.0f, std::round(S));
    const MediaViewLayout l = mediaViewLayout();
    const Input& in = window_->input();
    overlay_->rect(0, 0, W, H, 0x00000080);
    overlay_->rect(l.x, l.y, l.w, l.h, th().panel);
    overlay_->rect(l.x, l.y, l.w, l.head, th().header);
    overlay_->outline(l.x, l.y, l.w, l.h, line, th().border);
    overlay_->text(l.x + 12 * S, l.y + (l.head - Overlay::lineHeight(S)) * 0.5f, fitText(file->name, l.w - 24 * S, S, FontStyle::Bold),
                  th().text, S, true, FontStyle::Bold);
    const float ax = l.x + 12 * S, ay = l.y + l.head + 10 * S, aw = l.w - 24 * S, ah = l.h - l.head - l.foot - 14 * S;
    const MediaData* data = mediaData(file->name);
    std::string facts = sizeText(file->bytes);
    bool playing = false;
    if (file->sound) {
        const std::string name = file->name.substr(0, file->name.rfind('.'));
        playing = soundPlaying(name);
        if (data && !data->failed) {
            facts = std::format("{}  ·  {}", lengthText(data->seconds), facts);
            overlay_->rect(ax, ay, aw, ah, th().ui.field);
            drawWave(data->peaks, ax + 10 * S, ay + ah * 0.15f, aw - 20 * S, ah * 0.7f, playedShare(file->name, data->seconds));
        }
    } else {
        Media& m = media();
        const MediaData& big = m.largeData;
        if (big.done && !big.failed) {
            constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
            if (!m.largeUploaded && thumbAtlas_.size() == (size_t)kAtlas * kAtlas) {
                forgetThumbnails(); // (the large picture takes their rows)
                for (int y = 0; y < big.h; ++y)
                    std::copy_n(big.pixels.data() + (size_t)y * (size_t)big.w, big.w,
                                thumbAtlas_.data() + (size_t)(kPreviewStripTop + y) * kAtlas);
                renderer_.uploadUiImageRows(thumbAtlas_, kPreviewStripTop, kLargeH + 2);
                m.largeUploaded = true;
            }
            float scale = std::min(aw / (float)big.w, ah / (float)big.h);
            if (scale > 1) scale = std::max(1.0f, std::floor(scale));
            const float dw = std::round((float)big.w * scale), dh = std::round((float)big.h * scale);
            const float dx = std::round(ax + (aw - dw) * 0.5f), dy = std::round(ay + (ah - dh) * 0.5f);
            if (big.clear) checkerboard(dx, dy, dw, dh);
            overlay_->outline(dx - line, dy - line, dw + 2 * line, dh + 2 * line, line, th().border);
            const float atlas = (float)kAtlas, top = (float)kPreviewStripTop / atlas, half = 0.5f / atlas;
            if (m.largeUploaded)
                overlay_->image(dx, dy, dw, dh, half, top + half, (float)big.w / atlas - half, top + (float)big.h / atlas - half);
            facts = std::format("{} x {} px{}  ·  {}", big.width, big.height,
                                big.frames > 1 ? "  ·  " + trn("{} frame", "{} frames", big.frames) : std::string(), facts);
        } else {
            overlay_->textCentered(ax + aw * 0.5f, ay + ah * 0.5f, big.done ? tr("unreadable") : tr("Loading ..."), th().textDim, S);
        }
    }
    const float footY = l.button[0][1];
    overlay_->text(l.x + 12 * S, footY + (l.button[0][3] - Overlay::lineHeight(S)) * 0.5f,
                  fitText(facts, l.button[file->sound ? 0 : 1][0] - l.x - 24 * S, S), th().textDim, S);
    const std::string labels[3] = {playing ? tr("Stop##sound") : tr("Play##sound"), tr("Show the folder"), tr("Close")};
    for (int i = file->sound ? 0 : 1; i < 3; ++i) {
        const float* r = l.button[i];
        const bool hot = in.mouseX() >= r[0] && in.mouseX() < r[0] + r[2] && in.mouseY() >= r[1] && in.mouseY() < r[1] + r[3];
        overlay_->rect(r[0], r[1], r[2], r[3], hot ? th().ui.buttonHot : th().ui.button);
        overlay_->textCentered(r[0] + r[2] * 0.5f, r[1] + (r[3] - Overlay::lineHeight(S)) * 0.5f, fitText(labels[i], r[2] - 8 * S, S, FontStyle::Bold),
                              th().text, S, true, FontStyle::Bold);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Who uses a file, renaming it, deleting it
// ---------------------------------------------------------------------------------------------------------------------
namespace {
// Replaces the string "before" (or 'before') in a script; onlySound: only in lines that play a sound. How many there
// are is returned; after == nullptr: only count
int inScript(std::string& source, const std::string& before, const std::string* after, bool onlySound) {
    int found = 0;
    for (const char quote : {'"', '\''}) {
        const std::string from = quote + before + quote;
        for (size_t at = 0; (at = source.find(from, at)) != std::string::npos;) {
            if (onlySound) {
                const size_t start = source.rfind('\n', at) + 1, end = std::min(source.find('\n', at), source.size());
                const std::string row = asciiLower(std::string_view(source).substr(start, end - start));
                if (row.find("sound") == std::string::npos && row.find("music") == std::string::npos) {
                    at += from.size();
                    continue;
                }
            }
            ++found;
            if (after) source.replace(at + 1, before.size(), *after);
            at += (after ? after->size() : before.size()) + 2;
        }
    }
    return found;
}

// Names of images in a map (objects, the level behind, the ground of pixels)
int inScene(Scene& scene, const std::string& before, const std::string* after) {
    int found = 0;
    auto take = [&](std::string& value) {
        if (value != before) return;
        ++found;
        if (after) value = *after;
    };
    for (SceneEntity& e : scene.entities) take(e.picture);
    for (std::string& backdrop : scene.backdrops) take(backdrop);
    for (auto& material : scene.ground.materials) take(material.fill), take(material.top);
    return found;
}
} // namespace

// Every place of the project that names this file - and, with `after`, names it anew there. An image is named with its
// ending, a sound by nodes, templates and scripts without it. The one walk for both, so they cannot disagree
std::vector<Editor::MediaUse> Editor::mediaUses(const MediaFile& file, const std::string* after,
                                                std::vector<std::string>* failed) {
    const bool sound = file.sound;
    const std::string before = sound ? file.name.substr(0, file.name.rfind('.')) : file.name;
    const std::string renamed = after ? (sound ? after->substr(0, after->rfind('.')) : *after) : std::string();
    const std::string* to = after ? &renamed : nullptr;
    std::vector<MediaUse> uses;
    for (AssetTemplate& t : project_.templates) {
        if (t.ofPackage()) continue;
        for (TemplateProperty& p : t.properties) {
            if (p.text != before) continue;
            if (sound) { // (only a field that is a sound)
                const BaseTypeDef* type = t.def();
                if (!type || std::ranges::none_of(type->properties, [&](const PropertyDef& d) {
                        return d.key == p.name && d.kind == PropertyKind::Sound;
                    }))
                    continue;
            }
            if (to) p.text = *to;
            uses.push_back({.text = trf("Template {}", t.name), .kind = Workspace::Templates, .name = t.name});
        }
    }
    for (Rune& rune : project_.runes) {
        int found = 0;
        if (rune.isScript()) {
            found += inScript(rune.script, before, to, sound);
        } else {
            for (LogicNode& node : rune.graph.nodes) {
                const std::vector<PinDef> pins = rune.graph.inputs(node);
                for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
                    const std::string_view key = pins[i].key;
                    if (pins[i].type != PinType::Text || node.values[i].text != before ||
                        (sound && key != "sound" && key != "music"))
                        continue;
                    ++found;
                    if (to) node.values[i].text = *to;
                }
            }
            for (LogicVariable& v : rune.graph.variables)
                if (!sound && v.type == PinType::Text && v.text == before) {
                    ++found;
                    if (to) v.text = *to;
                }
        }
        if (!sound && rune.character.picture == before) {
            ++found;
            if (to) rune.character.picture = *to;
        }
        if (found) uses.push_back({.text = trf("Rune {}", rune.path), .kind = Workspace::Logic, .name = rune.path});
    }
    if (sound) return uses;
    // Prefabs: the text of a small scene each
    for (ProjectAsset& asset : project_.assets) {
        if (asset.key != kPrefabKey || asset.path.starts_with(kPackageMark)) continue;
        std::string error;
        std::optional<Scene> prefab = Scene::parse(asset.data, {}, error);
        if (!prefab || !inScene(*prefab, before, to)) continue;
        if (to) asset.data = prefab->text();
        uses.push_back({.text = trf("Prefab {}", asset.path), .kind = Workspace::Project, .name = {}});
    }
    // Only maps of the project's own folder are counted and written: listScenes names the shared ones too, which other
    // projects use. The open map counts as it is in the editor - also one that was never saved
    auto ownScene = [&](const std::string& name) {
        std::error_code missing;
        return !project_.name.empty() && std::filesystem::exists(sceneDirFor(name, project_.name) / "scene.txt", missing);
    };
    if (scene_ && (ownScene(scene_->name) || sceneFolderOnDisk(scene_->name).empty()) && inScene(*scene_, before, to)) {
        uses.push_back({.text = trf("Scene {}", scene_->name), .kind = Workspace::Scene, .name = scene_->name});
        if (to) changed_ = true, flatSpritesFresh_ = false;
    }
    for (const std::string& name : listScenes(project_.name, project_.map)) {
        if ((scene_ && scene_->name == name) || !ownScene(name)) continue;
        const std::filesystem::path dir = sceneDirFor(name, project_.name);
        std::string error;
        std::optional<Scene> other = Scene::load(dir, error);
        if (!other || !inScene(*other, before, to)) continue;
        uses.push_back({.text = trf("Scene {}", name), .kind = Workspace::Scene, .name = name});
        if (to && !other->save(dir, error)) {
            logInfo("Editor: cannot save the scene {}: {}", name, error);
            if (failed) failed->push_back(trf("Scene {}", name));
        }
    }
    // Pixel pictures that take their pixels from it
    std::error_code ec;
    for (const MediaFile& other : mediaList_) {
        if (other.sound || other.embedded || !other.name.ends_with(".pix")) continue;
        const std::filesystem::path path = projectDirFor(project_.name) / "images" / utf8Path(other.name);
        std::ifstream in(path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        size_t at = text.starts_with("image " + before) ? 0 : text.find("\nimage " + before);
        if (at == std::string::npos) continue;
        at = text.find(before, at);
        const size_t end = at + before.size();
        if (end < text.size() && text[end] != '\n' && text[end] != '\r' && text[end] != ' ') continue; // (a longer name)
        uses.push_back({.text = trf("Picture {}", other.name), .kind = Workspace::Project, .name = {}});
        if (!to) continue;
        text.replace(at, before.size(), *to);
        // Beside it first, then over it: the picture is never left half written
        std::filesystem::path fresh = path;
        fresh += ".tmp";
        std::ofstream out(fresh, std::ios::binary);
        out << text;
        out.close();
        if (out) std::filesystem::rename(fresh, path, ec);
        if (!out || ec) {
            logInfo("Editor: cannot write {}", other.name);
            if (failed) failed->push_back(trf("Picture {}", other.name));
            std::filesystem::remove(fresh, ec);
        }
        ec.clear();
    }
    return uses;
}

// The uses of the chosen file for the inspector and the tooltip: looked up again only after a change
const std::vector<Editor::MediaUse>& Editor::usesOf(const MediaFile& file) {
    // (the open map changes without projectRevision_: its places are counted anew, which costs next to nothing)
    const int open = scene_ && !file.sound ? inScene(*scene_, file.name, nullptr) : 0;
    const std::string key = std::format("{}/{}/{}/{}/{}", project_.name, file.name, projectRevision_, mediaStamp_, open);
    if (key != usesKey_) {
        usesKey_ = key;
        flushScript();
        uses_ = mediaUses(file, nullptr);
    }
    return uses_;
}

void Editor::openUse(const MediaUse& use) {
    if (use.kind == Workspace::Logic) openRune(use.name);
    else if (use.kind == Workspace::Templates) openTab(Workspace::Templates, use.name);
    else if (use.kind == Workspace::Scene) openSceneEntry(use.name);
}

void Editor::usesMenu(const std::string& path) {
    const MediaFile* file = findMedia(path);
    if (!file) return;
    flushScript();
    std::vector<PopupItem> items;
    items.push_back({.label = trf("Used by ({})", file->name)});
    for (const MediaUse& use : mediaUses(*file, nullptr))
        items.push_back({.label = use.text, .run = [this, use] { openUse(use); }});
    if (items.size() == 1) items.push_back({.label = tr("Nothing names it"), .enabled = false});
    logInfo("Editor: \"{}\" is used by {} places", file->name, items.size() - 1 - (items.size() == 2 && !items[1].run ? 1 : 0));
    for (size_t i = 1; i < items.size(); ++i) logInfo("  {}", items[i].label);
    openPopup(std::move(items));
}

// After a file was renamed, deleted or brought in: everything that looked at the files looks again
void Editor::mediaChanged(bool images) {
    refreshMedia();
    usesKey_.clear();
    if (!images) return;
    screenKey_.clear();
    screenImagesKey_.clear();
    typeImagesKey_.clear();
    typeImagesAt_ = 0;
    projectImagesAt_ = -1;
    flatSpritesCheckAt_ = 0;
    reloadMaterials(true); // (a material may name it)
}

bool Editor::renameMedia(const std::string& path, std::string name) {
    const MediaFile* found = findMedia(path);
    if (!found) return false;
    const MediaFile file = *found;
    const std::string ending = file.name.substr(file.name.rfind('.'));
    if (name == file.name) return true;
    if (!asciiLower(name).ends_with(asciiLower(ending))) { // (typed without it, or with another: it stays what it is)
        if (file.sound ? isSoundFileName(name) || isImageFileName(name) : isImageFileName(name) || isSoundFileName(name)) {
            say(trf("The ending {} stays: it says what the file is", ending), 5);
            return false;
        }
        name += ending;
    }
    if (file.embedded) {
        say(tr("A built-in example brings this file: it keeps its name"), 5);
        return false;
    }
    const bool valid = file.sound ? isSoundFileName(name) : isImageFileName(name);
    if (!valid || !isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    refreshMedia(); // (the list may be a second old)
    flushScript();
    const std::filesystem::path dir = projectDirFor(project_.name) / (file.sound ? "sounds" : "images");
    std::error_code ec;
    // Never onto another file (equivalent: only the case of the letters changes)
    auto taken = [&](const std::string& from, const std::string& to) {
        std::error_code missing;
        return std::filesystem::exists(dir / utf8Path(to), missing) &&
               !std::filesystem::equivalent(dir / utf8Path(from), dir / utf8Path(to), missing);
    };
    if (taken(file.name, name)) {
        say(trf("\"{}\" exists already", name));
        return false;
    }
    // Its companions: the other languages of a sound, the normal map of a picture (not one another picture has too)
    const std::string stem = file.name.substr(0, file.name.rfind('.')), renamed = name.substr(0, name.rfind('.'));
    std::vector<std::pair<MediaFile, std::string>> companions;
    for (const MediaFile& other : mediaList_) {
        if (other.embedded || other.sound != file.sound || other.name == file.name) continue;
        std::string follows;
        if (file.sound) {
            const std::string base = other.name.substr(0, other.name.rfind('.'));
            if (base.size() == stem.size() + 3 && base.starts_with(stem + ".")) follows = renamed + other.name.substr(stem.size());
        } else if (other.name == normalMapOf(file.name) && std::ranges::none_of(mediaList_, [&](const MediaFile& third) {
                       return !third.sound && third.name != file.name && normalMapOf(third.name) == other.name;
                   })) {
            follows = normalMapOf(name);
        }
        if (!follows.empty() && !taken(other.name, follows)) companions.push_back({other, follows});
    }
    size_t places = mediaUses(file, nullptr).size();
    if (!file.sound)
        for (const auto& [other, follows] : companions) places += mediaUses(other, nullptr).size();
    // What names it changes with it and the project is saved: said before it happens
    if (places > 0 && !confirmed("rename-media " + path + " " + name,
                                 trf("{} is named in places: {}. Renaming changes them and saves the project; this cannot be undone - rename again", file.name,
                                     places))) {
        confirmUntil_ = time_ + 20; // (the name has to be typed once more)
        return false;
    }
    stopSound();
    std::unique_lock held(media().files); // (the worker reads no file while names change)
    std::filesystem::rename(dir / utf8Path(file.name), dir / utf8Path(name), ec);
    if (ec) {
        say(trf("Cannot rename the file: {}", ec.message()), 6);
        return false;
    }
    std::vector<std::string> failed;
    std::vector<MediaUse> uses = mediaUses(file, &name, &failed);
    for (const auto& [other, follows] : companions) {
        std::filesystem::rename(dir / utf8Path(other.name), dir / utf8Path(follows), ec);
        if (ec) {
            failed.push_back(other.name);
            continue;
        }
        if (file.sound) continue; // (nothing names a language of a sound)
        const std::vector<MediaUse> more = mediaUses(other, &follows, &failed);
        uses.insert(uses.end(), more.begin(), more.end());
    }
    held.unlock();
    if (cardChosen_ == path) cardChosen_ = std::string(file.sound ? kSoundsFolder : kImagesFolder) + "/" + name;
    assetPathChanged(path, std::string(file.sound ? kSoundsFolder : kImagesFolder) + "/" + name);
    mediaChanged(!file.sound);
    ++documents_; // (a step to undo would bring the old name back while the file has the new one)
    if (!uses.empty()) {
        // The file has its new name on disk at once, so what names it is saved at once too
        projectChanged();
        saveProject();
        if (projectDirty_) failed.push_back(tr("the project"));
        if (scene_ && std::ranges::any_of(uses, [&](const MediaUse& u) { return u.kind == Workspace::Scene && u.name == scene_->name; })) {
            // (a map that was never saved stays so: it is saved with its new name when the user does)
            if (!sceneFolderOnDisk(scene_->name).empty()) saveScene();
            if (changed_) failed.push_back(trf("Scene {}", scene_->name));
        }
    }
    logInfo("Editor: {} renamed to {} ({} places follow)", file.name, name, uses.size());
    std::string left;
    for (const std::string& what : failed) left += (left.empty() ? "" : ", ") + what;
    if (!left.empty()) say(trf("{} is now called {}, but this is still to be saved: {}", file.name, name, left), 10);
    else if (uses.empty()) say(trf("{} is now called {}", file.name, name), 7);
    else say(trf("{} is now called {}. What named it follows and the project is saved (places: {}). This cannot be undone", file.name, name,
                 uses.size()),
             7);
    return true;
}

bool Editor::deleteMedia(const std::string& path, bool asked) {
    const MediaFile* found = findMedia(path);
    if (!found) return false;
    const MediaFile file = *found;
    if (file.embedded) {
        say(tr("A built-in example brings this file: it cannot be deleted"), 5);
        return false;
    }
    flushScript();
    const size_t uses = mediaUses(file, nullptr).size();
    if (!asked && !confirmed("delete-media " + path,
                             uses ? trf("Delete the file {}? It is still named (places: {}, see \"Used by\"). This cannot be undone - delete again", file.name, uses)
                                  : trf("Delete the file {}? This cannot be undone - delete again", file.name)))
        return false;
    stopSound();
    closeMediaView();
    std::error_code ec;
    bool removed;
    {
        std::lock_guard held(media().files);
        removed = std::filesystem::remove(projectDirFor(project_.name) / (file.sound ? "sounds" : "images") / utf8Path(file.name), ec);
    }
    if (!removed) {
        say(trf("Cannot delete: {}", ec.message()), 6);
        return false;
    }
    if (cardChosen_ == path) cardChosen_.clear();
    mediaChanged(!file.sound);
    ++projectRevision_; // (runes and views that show it look again)
    logInfo("Editor: {} deleted ({} places name it)", file.name, uses);
    say(trf("{} deleted", file.name), 5);
    return true;
}

// A WAV file into the folder "sounds" of the project; false if it is none (then nothing is said)
bool Editor::importSoundFile(const std::filesystem::path& source) {
    const std::string name = utf8Name(source.filename());
    if (!isSoundFileName(name)) return false;
    std::vector<float> samples;
    if (!loadWavMono(source, AudioDevice::kSampleRate, samples)) {
        say(trf("\"{}\" is no WAV file the engine reads (PCM 16, 24 or 32 bit, or float)", name), 6);
        return true;
    }
    const std::filesystem::path dir = projectDirFor(project_.name) / "sounds";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    bool copy = true;
    const std::filesystem::path target = importTarget(dir, source, copy);
    if (copy) {
        ec.clear();
        std::filesystem::copy_file(source, target, ec);
        if (ec) {
            say(trf("Cannot copy {} into the project: {}", name, ec.message()), 6);
            return true;
        }
    }
    const std::string kept = utf8Name(target.filename());
    if (std::filesystem::file_size(target, ec) > kMaxSoundFileBytes)
        say(trf("{} is larger than {} MB: a server does not send it to the players", kept, kMaxSoundFileBytes >> 20), 8);
    else if (kept != name) say(trf("{} exists already in the project: the new one is called {}", name, kept), 8);
    else say(trf("{} is now a sound of the project: the node \"Play sound\" and templates name it", name), 8);
    mediaChanged(false);
    showMediaFile(std::string(kSoundsFolder) + "/" + kept);
    return true;
}

std::filesystem::path Editor::importTarget(const std::filesystem::path& dir, const std::filesystem::path& source, bool& copy) {
    auto content = [](const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    std::filesystem::path target = dir / source.filename();
    std::error_code ec;
    for (int number = 2; std::filesystem::exists(target, ec); ++number) {
        if (std::filesystem::equivalent(source, target, ec) || content(source) == content(target)) {
            copy = false;
            return target;
        }
        std::filesystem::path name = source.stem();
        name += "_" + std::to_string(number);
        name += source.extension();
        target = dir / name;
    }
    copy = true;
    return target;
}

void Editor::showMediaFile(const std::string& path) {
    if (!findMedia(path)) return;
    assetTab_ = AssetTab::Project;
    assetFolder_ = path.substr(0, path.find('/'));
    assetSearch_.clear();
    assetFilter_ = AssetFilter::All;
    assetScroll_ = 0;
    select(0);
    cardChosen_ = path;
}

void Editor::mediaTip(const std::string& path, std::vector<TipLine>& lines) {
    const MediaFile* file = findMedia(path);
    if (!file) return;
    auto add = [&](std::string text, uint32_t color = 0) { lines.push_back({std::move(text), color}); };
    add(file->sound ? tr("Sound of the project") : tr("Image of the project"));
    if (const MediaData* data = mediaData(file->name); data && !data->failed) {
        if (file->sound) add(lengthText(data->seconds));
        else add(std::format("{} x {} px", data->width, data->height));
    }
    const size_t limit = file->sound ? kMaxSoundFileBytes : kMaxImageFileBytes;
    add(sizeText(file->bytes));
    if (file->bytes > limit) add(trf("Larger than {} MB: a server does not send it", limit >> 20), th().error);
    add(tr("Double click: look at it large"), th().textDim);
}

// The entries of the right click menu of a file
void Editor::mediaMenu(const std::string& path, std::vector<PopupItem>& items) {
    const MediaFile* file = findMedia(path);
    if (!file) return;
    const bool sound = file->sound, embedded = file->embedded;
    const std::string name = file->name;
    items.push_back({.label = tr("Show the folder"), .run = [this, sound] { showFolder(projectDirFor(project_.name) / (sound ? "sounds" : "images")); },
                     .enabled = !embedded});
    items.push_back({.label = tr("Used by"), .run = [this, path] { usesMenu(path); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Rename"), .key = "F2", .run = [this, path, name] { beginRename("card " + path, name); }, .enabled = !embedded});
    items.push_back({.label = tr("Delete"), .key = "Del", .run = [this, path] { deleteMedia(path); }, .enabled = !embedded});
}

void Editor::drawMediaInspector(const std::string& path, float x, float& y, float w) {
    const MediaFile* found = findMedia(path);
    if (!found) return;
    const MediaFile file = *found;
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    overlay_->text(x, y, file.sound ? tr("Sound") : tr("Image"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (std::string name; !file.embedded && nameField(tr("Name"), file.name, name, x, y, w, rowH, 70 * S)) {
        renameMedia(path, name);
        return;
    }
    if (file.embedded) overlay_->text(x, y + 4 * S, fitText(file.name, w, S), th().text, S);
    y += rowH + gap;
    const MediaData* data = mediaData(file.name);
    std::string facts = sizeText(file.bytes);
    if (data && !data->failed)
        facts = (file.sound ? lengthText(data->seconds) : std::format("{} x {} px", data->width, data->height)) + "  ·  " + facts;
    overlay_->text(x, y, fitText(facts, w, S), th().textDim, S);
    y += 20 * S;
    if (const size_t limit = file.sound ? kMaxSoundFileBytes : kMaxImageFileBytes; file.bytes > limit)
        y += wrappedText(*overlay_, x, y, w, trf("Larger than {} MB: a server does not send it", limit >> 20), th().error, S * 0.9f) + gap;
    if (file.sound) {
        overlay_->rect(x, y, w, 50 * S, th().ui.field);
        if (data && !data->failed)
            drawWave(data->peaks, x + 4 * S, y + 6 * S, w - 8 * S, 38 * S, playedShare(file.name, data->seconds));
        y += 50 * S + gap;
        const std::string name = file.name.substr(0, file.name.rfind('.'));
        if (ui_->button(soundPlaying(name) ? tr("Stop##sound") : tr("Play##sound"), x, y, w, rowH, true)) toggleSound(name);
        y += rowH + gap;
    } else {
        if (drawImageThumb(file.name, x, y, w, 130 * S)) y += 130 * S + gap;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openMediaView(path);
        y += rowH + gap;
    }
    y += gap;
    overlay_->text(x, y, tr("Used by"), th().text, S, true, FontStyle::Bold);
    y += 20 * S;
    const std::vector<MediaUse>& uses = usesOf(file);
    if (uses.empty())
        y += wrappedText(*overlay_, x, y, w, tr("Nothing names it (a name a script puts together is not seen)."), th().textDim, S * 0.9f) + gap;
    for (size_t i = 0; i < uses.size() && i < 8; ++i) {
        const MediaUse use = uses[i];
        if (ui_->button(fitText(use.text, w - 16 * S, S), x, y, w, rowH)) {
            openUse(use);
            return;
        }
        y += rowH + 2 * S;
    }
    if (uses.size() > 8) overlay_->text(x, y, trf("and {} more", uses.size() - 8), th().textDim, S), y += 20 * S;
    y += 2 * gap;
    if (!file.embedded && ui_->button(tr("Delete"), x, y, w, rowH)) deleteMedia(path);
    y += rowH + gap;
}
