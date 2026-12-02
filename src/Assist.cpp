#include "Assist.hpp"
#include "CalibrationStore.hpp"
#include "Log.hpp"
#include "Stages.hpp"
#include "TrajectoryGhost.hpp"
#include "World.hpp"

#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/loader/Mod.hpp>
#include <Geode/utils/casts.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace geode::prelude;

namespace sp {
    namespace {
        constexpr int kJumpButton = 1;
        constexpr size_t kMaxQueue = 16;
        constexpr float kNormalFloor = 90.f;
        constexpr float kMinClearance = 2.f;
        // Extra ticks on top of your quickest next input before a steered-mode death counts as yours to fix.
        constexpr int kSteerSlack = 2;
        // Most game-physics ticks one decision may spend (a normal press costs ~110).
        constexpr int kTickBudget = 6000;
        // Most wall-clock time one decision may take. Past this the search stops and the input goes through as
        // you made it: a hitch would make the frame late and bunch your clicks. Tight in steered modes, where
        // inputs come many times a second (straight fly, wave spam); looser for jumps, which are one-offs.
        constexpr double kTimeBudgetSteeredMs = 3.0;
        constexpr double kTimeBudgetMs = 8.0;

        int median(std::vector<int> values, int fallback) {
            if (values.empty()) return fallback;
            std::sort(values.begin(), values.end());
            return values[values.size() / 2];
        }

        double medianD(std::vector<double> values, double fallback) {
            if (values.empty()) return fallback;
            std::sort(values.begin(), values.end());
            return values[values.size() / 2];
        }
    }

    Assist& Assist::get() {
        static Assist assist;
        return assist;
    }

    // ------------------------------------------------------------------ lifecycle

    void Assist::resetOrbState() {
        m_usedOrbs.clear();
        m_orbEnteredAt.clear();
        m_holdEvidence.clear();
        m_tapEvidence.clear();
        m_ringSincePress = false;
    }

    void Assist::notePressReached(int step) {
        m_lastPressReached = step;
        m_ringSincePress = false;
        m_holdEvidence.clear();
        m_tapEvidence.clear();
    }

    void Assist::noteReleaseReached(int step) {
        m_lastReleaseReached = step;
    }

    void Assist::onLevelInit() {
        this->resetOrbState();
        World::get().clear();
        m_queue.clear();
        m_releaseShift = 0;
        m_heldCount = 0;
        m_heldApplied = 0;
        m_stepRecords = {};
        m_step = 0;
        m_last = PlayerSnap();
        m_sectionValid = false;
        m_attempt = 0;
        m_fixesThisAttempt = 0;
        m_expectEffectStep = -1;
    }

    void Assist::onLevelReady(PlayLayer* layer) {
        World::get().build(layer);
        m_attempt = 1;
        logInfo("Level started, stage {} ({})", currentStage(), kStages[currentStage()].name);
    }

    void Assist::onReset(PlayLayer* layer) {
        this->resetOrbState();
        m_releaseShift = 0;
        saveCalibration(false);
        // Presses the game never saw are dropped, along with their releases. Releases for presses the
        // game did see are kept and sent on the next tick so no button is left stuck down.
        std::deque<Pending> keep;
        int undeliveredPresses = 0;
        for (auto& p : m_queue) {
            if (p.down) {
                ++undeliveredPresses;
                continue;
            }
            if (undeliveredPresses > 0) {
                --undeliveredPresses;
                continue;
            }
            p.dueStep = m_step + 1;
            keep.push_back(p);
        }
        m_queue = std::move(keep);

        m_last = PlayerSnap();
        m_sectionValid = false;
        m_expectEffectStep = -1;
        if (m_fixesThisAttempt > 0) {
            logInfo("Attempt {} used {} fix{}", m_attempt, m_fixesThisAttempt, m_fixesThisAttempt == 1 ? "" : "es");
        }
        ++m_attempt;
        m_fixesThisAttempt = 0;
        m_lastFixStep = -1000;
        m_lastDeclineStep = -1000;
        (void)layer;
    }

    void Assist::onDeath(PlayLayer* layer, PlayerObject* player, GameObject* object) {
        if (!layer || player != layer->m_player1) return;
        if (object && object == layer->m_anticheatSpike) return;
        auto snap = snapPlayer(player);
        std::string what = "something";
        if (object) {
            switch (object->m_objectType) {
                case GameObjectType::Hazard:
                case GameObjectType::AnimatedHazard: what = "a hazard"; break;
                case GameObjectType::Solid:
                case GameObjectType::Breakable: what = "a block"; break;
                default: what = fmt::format("object {} (type {})", object->m_objectID, static_cast<int>(object->m_objectType)); break;
            }
        }
        if (World::get().movingNear(static_cast<float>(snap.x), static_cast<float>(snap.y), 30.f)) {
            what += " (a moving object was right there)";
        }
        int sinceFix = m_step - m_lastFixStep;
        int sincePress = m_step - m_lastPressLogStep;
        std::string press = sincePress >= 0 && sincePress < 300
            ? fmt::format("last press {}t earlier: {}", sincePress, m_lastPressVerdict)
            : std::string("no press in the last 300t");
        if (sinceFix >= 0 && sinceFix < 90) {
            logWarn("Died to {} as {} at x={:.0f}, {} ticks after a fix ({})", what, modeName(snap.mode), snap.x, sinceFix, m_lastFix);
        }
        else {
            logInfo("Died to {} as {} at x={:.0f}; {}", what, modeName(snap.mode), snap.x, press);
        }
    }

    void Assist::onLevelExit() {
        saveCalibration(true);
        if (m_fixesTotal > 0) {
            logInfo("Left level. Fixes this session: {}", m_fixesTotal);
        }
        World::get().clear();
        m_queue.clear();
        m_releaseShift = 0;
        m_heldCount = 0;
        m_heldApplied = 0;
        m_stepRecords = {};
        m_last = PlayerSnap();
        m_sectionValid = false;
    }

    // ------------------------------------------------------------------ helpers

    bool Assist::layerIsLive(GJBaseGameLayer* layer) const {
        auto play = typeinfo_cast<PlayLayer*>(layer);
        return play && play == PlayLayer::get();
    }

    int Assist::holdEstimate(Mode mode) const {
        int fallback = isSteered(mode) ? 18 : 6;
        return std::clamp(median(m_holds[static_cast<int>(mode)], fallback), 1, 60);
    }

    namespace {
        // A low percentile: what you do on your quicker inputs, without one odd tap deciding it.
        int quickest(std::vector<int> values, int fallback) {
            if (values.size() < 3) return fallback;
            std::sort(values.begin(), values.end());
            return values[values.size() / 5];
        }
    }

    int Assist::quickestHold(Mode mode) const {
        return std::clamp(quickest(m_holds[static_cast<int>(mode)], 6), 1, 60);
    }

    int Assist::quickestGap(Mode mode) const {
        return std::clamp(quickest(m_gaps[static_cast<int>(mode)], 6), 1, 60);
    }

    void Assist::noteGap(Mode mode, int ticks) {
        int const second = m_dt > 0.0 ? static_cast<int>(std::lround(1.0 / m_dt)) : 240;
        if (ticks <= 0 || ticks > second) return; // a pause, a restart or a new section, not a gap between clicks
        auto& list = m_gaps[static_cast<int>(mode)];
        list.push_back(ticks);
        if (list.size() > 15) list.erase(list.begin());
    }

    void Assist::noteRelease(int naturalStep) {
        if (m_pressArrivalStep >= 0) {
            this->noteHold(m_pressMode, naturalStep - m_pressArrivalStep);
            m_pressArrivalStep = -1;
        }
        m_releaseArrivalStep = naturalStep;
        m_releaseMode = m_pressMode;
    }

    void Assist::notePress(int naturalStep) {
        if (m_releaseArrivalStep >= 0) {
            this->noteGap(m_releaseMode, naturalStep - m_releaseArrivalStep);
            m_releaseArrivalStep = -1;
        }
        m_pressArrivalStep = naturalStep;
    }

    std::string Assist::describeRhythm() const {
        std::string out;
        for (Mode mode : { Mode::Ship, Mode::Wave, Mode::Swing, Mode::Ufo, Mode::Ball }) {
            auto const& holds = m_holds[static_cast<int>(mode)];
            auto const& gaps = m_gaps[static_cast<int>(mode)];
            if (holds.empty() && gaps.empty()) continue;
            out += fmt::format(
                "{}{}: hold {}t (quickest {}t, {} samples), gap {}t (quickest {}t, {} samples)",
                out.empty() ? "" : "; ", modeName(mode), median(holds, 0), this->quickestHold(mode), holds.size(),
                median(gaps, 0), this->quickestGap(mode), gaps.size()
            );
        }
        return out.empty() ? std::string("no steered inputs yet") : out;
    }

    void Assist::noteHold(Mode mode, int ticks) {
        auto& list = m_holds[static_cast<int>(mode)];
        list.push_back(ticks);
        if (list.size() > 15) list.erase(list.begin());
    }

    void Assist::resetSection(PlayerSnap const& snap) {
        m_sectionMode = snap.mode;
        m_sectionMini = snap.mini;
        m_sectionValid = true;
        m_floor.reset();
        m_ceiling.reset();
        if (!isTwoWay(snap.mode) && snap.mode != Mode::Ball) {
            m_floor = kNormalFloor;
        }
        m_exploredLo = static_cast<float>(snap.y) - snap.halfH;
        m_exploredHi = static_cast<float>(snap.y) + snap.halfH;
    }

    void Assist::learnBounds(PlayerSnap const& snap) {
        if (!m_sectionValid || snap.mode != m_sectionMode || snap.mini != m_sectionMini) {
            this->resetSection(snap);
        }
        float bottom = static_cast<float>(snap.y) - snap.halfH;
        float top = static_cast<float>(snap.y) + snap.halfH;
        m_exploredLo = std::min(m_exploredLo, bottom);
        m_exploredHi = std::max(m_exploredHi, top);

        if (!snap.onGround) return;

        // Resting against something: if it isn't a block, it's the floor or ceiling.
        World::get().query(static_cast<float>(snap.x) - snap.halfW, static_cast<float>(snap.x) + snap.halfW, m_scratch);
        bool blockBelow = false, blockAbove = false;
        for (auto const& obj : m_scratch) {
            if (obj.kind != ObjKind::Solid) continue;
            if (std::fabs(obj.rect.maxY - bottom) < 2.f) blockBelow = true;
            if (std::fabs(obj.rect.minY - top) < 2.f) blockAbove = true;
        }
        bool twoWay = isTwoWay(snap.mode);
        if ((!snap.upside || twoWay) && !blockBelow && bottom <= m_exploredLo + 0.5f) {
            m_floor = bottom;
        }
        if ((snap.upside || twoWay) && !blockAbove && top >= m_exploredHi - 0.5f) {
            m_ceiling = top;
        }
    }

    Bounds Assist::currentBounds() const {
        Bounds b;
        b.floor = m_floor;
        b.ceiling = m_ceiling;
        b.exploredLo = m_exploredLo;
        b.exploredHi = m_exploredHi;
        return b;
    }

    bool Assist::useGamePhysics(GJBaseGameLayer* layer) const {
        if (!Mod::get()->getSettingValue<bool>("game-physics-ghost")) return false;
        return TrajectoryGhost::get().ready(typeinfo_cast<PlayLayer*>(layer));
    }

    bool Assist::canPredict(GJBaseGameLayer* layer, PlayerSnap const& snap, bool gamePhysics, std::string& why) const {
        if (!snap.valid || snap.dead) { why = "player not active"; return false; }
        if (layer->m_gameState.m_isDualMode) { why = "dual mode"; return false; }
        if (snap.platformer || layer->m_isPlatformer) { why = "platformer"; return false; }
        if (snap.sideways) { why = "rotated gameplay"; return false; }
        if (snap.locked) { why = "controls locked"; return false; }
        if (!gamePhysics && !isModelled(snap.mode)) { why = fmt::format("{} is not modelled", modeName(snap.mode)); return false; }
        if (!World::get().ready()) { why = "level not indexed yet"; return false; }
        if (m_dt <= 0.0 || std::fabs(m_xSpeed) < 1e-6) { why = "speed not measured yet"; return false; }
        // The game's own physics handles slopes; the learned ghost doesn't.
        uint8_t blocking = gamePhysics ? (snap.unpredictableWhy & ~uint8_t(2 | 4 | 16)) : (snap.unpredictableWhy & ~uint8_t(16));
        if (blocking) {
            why.clear();
            char const* names[6] = { "dashing", "on a slope", "just left a slope", "pushed by a force", "accelerating flag", "teleported" };
            for (int i = 0; i < 6; ++i) {
                if (blocking & (1 << i)) why += (why.empty() ? "" : " + ") + std::string(names[i]);
            }
            return false;
        }
        return true;
    }

    // ------------------------------------------------------------------ decision

    Assist::Choice Assist::decide(GJBaseGameLayer* layer, PlayerSnap const& snap, bool down, bool gamePhysics) {
        Choice choice;
        auto const& stage = kStages[currentStage()];
        int const stageMax = stage.maxDelay;
        int maxDelay = stageMax;
        int const horizon = isSteered(snap.mode) ? stage.flyingHorizon : stage.horizon;
        int const latency = Calibration::get().pressLatency();
        int const hold = this->holdEstimate(snap.mode);
        if (isSteered(snap.mode) || (down && this->isTapMode(snap.mode))) {
            // A delay longer than your own rhythm here isn't a slightly late click any more: it rewrites the
            // pattern (a 15-tick delay inside a 3-tick wave spam leaves one long gap and then a short one).
            // Keep it within your usual gap before a press / your usual hold before a release.
            auto const& holds = m_holds[static_cast<int>(snap.mode)];
            auto const& gaps = m_gaps[static_cast<int>(snap.mode)];
            int rhythm = 0;
            if (snap.mode == Mode::Swing || this->isTapMode(snap.mode)) {
                if (holds.size() >= 3 && gaps.size() >= 3) rhythm = median(holds, 0) + median(gaps, 0);
            }
            else if (down ? gaps.size() >= 3 : holds.size() >= 3) {
                rhythm = median(down ? gaps : holds, 0);
            }
            if (rhythm > 0) maxDelay = std::clamp(rhythm, 2, stageMax);
        }

        // Pull the slice of level the ghost could reach in the lookahead window.
        double reach = std::fabs(m_xSpeed * m_dt) * (horizon + maxDelay + hold + 4) + 60.0;
        float x0 = static_cast<float>(snap.x - (m_xSpeed < 0 ? reach : 60.0));
        float x1 = static_cast<float>(snap.x + (m_xSpeed < 0 ? 60.0 : reach));
        World::get().query(x0, x1, m_scratch);
        for (auto& obj : m_scratch) {
            if (obj.kind == ObjKind::Orb) obj.used = m_usedOrbs.contains(obj.uid);
        }

        Ghost learned(snap, m_scratch, this->currentBounds(), Calibration::get(), m_dt, m_xSpeed);
        auto& trajectory = TrajectoryGhost::get();
        int const ticksAtStart = trajectory.ticksSimulated();
        auto const started = std::chrono::steady_clock::now();
        double const timeBudget = isSteered(snap.mode) ? kTimeBudgetSteeredMs : kTimeBudgetMs;
        auto overBudget = [&] {
            if (gamePhysics && trajectory.ticksSimulated() - ticksAtStart > kTickBudget) return true;
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            if (ms > timeBudget) {
                m_decisionCut = true;
                return true;
            }
            return false;
        };
        struct {
            Ghost& learned;
            TrajectoryGhost& trajectory;
            PlayerObject* real;
            std::vector<LiveObject> const& objects;
            bool game;
            SimResult run(InputPlan const& plan, int h) {
                return game ? trajectory.run(real, plan, h, objects, Calibration::get()) : learned.run(plan, h);
            }
        } ghost { learned, trajectory, layer->m_player1, m_scratch, gamePhysics };
        bool const holding0 = m_heldCount > 0;

        auto planFor = [&](int delay) {
            InputPlan plan;
            plan.holding0 = down ? holding0 : true;
            plan.ringSincePress0 = m_ringSincePress;
            // Ghost step s is real tick (nextInputStep() - 1 + s).
            plan.pressedTicksAgo = std::max(0, this->nextInputStep() - 1 - m_lastPressReached);
            if (down) {
                plan.pressAt = 1 + latency + delay;
                plan.releaseAt = plan.pressAt + hold;
                if (!isSteered(snap.mode)) plan.settleTicks = 12;
            }
            else {
                plan.releaseAt = 1 + latency + delay;
            }
            return plan;
        };

        auto now = ghost.run(planFor(0), horizon);
        if (now.outcome != SimOutcome::Died) {
            if (now.outcome == SimOutcome::Unsure && now.steps < horizon) {
                choice.note = fmt::format("ghost unsure after {}t: {}", now.steps, now.reason);
            }
            else {
                choice.note = "ghost survives as pressed";
            }
            return choice;
        }

        // Steered modes (ship, wave, swing): the ghost has to guess when you'd let go (for a press) or press
        // again (for a release), and after that it just holds still. A death further away than your quickest
        // next input is one you'd have steered around yourself, so the input is left alone. Only a death that
        // comes before you could possibly act again is certain enough to move your input for.
        // UFO and ball are tapped again and again too: the ghost assumes no further tap, so a death further
        // away than your quickest tap-to-tap time is one your next tap decides, not this one.
        bool const tapMode = down && this->isTapMode(snap.mode) && this->knowsRhythm(snap.mode);
        if (isSteered(snap.mode) || tapMode) {
            Mode const m = snap.mode;
            bool const pressToPress = m == Mode::Swing || tapMode; // these only react to presses
            int const next = !down ? this->quickestGap(m)
                : pressToPress ? this->quickestHold(m) + this->quickestGap(m)
                : this->quickestHold(m);
            int const window = 1 + latency + next + kSteerSlack;
            if (now.deathStep > window) {
                ++m_steeredPassed;
                choice.note = fmt::format(
                    "\"{}\" in {}t comes after your next input (your quickest {} here is {}t)", now.reason, now.deathStep,
                    !down ? "gap before pressing again" : pressToPress ? "press-to-press" : "hold", next
                );
                return choice;
            }
        }

        // A press that never made the player jump can't be blamed for a death further on; the player
        // will press again before then. Only step in if the death comes right after it.
        // (Unless a slightly later press would catch an orb: missing an orb by clicking early is exactly
        // the kind of early click this is for.)
        bool const noEffect = down && !isSteered(snap.mode) && !now.launched && now.deathStep > 1 + latency + hold + 24;

        // The input as-is leads to a death. Try the same input a little later.
        std::vector<SimResult> later(maxDelay + 2);
        bool anyOrb = false;
        for (int d = 1; d <= maxDelay + 1 && !overBudget(); ++d) {
            later[d] = ghost.run(planFor(d), horizon + d);
            anyOrb = anyOrb || later[d].orbHit;
        }
        if (noEffect && !anyOrb) {
            choice.note = fmt::format("press had no effect; \"{}\" in {}t is for a later input", now.reason, now.deathStep);
            return choice;
        }
        int const need = std::max(now.deathStep + 6, 12);
        // A ghost that stopped at a portal, pad or anything else it can't follow can't vouch for what comes
        // after, so for jumps a delay has to land and settle safely within sight. (Moving the death past a
        // portal is not a fix.) In steered modes the player keeps steering anyway, so there it only has to
        // have flown most of the lookahead.
        bool const steered = isSteered(snap.mode) || !down;
        auto ok = [&](int d) {
            auto const& r = later[d];
            if (r.outcome == SimOutcome::Survived) return true;
            return steered && r.outcome == SimOutcome::Unsure && r.steps >= std::max(need, horizon * 3 / 4);
        };

        int best = 0;
        float bestScore = -1e9f;
        for (int d = 1; d <= maxDelay; ++d) {
            // Robust: the next tick must also be safe, so being a tick late can't flip the outcome.
            if (!ok(d) || !ok(d + 1)) continue;
            // A press that did nothing may only be moved onto an orb, never turned into a different action.
            if (noEffect && !(later[d].orbHit && later[d + 1].orbHit)) continue;
            float clear = std::min(later[d].clearance, later[d + 1].clearance);
            // The ghost is a model; don't trust a timing that only scrapes past.
            if (clear < kMinClearance) continue;
            float score = std::min(clear, 30.f) - 1.f * d;
            if (score > bestScore + 1e-3f) {
                bestScore = score;
                best = d;
            }
        }

        if (best == 0) {
            ++m_declined;
            m_lastDeclineStep = m_step;

            // For the log only: how late would it have needed to be? Tells a too-small stage apart from a
            // late click (or a spot where the same input can't work at any timing).
            int const extended = std::min(std::max(maxDelay * 3, maxDelay + 10), 40);
            later.resize(extended + 2);
            for (int d = maxDelay + 2; d <= extended + 1 && !overBudget(); ++d) {
                later[d] = ghost.run(planFor(d), horizon + d);
            }
            int needed = 0;
            for (int d = maxDelay + 1; d <= extended && !needed; ++d) {
                if (ok(d) && ok(d + 1) && std::min(later[d].clearance, later[d + 1].clearance) >= kMinClearance) needed = d;
            }
            std::string hint = needed
                ? (maxDelay < stageMax
                    ? fmt::format("a {}t delay would have worked, but your rhythm here allows {}t", needed, maxDelay)
                    : fmt::format("a {}t delay would have worked, this stage allows {}t", needed, maxDelay))
                : fmt::format("no delay up to {}t helps (late click, or this spot needs a different input)", extended);
            m_lastDecline = fmt::format("ghost saw \"{}\" coming; {}", now.reason, hint);
            choice.note = fmt::format("declined: ghost sees \"{}\" in {}t; {}", now.reason, now.deathStep, hint);
            logDebug("{} at x={:.0f}: {}", down ? "Press" : "Release", snap.x, choice.note);
            return choice;
        }

        choice.delay = best;
        choice.note = fmt::format(
            "{} {}t later{}: avoids \"{}\" ({}t ahead), clearance {:.1f}",
            down ? "press" : "release", best, later[best].orbHit && !now.orbHit ? " (catches the orb)" : "",
            now.reason, now.deathStep,
            std::min(later[best].clearance, later[best + 1].clearance)
        );
        (void)layer;
        return choice;
    }

    // ------------------------------------------------------------------ input path

    bool Assist::intercept(GJBaseGameLayer* layer, bool down, int button, bool player1) {
        if (!this->layerIsLive(layer)) return false;

        bool const ours = button == kJumpButton && player1;
        int const naturalStep = this->nextInputStep();
        if (ours) (m_inStep ? m_inputsInTick : m_inputsBetweenTicks)++;

        // Keep ordering: if anything for this button is still queued, this input queues behind it.
        if (ours && !m_queue.empty()) {
            if (m_queue.size() >= kMaxQueue) {
                logWarn("Input queue overflow, flushing");
                auto queued = std::move(m_queue);
                m_queue.clear();
                m_releaseShift = 0;
                for (auto const& p : queued) this->deliver(layer, p);
                return false;
            }
            auto const& last = m_queue.back();
            int shift = last.dueStep - last.naturalStep;
            int due = std::max(naturalStep + shift, last.dueStep + 1);
            m_queue.push_back({ down, button, player1, naturalStep, due, layer->m_timestamp });
            if (down) {
                m_releaseShift = due - naturalStep;
                m_shiftedPressDue = due;
            }
            else {
                m_releaseShift = 0;
            }
            if (down) {
                m_lastPressLogStep = m_step;
                m_lastPressVerdict = "queued behind an input that was being delayed";
                this->notePress(naturalStep);
                m_pressMode = m_last.mode;
            }
            else {
                this->noteRelease(naturalStep);
            }
            return true;
        }

        if (!ours) return false;

        if (!down && m_releaseShift > 0) {
            // Its press was moved later and has gone in already: keep the hold you actually made.
            this->noteRelease(naturalStep);
            int const due = std::max(naturalStep + m_releaseShift, m_shiftedPressDue + 1);
            m_queue.push_back({ down, button, player1, naturalStep, due, layer->m_timestamp });
            m_releaseShift = 0;
            return true;
        }
        if (down) m_releaseShift = 0;

        auto snap = snapPlayer(layer->m_player1);
        if (down) {
            this->notePress(naturalStep);
            m_pressMode = snap.mode;
        }
        else {
            this->noteRelease(naturalStep);
        }

        int const stage = currentStage();
        std::string why;
        bool const gamePhysics = this->useGamePhysics(layer);
        bool const releaseCounts = releaseMatters(snap.mode) || (gamePhysics && snap.mode == Mode::Robot);
        bool const predictable = stage > 0 && this->canPredict(layer, snap, gamePhysics, why) && (down || releaseCounts);

        int delay = 0;
        std::string verdict;
        if (stage == 0) verdict = "passed (assist off)";
        else if (!predictable) verdict = fmt::format("passed: {}", why.empty() ? "not predicting" : why);
        if (predictable) {
            m_decisionCut = false;
            auto const t0 = std::chrono::steady_clock::now();
            auto choice = this->decide(layer, snap, down, gamePhysics);
            double const ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++m_decisions;
            m_decisionMsTotal += ms;
            m_decisionMsMax = std::max(m_decisionMsMax, ms);
            if (m_decisionCut) {
                ++m_decisionsCut;
                if (choice.delay == 0) choice.note += " (search cut short to keep the frame on time)";
            }
            choice.note += gamePhysics ? " [game physics]" : " [learned physics]";
            delay = choice.delay;
            verdict = delay > 0 ? fmt::format("fixed: {}", choice.note) : fmt::format("passed: {}", choice.note);
            if (delay > 0) {
                ++m_fixesThisAttempt;
                ++m_fixesTotal;
                m_lastFixStep = m_step;
                m_lastFix = choice.note;
                logAssist("{} @x={:.0f}: {}", modeName(snap.mode), snap.x, choice.note);
            }
            else if (!choice.note.empty()) {
                logDebug("{} {} @x={:.0f}: {}", modeName(snap.mode), down ? "press" : "release", snap.x, choice.note);
            }
        }
        else if (stage > 0 && !why.empty() && down) {
            logDebug("Press passed through: {}", why);
        }
        if (down) {
            m_lastPressLogStep = m_step;
            m_lastPressVerdict = std::move(verdict);
        }

        if (delay <= 0) {
            // Pass straight through; just remember what the game will see.
            if (down) {
                ++m_heldCount;
                this->recordInput(naturalStep, true);
                this->notePressReached(naturalStep);
                if (snap.mode == Mode::Cube && snap.onGround) {
                    m_expectEffectStep = naturalStep;
                    m_expectInjected = false;
                }
            }
            else {
                m_heldCount = std::max(0, m_heldCount - 1);
                this->recordInput(naturalStep, false);
                this->noteReleaseReached(naturalStep);
            }
            return false;
        }

        // Hold it back. Injection lands `injectLatency` ticks after the injecting tick; natural input
        // lands `pressLatency` ticks after the next tick. Line the two up.
        int const natLatency = Calibration::get().pressLatency();
        int const injLatency = std::clamp(median(m_injectLatencies, natLatency), 0, 3);
        int const due = std::max(naturalStep + delay + natLatency - injLatency, naturalStep);
        m_queue.push_back({ down, button, player1, naturalStep, due, layer->m_timestamp });
        if (down) {
            m_releaseShift = due - naturalStep;
            m_shiftedPressDue = due;
        }
        return true;
    }

    void Assist::deliver(GJBaseGameLayer* layer, Pending const& p) {
        double saved = layer->m_timestamp;
        layer->m_timestamp = p.timestamp;
        m_injecting = true;
        layer->handleButton(p.down, p.button, p.player1);
        m_injecting = false;
        layer->m_timestamp = saved;

        if (p.down) {
            ++m_heldCount;
            this->recordInput(m_step, true);
            this->notePressReached(m_step);
            auto snap = snapPlayer(layer->m_player1);
            if (snap.mode == Mode::Cube && snap.onGround) {
                m_expectEffectStep = m_step;
                m_expectInjected = true;
            }
        }
        else {
            m_heldCount = std::max(0, m_heldCount - 1);
            this->recordInput(m_step, false);
            this->noteReleaseReached(m_step);
        }
    }

    void Assist::recordInput(int step, bool down) {
        auto& r = m_stepRecords[static_cast<size_t>(step) & 15];
        (down ? r.pressed : r.released) = true;
        r.delta += down ? 1 : -1;
    }

    void Assist::beforeStep(GJBaseGameLayer* layer, float dt) {
        if (!this->layerIsLive(layer)) return;
        ++m_step;
        m_inStep = true;
        if (dt > 0.f) {
            m_dts.push_back(dt);
            if (m_dts.size() > 16) m_dts.erase(m_dts.begin());
            m_dt = medianD(m_dts, dt);
        }

        // Snapshots are taken here, at the start of the game's tick: the same point a prediction starts from
        // (between frames is also "just before the next tick"). So what the ghost learns lines up exactly
        // with how it predicts.
        auto cur = snapPlayer(layer->m_player1);
        this->observeInterval(m_last, cur, m_step - 1, dt);
        m_last = cur;

        while (!m_queue.empty() && m_queue.front().dueStep <= m_step) {
            auto p = m_queue.front();
            m_queue.pop_front();
            this->deliver(layer, p);
        }
    }

    void Assist::afterStep(GJBaseGameLayer* layer, float) {
        m_inStep = false;
        if (!this->layerIsLive(layer)) return;
        World::get().tick(layer->m_player1 ? layer->m_player1->getPositionX() : 0.f);
    }

    // What happened during tick `step`, from the snapshot before it (prev) to the one after it (cur).
    void Assist::observeInterval(PlayerSnap const& prev, PlayerSnap const& cur, int step, float dt) {
        auto& record = m_stepRecords[static_cast<size_t>(step) & 15];
        StepRecord rec = record;
        record = StepRecord();
        m_heldApplied = std::max(0, m_heldApplied + rec.delta);

        StepInput input;
        input.pressed = rec.pressed;
        input.released = rec.released;
        input.holding = m_heldApplied > 0;

        if (prev.valid && cur.valid && !cur.dead && !prev.dead) {
            ++m_observedSteps;
            double dx = cur.x - prev.x;
            if (std::fabs(dx) > 1e-4) {
                ++m_moveSteps;
                // Orbs, pads, gravity portals and slopes don't change how fast you move sideways, and some of
                // their flags stay on for whole ship / UFO / spider sections, which kept the speed from ever
                // being measured there. Only a teleport moves x by itself, so take any other tick's speed
                // once two ticks in a row agree (that also skips the tick a speed portal or mirror kicks in).
                if (dt > 0.f && !cur.teleported()) {
                    double v = dx / dt;
                    if (std::fabs(v - m_lastTickSpeed) <= 0.01 * std::fabs(v)) m_xSpeed = v;
                    m_lastTickSpeed = v;
                }
            }
            else if (!cur.platformer) {
                ++m_idleSteps;
            }
            if (!m_tickPatternWarned && m_moveSteps + m_idleSteps > 600 && m_idleSteps * 10 > m_moveSteps + m_idleSteps) {
                m_tickPatternWarned = true;
                logWarn("The player sat still on {}% of ticks (only reported once)", m_idleSteps * 100 / (m_moveSteps + m_idleSteps));
            }

            // Did a cube press show up as a jump yet? (A jump is a sudden speed-up, whichever tick the
            // ground flag clears on.)
            if (m_expectEffectStep >= 0) {
                int late = step - m_expectEffectStep;
                bool kicked = std::fabs(cur.v - prev.v) > 2.0 && std::fabs(cur.v) > std::fabs(prev.v) + 2.0;
                if (late > 12) {
                    ++m_latencyExpired;
                    m_expectEffectStep = -1;
                }
                else if (late >= -2 && kicked) {
                    ++m_latencyMatched;
                    if (m_expectInjected) {
                        m_injectLatencies.push_back(late);
                        if (m_injectLatencies.size() > 9) m_injectLatencies.erase(m_injectLatencies.begin());
                    }
                    else {
                        Calibration::get().notePressEffect(late);
                    }
                    m_expectEffectStep = -1;
                }
            }

            Calibration::get().observe(prev, cur, m_dt > 0.0 ? m_dt : dt, input, step);
            this->observeOrbs(prev, cur, step, input.holding);
        }

        if (cur.valid && !cur.dead && !cur.disturbed) {
            this->learnBounds(cur);
        }
    }

    // ------------------------------------------------------------------ orbs

    // Watches the real player around orbs: what each orb does to the velocity, and whether holding /
    // tapping into an orb fires it. Everything learned here is what the ghost later relies on.
    void Assist::observeOrbs(PlayerSnap const& prev, PlayerSnap const& cur, int step, bool holding) {
        float x0 = static_cast<float>(std::min(prev.x, cur.x)) - cur.halfW - 4.f;
        float x1 = static_cast<float>(std::max(prev.x, cur.x)) + cur.halfW + 4.f;
        World::get().query(x0, x1, m_scratch);

        auto overlaps = [](PlayerSnap const& p, AABB const& r) {
            return p.x - p.halfW < r.maxX && p.x + p.halfW > r.minX && p.y - p.halfH < r.maxY && p.y + p.halfH > r.minY;
        };

        // The game's own touch area for orbs can be a little bigger than the object's box, so a firing is
        // attributed with a small margin. Evidence that an orb did NOT fire still needs a deep overlap.
        constexpr float kFireMargin = 8.f;
        // (Not called "near": Windows headers define that as an empty macro.)
        auto closeTo = [&](PlayerSnap const& p, AABB const& r) {
            AABB grown { r.minX - kFireMargin, r.minY - kFireMargin, r.maxX + kFireMargin, r.maxY + kFireMargin };
            return overlaps(p, grown);
        };

        std::vector<LiveObject const*> touching;
        std::vector<LiveObject const*> nearby;
        std::unordered_set<int> touchingIds;
        for (auto const& obj : m_scratch) {
            if (obj.kind != ObjKind::Orb) continue;
            if (closeTo(cur, obj.rect) || closeTo(prev, obj.rect)) nearby.push_back(&obj);
            if (!overlaps(cur, obj.rect) && !overlaps(prev, obj.rect)) continue;
            touching.push_back(&obj);
            touchingIds.insert(obj.uid);
            m_orbEnteredAt.try_emplace(obj.uid, step);
        }
        std::erase_if(m_orbEnteredAt, [&](auto const& kv) { return !touchingIds.contains(kv.first); });

        auto& cal = Calibration::get();
        bool const freshPress = step - m_lastPressReached <= 1 + cal.pressLatency();
        bool const released = m_lastReleaseReached > m_lastPressReached;

        // The game's "orb fired" flag may not line up with this snapshot, so a sudden velocity change or a
        // gravity flip while touching an unused orb counts as a firing too (landings excluded).
        bool touchingUnused = false;
        for (auto obj : nearby) touchingUnused = touchingUnused || !m_usedOrbs.contains(obj->uid);
        double const dv = cur.v - prev.v;
        bool const landed = cur.onGround && std::fabs(cur.v) < 1.0;
        bool const kicked = (std::fabs(dv) > 2.0 && !landed) || prev.upside != cur.upside;
        bool const fired = cur.usedRing || (touchingUnused && kicked && !cur.touchedPadOrPortal);

        if (fired) {
            // Which orb was it? Normally only one is close; if several are, take the nearest one, but only
            // when it is clearly nearer than the next.
            LiveObject const* fired = nullptr;
            double bestDist = 1e18, secondDist = 1e18;
            int candidates = 0;
            for (auto obj : nearby) {
                if (m_usedOrbs.contains(obj->uid)) continue;
                double cx = 0.5 * (obj->rect.minX + obj->rect.maxX), cy = 0.5 * (obj->rect.minY + obj->rect.maxY);
                double d = std::hypot(cx - 0.5 * (prev.x + cur.x), cy - 0.5 * (prev.y + cur.y));
                ++candidates;
                if (d < bestDist) {
                    secondDist = bestDist;
                    bestDist = d;
                    fired = obj;
                }
                else if (d < secondDist) {
                    secondDist = d;
                }
            }
            bool const clear = candidates == 1 || (candidates > 1 && bestDist < 0.6 * secondDist);
            if (fired && clear) {
                // Only a dash, a force field or a teleport makes the velocity unrelated to the orb.
                bool clean = prev.mode == cur.mode && prev.mini == cur.mini && !cur.touchedPadOrPortal &&
                    !(cur.unpredictableWhy & (1 | 8 | 32)) && isModelled(cur.mode) && cur.mode != Mode::Wave;
                ++m_orbFiresSeen;
                if (!clean) {
                    ++m_orbFiresDirty;
                    uint16_t why = cur.disturbedWhy | (cur.touchedPadOrPortal ? 8 : 0) | ((cur.unpredictableWhy & 1) ? 16 : 0) |
                        ((cur.unpredictableWhy & 8) ? 128 : 0) | ((cur.unpredictableWhy & 32) ? 256 : 0);
                    for (int b = 0; b < 10; ++b) if (why & (1 << b)) ++m_orbDirtyFlags[b];
                }
                if (clean) {
                    cal.observeOrb(fired->orbType, cur.mode, cur.mini, prev.upside, cur.v, prev.upside != cur.upside);
                }
                if (!freshPress) {
                    int entered = m_orbEnteredAt[fired->uid];
                    // Entry tick is only known for orbs actually overlapped; a firing seen through the margin alone
                    // isn't used as timing evidence.
                    if (auto it = m_orbEnteredAt.find(fired->uid); it != m_orbEnteredAt.end()) {
                        int entered = it->second;
                        if (holding && entered > m_lastPressReached) {
                            cal.observeHoldEntry(m_ringSincePress, true, entered - m_lastPressReached);
                        }
                        else if (!holding && released && entered > m_lastReleaseReached) {
                            cal.observeTapEntry(entered - m_lastReleaseReached, true);
                        }
                    }
                }
                logDebug("{} fired as {} (v={:.2f})", orbName(fired->orbType), modeName(cur.mode), cur.v);
                m_usedOrbs.insert(fired->uid);
            }
            else {
                ++m_orbFiresAmbiguous;
                // Can't tell which one fired; don't learn from it, and don't trust any of them later.
                for (auto obj : nearby) m_usedOrbs.insert(obj->uid);
            }
            m_ringSincePress = true;
            return;
        }

        // Touching an orb without it firing. Only counted when the player is well inside it for a couple of
        // ticks, so a hitbox that is slightly off can't produce false evidence.
        for (auto obj : touching) {
            if (m_usedOrbs.contains(obj->uid)) continue;
            int entered = m_orbEnteredAt[obj->uid];
            if (step - entered < 2) continue;
            bool deep = cur.x > obj->rect.minX && cur.x < obj->rect.maxX && cur.y > obj->rect.minY && cur.y < obj->rect.maxY;
            if (!deep) continue;

            if (holding && !freshPress && entered > m_lastPressReached && !m_holdEvidence.contains(obj->uid)) {
                m_holdEvidence.insert(obj->uid);
                cal.observeHoldEntry(m_ringSincePress, false, entered - m_lastPressReached);
            }
            else if (!holding && released && entered > m_lastReleaseReached && !m_tapEvidence.contains(obj->uid)) {
                m_tapEvidence.insert(obj->uid);
                cal.observeTapEntry(entered - m_lastReleaseReached, false);
            }
        }
    }

    // ------------------------------------------------------------------ status

    std::string Assist::statusLine() const {
        if (!m_last.valid) return "Not in a level";
        return Calibration::get().describe(m_last.mode, m_last.mini, m_last.upside);
    }

    std::string Assist::diagnostics() const {
        auto const& cal = Calibration::get();
        return fmt::format(
            "Ticks\n  observed {} (moving {}, still {}), tick length {:.6f}, x speed {:.2f}/unit\n"
            "  press latency {} / injected {} ({} samples), current mode {}\n  {}{}\n"
            "  jump-effect checks: {} matched, {} expired; orb firings seen {} (unclean {} [{}], ambiguous {})\n"
            "  clicks handed over mid-tick {}, between ticks {}\n"
            "  rhythm: {}; inputs left alone because the death came after your next one: {}\n"
            "  decision time: {} decisions, average {:.2f} ms, slowest {:.1f} ms, {} cut short ({:.0f} ms limit flying, {:.0f} ms jumping)\n",
            m_observedSteps, m_moveSteps, m_idleSteps, m_dt, m_xSpeed, cal.pressLatency(),
            median(m_injectLatencies, 0), m_injectLatencies.size(),
            m_last.valid ? cal.describe(m_last.mode, m_last.mini, m_last.upside) : std::string("not in a level"),
            TrajectoryGhost::get().describe(),
            Mod::get()->getSettingValue<bool>("game-physics-ghost") ? "" : " (turned off in settings)",
            m_latencyMatched, m_latencyExpired, m_orbFiresSeen, m_orbFiresDirty, describeFlagCounts(m_orbDirtyFlags),
            m_orbFiresAmbiguous, m_inputsInTick, m_inputsBetweenTicks, this->describeRhythm(), m_steeredPassed,
            m_decisions, m_decisions > 0 ? m_decisionMsTotal / m_decisions : 0.0, m_decisionMsMax, m_decisionsCut, kTimeBudgetSteeredMs, kTimeBudgetMs
        );
    }

    std::string Assist::statsLine() const {
        return fmt::format(
            "Fixes: {} this attempt, {} total   Declined: {}   Queued: {}",
            m_fixesThisAttempt, m_fixesTotal, m_declined, m_queue.size()
        );
    }
}
