#pragma once
// RmlUi's system and file interfaces for the UI module: time and the log, and every file RmlUi reads.

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <chrono>

namespace BRITE::UI::Detail {

/// Time since the module started, from a steady clock; RmlUi's log lines into BRITE's log (spdlog), each starting
/// "UI:".
class SystemInterface final : public Rml::SystemInterface {
  public:
    double GetElapsedTime() override;
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;

  private:
    std::chrono::steady_clock::time_point m_start = std::chrono::steady_clock::now();
};

/// Every file RmlUi opens -- documents, stylesheets, templates, fonts, images -- read through PhysicsFS, so whatever is
/// mounted answers: a folder, or a packed archive such as assets.pak. A path is PhysicsFS's: relative to the mounts,
/// '/' between its parts, no "." or "..". Read-only.
class FileInterface final : public Rml::FileInterface {
  public:
    Rml::FileHandle Open(const Rml::String& path) override;
    void Close(Rml::FileHandle file) override;
    size_t Read(void* buffer, size_t size, Rml::FileHandle file) override;
    bool Seek(Rml::FileHandle file, long offset, int origin) override;
    size_t Tell(Rml::FileHandle file) override;
    size_t Length(Rml::FileHandle file) override;
};

} // namespace BRITE::UI::Detail
