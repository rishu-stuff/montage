// Montage — a mutex for each file or folder, for what this process's own threads read and write one at a time. A thread
// that holds one while a drive does not answer (a network share gone away) keeps nobody off the files of other drives.
#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace montage {

// The one of `path` (as it is written: give the same file the same way). It stays for as long as the process runs.
inline std::recursive_mutex& pathMutex(const std::string& path) {
    // (never destroyed: a thread left with a drive that does not answer may still hold one as the process ends)
    static auto* const which = new std::mutex;
    static auto* const all = new std::map<std::string, std::unique_ptr<std::recursive_mutex>>;
    std::lock_guard lock(*which);
    auto& m = (*all)[path];
    if (!m) m = std::make_unique<std::recursive_mutex>();
    return *m;
}

}  // namespace montage
