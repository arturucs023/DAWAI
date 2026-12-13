// Plugin VST3 de prueba (fixture Fase 3): instrumento senoidal con editor
// Win32 propio + efecto con latencia declarada de 256 muestras. Solo sirve
// para verificar el host; no es un producto musical.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "base/source/fobject.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstnoteexpression.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "public.sdk/source/vst/vstparameters.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const FUID kSineFxUID(0x1A2B3C41, 0x11112222, 0x33334444, 0x55556677);
const FUID kSineCtrlUID(0x1A2B3C42, 0x11112222, 0x33334444, 0x55556677);
const FUID kLatencyFxUID(0x1A2B3C43, 0x11112222, 0x33334444, 0x55556677);
const FUID kLatencyCtrlUID(0x1A2B3C44, 0x11112222, 0x33334444, 0x55556677);

// Serializa un FUID a TUID con el layout canónico del SDK (COM_COMPATIBLE).
void uidToTuid(const FUID& uid, void* out16) {
    std::memcpy(out16, uid.toTUID(), 16);
}
bool uidMatches(const FUID& uid, const void* bytes16) {
    return FUID::fromTUID(reinterpret_cast<const Steinberg::char8*>(bytes16)) == uid;
}

// Lee eventos de parametros usando la API correcta de dos pasos.
double readParamValue(IParameterChanges* changes, ParamID id, double fallback) {
    if (!changes) return fallback;
    int32 count = changes->getParameterCount();
    for (int32 i = 0; i < count; ++i) {
        IParamValueQueue* queue = changes->getParameterData(i);
        if (!queue || queue->getParameterId() != id) continue;
        int32 pc = queue->getPointCount();
        if (pc > 0) {
            int32 time = 0;
            ParamValue v = 0;
            queue->getPoint(pc - 1, time, v);
            return v;
        }
    }
    return fallback;
}

class TestView;

class SineEffect final : public AudioEffect {
public:
    SineEffect() {
        setControllerClass(kSineCtrlUID);
        addEventInput(STR("Notes"), 1);
        addAudioOutput(STR("Out"), SpeakerArr::kStereo);
    }
    tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE {
        AudioEffect::initialize(context);
        return kResultTrue;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                          SpeakerArrangement* outputs, int32 numOuts) SMTG_OVERRIDE {
        if (numOuts == 1 && outputs[0] == SpeakerArr::kStereo) return kResultTrue;
        return kResultFalse;
    }
    uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return 0; }
    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE {
        sampleRate_ = setup.sampleRate;
        return AudioEffect::setupProcessing(setup);
    }
    tresult PLUGIN_API setProcessing(TBool /*state*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE {
        return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE {
        gain_ = readParamValue(data.inputParameterChanges, 0, gain_);
        if (data.inputEvents) {
            int32 n = data.inputEvents->getEventCount();
            for (int32 i = 0; i < n; ++i) {
                Event ev{};
                if (data.inputEvents->getEvent(i, ev) != kResultTrue) continue;
                if (ev.type == Event::kNoteOnEvent) {
                    freq_ = 440.0 * std::pow(2.0, (ev.noteOn.pitch - 69) / 12.0);
                    ampTarget_ = gain_ * ev.noteOn.velocity;
                    active_ = true;
                } else if (ev.type == Event::kNoteOffEvent) {
                    active_ = false;
                    ampTarget_ = 0.0;
                }
            }
        }
        if (data.outputs && data.numOutputs > 0 && data.outputs[0].numChannels >= 2) {
            float* outL = data.outputs[0].channelBuffers32[0];
            float* outR = data.outputs[0].channelBuffers32[1];
            double dt = sampleRate_ > 0 ? 1.0 / sampleRate_ : 1.0 / 48000.0;
            for (int32 f = 0; f < data.numSamples; ++f) {
                double goal = active_ ? ampTarget_ : 0.0;
                amp_ += (goal - amp_) * 0.05;
                double s = std::sin(2.0 * 3.14159265358979323846 * phase_) * amp_;
                phase_ += freq_ * dt;
                if (phase_ >= 1.0) phase_ -= std::floor(phase_);
                outL[f] = static_cast<float>(s);
                outR[f] = static_cast<float>(s);
            }
        }
        return kResultTrue;
    }
    tresult PLUGIN_API getState(IBStream* stream) SMTG_OVERRIDE {
        int32 magic = 0xDA57;
        double g = gain_;
        stream->write(&magic, sizeof(magic), nullptr);
        stream->write(&g, sizeof(g), nullptr);
        return kResultTrue;
    }
    tresult PLUGIN_API setState(IBStream* stream) SMTG_OVERRIDE {
        int32 magic = 0;
        double g = 0.8;
        stream->read(&magic, sizeof(magic), nullptr);
        stream->read(&g, sizeof(g), nullptr);
        if (magic == 0xDA57) gain_ = g;
        return kResultTrue;
    }
private:
    double sampleRate_ = 48000;
    double gain_ = 0.8;
    double freq_ = 440.0;
    double amp_ = 0.0;
    double ampTarget_ = 0.0;
    double phase_ = 0.0;
    bool active_ = false;
};

class LatencyEffect final : public AudioEffect {
public:
    static constexpr int64_t kLatency = 256;
    LatencyEffect() {
        setControllerClass(kLatencyCtrlUID);
        addAudioInput(STR("In"), SpeakerArr::kStereo);
        addAudioOutput(STR("Out"), SpeakerArr::kStereo);
    }
    tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE {
        AudioEffect::initialize(context);
        return kResultTrue;
    }
    uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return static_cast<uint32>(kLatency); }
    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE {
        ring_.assign(static_cast<size_t>(kLatency) * 2, 0.0f);
        write_ = 0;
        return AudioEffect::setupProcessing(setup);
    }
    tresult PLUGIN_API setProcessing(TBool /*state*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE {
        return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE {
        gain_ = readParamValue(data.inputParameterChanges, 0, gain_);
        if (data.inputParameterChanges) {
            // Los cambios del controlador llegan también como eventos de
            // parametro si el host los envia; readParamValue ya los aplico.
        }
        if (data.inputParameterChanges) {
            // Aplicar el valor actual del controlador si el host lo sincroniza
            // via setState/getState; aqui basta el evento anterior.
        }
        if (data.inputs && data.outputs && data.numInputs > 0 && data.numOutputs > 0 &&
            data.inputs[0].numChannels >= 2 && data.outputs[0].numChannels >= 2) {
            const float* inL = data.inputs[0].channelBuffers32[0];
            const float* inR = data.inputs[0].channelBuffers32[1];
            float* outL = data.outputs[0].channelBuffers32[0];
            float* outR = data.outputs[0].channelBuffers32[1];
            if (ring_.empty()) ring_.assign(static_cast<size_t>(kLatency) * 2, 0.0f);
            for (int32 f = 0; f < data.numSamples; ++f) {
                float dL = ring_[write_ * 2] * static_cast<float>(gain_);
                float dR = ring_[write_ * 2 + 1] * static_cast<float>(gain_);
                ring_[write_ * 2] = inL[f];
                ring_[write_ * 2 + 1] = inR[f];
                write_ = (write_ + 1) % static_cast<size_t>(kLatency);
                outL[f] = dL;
                outR[f] = dR;
            }
        }
        return kResultTrue;
    }
    tresult PLUGIN_API getState(IBStream* stream) SMTG_OVERRIDE {
        int32 magic = 0xDA58;
        double g = gain_;
        stream->write(&magic, sizeof(magic), nullptr);
        stream->write(&g, sizeof(g), nullptr);
        return kResultTrue;
    }
    tresult PLUGIN_API setState(IBStream* stream) SMTG_OVERRIDE {
        int32 magic = 0;
        double g = 0.8;
        stream->read(&magic, sizeof(magic), nullptr);
        stream->read(&g, sizeof(g), nullptr);
        if (magic == 0xDA58) gain_ = g;
        return kResultTrue;
    }
private:
    double gain_ = 0.8;
    std::vector<float> ring_;
    size_t write_ = 0;
};

// ---------------- Editor (ventana Win32 propia del plugin) ----------------
class TestView final : public FObject, public IPlugView {
    REFCOUNT_METHODS(FObject)
public:
    explicit TestView(EditControllerEx1* controller) : controller_(controller) {}
    ~TestView() override {
        if (hwnd_) DestroyWindow(hwnd_);
    }
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (std::memcmp(_iid, Steinberg::getTUID<IPlugView>(), 16) == 0) {
            *obj = static_cast<IPlugView*>(this);
            Steinberg::FObject::addRef();
            return kResultTrue;
        }
        return FObject::queryInterface(_iid, obj);
    }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) SMTG_OVERRIDE {
        return (type && std::strcmp(type, kPlatformTypeHWND) == 0) ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API attached(void* parent, FIDString type) SMTG_OVERRIDE {
        if (!parent || !type || std::strcmp(type, kPlatformTypeHWND) != 0) return kResultFalse;
        ensureClass();
        hwnd_ = CreateWindowExA(0, "DawVstTestEditor", nullptr, WS_CHILD | WS_VISIBLE,
                                0, 0, 220, 130, reinterpret_cast<HWND>(parent), nullptr,
                                reinterpret_cast<HINSTANCE>(GetModuleHandleA(nullptr)), this);
        if (!hwnd_) return kResultFalse;
        SetWindowLongPtrA(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        if (frame_) {
            ViewRect r{0, 0, 220, 130};
            frame_->resizeView(this, &r);
        }
        return kResultTrue;
    }
    tresult PLUGIN_API removed() SMTG_OVERRIDE {
        if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
        return kResultTrue;
    }
    tresult PLUGIN_API onWheel(float /*distance*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API onKeyDown(char16 /*code*/, int16 /*keyCode*/, int16 /*modifiers*/) SMTG_OVERRIDE { return kResultFalse; }
    tresult PLUGIN_API onKeyUp(char16 /*code*/, int16 /*keyCode*/, int16 /*modifiers*/) SMTG_OVERRIDE { return kResultFalse; }
    tresult PLUGIN_API getSize(ViewRect* size) SMTG_OVERRIDE {
        if (!size) return kInvalidArgument;
        size->left = 0; size->top = 0; size->right = 220; size->bottom = 130;
        return kResultTrue;
    }
    tresult PLUGIN_API onSize(ViewRect* newSize) SMTG_OVERRIDE {
        if (hwnd_ && newSize)
            MoveWindow(hwnd_, 0, 0, std::max(1, static_cast<int>(newSize->right - newSize->left)),
                       std::max(1, static_cast<int>(newSize->bottom - newSize->top)), TRUE);
        return kResultTrue;
    }
    tresult PLUGIN_API onFocus(TBool /*state*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API setFrame(IPlugFrame* frame) SMTG_OVERRIDE {
        frame_ = frame;
        return kResultTrue;
    }
    tresult PLUGIN_API canResize() SMTG_OVERRIDE { return kResultFalse; }
    tresult PLUGIN_API checkSizeConstraint(ViewRect* /*rect*/) SMTG_OVERRIDE { return kResultTrue; }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<TestView*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        if (!self) return DefWindowProcA(hwnd, msg, wp, lp);
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(30, 32, 40));
            FillRect(dc, &rc, bg);
            DeleteObject(bg);
            double v = self->controller_ ? self->controller_->getParamNormalized(0) : 0.0;
            int barH = static_cast<int>((rc.bottom - 40) * v);
            HBRUSH bar = CreateSolidBrush(RGB(80, 160, 255));
            RECT br{20, rc.bottom - 15 - barH, rc.right - 20, rc.bottom - 15};
            FillRect(dc, &br, bar);
            DeleteObject(bar);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(230, 230, 230));
            TextOutA(dc, 12, 8, "DAW Test - Gain (arrastra)", 27);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.2f", v);
            TextOutA(dc, 12, 26, buf, static_cast<int>(std::strlen(buf)));
            EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_LBUTTONDOWN) {
            self->dragging_ = true;
            SetCapture(hwnd);
            if (self->controller_) self->controller_->beginEdit(0);
            self->applyFromY(hwnd, HIWORD(lp));
            return 0;
        }
        if (msg == WM_MOUSEMOVE && self->dragging_) {
            self->applyFromY(hwnd, HIWORD(lp));
            return 0;
        }
        if (msg == WM_LBUTTONUP && self->dragging_) {
            self->dragging_ = false;
            ReleaseCapture();
            if (self->controller_) self->controller_->endEdit(0);
            return 0;
        }
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    void applyFromY(HWND hwnd, int y) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        double v = 1.0 - static_cast<double>(y) / std::max(1, static_cast<int>(rc.bottom));
        v = std::max(0.0, std::min(1.0, v));
        if (controller_) controller_->setParamNormalized(0, v);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
    static void ensureClass() {
        static std::once_flag flag;
        std::call_once(flag, []() {
            WNDCLASSA wc{};
            wc.lpfnWndProc = wndProc;
            wc.hInstance = reinterpret_cast<HINSTANCE>(GetModuleHandleA(nullptr));
            wc.lpszClassName = "DawVstTestEditor";
            RegisterClassA(&wc);
        });
    }
private:
    EditControllerEx1* controller_ = nullptr;
    IPlugFrame* frame_ = nullptr;
    HWND hwnd_ = nullptr;
    bool dragging_ = false;
};

class TestController final : public EditControllerEx1 {
public:
    tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE {
        EditControllerEx1::initialize(context);
        parameters.addParameter(new Parameter(STR("Gain"), 0, nullptr, 0.8, 0, ParameterInfo::kCanAutomate, 0));
        return kResultTrue;
    }
    IPlugView* PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
        if (name && std::strcmp(name, "editor") == 0) return new TestView(this);
        return nullptr;
    }
    tresult PLUGIN_API setParamNormalized(ParamID tag, ParamValue value) SMTG_OVERRIDE {
        return EditControllerEx1::setParamNormalized(tag, value);
    }
    tresult PLUGIN_API getState(IBStream* stream) SMTG_OVERRIDE {
        double v = getParamNormalized(0);
        return stream->write(&v, sizeof(v), nullptr);
    }
    tresult PLUGIN_API setState(IBStream* stream) SMTG_OVERRIDE {
        double v = 0.8;
        if (stream->read(&v, sizeof(v), nullptr) == kResultTrue) setParamNormalized(0, v);
        return kResultTrue;
    }
};

// ---------------- Factory manual ----------------
void copyStr(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    std::strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}
void copyWide(char16* dst, size_t cap, const char* src) {
    if (!dst) return;
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; ++i) dst[i] = static_cast<char16>(static_cast<unsigned char>(src[i]));
    dst[i] = 0;
}

class TestFactory final : public FObject, public IPluginFactory3 {
    REFCOUNT_METHODS(FObject)
public:
    tresult PLUGIN_API queryInterface(const TUID _iid, void** obj) SMTG_OVERRIDE {
        if (std::memcmp(_iid, Steinberg::getTUID<IPluginFactory3>(), 16) == 0 ||
            std::memcmp(_iid, Steinberg::getTUID<IPluginFactory2>(), 16) == 0 ||
            std::memcmp(_iid, Steinberg::getTUID<IPluginFactory>(), 16) == 0) {
            *obj = static_cast<IPluginFactory*>(this);
            Steinberg::FObject::addRef();
            return kResultTrue;
        }
        return FObject::queryInterface(_iid, obj);
    }
    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) SMTG_OVERRIDE {
        if (!info) return kInvalidArgument;
        copyStr(info->vendor, sizeof(info->vendor), "AI-Native DAW Tests");
        copyStr(info->url, sizeof(info->url), "https://example.invalid");
        copyStr(info->email, sizeof(info->email), "test@example.invalid");
        info->flags = PFactoryInfo::kUnicode;
        return kResultTrue;
    }
    int32 PLUGIN_API countClasses() SMTG_OVERRIDE { return 4; }
    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) SMTG_OVERRIDE {
        PClassInfo2 full{};
        tresult r = getClassInfo2(index, &full);
        if (r != kResultTrue || !info) return r;
        std::memcpy(info->cid, full.cid, sizeof(info->cid));
        info->cardinality = full.cardinality;
        std::memcpy(info->category, full.category, sizeof(info->category));
        std::memcpy(info->name, full.name, sizeof(info->name));
        return kResultTrue;
    }
    tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) SMTG_OVERRIDE {
        if (!info) return kInvalidArgument;
        struct Row { const FUID* uid; const char* category; const char* name; const char* sub; const FUID* subclass; };
        static const Row rows[4] = {
            {&kSineFxUID, "Audio Module Class", "DAW Test Sine", "Instrument", &kSineCtrlUID},
            {&kSineCtrlUID, "Component Controller Class", "DAW Test Sine Controller", "", nullptr},
            {&kLatencyFxUID, "Audio Module Class", "DAW Test Latency", "Fx", &kLatencyCtrlUID},
            {&kLatencyCtrlUID, "Component Controller Class", "DAW Test Latency Controller", "", nullptr},
        };
        if (index < 0 || index >= 4) return kInvalidArgument;
        std::memset(info, 0, sizeof(*info));
        uidToTuid(*rows[index].uid, info->cid);
        info->cardinality = PClassInfo::kManyInstances;
        copyStr(info->category, sizeof(info->category), rows[index].category);
        copyStr(info->name, sizeof(info->name), rows[index].name);
        copyStr(info->subCategories, sizeof(info->subCategories), rows[index].sub);
        copyStr(info->vendor, sizeof(info->vendor), "AI-Native DAW Tests");
        copyStr(info->version, sizeof(info->version), "1.0.0");
        (void)rows[index].subclass; // el enlace al controlador va en el componente (setControllerClass)
        return kResultTrue;
    }
    tresult PLUGIN_API getClassInfoUnicode(int32 index, PClassInfoW* info) SMTG_OVERRIDE {
        PClassInfo2 full{};
        tresult r = getClassInfo2(index, &full);
        if (r != kResultTrue || !info) return r;
        std::memcpy(info->cid, full.cid, sizeof(info->cid));
        info->cardinality = full.cardinality;
        std::memcpy(info->category, full.category, sizeof(info->category));
        copyWide(info->name, PClassInfo::kNameSize, full.name);
        return kResultTrue;
    }
    tresult PLUGIN_API setHostContext(FUnknown* /*context*/) SMTG_OVERRIDE { return kResultTrue; }
    tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) SMTG_OVERRIDE {
        if (!cid || !iid || !obj) return kInvalidArgument;
        *obj = nullptr;
        if (uidMatches(kSineFxUID, cid)) {
            auto* p = new SineEffect();
            tresult r = p->queryInterface(iid, obj);
            p->release();
            return r;
        }
        if (uidMatches(kLatencyFxUID, cid)) {
            auto* p = new LatencyEffect();
            tresult r = p->queryInterface(iid, obj);
            p->release();
            return r;
        }
        if (uidMatches(kSineCtrlUID, cid) || uidMatches(kLatencyCtrlUID, cid)) {
            auto* p = new TestController();
            tresult r = p->queryInterface(iid, obj);
            p->release();
            return r;
        }
        return kResultFalse;
    }
private:
    static const FUID kManyInstancesDummy;
};
const FUID TestFactory::kManyInstancesDummy(0, 0, 0, 0);

} // namespace

SMTG_EXPORT_SYMBOL Steinberg::IPluginFactory* PLUGIN_API GetPluginFactory() {
    static TestFactory factory;
    return &factory;
}
