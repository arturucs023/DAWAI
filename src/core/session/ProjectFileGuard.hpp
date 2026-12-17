#pragma once
// File stamps (external modification detection) and cooperative cross-process
// project path leases (Fase 2B.1).
//
// The lease is a short per-operation lock for standalone Dispatchers and a
// long-lived lock for daemon ProjectSessions (one session per project path).
// It is based on an exclusive handle on a lock file under
// %LOCALAPPDATA%\DAWAI\locks (or the temp directory as fallback). The OS
// releases the lease automatically if the process crashes; stale lock files
// are harmless because the next opener reuses them. This is a cooperative lock
// for DAWAI processes; the content stamp also detects edits made by other
// applications that ignore the lock.
#include <cstdint>
#include <memory>
#include <string>

namespace daw::core {

struct FileStamp {
    bool valid = false;
    std::string canonicalPath;
    uint64_t size = 0;
    int64_t lastWrite100ns = 0;
    std::string sha256; // lowercase hex
};

bool projectFileExists(const std::string& canonicalPath);
bool computeFileStamp(const std::string& canonicalPath, FileStamp& out, std::string& error);
bool sameCanonicalPath(const std::string& a, const std::string& b);
bool sameFileStamp(const FileStamp& a, const FileStamp& b);

class ProjectFileLease {
public:
    ProjectFileLease();
    ~ProjectFileLease();
    ProjectFileLease(const ProjectFileLease&) = delete;
    ProjectFileLease& operator=(const ProjectFileLease&) = delete;
    ProjectFileLease(ProjectFileLease&& other) noexcept;
    ProjectFileLease& operator=(ProjectFileLease&& other) noexcept;

    // Acquires an exclusive cross-process lease for a canonical project path.
    // Returns false with busy=true when another live lease exists, or busy=false
    // for other errors (lock directory/file could not be created).
    bool acquire(const std::string& canonicalPath, bool& busy, std::string& error);
    void release();
    bool held() const { return handle_ != nullptr; }
    const std::string& canonicalPath() const { return canonicalPath_; }

private:
    void* handle_ = nullptr; // HANDLE
    std::string canonicalPath_;
    std::string lockPath_;
};

} // namespace daw::core
