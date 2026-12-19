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
#include <chrono>
#include "json/Json.hpp"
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

std::vector<RoutingLevelSnapshot> WasapiEngine::routingLevelsSnapshot() {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (!apiRenderer_) return {};
    return apiRenderer_->routingLevels();
}

void WasapiEngine::resetMeters() {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (apiRenderer_) apiRenderer_->resetMeters();
}

std::string WasapiEngine::routingEngineInfoJson() const {
    using json::Value;
    Value j = Value::object();
    bool hasRenderer = false;
    int64_t latency = 0;
    uint64_t opsApplied = 0;
    std::string fingerprint;
    size_t retiredPending = 0;
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        hasRenderer = apiRenderer_ != nullptr;
        if (apiRenderer_) {
            latency = apiRenderer_->outputLatencySamples();
            opsApplied = apiRenderer_->liveParameterOpsApplied();
            if (const auto* plan = apiRenderer_->routingPlan()) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(plan->acousticFingerprint));
                fingerprint = buf;
            }
        }
        retiredPending = pendingCrossfade_.size();
    }
    std::string device;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        device = deviceName_;
    }
    const int sr = sampleRate_.load(std::memory_order_acquire);
    const double fadeMs = sr > 0 ? (static_cast<double>(sr) / 100.0) * 1000.0 / static_cast<double>(sr) : 10.0;
    j.set("available", Value::boolean(hasRenderer));
    j.set("audioReady", Value::boolean(ready_.load(std::memory_order_acquire)));
    j.set("playing", Value::boolean(playing_.load(std::memory_order_acquire)));
    j.set("deviceName", Value::str(device));
    j.set("sampleRate", Value::integer(sr));
    j.set("channels", Value::integer(channels_.load(std::memory_order_acquire)));
    j.set("outputLatencySamples", Value::integer(latency));
    j.set("liveParameterOpsApplied", Value::integer(static_cast<int64_t>(opsApplied)));
    j.set("activePlanFingerprint", Value::str(fingerprint));
    j.set("fullPublications", Value::integer(static_cast<int64_t>(fullPublications_.load(std::memory_order_acquire))));
    j.set("hotParameterUpdates", Value::integer(static_cast<int64_t>(hotParameterUpdates_.load(std::memory_order_acquire))));
    j.set("topologyTransitions", Value::integer(static_cast<int64_t>(topologyTransitions_.load(std::memory_order_acquire))));
    j.set("retiredAfterFade", Value::integer(static_cast<int64_t>(retiredAfterFade_.load(std::memory_order_acquire))));
    j.set("pendingRetired", Value::integer(static_cast<int64_t>(retiredPending)));
    j.set("callbacks", Value::integer(static_cast<int64_t>(callbacks_.load(std::memory_order_acquire))));
    j.set("callbackOverruns", Value::integer(static_cast<int64_t>(callbackOverruns_.load(std::memory_order_acquire))));
    j.set("lastCallbackUs", Value::number(lastCallbackUs_.load(std::memory_order_acquire)));
    j.set("maxCallbackUs", Value::number(maxCallbackUs_.load(std::memory_order_acquire)));
    j.set("callbackBudgetUs", Value::number(callbackBudgetUs_.load(std::memory_order_acquire)));
    j.set("fadeMs", Value::number(fadeMs));
    j.set("activeFadeFrames", Value::integer(activeFadeFrames_.load(std::memory_order_acquire)));
    j.set("hotSmoothingMs", Value::number(5.0));
    j.set("transitionPolicy", Value::str("hot_params_smooth_5ms; topology_equal_power_crossfade_10ms; no_state_transfer_between_plans"));
    return json::stringify(j);
}

std::string WasapiEngine::fxGridEngineInfoJson() const {
    using json::Value;
    Value j = Value::object();
    std::string body;
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        if (apiRenderer_) body = apiRenderer_->fxGridEngineJson();
    }
    if (!body.empty()) {
        auto parsed = json::parse(body);
        if (parsed.value && parsed.value->isObject()) j = *parsed.value;
    }
    j.set("audioReady", Value::boolean(ready_.load(std::memory_order_acquire)));
    j.set("playing", Value::boolean(playing_.load(std::memory_order_acquire)));
    const int sr = sampleRate_.load(std::memory_order_acquire);
    std::string device;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        device = deviceName_;
    }
    j.set("sampleRate", Value::integer(sr));
    j.set("deviceName", Value::str(device));
    j.set("hotParameterUpdates", Value::integer(static_cast<int64_t>(hotParameterUpdates_.load(std::memory_order_acquire))));
    j.set("fullPublications", Value::integer(static_cast<int64_t>(fullPublications_.load(std::memory_order_acquire))));
    j.set("topologyTransitions", Value::integer(static_cast<int64_t>(topologyTransitions_.load(std::memory_order_acquire))));
    j.set("callbacks", Value::integer(static_cast<int64_t>(callbacks_.load(std::memory_order_acquire))));
    j.set("callbackOverruns", Value::integer(static_cast<int64_t>(callbackOverruns_.load(std::memory_order_acquire))));
    j.set("maxCallbackUs", Value::number(maxCallbackUs_.load(std::memory_order_acquire)));
    j.set("transitionPolicy", Value::str("hot_params_preserve_dsp_state; topology_equal_power_crossfade_10ms; no_state_transfer_between_plans"));
    return json::stringify(j);
}

std::string WasapiEngine::fxGridLevelsJson() {
    using json::Value;
    Value j = Value::object();
    const bool ready = ready_.load(std::memory_order_acquire);
    std::string body;
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        if (apiRenderer_) body = apiRenderer_->fxGridLevelsJson();
    }
    if (!body.empty()) {
        auto parsed = json::parse(body);
        if (parsed.value && parsed.value->isObject()) j = *parsed.value;
    }
    j.set("playing", Value::boolean(ready && playing_.load(std::memory_order_acquire)));
    j.set("audioReady", Value::boolean(ready));
    j.set("sampleRate", Value::integer(sampleRate_.load(std::memory_order_acquire)));
    if (!ready) {
        j.set("available", Value::boolean(false));
        j.set("reason", Value::str("motor WASAPI no disponible en esta sesion/modo"));
        if (!j.find("levels")) j.set("levels", Value::array());
    } else if (!j.find("levels")) {
        j.set("levels", Value::array());
    }
    return json::stringify(j);
}

std::string WasapiEngine::routingLevelsJson() {
    using json::Value;
    auto levels = routingLevelsSnapshot();
    Value j = Value::object();
    const bool ready = ready_.load(std::memory_order_acquire);
    j.set("available", Value::boolean(ready && !levels.empty()));
    j.set("playing", Value::boolean(ready && playing_.load(std::memory_order_acquire)));
    j.set("audioReady", Value::boolean(ready));
    if (!ready || levels.empty()) {
        j.set("reason", Value::str(ready ? "sin nodos de routing en el renderer activo"
                                         : "motor WASAPI no disponible en esta sesion/modo"));
        j.set("levels", Value::array());
        return json::stringify(j);
    }
    j.set("sampleRate", Value::integer(sampleRate_.load(std::memory_order_acquire)));
    Value arr = Value::array();
    for (const auto& l : levels) {
        Value o = Value::object();
        o.set("nodeId", Value::str(l.nodeId));
        o.set("trackId", Value::integer(l.trackId));
        o.set("isMaster", Value::boolean(l.isMaster));
        o.set("available", Value::boolean(true));
        o.set("peakL", Value::number(l.peakL));
        o.set("peakR", Value::number(l.peakR));
        o.set("rms", Value::number(l.rms));
        auto db = [](float v) { return v > 1e-9f ? 20.0 * std::log10(static_cast<double>(v)) : -120.0; };
        o.set("peakLDb", Value::number(db(l.peakL)));
        o.set("peakRDb", Value::number(db(l.peakR)));
        o.set("rmsDb", Value::number(db(l.rms)));
        o.set("clipped", Value::boolean(l.clipped));
        arr.push(std::move(o));
    }
    j.set("levels", std::move(arr));
    return json::stringify(j);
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

bool WasapiEngine::pushFadeReclaimed(BlockRenderer* renderer) noexcept {
    if (!renderer) return true;
    const uint32_t h = fadeQueueHead_.load(std::memory_order_relaxed);
    const uint32_t t = fadeQueueTail_.load(std::memory_order_acquire);
    if (h - t >= kFadeQueueCapacity) return false;
    fadeQueue_[h % kFadeQueueCapacity].store(renderer, std::memory_order_release);
    fadeQueueHead_.store(h + 1, std::memory_order_release);
    return true;
}

BlockRenderer* WasapiEngine::popFadeReclaimed() noexcept {
    const uint32_t t = fadeQueueTail_.load(std::memory_order_relaxed);
    const uint32_t h = fadeQueueHead_.load(std::memory_order_acquire);
    if (t == h) return nullptr;
    BlockRenderer* r = fadeQueue_[t % kFadeQueueCapacity].load(std::memory_order_acquire);
    fadeQueue_[t % kFadeQueueCapacity].store(nullptr, std::memory_order_relaxed);
    fadeQueueTail_.store(t + 1, std::memory_order_release);
    return r;
}

void WasapiEngine::drainCompletedFades() {
    while (BlockRenderer* r = popFadeReclaimed()) {
        auto it = std::find(pendingCrossfade_.begin(), pendingCrossfade_.end(), r);
        if (it != pendingCrossfade_.end()) pendingCrossfade_.erase(it);
        retireRenderer(r, true);
        retiredAfterFade_.fetch_add(1, std::memory_order_relaxed);
    }
}

bool WasapiEngine::publishHotParameters(const daw::core::Project& project) {
    std::lock_guard<std::mutex> lk(apiMutex_);
    if (!apiRenderer_ || !hasApiProject_) return false;
    std::vector<HotParamChange> changes;
    if (!diffHotRoutingParams(apiProject_, project, changes)) return false;
    std::vector<LiveParamOp> ops;
    ops.reserve(changes.size());
    for (const auto& ch : changes) {
        LiveParamOp op;
        op.kind = ch.kind;
        op.value = ch.value;
        if (ch.kind == LiveParamOp::EdgeGainDb || ch.kind == LiveParamOp::EdgeSendMode) {
            const int idx = apiRenderer_->findRoutingEdgeIndex(ch.edgeId);
            if (idx < 0) return false;
            op.index = idx;
        } else if (ch.kind == LiveParamOp::FxGridParam) {
            const int idx = apiRenderer_->findFxGridParamBinding(ch.trackId, ch.effectId, ch.nodeId, ch.paramId);
            if (idx < 0) return false;
            op.index = idx;
        } else if (ch.kind == LiveParamOp::MasterGainDb) {
            op.index = 0;
        } else {
            const int idx = apiRenderer_->findTrackIndexById(ch.trackId);
            if (idx < 0) return false;
            op.index = idx;
        }
        ops.push_back(op);
    }
    if (!ops.empty() && !apiRenderer_->stageLiveOps(ops)) return false;
    apiProject_ = project;
    hotParameterUpdates_.fetch_add(1, std::memory_order_release);
    return true;
}

void WasapiEngine::cleanupAllRenderersAfterStop() {
    std::vector<BlockRenderer*> ptrs;
    auto addUnique = [&](BlockRenderer* r) {
        if (r && std::find(ptrs.begin(), ptrs.end(), r) == ptrs.end()) ptrs.push_back(r);
    };
    addUnique(channel_.takeExitReturn());
    addUnique(channel_.takeReturned());
    addUnique(channel_.takeOffer());
    while (BlockRenderer* r = popFadeReclaimed()) addUnique(r);
    for (BlockRenderer* r : pendingCrossfade_) addUnique(r);
    pendingCrossfade_.clear();
    {
        std::lock_guard<std::mutex> lk(apiMutex_);
        addUnique(apiRenderer_);
        apiRenderer_ = nullptr;
        hasApiProject_ = false;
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
    drainCompletedFades();
    flushPendingCleanup();
    // Cambios solo parametricos (ganancia/pan/mute/solo/master/send gain/mode):
    // cola SPSC al renderer activo con suavizado de 5 ms; NO se reconstruye DSP.
    if (publishHotParameters(project)) return true;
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
            apiProject_ = project;
            hasApiProject_ = true;
        }
        lastOutputLatencySamples_.store(renderer->outputLatencySamples(), std::memory_order_release);
        if (old && std::find(pendingCrossfade_.begin(), pendingCrossfade_.end(), old) == pendingCrossfade_.end())
            retireRenderer(old, true);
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
        apiProject_ = project;
        hasApiProject_ = true;
    }
    lastOutputLatencySamples_.store(renderer->outputLatencySamples(), std::memory_order_release);
    // El renderer anterior queda vivo hasta que el hilo RT completa el
    // crossfade acotado (o lo devuelve de inmediato si no esta reproduciendo).
    if (oldActive) {
        if (std::find(pendingCrossfade_.begin(), pendingCrossfade_.end(), oldActive) == pendingCrossfade_.end())
            pendingCrossfade_.push_back(oldActive);
    }
    if (prevApi && prevApi != oldActive) {
        if (std::find(pendingCrossfade_.begin(), pendingCrossfade_.end(), prevApi) == pendingCrossfade_.end() &&
            prevApi != renderer)
            retireRenderer(prevApi, true);
    }
    fullPublications_.fetch_add(1, std::memory_order_release);
    topologyTransitions_.fetch_add(1, std::memory_order_release);
    drainCompletedFades();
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
    resetMeters();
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
    std::vector<float> fadeScratch(static_cast<size_t>(bufferFrames) * static_cast<size_t>(std::max(1, ch)));
    BlockRenderer* fadeRenderer = nullptr;
    int fadePos = 0;
    int fadeTotal = 0;
    const int fadeLengthFrames = std::max(1, sr / 100); // 10 ms
    callbackBudgetUs_.store(static_cast<double>(defaultDevicePeriod) / 10.0, std::memory_order_release);
    while (!stopRequested_.load(std::memory_order_acquire)) {
        DWORD wait = WaitForSingleObject(eventHandle, 100);
        (void)wait;

        // Adopt a new immutable snapshot at a block boundary (lock-free; no deletion here).
        BlockRenderer* previous = renderer;
        BlockRenderer* incoming = channel_.poll(renderer);
        if (incoming) {
            renderer = incoming;
            if (fadeRenderer) {
                pushFadeReclaimed(fadeRenderer);
                fadeRenderer = nullptr;
                fadePos = 0;
            }
            renderer->seekSample(localPos);
            if (previous && previous != renderer) {
                if (playing_.load(std::memory_order_acquire)) {
                    fadeRenderer = previous;
                    fadePos = 0;
                    fadeTotal = fadeLengthFrames;
                } else {
                    pushFadeReclaimed(previous);
                }
            }
            lastOutputLatencySamples_.store(renderer->outputLatencySamples(), std::memory_order_release);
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
            if (fadeRenderer) fadeRenderer->seekSample(localPos);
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
            if (fadeRenderer) fadeRenderer->seekSample(0);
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
            auto t0 = std::chrono::steady_clock::now();
            renderer->renderBlock(scratch.data(), static_cast<int>(framesToFill), localPos);
            if (fadeRenderer) {
                if (fadeScratch.size() < static_cast<size_t>(framesToFill) * static_cast<size_t>(std::max(1, ch)))
                    fadeScratch.resize(static_cast<size_t>(framesToFill) * static_cast<size_t>(std::max(1, ch)));
                fadeRenderer->renderBlock(fadeScratch.data(), static_cast<int>(framesToFill), localPos);
                const int total = std::max(1, fadeTotal);
                for (UINT32 f = 0; f < framesToFill; ++f) {
                    double t = static_cast<double>(fadePos + static_cast<int>(f) + 1) / static_cast<double>(total);
                    if (t > 1.0) t = 1.0;
                    const float gn = static_cast<float>(std::sqrt(t));
                    const float go = static_cast<float>(std::sqrt(1.0 - t));
                    for (int c = 0; c < ch; ++c) {
                        const size_t idx = static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c);
                        scratch[idx] = scratch[idx] * gn + fadeScratch[idx] * go;
                    }
                }
                fadePos += static_cast<int>(framesToFill);
                activeFadeFrames_.store(std::max(0, fadeTotal - fadePos), std::memory_order_relaxed);
                if (fadePos >= fadeTotal) {
                    pushFadeReclaimed(fadeRenderer);
                    fadeRenderer = nullptr;
                    fadePos = 0;
                    activeFadeFrames_.store(0, std::memory_order_relaxed);
                }
            }
            const double elapsedUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            lastCallbackUs_.store(elapsedUs, std::memory_order_relaxed);
            callbacks_.fetch_add(1, std::memory_order_relaxed);
            double prevMax = maxCallbackUs_.load(std::memory_order_relaxed);
            if (elapsedUs > prevMax) maxCallbackUs_.store(elapsedUs, std::memory_order_relaxed);
            if (elapsedUs > callbackBudgetUs_.load(std::memory_order_relaxed))
                callbackOverruns_.fetch_add(1, std::memory_order_relaxed);
            localPos += framesToFill;
            positionSamples_.store(localPos, std::memory_order_release);
        } else {
            if (fadeRenderer) {
                pushFadeReclaimed(fadeRenderer);
                fadeRenderer = nullptr;
                fadePos = 0;
                activeFadeFrames_.store(0, std::memory_order_relaxed);
            }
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
    if (fadeRenderer) {
        pushFadeReclaimed(fadeRenderer);
        fadeRenderer = nullptr;
    }
    activeFadeFrames_.store(0, std::memory_order_relaxed);
    channel_.consumerExit(renderer);
}

} // namespace daw::audio
