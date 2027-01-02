// Windows: sound output via WASAPI (part of Windows, no extra library; needs ole32). A WASAPI stream stays with the
// device it was opened on, so the audio thread follows the system itself: when another device becomes the default one
// (HDMI or headphones plugged in), the player chooses one or the device disappears, it opens the stream anew.
#include "platform/AudioDevice.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <string>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propidl.h>

#include "core/Log.h"

namespace {

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, defined here instead of via ksmedia.h (saves its GUID macros)
constexpr GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

// PKEY_Device_FriendlyName, e.g. "Speakers (Realtek Audio)" - here for the same reason
constexpr PROPERTYKEY kDeviceName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

constexpr REFERENCE_TIME kBufferDuration = 300000; // 30 ms in 100-ns units (system buffer)

template <typename T>
void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

std::string utf8(const wchar_t* text) {
    const int bytes = text ? WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr) : 0;
    if (bytes <= 1) return {};
    std::string out((size_t)bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), bytes, nullptr, nullptr);
    out.pop_back(); // (the closing zero)
    return out;
}

std::wstring utf16(const std::string& text) {
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out((size_t)std::max(count, 0), L'\0');
    if (count > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), count);
    return out;
}

// Windows tells here, from a thread of its own, that outputs came, went or changed places. Only leaves a note and wakes
// the audio thread: in this callback nothing may block. Lives on the stack of the audio thread, hence no counting.
class DeviceWatch final : public IMMNotificationClient {
public:
    explicit DeviceWatch(HANDLE wake) : wake_(wake) {}
    bool takeChanged() { return changed_.exchange(false); }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        return flow == eRender && role == eConsole ? note() : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return note(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return note(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return note(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        const bool known = id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient);
        *out = known ? this : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }

private:
    HRESULT note() {
        changed_ = true;
        SetEvent(wake_);
        return S_OK;
    }

    HANDLE            wake_;
    std::atomic<bool> changed_{false};
};

std::string idOf(IMMDevice* device) {
    LPWSTR text = nullptr;
    if (!device || FAILED(device->GetId(&text))) return {};
    std::string id = utf8(text);
    CoTaskMemFree(text);
    return id;
}

std::string nameOf(IMMDevice* device) {
    IPropertyStore* properties = nullptr;
    if (!device || FAILED(device->OpenPropertyStore(STGM_READ, &properties))) return {};
    PROPVARIANT value;
    PropVariantInit(&value);
    std::string name;
    if (SUCCEEDED(properties->GetValue(kDeviceName, &value)) && value.vt == VT_LPWSTR) name = utf8(value.pwszVal);
    PropVariantClear(&value);
    release(properties);
    return name;
}

std::vector<AudioDevice::Output> activeOutputs(IMMDeviceEnumerator* enumerator) {
    std::vector<AudioDevice::Output> all;
    IMMDeviceCollection*             devices = nullptr;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) return all;
    UINT count = 0;
    devices->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* device = nullptr;
        if (FAILED(devices->Item(i, &device))) continue;
        all.push_back({.id = idOf(device), .name = nameOf(device)});
        release(device);
    }
    release(devices);
    return all;
}

// The device to play on: the wanted one if it is there, otherwise the default one
HRESULT findDevice(IMMDeviceEnumerator* enumerator, const std::string& wanted, IMMDevice** device) {
    if (!wanted.empty() && SUCCEEDED(enumerator->GetDevice(utf16(wanted).c_str(), device))) {
        DWORD state = 0;
        if (SUCCEEDED((*device)->GetState(&state)) && state == DEVICE_STATE_ACTIVE) return S_OK;
        release(*device);
    }
    return enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device);
}

// The running stream on one device
struct Stream {
    IAudioClient*       client = nullptr;
    IAudioRenderClient* renderClient = nullptr;
    UINT32              bufferFrames = 0;
    AudioDevice::Output on;

    // Opens the wanted device (empty = the default one) and starts it; event is signaled whenever there is room in the buffer. On an error step
    // and the result say what failed, and nothing stays open.
    HRESULT open(IMMDeviceEnumerator* enumerator, const std::string& wanted, HANDLE event, const char*& step) {
        // Our format: float stereo at 48 kHz. AUTOCONVERTPCM lets Windows convert to the device's format (other sample
        // rate, more channels), so only one case has to be handled here.
        WAVEFORMATEXTENSIBLE format{};
        format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.Format.nChannels = AudioDevice::kChannels;
        format.Format.nSamplesPerSec = AudioDevice::kSampleRate;
        format.Format.wBitsPerSample = 32;
        format.Format.nBlockAlign = AudioDevice::kChannels * sizeof(float);
        format.Format.nAvgBytesPerSec = AudioDevice::kSampleRate * format.Format.nBlockAlign;
        format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        format.Samples.wValidBitsPerSample = 32;
        format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        format.SubFormat = kSubtypeFloat;

        IMMDevice* device = nullptr;
        HRESULT    hr = S_OK;
        auto ok = [&](HRESULT result, const char* what) {
            hr = result;
            step = what;
            return SUCCEEDED(result);
        };
        const bool ready =
            ok(findDevice(enumerator, wanted, &device), "output device") &&
            ok(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)),
               "IAudioClient") &&
            ok(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                  AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                  kBufferDuration, 0, &format.Format, nullptr),
               "Initialize") &&
            ok(client->SetEventHandle(event), "SetEventHandle") &&
            ok(client->GetBufferSize(&bufferFrames), "GetBufferSize") &&
            ok(client->GetService(IID_PPV_ARGS(&renderClient)), "IAudioRenderClient") && ok(client->Start(), "Start");
        if (ready) on = {.id = idOf(device), .name = nameOf(device)};
        else close();
        release(device);
        return hr;
    }

    void close() {
        if (client) client->Stop();
        release(renderClient);
        release(client);
        on = {};
    }

    // Refills what is free in the buffer; false = the device is gone
    bool fill(const AudioDevice::Render& render) {
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) return false;
        const UINT32 frames = bufferFrames - std::min(padding, bufferFrames);
        if (frames == 0) return true;
        BYTE* data = nullptr;
        if (FAILED(renderClient->GetBuffer(frames, &data))) return false;
        render(reinterpret_cast<float*>(data), (int)frames);
        return SUCCEEDED(renderClient->ReleaseBuffer(frames, 0));
    }
};

// Should the sound come from another device than the one of id now? (Windows also reports what changes nothing here.)
bool belongsElsewhere(IMMDeviceEnumerator* enumerator, const std::string& wanted, const std::string& id) {
    IMMDevice* device = nullptr;
    if (FAILED(findDevice(enumerator, wanted, &device))) return false;
    const bool other = idOf(device) != id;
    release(device);
    return other;
}

} // namespace

bool AudioDevice::open(Render render) {
    close();
    render_ = std::move(render);
    std::promise<bool> started;
    std::future<bool> result = started.get_future();
    running_ = true;
    thread_ = std::thread([this, &started] { run(&started); });
    open_ = result.get(); // waits until the thread knows whether the device is running
    if (!open_) {
        running_ = false;
        thread_.join();
    }
    return open_;
}

void AudioDevice::close() {
    if (!thread_.joinable()) return;
    running_ = false;
    thread_.join();
    open_ = false;
}

void AudioDevice::choose(std::string id) {
    std::lock_guard lock(mutex_);
    if (id == wanted_) return;
    wanted_ = std::move(id);
    chosen_ = true;
}

std::vector<AudioDevice::Output> AudioDevice::outputs() const {
    std::lock_guard lock(mutex_);
    return outputs_;
}

std::string AudioDevice::playingOn() const {
    std::lock_guard lock(mutex_);
    return playingOn_;
}

void AudioDevice::update() {} // (the audio thread is told by Windows)

void AudioDevice::run(void* startedPromise) {
    using Clock = std::chrono::steady_clock;
    auto* started = static_cast<std::promise<bool>*>(startedPromise);
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    IMMDeviceEnumerator* enumerator = nullptr;
    HANDLE               event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Stream               stream;
    const char*          step = "MMDeviceEnumerator";
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    auto wanted = [this] {
        std::lock_guard lock(mutex_);
        return wanted_;
    };
    auto openStream = [&] { // the wanted device; if it cannot be opened (broken, kept by another program) the default one
        const std::string id = wanted();
        hr = stream.open(enumerator, id, event, step);
        if (FAILED(hr) && !id.empty()) hr = stream.open(enumerator, {}, event, step);
        return hr;
    };
    auto tell = [&] { // what the options page shows
        std::vector<Output> all = activeOutputs(enumerator);
        std::lock_guard     lock(mutex_);
        outputs_ = std::move(all);
        playingOn_ = stream.on.name;
    };
    // Registered before the device is looked up: no change in between is missed
    DeviceWatch watch(event);
    const bool  watching = SUCCEEDED(hr) && SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(&watch));
    if (SUCCEEDED(hr)) openStream();
    const bool ready = event && SUCCEEDED(hr);
    if (!ready) logInfo("Sound: WASAPI {} failed (0x{:08X}) - no sound", step, (unsigned)hr);
    else logInfo("Sound: WASAPI, {}", stream.on.name);

    started->set_value(ready); // from here on started is invalid (open() returns)
    if (ready) tell();

    // Without a device the sounds run on unheard, in blocks of 20 ms: they end in time and music keeps its place
    constexpr int      kSilentFrames = kSampleRate / 50;
    std::vector<float> unheard;
    Clock::time_point  silentUntil{}, nextTry{};
    int moveTries = 0; // left for moving to another device while this one plays
    while (ready && running_) {
        if (stream.client) {
            // The system signals through the event that there is room in the buffer
            WaitForSingleObject(event, 200);
            const bool news = watch.takeChanged(), chosen = chosen_.exchange(false);
            if (news || chosen) {
                moveTries = 5; // (a device just plugged in may need a moment until it can be opened)
                nextTry = Clock::now();
            }
            if (news) tell();
            if (moveTries > 0 && Clock::now() >= nextTry) {
                --moveTries;
                nextTry = Clock::now() + std::chrono::milliseconds(500);
                // The old stream goes only when the new one runs: a device another program keeps to itself changes nothing
                if (Stream next; !belongsElsewhere(enumerator, wanted(), stream.on.id)) moveTries = 0;
                else if (SUCCEEDED(next.open(enumerator, wanted(), event, step))) {
                    stream.close();
                    stream = next;
                    moveTries = 0;
                    tell();
                    logInfo("Sound: goes on, {}", stream.on.name);
                }
            }
            // Filled after a timeout too: a device that is gone does not signal any more, only the call tells
            if (stream.fill(render_)) continue;
            stream.close();
            silentUntil = nextTry = Clock::now();
        }
        if (Clock::now() >= nextTry) {
            const bool found = SUCCEEDED(openStream());
            tell();
            if (found) {
                logInfo("Sound: goes on, {}", stream.on.name);
                chosen_ = true; // (perhaps only the default one could be opened: look once more)
                continue;
            }
            nextTry = Clock::now() + std::chrono::milliseconds(300);
        }
        unheard.resize((size_t)kSilentFrames * kChannels);
        render_(unheard.data(), kSilentFrames);
        if (Clock::now() - silentUntil > std::chrono::milliseconds(200)) silentUntil = Clock::now(); // (the PC slept)
        silentUntil += std::chrono::milliseconds(20);
        std::this_thread::sleep_until(silentUntil);
    }

    if (watching) enumerator->UnregisterEndpointNotificationCallback(&watch);
    stream.close();
    release(enumerator);
    if (event) CloseHandle(event);
    if (SUCCEEDED(comInit)) CoUninitialize();
}
