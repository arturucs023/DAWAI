#pragma once
// Tipos compartidos del puente Qt <-> Dispatcher (Fase 2).
// No contienen logica musical: solo describen solicitudes, respuestas y
// tokens de cancelacion que cruzan el limite GUI (hilo Qt) <-> ControlWorker.
#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <atomic>
#include <cstdint>
#include <memory>

namespace daw::ui {

enum class RequestPriority : int {
    Background = -5,
    Normal = 0,
    Interactive = 10,
};

// Token de cancelacion cooperativa propiedad de DispatcherClient y compartido
// con el evento encolado en ControlWorker. El worker lo consulta antes de
// ejecutar; una solicitud ya iniciada no se interrumpe (el Dispatcher es serial).
struct CancelToken {
    std::atomic<bool> cancelled{false};
};

struct RequestOptions {
    QString coalesceKey;                 // si otra solicitud pendiente tiene la misma clave, se cancela
    RequestPriority priority = RequestPriority::Normal;
    bool confirmedDestructive = false;   // concede permiso delete + confirm tras aprobacion explicita
    bool userConfirmed = false;          // confirm=true sin conceder delete (p. ej. project.load sobre proyecto no vacio)
    bool simulate = false;               // dry-run del dispatcher (sin mutar proyecto)
    bool notifyOnError = true;           // la UI puede mostrar toast de error
    QString grantDirectory;              // directorio concedido por accion explicita del usuario antes del comando
};

struct BridgeReply {
    quint64 id = 0;
    bool ok = false;
    bool cancelled = false;
    bool notifyOnError = true;
    QByteArray resultJson;               // JSON UTF-8 del resultado cuando ok == true
    QString errorCode;
    QString errorMessage;
    QString errorField;
    qint64 stateVersion = 0;
    double durationMs = 0.0;
};

} // namespace daw::ui

Q_DECLARE_METATYPE(daw::ui::BridgeReply)
