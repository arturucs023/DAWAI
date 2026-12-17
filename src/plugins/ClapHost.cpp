#include "plugins/ClapHost.hpp"
#include "plugins/WorkerProcess.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <clap/clap.h>
#include <algorithm>
#include <cstring>

namespace daw::plugins {
namespace {

const void* CLAP_ABI hostGetExtension(const clap_host_t* /*host*/, const char* /*id*/) { return nullptr; }
void CLAP_ABI hostRequestRestart(const clap_host_t* /*host*/) {}
void CLAP_ABI hostRequestProcess(const clap_host_t* /*host*/) {}
void CLAP_ABI hostRequestCallback(const clap_host_t* /*host*/) {}

struct EventListCtx {
    std::vector<clap_event_param_value_t> params;
    std::vector<clap_event_note_t> notes;
    std::vector<const clap_event_header_t*> ordered;
};
uint32_t CLAP_ABI eventListSize(const clap_input_events_t* list) {
    return static_cast<uint32_t>(reinterpret_cast<const EventListCtx*>(list->ctx)->ordered.size());
}
const clap_event_header_t* CLAP_ABI eventListGet(const clap_input_events_t* list, uint32_t index) {
    const auto* ctx = reinterpret_cast<const EventListCtx*>(list->ctx);
    if (index >= ctx->ordered.size()) return nullptr;
    return ctx->ordered[index];
}
bool CLAP_ABI outEventListTryPush(const clap_output_events_t* /*list*/,
                                  const clap_event_header_t* /*event*/) {
    return false; // el plugin de test no emite eventos; se descartan
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(0, len - 1)), L'\0');
    if (len > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
    return w;
}

void fillInfoFromDescriptor(const clap_plugin_descriptor_t* desc, PluginInfo& info) {
    if (!desc) return;
    info.pluginId = desc->id ? desc->id : "";
    info.name = desc->name ? desc->name : "";
    info.vendor = desc->vendor ? desc->vendor : "";
    info.version = desc->version ? desc->version : "";
    info.description = desc->description ? desc->description : "";
    if (desc->features) {
        for (int i = 0; desc->features[i]; ++i) info.features.push_back(desc->features[i]);
    }
}

} // namespace

ClapPluginInstance::ClapPluginInstance() = default;
ClapPluginInstance::~ClapPluginInstance() { destroy(); }

void ClapPluginInstance::destroy() {
    if (plugin_) {
        // Orden inverso de activación (tolerante: ni activate ni start pueden
        // haberse llamado en el caso escaneo).
        if (plugin_->stop_processing) plugin_->stop_processing(plugin_);
        if (plugin_->deactivate) plugin_->deactivate(plugin_);
        if (plugin_->destroy) plugin_->destroy(plugin_);
        plugin_ = nullptr;
    }
    if (entry_) {
        if (entry_->deinit) entry_->deinit();
        entry_ = nullptr;
    }
    if (host_) { delete host_; host_ = nullptr; }
    if (module_) { FreeLibrary(reinterpret_cast<HMODULE>(module_)); module_ = nullptr; }
}

bool ClapPluginInstance::load(const std::string& path, int sampleRate, int maxFrames,
                              const std::vector<std::pair<uint32_t, double>>& paramsToApply,
                              PluginInfo& infoOut, std::string& error) {
    destroy();
    info_ = PluginInfo{};
    info_.path = path;
    sampleRate_ = sampleRate;
    maxFrames_ = std::max(1, maxFrames);

    HMODULE mod = LoadLibraryW(widen(path).c_str());
    if (!mod) {
        error = "LoadLibrary falló para " + path + " (GetLastError=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    module_ = mod;
    auto getEntry = reinterpret_cast<const clap_plugin_entry_t* (*)()>(
        reinterpret_cast<void*>(GetProcAddress(mod, "clap_entry")));
    if (!getEntry) {
        // El símbolo clap_entry es un objeto exportado, no una función.
        auto* sym = reinterpret_cast<const clap_plugin_entry_t*>(GetProcAddress(mod, "clap_entry"));
        if (!sym || !sym->get_factory) {
            error = "el módulo no exporta clap_entry válido: " + path;
            destroy();
            return false;
        }
        entry_ = sym;
    } else {
        // OJO: clap_entry estándar es una variable, no función: si GetProcAddress
        // devolvió la dirección del objeto, úsala directamente.
        entry_ = reinterpret_cast<const clap_plugin_entry_t*>(getEntry);
    }
    if (!entry_ || !entry_->get_factory) {
        error = "clap_entry sin get_factory: " + path;
        destroy();
        return false;
    }
    if (!clap_version_is_compatible(entry_->clap_version)) {
        // Compatible en la práctica si major==1 (1.x): clap_version_is_compatible
        // exige major igual y minor del host >= plugin... se acepta también major 1.
        if (!(entry_->clap_version.major == 1)) {
            error = "versión CLAP del plugin no compatible (major=" +
                    std::to_string(entry_->clap_version.major) + ")";
            destroy();
            return false;
        }
    }
    if (entry_->init && !entry_->init(path.c_str())) {
        error = "clap_entry.init() devolvió false: " + path;
        destroy();
        return false;
    }
    const auto* factory = reinterpret_cast<const clap_plugin_factory_t*>(
        entry_->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (!factory || !factory->create_plugin || factory->get_plugin_count(factory) == 0) {
        error = "sin factory CLAP o sin plugins en el módulo: " + path;
        destroy();
        return false;
    }
    const clap_plugin_descriptor_t* desc = factory->get_plugin_descriptor(factory, 0);
    if (!desc || !desc->id) {
        error = "descriptor CLAP vacío: " + path;
        destroy();
        return false;
    }
    fillInfoFromDescriptor(desc, info_);

    host_ = new clap_host_t{};
    host_->clap_version = CLAP_VERSION;
    host_->host_data = this;
    host_->get_extension = hostGetExtension;
    host_->request_restart = hostRequestRestart;
    host_->request_process = hostRequestProcess;
    host_->request_callback = hostRequestCallback;

    const clap_plugin_t* plugin = factory->create_plugin(factory, host_, desc->id);
    if (!plugin) {
        error = "create_plugin devolvió null: " + path;
        destroy();
        return false;
    }
    plugin_ = plugin;

    if (!plugin_->init || !plugin_->init(plugin_)) {
        error = "plugin->init devolvió false: " + path;
        destroy();
        return false;
    }

    // Audio ports (ext/clap.audio-ports).
    int inPorts = 0, outPorts = 0, inCh = 0, outCh = 0;
    if (const auto* ports = reinterpret_cast<const clap_plugin_audio_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS))) {
        inPorts = static_cast<int>(ports->count(plugin_, true));
        outPorts = static_cast<int>(ports->count(plugin_, false));
        clap_audio_port_info_t pi{};
        if (inPorts > 0 && ports->get(plugin_, 0, true, &pi)) inCh = static_cast<int>(pi.channel_count);
        if (outPorts > 0 && ports->get(plugin_, 0, false, &pi)) outCh = static_cast<int>(pi.channel_count);
    }
    info_.inputPorts = inPorts;
    info_.outputPorts = outPorts;
    info_.inputChannels = inCh;
    info_.outputChannels = outCh;
    inChannels_ = inCh;
    outChannels_ = outCh;
    if (outPorts == 0) {
        error = "el plugin no declara puertos de salida de audio: " + path;
        destroy();
        return false;
    }
    if (const auto* lat = reinterpret_cast<const clap_plugin_latency_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_LATENCY))) {
        info_.latencySamples = static_cast<int64_t>(lat->get(plugin_));
    }
    info_.isInstrument = inPorts == 0;

    inScratch_.assign(static_cast<size_t>(std::max(1, inCh)) * static_cast<size_t>(maxFrames_), 0.0f);
    outScratch_.assign(static_cast<size_t>(std::max(1, outCh)) * static_cast<size_t>(maxFrames_), 0.0f);
    inChannelPtrs_.assign(static_cast<size_t>(std::max(1, inCh)), nullptr);
    outChannelPtrs_.assign(static_cast<size_t>(std::max(1, outCh)), nullptr);
    for (int c = 0; c < inCh; ++c)
        inChannelPtrs_[static_cast<size_t>(c)] = inScratch_.data() + static_cast<size_t>(c) * static_cast<size_t>(maxFrames_);
    for (int c = 0; c < outCh; ++c)
        outChannelPtrs_[static_cast<size_t>(c)] = outScratch_.data() + static_cast<size_t>(c) * static_cast<size_t>(maxFrames_);

    // Param info (antes de activar; los valores se leen/aplican tras activar).
    if (const auto* params = reinterpret_cast<const clap_plugin_params_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_PARAMS))) {
        uint32_t n = params->count(plugin_);
        for (uint32_t i = 0; i < n; ++i) {
            clap_param_info_t pi{};
            if (!params->get_info(plugin_, i, &pi)) continue;
            PluginParamInfo pp;
            pp.id = pi.id;
            pp.name = pi.name ? pi.name : "";
            pp.minValue = pi.min_value;
            pp.maxValue = pi.max_value;
            pp.defaultValue = pi.default_value;
            pp.automatable = (pi.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0;
            double cur = pi.default_value;
            params->get_value(plugin_, pi.id, &cur);
            pp.currentValue = cur;
            info_.params.push_back(pp);
        }
    }

    if (!plugin_->activate || !plugin_->activate(plugin_, static_cast<double>(sampleRate_),
                                                 static_cast<uint32_t>(maxFrames_),
                                                 static_cast<uint32_t>(maxFrames_))) {
        error = "plugin->activate devolvió false: " + path;
        destroy();
        return false;
    }
    // CLAP 1.2: los parámetros se fijan con eventos PARAM_VALUE en process()
    // (no hay set_value). Se encolan para el primer bloque.
    pendingParams_ = paramsToApply; // load/setup before activation (single thread)
    if (plugin_->start_processing && !plugin_->start_processing(plugin_)) {
        error = "plugin->start_processing devolvió false: " + path;
        destroy();
        return false;
    }
    infoOut = info_;
    return true;
}

void ClapPluginInstance::setParam(uint32_t paramId, double realValue) {
    std::lock_guard<std::mutex> lk(pendingParamsMutex_);
    pendingParams_.push_back({paramId, realValue});
}

bool ClapPluginInstance::processStereo(float* outInterleaved, int frames,
                                       const std::vector<PluginNoteEvent>& events, std::string& error) {
    return processCommon(nullptr, outInterleaved, frames, events, error);
}

bool ClapPluginInstance::processEffect(const float* inInterleaved, float* outInterleaved, int frames,
                                       const std::vector<PluginNoteEvent>& events, std::string& error) {
    return processCommon(inInterleaved, outInterleaved, frames, events, error);
}

bool ClapPluginInstance::processCommon(const float* inInterleaved, float* outInterleaved, int frames,
                                       const std::vector<PluginNoteEvent>& events, std::string& error) {
    if (!plugin_ || !plugin_->process) { error = "instancia CLAP no cargada"; return false; }
    frames = std::min(frames, maxFrames_);
    if (frames < 0) frames = 0;
    std::fill(outScratch_.begin(), outScratch_.end(), 0.0f);
    std::fill(inScratch_.begin(), inScratch_.end(), 0.0f);
    if (inInterleaved && inChannels_ > 0) {
        for (int f = 0; f < frames; ++f)
            for (int c = 0; c < inChannels_; ++c)
                inScratch_[static_cast<size_t>(c) * static_cast<size_t>(maxFrames_) + f] =
                    inInterleaved[static_cast<size_t>(f) * static_cast<size_t>(inChannels_) + c];
    }

    std::vector<std::pair<uint32_t, double>> pendingCopy;
    {
        // Audio thread: try_lock only, never block RT; queue stays for next block.
        std::unique_lock<std::mutex> lk(pendingParamsMutex_, std::try_to_lock);
        if (lk.owns_lock()) pendingCopy.swap(pendingParams_);
    }
    EventListCtx ctx;
    ctx.params.reserve(pendingCopy.size());
    for (const auto& kv : pendingCopy) {
        clap_event_param_value_t pv{};
        pv.header.type = CLAP_EVENT_PARAM_VALUE;
        pv.header.flags = 0;
        pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        pv.header.time = 0;
        pv.param_id = static_cast<clap_id>(kv.first);
        pv.cookie = nullptr;
        pv.note_id = -1;
        pv.port_index = -1;
        pv.channel = -1;
        pv.key = -1;
        pv.value = kv.second;
        ctx.params.push_back(pv);
    }
    ctx.notes.reserve(events.size());
    for (const auto& e : events) {
        clap_event_note_t n{};
        n.header.type = e.noteOn ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
        n.header.flags = 0;
        n.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        n.header.time = e.offset;
        n.note_id = e.noteOn ? nextNoteId_++ : -1;
        n.port_index = -1;
        n.channel = 0;
        n.key = static_cast<int16_t>(std::max(0, std::min(127, e.pitch)));
        n.velocity = e.noteOn ? std::max(0.0, std::min(1.0, e.velocity)) : 0.0;
        ctx.notes.push_back(n);
    }
    ctx.ordered.reserve(ctx.params.size() + ctx.notes.size());
    for (const auto& pv : ctx.params) ctx.ordered.push_back(&pv.header);
    for (const auto& n : ctx.notes) ctx.ordered.push_back(&n.header);
    std::stable_sort(ctx.ordered.begin(), ctx.ordered.end(),
                     [](const clap_event_header_t* a, const clap_event_header_t* b) { return a->time < b->time; });
    clap_input_events_t inEvents{};
    inEvents.ctx = &ctx;
    inEvents.size = eventListSize;
    inEvents.get = eventListGet;
    clap_output_events_t outEvents{};
    outEvents.ctx = nullptr;
    outEvents.try_push = outEventListTryPush;

    clap_audio_buffer_t inBuf{};
    inBuf.data32 = inChannels_ > 0 ? inChannelPtrs_.data() : nullptr;
    inBuf.channel_count = static_cast<uint32_t>(std::max(0, inChannels_));
    inBuf.latency = 0;
    inBuf.constant_mask = 0;
    clap_audio_buffer_t outBuf{};
    outBuf.data32 = outChannels_ > 0 ? outChannelPtrs_.data() : nullptr;
    outBuf.channel_count = static_cast<uint32_t>(std::max(0, outChannels_));
    outBuf.latency = 0;
    outBuf.constant_mask = 0;

    clap_process_t proc{};
    proc.steady_time = steadyTime_;
    proc.frames_count = static_cast<uint32_t>(frames);
    proc.transport = nullptr;
    proc.audio_inputs = &inBuf;
    proc.audio_inputs_count = info_.inputPorts > 0 ? 1u : 0u;
    proc.audio_outputs = &outBuf;
    proc.audio_outputs_count = 1u;
    proc.in_events = &inEvents;
    proc.out_events = &outEvents;

    clap_process_status status = plugin_->process(plugin_, &proc);
    steadyTime_ += frames;
    if (status == CLAP_PROCESS_ERROR) {
        error = "plugin->process devolvió CLAP_PROCESS_ERROR";
        return false;
    }
    // Deinterleave a estéreo.
    const float* ch0 = outChannels_ > 0 ? outChannelPtrs_[0] : nullptr;
    const float* ch1 = outChannels_ > 1 ? outChannelPtrs_[1] : ch0;
    for (int f = 0; f < frames; ++f) {
        float l = ch0 ? ch0[f] : 0.0f;
        float r = ch1 ? ch1[f] : l;
        outInterleaved[static_cast<size_t>(f) * 2] = l;
        outInterleaved[static_cast<size_t>(f) * 2 + 1] = r;
    }
    return true;
}

void ClapPluginInstance::allNotesOff() {
    if (!plugin_) return;
    std::vector<float> tmp(64 * 2, 0.0f);
    std::vector<PluginNoteEvent> offs;
    // Apaga por pitch jungla: sin estado de notas activas aquí, el renderer
    // reenvía offs por nota conocida; este helper manda un bloque vacío.
    std::string err;
    processStereo(tmp.data(), 64, offs, err);
}

bool scanClapPluginInProcess(const std::string& path, PluginInfo& infoOut, std::string& error) {
    ClapPluginInstance inst;
    // Sin parámetros: load completo (activar es seguro) y destruir. Para un
    // escaneo masivo esto es más lento que solo descriptor, pero verifica que
    // el plugin realmente instancia — nada de resultados fingidos.
    return inst.load(path, 48000, 512, {}, infoOut, error);
}

bool scanClapPlugin(const std::string& path, PluginInfo& infoOut, std::string& error) {
    // Aislamiento (Fase 4): el escaneo corre en un proceso daw.exe hijo;
    // si no hay ejecutable hermano se recurre al escaneo en proceso.
    std::string dawExe = worker::siblingDawExe();
    if (dawExe.empty()) return scanClapPluginInProcess(path, infoOut, error);
    auto rr = worker::runCapture({dawExe, "plugin-scan-worker-clap", path}, 20000);
    if (!rr.spawned) { error = "no se pudo lanzar el worker de escaneo"; return false; }
    if (rr.timedOut) { error = "scan worker timeout (20 s)"; return false; }
    size_t brace = rr.output.find('{');
    if (brace == std::string::npos) {
        error = "scan worker sin salida (exit=" + std::to_string(rr.exitCode) + ")";
        return false;
    }
    auto parsed = json::parse(rr.output.substr(brace));
    if (!parsed.value || !parsed.value->isObject()) { error = "scan worker: JSON ilegible"; return false; }
    if (const json::Value* ev = parsed.value->find("error")) {
        error = ev->isString() ? ev->asString() : "scan worker error";
        return false;
    }
    return worker::pluginInfoFromJson(*parsed.value, infoOut);
}

} // namespace daw::plugins
