#pragma once
// Tipos de puerto, parámetros universales, descriptores de nodo y Node Registry.
// Los descriptores son datos puros consultables por agentes; el JSON nunca
// registra ni carga código. El registro C++ es la única vía de extensión.
#include "graph/GraphTypes.hpp"
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace daw::graph {

inline constexpr int kDescriptorSchemaVersion = 1;

enum class PortDirection { Input, Output };
enum class SignalType { AudioMono, AudioStereo, AudioMulti, Midi, MusicalEvent, Gate, Trigger, Pitch, Control, Modulation };
enum class SignalRate { Audio, Control, Event };
enum class SignalScope { Global, PerVoice };
enum class Polarity { None, Unipolar, Bipolar };
enum class UnconnectedBehavior { Silence, Zero, Disabled, Error, DefaultValue };

std::string toString(PortDirection d);
std::string toString(SignalType t);
std::string toString(SignalRate r);
std::string toString(SignalScope s);
std::string toString(Polarity p);
std::string toString(UnconnectedBehavior b);
SignalType parseSignalTypeOrAudioStereo(const std::string& s);
PortDirection parsePortDirectionOrInput(const std::string& s);

bool isAudioSignal(SignalType t);
bool isDiscreteSignal(SignalType t);
int audioChannelCount(SignalType t, int declaredChannels);
// Ancho de buffer float (audio: canales; control/mod/pitch: 1; eventos: 0).
int signalWidth(SignalType t, int declaredChannels);

struct PortDescriptor {
    std::string id;
    std::string name;
    PortDirection direction = PortDirection::Input;
    SignalType type = SignalType::AudioStereo;
    int channels = 2; // AudioMono=1, AudioStereo=2, AudioMulti>=2, resto=0
    std::string unit;
    double minValue = 0.0;
    double maxValue = 0.0;
    Polarity polarity = Polarity::Bipolar;
    SignalRate rate = SignalRate::Audio;
    SignalScope scope = SignalScope::Global;
    int updateDivisor = 1; // 1 = por muestra/bloque; >1 reservado para subcontrol
    bool multiConnection = false;
    double defaultValue = 0.0;
    UnconnectedBehavior unconnected = UnconnectedBehavior::Silence;
    // Función semántica; p.ej. "sidechain" en un puerto de audio. No cambia el
    // tipo ni autoriza conversiones implícitas.
    std::string semantic;
    bool sidechain() const { return semantic == "sidechain"; }
};

enum class PortCompatibility { Compatible, IncompatibleType, IncompatibleChannels };
PortCompatibility checkPortCompatibility(const PortDescriptor& outPort, const PortDescriptor& inPort);

struct EnumOption {
    std::string value;
    std::string label;
};

struct ParamDescriptor {
    std::string id;
    std::string name;
    GraphParamType type = GraphParamType::Float;
    std::string unit;
    double minValue = 0.0;
    double maxValue = 1.0;
    ParamValue defaultValue = 0.0;
    double step = 0.0;
    ParamScale scale = ParamScale::Linear;
    std::vector<EnumOption> enumValues;
    bool automatable = false;
    bool modulable = false;
    bool requiresRecompile = false;
    double modulationDepth = 0.0; // unidades reales sumadas por modulación [-1,1]
    double smoothingMs = 0.0;
    std::string description; // efecto funcional sobre el audio/control
};

double clampParamReal(const ParamDescriptor& d, double real);
double paramNormalize(const ParamDescriptor& d, double real);
double paramDenormalize(const ParamDescriptor& d, double normalized);
bool paramValueToReal(const ParamDescriptor& d, const ParamValue& v, double& outReal);
ParamValue paramValueFromReal(const ParamDescriptor& d, double real);
bool validateParamValue(const ParamDescriptor& d, const ParamValue& v, GraphError& outError);
ParamValue defaultParamValue(const ParamDescriptor& d);

json::Value portDescriptorToJson(const PortDescriptor& p);
json::Value paramDescriptorToJson(const ParamDescriptor& p);

struct NodeDescriptor {
    std::string typeId;
    int version = 1;
    std::string name;
    std::string category;
    std::string description;
    std::vector<PortDescriptor> ports;
    std::vector<ParamDescriptor> parameters;
    std::vector<std::string> capabilities;
    bool supportsBypass = false;
    // not_supported | pass_through_primary_input_to_output | pass_through_zero_latency
    std::string bypassBehavior = "not_supported";
    // fixed_zero | param_latency_samples
    std::string latencyMode = "fixed_zero";
    std::string latencyParamId;
    int64_t fixedLatencySamples = 0;
    double fixedLatencyMs = 0.0;              // latencia fija dependiente del sample rate
    bool latencyParamIsMilliseconds = false;  // el parǭmetro se expresa en ms y se convierte a muestras
    std::vector<std::string> requirements;
    std::vector<std::string> restrictions;
    bool runtimeAvailable = false; // true solo para tipos con implementación C++ real

    const PortDescriptor* findPort(const std::string& portId) const;
    const ParamDescriptor* findParam(const std::string& paramId) const;
};

int64_t descriptorLatencySamples(const NodeDescriptor& d, const NodeInstance& node, bool bypass,
                                 int sampleRate = 48000);

json::Value nodeDescriptorToJson(const NodeDescriptor& d);

class NodeRegistry {
public:
    NodeRegistry();
    ~NodeRegistry();
    NodeRegistry(const NodeRegistry&);
    NodeRegistry& operator=(const NodeRegistry&);
    NodeRegistry(NodeRegistry&&) noexcept;
    NodeRegistry& operator=(NodeRegistry&&) noexcept;

    // Registro C++ explícito. duplicate (typeId, version) o descriptor inválido
    // devuelve false. `runtimeAvailable` debe ser true solo si existe runtime.
    bool registerDescriptor(NodeDescriptor d, bool runtimeAvailable);
    const NodeDescriptor* find(const std::string& typeId, int version) const;
    std::vector<const NodeDescriptor*> list() const;
    json::Value listJson(size_t offset, size_t limit, size_t* totalOut = nullptr) const;
    std::optional<json::Value> describeJson(const std::string& typeId, int version) const;

private:
    struct Impl;
    Impl* impl_;
};

} // namespace daw::graph
