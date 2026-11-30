#include "Log.hpp"
#include "Terminal.hpp"

#include <Geode/loader/Log.hpp>
#include <Geode/loader/Mod.hpp>
#include <asp/fs/std.hpp>

#include <chrono>
#include <fstream>

using namespace geode::prelude;

namespace sp {
    namespace {
        constexpr size_t kMaxEntries = 400;

        std::deque<LogEntry> s_entries;
        uint64_t s_revision = 0;
        std::chrono::steady_clock::time_point s_start = std::chrono::steady_clock::now();
        std::ofstream s_file;
        bool s_fileTried = false;
        std::string s_filePath;

        char const* levelTag(LogLevel level) {
            switch (level) {
                case LogLevel::Assist: return "FIX";
                case LogLevel::Warn: return "WRN";
                case LogLevel::Debug: return "DBG";
                default: return "INF";
            }
        }

        void openFile() {
            if (s_fileTried) return;
            s_fileTried = true;
            auto path = Mod::get()->getSaveDir() / "starryprojection.log";
            s_filePath = path.string();
            if (auto stdPath = path.toStdPath()) {
                s_file.open(stdPath.unwrap(), std::ios::out | std::ios::trunc);
            }
            if (!s_file.is_open()) {
                log::warn("StarryProjection: could not open log file {}", s_filePath);
            }
        }
    }

    void Log::init() {
        s_start = std::chrono::steady_clock::now();
        if (Mod::get()->getSettingValue<bool>("log-to-file")) {
            openFile();
        }
    }

    void Log::add(LogLevel level, std::string text) {
        if (level == LogLevel::Debug && !Mod::get()->getSettingValue<bool>("verbose-log")) {
            return;
        }

        LogEntry entry {
            std::chrono::duration<double>(std::chrono::steady_clock::now() - s_start).count(),
            level,
            std::move(text),
        };

        switch (level) {
            case LogLevel::Warn: log::warn("{}", entry.text); break;
            case LogLevel::Debug: log::debug("{}", entry.text); break;
            default: log::info("{}", entry.text); break;
        }

        auto line = format(entry);
        if (Mod::get()->getSettingValue<bool>("log-to-file")) {
            openFile();
            if (s_file.is_open()) {
                s_file << line << '\n';
                s_file.flush();
            }
        }
        Terminal::write(line);

        s_entries.push_back(std::move(entry));
        while (s_entries.size() > kMaxEntries) {
            s_entries.pop_front();
        }
        ++s_revision;
    }

    void Log::clear() {
        s_entries.clear();
        ++s_revision;
    }

    std::deque<LogEntry> const& Log::entries() {
        return s_entries;
    }

    uint64_t Log::revision() {
        return s_revision;
    }

    std::string Log::format(LogEntry const& entry) {
        return fmt::format("[{:8.3f}] {} {}", entry.seconds, levelTag(entry.level), entry.text);
    }

    std::string Log::dump() {
        std::string out = "StarryProjection log\n";
        for (auto const& entry : s_entries) {
            out += format(entry);
            out += '\n';
        }
        return out;
    }

    std::string Log::filePath() {
        if (s_filePath.empty()) {
            s_filePath = (Mod::get()->getSaveDir() / "starryprojection.log").string();
        }
        return s_filePath;
    }
}
