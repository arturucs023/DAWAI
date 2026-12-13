#include "Wasapi.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <propvarutil.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "uuid.lib")

namespace daw::audio {
namespace {

struct ComInit {
    bool initialized = false;
    HRESULT hr = S_OK;
    ComInit() {
        hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        initialized = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    ~ComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

template <typename T>
void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

std::string hrMessage(HRESULT hr) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "HRESULT 0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

struct DeviceInfo { std::string id; std::string name; };

std::vector<DeviceInfo> listDevices() {
    std::vector<DeviceInfo> out;
    ComInit com;
    IMMDeviceEnumerator* en = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en));
    if (FAILED(hr) || !en) return out;
    IMMDeviceCollection* coll = nullptr;
    hr = en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &coll);
    if (SUCCEEDED(hr) && coll) {
        UINT count = 0;
        coll->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(coll->Item(i, &dev)) || !dev) continue;
            LPWSTR id = nullptr;
            dev->GetId(&id);
            std::string name = "Salida " + std::to_string(i + 1);
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
                PROPVARIANT pv; PropVariantInit(&pv);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                    int len = WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, nullptr, 0, nullptr, nullptr);
                    if (len > 1) {
                        std::string s(static_cast<size_t>(len - 1), '\0');
                        WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, s.data(), len, nullptr, nullptr);
                        name = s;
                    }
                }
                PropVariantClear(&pv);
                safeRelease(store);
            }
            std::string idStr;
            if (id) {
                int len = WideCharToMultiByte(CP_UTF8, 0, id, -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) { idStr.assign(static_cast<size_t>(len - 1), '\0'); WideCharToMultiByte(CP_UTF8, 0, id, -1, idStr.data(), len, nullptr, nullptr); }
                CoTaskMemFree(id);
            }
            out.push_back(DeviceInfo{idStr, name});
            safeRelease(dev);
        }
        safeRelease(coll);
    }
    safeRelease(en);
    return out;
}

} // namespace

std::vector<std::string> enumerateOutputDevices() {
    std::vector<std::string> names;
    for (const auto& d : listDevices()) names.push_back(d.name);
    return names;
}

WasapiEngine::WasapiEngine() = default;

WasapiEngine::~WasapiEngine() { stop(); }

void WasapiEngine::seekSamples(int64_t sampleAbs) {
    seekRequest_.store(sampleAbs, std::memory_order_release);
}

bool WasapiEngine::openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error) {
    std::shared_ptr<BlockRenderer> renderer;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        renderer = published_;
    }
    if (!renderer) { error = "sin renderer en vivo (motor no arrancado)"; return false; }
    return renderer->openEditorFor(trackId, effectId, parentHwnd, error);
}

bool WasapiEngine::capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error) {
    std::shared_ptr<BlockRenderer> renderer;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        renderer = published_;
    }
    if (!renderer) { error = "sin renderer en vivo (motor no arrancado)"; return false; }
    return renderer->capturePluginStateFor(trackId, effectId, outBase64, error);
}

std::vector<float> WasapiEngine::trackPeaksSnapshot() {
    std::shared_ptr<BlockRenderer> renderer;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        renderer = published_;
    }
    std::vector<float> out;
    if (!renderer) return out;
    out.resize(renderer->trackPeakCount_);
    for (size_t i = 0; i < out.size(); ++i) out[i] = renderer->trackPeak(static_cast<int>(i));
    return out;
}

bool WasapiEngine::closeEditorFor(int64_t trackId, int64_t effectId) {
    std::shared_ptr<BlockRenderer> renderer;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        renderer = published_;
    }
    if (!renderer) return false;
    return renderer->closeEditorFor(trackId, effectId);
}

void WasapiEngine::setMonitorRing(std::shared_ptr<SampleRing> ring) {
    std::lock_guard<std::mutex> lk(mutex_);
    monitorRing_ = std::move(ring);
    monitorDirty_ = true;
}

bool WasapiEngine::publish(const daw::core::Project& project, const std::string& baseDir, std::string& error) {
    // Construir el renderer aquí (hilo de control): carga WAVs fuera del hilo de audio.
    auto renderer = std::make_shared<BlockRenderer>();
    int sr = sampleRate_.load() > 0 ? sampleRate_.load() : project.sampleRate;
    int ch = channels_.load() > 0 ? channels_.load() : 2;
    if (!renderer->init(project, sr, ch, baseDir, error)) return false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        // Los editores del renderer anterior se cierran antes de sustituirlo.
        if (published_) published_->closeAllEditors();
        renderer->setMonitorRing(monitorRing_);
        published_ = std::move(renderer);
        fallbackProject_ = project;
        baseDirForPublish_ = baseDir;
        rendererDirty_ = true;
    }
    return true;
}

std::shared_ptr<BlockRenderer> WasapiEngine::currentRenderer(const daw::core::Project* /*fallback*/) {
    std::lock_guard<std::mutex> lk(mutex_);
    return published_;
}

bool WasapiEngine::start(int deviceIndex, std::string& error) {
    if (running_.load()) { error = "el motor WASAPI ya está arrancado"; return false; }
    ready_.store(false);
    failed_.store(false);
    stopRequested_.store(false);
    running_.store(true);
    thread_ = std::thread([this, deviceIndex]() { threadMain(deviceIndex); });
    // Espera a ready/failed hasta 5 s.
    for (int i = 0; i < 500; ++i) {
        if (ready_.load()) return true;
        if (failed_.load()) {
            stop();
            error = lastError();
            if (error.empty()) error = "WASAPI no pudo inicializar el dispositivo";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    stop();
    error = "WASAPI: timeout inicializando el dispositivo";
    return false;
}

void WasapiEngine::stop() {
    stopRequested_.store(true);
    playing_.store(false);
    if (thread_.joinable()) thread_.join();
    running_.store(false);
    ready_.store(false);
}

bool WasapiEngine::play(std::string& error) {
    if (!ready_.load()) { error = lastError().empty() ? "motor de audio no listo" : lastError(); return false; }
    playing_.store(true, std::memory_order_release);
    return true;
}

void WasapiEngine::stopPlayback() {
    playing_.store(false, std::memory_order_release);
}

void WasapiEngine::threadMain(int deviceIndex) {
    DWORD mmcssTaskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);
    ComInit com;
    auto fail = [&](const std::string& msg) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            lastError_ = msg;
            deviceName_ = deviceName_;
        }
        failed_.store(true);
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    };

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) { fail("WASAPI: sin MMDeviceEnumerator (" + hrMessage(hr) + ")"); return; }

    IMMDevice* device = nullptr;
    if (deviceIndex >= 0) {
        auto devs = listDevices();
        if (deviceIndex < static_cast<int>(devs.size()) && !devs[static_cast<size_t>(deviceIndex)].id.empty()) {
            LPWSTR wid = nullptr;
            int len = MultiByteToWideChar(CP_UTF8, 0, devs[static_cast<size_t>(deviceIndex)].id.c_str(), -1, nullptr, 0);
            std::wstring w(static_cast<size_t>(std::max(0, len - 1)), L'\0');
            if (len > 1) MultiByteToWideChar(CP_UTF8, 0, devs[static_cast<size_t>(deviceIndex)].id.c_str(), -1, w.data(), len);
            hr = enumerator->GetDevice(w.c_str(), &device);
            (void)wid;
            if (FAILED(hr)) device = nullptr;
        }
    }
    if (!device) {
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr) || !device) { safeRelease(enumerator); fail("WASAPI: sin dispositivo de salida por defecto (" + hrMessage(hr) + ")"); return; }
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        IPropertyStore* store = nullptr;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store)) && store) {
            PROPVARIANT pv; PropVariantInit(&pv);
            if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                int len = WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    std::string s(static_cast<size_t>(len - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, s.data(), len, nullptr, nullptr);
                    deviceName_ = s;
                }
            }
            PropVariantClear(&pv);
            safeRelease(store);
        }
        if (deviceName_.empty()) deviceName_ = "salida por defecto WASAPI";
    }

    IAudioClient* client = nullptr;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr) || !client) { safeRelease(device); safeRelease(enumerator); fail("WASAPI: Activate IAudioClient (" + hrMessage(hr) + ")"); return; }

    WAVEFORMATEX* mix = nullptr;
    hr = client->GetMixFormat(&mix);
    if (FAILED(hr) || !mix) { safeRelease(client); safeRelease(device); safeRelease(enumerator); fail("WASAPI: GetMixFormat (" + hrMessage(hr) + ")"); return; }
    const int ch = mix->nChannels;
    const int sr = mix->nSamplesPerSec;
    const int bits = mix->wBitsPerSample;
    bool isFloat = false;
    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= sizeof(WAVEFORMATEXTENSIBLE)) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix);
        isFloat = ext->SubFormat.Data1 == 3; // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
    } else if (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        isFloat = true;
    }
    sampleRate_.store(sr);
    channels_.store(ch);

    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    REFERENCE_TIME defaultDevicePeriod = 0, minimumDevicePeriod = 0;
    const REFERENCE_TIME bufferDuration = 0; // usar tamaño por defecto del dispositivo
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            bufferDuration, defaultDevicePeriod, mix, nullptr);
    if (FAILED(hr)) {
        // Reintento sin EVENTCALLBACK gestionado por SetEventHandle no aplica; error claro.
        CoTaskMemFree(mix); CloseHandle(eventHandle);
        safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: Initialize (" + hrMessage(hr) + ")");
        return;
    }
    hr = client->SetEventHandle(eventHandle);
    if (FAILED(hr)) {
        CoTaskMemFree(mix); CloseHandle(eventHandle);
        safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: SetEventHandle (" + hrMessage(hr) + ")");
        return;
    }
    UINT32 bufferFrames = 0;
    hr = client->GetBufferSize(&bufferFrames);
    if (FAILED(hr) || bufferFrames == 0) {
        CoTaskMemFree(mix); CloseHandle(eventHandle);
        safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: GetBufferSize (" + hrMessage(hr) + ")");
        return;
    }
    CoTaskMemFree(mix); mix = nullptr;

    IAudioRenderClient* renderClient = nullptr;
    hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient));
    if (FAILED(hr) || !renderClient) {
        CloseHandle(eventHandle); safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: Activate IAudioRenderClient (" + hrMessage(hr) + ")");
        return;
    }

    // Renderer inicial si publish aún no se llamó: el hilo de control publica tras start().
    std::shared_ptr<BlockRenderer> renderer;
    renderer = currentRenderer(nullptr);
    if (!renderer) {
        renderer = std::make_shared<BlockRenderer>();
        daw::core::Project empty;
        std::string err;
        renderer->init(empty, sr, ch, "", err);
    }
    int64_t localPos = 0;
    bool dirty = true;

    hr = client->Start();
    if (FAILED(hr)) {
        CloseHandle(eventHandle); safeRelease(renderClient); safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: Start (" + hrMessage(hr) + ")");
        return;
    }
    ready_.store(true);

    std::vector<float> scratch(static_cast<size_t>(bufferFrames) * static_cast<size_t>(std::max(1, ch)));
    const int64_t localEnd = renderer ? renderer->endSampleAbs : 0;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        DWORD wait = WaitForSingleObject(eventHandle, 100);
        (void)wait;

        // ¿Snapshot nuevo publicado?
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (rendererDirty_ && published_) {
                renderer = published_;
                dirty = true;
                rendererDirty_ = false;
            }
            if (monitorDirty_ && renderer) {
                renderer->setMonitorRing(monitorRing_);
                monitorDirty_ = false;
                dirty = true;
            }
        }
        if (dirty && renderer) {
            renderer->seekSample(localPos);
            dirty = false;
        }
        int64_t seek = seekRequest_.exchange(-1, std::memory_order_acq_rel);
        if (seek >= 0) {
            localPos = seek;
            positionSamples_.store(localPos, std::memory_order_release);
            if (renderer) renderer->seekSample(localPos);
        }

        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) continue;
        if (padding >= bufferFrames) continue;
        UINT32 avail = bufferFrames - padding;

        BYTE* buffer = nullptr;
        hr = renderClient->GetBuffer(avail, &buffer);
        if (FAILED(hr) || !buffer) continue;

        const bool playNow = playing_.load(std::memory_order_acquire);
        int64_t endAbs = renderer ? renderer->endSampleAbs : localEnd;
        if (playNow && endAbs > 0 && localPos >= endAbs) {
            localPos = 0;
            if (renderer) renderer->seekSample(0);
        }
        UINT32 framesToFill = avail;
        if (playNow && endAbs > 0) {
            int64_t untilEnd = endAbs - localPos;
            if (untilEnd < static_cast<int64_t>(framesToFill)) framesToFill = static_cast<UINT32>(std::max<int64_t>(0, untilEnd));
        } else if (playNow && endAbs == 0) {
            framesToFill = 0; // proyecto vacío: silencio, la posición no avanza
        }
        if (scratch.size() < static_cast<size_t>(avail) * static_cast<size_t>(std::max(1, ch)))
            scratch.assign(static_cast<size_t>(bufferFrames) * static_cast<size_t>(std::max(1, ch)), 0.0f);

        if (playNow && renderer && framesToFill > 0) {
            renderer->renderBlock(scratch.data(), static_cast<int>(framesToFill), localPos);
            localPos += framesToFill;
            positionSamples_.store(localPos, std::memory_order_release);
        } else {
            std::fill(scratch.begin(), scratch.end(), 0.0f);
            framesToFill = avail;
            if (playNow && framesToFill > 0 && endAbs == 0) {
                // Proyecto vacío: silencio y posición no avanza.
            }
        }
        // Convertir scratch (float) al formato del dispositivo.
        if (isFloat) {
            float* dst = reinterpret_cast<float*>(buffer);
            for (UINT32 f = 0; f < avail; ++f) {
                for (int c = 0; c < ch; ++c) {
                    float s = (f < framesToFill) ? scratch[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] : 0.0f;
                    dst[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] = s;
                }
            }
        } else if (bits == 16) {
            int16_t* dst = reinterpret_cast<int16_t*>(buffer);
            for (UINT32 f = 0; f < avail; ++f) {
                for (int c = 0; c < ch; ++c) {
                    float s = (f < framesToFill) ? scratch[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] : 0.0f;
                    s = std::max(-1.0f, std::min(1.0f, s));
                    dst[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] =
                        static_cast<int16_t>(std::lround(s * 32767.0f));
                }
            }
        } else if (bits == 32) {
            int32_t* dst = reinterpret_cast<int32_t*>(buffer);
            for (UINT32 f = 0; f < avail; ++f) {
                for (int c = 0; c < ch; ++c) {
                    float s = (f < framesToFill) ? scratch[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] : 0.0f;
                    s = std::max(-1.0f, std::min(1.0f, s));
                    dst[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)] =
                        static_cast<int32_t>(std::lround(s * 2147483647.0f));
                }
            }
        } else {
            std::memset(buffer, 0, static_cast<size_t>(avail) * static_cast<size_t>(ch) * static_cast<size_t>(bits / 8));
        }
        // Pico real entregado al dispositivo (alimenta el medidor de salida GUI).
        {
            float pk = 0.0f;
            for (UINT32 i = 0; i < avail * static_cast<UINT32>(std::max(1, ch)); ++i)
                pk = std::max(pk, std::fabs(scratch[i]));
            outputPeak_.store(pk, std::memory_order_relaxed);
        }
        renderClient->ReleaseBuffer(avail, 0);
    }

    client->Stop();
    CloseHandle(eventHandle);
    safeRelease(renderClient); safeRelease(client); safeRelease(device); safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
}

} // namespace daw::audio
