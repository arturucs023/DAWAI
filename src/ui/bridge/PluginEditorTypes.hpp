#pragma once
// Tipos compartidos entre ControlWorker (hilo control) y PluginEditorBridge
// (hilo GUI) para abrir/cerrar editores nativos de plugins sin
// BlockingQueuedConnection y con tiempo de espera acotado.
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>

namespace daw::audio {
class WasapiEngine;
}

namespace daw::ui {

// Puerta de acceso al WasapiEngine propiedad del worker. El worker solo
// invalida el puntero bajo mutex antes de destruir el engine; el hilo GUI solo
// invoca metodos del engine mientras sostiene el mutex y engineValid == true.
struct EditorGate {
    std::mutex mutex;
    daw::audio::WasapiEngine* engine = nullptr;
    bool engineValid = false;
};

// Estado de una peticion openEditor/closeEditor lanzada al hilo GUI. El worker
// espera con timeout; nunca se usa BlockingQueuedConnection.
struct EditorCallState {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    bool cancelled = false;
    bool ok = false;
    std::string error;
};

// Espera a que el hilo GUI complete `state` o a que se cancele/agote el tiempo.
// Devuelve true si se completo; en timeout/cancelacion marca cancelled y
// devuelve false con `errorOut` relleno. Funcion libre para poder probarla sin
// plugins reales (test de ausencia de deadlock).
bool waitForEditorCall(const std::shared_ptr<EditorCallState>& state,
                       const std::shared_ptr<std::atomic<bool>>& abortFlag,
                       int timeoutMs,
                       std::string& errorOut);

} // namespace daw::ui
