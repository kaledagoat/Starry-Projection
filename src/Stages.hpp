#pragma once

#include <array>
#include <cstdint>

namespace sp {
    // One prediction stage. All values are in physics ticks (GD 2.2 runs 240 per second).
    struct Stage {
        char const* name;
        // Largest delay StarryProjection may add to a single press or release.
        int maxDelay;
        // Longest the ghost may look ahead. For jumps it normally stops sooner: once the jump the input
        // caused has landed and settled (a normal cube jump is about 93 ticks).
        int horizon;
        // Flying modes need a shorter lookahead, since the player keeps steering.
        int flyingHorizon;
    };

    inline constexpr std::array<Stage, 5> kStages = {{
        { "Off",      0,   0,  0 },
        { "Light",    4, 110, 18 },
        { "Balanced", 8, 140, 24 },
        { "Strong",  12, 170, 30 },
        { "Max",     20, 200, 36 },
    }};

    inline constexpr int kDefaultStage = 2;

    inline int clampStage(int64_t stage) {
        if (stage < 0 || stage >= static_cast<int64_t>(kStages.size())) return kDefaultStage;
        return static_cast<int>(stage);
    }

    // Persisted current stage (saved value "stage").
    int currentStage();
    void setStage(int stage, bool announce);
    void cycleStage();
}
