#include "ipc/Protocol.hpp"

namespace daw::ipc {

bool validateUtf8(const std::string& text, std::string& error) {
    const unsigned char* s = reinterpret_cast<const unsigned char*>(text.data());
    const size_t n = text.size();
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        if (c == 0) { error = "NUL en texto UTF-8"; return false; }
        if (c < 0x80) { ++i; continue; }
        int need = 0;
        unsigned int cp = 0;
        if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07; }
        else { error = "secuencia UTF-8 invalida"; return false; }
        if (i + static_cast<size_t>(need) >= n) {
            error = "secuencia UTF-8 truncada"; return false;
        }
        for (int k = 1; k <= need; ++k) {
            unsigned char cc = s[i + static_cast<size_t>(k)];
            if ((cc & 0xC0) != 0x80) { error = "continuacion UTF-8 invalida"; return false; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (need == 1 && cp < 0x80) { error = "UTF-8 sobrelargo"; return false; }
        if (need == 2 && cp < 0x800) { error = "UTF-8 sobrelargo"; return false; }
        if (need == 3 && cp < 0x10000) { error = "UTF-8 sobrelargo"; return false; }
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { error = "punto de codigo UTF-8 invalido"; return false; }
        i += static_cast<size_t>(need) + 1;
    }
    return true;
}

bool parseJsonUtf8(const std::string& payload, json::Value& out, std::string& error) {
    if (!validateUtf8(payload, error)) return false;
    auto parsed = json::parse(payload);
    if (!parsed.value) { error = parsed.error.empty() ? "JSON invalido" : parsed.error; return false; }
    out = std::move(*parsed.value);
    return true;
}

json::Value errorJson(const std::string& code, const std::string& message, const std::string& field,
                      bool retryable) {
    return errorJson(code, message, field, retryable, json::Value::null());
}

json::Value errorJson(const std::string& code, const std::string& message, const std::string& field,
                      bool retryable, const json::Value& details) {
    json::Value e = json::Value::object();
    e.set("code", json::Value::str(code));
    e.set("message", json::Value::str(message));
    if (!field.empty()) e.set("field", json::Value::str(field));
    e.set("retryable", json::Value::boolean(retryable));
    if (!details.isNull()) e.set("details", details);
    return e;
}

bool encodeFrame(const std::string& payload, std::string& out, std::string& error, uint32_t maxBytes) {
    if (payload.size() > maxBytes) { error = "FRAME_TOO_LARGE"; return false; }
    const uint32_t len = static_cast<uint32_t>(payload.size());
    out.resize(4 + payload.size());
    out[0] = static_cast<char>(len & 0xFF);
    out[1] = static_cast<char>((len >> 8) & 0xFF);
    out[2] = static_cast<char>((len >> 16) & 0xFF);
    out[3] = static_cast<char>((len >> 24) & 0xFF);
    if (!payload.empty()) memcpy(out.data() + 4, payload.data(), payload.size());
    return true;
}

bool decodeFrameLength(const unsigned char header[4], uint32_t& length, std::string& error, uint32_t maxBytes) {
    length = static_cast<uint32_t>(header[0]) | (static_cast<uint32_t>(header[1]) << 8) |
             (static_cast<uint32_t>(header[2]) << 16) | (static_cast<uint32_t>(header[3]) << 24);
    if (length == 0) { error = "FRAME_EMPTY"; return false; }
    if (length > maxBytes) { error = "FRAME_TOO_LARGE"; return false; }
    return true;
}

} // namespace daw::ipc
