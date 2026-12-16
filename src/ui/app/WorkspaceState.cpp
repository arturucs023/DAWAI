#include "ui/app/WorkspaceState.hpp"

#include <QSettings>
#include <algorithm>

namespace daw::ui {

WorkspaceState::WorkspaceState(QObject* parent)
    : WorkspaceState(new QSettings(), parent) {}

WorkspaceState::WorkspaceState(QSettings* settings, QObject* parent)
    : QObject(parent)
    , m_settings(settings ? settings : new QSettings()) {
    if (!m_settings->parent()) m_settings->setParent(this);
    loadDefaults();
}

WorkspaceState::~WorkspaceState() = default;

void WorkspaceState::loadDefaults() {
    m_activeView = m_settings->value(QStringLiteral("workspace/activeView"), QStringLiteral("shell")).toString();
    m_theme = m_settings->value(QStringLiteral("workspace/theme"), QStringLiteral("dark")).toString();
    if (m_theme != QStringLiteral("dark")) m_theme = QStringLiteral("dark"); // tema claro no validado aun
    m_windowWidth = std::clamp(m_settings->value(QStringLiteral("workspace/windowWidth"), 1280).toInt(), 960, 7680);
    m_windowHeight = std::clamp(m_settings->value(QStringLiteral("workspace/windowHeight"), 760).toInt(), 600, 4320);
    m_leftPanelWidth = std::clamp(m_settings->value(QStringLiteral("workspace/leftPanelWidth"), 264).toInt(), 180, 640);
    m_rightPanelWidth = std::clamp(m_settings->value(QStringLiteral("workspace/rightPanelWidth"), 320).toInt(), 200, 720);
    m_preferredDevice = m_settings->value(QStringLiteral("workspace/preferredDevice"), QString()).toString();
}

void WorkspaceState::setActiveView(const QString& value) {
    if (m_activeView == value) return;
    m_activeView = value;
    m_settings->setValue(QStringLiteral("workspace/activeView"), value);
    emit activeViewChanged();
}

void WorkspaceState::setTheme(const QString& value) {
    const QString normalized = value == QStringLiteral("light") ? QStringLiteral("light") : QStringLiteral("dark");
    if (m_theme == normalized) return;
    m_theme = normalized;
    m_settings->setValue(QStringLiteral("workspace/theme"), normalized);
    emit themeChanged();
}

void WorkspaceState::setWindowWidth(int value) {
    value = std::clamp(value, 960, 7680);
    if (m_windowWidth == value) return;
    m_windowWidth = value;
    m_settings->setValue(QStringLiteral("workspace/windowWidth"), value);
    emit windowWidthChanged();
}

void WorkspaceState::setWindowHeight(int value) {
    value = std::clamp(value, 600, 4320);
    if (m_windowHeight == value) return;
    m_windowHeight = value;
    m_settings->setValue(QStringLiteral("workspace/windowHeight"), value);
    emit windowHeightChanged();
}

void WorkspaceState::setLeftPanelWidth(int value) {
    value = std::clamp(value, 180, 640);
    if (m_leftPanelWidth == value) return;
    m_leftPanelWidth = value;
    m_settings->setValue(QStringLiteral("workspace/leftPanelWidth"), value);
    emit leftPanelWidthChanged();
}

void WorkspaceState::setRightPanelWidth(int value) {
    value = std::clamp(value, 200, 720);
    if (m_rightPanelWidth == value) return;
    m_rightPanelWidth = value;
    m_settings->setValue(QStringLiteral("workspace/rightPanelWidth"), value);
    emit rightPanelWidthChanged();
}

void WorkspaceState::setPreferredDevice(const QString& value) {
    if (m_preferredDevice == value) return;
    m_preferredDevice = value;
    m_settings->setValue(QStringLiteral("workspace/preferredDevice"), value);
    emit preferredDeviceChanged();
}

QVariant WorkspaceState::value(const QString& key, const QVariant& defaultValue) const {
    return m_settings->value(key, defaultValue);
}

void WorkspaceState::setValue(const QString& key, const QVariant& value) {
    m_settings->setValue(key, value);
}

} // namespace daw::ui
