#pragma once
// Host CLAP mínimo pero real (Fase 3): carga de .clap, descriptor, audio-ports,
// params y process con eventos de nota. Sin aislamiento por proceso todavía
// (Fase 9): un crash del plugin tumba el proceso anfitrión — limitación
// documentada, no se promete lo contrario.
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct clap_plugin;
struct clap_host;
struct clap_plugin_entry;
typedef struct HINSTANCE__* HINSTANCE;

namespace daw::plugins {

struct PluginParamInfo {
    uint32_t id = 0;
    std::string name;
    double minValue = 0.0;
    double maxValue = 1.0;
    double defaultValue = 0.0;
    double currentValue = 0.0;
    bool automatable = false;
    int32_t stepCount = 0; // VST3: pasos discretos (0 = continuo)
};

struct PluginInfo {
    std::string path;
    std::string format; // clap | vst3
    std::string pluginId;
    std::string name;
    std::string vendor;
    std::string version;
    std::string description;
    std::vector<std::string> features;
    int inputPorts = 0;
    int outputPorts = 0;
    int inputChannels = 0;
    int outputChannels = 0;
    std::vector<PluginParamInfo> params;
    std::string classId; // hex32 (VST3) / id CLAP
    int64_t latencySamples = 0;
    bool hasEditor = false;
    bool isInstrument = false;
    std::string loadError; // vacío = cargable verificado
};

struct PluginNoteEvent {
    uint32_t offset = 0; // dentro del bloque
    bool noteOn = true;
    int pitch = 60;
    double velocity = 0.8; // 0..1
    int32_t noteId = -1;
};

class ClapPluginInstance {
public:
    ClapPluginInstance();
    ~ClapPluginInstance();
    ClapPluginInstance(const ClapPluginInstance&) = delete;
    ClapPluginInstance& operator=(const ClapPluginInstance&) = delete;

    // Carga y activa una instancia. paramsToApply: (id, valor) ya validados.
    bool load(const std::string& path, int sampleRate, int maxFrames,
              const std::vector<std::pair<uint32_t, double>>& paramsToApply,
              PluginInfo& infoOut, std::string& error);
    // Procesa un bloque a estéreo interleaved (salida del plugin; resto silencio).
    bool processStereo(float* outInterleaved, int frames,
                       const std::vector<PluginNoteEvent>& events, std::string& error);
    // Como efecto: procesa la entrada dada.
    bool processEffect(const float* inInterleaved, float* outInterleaved, int frames,
                       const std::vector<PluginNoteEvent>& events, std::string& error);
    void setParam(uint32_t paramId, double realValue);
    void allNotesOff();
    const PluginInfo& info() const { return info_; }
    bool loaded() const { return plugin_ != nullptr; }

private:
    bool processCommon(const float* inInterleaved, float* outInterleaved, int frames,
                       const std::vector<PluginNoteEvent>& events, std::string& error);
    void destroy();
    const clap_plugin* plugin_ = nullptr;
    const clap_plugin_entry* entry_ = nullptr;
    void* module_ = nullptr;
    clap_host* host_ = nullptr;
    PluginInfo info_;
    int sampleRate_ = 0;
    int maxFrames_ = 0;
    int inChannels_ = 0;
    int outChannels_ = 0;
    std::vector<float> inScratch_;
    std::vector<float> outScratch_;
    std::vector<float*> inChannelPtrs_;
    std::vector<float*> outChannelPtrs_;
    std::mutex pendingParamsMutex_;
    std::vector<std::pair<uint32_t, double>> pendingParams_; // se envían como eventos en el primer process
    int64_t steadyTime_ = 0;
    int nextNoteId_ = 1;
};

// Solo lectura de metadatos (crea e inicializa una instancia efímera sin activar).
bool scanClapPlugin(const std::string& path, PluginInfo& infoOut, std::string& error);
bool scanClapPluginInProcess(const std::string& path, PluginInfo& infoOut, std::string& error);

} // namespace daw::plugins
