#pragma once
// FxGridController (Fase 2B.6): fachada reactiva del dispositivo FX Grid para
// el editor modular. Toda mutacion pasa por comandos fxgrid.* del Dispatcher;
// el modelo se reconstruye desde fxgrid.describe / ChangeSets / snapshot y la
// telemetria de niveles se consulta por separado sin generar ChangeSets.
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

class FxGridController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool isFxGridController READ isFxGridController CONSTANT)
    Q_PROPERTY(QVariantList instances READ instances NOTIFY instancesChanged)
    Q_PROPERTY(QString currentInstanceId READ currentInstanceId WRITE setCurrentInstanceId NOTIFY instanceChanged)
    Q_PROPERTY(QString currentInstanceName READ currentInstanceName NOTIFY instanceChanged)
    Q_PROPERTY(bool currentBypass READ currentBypass NOTIFY instanceChanged)
    Q_PROPERTY(QString presetId READ presetId NOTIFY instanceChanged)
    Q_PROPERTY(QVariantList nodeTypes READ nodeTypes NOTIFY nodeTypesChanged)
    Q_PROPERTY(QStringList nodeCategories READ nodeCategories NOTIFY nodeTypesChanged)
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY graphChanged)
    Q_PROPERTY(QVariantList connections READ connections NOTIFY graphChanged)
    Q_PROPERTY(int nodeCount READ nodeCount NOTIFY graphChanged)
    Q_PROPERTY(int connectionCount READ connectionCount NOTIFY graphChanged)
    Q_PROPERTY(QVariantList macros READ macros NOTIFY macrosChanged)
    Q_PROPERTY(QVariantList automationLanes READ automationLanes NOTIFY automationChanged)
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
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)

public:
    FxGridController(DispatcherClient* client, ProjectController* project, WorkspaceState* workspace,
                     QObject* parent = nullptr);
    ~FxGridController() override;

    void setAgentActivity(AgentActivityController* agent);

    bool isFxGridController() const { return true; }
    QVariantList instances() const { return m_instances; }
    QString currentInstanceId() const { return m_currentInstanceId; }
    void setCurrentInstanceId(const QString& id) { selectInstance(id); }
    QString currentInstanceName() const { return m_currentName; }
    bool currentBypass() const { return m_currentBypass; }
    QString presetId() const { return m_presetId; }
    QVariantList nodeTypes() const { return m_nodeTypes; }
    QStringList nodeCategories() const { return m_nodeCategories; }
    QVariantList nodes() const { return m_nodes; }
    QVariantList connections() const { return m_edges; }
    int nodeCount() const { return m_nodes.size(); }
    int connectionCount() const { return m_edges.size(); }
    QVariantList macros() const { return m_macros; }
    QVariantList automationLanes() const { return m_projectLanes; }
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
    QString statusMessage() const { return m_statusMessage; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void refreshInstances();
    Q_INVOKABLE void refreshNodeTypes();
    Q_INVOKABLE void refreshLevels();
    Q_INVOKABLE void refreshLatency();
    Q_INVOKABLE void refreshEngineInfo();
    Q_INVOKABLE void refreshAutomation();
    Q_INVOKABLE void selectInstance(const QString& id);
    Q_INVOKABLE void setViewActive(bool active);
    Q_INVOKABLE void setPlaying(bool playing);
    Q_INVOKABLE void notifyInteraction(const QString& kind = QStringLiteral("fx grid"));

    Q_INVOKABLE void selectNode(const QString& id, bool additive = false);
    Q_INVOKABLE void selectConnection(const QString& id);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void toggleNodeSelection(const QString& id);
    Q_INVOKABLE void selectNodes(const QStringList& ids);
    Q_INVOKABLE void setSelectedNodeId(const QString& id);
    Q_INVOKABLE void setSelectedConnectionId(const QString& id);

    Q_INVOKABLE QVariantMap nodeInfo(const QString& id) const;
    Q_INVOKABLE QVariantMap connectionInfo(const QString& id) const;
    Q_INVOKABLE QVariantList modulationForNode(const QString& nodeId) const;
    Q_INVOKABLE QVariantList automationForNode(const QString& nodeId) const;
    Q_INVOKABLE QVariantList automationForParameter(const QString& nodeId, const QString& paramId) const;
    Q_INVOKABLE QVariantMap automationForMacro(const QString& macroId) const;
    Q_INVOKABLE QVariantMap levelForNode(const QString& id) const;
    Q_INVOKABLE QVariantMap highlightForNode(const QString& id) const;
    Q_INVOKABLE QVariantMap highlightForConnection(const QString& id) const;
    Q_INVOKABLE QVariantMap compatibilityPorts(const QString& sourceNodeId, const QString& sourcePort,
                                              const QString& targetNodeId, const QString& targetPort) const;
    Q_INVOKABLE QVariantMap compatibility(const QString& sourceNodeId, const QString& targetNodeId,
                                          const QString& kind = QString()) const;
    Q_INVOKABLE QStringList outgoingConnectionIds(const QString& nodeId) const;
    Q_INVOKABLE QStringList incomingConnectionIds(const QString& nodeId) const;
    Q_INVOKABLE QString nodeName(const QString& id) const;
    Q_INVOKABLE QString connectionSummary(const QString& id) const;
    Q_INVOKABLE QStringList parameterIds(const QString& nodeId) const;
    Q_INVOKABLE QVariantMap parameterInfo(const QString& nodeId, const QString& paramId) const;
    Q_INVOKABLE QVariantList nodeTypeFilter(const QString& search, const QString& category) const;
    Q_INVOKABLE QString categoryColor(const QString& category) const;
    Q_INVOKABLE QVariantList portsForNode(const QString& nodeId, bool outputs) const;
    Q_INVOKABLE QVariantMap defaultPositionForNewNode() const;

    Q_INVOKABLE void connectPorts(const QString& sourceNodeId, const QString& sourcePort,
                                  const QString& targetNodeId, const QString& targetPort,
                                  const QString& edgeId = QString());
    Q_INVOKABLE void disconnectConnection(const QString& id);
    Q_INVOKABLE void removeNode(const QString& id);
    Q_INVOKABLE void removeSelected();
    Q_INVOKABLE void moveNode(const QString& id, double x, double y);
    Q_INVOKABLE void setNodeColor(const QString& id, const QString& color);
    Q_INVOKABLE void addNodeAt(const QString& typeId, double x, double y);
    Q_INVOKABLE void addNodeFromLibrary(const QString& typeId, double x = -1, double y = -1);
    Q_INVOKABLE void copyNode(const QString& id);
    Q_INVOKABLE void pasteNode();
    Q_INVOKABLE void duplicateNode(const QString& id);
    Q_INVOKABLE void setParameter(const QString& nodeId, const QString& paramId, const QVariant& value);
    Q_INVOKABLE void setNodeBypass(const QString& nodeId, bool bypass);
    Q_INVOKABLE void setBypass(bool bypass);
    Q_INVOKABLE void createMacro(const QString& name);
    Q_INVOKABLE void renameMacro(const QString& macroId, const QString& name);
    Q_INVOKABLE void mapMacro(const QString& macroId, const QString& nodeId, const QString& paramId);
    Q_INVOKABLE void setMacro(const QString& macroId, double value);
    Q_INVOKABLE void setInstanceName(const QString& name);
    Q_INVOKABLE void savePreset(const QString& path, const QString& presetId, const QString& name,
                                const QString& description, const QString& category, bool overwrite);
    Q_INVOKABLE void loadPreset(const QString& path, const QString& name = QString());
    Q_INVOKABLE void createInstance(qint64 trackId, const QString& name);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    void reset();

signals:
    void instancesChanged();
    void instanceChanged();
    void nodeTypesChanged();
    void graphChanged();
    void macrosChanged();
    void automationChanged();
    void selectionChanged();
    void validationChanged();
    void latencyChanged();
    void levelsChanged();
    void engineInfoChanged();
    void highlightsChanged();
    void stateChanged();
    void statusChanged();
    // Nombres compatibles con GraphCanvasItem (mismo contrato que RoutingController).
    void routingChanged();
    void actionFinished(bool ok, const QString& code, const QString& message);

private slots:
    void onSnapshotApplied(const QByteArray& snapshotJson);
    void onChangeSetApplied(const QByteArray& eventJson);
    void onSessionStateChanged();
    void onLevelsTimer();

private:
    struct RawNode {
        QString id, typeId, type, name, category, description;
        int typeVersion = 1;
        bool bypass = false;
        double x = 0, y = 0, width = 214, height = 104;
        QVariantMap metadata;
        QVariantList parameters, ports, inputs, outputs, controls;
        bool hasExplicitPos = false;
        int latencySamples = 0;
    };
    struct RawEdge {
        QString id, source, target, fromPort, toPort, signalType;
        bool feedback = false;
        double feedbackGain = 1.0;
        double delaySamples = 0;
        QVariantMap metadata;
    };

    void applyDescribeResult(const daw::json::Value& result);
    void applyGraph(const daw::json::Value& graph);
    void applyInspectResult(const daw::json::Value& result);
    void enrich();
    void updateSelectionAfterDataChange();
    void updateValidationText();
    void scheduleRefresh();
    void scheduleLatency();
    void scheduleEngineInfo();
    void scheduleAutomation();
    void sendCommand(const QString& command, const daw::json::Value& params, bool mutating = true,
                     bool visualOnly = false, bool affectsInstances = false);
    void setStatus(const QString& message);

    DispatcherClient* m_client = nullptr;
    ProjectController* m_project = nullptr;
    WorkspaceState* m_workspace = nullptr;
    AgentActivityController* m_agent = nullptr;
    QTimer* m_levelsTimer = nullptr;
    bool m_viewActive = false;
    bool m_playing = false;
    bool m_refreshScheduled = false;
    bool m_engineScheduled = false;
    bool m_automationScheduled = false;
    int m_tickCounter = 0;
    int m_revision = 0;
    int m_sampleRate = 48000;
    qint64 m_currentTrackId = -1;
    qint64 m_currentEffectId = 0;

    QList<RawNode> m_rawNodes;
    QList<RawEdge> m_rawEdges;
    QHash<QString, QVariantMap> m_levels;
    QHash<QString, QStringList> m_outgoing;
    QHash<QString, QStringList> m_incoming;
    QHash<QString, QVariantList> m_paramsByNode;

    QVariantList m_instances;
    QVariantList m_nodeTypes;
    QStringList m_nodeCategories;
    QVariantList m_nodes;
    QVariantList m_edges;
    QVariantList m_macros;
    QVariantList m_graphLanes;
    QVariantList m_projectLanes;
    QString m_currentInstanceId;
    QString m_currentName;
    QString m_presetId;
    bool m_currentBypass = false;
    bool m_valid = true;
    QString m_validationText = QStringLiteral("FX Grid valido");
    QStringList m_validationErrors;
    int m_outputLatencySamples = 0;
    bool m_levelsAvailable = false;
    int m_levelsRevision = 0;
    QVariantMap m_engineInfo;
    QString m_engineSummary = QStringLiteral("Motor en vivo no consultado");
    int m_highlightRevision = 0;
    QString m_selectedNodeId;
    QString m_selectedConnectionId;
    QStringList m_selectedNodeIds;
    QString m_statusMessage;
    QVariantMap m_copiedNode;
};

} // namespace daw::ui
