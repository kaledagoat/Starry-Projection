#pragma once

#include <string>

namespace sp {
    // A separate OS terminal that mirrors the StarryProjection log. Desktop only.
    //  - Windows: allocates a console window and streams new lines into it.
    //  - macOS: opens Terminal.app running `tail -f` on starryprojection.log.
    class Terminal {
    public:
        static bool supported();
        static bool isOpen();
        // Opens the terminal, or closes it if it is already open (Windows). Returns a short status message.
        static std::string toggle();
        static void write(std::string const& line);
    };
}
