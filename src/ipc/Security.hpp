#pragma once
// Cryptographic token generation and constant-time comparison (Windows CNG).
#include <cstddef>
#include <string>

namespace daw::ipc {

std::string generateSecureToken(size_t bytes = 32);
bool constantTimeEquals(const std::string& a, const std::string& b);
bool isValidTokenFormat(const std::string& token);

// Creates/overwrites a local file whose DACL grants access only to the current
// user (plus SYSTEM) and protects the DACL from inheritance.
bool writePrivateFileUtf8(const std::string& path, const std::string& content, std::string& error);
bool restrictFileToCurrentUser(const std::string& path, std::string& error);

} // namespace daw::ipc
