#include "ui/bridge/BridgeTypes.hpp"

namespace daw::ui {

QString connectionStateKey(ConnectionState state) {
    switch (state) {
    case ConnectionState::Standalone: return QStringLiteral("standalone");
    case ConnectionState::Connecting: return QStringLiteral("connecting");
    case ConnectionState::Connected: return QStringLiteral("connected");
    case ConnectionState::Reconnecting: return QStringLiteral("reconnecting");
    case ConnectionState::Disconnected: return QStringLiteral("disconnected");
    case ConnectionState::SessionClosed: return QStringLiteral("session_closed");
    case ConnectionState::DaemonUnavailable: return QStringLiteral("daemon_unavailable");
    case ConnectionState::AuthError: return QStringLiteral("auth_error");
    case ConnectionState::VersionIncompatible: return QStringLiteral("version_incompatible");
    case ConnectionState::Error: return QStringLiteral("error");
    }
    return QStringLiteral("error");
}

QString connectionStateLabel(ConnectionState state) {
    switch (state) {
    case ConnectionState::Standalone: return QStringLiteral("Standalone");
    case ConnectionState::Connecting: return QStringLiteral("Conectando");
    case ConnectionState::Connected: return QStringLiteral("Conectado");
    case ConnectionState::Reconnecting: return QStringLiteral("Reconectando");
    case ConnectionState::Disconnected: return QStringLiteral("Desconectado");
    case ConnectionState::SessionClosed: return QStringLiteral("Sesion cerrada");
    case ConnectionState::DaemonUnavailable: return QStringLiteral("Daemon no disponible");
    case ConnectionState::AuthError: return QStringLiteral("Error de autenticacion");
    case ConnectionState::VersionIncompatible: return QStringLiteral("Version incompatible");
    case ConnectionState::Error: return QStringLiteral("Error");
    }
    return QStringLiteral("Error");
}

} // namespace daw::ui
