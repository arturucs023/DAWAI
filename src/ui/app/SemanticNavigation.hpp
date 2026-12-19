#pragma once
// Contratos de navegacion semantica para Live Agent Follow (Fase 2B.3).
// Independientes de QML y de los editores concretos: los controladores emiten
// solicitudes con ids estables, nunca coordenadas de pantalla ni simulacion de
// raton/teclado. Los editores futuros (Grids/AI Producer) tienen contrato pero
// no implementacion en esta fase.
#include <QMetaType>
#include <QString>
#include <QVariantMap>
#include <Qt>
#include <cstdint>

namespace daw::ui {

enum class EditorTarget : int {
    Arrangement = 0,
    Overview,
    PianoRoll,
    ChannelRack,
    Mixer,
    DeviceRack,
    Automation,
    RoutingGrid, // implementado en Fase 2B.5
    FxGrid,      // contrato futuro (2B.6)
    SoundGrid,   // contrato futuro (2B.7)
    AiProducer,  // contrato futuro (consola Fase 3)
};

enum class FollowMode : int {
    LiveFollow = 0,
    Overview,
    FreeNavigation,
};

enum class FollowSurface : int {
    MainEditor = 0,   // editor principal
    ContextPanel,     // panel contextual
    HighlightsOnly,   // solo highlights
    ActivityOnly,     // solo actividad
};

enum class HighlightKind : int {
    Created = 0,
    Modified,
    Deleted,
    Selected,
    Conflict,
    Pending,
};

enum class ActivityKind : int {
    Track = 0,
    Clip,
    Notes,
    Instrument,
    Mixer,
    Effects,
    Automation,
    Project,
    Transport,
    Jobs,
    Session,
    Permission,
    FileExport,
    Simulate,
    Replay,
    Error,
    Conflict,
    Resync,
    Routing,
    FxGrid,
    Unknown,
};

enum class ActivityResult : int {
    Confirmed = 0,
    Simulated,
    Replay,
    Error,
    Conflict,
};

struct SemanticNavigationRequest {
    quint64 id = 0;
    EditorTarget target = EditorTarget::Arrangement;
    bool available = true;
    qint64 trackId = 0;
    qint64 clipId = 0;
    qint64 noteId = 0;
    qint64 effectId = 0;
    QString instrumentId;
    QString parameter;
    // Fase 2B.5: identidad estable de routing (aditiva; no sustituye track/clip ids).
    QString routingId;
    QString routingEntityType;
    // Fase 2B.6: identidad estable de FX Grid (nodo/conexion/macro/dispositivo).
    QString fxGridId;
    QString fxGridEntityType;
    qint64 startTick = -1;
    qint64 endTick = -1;
    QString actor;
    QString clientId;
    qint64 revision = 0;
    qint64 eventSeq = 0;
    QString reason;
    int priority = 0;
    bool batch = false;
    QString operation;

    QVariantMap toVariantMap() const;
};

QString editorTargetKey(EditorTarget target);
QString editorTargetLabel(EditorTarget target);
EditorTarget editorTargetFromKey(const QString& key);
bool editorTargetAvailable(EditorTarget target);

QString followModeKey(FollowMode mode);
QString followModeLabel(FollowMode mode);
FollowMode followModeFromKey(const QString& key);

QString followSurfaceKey(FollowSurface surface);
QString followSurfaceLabel(FollowSurface surface);
FollowSurface followSurfaceFromKey(const QString& key);

QString highlightKindKey(HighlightKind kind);
QString highlightKindLabel(HighlightKind kind);
QString highlightKindSymbol(HighlightKind kind);

QString activityKindKey(ActivityKind kind);
QString activityKindLabel(ActivityKind kind);
QString activityResultKey(ActivityResult result);
QString activityResultLabel(ActivityResult result);
QString activityResultSymbol(ActivityResult result);

} // namespace daw::ui

Q_DECLARE_METATYPE(daw::ui::SemanticNavigationRequest)
