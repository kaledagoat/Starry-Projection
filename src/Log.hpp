#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <fmt/format.h>

namespace sp {
    enum class LogLevel : uint8_t {
        Info,
        Assist,
        Warn,
        Debug,
    };

    struct LogEntry {
        double seconds;
        LogLevel level;
        std::string text;
    };

    class Log {
    public:
        static void init();
        static void add(LogLevel level, std::string text);
        static void clear();

        static std::deque<LogEntry> const& entries();
        // Changes every time a line is added or the log is cleared, so the panel can redraw only when needed.
        static uint64_t revision();

        static std::string format(LogEntry const& entry);
        static std::string dump();
        static std::string filePath();
    };

    template <class... Args>
    void logInfo(fmt::format_string<Args...> f, Args&&... args) {
        Log::add(LogLevel::Info, fmt::format(f, std::forward<Args>(args)...));
    }
    template <class... Args>
    void logAssist(fmt::format_string<Args...> f, Args&&... args) {
        Log::add(LogLevel::Assist, fmt::format(f, std::forward<Args>(args)...));
    }
    template <class... Args>
    void logWarn(fmt::format_string<Args...> f, Args&&... args) {
        Log::add(LogLevel::Warn, fmt::format(f, std::forward<Args>(args)...));
    }
    template <class... Args>
    void logDebug(fmt::format_string<Args...> f, Args&&... args) {
        Log::add(LogLevel::Debug, fmt::format(f, std::forward<Args>(args)...));
    }
}
