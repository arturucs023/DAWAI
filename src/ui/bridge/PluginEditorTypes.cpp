#include "ui/bridge/PluginEditorTypes.hpp"

#include <algorithm>
#include <chrono>

namespace daw::ui {

bool waitForEditorCall(const std::shared_ptr<EditorCallState>& state,
                       const std::shared_ptr<std::atomic<bool>>& abortFlag,
                       int timeoutMs,
                       std::string& errorOut) {
    if (!state) {
        errorOut = "estado de editor nulo";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(1, timeoutMs));
    std::unique_lock<std::mutex> lk(state->mutex);
    while (!state->done) {
        if (abortFlag && abortFlag->load(std::memory_order_acquire)) {
            state->cancelled = true;
            errorOut = "peticion de editor cancelada por cierre de la aplicacion";
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            state->cancelled = true;
            errorOut = "tiempo de espera agotado esperando al hilo GUI para el editor del plugin";
            return false;
        }
        const auto slice = std::min(std::chrono::milliseconds(25),
                                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now));
        state->cv.wait_for(lk, std::max(std::chrono::milliseconds(1), slice));
    }
    if (state->cancelled) {
        errorOut = state->error.empty() ? "peticion de editor cancelada" : state->error;
        return false;
    }
    if (!state->ok) {
        errorOut = state->error;
        return false;
    }
    return true;
}

} // namespace daw::ui
