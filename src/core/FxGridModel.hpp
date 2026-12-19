#pragma once
// Modelo puro de FX Grid (Fase 2B.6): dispositivos insertables en cadenas de
// efectos (pistas/buses/returns/master) con grafo dawgraph de dominio Fx,
// macros reales, metadatos visuales y presets versionados. C++20 sin Qt.
#include "core/Error.hpp"
#include "graph/GraphTypes.hpp"
#include "graph/GraphValidation.hpp"
#include "json/Json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace daw::core {

class Project;

inline constexpr int kFxGridSchemaVersion = 1;
inline constexpr int kFxGridPresetSchemaVersion = 1;
inline constexpr size_t kMaxFxGrids = 128;
inline constexpr size_t kMaxFxMacros = 32;
inline constexpr size_t kMaxFxMacroMappings = 64;

struct FxMacroMapping {
    std::string nodeId;
    std::string paramId;
    double minValue = 0.0; // valor real del parǭmetro cuando el macro estǭ en min
    double maxValue = 1.0; // valor real del parǭmetro cuando el macro estǭ en max
    bool invert = false;
    double curve = 1.0;    // exponente >= 0.1 (1 = lineal)
};

struct FxMacro {
    std::string id;
    std::string name;
    double value = 0.0;
    double minValue = 0.0;
    double maxValue = 1.0;
    double defaultValue = 0.0;
    std::vector<FxMacroMapping> mappings;
};

struct FxGridInstance {
    int schemaVersion = kFxGridSchemaVersion;
    std::string id;        // estable: fxgrid.<n>
    std::string name;
    std::string presetId;  // preset de origen si se carg�� uno
    bool bypass = false;
    daw::graph::GraphDocument graph;
    std::vector<FxMacro> macros;
    json::Value metadata = json::Value::object();
};

struct FxGridPreset {
    int schemaVersion = kFxGridPresetSchemaVersion;
    std::string presetId;
    std::string name;
    std::string description;
    std::string category;
    std::vector<std::string> tags;
    daw::graph::GraphDocument graph;
    std::vector<FxMacro> macros;
    json::Value metadata = json::Value::object();
    json::Value dependencies = json::Value::array();
    json::Value compatibility = json::Value::object();
};

struct FxGridValidationIssue {
    std::string code;
    std::string message;
    std::string instanceId;
    std::string nodeId;
    std::string edgeId;
    std::string paramId;
    std::string field;
    json::Value details = json::Value::object();
};

struct FxGridValidationResult {
    bool valid = false;
    std::vector<FxGridValidationIssue> errors;
    std::vector<FxGridValidationIssue> warnings;
    bool hasErrors() const { return !errors.empty(); }
};

// Construcci��n/edici��n pura.
daw::graph::GraphDocument createDefaultFxGraph(const std::string& graphId, const std::string& name);
FxGridInstance createDefaultFxGrid(const std::string& id, const std::string& name);
FxMacro* findFxMacro(FxGridInstance& fx, const std::string& id);
const FxMacro* findFxMacro(const FxGridInstance& fx, const std::string& id);
const FxGridInstance* findFxGrid(const Project& p, const std::string& id);
FxGridInstance* findFxGrid(Project& p, const std::string& id);
std::string nextFxGridId(const Project& p);
// Aplica los valores base de macros a los parǭmetros reales del grafo.
void applyFxMacrosToGraph(FxGridInstance& fx);

// Serializaci��n de instancia (persistida en Project v8) y de preset.
json::Value fxGridToJson(const FxGridInstance& fx);
std::optional<Error> fxGridFromJson(const json::Value& j, FxGridInstance& out);

json::Value fxMacrosToJson(const std::vector<FxMacro>& macros);
std::optional<Error> fxMacrosFromJson(const json::Value& arr, std::vector<FxMacro>& out);

json::Value fxGridPresetToJson(const FxGridPreset& preset);
std::optional<Error> fxGridPresetFromJson(const json::Value& j, FxGridPreset& out);
FxGridPreset makeFxGridPresetFromInstance(const FxGridInstance& fx, const std::string& presetId,
                                          const std::string& name, const std::string& description = {},
                                          const std::string& category = "Custom");
FxGridInstance instantiateFxGridPreset(const FxGridPreset& preset, const std::string& newId,
                                       const std::string& newName);

// Validaci��n independiente del proyecto + validaci��n global con referencias
// desde EffectDef (track/masterEffects).
FxGridValidationResult validateFxGridInstance(const Project* project, const FxGridInstance& fx,
                                              int sampleRate = 48000);
FxGridValidationResult validateFxGridPreset(const FxGridPreset& preset, int sampleRate = 48000);
FxGridValidationResult validateFxGrids(const Project& p);
bool fxGridIsAttached(const Project& p, const std::string& instanceId);
std::string fxGridParameterKey(const std::string& nodeId, const std::string& paramId);

} // namespace daw::core
