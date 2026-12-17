#pragma once
// Canonical path validation and revocable directory grants (Fase 2B.1).
// Windows-first; no Qt. Used by Dispatcher (standalone) and the shared-core daemon.
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace daw::core {

struct CanonicalPath {
    bool ok = false;
    std::string path;   // canonical UTF-8 path (display/use)
    std::string error;
};

// Canonicalizes a path: rejects NUL, extended/device prefixes and ADS/alternate
// colons, resolves relative paths, traversal, symlinks and junctions via
// weakly_canonical on the existing prefix.
CanonicalPath canonicalizePath(const std::string& input);

// Case-insensitive (Windows) containment test on canonical paths.
bool pathWithinDirectory(const std::string& canonicalPath, const std::string& canonicalDirectory);

// Canonicalizes `input` and checks it against canonical allowed directories.
bool pathAllowedByDirs(const std::string& input, const std::vector<std::string>& allowedDirs,
                       std::string& canonicalOut, std::string& error);

struct PathGrantInfo {
    std::string id;
    std::string canonicalPath;
    int64_t expiresAtEpochMs = 0; // 0 = no expiry
};

class PathGrants {
public:
    PathGrants() = default;
    PathGrants(const PathGrants&) = delete;
    PathGrants& operator=(const PathGrants&) = delete;

    bool add(const std::string& rawPath, int64_t ttlSeconds, std::string& canonicalOut,
             std::string& grantId, std::string& error);
    bool revoke(const std::string& grantId, std::string& error);
    void clear();
    std::vector<PathGrantInfo> list() const;       // excludes expired grants
    std::vector<std::string> allowedDirs() const;  // active canonical dirs

private:
    struct Grant {
        std::string id;
        std::string canonicalPath;
        int64_t expiresAtEpochMs = 0;
    };
    static bool expired(const Grant& g);
    mutable std::mutex mutex_;
    std::vector<Grant> grants_;
    uint64_t nextId_ = 1;
};

} // namespace daw::core
