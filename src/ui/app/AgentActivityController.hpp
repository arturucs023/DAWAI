#pragma once
// AgentActivityController (Fase 2B.3): capa de presentacion para Live Agent
// Follow. Consume eventos reales de la sesion compartida (ChangeSets aplicados
// por ProjectController + eventos de comando/sesion del transporte), identifica
// clientes por su identidad emitida por el servidor, agrupa actividad, genera
// highlights temporales y solicitudes de navegacion semantica. Nunca muta el
// proyecto, nunca ejecuta comandos desde texto mostrado ni simula raton/teclado.
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <Qt>

#include "ui/app/SemanticNavigation.hpp"
#include "ui/models/AgentActivityModels.hpp"

class QTimer;

namespace daw::json { class Value; }

namespace daw::ui {

class DispatcherClient;
class ProjectController;
class WorkspaceState;

class AgentActivityController : public QObject {
    Q_OBJECT
    Q_PROPERTY(daw::ui::AgentClientModel* clients READ clients CONSTANT)
    Q_PROPERTY(daw::ui::ActivityTimelineModel* activity READ activity CONSTANT)
    Q_PROPERTY(daw::ui::ActivityFilterModel* activityFilter READ activityFilter CONSTANT)
    Q_PROPERTY(daw::ui::HighlightListModel* highlights READ highlights CONSTANT)
    Q_PROPERTY(QString followMode READ followMode WRITE setFollowMode NOTIFY followModeChanged)
    Q_PROPERTY(QString followModeLabel READ followModeLabel NOTIFY followModeChanged)
    Q_PROPERTY(QString followSurface READ followSurface WRITE setFollowSurface NOTIFY followSurfaceChanged)
    Q_PROPERTY(QString followSurfaceLabel READ followSurfaceLabel NOTIFY followSurfaceChanged)
    Q_PROPERTY(QStringList followModeKeys READ followModeKeys CONSTANT)
    Q_PROPERTY(QStringList followSurfaceKeys READ followSurfaceKeys CONSTANT)
    Q_PROPERTY(QStringList activityKindFilterKeys READ activityKindFilterKeys CONSTANT)
    Q_PROPERTY(QStringList activityResultFilterKeys READ activityResultFilterKeys CONSTANT)
    Q_PROPERTY(QVariantList activityClientFilterOptions READ activityClientFilterOptions NOTIFY statusChanged)
    Q_PROPERTY(QVariantList activityKindFilterOptions READ activityKindFilterOptions CONSTANT)
    Q_PROPERTY(QVariantList activityResultFilterOptions READ activityResultFilterOptions CONSTANT)
    Q_PROPERTY(QString selectedClientActor READ selectedClientActor WRITE setSelectedClientActor NOTIFY selectedClientChanged)
    Q_PROPERTY(QString selectedClientLabel READ selectedClientLabel NOTIFY selectedClientChanged)
    Q_PROPERTY(QString localActor READ localActor NOTIFY localIdentityChanged)
    Q_PROPERTY(QString activeEditor READ activeEditor WRITE openEditor NOTIFY activeEditorChanged)
    Q_PROPERTY(QString activeEditorLabel READ activeEditorLabel NOTIFY activeEditorChanged)
    Q_PROPERTY(QVariantMap followContext READ followContext NOTIFY followContextChanged)
    Q_PROPERTY(bool suspended READ suspended NOTIFY suspendedChanged)
    Q_PROPERTY(bool manualSuspended READ manualSuspended NOTIFY suspendedChanged)
    Q_PROPERTY(bool interactionSuspended READ interactionSuspended NOTIFY suspendedChanged)
    Q_PROPERTY(QString suspendReason READ suspendReason NOTIFY suspendedChanged)
    Q_PROPERTY(int suspendRemainingMs READ suspendRemainingMs NOTIFY suspendRemainingChanged)
    Q_PROPERTY(bool autoSuspendOnInteraction READ autoSuspendOnInteraction WRITE setAutoSuspendOnInteraction NOTIFY configChanged)
    Q_PROPERTY(int interactionCooldownMs READ interactionCooldownMs WRITE setInteractionCooldownMs NOTIFY configChanged)
    Q_PROPERTY(int coalesceWindowMs READ coalesceWindowMs WRITE setCoalesceWindowMs NOTIFY configChanged)
    Q_PROPERTY(int highlightDurationMs READ highlightDurationMs WRITE setHighlightDurationMs NOTIFY configChanged)
    Q_PROPERTY(bool animationsEnabled READ animationsEnabled WRITE setAnimationsEnabled NOTIFY visualPrefsChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY visualPrefsChanged)
    Q_PROPERTY(int maxActivityEntries READ maxActivityEntries WRITE setMaxActivityEntries NOTIFY configChanged)
    Q_PROPERTY(int maxHighlightEntries READ maxHighlightEntries WRITE setMaxHighlightEntries NOTIFY configChanged)
    Q_PROPERTY(QString followedClientStatus READ followedClientStatus NOTIFY statusChanged)
    Q_PROPERTY(QString followedClientStatusDetail READ followedClientStatusDetail NOTIFY statusChanged)
    Q_PROPERTY(int resyncCount READ resyncCount NOTIFY statusChanged)
    Q_PROPERTY(QString lastResyncReason READ lastResyncReason NOTIFY statusChanged)
    Q_PROPERTY(double lastChangeSetProcessingMs READ lastChangeSetProcessingMs NOTIFY statsChanged)
    Q_PROPERTY(qulonglong eventsProcessed READ eventsProcessed NOTIFY statsChanged)
    Q_PROPERTY(qulonglong navigationAppliedCount READ navigationAppliedCount NOTIFY statsChanged)
    Q_PROPERTY(qulonglong navigationSuppressedCount READ navigationSuppressedCount NOTIFY statsChanged)
    Q_PROPERTY(qulonglong coalescedEvents READ coalescedEvents NOTIFY statsChanged)

public:
    AgentActivityController(DispatcherClient* client, ProjectController* project, WorkspaceState* workspace,
                            QObject* parent = nullptr);
    ~AgentActivityController() override;

    AgentClientModel* clients() const { return m_clients; }
    ActivityTimelineModel* activity() const { return m_activity; }
    ActivityFilterModel* activityFilter() const { return m_activityFilter; }
    HighlightListModel* highlights() const { return m_highlights; }

    QString followMode() const;
    QString followModeLabel() const;
    QString followSurface() const;
    QString followSurfaceLabel() const;
    QStringList followModeKeys() const;
    QStringList followSurfaceKeys() const;
    QStringList activityKindFilterKeys() const;
    QStringList activityResultFilterKeys() const;
    QVariantList activityClientFilterOptions() const;
    QVariantList activityKindFilterOptions() const;
    QVariantList activityResultFilterOptions() const;
    QString selectedClientActor() const { return m_selectedActor; }
    QString selectedClientLabel() const;
    QString localActor() const { return m_localActor; }
    QString activeEditor() const { return m_activeEditor; }
    QString activeEditorLabel() const;
    QVariantMap followContext() const { return m_followContext; }
    bool suspended() const { return m_manualSuspended || m_interactionSuspended; }
    bool manualSuspended() const { return m_manualSuspended; }
    bool interactionSuspended() const { return m_interactionSuspended; }
    QString suspendReason() const { return m_suspendReason; }
    int suspendRemainingMs() const;
    bool autoSuspendOnInteraction() const { return m_autoSuspend; }
    int interactionCooldownMs() const { return m_interactionCooldownMs; }
    int coalesceWindowMs() const { return m_coalesceWindowMs; }
    int highlightDurationMs() const { return m_highlightDurationMs; }
    bool animationsEnabled() const { return m_animationsEnabled; }
    bool reduceMotion() const { return m_reduceMotion; }
    int maxActivityEntries() const;
    int maxHighlightEntries() const;
    QString followedClientStatus() const;
    QString followedClientStatusDetail() const;
    int resyncCount() const { return m_resyncCount; }
    QString lastResyncReason() const { return m_lastResyncReason; }
    double lastChangeSetProcessingMs() const { return m_lastChangeSetProcessingMs; }
    qulonglong eventsProcessed() const { return m_eventsProcessed; }
    qulonglong navigationAppliedCount() const { return m_navigationApplied; }
    qulonglong navigationSuppressedCount() const { return m_navigationSuppressed; }
    qulonglong coalescedEvents() const { return m_coalesced; }

    // Entrada de eventos reales (conectada por AppController a DispatcherClient y
    // ProjectController). Publicas para pruebas deterministas de integracion.
    void onRawEvent(const QByteArray& eventJson);
    void onChangeSetApplied(const QByteArray& eventJson);
    void onSnapshotApplied(const QByteArray& snapshotJson);
    void onResyncRequired(const QString& reason);
    void onClientsReceived(const QByteArray& clientsJson);
    void onHistoryReceived(const QByteArray& historyResultJson);
    void resetForSession(const QString& reason = QString());

public slots:
    Q_INVOKABLE void setFollowMode(const QString& key);
    Q_INVOKABLE void setFollowSurface(const QString& key);
    Q_INVOKABLE void setSelectedClientActor(const QString& actor);
    Q_INVOKABLE void followClient(const QString& actor);
    Q_INVOKABLE void suspendFollow();
    Q_INVOKABLE void resumeFollow();
    Q_INVOKABLE void toggleSuspend();
    Q_INVOKABLE void notifyManualInteraction(const QString& kind);
    Q_INVOKABLE void openEditor(const QString& key);
    Q_INVOKABLE void clearHighlights();
    Q_INVOKABLE void clearActivity();
    Q_INVOKABLE void refreshClients();
    Q_INVOKABLE void requestHistory(int limit = 80);
    Q_INVOKABLE void setActivityFilters(const QString& client, const QString& operation, const QString& result);
    Q_INVOKABLE QVariantMap highlightFor(const QString& entityType, qint64 entityId) const;
    Q_INVOKABLE QVariantMap highlightForRouting(const QString& entityType, const QString& routingId) const;
    Q_INVOKABLE QVariantMap highlightForFxGrid(const QString& entityType, const QString& fxGridId) const;
    Q_INVOKABLE bool isClientLocal(const QString& actor) const;

    void setLocalIdentity(const QString& actor, const QString& clientId = QString(),
                          const QString& profile = QString());
    void setAutoSuspendOnInteraction(bool value);
    void setInteractionCooldownMs(int value);
    void setCoalesceWindowMs(int value);
    void setHighlightDurationMs(int value);
    void setAnimationsEnabled(bool value);
    void setReduceMotion(bool value);
    void setMaxActivityEntries(int value);
    void setMaxHighlightEntries(int value);

signals:
    void followModeChanged();
    void followSurfaceChanged();
    void selectedClientChanged();
    void localIdentityChanged();
    void activeEditorChanged();
    void followContextChanged();
    void suspendedChanged();
    void suspendRemainingChanged();
    void configChanged();
    void visualPrefsChanged();
    void statusChanged();
    void statsChanged();
    void navigationRequested(const daw::ui::SemanticNavigationRequest& request);
    void navigationApplied(const daw::ui::SemanticNavigationRequest& request);
    void navigationSuppressed(const daw::ui::SemanticNavigationRequest& request, const QString& reason);
    void conflictObserved(const QString& message);

private:
    void onConnectionStateChanged();
    void onSessionInfoChanged();
    void onTick();
    void updateTimerActivity();
    void notifyStatusChanged();
    void refreshStatusText();
    void syncNameCaches();
    void ensureFollowTargetFor(const QString& actor);
    void ensureDefaultTargetFromClients();
    void persistSetting(const QString& key, const QVariant& value);
    QVariant loadSetting(const QString& key, const QVariant& def) const;
    QString trackName(qint64 trackId) const;
    QString clipName(qint64 clipId) const;
    void setActiveEditorInternal(const QString& key, bool persist);
    void addHighlight(const QString& entityType, qint64 entityId, qint64 trackId, qint64 clipId,
                      HighlightKind kind, const QString& actor, qint64 revision, qint64 eventSeq,
                      const QString& description, qint64 nowMs);
    void addSelectedHighlight(const SemanticNavigationRequest& req, qint64 nowMs);
    void applyNavigation(const SemanticNavigationRequest& req, const QString& actor, bool allow);
    bool canFollowActor(const QString& actor) const;
    bool markSeen(qint64 seq);
    int findGroupRowBySeq(qint64 seq, const QString& operation, const QString& actor) const;
    quint64 nextGroupId() { return m_nextGroupIdValue++; }
    QString clientLabelForActor(const QString& actor) const;
    ActivityGroup buildChangeSetGroup(const daw::json::Value& ev, bool historical,
                                      QList<HighlightEntry>* highlightsOut,
                                      bool* shouldNavigate, SemanticNavigationRequest* navOut,
                                      QList<qint64>* deletedTracksOut, QList<qint64>* deletedClipsOut);
    ActivityGroup buildCommandGroup(const daw::json::Value& ev, bool historical, bool* meaningful);
    ActivityGroup buildOtherEventGroup(const daw::json::Value& ev, bool historical);
    QString describeAggregate(const ActivityGroup& g) const;
    bool appendOrMergeLiveGroup(const ActivityGroup& group);

    DispatcherClient* m_client = nullptr;
    ProjectController* m_project = nullptr;
    WorkspaceState* m_workspace = nullptr;
    AgentClientModel* m_clients = nullptr;
    ActivityTimelineModel* m_activity = nullptr;
    ActivityFilterModel* m_activityFilter = nullptr;
    HighlightListModel* m_highlights = nullptr;
    QTimer* m_tickTimer = nullptr;

    FollowMode m_mode = FollowMode::LiveFollow;
    FollowSurface m_surface = FollowSurface::MainEditor;
    QString m_activeEditor = QStringLiteral("arrangement");
    QString m_preOverviewEditor;
    QString m_selectedActor;
    QString m_localActor;
    QString m_localClientId;
    QString m_localProfile;
    QVariantMap m_followContext;

    QHash<qint64, QString> m_trackNames;
    QHash<qint64, QString> m_clipNames;

    bool m_manualSuspended = false;
    bool m_interactionSuspended = false;
    bool m_autoSuspend = true;
    qint64 m_interactionDeadlineMs = 0;
    QString m_suspendReason;
    int m_interactionCooldownMs = 3000;
    int m_coalesceWindowMs = 800;
    int m_highlightDurationMs = 4500;
    bool m_animationsEnabled = true;
    bool m_reduceMotion = false;

    QSet<qint64> m_seenSeqs;
    QList<qint64> m_seenOrder;
    quint64 m_nextGroupIdValue = 1;
    quint64 m_resyncGroupId = 0;
    bool m_resyncInProgress = false;
    int m_resyncCount = 0;
    QString m_lastResyncReason;
    quint64 m_lastResyncGroupEventSeq = 0;

    double m_lastChangeSetProcessingMs = 0.0;
    qulonglong m_eventsProcessed = 0;
    qulonglong m_navigationApplied = 0;
    qulonglong m_navigationSuppressed = 0;
    qulonglong m_coalesced = 0;
};

} // namespace daw::ui
