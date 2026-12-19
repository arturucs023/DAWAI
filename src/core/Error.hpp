#pragma once
// Error estructurado comǧn del nǧcleo (Fase 1/2B). Separado para permitir que
// modelos (FxGridModel) y Project compartan el tipo sin dependencias circulares.
#include "json/Json.hpp"
#include <string>

namespace daw::core {

struct Error {
    std::string code;
    std::string message;
    std::string field;
    bool retryable = false;
    json::Value details = json::Value::null();
};

inline Error validationError(const std::string& code, const std::string& msg, const std::string& field = "") {
    return Error{code, msg, field, false};
}

} // namespace daw::core
