#pragma once

// Every line logged through spdlog's default logger while a LogCapture lives, counted by what it says. Shared by the
// cases that ask what was logged (ReflectionMultisampleTests, SkeletalAnimationTests, UiDocumentTests).

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <memory>
#include <sstream>
#include <string>

namespace BRITE::Test {

class LogCapture {
  public:
    LogCapture() : m_sink(std::make_shared<spdlog::sinks::ostream_sink_mt>(m_lines)) {
        spdlog::default_logger()->sinks().push_back(m_sink);
    }
    ~LogCapture() {
        auto& sinks = spdlog::default_logger()->sinks();
        sinks.erase(std::remove(sinks.begin(), sinks.end(), m_sink), sinks.end());
    }
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;
    int Count(const std::string& text) {
        m_sink->flush();
        std::istringstream lines(m_lines.str());
        int count = 0;
        for (std::string line; std::getline(lines, line);)
            if (line.find(text) != std::string::npos)
                ++count;
        return count;
    }

  private:
    std::ostringstream m_lines; // before the sink, which writes into it
    std::shared_ptr<spdlog::sinks::ostream_sink_mt> m_sink;
};

} // namespace BRITE::Test
