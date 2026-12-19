#include "ui/app/SemanticNavigation.hpp"

namespace daw::ui {

QVariantMap SemanticNavigationRequest::toVariantMap() const {
    QVariantMap m;
    m.insert(QStringLiteral("id"), QVariant::fromValue<qulonglong>(id));
    m.insert(QStringLiteral("target"), editorTargetKey(target));
    m.insert(QStringLiteral("targetLabel"), editorTargetLabel(target));
    m.insert(QStringLiteral("available"), available);
    m.insert(QStringLiteral("trackId"), QVariant::fromValue<qlonglong>(trackId));
    m.insert(QStringLiteral("clipId"), QVariant::fromValue<qlonglong>(clipId));
    m.insert(QStringLiteral("noteId"), QVariant::fromValue<qlonglong>(noteId));
    m.insert(QStringLiteral("effectId"), QVariant::fromValue<qlonglong>(effectId));
    m.insert(QStringLiteral("instrumentId"), instrumentId);
    m.insert(QStringLiteral("parameter"), parameter);
    m.insert(QStringLiteral("routingId"), routingId);
    m.insert(QStringLiteral("routingEntityType"), routingEntityType);
    m.insert(QStringLiteral("fxGridId"), fxGridId);
    m.insert(QStringLiteral("fxGridEntityType"), fxGridEntityType);
    m.insert(QStringLiteral("startTick"), QVariant::fromValue<qlonglong>(startTick));
    m.insert(QStringLiteral("endTick"), QVariant::fromValue<qlonglong>(endTick));
    m.insert(QStringLiteral("actor"), actor);
    m.insert(QStringLiteral("clientId"), clientId);
    m.insert(QStringLiteral("revision"), QVariant::fromValue<qlonglong>(revision));
    m.insert(QStringLiteral("eventSeq"), QVariant::fromValue<qlonglong>(eventSeq));
    m.insert(QStringLiteral("reason"), reason);
    m.insert(QStringLiteral("priority"), priority);
    m.insert(QStringLiteral("batch"), batch);
    m.insert(QStringLiteral("operation"), operation);
    return m;
}

QString editorTargetKey(EditorTarget target) {
    switch (target) {
    case EditorTarget::Arrangement: return QStringLiteral("arrangement");
    case EditorTarget::Overview: return QStringLiteral("overview");
    case EditorTarget::PianoRoll: return QStringLiteral("piano_roll");
    case EditorTarget::ChannelRack: return QStringLiteral("channel_rack");
    case EditorTarget::Mixer: return QStringLiteral("mixer");
    case EditorTarget::DeviceRack: return QStringLiteral("device_rack");
    case EditorTarget::Automation: return QStringLiteral("automation");
    case EditorTarget::RoutingGrid: return QStringLiteral("routing_grid");
    case EditorTarget::FxGrid: return QStringLiteral("fx_grid");
    case EditorTarget::SoundGrid: return QStringLiteral("sound_grid");
    case EditorTarget::AiProducer: return QStringLiteral("ai_producer");
    }
    return QStringLiteral("arrangement");
}

QString editorTargetLabel(EditorTarget target) {
    switch (target) {
    case EditorTarget::Arrangement: return QStringLiteral("Arrangement");
    case EditorTarget::Overview: return QStringLiteral("Overview");
    case EditorTarget::PianoRoll: return QStringLiteral("Piano Roll");
    case EditorTarget::ChannelRack: return QStringLiteral("Channel Rack");
    case EditorTarget::Mixer: return QStringLiteral("Mixer");
    case EditorTarget::DeviceRack: return QStringLiteral("Device Rack");
    case EditorTarget::Automation: return QStringLiteral("Automatizacion");
    case EditorTarget::RoutingGrid: return QStringLiteral("Routing Grid");
    case EditorTarget::FxGrid: return QStringLiteral("FX Grid");
    case EditorTarget::SoundGrid: return QStringLiteral("Sound Grid");
    case EditorTarget::AiProducer: return QStringLiteral("AI Producer");
    }
    return QStringLiteral("Editor");
}

EditorTarget editorTargetFromKey(const QString& key) {
    if (key == QStringLiteral("overview")) return EditorTarget::Overview;
    if (key == QStringLiteral("piano_roll")) return EditorTarget::PianoRoll;
    if (key == QStringLiteral("channel_rack")) return EditorTarget::ChannelRack;
    if (key == QStringLiteral("mixer")) return EditorTarget::Mixer;
    if (key == QStringLiteral("device_rack")) return EditorTarget::DeviceRack;
    if (key == QStringLiteral("automation")) return EditorTarget::Automation;
    if (key == QStringLiteral("routing_grid")) return EditorTarget::RoutingGrid;
    if (key == QStringLiteral("fx_grid")) return EditorTarget::FxGrid;
    if (key == QStringLiteral("sound_grid")) return EditorTarget::SoundGrid;
    if (key == QStringLiteral("ai_producer")) return EditorTarget::AiProducer;
    return EditorTarget::Arrangement;
}

bool editorTargetAvailable(EditorTarget target) {
    switch (target) {
    case EditorTarget::SoundGrid:
    case EditorTarget::AiProducer:
        return false;
    default:
        return true;
    }
}

QString followModeKey(FollowMode mode) {
    switch (mode) {
    case FollowMode::LiveFollow: return QStringLiteral("live_follow");
    case FollowMode::Overview: return QStringLiteral("overview");
    case FollowMode::FreeNavigation: return QStringLiteral("free_navigation");
    }
    return QStringLiteral("live_follow");
}

QString followModeLabel(FollowMode mode) {
    switch (mode) {
    case FollowMode::LiveFollow: return QStringLiteral("Live Follow");
    case FollowMode::Overview: return QStringLiteral("Overview");
    case FollowMode::FreeNavigation: return QStringLiteral("Free Navigation");
    }
    return QStringLiteral("Live Follow");
}

FollowMode followModeFromKey(const QString& key) {
    if (key == QStringLiteral("overview")) return FollowMode::Overview;
    if (key == QStringLiteral("free_navigation")) return FollowMode::FreeNavigation;
    return FollowMode::LiveFollow;
}

QString followSurfaceKey(FollowSurface surface) {
    switch (surface) {
    case FollowSurface::MainEditor: return QStringLiteral("main_editor");
    case FollowSurface::ContextPanel: return QStringLiteral("context_panel");
    case FollowSurface::HighlightsOnly: return QStringLiteral("highlights_only");
    case FollowSurface::ActivityOnly: return QStringLiteral("activity_only");
    }
    return QStringLiteral("main_editor");
}

QString followSurfaceLabel(FollowSurface surface) {
    switch (surface) {
    case FollowSurface::MainEditor: return QStringLiteral("Editor principal");
    case FollowSurface::ContextPanel: return QStringLiteral("Panel contextual");
    case FollowSurface::HighlightsOnly: return QStringLiteral("Solo highlights");
    case FollowSurface::ActivityOnly: return QStringLiteral("Solo actividad");
    }
    return QStringLiteral("Editor principal");
}

FollowSurface followSurfaceFromKey(const QString& key) {
    if (key == QStringLiteral("context_panel")) return FollowSurface::ContextPanel;
    if (key == QStringLiteral("highlights_only")) return FollowSurface::HighlightsOnly;
    if (key == QStringLiteral("activity_only")) return FollowSurface::ActivityOnly;
    return FollowSurface::MainEditor;
}

QString highlightKindKey(HighlightKind kind) {
    switch (kind) {
    case HighlightKind::Created: return QStringLiteral("created");
    case HighlightKind::Modified: return QStringLiteral("modified");
    case HighlightKind::Deleted: return QStringLiteral("deleted");
    case HighlightKind::Selected: return QStringLiteral("selected");
    case HighlightKind::Conflict: return QStringLiteral("conflict");
    case HighlightKind::Pending: return QStringLiteral("pending");
    }
    return QStringLiteral("modified");
}

QString highlightKindLabel(HighlightKind kind) {
    switch (kind) {
    case HighlightKind::Created: return QStringLiteral("Creado");
    case HighlightKind::Modified: return QStringLiteral("Modificado");
    case HighlightKind::Deleted: return QStringLiteral("Eliminado");
    case HighlightKind::Selected: return QStringLiteral("Seleccionado");
    case HighlightKind::Conflict: return QStringLiteral("Conflicto");
    case HighlightKind::Pending: return QStringLiteral("Pendiente");
    }
    return QStringLiteral("Modificado");
}

QString highlightKindSymbol(HighlightKind kind) {
    switch (kind) {
    case HighlightKind::Created: return QStringLiteral("+");
    case HighlightKind::Modified: return QStringLiteral("~");
    case HighlightKind::Deleted: return QStringLiteral("-");
    case HighlightKind::Selected: return QStringLiteral("*");
    case HighlightKind::Conflict: return QStringLiteral("!");
    case HighlightKind::Pending: return QStringLiteral("...");
    }
    return QStringLiteral("~");
}

QString activityKindKey(ActivityKind kind) {
    switch (kind) {
    case ActivityKind::Track: return QStringLiteral("track");
    case ActivityKind::Clip: return QStringLiteral("clip");
    case ActivityKind::Notes: return QStringLiteral("notes");
    case ActivityKind::Instrument: return QStringLiteral("instrument");
    case ActivityKind::Mixer: return QStringLiteral("mixer");
    case ActivityKind::Effects: return QStringLiteral("effects");
    case ActivityKind::Automation: return QStringLiteral("automation");
    case ActivityKind::Project: return QStringLiteral("project");
    case ActivityKind::Transport: return QStringLiteral("transport");
    case ActivityKind::Jobs: return QStringLiteral("jobs");
    case ActivityKind::Session: return QStringLiteral("session");
    case ActivityKind::Permission: return QStringLiteral("permission");
    case ActivityKind::FileExport: return QStringLiteral("file_export");
    case ActivityKind::Simulate: return QStringLiteral("simulate");
    case ActivityKind::Replay: return QStringLiteral("replay");
    case ActivityKind::Error: return QStringLiteral("error");
    case ActivityKind::Conflict: return QStringLiteral("conflict");
    case ActivityKind::Resync: return QStringLiteral("resync");
    case ActivityKind::Routing: return QStringLiteral("routing");
    case ActivityKind::FxGrid: return QStringLiteral("fxgrid");
    case ActivityKind::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

QString activityKindLabel(ActivityKind kind) {
    switch (kind) {
    case ActivityKind::Track: return QStringLiteral("Pista");
    case ActivityKind::Clip: return QStringLiteral("Clip");
    case ActivityKind::Notes: return QStringLiteral("Notas");
    case ActivityKind::Instrument: return QStringLiteral("Instrumento");
    case ActivityKind::Mixer: return QStringLiteral("Mezcla");
    case ActivityKind::Effects: return QStringLiteral("Efectos");
    case ActivityKind::Automation: return QStringLiteral("Automatizacion");
    case ActivityKind::Project: return QStringLiteral("Proyecto");
    case ActivityKind::Transport: return QStringLiteral("Transporte");
    case ActivityKind::Jobs: return QStringLiteral("Trabajos");
    case ActivityKind::Session: return QStringLiteral("Sesion");
    case ActivityKind::Permission: return QStringLiteral("Permisos");
    case ActivityKind::FileExport: return QStringLiteral("Archivo/Export");
    case ActivityKind::Simulate: return QStringLiteral("Simulacion");
    case ActivityKind::Replay: return QStringLiteral("Replay");
    case ActivityKind::Error: return QStringLiteral("Error");
    case ActivityKind::Conflict: return QStringLiteral("Conflicto");
    case ActivityKind::Resync: return QStringLiteral("Resync");
    case ActivityKind::Routing: return QStringLiteral("Routing");
    case ActivityKind::FxGrid: return QStringLiteral("FX Grid");
    case ActivityKind::Unknown: return QStringLiteral("Actividad");
    }
    return QStringLiteral("Actividad");
}

QString activityResultKey(ActivityResult result) {
    switch (result) {
    case ActivityResult::Confirmed: return QStringLiteral("confirmed");
    case ActivityResult::Simulated: return QStringLiteral("simulated");
    case ActivityResult::Replay: return QStringLiteral("replay");
    case ActivityResult::Error: return QStringLiteral("error");
    case ActivityResult::Conflict: return QStringLiteral("conflict");
    }
    return QStringLiteral("confirmed");
}

QString activityResultLabel(ActivityResult result) {
    switch (result) {
    case ActivityResult::Confirmed: return QStringLiteral("Confirmado");
    case ActivityResult::Simulated: return QStringLiteral("Simulado (sin cambios)");
    case ActivityResult::Replay: return QStringLiteral("Replay idempotente");
    case ActivityResult::Error: return QStringLiteral("Error");
    case ActivityResult::Conflict: return QStringLiteral("Conflicto de revision");
    }
    return QStringLiteral("Confirmado");
}

QString activityResultSymbol(ActivityResult result) {
    switch (result) {
    case ActivityResult::Confirmed: return QStringLiteral("ok");
    case ActivityResult::Simulated: return QStringLiteral("sim");
    case ActivityResult::Replay: return QStringLiteral("rep");
    case ActivityResult::Error: return QStringLiteral("err");
    case ActivityResult::Conflict: return QStringLiteral("!");
    }
    return QStringLiteral("ok");
}

} // namespace daw::ui
