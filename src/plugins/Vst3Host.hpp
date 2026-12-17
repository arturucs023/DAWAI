#pragma once
// Host VST3 (Fase 3): carga por fábrica, ciclo de vida completo, audio
// (instrumento y efecto), parámetros normalizados, estado IBStream y editor
// nativo. Sin aislamiento por proceso todavía (limitación documentada).
#include "plugins/ClapHost.hpp" // PluginInfo, PluginParamInfo, PluginNoteEvent
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace daw::plugins {

class Vst3PluginInstance {
public:
    Vst3PluginInstance();
    ~Vst3PluginInstance();
    Vst3PluginInstance(const Vst3PluginInstance&) = delete;
    Vst3PluginInstance& operator=(const Vst3PluginInstance&) = delete;

    // classIdHex vacío = primera clase Audio Module del módulo.
    // paramsToApply: (paramId, valor normalizado 0..1).
    // stateBase64: formato propio [u32 compLen][comp][ctrl] (vacío = sin estado).
    bool load(const std::string& path, const std::string& classIdHex, int sampleRate, int maxFrames,
              const std::vector<std::pair<uint32_t, double>>& paramsToApply,
              const std::string& stateBase64,
              PluginInfo& infoOut, std::string& error);

    // Instrumento: entrada ignorada (silencio); eventos de nota incluidos.
    bool processStereo(float* outInterleaved2, int frames,
                       const std::vector<PluginNoteEvent>& noteEvents,
                       const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                       double ppqPositionQuarters,
                       std::string& error, double tempoBpm = 120.0, int timeSigNum = 4, int timeSigDen = 4);
    // Efecto: procesa la entrada dada.
    bool processEffect(const float* inInterleaved, float* outInterleaved, int frames,
                       const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                       double ppqPositionQuarters,
                       std::string& error, double tempoBpm = 120.0, int timeSigNum = 4, int timeSigDen = 4);

    void setParamNormalized(uint32_t paramId, double value); // desde control (cola al siguiente bloque)
    void allNotesOff(const std::vector<int>& pitches);
    bool getStateBase64(std::string& outBase64, std::string& error);
    int64_t latencySamples() const { return info_.latencySamples; }
    const PluginInfo& info() const { return info_; }
    bool loaded() const { return processor_ != nullptr; }

    bool openEditor(void* parentHwnd, std::string& error);
    void closeEditor();
    bool editorOpen() const { return editorView_ != nullptr; }
    std::pair<int, int> editorSize() const { return editorSize_; }

private:
    struct Impl;
    Impl* impl_ = nullptr;
    PluginInfo info_;
    void* processor_ = nullptr;
    void* component_ = nullptr;
    void* controller_ = nullptr;
    void* editorView_ = nullptr;
    void* ownedEditorWindow_ = nullptr; // ventana top-level creada si parentHwnd==null
    std::pair<int, int> editorSize_{0, 0};
    int sampleRate_ = 0;
    int maxFrames_ = 0;
    int inChannels_ = 0;
    int outChannels_ = 0;
    std::mutex pendingParamsMutex_;
    std::vector<std::pair<uint32_t, double>> pendingParams_;
    std::vector<float> inScratch_, outScratch_;
    std::vector<float*> inPtrs_, outPtrs_;
    bool processInternal(const float* inInterleaved, float* outInterleaved, int frames,
                         const std::vector<PluginNoteEvent>& noteEvents,
                         const std::vector<std::pair<uint32_t, double>>& paramEventsNormalized,
                         double ppqPositionQuarters, double tempoBpm, int timeSigNum, int timeSigDen,
                         std::string& error);
    void destroy();
};

// Escanea un módulo .vst3: una entrada por clase Audio Module (instanciando
// cada una para verificar carga, latencia, buses y parámetros).
std::vector<PluginInfo> scanVst3Classes(const std::string& path, std::string& error);
std::vector<PluginInfo> scanVst3ClassesInProcess(const std::string& path, std::string& error);
bool scanVst3Plugin(const std::string& path, const std::string& classIdHex,
                    PluginInfo& infoOut, std::string& error);

std::string base64Encode(const std::vector<unsigned char>& data);
bool base64Decode(const std::string& text, std::vector<unsigned char>& out);

} // namespace daw::plugins
