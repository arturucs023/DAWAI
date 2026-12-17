#include "plugins/Vst3Host.hpp"
#include "plugins/WorkerProcess.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstring>
#include <functional>

#include "base/source/fobject.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstplugview.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

namespace daw::plugins {
using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

template <typename T>
void safeRelease(T*& p) {
    if (p) { p->release(); p = nullptr; }
}
std::string hrText(int32_t hr) {
    char b[64];
    std::snprintf(b, sizeof(b), "0x%08lX", static_cast<unsigned long>(hr));
    return b;
}
std::string widenToUtf8(const wchar_t* w) {
    if (!w) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return "";
    std::string s(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), len, nullptr, nullptr);
    return s;
}
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(0, len - 1)), L'\0');
    if (len > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
    return w;
}
std::string tuidToHex(const void* bytes16) {
    // Forma canónica Steinberg: FUID::toString sobre los bytes recibidos.
    char buf[33] = {};
    FUID::fromTUID(reinterpret_cast<const char8*>(bytes16)).toString(buf);
    return std::string(buf, 32);
}
bool hexToTuid(const std::string& hex, unsigned char out16[16]) {
    if (hex.size() != 32) return false;
    FUID uid;
    if (!uid.fromString(hex.c_str())) return false;
    std::memcpy(out16, uid.toTUID(), 16);
    return true;
}

// Base COM mínima para los objetos del host (sin enlazar la base del SDK).
class RefBase : public FUnknown {
public:
    uint32 PLUGIN_API addRef() SMTG_OVERRIDE { return static_cast<uint32>(++ref_); }
    uint32 PLUGIN_API release() SMTG_OVERRIDE {
        uint32 r = static_cast<uint32>(--ref_);
        if (r == 0) delete this;
        return r;
    }
    tresult PLUGIN_API queryInterface(const TUID /*_iid*/, void** obj) SMTG_OVERRIDE {
        if (obj) *obj = nullptr;
        return kNoInterface;
    }
protected:
    virtual ~RefBase() = default;
private:
    std::atomic<int32_t> ref_{1};
};
#define DAW_REFCOUNT_FORWARD() \
    uint32 PLUGIN_API addRef() SMTG_OVERRIDE { return RefBase::addRef(); } \
    uint32 PLUGIN_API release() SMTG_OVERRIDE { return RefBase::release(); }

template <typename Iface>
tresult qi(const TUID iid, void** obj, Iface* self) {
    if (std::memcmp(iid, getTUID<Iface>(), 16) == 0) {
        *obj = static_cast<Iface*>(self);
        self->addRef();
        return kResultTrue;
    }
    return kNoInterface;
}

class MemoryStreamHost final : public RefBase, public IBStream {
    DAW_REFCOUNT_FORWARD()
public:
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IBStream>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    tresult PLUGIN_API read(void* buffer, int32 numBytes, int32* numBytesRead) SMTG_OVERRIDE {
        if (!buffer || numBytes < 0) return kInvalidArgument;
        int64_t avail = static_cast<int64_t>(data_.size()) - pos_;
        int64_t n = std::min<int64_t>(numBytes, std::max<int64_t>(0, avail));
        if (n > 0) std::memcpy(buffer, data_.data() + pos_, static_cast<size_t>(n));
        pos_ += n;
        if (numBytesRead) *numBytesRead = static_cast<int32>(n);
        return kResultTrue;
    }
    tresult PLUGIN_API write(void* buffer, int32 numBytes, int32* numBytesWritten) SMTG_OVERRIDE {
        if (!buffer || numBytes < 0) return kInvalidArgument;
        size_t need = static_cast<size_t>(pos_) + static_cast<size_t>(numBytes);
        if (need > data_.size()) data_.resize(need, 0);
        std::memcpy(data_.data() + pos_, buffer, static_cast<size_t>(numBytes));
        pos_ += numBytes;
        if (numBytesWritten) *numBytesWritten = numBytes;
        return kResultTrue;
    }
    tresult PLUGIN_API seek(int64 pos, int32 mode, int64* result) SMTG_OVERRIDE {
        int64_t base = (mode == IBStream::kIBSeekSet) ? 0 : (mode == IBStream::kIBSeekCur) ? pos_ : static_cast<int64_t>(data_.size());
        pos_ = std::max<int64_t>(0, base + pos);
        if (result) *result = pos_;
        return kResultTrue;
    }
    tresult PLUGIN_API tell(int64* pos) SMTG_OVERRIDE {
        if (!pos) return kInvalidArgument;
        *pos = pos_;
        return kResultTrue;
    }
    const std::vector<unsigned char>& bytes() const { return data_; }
    void setBytes(std::vector<unsigned char> b) { data_ = std::move(b); pos_ = 0; }
private:
    std::vector<unsigned char> data_;
    int64_t pos_ = 0;
};

class HostApplication final : public RefBase, public IHostApplication {
public:
    DAW_REFCOUNT_FORWARD()
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IHostApplication>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    tresult PLUGIN_API getName(String128 name) SMTG_OVERRIDE {
        if (!name) return kInvalidArgument;
        const char16* n = u"AI-Native DAW";
        for (int i = 0; i < 128; ++i) name[i] = n[i];
        return kResultTrue;
    }
    tresult PLUGIN_API createInstance(TUID cid, TUID _iid, void** obj) SMTG_OVERRIDE {
        (void)cid;
        if (!obj) return kInvalidArgument;
        *obj = nullptr;
        if (std::memcmp(_iid, getTUID<IBStream>(), 16) == 0) {
            *obj = new MemoryStreamHost();
            return kResultTrue;
        }
        return kResultFalse;
    }
};

class ParamQueueHost final : public RefBase, public IParamValueQueue {
    DAW_REFCOUNT_FORWARD()
public:
    explicit ParamQueueHost(ParamID id) : id_(id) {}
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IParamValueQueue>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    ParamID PLUGIN_API getParameterId() SMTG_OVERRIDE { return id_; }
    int32 PLUGIN_API getPointCount() SMTG_OVERRIDE { return static_cast<int32>(points_.size()); }
    tresult PLUGIN_API getPoint(int32 index, int32& sampleOffset, ParamValue& value) SMTG_OVERRIDE {
        if (index < 0 || index >= static_cast<int32>(points_.size())) return kInvalidArgument;
        sampleOffset = points_[static_cast<size_t>(index)].first;
        value = points_[static_cast<size_t>(index)].second;
        return kResultTrue;
    }
    tresult PLUGIN_API addPoint(int32 sampleOffset, ParamValue value, int32& index) SMTG_OVERRIDE {
        points_.push_back({sampleOffset, value});
        index = static_cast<int32>(points_.size()) - 1;
        return kResultTrue;
    }
private:
    ParamID id_;
    std::vector<std::pair<int32, double>> points_;
};

class ParamChangesHost final : public RefBase, public IParameterChanges {
    DAW_REFCOUNT_FORWARD()
public:
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IParameterChanges>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    ~ParamChangesHost() override {
        for (auto* q : queues_) q->RefBase::release();
    }
    int32 PLUGIN_API getParameterCount() SMTG_OVERRIDE { return static_cast<int32>(queues_.size()); }
    IParamValueQueue* PLUGIN_API getParameterData(int32 index) SMTG_OVERRIDE {
        if (index < 0 || index >= static_cast<int32>(queues_.size())) return nullptr;
        return queues_[static_cast<size_t>(index)];
    }
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID& id, int32& index) SMTG_OVERRIDE {
        for (size_t i = 0; i < queues_.size(); ++i) {
            if (queues_[i]->getParameterId() == id) {
                index = static_cast<int32>(i);
                return queues_[i];
            }
        }
        auto* q = new ParamQueueHost(id);
        queues_.push_back(q);
        index = static_cast<int32>(queues_.size()) - 1;
        return q;
    }
private:
    std::vector<ParamQueueHost*> queues_;
};

class EventListHost final : public RefBase, public IEventList {
    DAW_REFCOUNT_FORWARD()
public:
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IEventList>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    int32 PLUGIN_API getEventCount() SMTG_OVERRIDE { return static_cast<int32>(events_.size()); }
    tresult PLUGIN_API getEvent(int32 index, Event& event) SMTG_OVERRIDE {
        if (index < 0 || index >= static_cast<int32>(events_.size())) return kInvalidArgument;
        event = events_[static_cast<size_t>(index)];
        return kResultTrue;
    }
    void add(const Event& e) { events_.push_back(e); }
    tresult PLUGIN_API addEvent(Event& e) SMTG_OVERRIDE {
        events_.push_back(e);
        return kResultTrue;
    }
private:
    std::vector<Event> events_;
};

class ComponentHandlerHost final : public RefBase, public IComponentHandler {
public:
    DAW_REFCOUNT_FORWARD()
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IComponentHandler>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    tresult PLUGIN_API beginEdit(ParamID /*id*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue valueNormalized) SMTG_OVERRIDE {
        if (onPerform) onPerform(id, valueNormalized);
        return kResultTrue;
    }
    tresult PLUGIN_API endEdit(ParamID /*id*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API restartComponent(int32 /*flags*/) SMTG_OVERRIDE { return kResultTrue; }
    std::function<void(ParamID, double)> onPerform;
};

class PlugFrameHost final : public RefBase, public IPlugFrame {
public:
    DAW_REFCOUNT_FORWARD()
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (auto r = qi<IPlugFrame>(_iid, obj, this); r == kResultTrue) return r;
        return RefBase::queryInterface(_iid, obj);
    }
    tresult PLUGIN_API resizeView(IPlugView* /*view*/, ViewRect* newSize) SMTG_OVERRIDE {
        if (onResize && newSize) onResize(newSize->right - newSize->left, newSize->bottom - newSize->top);
        return kResultTrue;
    }
    std::function<void(int, int)> onResize;
};

using GetFactoryProc = IPluginFactory* (PLUGIN_API*)();

} // namespace

struct Vst3PluginInstance::Impl {
    HMODULE module = nullptr;
    IPluginFactory* factory = nullptr;
    IComponent* component = nullptr;
    IAudioProcessor* processor = nullptr;
    IEditController* controller = nullptr;
    IConnectionPoint* compConn = nullptr;
    IConnectionPoint* ctrlConn = nullptr;
    HostApplication* hostApp = nullptr;
    ComponentHandlerHost* handler = nullptr;
    PlugFrameHost* frame = nullptr;
    IPlugView* view = nullptr;
    bool processingStarted = false;
    bool componentActive = false;
};

Vst3PluginInstance::Vst3PluginInstance() = default;

Vst3PluginInstance::~Vst3PluginInstance() { destroy(); }

void Vst3PluginInstance::destroy() {
    closeEditor();
    if (!impl_) return;
    Impl* im = impl_;
    impl_ = nullptr;
    if (im->processor && im->processingStarted) im->processor->setProcessing(false);
    if (im->component && im->componentActive) im->component->setActive(false);
    if (im->compConn && im->ctrlConn) {
        im->ctrlConn->disconnect(im->compConn);
        im->compConn->disconnect(im->ctrlConn);
    }
    safeRelease(im->ctrlConn);
    safeRelease(im->compConn);
    if (im->controller) im->controller->terminate();
    if (im->component) im->component->terminate();
    safeRelease(im->controller);
    safeRelease(im->processor);
    safeRelease(im->component);
    safeRelease(im->handler);
    safeRelease(im->frame);
    safeRelease(im->hostApp);
    // factory es un singleton del módulo: no se libera.
    if (im->module) FreeLibrary(im->module);
    delete im;
    processor_ = component_ = controller_ = editorView_ = nullptr;
}

bool Vst3PluginInstance::load(const std::string& path, const std::string& classIdHex, int sampleRate, int maxFrames,
                              const std::vector<std::pair<uint32_t, double>>& paramsToApply,
                              const std::string& stateBase64,
                              PluginInfo& infoOut, std::string& error) {
    destroy();
    impl_ = new Impl();
    Impl* im = impl_;
    info_ = PluginInfo{};
    info_.path = path;
    info_.format = "vst3";
    info_.loadError.clear();
    sampleRate_ = sampleRate;
    maxFrames_ = std::max(1, maxFrames);
    {
        std::lock_guard<std::mutex> lk(pendingParamsMutex_);
        pendingParams_.clear();
    }
    auto fail = [&](const std::string& msg) {
        error = msg;
        info_.loadError = msg;
        destroy();
        return false;
    };

    im->module = LoadLibraryW(widen(path).c_str());
    if (!im->module)
        return fail("LoadLibrary falló para " + path + " (GetLastError=" + std::to_string(GetLastError()) + ")");
    auto getFactory = reinterpret_cast<GetFactoryProc>(reinterpret_cast<void*>(GetProcAddress(im->module, "GetPluginFactory")));
    if (!getFactory) return fail("el módulo no exporta GetPluginFactory: " + path);
    im->factory = getFactory();
    if (!im->factory) return fail("GetPluginFactory devolvió null: " + path);
    if (IPluginFactory3* f3 = nullptr; SUCCEEDED(im->factory->queryInterface(getTUID<IPluginFactory3>(), reinterpret_cast<void**>(&f3))) && f3)
        f3->release();

    // Localizar la clase pedida (o la primera Audio Module).
    unsigned char wanted[16] = {};
    bool hasWanted = !classIdHex.empty();
    if (hasWanted && !hexToTuid(classIdHex, wanted)) return fail("classId hex inválido: " + classIdHex);
    int32_t classIndex = -1;
    PClassInfo2 chosen{};
    bool found = false;
    int32_t count = im->factory->countClasses();
    for (int32_t i = 0; i < count; ++i) {
        PClassInfo2 ci{};
        bool ok = false;
        if (IPluginFactory3* f3 = nullptr; SUCCEEDED(im->factory->queryInterface(getTUID<IPluginFactory3>(), reinterpret_cast<void**>(&f3))) && f3) {
            ok = f3->getClassInfo2(i, &ci) == kResultTrue;
            f3->release();
        }
        if (!ok) {
            PClassInfo legacy{};
            if (im->factory->getClassInfo(i, &legacy) != kResultTrue) continue;
            std::memset(&ci, 0, sizeof(ci));
            std::memcpy(ci.cid, legacy.cid, 16);
            std::strncpy(ci.category, legacy.category, sizeof(ci.category) - 1);
            std::strncpy(ci.name, legacy.name, sizeof(ci.name) - 1);
            ok = true;
        }
        if (!ok) continue;
        if (std::strcmp(ci.category, "Audio Module Class") != 0) continue;
        if (hasWanted && std::memcmp(ci.cid, wanted, 16) != 0) continue;
        chosen = ci;
        classIndex = i;
        found = true;
        break;
    }
    if (!found) return fail("sin clase Audio Module adecuada en " + path);
    (void)classIndex;
    info_.classId = tuidToHex(chosen.cid);
    info_.pluginId = info_.classId;
    info_.name = chosen.name;
    info_.vendor = chosen.vendor[0] ? chosen.vendor : "desconocido";
    info_.version = chosen.version;
    info_.description = chosen.subCategories;
    info_.isInstrument = std::strstr(chosen.subCategories, "Instrument") != nullptr;

    void* compObj = nullptr;
    int32_t hr = im->factory->createInstance(reinterpret_cast<FIDString>(chosen.cid),
                                             reinterpret_cast<FIDString>(getTUID<IComponent>()), &compObj);
    if (hr != kResultTrue || !compObj) return fail("createInstance(IComponent) falló: " + hrText(hr));
    im->component = static_cast<IComponent*>(compObj);
    component_ = im->component;
    void* procObj = nullptr;
    hr = im->component->queryInterface(getTUID<IAudioProcessor>(), &procObj);
    if (hr != kResultTrue || !procObj) return fail("el componente no expone IAudioProcessor: " + hrText(hr));
    im->processor = static_cast<IAudioProcessor*>(procObj);
    processor_ = im->processor;

    // Controlador.
    {
        TUID ctrlCid{};
        if (im->component->getControllerClassId(ctrlCid) == kResultTrue) {
            void* ctrlObj = nullptr;
            hr = im->factory->createInstance(reinterpret_cast<FIDString>(ctrlCid),
                                             reinterpret_cast<FIDString>(getTUID<IEditController>()), &ctrlObj);
            if (hr == kResultTrue && ctrlObj) {
                im->controller = static_cast<IEditController*>(ctrlObj);
                controller_ = im->controller;
            }
        }
    }

    im->hostApp = new HostApplication();
    im->handler = new ComponentHandlerHost();
    im->handler->onPerform = [this](ParamID id, double v) {
        // May be invoked by plugin/UI threads; try_lock keeps RT callbacks safe.
        std::unique_lock<std::mutex> lk(pendingParamsMutex_, std::try_to_lock);
        if (lk.owns_lock()) pendingParams_.push_back({id, v});
    };
    if (im->component->initialize(static_cast<FUnknown*>(static_cast<IHostApplication*>(im->hostApp))) != kResultTrue)
        return fail("IComponent::initialize falló");
    if (im->controller) {
        im->controller->setComponentHandler(im->handler);
        if (im->controller->initialize(static_cast<FUnknown*>(static_cast<IHostApplication*>(im->hostApp))) != kResultTrue)
            return fail("IEditController::initialize falló");
        // Conexión componente<->controlador.
        void* cc = nullptr;
        void* xc = nullptr;
        if (im->component->queryInterface(getTUID<IConnectionPoint>(), &cc) == kResultTrue && cc)
            im->compConn = static_cast<IConnectionPoint*>(cc);
        if (im->controller->queryInterface(getTUID<IConnectionPoint>(), &xc) == kResultTrue && xc)
            im->ctrlConn = static_cast<IConnectionPoint*>(xc);
        if (im->compConn && im->ctrlConn) {
            im->compConn->connect(im->ctrlConn);
            im->ctrlConn->connect(im->compConn);
        }
    }

    // Estado guardado (componente + controlador).
    if (!stateBase64.empty()) {
        std::vector<unsigned char> raw;
        if (!base64Decode(stateBase64, raw) || raw.size() < 4) return fail("pluginStateBase64 ilegible");
        uint32_t compLen = static_cast<uint32_t>(raw[0]) | (raw[1] << 8) | (raw[2] << 16) | (raw[3] << 24);
        if (4ull + compLen > raw.size()) return fail("pluginStateBase64 truncado");
        MemoryStreamHost compStream;
        compStream.setBytes(std::vector<unsigned char>(raw.begin() + 4, raw.begin() + 4 + compLen));
        im->component->setState(&compStream);
        if (im->controller) {
            MemoryStreamHost ctrlStream;
            ctrlStream.setBytes(std::vector<unsigned char>(raw.begin() + 4 + compLen, raw.end()));
            im->controller->setState(&ctrlStream);
        }
    }

    // Buses: recoger arreglos actuales, reactivar tal cual y activar buses.
    std::vector<SpeakerArrangement> inArr, outArr;
    {
        int32_t nIn = im->component->getBusCount(kAudio, kInput);
        int32_t nOut = im->component->getBusCount(kAudio, kOutput);
        for (int32_t i = 0; i < nIn; ++i) {
            SpeakerArrangement a = SpeakerArr::kEmpty;
            im->processor->getBusArrangement(kInput, i, a);
            inArr.push_back(a);
        }
        for (int32_t i = 0; i < nOut; ++i) {
            SpeakerArrangement a = SpeakerArr::kEmpty;
            im->processor->getBusArrangement(kOutput, i, a);
            outArr.push_back(a);
        }
        if (!inArr.empty() || !outArr.empty())
            im->processor->setBusArrangements(inArr.empty() ? nullptr : inArr.data(), static_cast<int32>(inArr.size()),
                                              outArr.empty() ? nullptr : outArr.data(), static_cast<int32>(outArr.size()));
        for (int32_t i = 0; i < nIn; ++i) im->component->activateBus(kAudio, kInput, i, true);
        for (int32_t i = 0; i < nOut; ++i) im->component->activateBus(kAudio, kOutput, i, true);
        info_.inputPorts = nIn;
        info_.outputPorts = nOut;
        BusInfo bi{};
        if (nIn > 0 && im->component->getBusInfo(kAudio, kInput, 0, bi) == kResultTrue) info_.inputChannels = bi.channelCount;
        if (nOut > 0 && im->component->getBusInfo(kAudio, kOutput, 0, bi) == kResultTrue) info_.outputChannels = bi.channelCount;
        if (info_.isInstrument) { /* se confirma abajo con buses reales */ }
        if (nIn == 0) info_.isInstrument = true;
    }
    inChannels_ = info_.inputChannels;
    outChannels_ = info_.outputChannels;
    if (info_.outputPorts == 0 || outChannels_ <= 0) return fail("el plugin no declara salida de audio utilizable");

    if (im->component->setActive(true) != kResultTrue) return fail("IComponent::setActive falló");
    im->componentActive = true;

    ProcessSetup setup{};
    setup.processMode = kRealtime;
    setup.symbolicSampleSize = kSample32;
    setup.maxSamplesPerBlock = static_cast<int32>(maxFrames_);
    setup.sampleRate = sampleRate;
    if (im->processor->canProcessSampleSize(kSample32) != kResultTrue)
        return fail("el plugin no acepta float32");
    if (im->processor->setupProcessing(setup) != kResultTrue) return fail("setupProcessing falló");

    // Parámetros.
    if (im->controller) {
        int32_t pc = im->controller->getParameterCount();
        for (int32_t i = 0; i < pc; ++i) {
            ParameterInfo pi{};
            if (im->controller->getParameterInfo(i, pi) != kResultTrue) continue;
            PluginParamInfo pp;
            pp.id = static_cast<uint32_t>(pi.id);
            // title es wchar (TChar): a UTF-8 básico (ASCII habitual en títulos).
            std::string title;
            for (int k = 0; pi.title[k] && k < 127; ++k) {
                wchar_t wc = pi.title[k];
                title.push_back(wc < 128 ? static_cast<char>(wc) : '?');
            }
            pp.name = title;
            pp.minValue = 0.0;
            pp.maxValue = 1.0;
            pp.defaultValue = pi.defaultNormalizedValue;
            pp.currentValue = im->controller->getParamNormalized(pi.id);
            pp.automatable = (pi.flags & ParameterInfo::kCanAutomate) != 0;
            pp.stepCount = pi.stepCount;
            info_.params.push_back(pp);
        }
    }
    for (const auto& kv : paramsToApply) {
        if (im->controller) im->controller->setParamNormalized(static_cast<ParamID>(kv.first), kv.second);
        {
            std::lock_guard<std::mutex> lk(pendingParamsMutex_);
            pendingParams_.push_back(kv);
        }
    }
    // Editor disponible sin abrir (solo consulta).
    if (im->controller) {
        if (IPlugView* v = im->controller->createView("editor")) {
            info_.hasEditor = true;
            v->release();
        }
    }
    info_.latencySamples = static_cast<int64_t>(im->processor->getLatencySamples());

    {
        int32_t hr = im->processor->setProcessing(true);
        // kNotImplemented es habitual en plugins sencillos que no lo
        // sobreescriben: se tolera (no es un fallo de carga).
        if (hr != kResultTrue && hr != kNotImplemented) return fail("setProcessing falló: " + hrText(hr));
    }
    im->processingStarted = true;

    inScratch_.assign(static_cast<size_t>(maxFrames_) * 8, 0.0f);
    outScratch_.assign(static_cast<size_t>(maxFrames_) * 8, 0.0f);
    infoOut = info_;
    return true;
}

bool Vst3PluginInstance::processInternal(const float* inInterleaved, float* outInterleaved, int frames,
                                         const std::vector<PluginNoteEvent>& noteEvents,
                                         const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                                         double ppqPositionQuarters, double tempoBpm, int timeSigNum, int timeSigDen,
                                         std::string& error) {
    if (!impl_ || !impl_->processor) { error = "instancia VST3 no cargada"; return false; }
    Impl* im = impl_;
    frames = std::min(frames, maxFrames_);
    if (frames < 0) frames = 0;

    const int32_t nIn = im->component->getBusCount(kAudio, kInput);
    const int32_t nOut = im->component->getBusCount(kAudio, kOutput);

    std::fill(inScratch_.begin(), inScratch_.end(), 0.0f);
    std::fill(outScratch_.begin(), outScratch_.end(), 0.0f);
    if (inInterleaved && inChannels_ > 0) {
        for (int f = 0; f < frames; ++f)
            for (int c = 0; c < std::min(inChannels_, 8); ++c)
                inScratch_[static_cast<size_t>(f) * 8 + c] =
                    inInterleaved[static_cast<size_t>(f) * static_cast<size_t>(std::max(1, inChannels_)) + c];
    }

    std::vector<AudioBusBuffers> inBufs(static_cast<size_t>(std::max(0, nIn)));
    std::vector<AudioBusBuffers> outBufs(static_cast<size_t>(std::max(0, nOut)));
    for (int32_t b = 0; b < nIn; ++b) {
        int32_t chn = (b == 0) ? inChannels_ : 0;
        inBufs[static_cast<size_t>(b)].numChannels = chn;
        inBufs[static_cast<size_t>(b)].silenceFlags = 0;
        inBufs[static_cast<size_t>(b)].channelBuffers32 = nullptr;
        if (b == 0 && chn > 0) {
            // Punteros por canal dentro del scratch (stride 8).
            // Se materializan en un vector auxiliar estable durante process().
        }
    }
    // Buffers por canal estables durante la llamada.
    std::vector<float*> inChPtrs[8];
    std::vector<float*> outChPtrs[8];
    for (int32_t b = 0; b < nIn && b < 8; ++b) {
        int32_t chn = (b == 0) ? inChannels_ : 0;
        inChPtrs[b].assign(static_cast<size_t>(std::max(0, chn)), nullptr);
        for (int32_t c = 0; c < chn; ++c) {
            // Canal como buffer contiguo: se usa un scratch dedicado por canal
            // copiado abajo para b==0; para el resto, silencio.
            inChPtrs[b][static_cast<size_t>(c)] = inScratch_.data() + static_cast<size_t>(c) * static_cast<size_t>(maxFrames_);
        }
        inBufs[static_cast<size_t>(b)].channelBuffers32 = inChPtrs[b].empty() ? nullptr : inChPtrs[b].data();
    }
    if (nIn > 0 && inChannels_ > 0) {
        // Desempaquetar entrada a planos contiguos por canal.
        for (int f = 0; f < frames; ++f)
            for (int c = 0; c < std::min(inChannels_, 8); ++c)
                inScratch_[static_cast<size_t>(c) * static_cast<size_t>(maxFrames_) + f] =
                    inScratch_[static_cast<size_t>(f) * 8 + c];
    }
    for (int32_t b = 0; b < nOut; ++b) {
        int32_t chn = (b == 0) ? outChannels_ : 0;
        outBufs[static_cast<size_t>(b)].numChannels = chn;
        outBufs[static_cast<size_t>(b)].silenceFlags = 0;
        outBufs[static_cast<size_t>(b)].channelBuffers32 = nullptr;
        if (b == 0 && chn > 0) {
            outChPtrs[b].assign(static_cast<size_t>(chn), nullptr);
            for (int32_t c = 0; c < chn; ++c)
                outChPtrs[b][static_cast<size_t>(c)] = outScratch_.data() + static_cast<size_t>(c) * static_cast<size_t>(maxFrames_);
            outBufs[static_cast<size_t>(b)].channelBuffers32 = outChPtrs[b].data();
        }
    }

    // Parámetros: pendientes + eventos del bloque a offset 0.
    ParamChangesHost inChanges;
    {
        std::vector<std::pair<uint32_t, double>> pendingCopy;
        {
            // Audio thread: try_lock only, never block RT; pending changes stay queued.
            std::unique_lock<std::mutex> lk(pendingParamsMutex_, std::try_to_lock);
            if (lk.owns_lock()) pendingCopy.swap(pendingParams_);
        }
        std::vector<std::pair<uint32_t, double>> all = pendingCopy;
        for (const auto& kv : paramEventsNormalized) all.push_back(kv);
        for (const auto& kv : all) {
            int32_t idx = 0;
            if (auto* q = inChanges.addParameterData(static_cast<ParamID>(kv.first), idx))
                q->addPoint(0, kv.second, idx);
        }
    }
    ParamChangesHost outChanges;
    EventListHost inEvents;
    {
        std::vector<PluginNoteEvent> evs = noteEvents;
        std::stable_sort(evs.begin(), evs.end(),
                         [](const PluginNoteEvent& a, const PluginNoteEvent& b) { return a.offset < b.offset; });
        for (const auto& e : evs) {
            Event ev{};
            ev.busIndex = 0;
            ev.sampleOffset = static_cast<int32>(std::min<uint32_t>(e.offset, static_cast<uint32_t>(std::max(0, frames - 1))));
            ev.ppqPosition = ppqPositionQuarters + (sampleRate_ > 0 ? static_cast<double>(ev.sampleOffset) / sampleRate_ * 2.0 : 0);
            if (e.noteOn) {
                ev.type = Event::kNoteOnEvent;
                ev.noteOn.channel = 0;
                ev.noteOn.pitch = static_cast<int16>(std::max(0, std::min(127, e.pitch)));
                ev.noteOn.velocity = static_cast<float>(e.velocity);
                ev.noteOn.length = 0;
                ev.noteOn.tuning = 0;
                ev.noteOn.noteId = static_cast<int16>(e.noteId);
            } else {
                ev.type = Event::kNoteOffEvent;
                ev.noteOff.channel = 0;
                ev.noteOff.pitch = static_cast<int16>(std::max(0, std::min(127, e.pitch)));
                ev.noteOff.velocity = 0;
                ev.noteOff.noteId = static_cast<int16>(e.noteId);
            }
            ev.flags = Event::kIsLive;
            inEvents.add(ev);
        }
    }
    EventListHost outEvents;

    ProcessContext ctx{};
    ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid |
                ProcessContext::kTimeSigValid | ProcessContext::kProjectTimeMusicValid;
    ctx.sampleRate = sampleRate_;
    ctx.tempo = tempoBpm;
    ctx.timeSigNumerator = timeSigNum;
    ctx.timeSigDenominator = timeSigDen;
    ctx.projectTimeMusic = ppqPositionQuarters;
    ctx.projectTimeSamples = static_cast<TSamples>(ppqPositionQuarters * sampleRate_ * 0.5);

    ProcessData data{};
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = frames;
    data.numInputs = nIn;
    data.numOutputs = nOut;
    data.inputs = inBufs.empty() ? nullptr : inBufs.data();
    data.outputs = outBufs.empty() ? nullptr : outBufs.data();
    data.inputParameterChanges = &inChanges;
    data.outputParameterChanges = &outChanges;
    data.inputEvents = &inEvents;
    data.outputEvents = &outEvents;
    data.processContext = &ctx;

    int32_t hr = im->processor->process(data);
    if (hr != kResultTrue) {
        error = "IAudioProcessor::process falló: " + hrText(hr);
        return false;
    }
    if (outInterleaved && outChannels_ > 0) {
        for (int f = 0; f < frames; ++f) {
            float l = outScratch_[static_cast<size_t>(f)];
            float r = outChannels_ >= 2 ? outScratch_[static_cast<size_t>(maxFrames_) + f] : l;
            if (outChannels_ >= 2) {
                // plano 0 en [0..maxFrames), plano 1 en [maxFrames_..)
                l = outScratch_[static_cast<size_t>(0) * static_cast<size_t>(maxFrames_) + f];
            }
            outInterleaved[static_cast<size_t>(f) * 2] = l;
            outInterleaved[static_cast<size_t>(f) * 2 + 1] = r;
        }
    }
    return true;
}

bool Vst3PluginInstance::processStereo(float* outInterleaved2, int frames,
                                       const std::vector<PluginNoteEvent>& noteEvents,
                                       const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                                       double ppqPositionQuarters, std::string& error,
                                       double tempoBpm, int timeSigNum, int timeSigDen) {
    return processInternal(nullptr, outInterleaved2, frames, noteEvents, paramEventsNormalized, ppqPositionQuarters, tempoBpm, timeSigNum, timeSigDen, error);
}

bool Vst3PluginInstance::processEffect(const float* inInterleaved, float* outInterleaved, int frames,
                                       const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                                       double ppqPositionQuarters, std::string& error,
                                       double tempoBpm, int timeSigNum, int timeSigDen) {
    std::vector<PluginNoteEvent> none;
    return processInternal(inInterleaved, outInterleaved, frames, none, paramEventsNormalized, ppqPositionQuarters, tempoBpm, timeSigNum, timeSigDen, error);
}

void Vst3PluginInstance::allNotesOff(const std::vector<int>& pitches) {
    if (!loaded() || pitches.empty()) return;
    std::vector<float> tmp(128, 0.0f);
    std::vector<PluginNoteEvent> offs;
    for (int p : pitches) {
        PluginNoteEvent e;
        e.offset = 0; e.noteOn = false; e.pitch = p;
        offs.push_back(e);
    }
    std::string err;
    processStereo(tmp.data(), 64, offs, {}, 0.0, err);
}

void Vst3PluginInstance::setParamNormalized(uint32_t paramId, double value) {
    {
        std::lock_guard<std::mutex> lk(pendingParamsMutex_);
        pendingParams_.push_back({paramId, value});
    }
    if (impl_ && impl_->controller) impl_->controller->setParamNormalized(static_cast<ParamID>(paramId), value);
}

bool Vst3PluginInstance::getStateBase64(std::string& outBase64, std::string& error) {
    if (!impl_ || !impl_->component) { error = "instancia VST3 no cargada"; return false; }
    MemoryStreamHost compStream, ctrlStream;
    if (impl_->component->getState(&compStream) != kResultTrue) { error = "IComponent::getState falló"; return false; }
    if (impl_->controller) {
        int32_t hrCtrl = impl_->controller->getState(&ctrlStream);
        if (hrCtrl != kResultTrue && hrCtrl != kNotImplemented) {
            error = "IEditController::getState falló";
            return false;
        }
    }
    std::vector<unsigned char> raw;
    uint32_t len = static_cast<uint32_t>(compStream.bytes().size());
    raw.push_back(static_cast<unsigned char>(len));
    raw.push_back(static_cast<unsigned char>(len >> 8));
    raw.push_back(static_cast<unsigned char>(len >> 16));
    raw.push_back(static_cast<unsigned char>(len >> 24));
    raw.insert(raw.end(), compStream.bytes().begin(), compStream.bytes().end());
    raw.insert(raw.end(), ctrlStream.bytes().begin(), ctrlStream.bytes().end());
    outBase64 = base64Encode(raw);
    return true;
}

bool Vst3PluginInstance::openEditor(void* parentHwnd, std::string& error) {
    if (!impl_ || !impl_->controller) { error = "sin controlador para el editor"; return false; }
    if (editorView_) return true;
    Impl* im = impl_;
    IPlugView* view = im->controller->createView("editor");
    if (!view) { error = "el plugin no proporciona editor"; return false; }
    if (!im->frame) im->frame = new PlugFrameHost();
    im->frame->onResize = [this](int w, int h) { editorSize_ = {w, h}; };
    view->setFrame(im->frame);
    ViewRect rect{};
    if (view->getSize(&rect) == kResultTrue) editorSize_ = {rect.right - rect.left, rect.bottom - rect.top};
    void* parent = parentHwnd;
    if (!parent) {
        static std::once_flag flag;
        std::call_once(flag, []() {
            WNDCLASSA wc{};
            wc.lpfnWndProc = DefWindowProcA;
            wc.hInstance = reinterpret_cast<HINSTANCE>(GetModuleHandleA(nullptr));
            wc.lpszClassName = "DawPluginEditorHost";
            RegisterClassA(&wc);
        });
        HWND top = CreateWindowExA(0, "DawPluginEditorHost", info_.name.empty() ? "Plugin" : info_.name.c_str(),
                                   WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                   std::max(220, editorSize_.first + 16), std::max(150, editorSize_.second + 39),
                                   nullptr, nullptr, reinterpret_cast<HINSTANCE>(GetModuleHandleA(nullptr)), nullptr);
        if (!top) {
            view->release();
            error = "no se pudo crear la ventana del editor";
            return false;
        }
        ownedEditorWindow_ = top;
        parent = top;
        ShowWindow(top, SW_SHOW);
    }
    if (view->attached(parent, kPlatformTypeHWND) != kResultTrue) {
        if (ownedEditorWindow_) { DestroyWindow(static_cast<HWND>(ownedEditorWindow_)); ownedEditorWindow_ = nullptr; }
        view->release();
        error = "IPlugView::attached falló";
        return false;
    }
    im->view = view;
    editorView_ = view;
    return true;
}

void Vst3PluginInstance::closeEditor() {
    if (impl_ && impl_->view) {
        impl_->view->removed();
        impl_->view->release();
        impl_->view = nullptr;
    }
    editorView_ = nullptr;
    if (ownedEditorWindow_) {
        DestroyWindow(static_cast<HWND>(ownedEditorWindow_));
        ownedEditorWindow_ = nullptr;
    }
}

std::vector<PluginInfo> scanVst3ClassesInProcess(const std::string& path, std::string& error) {
    std::vector<PluginInfo> out;
    HMODULE mod = LoadLibraryW(widen(path).c_str());
    if (!mod) { error = "LoadLibrary falló (" + std::to_string(GetLastError()) + ")"; return out; }
    auto getFactory = reinterpret_cast<GetFactoryProc>(reinterpret_cast<void*>(GetProcAddress(mod, "GetPluginFactory")));
    if (!getFactory) { error = "sin GetPluginFactory"; FreeLibrary(mod); return out; }
    IPluginFactory* factory = getFactory();
    if (!factory) { error = "factory null"; FreeLibrary(mod); return out; }
    struct ClassRow { std::string classId; std::string name; };
    std::vector<ClassRow> rows;
    int32_t count = factory->countClasses();
    for (int32_t i = 0; i < count; ++i) {
        PClassInfo2 ci{};
        bool ok = false;
        if (IPluginFactory3* f3 = nullptr; SUCCEEDED(factory->queryInterface(getTUID<IPluginFactory3>(), reinterpret_cast<void**>(&f3))) && f3) {
            ok = f3->getClassInfo2(i, &ci) == kResultTrue;
            f3->release();
        }
        if (!ok) {
            PClassInfo legacy{};
            if (factory->getClassInfo(i, &legacy) != kResultTrue) continue;
            std::memset(&ci, 0, sizeof(ci));
            std::memcpy(ci.cid, legacy.cid, 16);
            std::strncpy(ci.category, legacy.category, sizeof(ci.category) - 1);
            std::strncpy(ci.name, legacy.name, sizeof(ci.name) - 1);
            ok = true;
        }
        if (!ok || std::strcmp(ci.category, "Audio Module Class") != 0) continue;
        rows.push_back(ClassRow{tuidToHex(ci.cid), ci.name});
    }
    FreeLibrary(mod);
    for (const auto& row : rows) {
        PluginInfo info;
        std::string err;
        Vst3PluginInstance inst;
        if (inst.load(path, row.classId, 48000, 512, {}, "", info, err)) {
            out.push_back(info);
        } else {
            PluginInfo bad;
            bad.path = path;
            bad.format = "vst3";
            bad.classId = row.classId;
            bad.name = row.name;
            bad.loadError = err;
            out.push_back(std::move(bad));
        }
    }
    return out;
}

bool scanVst3Plugin(const std::string& path, const std::string& classIdHex, PluginInfo& infoOut, std::string& error) {
    Vst3PluginInstance inst;
    return inst.load(path, classIdHex, 48000, 512, {}, "", infoOut, error);
}

std::vector<PluginInfo> scanVst3Classes(const std::string& path, std::string& error) {
    // Aislamiento (Fase 4): el descubrimiento instancia código de terceros
    // en un proceso daw.exe hijo; un crash allí no tumba al anfitrión.
    std::string dawExe = worker::siblingDawExe();
    if (dawExe.empty()) return scanVst3ClassesInProcess(path, error);
    auto rr = worker::runCapture({dawExe, "plugin-scan-worker", path}, 20000);
    std::vector<PluginInfo> out;
    if (!rr.spawned) {
        error = "no se pudo lanzar el worker de escaneo";
        return out;
    }
    if (rr.timedOut) {
        error = "scan worker timeout (20 s)";
        return out;
    }
    size_t brace = rr.output.find_first_of("[{");
    if (brace == std::string::npos) {
        error = "scan worker sin salida (exit=" + std::to_string(rr.exitCode) + ")";
        return out;
    }
    auto parsed = json::parse(rr.output.substr(brace));
    if (!parsed.value) {
        error = "scan worker: JSON ilegible";
        return out;
    }
    if (parsed.value->isObject()) {
        if (const json::Value* ev = parsed.value->find("error"))
            error = ev->isString() ? ev->asString() : "scan worker error";
        return out;
    }
    if (!parsed.value->isArray()) {
        error = "scan worker: JSON inesperado";
        return out;
    }
    for (const auto& item : parsed.value->asArray()) {
        PluginInfo info;
        if (worker::pluginInfoFromJson(item, info)) out.push_back(std::move(info));
    }
    if (out.empty() && rr.exitCode != 0)
        error = "scan worker termino con codigo " + std::to_string(rr.exitCode);
    return out;
}

std::string base64Encode(const std::vector<unsigned char>& data) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        int rem = static_cast<int>(data.size() - i);
        if (rem > 1) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (rem > 2) v |= data[i + 2];
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(rem > 1 ? tbl[(v >> 6) & 63] : '=');
        out.push_back(rem > 2 ? tbl[v & 63] : '=');
    }
    return out;
}

bool base64Decode(const std::string& text, std::vector<unsigned char>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    int acc = 0, nbits = 0;
    for (char c : text) {
        if (c == '=') break;
        int v = val(c);
        if (v < 0) {
            if (c == '\n' || c == '\r' || c == ' ') continue;
            return false;
        }
        acc = (acc << 6) | v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            out.push_back(static_cast<unsigned char>((acc >> nbits) & 0xFF));
        }
    }
    return true;
}

} // namespace daw::plugins
