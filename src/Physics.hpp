#pragma once

#include "World.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class PlayerObject;

namespace sp {
    enum class Mode : uint8_t { Cube, Ship, Ball, Ufo, Wave, Robot, Spider, Swing, Count };

    char const* modeName(Mode mode);
    // Ship, UFO, wave and swing can rest on (and slide along) both floors and ceilings.
    bool isTwoWay(Mode mode);
    // Modes where the player steers continuously, so long lookaheads stop meaning much.
    bool isSteered(Mode mode);
    // Modes the ghost knows how to fly. Robot (variable jump) and spider (teleport) are passed through.
    bool isModelled(Mode mode);
    // Modes where a release changes the path (so a release can be worth delaying).
    bool releaseMatters(Mode mode);

    // Everything the ghost needs to know about the real player at one instant. Read-only copy.
    struct PlayerSnap {
        double x = 0.0;
        double y = 0.0;
        double v = 0.0; // the game's own y velocity value, in its own sign convention
        Mode mode = Mode::Cube;
        bool mini = false;
        bool upside = false;
        bool onGround = false;
        float gravityMod = 1.f;
        float halfW = 15.f;
        float halfH = 15.f;
        float offX = 0.f; // hitbox centre relative to the physics position
        float offY = 0.f;
        bool platformer = false;
        bool dead = false;
        bool sideways = false;
        bool locked = false;
        bool disturbed = false;     // touched a ring, pad, portal, dash, slope or force this step
        uint16_t disturbedWhy = 0;  // see kDisturbNames
        bool unpredictable = false; // dashing, on a slope, pushed by a force or teleported: no prediction
        uint8_t unpredictableWhy = 0; // bit 0 dash, 1 slope, 2 left slope, 3 force, 4 accelerating, 5 teleported
        bool usedRing = false;      // the game fired an orb this step
        bool touchedPadOrPortal = false;
        bool valid = false;

        bool teleported() const { return (disturbedWhy & 256) != 0; }
    };

    PlayerSnap snapPlayer(PlayerObject* player);

    // A window of recent measurements. Its estimate is the mean of the samples that agree with the median,
    // so one odd tick (a collision, a nudge the ghost didn't see) is simply outvoted instead of poisoning
    // the result. Trusted once enough samples agree and they are most of the window.
    struct Robust {
        static constexpr size_t kWindow = 32;
        std::vector<double> xs;

        void add(double x);
        size_t size() const { return xs.size(); }
        std::optional<double> estimate(size_t minAgree, double relTol, double absTol) const;
        // Fraction of the window that agrees with the median (0 when empty).
        double agreement(double relTol, double absTol) const;
    };

    // Which velocity the position change of a tick follows. Depends on where in the game's tick the
    // snapshot is taken, so it is measured instead of assumed.
    enum class VelocityUse : uint8_t { After = 0, Before = 1, Average = 2 };

    struct YScale {
        double c = 0.0;
        VelocityUse use = VelocityUse::After;
    };

    // Orbs the ghost understands (the GameObjectType values of the game's ring objects).
    enum class OrbType : uint8_t {
        Yellow = 11,
        Pink = 12,
        Blue = 13,  // gravity orb
        Green = 29,
        Black = 32, // drop orb
        Red = 35,
    };
    char const* orbName(int orbType);

    // Whether the game fires an orb in a given situation, as far as has been observed.
    enum class OrbRule : uint8_t { No, Yes, Unknown };

    // What the player did during one physics step, as seen by the game.
    struct StepInput {
        bool pressed = false;
        bool released = false;
        bool holding = false;
    };

    // Learns the game's physics by watching the real player. The ghost only uses what has been
    // observed here; anything it has not seen yet makes the ghost report "unsure" instead of guessing.
    class Calibration {
    public:
        static Calibration& get();

        void reset();
        void observe(PlayerSnap const& prev, PlayerSnap const& cur, double dt, StepInput const& input, int step);

        std::optional<double> accel(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const;
        std::optional<double> terminal(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const;
        std::optional<double> impulse(Mode mode, bool mini, bool upside) const;
        std::optional<YScale> yScale(bool upside) const;
        // On the tick a jump / orb / flip starts, how much of the new velocity shows up in that tick's movement
        // (1 = all of it, 0 = none; the rest moves with the old velocity). Measured on real jumps.
        std::optional<double> impulseMoveFraction() const;
        std::optional<double> waveSlope(bool mini) const;
        bool velocityInRange(Mode mode, bool mini, bool upside, double v) const;

        // Steps between "the game received a press" and "the jump shows up in the player". Learned from cube jumps.
        int pressLatency() const;
        void notePressEffect(int latency);

        // ---- orbs
        // The game fired an orb: what the velocity became, and whether gravity flipped.
        void observeOrb(int orbType, Mode mode, bool mini, bool upsideBefore, double vAfter, bool flipped);
        // The button was held (pressed `gap` ticks before touching the orb) while touching it. afterRing:
        // another orb was already used during this press.
        void observeHoldEntry(bool afterRing, bool fired, int gap);
        // A tap was released `gap` ticks before the player touched the orb.
        void observeTapEntry(int gap, bool fired);

        std::optional<double> orbImpulse(int orbType, Mode mode, bool mini, bool upside) const;
        std::optional<bool> orbFlips(int orbType, Mode mode, bool mini, bool upside) const;
        OrbRule holdEntryRule(bool afterRing, int gap) const;
        OrbRule tapEntryRule(int gap) const;
        std::string orbSummary() const;
        // Multi-line description of every measurement (samples, agreement, estimate), for Copy Log.
        std::string report() const;

        bool ready(Mode mode, bool mini, bool upside) const;
        std::string describe(Mode mode, bool mini, bool upside) const;
        std::string summary() const;
        // Everything that is ready, for the log ("Cube, mini Ship, yellow orb as Cube, ...").
        std::string readyList() const;

        // ---- persistence (plain text, so this file stays free of game / Geode dependencies)
        std::string serialize() const;
        // Returns false if the text isn't a calibration this version understands.
        bool deserialize(std::string const& text);
        // Something new was learned since the last save.
        bool dirty() const { return m_dirty; }
        void markSaved() { m_dirty = false; }

    private:
        uint32_t accelKey(Mode mode, bool mini, bool upside, bool holding, bool rising, float gravityMod) const;
        uint32_t shapeKey(Mode mode, bool mini, bool upside) const;

        void announce(Mode mode, bool mini, bool upside);

        std::unordered_map<uint32_t, Robust> m_accel;
        std::unordered_map<uint32_t, Robust> m_terminal;
        std::unordered_map<uint32_t, Robust> m_impulse;
        std::unordered_map<uint32_t, std::pair<double, double>> m_vRange;
        Robust m_yScale[2][3]; // [upside][VelocityUse]
        Robust m_waveSlope[2];
        // Raw numbers from the tick each jump started on; turned into a fraction once the scale is known.
        struct ImpulseMove {
            double dyPerDt;
            double vPrev;
            double vCur;
            bool upside;
        };
        std::vector<ImpulseMove> m_impulseMoves;
        bool m_dirty = false;
        std::vector<int> m_latencies;
        int m_lastInputStep = -100;
        int m_lastPressStep = -100;
        int m_lastGroundedStep = -100;
        // why jump samples were or weren't taken (report only)
        int m_jumpSeen = 0;
        int m_jumpDirty = 0;
        int m_jumpNoPress = 0;
        int m_jumpDirtyFlags[10] = {};
        std::unordered_map<uint32_t, bool> m_announced;

        uint32_t orbKey(int orbType, Mode mode, bool mini, bool upside) const;
        std::unordered_map<uint32_t, Robust> m_orbImpulse;
        std::unordered_map<uint32_t, std::pair<int, int>> m_orbFlip; // (flipped, didn't)
        int m_holdYes[2] = { 0, 0 }; // [afterRing], totals for the report
        int m_holdNo[2] = { 0, 0 };
        // Holding into an orb fires it only if the press was recent enough: the longest press-to-touch gap
        // seen firing and the shortest seen not firing.
        int m_holdMaxHit[2] = { -1, -1 };
        int m_holdMinMiss[2] = { 1 << 20, 1 << 20 };
        int m_tapMaxHit = -1;        // largest release-to-touch gap that still fired
        int m_tapMinMiss = 1 << 20;  // smallest gap that did not
    };

    struct Bounds {
        std::optional<float> floor;   // world Y of the floor surface
        std::optional<float> ceiling; // world Y of the ceiling surface
        float exploredLo = -1e9f;     // lowest / highest the real player has been in this section
        float exploredHi = 1e9f;
    };

    struct InputPlan {
        bool holding0 = false; // holding before step 1
        int pressAt = 0;       // ghost step a press lands on (0 = none)
        int releaseAt = 0;     // ghost step a release lands on (0 = none)
        // > 0: stop (survived) this many ticks after the jump the press caused has landed. The press is
        // judged on its own arc; whatever comes after that is the player's next input's business.
        int settleTicks = 0;
        bool ringSincePress0 = false; // an orb was already used during the current press
        int pressedTicksAgo = 1 << 20; // for holding0: how long before step 1 that press reached the game
    };

    enum class SimOutcome : uint8_t { Survived, Died, Unsure };

    struct SimResult {
        SimOutcome outcome = SimOutcome::Unsure;
        int steps = 0;        // steps simulated with confidence
        int deathStep = 0;
        float clearance = 60.f;
        std::string reason;
        bool launched = false; // the press made the player jump / flip
        int landedAt = 0;      // tick that jump came back down (0 = not yet)
        bool orbHit = false;   // the ghost used an orb
    };

    // The hidden ghost: a copy of the player's state stepped forward against a frozen copy of the
    // nearby level. It owns all of its state, so running it never touches the real game.
    class Ghost {
    public:
        Ghost(
            PlayerSnap const& start, std::vector<LiveObject> const& objects, Bounds const& bounds,
            Calibration const& calibration, double dt, double xSpeed
        );

        SimResult run(InputPlan const& plan, int horizon) const;

    private:
        PlayerSnap m_start;
        std::vector<LiveObject> const& m_objects;
        Bounds m_bounds;
        Calibration const& m_cal;
        double m_dt;
        double m_xSpeed;
    };

    // Names of the PlayerSnap::disturbedWhy bits.
    inline constexpr char const* kDisturbNames[10] = {
        "touching orb", "special orb flag", "gravity portal", "pad", "dashing", "on slope", "left slope",
        "force", "teleported", "orb fired",
    };
    std::string describeFlagCounts(int const (&counts)[10]);

    // Fraction of the player hitbox that must stay out of blocks (GD's inner hitbox).
    inline constexpr float kInnerHitbox = 0.3f;
}
