#pragma once
// Politica de permisos de la GUI Qt sobre el Dispatcher existente.
// Contexto base minimo (read, edit, file, export), sin delete y sin confirm;
// delete/confirm solo se conceden cuando la UI ha pedido confirmacion explicita
// al usuario para una operacion destructiva (RequestOptions.confirmedDestructive).
#include "core/Commands.hpp"
#include "ui/bridge/BridgeTypes.hpp"
#include <QString>

namespace daw::ui {

struct PermissionDecision {
    daw::core::CallContext context;
    bool deleteGranted = false;
    bool confirmGranted = false;
};

class PermissionPolicy {
public:
    static constexpr const char* kActor = "studio-gui";

    // Construye el CallContext para `command` segun la spec registrada.
    static PermissionDecision build(const daw::core::Dispatcher& dispatcher,
                                    const QString& command,
                                    const RequestOptions& options);

    // Indica si el comando requiere permiso delete o confirmacion destructiva
    // (util para que la UI sepa cuando debe pedir confirmacion).
    static bool requiresDeletePermission(const daw::core::Dispatcher& dispatcher, const QString& command);
    static bool isDestructive(const daw::core::Dispatcher& dispatcher, const QString& command);
};

} // namespace daw::ui
