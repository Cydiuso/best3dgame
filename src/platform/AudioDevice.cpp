// Windows: Tonausgabe über WASAPI (Teil von Windows, keine zusätzliche Bibliothek; braucht ole32).
#include "platform/AudioDevice.h"

#include <future>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include "core/Log.h"

namespace {

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, hier selbst definiert statt über ksmedia.h (spart dessen GUID-Makros)
constexpr GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

constexpr REFERENCE_TIME kBufferDuration = 300000; // 30 ms in 100-ns-Einheiten (Puffer des Systems)

template <typename T>
void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

} // namespace

bool AudioDevice::open(Render render) {
    close();
    render_ = std::move(render);
    std::promise<bool> started;
    std::future<bool> result = started.get_future();
    running_ = true;
    thread_ = std::thread([this, &started] { run(&started); });
    open_ = result.get(); // wartet, bis der Thread weiß, ob das Gerät läuft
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

void AudioDevice::run(void* startedPromise) {
    auto* started = static_cast<std::promise<bool>*>(startedPromise);
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice*           device = nullptr;
    IAudioClient*        client = nullptr;
    IAudioRenderClient*  renderClient = nullptr;
    HANDLE               event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT32               bufferFrames = 0;

    // Unser Format: Float-Stereo mit 48 kHz. AUTOCONVERTPCM lässt Windows auf das Format des Geräts umrechnen
    // (andere Abtastrate, mehr Kanäle), damit hier nur ein Fall zu behandeln ist.
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = kChannels;
    format.Format.nSamplesPerSec = kSampleRate;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = kChannels * sizeof(float);
    format.Format.nAvgBytesPerSec = kSampleRate * format.Format.nBlockAlign;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = kSubtypeFloat;

    HRESULT hr = S_OK;
    const char* step = "";
    auto ok = [&](HRESULT result, const char* what) {
        hr = result;
        step = what;
        return SUCCEEDED(result);
    };
    const bool ready =
        event && ok(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)),
                    "MMDeviceEnumerator") &&
        ok(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device), "Standardgeraet") &&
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
    if (!ready) logInfo("Ton: WASAPI {} fehlgeschlagen (0x{:08X}) - ohne Ton", step, (unsigned)hr);
    else logInfo("Ton: WASAPI");
    started->set_value(ready); // ab hier ist started ungültig (open() kehrt zurück)

    // Das System meldet über das Ereignis, dass Platz im Puffer ist; dann so viel nachfüllen, wie frei ist
    while (ready && running_) {
        if (WaitForSingleObject(event, 200) != WAIT_OBJECT_0) continue;
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) break; // z. B. Kopfhörer abgezogen: ab hier stumm
        const UINT32 frames = bufferFrames - padding;
        if (frames == 0) continue;
        BYTE* data = nullptr;
        if (FAILED(renderClient->GetBuffer(frames, &data))) break;
        render_(reinterpret_cast<float*>(data), (int)frames);
        renderClient->ReleaseBuffer(frames, 0);
    }

    if (ready) client->Stop();
    release(renderClient);
    release(client);
    release(device);
    release(enumerator);
    if (event) CloseHandle(event);
    if (SUCCEEDED(comInit)) CoUninitialize();
}
