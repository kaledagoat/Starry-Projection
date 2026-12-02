#pragma once

#include "Physics.hpp"

#include <array>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>

class GJBaseGameLayer;
class PlayLayer;
class PlayerObject;
class GameObject;

namespace sp {
    // Decides, for each press / release of player 1's jump button, whether to hand it to the game
    // now or a few ticks later, and delivers held-back inputs on the right physics tick.
    class Assist {
    public:
        static Assist& get();

        // ---- level lifecycle
        void onLevelInit();
        void onLevelReady(PlayLayer* layer);
        void onReset(PlayLayer* layer);
        void onDeath(PlayLayer* layer, PlayerObject* player, GameObject* object);
        void onLevelExit();

        // ---- input path
        // Returns true if the input was taken (it will be delivered later by beforeStep).
        bool intercept(GJBaseGameLayer* layer, bool down, int button, bool player1);
        void beforeStep(GJBaseGameLayer* layer, float dt);
        void afterStep(GJBaseGameLayer* layer, float dt);
        bool injecting() const { return m_injecting; }

        // ---- status for the panel
        std::string statusLine() const;
        std::string statsLine() const;
        // Tick / speed / latency figures for Copy Log.
        std::string diagnostics() const;
        int pendingCount() const { return static_cast<int>(m_queue.size()); }

    private:
        struct Pending {
            bool down;
            int button;
            bool player1;
            int naturalStep; // the step it would have reached the game on
            int dueStep;     // the step it will be injected on
            double timestamp;
            bool delivered = false;
        };

        struct Choice {
            int delay = 0;
            std::string note;
        };

        bool layerIsLive(GJBaseGameLayer* layer) const;
        bool canPredict(GJBaseGameLayer* layer, PlayerSnap const& snap, bool gamePhysics, std::string& why) const;
        bool useGamePhysics(GJBaseGameLayer* layer) const;
        Choice decide(GJBaseGameLayer* layer, PlayerSnap const& snap, bool down, bool gamePhysics);
        void deliver(GJBaseGameLayer* layer, Pending const& p);
        int holdEstimate(Mode mode) const;
        void noteHold(Mode mode, int ticks);
        // Your quickest hold / gap between a release and the next press in this mode (a low percentile of
        // recent ones). In steered modes a death further away than that comes after your next input.
        int quickestHold(Mode mode) const;
        int quickestGap(Mode mode) const;
        void noteGap(Mode mode, int ticks);
        void noteRelease(int naturalStep);
        void notePress(int naturalStep);
        std::string describeRhythm() const;
        // UFO and ball: every press is its own action and you press again often.
        static bool isTapMode(Mode mode) { return mode == Mode::Ufo || mode == Mode::Ball; }
        bool knowsRhythm(Mode mode) const {
            return m_holds[static_cast<int>(mode)].size() >= 3 && m_gaps[static_cast<int>(mode)].size() >= 3;
        }
        void resetSection(PlayerSnap const& snap);
        void learnBounds(PlayerSnap const& snap);
        void observeOrbs(PlayerSnap const& prev, PlayerSnap const& cur, int step, bool holding);
        void observeInterval(PlayerSnap const& prev, PlayerSnap const& cur, int step, float dt);
        void recordInput(int step, bool down);
        void notePressReached(int step);
        void noteReleaseReached(int step);
        void resetOrbState();
        Bounds currentBounds() const;

        // tick bookkeeping
        int m_step = 0;
        double m_dt = 0.0;
        std::vector<double> m_dts;
        double m_xSpeed = 0.0;
        double m_lastTickSpeed = 0.0; // sideways speed over the last observed tick
        int m_idleSteps = 0;
        int m_moveSteps = 0;
        bool m_tickPatternWarned = false;

        // Which inputs the game applied on which tick (indexed by tick % 16), and the hold state as the game sees it.
        struct StepRecord {
            bool pressed = false;
            bool released = false;
            int delta = 0;
        };
        std::array<StepRecord, 16> m_stepRecords {};
        int m_heldApplied = 0;
        int m_observedSteps = 0;

        // input bookkeeping
        std::deque<Pending> m_queue;
        // A press that was moved later moves its release by the same amount, even when the release comes
        // after the press went in, so the game always gets your real hold length (which is what the ghost
        // planned with). Without this, holding past the delayed press cut the hold short by the delay.
        int m_releaseShift = 0;
        int m_shiftedPressDue = -1;
        bool m_injecting = false;
        int m_heldCount = 0;  // presses the game has seen minus releases
        int m_pressArrivalStep = -1;
        Mode m_pressMode = Mode::Cube;
        std::vector<int> m_holds[static_cast<int>(Mode::Count)];
        std::vector<int> m_gaps[static_cast<int>(Mode::Count)];
        int m_releaseArrivalStep = -1;
        Mode m_releaseMode = Mode::Cube;
        int m_steeredPassed = 0; // steered inputs left alone because the death came after the next input
        // How long decisions take (a slow one makes the frame late and bunches clicks).
        int m_decisions = 0;
        int m_decisionsCut = 0;
        double m_decisionMsTotal = 0.0;
        double m_decisionMsMax = 0.0;
        bool m_decisionCut = false;

        // press-effect latency measurement (cube jumps)
        int m_expectEffectStep = -1;
        bool m_expectInjected = false;
        std::vector<int> m_injectLatencies;

        // what the real player looked like after the last step
        PlayerSnap m_last;

        // per-section ground knowledge
        Mode m_sectionMode = Mode::Cube;
        bool m_sectionMini = false;
        bool m_sectionValid = false;
        std::optional<float> m_floor;
        std::optional<float> m_ceiling;
        float m_exploredLo = 0.f;
        float m_exploredHi = 0.f;

        // stats
        int m_attempt = 0;
        int m_fixesThisAttempt = 0;
        int m_fixesTotal = 0;
        int m_declined = 0;
        int m_lastFixStep = -1000;
        std::string m_lastFix;
        int m_lastDeclineStep = -1000;
        std::string m_lastDecline;
        // What happened to the most recent press, for the death log line.
        int m_lastPressLogStep = -1000;
        std::string m_lastPressVerdict;

        // detector counters for the report
        int m_latencyMatched = 0;
        int m_latencyExpired = 0;
        int m_orbFiresSeen = 0;
        int m_orbFiresDirty = 0;
        int m_orbFiresAmbiguous = 0;
        int m_orbDirtyFlags[10] = {};
        int m_inputsInTick = 0;
        int m_inputsBetweenTicks = 0;
        // True while the game is inside one of its physics ticks. GD can hand inputs over mid-tick; those
        // apply on the current tick, not the next one.
        bool m_inStep = false;
        int nextInputStep() const { return m_inStep ? m_step : m_step + 1; }

        std::vector<LiveObject> m_scratch;

        // orbs, as the real player experiences them
        std::unordered_set<int> m_usedOrbs;          // fired this attempt (unique ids)
        std::unordered_map<int, int> m_orbEnteredAt; // first tick the player touched each orb it touches now
        std::unordered_set<int> m_holdEvidence;      // orbs already counted for the current press
        std::unordered_set<int> m_tapEvidence;
        bool m_ringSincePress = false;
        int m_lastPressReached = -1000;
        int m_lastReleaseReached = -1000;
    };
}
