#pragma once
// WorkspaceState: estado de presentacion persistente en QSettings (vista activa,
// tema, geometria, paneles). Nunca escribe en el proyecto ni en el dispatcher.
#include <QObject>
#include <QString>
#include <QVariant>

class QSettings;

namespace daw::ui {

class WorkspaceState : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString activeView READ activeView WRITE setActiveView NOTIFY activeViewChanged)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY themeChanged)
    Q_PROPERTY(int windowWidth READ windowWidth WRITE setWindowWidth NOTIFY windowWidthChanged)
    Q_PROPERTY(int windowHeight READ windowHeight WRITE setWindowHeight NOTIFY windowHeightChanged)
    Q_PROPERTY(int leftPanelWidth READ leftPanelWidth WRITE setLeftPanelWidth NOTIFY leftPanelWidthChanged)
    Q_PROPERTY(int rightPanelWidth READ rightPanelWidth WRITE setRightPanelWidth NOTIFY rightPanelWidthChanged)
    Q_PROPERTY(QString preferredDevice READ preferredDevice WRITE setPreferredDevice NOTIFY preferredDeviceChanged)

public:
    explicit WorkspaceState(QObject* parent = nullptr);
    // Toma posesion de `settings` (util en tests con QSettings(IniFormat, archivo temporal)).
    explicit WorkspaceState(QSettings* settings, QObject* parent = nullptr);
    ~WorkspaceState() override;

    QString activeView() const { return m_activeView; }
    void setActiveView(const QString& value);
    QString theme() const { return m_theme; }
    void setTheme(const QString& value);
    int windowWidth() const { return m_windowWidth; }
    void setWindowWidth(int value);
    int windowHeight() const { return m_windowHeight; }
    void setWindowHeight(int value);
    int leftPanelWidth() const { return m_leftPanelWidth; }
    void setLeftPanelWidth(int value);
    int rightPanelWidth() const { return m_rightPanelWidth; }
    void setRightPanelWidth(int value);
    QString preferredDevice() const { return m_preferredDevice; }
    void setPreferredDevice(const QString& value);
    QVariant value(const QString& key, const QVariant& defaultValue = QVariant()) const;
    void setValue(const QString& key, const QVariant& value);

signals:
    void activeViewChanged();
    void themeChanged();
    void windowWidthChanged();
    void windowHeightChanged();
    void leftPanelWidthChanged();
    void rightPanelWidthChanged();
    void preferredDeviceChanged();

private:
    void loadDefaults();

    QSettings* m_settings = nullptr;
    QString m_activeView;
    QString m_theme;
    int m_windowWidth = 1280;
    int m_windowHeight = 760;
    int m_leftPanelWidth = 264;
    int m_rightPanelWidth = 320;
    QString m_preferredDevice;
};

} // namespace daw::ui
