#include "Interfaces.hpp"

#include <physfs.h>
#include <spdlog/spdlog.h>

#include <cstdio>
#include <string>

namespace BRITE::UI::Detail {

double SystemInterface::GetElapsedTime() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count();
}

bool SystemInterface::LogMessage(Rml::Log::Type type, const Rml::String& message) {
    switch (type) {
    case Rml::Log::LT_ERROR:
    case Rml::Log::LT_ASSERT:
        spdlog::error("UI: {}", message);
        break;
    case Rml::Log::LT_WARNING:
        spdlog::warn("UI: {}", message);
        break;
    case Rml::Log::LT_DEBUG:
        spdlog::debug("UI: {}", message);
        break;
    default:
        spdlog::info("UI: {}", message);
        break;
    }
    return true; // never break into a debugger: the log line is the report
}

Rml::FileHandle FileInterface::Open(const Rml::String& path) {
    // RmlUi joins a relative link to its document's own path, which may leave a "./" in front.
    std::string physfsPath = path;
    while (physfsPath.rfind("./", 0) == 0)
        physfsPath.erase(0, 2);
    if (!PHYSFS_isInit()) {
        spdlog::error("UI: cannot read '{}': PhysicsFS is not started", physfsPath);
        return 0;
    }
    PHYSFS_File* file = PHYSFS_openRead(physfsPath.c_str());
    if (file == nullptr) {
        spdlog::warn("UI: no file '{}' in what is mounted ({})", physfsPath,
                     PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()));
        return 0;
    }
    return reinterpret_cast<Rml::FileHandle>(file);
}

void FileInterface::Close(Rml::FileHandle file) {
    PHYSFS_close(reinterpret_cast<PHYSFS_File*>(file));
}

size_t FileInterface::Read(void* buffer, size_t size, Rml::FileHandle file) {
    const PHYSFS_sint64 read = PHYSFS_readBytes(reinterpret_cast<PHYSFS_File*>(file), buffer, size);
    return read < 0 ? 0 : static_cast<size_t>(read);
}

bool FileInterface::Seek(Rml::FileHandle file, long offset, int origin) {
    PHYSFS_File* f = reinterpret_cast<PHYSFS_File*>(file);
    PHYSFS_sint64 to = offset;
    if (origin == SEEK_CUR)
        to += PHYSFS_tell(f);
    else if (origin == SEEK_END)
        to += PHYSFS_fileLength(f);
    return to >= 0 && PHYSFS_seek(f, static_cast<PHYSFS_uint64>(to)) != 0;
}

size_t FileInterface::Tell(Rml::FileHandle file) {
    const PHYSFS_sint64 at = PHYSFS_tell(reinterpret_cast<PHYSFS_File*>(file));
    return at < 0 ? 0 : static_cast<size_t>(at);
}

size_t FileInterface::Length(Rml::FileHandle file) {
    const PHYSFS_sint64 length = PHYSFS_fileLength(reinterpret_cast<PHYSFS_File*>(file));
    return length < 0 ? 0 : static_cast<size_t>(length);
}

} // namespace BRITE::UI::Detail
