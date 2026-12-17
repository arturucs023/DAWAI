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

void WasapiEngine::setEditorTaskRunner(EditorTaskRunner runner) {
    std::lock_guard<std::mutex> lk(runnerMutex_);
    editorRunner_ = std::move(runner);
}

bool WasapiEngine::openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error) {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (!apiRenderer_) { error = "sin renderer en vivo (motor no arrancado)"; return false; }
    return apiRenderer_->openEditorFor(trackId, effectId, parentHwnd, error);
}

bool WasapiEngine::capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error) {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (!apiRenderer_) { error = "sin renderer en vivo (motor no arrancado)"; return false; }
    return apiRenderer_->capturePluginStateFor(trackId, effectId, outBase64, error);
}

std::vector<float> WasapiEngine::trackPeaksSnapshot() {
    std::lock_guard<std::mutex> lk(apiMutex_);
    std::vector<float> out;
    if (!apiRenderer_) return out;
    out.resize(apiRenderer_->trackPeakCount_);
    for (size_t i = 0; i < out.size(); ++i) out[i] = apiRenderer_->trackPeak(static_cast<int>(i));
    return out;
}

bool WasapiEngine::closeEditorFor(int64_t trackId, int64_t effectId) {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (!apiRenderer_) return false;
    return apiRenderer_->closeEditorFor(trackId, effectId);
}

void WasapiEngine::setMonitorRing(std::shared_ptr<SampleRing> ring) {
    std::lock_guard<std::mutex> lk(mutex_);
    monitorRing_ = std::move(ring);
    monitorDirty_ = true;
}

void WasapiEngine::retireRenderer(BlockRenderer* renderer, bool /*waitForRunner*/) {
    if (!renderer) return;
    EditorTaskRunner runner;
    {
        std::lock_guard<std::mutex> lk(runnerMutex_);
        runner = editorRunner_;
    }
    if (runner) {
        bool ok = false;
        try {
            ok = runner([renderer]() {
                if (renderer) renderer->closeAllEditors();
            });
        } catch (...) { ok = false; }
        if (!ok) {
            pendingCleanup_.push_back(renderer);
            return;
        }
    } else {
        renderer->closeAllEditors();
    }
    delete renderer;
}

void WasapiEngine::flushPendingCleanup() {
    if (pendingCleanup_.empty()) return;
    std::vector<BlockRenderer*> remain;
    for (BlockRenderer* r : pendingCleanup_) {
        EditorTaskRunner runner;
        {
            std::lock_guard<std::mutex> lk(runnerMutex_);
            runner = editorRunner_;
        }
        bool closed = false;
        if (runner) {
            try {
                closed = runner([r]() { if (r) r->closeAllEditors(); });
            } catch (...) { closed = false; }
        } else {
            r->closeAllEditors();
            closed = true;
        }
        if (closed) delete r;
        else remain.push_back(r);
    }
    pendingCleanup_ = std::move(remain);
}

void WasapiEngine::cleanupAllRenderersAfterStop() {
    std::vector<BlockRenderer*> ptrs;
    auto addUnique = [&](BlockRenderer* r) {
        if (r && std::find(ptrs.begin(), ptrs.end(), r) == ptrs.end()) ptrs.push_back(r);
    };
    addUnique(channel_.takeExitReturn());
    addUnique(channel_.takeReturned());
    addUnique(channel_.takeOffer());
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        addUnique(apiRenderer_);
        apiRenderer_ = nullptr;
    }
    for (BlockRenderer* r : pendingCleanup_) addUnique(r);
    pendingCleanup_.clear();
    EditorTaskRunner runner;
    {
        std::lock_guard<std::mutex> lk(runnerMutex_);
        runner = editorRunner_;
    }
    for (BlockRenderer* r : ptrs) {
        bool closed = false;
        if (runner) {
            try {
                closed = runner([r]() { if (r) r->closeAllEditors(); });
            } catch (...) { closed = false; }
        }
        if (!closed) {
            // Last resort when the owner editor thread is not available (shutdown/timeout).
            // The audio thread is already stopped at this point.
            if (r) r->closeAllEditors();
        }
        delete r;
    }
}

bool WasapiEngine::publish(const daw::core::Project& project, const std::string& baseDir, std::string& error) {
    std::lock_guard<std::mutex> publishLock(publishMutex_);
    // Build/prepare resources on the calling control thread (never in RT).
    auto* renderer = new BlockRenderer();
    int sr = sampleRate_.load() > 0 ? sampleRate_.load() : project.sampleRate;
    int ch = channels_.load() > 0 ? channels_.load() : 2;
    if (!renderer->init(project, sr, ch, baseDir, error)) {
        delete renderer;
        return false;
    }
    std::shared_ptr<SampleRing> ring;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        ring = monitorRing_;
        monitorDirty_ = false;
    }
    renderer->setMonitorRing(ring);
    if (!thread_.joinable() || !running_.load(std::memory_order_acquire)) {
        BlockRenderer* old = nullptr;
        {
            std::lock_guard<std::mutex> lk(apiMutex_);
            old = apiRenderer_;
            apiRenderer_ = renderer;
        }
        if (old) retireRenderer(old, true);
        flushPendingCleanup();
        return true;
    }
    bool adopted = false;
    BlockRenderer* oldActive = channel_.publish(renderer, 2500, adopted);
    if (!adopted) {
        // Offer was withdrawn before the audio thread saw it; safe to delete on control thread.
        delete renderer;
        error = "el hilo de audio no adopto el snapshot a tiempo";
        return false;
    }
    BlockRenderer* prevApi = nullptr;
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        prevApi = apiRenderer_;
        apiRenderer_ = renderer;
    }
    std::vector<BlockRenderer*> retired;
    if (prevApi && prevApi != oldActive) retired.push_back(prevApi);
    if (oldActive && oldActive != prevApi) retired.push_back(oldActive);
    if (retired.empty() && oldActive) retired.push_back(oldActive);
    for (BlockRenderer* r : retired) retireRenderer(r, true);
    flushPendingCleanup();
    return true;
}

bool WasapiEngine::start(int deviceIndex, std::string& error) {
    if (running_.load()) { error = "el motor WASAPI ya est? arrancado"; return false; }
    ready_.store(false);
    failed_.store(false);
    stopRequested_.store(false);
    running_.store(true);
    thread_ = std::thread([this, deviceIndex]() { threadMain(deviceIndex); });
    for (int i = 0; i < 500; ++i) {
        if (ready_.load()) return true;
        if (failed_.load()) {
            thread_.join();
            running_.store(false);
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
    outputPeak_.store(0.0f, std::memory_order_relaxed);
    if (thread_.joinable()) thread_.join();
    running_.store(false);
    ready_.store(false);
    cleanupAllRenderersAfterStop();
}

bool WasapiEngine::play(std::string& error) {
    if (!ready_.load()) { error = lastError().empty() ? "motor de audio no listo" : lastError(); return false; }
    playing_.store(true, std::memory_order_release);
    return true;
}

void WasapiEngine::stopPlayback() {
    playing_.store(false, std::memory_order_release);
    outputPeak_.store(0.0f, std::memory_order_relaxed);
}

void WasapiEngine::threadMain(int deviceIndex) {
    DWORD mmcssTaskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);
    ComInit com;
    auto fail = [&](const std::string& msg) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            lastError_ = msg;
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
        const auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix);
        isFloat = ext->SubFormat.Data1 == 3;
    } else if (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        isFloat = true;
    }
    sampleRate_.store(sr);
    channels_.store(ch);

    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    REFERENCE_TIME defaultDevicePeriod = 0, minimumDevicePeriod = 0;
    const REFERENCE_TIME bufferDuration = 0;
    client->GetDevicePeriod(&defaultDevicePeriod, &minimumDevicePeriod);
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            bufferDuration, defaultDevicePeriod, mix, nullptr);
    if (FAILED(hr)) {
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

    // Setup phase (before the stream starts, still not a RT callback): initial empty renderer.
    BlockRenderer* renderer = new BlockRenderer();
    {
        daw::core::Project empty;
        std::string ierr;
        renderer->init(empty, sr, ch, "", ierr);
    }
    int64_t localPos = 0;
    hr = client->Start();
    if (FAILED(hr)) {
        delete renderer;
        CloseHandle(eventHandle); safeRelease(renderClient); safeRelease(client); safeRelease(device); safeRelease(enumerator);
        fail("WASAPI: Start (" + hrMessage(hr) + ")");
        return;
    }
    ready_.store(true);

    std::vector<float> scratch(static_cast<size_t>(bufferFrames) * static_cast<size_t>(std::max(1, ch)));
    while (!stopRequested_.load(std::memory_order_acquire)) {
        DWORD wait = WaitForSingleObject(eventHandle, 100);
        (void)wait;

        // Adopt a new immutable snapshot at a block boundary (lock-free; no deletion here).
        BlockRenderer* incoming = channel_.poll(renderer);
        if (incoming) {
            renderer = incoming;
            renderer->seekSample(localPos);
        }
        // Monitor ring updates: try_lock only, never block the audio thread.
        {
            std::unique_lock<std::mutex> lk(mutex_, std::try_to_lock);
            if (lk.owns_lock() && monitorDirty_ && renderer) {
                renderer->setMonitorRing(monitorRing_);
                monitorDirty_ = false;
            }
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
        int64_t endAbs = renderer ? renderer->endSampleAbs : 0;
        if (playNow && endAbs > 0 && localPos >= endAbs) {
            localPos = 0;
            if (renderer) renderer->seekSample(0);
        }
        UINT32 framesToFill = avail;
        if (playNow && endAbs > 0) {
            int64_t untilEnd = endAbs - localPos;
            if (untilEnd < static_cast<int64_t>(framesToFill)) framesToFill = static_cast<UINT32>(std::max<int64_t>(0, untilEnd));
        } else if (playNow && endAbs == 0) {
            framesToFill = 0;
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
        }
        // Convert scratch (float) to device format.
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
        // Output peak only over samples actually rendered (no stale tail at end of project).
        {
            float pk = 0.0f;
            const size_t count = static_cast<size_t>(framesToFill) * static_cast<size_t>(std::max(1, ch));
            for (size_t i = 0; i < count; ++i) pk = std::max(pk, std::fabs(scratch[i]));
            outputPeak_.store(pk, std::memory_order_relaxed);
        }
        renderClient->ReleaseBuffer(avail, 0);
    }

    client->Stop();
    CloseHandle(eventHandle);
    safeRelease(renderClient); safeRelease(client); safeRelease(device); safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    // Hand the active renderer back for cleanup on the control thread; never delete here.
    channel_.consumerExit(renderer);
}

} // namespace daw::audio
