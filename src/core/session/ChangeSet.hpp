#pragma once
// ChangeSets derivados del estado autoritativo (Fase 2B.2).
// El diff se calcula comparando el Project antes/despues de una mutacion
// confirmada dentro del hilo de control; los clientes no confian en los
// parametros del comando para reconstruir cambios.
#include "core/Project.hpp"
#include "json/Json.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace daw::core::session {

struct ChangeSetMeta {
    std::string sessionId;
    int64_t previousRevision = 0;
    int64_t revision = 0;
    std::string actor;
    std::string clientId;
    std::string opId;
    std::string command;
    bool batch = false;
    int64_t batchItems = 0;
    int64_t batchIndex = -1;
};

struct ProjectDiffResult {
    json::Value changes = json::Value::array();
    std::vector<std::string> topics;
    bool requiresRefresh = false;
    bool notesTruncated = false;
    json::Value affectedClipIds = json::Value::array();
    size_t noteChanges = 0;
    size_t changeCount = 0;
};

// Compara dos estados del proyecto y produce cambios incrementales por entidad
// (track, clip, notes, instrument, effects, mixer/project, automation...).
ProjectDiffResult diffProjects(const Project& before, const Project& after,
                               size_t maxNoteChanges = 4096);

// ChangeSet para operaciones que sustituyen el proyecto completo (load/create).
ProjectDiffResult projectResetDiff(const Project& after);

// Construye el objeto JSON del ChangeSet (sin eventSeq; EventJournal lo asigna).
json::Value buildChangeSetJson(const ProjectDiffResult& diff, const ChangeSetMeta& meta);

} // namespace daw::core::session
