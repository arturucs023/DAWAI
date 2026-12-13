// Plugin CLAP mínimo de prueba (fixture de la Fase 3): genera un seno por
// nota activa con un parámetro gain. Sirve para verificar el host de punta a
// punta; no es un instrumento comercial.
#include <clap/clap.h>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace {

struct TestPlugin {
    const clap_plugin_t* plugin = nullptr;
    double sampleRate = 48000.0;
    double gain = 0.5;
    double phase = 0.0;
    double freq = 440.0;
    double amp = 0.0;      // amplitud actual (con ataque simple)
    double targetAmp = 0.0;
    bool active = false;
};

const char* kFeatures[] = {"instrument", nullptr};

clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    "com.ainativedaw.testsine",
    "Test Sine (DAW fixture)",
    "AI-Native DAW",
    "https://example.invalid",
    "",
    "",
    "1.0.0",
    "Seno por eventos de nota con parámetro gain. Fixture de pruebas del host.",
    kFeatures,
};

// ---- lifecycle
bool pluginInit(const clap_plugin_t* p) { (void)p; return true; }
void pluginDestroy(const clap_plugin_t* p) {
    delete static_cast<TestPlugin*>(p->plugin_data);
    delete const_cast<clap_plugin_t*>(p);
}
bool pluginActivate(const clap_plugin_t* p, double sampleRate, uint32_t, uint32_t) {
    auto* self = static_cast<TestPlugin*>(p->plugin_data);
    self->sampleRate = sampleRate;
    return true;
}
void pluginDeactivate(const clap_plugin_t* p) { (void)p; }
bool pluginStart(const clap_plugin_t* p) { (void)p; return true; }
void pluginStop(const clap_plugin_t* p) { (void)p; }

// ---- audio ports
uint32_t portsCount(const clap_plugin_t*, bool /*isInput*/) { return 1u; }
bool portsGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info) {
    if (index != 0) return false;
    info->id = 0;
    std::snprintf(info->name, sizeof(info->name), isInput ? "Entrada" : "Salida");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    return true;
}
clap_plugin_audio_ports_t kAudioPorts = {portsCount, portsGet};

// ---- note ports
uint32_t notePortsCount(const clap_plugin_t*, bool isInput) { return isInput ? 1u : 0u; }
bool notePortsGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_note_port_info_t* info) {
    if (!isInput || index != 0) return false;
    info->id = 0;
    std::snprintf(info->name, sizeof(info->name), "Notas");
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    return true;
}
clap_plugin_note_ports_t kNotePorts = {notePortsCount, notePortsGet};

// ---- params: gain (id 0, 0..1, def 0.5)
uint32_t paramsCount(const clap_plugin_t*) { return 1; }
bool paramsGetInfo(const clap_plugin_t*, uint32_t index, clap_param_info_t* info) {
    if (index != 0) return false;
    info->id = 0;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE;
    std::snprintf(info->name, sizeof(info->name), "Gain");
    std::snprintf(info->module, sizeof(info->module), "");
    info->min_value = 0.0;
    info->max_value = 1.0;
    info->default_value = 0.5;
    return true;
}
bool paramsGetValue(const clap_plugin_t* p, clap_id id, double* out) {
    if (id != 0) return false;
    *out = static_cast<TestPlugin*>(p->plugin_data)->gain;
    return true;
}
bool paramsValueToText(const clap_plugin_t* p, clap_id id, double value, char* buf, uint32_t cap) {
    (void)p; (void)id;
    std::snprintf(buf, cap, "%.3f", value);
    return true;
}
bool paramsTextToValue(const clap_plugin_t*, clap_id, const char* text, double* out) {
    *out = std::strtod(text, nullptr);
    return true;
}
void paramsFlush(const clap_plugin_t*, const clap_input_events_t*, const clap_output_events_t*) {}
clap_plugin_params_t kParams = {paramsCount, paramsGetInfo, paramsGetValue, paramsValueToText, paramsTextToValue, paramsFlush};

const void* pluginGetExtension(const clap_plugin_t*, const char* id) {
    if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0) return &kAudioPorts;
    if (std::strcmp(id, CLAP_EXT_NOTE_PORTS) == 0) return &kNotePorts;
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) return &kParams;
    return nullptr;
}
void pluginOnMainThread(const clap_plugin_t*) {}

// ---- process
clap_process_status pluginProcess(const clap_plugin_t* p, const clap_process_t* proc) {
    auto* self = static_cast<TestPlugin*>(p->plugin_data);
    if (proc->audio_outputs_count == 0) return CLAP_PROCESS_CONTINUE;
    clap_audio_buffer_t& out = const_cast<clap_audio_buffer_t&>(proc->audio_outputs[0]);
    if (!out.data32 || out.channel_count == 0) return CLAP_PROCESS_CONTINUE;
    // Eventos de entrada (notas): se aplican en su muestra.
    uint32_t evCount = proc->in_events ? proc->in_events->size(proc->in_events) : 0;
    const clap_event_header_t* evHeads[64];
    uint32_t evN = 0;
    for (uint32_t i = 0; i < evCount && evN < 64; ++i) {
        const auto* h = proc->in_events->get(proc->in_events, i);
        if (h) evHeads[evN++] = h;
    }
    uint32_t evIdx = 0;
    const double dt = 1.0 / self->sampleRate;
    for (uint32_t f = 0; f < proc->frames_count; ++f) {
        while (evIdx < evN && evHeads[evIdx]->time <= f) {
            const auto* h = evHeads[evIdx++];
            if (h->type == CLAP_EVENT_NOTE_ON) {
                const auto* n = reinterpret_cast<const clap_event_note_t*>(h);
                self->freq = 440.0 * std::pow(2.0, (n->key - 69) / 12.0);
                self->targetAmp = self->gain * n->velocity;
                self->active = true;
            } else if (h->type == CLAP_EVENT_NOTE_OFF || h->type == CLAP_EVENT_NOTE_END) {
                self->active = false;
                self->targetAmp = 0.0;
            } else if (h->type == CLAP_EVENT_PARAM_VALUE) {
                const auto* pv = reinterpret_cast<const clap_event_param_value_t*>(h);
                if (pv->param_id == 0) {
                    self->gain = std::max(0.0, std::min(1.0, pv->value));
                    if (self->active) self->targetAmp = self->gain;
                }
            }
        }
        // Ataque/release suaves (100 muestras).
        double goal = self->active ? self->targetAmp : 0.0;
        double diff = goal - self->amp;
        self->amp += diff * 0.01;
        double s = std::sin(2.0 * 3.14159265358979323846 * self->phase) * self->amp;
        self->phase += self->freq * dt;
        if (self->phase >= 1.0) self->phase -= std::floor(self->phase);
        // Paso de entrada (si el host la proporciona): entrada x gain + seno.
        float inSample = 0.0f;
        if (proc->audio_inputs_count > 0 && proc->audio_inputs[0].data32 && proc->audio_inputs[0].channel_count > 0)
            inSample = proc->audio_inputs[0].data32[0][f];
        float mixed = static_cast<float>(inSample * self->gain + s);
        for (uint32_t c = 0; c < out.channel_count && c < 2; ++c) {
            float v = mixed;
            if (c == 1 && proc->audio_inputs_count > 0 && proc->audio_inputs[0].data32 && proc->audio_inputs[0].channel_count > 1)
                v = static_cast<float>(proc->audio_inputs[0].data32[1][f] * self->gain + s);
            if (out.data32[c]) out.data32[c][f] = v;
        }
    }
    return CLAP_PROCESS_CONTINUE;
}

uint32_t factoryGetCount(const clap_plugin_factory_t*) { return 1; }
const clap_plugin_descriptor_t* factoryGetDesc(const clap_plugin_factory_t*, uint32_t) { return &kDescriptor; }
const clap_plugin_t* factoryCreate(const clap_plugin_factory_t*, const clap_host_t*, const char*) {
    // Una estructura plugin por instancia (como cualquier host real espera):
    // nada de singletons compartidos entre instancias vivas.
    auto* plugin = new clap_plugin_t{};
    auto* self = new TestPlugin();
    self->plugin = plugin;
    plugin->desc = &kDescriptor;
    plugin->plugin_data = self;
    plugin->init = pluginInit;
    plugin->destroy = pluginDestroy;
    plugin->activate = pluginActivate;
    plugin->deactivate = pluginDeactivate;
    plugin->start_processing = pluginStart;
    plugin->stop_processing = pluginStop;
    plugin->reset = nullptr;
    plugin->process = pluginProcess;
    plugin->get_extension = pluginGetExtension;
    plugin->on_main_thread = pluginOnMainThread;
    return plugin;
}
clap_plugin_factory_t kFactory = {factoryGetCount, factoryGetDesc, factoryCreate};

bool entryInit(const char*) { return true; }
void entryDeinit() {}
const void* entryGetFactory(const char* id) {
    if (std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) == 0) return &kFactory;
    return nullptr;
}

} // namespace

extern "C" __declspec(dllexport) const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION_INIT,
    entryInit,
    entryDeinit,
    entryGetFactory,
};
