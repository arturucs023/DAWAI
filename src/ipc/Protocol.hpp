#pragma once
// Versioned JSON-over-frame protocol helpers (Fase 2B.1).
#include "json/Json.hpp"
#include <cstdint>
#include <cstddef>
#include <string>

namespace daw::ipc {

inline constexpr int kProtocolVersion = 1;
inline constexpr uint32_t kMaxFrameBytes = 8u * 1024u * 1024u;
inline constexpr size_t kMaxCommandLength = 128;
inline constexpr size_t kMaxOpIdLength = 128;
inline constexpr size_t kMaxSessionTokenLength = 256;
inline constexpr size_t kMaxLabelLength = 128;
inline constexpr size_t kMaxRequestFieldCount = 16;

// Validates strict UTF-8 (no overlongs, no surrogates, no truncated sequences,
// no embedded NUL).
bool validateUtf8(const std::string& text, std::string& error);

// Strict JSON parse + UTF-8 validation. `out` is only modified on success.
bool parseJsonUtf8(const std::string& payload, json::Value& out, std::string& error);

json::Value errorJson(const std::string& code, const std::string& message, const std::string& field = "",
                      bool retryable = false);
json::Value errorJson(const std::string& code, const std::string& message, const std::string& field,
                      bool retryable, const json::Value& details);

// Length-prefixed frame encoding (4-byte little-endian length + payload).
bool encodeFrame(const std::string& payload, std::string& out, std::string& error, uint32_t maxBytes = kMaxFrameBytes);
bool decodeFrameLength(const unsigned char header[4], uint32_t& length, std::string& error,
                       uint32_t maxBytes = kMaxFrameBytes);

} // namespace daw::ipc
