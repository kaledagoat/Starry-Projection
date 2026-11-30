#include "Terminal.hpp"
#include "Log.hpp"

#include <Geode/platform/cplatform.h>
#include <Geode/loader/Mod.hpp>

#if defined(GEODE_IS_WINDOWS)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif defined(GEODE_IS_MACOS)
    #include <asp/fs/std.hpp>
    #include <cstdlib>
    #include <filesystem>
    #include <fstream>
#endif

namespace sp {
#if defined(GEODE_IS_WINDOWS)
    namespace {
        HANDLE s_out = nullptr;
        bool s_allocated = false;

        void writeRaw(std::string const& text) {
            if (!s_out || s_out == INVALID_HANDLE_VALUE) return;
            DWORD written = 0;
            WriteFile(s_out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        }
    }

    bool Terminal::supported() { return true; }

    bool Terminal::isOpen() { return s_out != nullptr; }

    std::string Terminal::toggle() {
        if (s_out) {
            CloseHandle(s_out);
            s_out = nullptr;
            if (s_allocated) {
                FreeConsole();
                s_allocated = false;
            }
            return "Terminal closed";
        }

        if (!GetConsoleWindow()) {
            if (!AllocConsole()) {
                return "Could not open a console window";
            }
            s_allocated = true;
            SetConsoleTitleW(L"StarryProjection Terminal");
            // Closing a console window kills the process that owns it, which here would be the game.
            // Remove the close button; use the panel's Terminal button to close it instead.
            if (auto hwnd = GetConsoleWindow()) {
                if (auto menu = GetSystemMenu(hwnd, FALSE)) {
                    DeleteMenu(menu, SC_CLOSE, MF_BYCOMMAND);
                }
            }
        }
        SetConsoleOutputCP(CP_UTF8);

        s_out = CreateFileW(
            L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, 0, nullptr
        );
        if (s_out == INVALID_HANDLE_VALUE) {
            s_out = nullptr;
            if (s_allocated) {
                FreeConsole();
                s_allocated = false;
            }
            return "Could not attach to the console";
        }

        writeRaw("== StarryProjection terminal ==  (close it from the panel; closing this window would quit GD)\r\n");
        for (auto const& entry : Log::entries()) {
            writeRaw(Log::format(entry) + "\r\n");
        }
        return "Terminal opened";
    }

    void Terminal::write(std::string const& line) {
        if (!s_out) return;
        writeRaw(line + "\r\n");
    }

#elif defined(GEODE_IS_MACOS)
    namespace {
        std::string shellQuote(std::string const& in) {
            std::string out = "'";
            for (char c : in) {
                if (c == '\'') out += "'\\''";
                else out += c;
            }
            out += "'";
            return out;
        }
    }

    bool Terminal::supported() { return true; }

    // Terminal.app runs on its own; there is nothing to keep track of once it is launched.
    bool Terminal::isOpen() { return false; }

    std::string Terminal::toggle() {
        if (!geode::Mod::get()->getSettingValue<bool>("log-to-file")) {
            return "Turn on \"Write log file\" to use the terminal";
        }
        auto scriptPathResult = (geode::Mod::get()->getSaveDir() / "starryprojection-terminal.command").toStdPath();
        if (!scriptPathResult) return "Could not resolve the save folder";
        std::filesystem::path scriptPath = scriptPathResult.unwrap();
        {
            std::ofstream script(scriptPath, std::ios::out | std::ios::trunc);
            if (!script) return "Could not write the terminal script";
            script << "#!/bin/sh\n"
                   << "clear\n"
                   << "echo '== StarryProjection terminal =='\n"
                   << "tail -n 300 -F " << shellQuote(Log::filePath()) << "\n";
        }
        std::error_code ec;
        std::filesystem::permissions(
            scriptPath,
            std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::others_read,
            std::filesystem::perm_options::replace, ec
        );
        auto command = "open -a Terminal " + shellQuote(scriptPath.string()) + " &";
        if (std::system(command.c_str()) != 0) {
            return "Could not launch Terminal.app";
        }
        return "Terminal opened";
    }

    void Terminal::write(std::string const&) {}

#else
    bool Terminal::supported() { return false; }
    bool Terminal::isOpen() { return false; }
    std::string Terminal::toggle() { return "The terminal is only available on desktop"; }
    void Terminal::write(std::string const&) {}
#endif
}
