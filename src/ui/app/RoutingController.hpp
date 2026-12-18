#pragma once
// RoutingController (Fase 2B.5): fachada reactiva del RoutingGraph autoritativo
// para Routing Grid y Mixer. No posee logica musical propia: todas las
// mutaciones pasan por comandos routing.*/mixer.* del Dispatcher y los cambios
// llegan por ChangeSets/snapshot. La telemetria de niveles se consulta por
// separado y nunca genera ChangeSets del proyecto.
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "json/Json.hpp"

namespace daw::ui {

class DispatcherClient;
class ProjectController;
class WorkspaceState;
class AgentActivityController;

class RoutingController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY routingChanged)
    Q_PROPERTY(QVariantList connections READ connections NOTIFY routingChanged)
    Q_PROPERTY(int nodeCount READ nodeCount NOTIFY routingChanged)
    Q_PROPERTY(int connectionCount READ connectionCount NOTIFY routingChanged)
    Q_PROPERTY(bool valid READ valid NOTIFY validationChanged)
    Q_PROPERTY(QString validationText READ validationText NOTIFY validationChanged)
    Q_PROPERTY(int revision READ revision NOTIFY stateChanged)
    Q_PROPERTY(int outputLatencySamples READ outputLatencySamples NOTIFY latencyChanged)
    Q_PROPERTY(double outputLatencyMs READ outputLatencyMs NOTIFY latencyChanged)
    Q_PROPERTY(QString engineSummary READ engineSummary NOTIFY engineInfoChanged)
    Q_PROPERTY(QVariantMap engineInfo READ engineInfo NOTIFY engineInfoChanged)
    Q_PROPERTY(int levelsRevision READ levelsRevision NOTIFY levelsChanged)
    Q_PROPERTY(bool levelsAvailable READ levelsAvailable NOTIFY levelsChanged)
    Q_PROPERTY(QString selectedNodeId READ selectedNodeId WRITE setSelectedNodeId NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedConnectionId READ selectedConnectionId WRITE setSelectedConnectionId NOTIFY selectionChanged)
    Q_PROPERTY(QStringList selectedNodeIds READ selectedNodeIds NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedNodeInfo READ selectedNodeInfo NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedConnectionInfo READ selectedConnectionInfo NOTIFY selectionChanged)
    Q_PROPERTY(int highlightRevision READ highlightRevision NOTIFY highlightsChanged)

public:
    RoutingController(DispatcherClient* client, ProjectController* project, WorkspaceState* workspace,
                      QObject* parent = nullptr);
    ~RoutingController() override;

    void setAgentActivity(AgentActivityController* agent);

    QVariantList nodes() const { return m_nodes; }
    QVariantList connections() const { return m_edges; }
    int nodeCount() const { return m_nodes.size(); }
    int connectionCount() const { return m_edges.size(); }
    bool valid() const { return m_valid; }
    QString validationText() const { return m_validationText; }
    int revision() const { return m_revision; }
    int outputLatencySamples() const { return m_outputLatencySamples; }
    double outputLatencyMs() const;
    QString engineSummary() const { return m_engineSummary; }
    QVariantMap engineInfo() const { return m_engineInfo; }
    int levelsRevision() const { return m_levelsRevision; }
    bool levelsAvailable() const { return m_levelsAvailable; }
    QString selectedNodeId() const { return m_selectedNodeId; }
    QString selectedConnectionId() const { return m_selectedConnectionId; }
    QStringList selectedNodeIds() const { return m_selectedNodeIds; }
    QVariantMap selectedNodeInfo() const;
    QVariantMap selectedConnectionInfo() const;
    int highlightRevision() const { return m_highlightRevision; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void refreshLevels();
    Q_INVOKABLE void refreshLatency();
    Q_INVOKABLE void refreshEngineInfo();
    Q_INVOKABLE void setViewActive(bool active);
    Q_INVOKABLE void setPlaying(bool playing);
    Q_INVOKABLE void notifyInteraction(const QString& kind = QStringLiteral("routing grid"));

    Q_INVOKABLE void selectNode(const QString& id, bool additive = false);
    Q_INVOKABLE void selectConnection(const QString& id);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void toggleNodeSelection(const QString& id);
    Q_INVOKABLE void selectNodes(const QStringList& ids);
    Q_INVOKABLE void setSelectedNodeId(const QString& id);
    Q_INVOKABLE void setSelectedConnectionId(const QString& id);

    Q_INVOKABLE QVariantMap nodeInfo(const QString& id) const;
    Q_INVOKABLE QVariantMap connectionInfo(const QString& id) const;
    Q_INVOKABLE QVariantMap levelForNode(const QString& id) const;
    Q_INVOKABLE QVariantMap highlightForNode(const QString& id) const;
    Q_INVOKABLE QVariantMap highlightForConnection(const QString& id) const;
    Q_INVOKABLE double connectionDelay(const QString& id) const;
    Q_INVOKABLE int nodeLatency(const QString& id) const;
    Q_INVOKABLE QString nodeName(const QString& id) const;
    Q_INVOKABLE QString connectionSummary(const QString& id) const;
    Q_INVOKABLE QVariantMap compatibility(const QString& sourceNodeId, const QString& targetNodeId,
                                          const QString& kind) const;
    Q_INVOKABLE QStringList outgoingConnectionIds(const QString& nodeId) const;
    Q_INVOKABLE QStringList incomingConnectionIds(const QString& nodeId) const;
    Q_INVOKABLE int selectedCount() const { return m_selectedNodeIds.size() + (m_selectedConnectionId.isEmpty() ? 0 : 1); }

    Q_INVOKABLE void connectNodes(const QString& sourceNodeId, const QString& targetNodeId, const QString& kind,
                                  const QString& sendMode, double gainDb, qint64 targetEffectId, bool replaceDirect,
                                  const QString& connectionId = QString());
    Q_INVOKABLE void disconnectConnection(const QString& id);
    Q_INVOKABLE void setConnectionGain(const QString& id, double gainDb);
    Q_INVOKABLE void setConnectionEnabled(const QString& id, bool enabled);
    Q_INVOKABLE void setSendMode(const QString& id, const QString& mode);
    Q_INVOKABLE void moveNode(const QString& id, double x, double y);
    Q_INVOKABLE void setNodeColor(const QString& id, const QString& color);
    Q_INVOKABLE void createBus(const QString& name);
    Q_INVOKABLE void createReturn(const QString& name);
    Q_INVOKABLE void setTrackGain(qint64 trackId, double gainDb);
    Q_INVOKABLE void setTrackPan(qint64 trackId, double pan);
    Q_INVOKABLE void toggleTrackMute(qint64 trackId);
    Q_INVOKABLE void toggleTrackSolo(qint64 trackId);
    Q_INVOKABLE void setMasterGain(double gainDb);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    void reset();

signals:
    void routingChanged();
    void selectionChanged();
    void validationChanged();
    void latencyChanged();
    void levelsChanged();
    void engineInfoChanged();
    void highlightsChanged();
    void stateChanged();
    void actionFinished(bool ok, const QString& code, const QString& message);

private slots:
    void onSnapshotApplied(const QByteArray& snapshotJson);
    void onChangeSetApplied(const QByteArray& eventJson);
    void onSessionStateChanged();
    void onLevelsTimer();

private:
    struct RawNode {
        QString id;
        QString kind;
        QString type;
        QString name;
        QString trackKind;
        qint64 trackId = 0;
        QString color;
        double gainDb = 0.0;
        double pan = 0.0;
        bool mute = false;
        bool solo = false;
        QString instrumentKind;
        QString instrumentPreset;
        int chainLatencySamples = 0;
        QVariantList effects;
        QVariantList compressorEffectIds;
        QVariantList inputs;
        QVariantList outputs;
        QVariantMap metadata;
        bool hasExplicitPos = false;
        double x = 0.0;
        double y = 0.0;
    };
    struct RawEdge {
        QString id;
        QString source;
        QString target;
        QString type;
        double gainDb = 0.0;
        bool enabled = true;
        QString sendMode = QStringLiteral("post_fader");
        qint64 targetEffectId = 0;
        qint64 sourceTrackId = 0;
        qint64 targetTrackId = 0;
        QVariantMap metadata;
    };

    void applyDescribeResult(const daw::json::Value& result);
    void applyRoutingJson(const daw::json::Value& routingJson);
    void applyChangeSetChanges(const daw::json::Value& changes);
    void enrich();
    void rebuildOutgoingMaps();
    void updateSelectionAfterDataChange();
    void sendRoutingCommand(const QString& command, const daw::json::Value& params, bool mutating = true,
                            bool visualOnly = false);
    void sendTrackCommand(const QString& command, const daw::json::Value& params);
    void scheduleRefresh();
    void updateValidationText();
    void scheduleLatency();
    void scheduleEngineInfo();

    DispatcherClient* m_client = nullptr;
    ProjectController* m_project = nullptr;
    WorkspaceState* m_workspace = nullptr;
    AgentActivityController* m_agent = nullptr;
    QTimer* m_levelsTimer = nullptr;
    bool m_viewActive = false;
    bool m_playing = false;
    bool m_refreshScheduled = false;
    bool m_latencyScheduled = false;
    bool m_engineScheduled = false;

    QList<RawNode> m_rawNodes;
    QList<RawEdge> m_rawEdges;
    QHash<QString, QVariantMap> m_levels;
    QHash<QString, QStringList> m_outgoing;
    QHash<QString, QStringList> m_incoming;
    QHash<QString, qint64> m_edgeDelay;
    QHash<QString, int> m_nodeLatency;

    QVariantList m_nodes;
    QVariantList m_edges;
    QString m_selectedNodeId;
    QString m_selectedConnectionId;
    QStringList m_selectedNodeIds;
    bool m_valid = true;
    QString m_validationText = QStringLiteral("Routing valido");
    QStringList m_validationErrors;
    int m_revision = 0;
    int m_outputLatencySamples = 0;
    int m_sampleRate = 48000;
    int m_levelsRevision = 0;
    bool m_levelsAvailable = false;
    QVariantMap m_engineInfo;
    QString m_engineSummary = QStringLiteral("Motor en vivo no consultado");
    int m_highlightRevision = 0;
    int m_tickCounter = 0;
};

} // namespace daw::ui
